#include <SweAgent/SweAgent.h>
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
#include <signal.h>
#include <unistd.h>
#endif
#ifdef PLATFORM_WIN32
#include <windows.h>
#endif

using namespace Upp;

// Headless host for the SweAgent session/message broker: materializes one
// AgentSessionRuntime (broker + catalog + sessions), prints the endpoint, then idles
// until the process is stopped. The smallest thing that can own a broker on any
// platform -- on Windows it proves the loopback-TCP transport end to end, on Linux
// the AF_UNIX one. With --seed and a missing catalog it plants two fixed-id sessions
// ("squawk" as the digest sender, "digest-receiver" as the default recipient) so
// external producers such as squawk_post_broker.py have something to talk to right
// away. SWEAGENT_BROKER_SOCKET relocates the endpoint descriptor/socket file the same
// way the runtime itself honors it.
//
// --daemon turns this host into the task-9 agent daemon: AuthStore settings load once at
// startup into the runtime's default spawn config (endpoint/api-key indirection/model),
// so every session created through the "spawn" RPC inherits them without a client ever
// shipping secrets, and SIGTERM/CTRL-C stops the idle loop cleanly instead of being killed
// mid-write: Runtime::Shutdown marks in-flight sessions paused, persists the catalog and
// joins the workers -- the same recovery state a crash leaves behind, minus the surprise.
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
static volatile sig_atomic_t g_stop = 0;
static void sRequestStop(int) { g_stop = 1; }
#elif defined(PLATFORM_WIN32)
// SetConsoleCtrlHandler takes a plain function pointer, so the flag has to outlive any lambda.
static volatile LONG g_win_stop = 0;
static BOOL WINAPI sWinCtrlHandler(DWORD type) {
	if(type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT) {
		g_win_stop = 1;
		return TRUE;
	}
	return FALSE;
}
#endif

CONSOLE_APP_MAIN
{
	const Vector<String>& cmd = CommandLine();
	String catalog_path;
	bool seed = false;
	bool daemon = false;
	// This fork's CommandLine() excludes argv[0] -- cmd[0] is the first real
	// argument (same convention SweAgentSend relies on).
	for(int i = 0; i < cmd.GetCount(); i++) {
		String arg = cmd[i];
		if(arg == "--help" || arg == "-h") {
			Cout() << "SweAgentBrokerHost [catalog.json] [--seed] [--daemon]\n"
			       << "  Starts the session broker for <catalog.json> (default: the user's\n"
			       << "  neutral_agent_sessions.json) and idles until the process is stopped.\n"
			       << "  --seed    plants the \"squawk\"/\"digest-receiver\" sessions when the\n"
			       << "            catalog file does not exist yet.\n"
			       << "  --daemon  agent-daemon mode: loads AuthStore settings (~/.sweagent/\n"
			       << "            settings.yaml or $SWEAGENT_SETTINGS) as the default spawn\n"
			       << "            config and drains/persists on SIGTERM (Ctrl-C on Windows).\n";
			return;
		}
		else if(arg == "--seed")
			seed = true;
		else if(arg == "--daemon")
			daemon = true;
		else if(catalog_path.IsEmpty())
			catalog_path = arg;
		else {
			Cerr() << "SweAgentBrokerHost: unexpected argument " << arg << "; use --help.\n";
			SetExitCode(2);
			return;
		}
	}
	if(catalog_path.IsEmpty())
		catalog_path = ConfigFile("neutral_agent_sessions.json");
	if(seed && !FileExists(catalog_path)) {
		String base = GetFileFolder(catalog_path);
		AgentSessionCatalog seed_catalog;
		for(int which = 0; which < 2; which++) {
			AgentSessionInfo info;
			info.id = which == 0 ? "squawk" : "digest-receiver";
			info.name = which == 0 ? "Squawk digest relay" : "Digest receiver";
			info.workspace_dir = AppendFileName(AppendFileName(base, "broker-host-workspaces"), info.id);
			info.created = info.updated = info.modified = time(nullptr);
			seed_catalog.sessions.Add(info);
			RealizeDirectory(info.workspace_dir);
		}
		if(!SaveFile(catalog_path, StoreAsJson(seed_catalog))) {
			Cerr() << "SweAgentBrokerHost: cannot write the seed catalog " << catalog_path << "\n";
			SetExitCode(1);
			return;
		}
	}
	// Task 9 D3: in daemon mode serve the same policies an embedded TUI session runs under --
	// tool calls that need approval WAIT here (the attached UIs decide them over the wire) and
	// generation deltas stay streamed for attached renderers (with no subscribers the relay
	// costs one mutex check). Plain ops-host mode keeps its historical silent tools so external
	// producers never hang on an approval nobody can raise for them.
	AgentSessionRuntime runtime(catalog_path, {},
	                            daemon ? AgentSessionToolPolicy::APPROVED_TOOLS : AgentSessionToolPolicy::STANDARD_TOOLS,
	                            daemon ? AgentSessionTextStreamPolicy::TEXT_AND_REASONING_DELTAS
	                                   : AgentSessionTextStreamPolicy::NON_STREAMING);
	if(!runtime.IsBrokerReady()) {
		Cerr() << "SweAgentBrokerHost: the session broker did not come up (another owner holds\n"
		        "the path, or the catalog could not be loaded)\n";
		SetExitCode(1);
		return;
	}
	Cout() << "SweAgentBrokerHost: broker ready\n"
	       << "socket\t" << runtime.GetBrokerPath() << "\n";
	if(!runtime.BrokerTakeover().IsEmpty())
		Cout() << "takeover\t" << runtime.BrokerTakeover() << "\n";
	if(daemon) {
		// Task 9 D1: one settings load seeds every session the daemon spawns. A missing file
		// is fine (sessions then rely on per-call overrides); an unreadable/corrupt one is
		// fatal because silently running keyless would look like a provider outage later.
		AgentConfig spawn_config;
		String error;
		if(!AuthStore::LoadSettings(spawn_config, error)) {
			Cerr() << "SweAgentBrokerHost: cannot load settings: " << error << "\n";
			SetExitCode(1);
			return;
		}
		runtime.SetDefaultSpawnConfig(spawn_config);
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
		int my_pid = ::getpid();
#elif defined(PLATFORM_WIN32)
		int my_pid = (int)::GetCurrentProcessId();
#else
		int my_pid = 0;
#endif
		Cout() << "daemon\tsettings\t" << AuthStore::GetSettingsPath() << "\n"
		       << "daemon\tkey\t" << (AuthStore::IsKeySet(spawn_config) ? "set" : "unset") << "\n"
		       << "daemon\tmodel\t" << spawn_config.model_name << "\n"
		       << "daemon\tpid\t" << my_pid << "\n";
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
		signal(SIGTERM, sRequestStop);
		signal(SIGINT, sRequestStop);
#endif
	}
	Vector<AgentSessionInfo> sessions = runtime.List();
	for(int i = 0; i < sessions.GetCount(); i++)
		Cout() << "session\t" << sessions[i].id << "\t" << sessions[i].name << "\t"
		       << sessions[i].status << "\n";
	Cout() << "READY\n";
#ifdef PLATFORM_WIN32
	if(daemon)
		SetConsoleCtrlHandler(sWinCtrlHandler, TRUE); // Ctrl-C/Break/Close map to the SIGTERM path
#endif
	for(;;) {
		Sleep(200);
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
		if(g_stop)
			break;
#elif defined(PLATFORM_WIN32)
		if(g_win_stop)
			break;
#else
		continue; // no stop signal on this platform: plain host mode idles forever
#endif
	}
	if(daemon) {
		// Drain-and-persist: in-flight turns are cancelled, their sessions marked paused
		// exactly as recovery does, and the catalog hit disk before we report done.
		runtime.Shutdown();
		Cout() << "shutdown\tcatalog persisted\n";
	}
	else {
		for(;;)
			Sleep(200);
	}
}