#include <SweAgent/SweAgent.h>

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
CONSOLE_APP_MAIN
{
	const Vector<String>& cmd = CommandLine();
	String catalog_path;
	bool seed = false;
	// This fork's CommandLine() excludes argv[0] -- cmd[0] is the first real
	// argument (same convention SweAgentSend relies on).
	for(int i = 0; i < cmd.GetCount(); i++) {
		String arg = cmd[i];
		if(arg == "--help" || arg == "-h") {
			Cout() << "SweAgentBrokerHost [catalog.json] [--seed]\n"
			       << "  Starts the session broker for <catalog.json> (default: the user's\n"
			       << "  neutral_agent_sessions.json) and idles until the process is stopped.\n"
			       << "  --seed  plants the \"squawk\"/\"digest-receiver\" sessions when the\n"
			       << "         catalog file does not exist yet.\n";
			return;
		}
		else if(arg == "--seed")
			seed = true;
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
	AgentSessionRuntime runtime(catalog_path);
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
	Vector<AgentSessionInfo> sessions = runtime.List();
	for(int i = 0; i < sessions.GetCount(); i++)
		Cout() << "session\t" << sessions[i].id << "\t" << sessions[i].name << "\t"
		       << sessions[i].status << "\n";
	Cout() << "READY\n";
	for(;;)
		Sleep(200);
}