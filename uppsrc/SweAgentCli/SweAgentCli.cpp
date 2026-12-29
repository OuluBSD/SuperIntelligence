#include <Core/Core.h>
#include <Core/Ext/ConsoleInput.h>
#include <SquawkFeed/DigestBuilder.h>
#include <SquawkFeed/Normalizer.h>
#include <SquawkFeed/Post.h>
#include <SweAgent/SweAgent.h>
#include <atomic>
#include <mutex>
#include <iostream>
#include <string>

using namespace Upp;

// Tool approval prompts (ConsoleToolApproval) read stdin on the agent's thread while the
// REPL's main loop polls stdin for Esc: the main loop polls only while it holds
// s_stdin_lock and no prompt is active.
static std::mutex s_stdin_lock;
static std::atomic<bool> s_prompt_active{false};

// One answer line from the terminal; false = EOF or interrupt request.
// Portable by design: a plain line read (the same convention Core/Ext
// ReplSession uses), so no termios/poll plumbing leaks into the app. A
// Ctrl+C arriving mid-line is trapped portably by ReplSession and honoured
// once the line completes, instead of aborting the read byte-by-byte.
static bool ReadApprovalAnswer(String& answer) {
	s_prompt_active = true;
	bool ok = false;
	{
		std::lock_guard<std::mutex> lock(s_stdin_lock);
		std::string sline;
		ok = static_cast<bool>(std::getline(std::cin, sline));
		if(ok)
			answer.Set(sline.data(), (int)sline.size());
		else
			answer.Clear();
		if(ok && ReplSession::WasInterrupted()) {
			ok = false;
			answer.Clear();
		}
	}
	s_prompt_active = false;
	return ok;
}

static String SanitizeLine(const String& line) {
	String out;
	for(int i = 0; i < line.GetCount(); i++) {
		unsigned char c = (unsigned char)line[i];
		if(c >= 32 && c != 127)
			out.Cat(c);
	}
	return TrimBoth(out);
}

// Fork has no String::ToInt and ScanInt lacks a String overload -- same
// idiom SquawkFeed main.cpp uses: strict strtoll with fallback on junk.
static int ParseIntOr(const String& s, int fallback) {
	const char *p = s;
	char *end = nullptr;
	long long v = strtoll(p, &end, 10);
	if(end == p || *end != '\0')
		return fallback;
	return (int)v;
}

// ---------------------------------------------------------------------------
// F2 squawk orchestration (migration phase 4): the data-pipeline stages
// normalize-missing -> delta digest -> broker post, all through SquawkFeed.
// Harvest stays outside by design (yt-dlp ops tooling); broker runtime
// liveness belongs to the scheduler wrapper (squawk_pipeline.ps1), which
// keeps the auto-launch logic and hands a live runtime to this chain.
// Returns process status (0 good, 1 stage failure, 2 usage).
// ---------------------------------------------------------------------------
static int RunSquawkChain(const Vector<String>& args) {
	SquawkFeed::DigestOptions opts; // defaults: production corpus/outbox/state
	for(int i = 0; i < args.GetCount(); i++) {
		const String& a = args[i];
		auto next = [&]() -> String {
			return (i + 1 < args.GetCount()) ? args[++i] : String();
		};
		if(a == "--days")         opts.days    = ParseIntOr(next(), opts.days);
		else if(a == "--excerpt") opts.excerpt = ParseIntOr(next(), opts.excerpt);
		else if(a == "--full")    opts.full    = true;
		else if(a == "--corpus")  opts.corpus  = next();
		else if(a == "--outbox")  opts.outbox  = next();
		else if(a == "--state")   opts.state   = next();
		else {
			Cerr() << "/squawk: unknown option " << a << "\n";
			return 2;
		}
	}

	// Stage A -- normalize every VTT lacking its .txt twin. Enumeration
	// follows the DigestBuilder house idiom (FindFile object + free Sort);
	// order is irrelevant here since we process ALL missing twins anyway.
	int normalized = 0;
	Vector<String> chan_names;
	{
		FindFile ff(AppendFileName(opts.corpus, "*"));
		while(ff) {
			if(ff.IsDirectory() && ff.GetName() != "." && ff.GetName() != "..")
				chan_names.Add(ff.GetName());
			ff++;
		}
	}
	for(int ci = 0; ci < chan_names.GetCount(); ci++) {
		String chan_dir = AppendFileName(opts.corpus, chan_names[ci]);
		Vector<String> vtt_names;
		{
			FindFile ff(AppendFileName(chan_dir, "*.vtt"));
			while(ff) {
				if(!ff.IsDirectory())
					vtt_names.Add(ff.GetName());
				ff++;
			}
		}
		for(int vi = 0; vi < vtt_names.GetCount(); vi++) {
			String vtt = AppendFileName(chan_dir, vtt_names[vi]);
			int sep = vtt.GetLength();
			while(sep > 0 && vtt[sep - 1] != '/' && vtt[sep - 1] != '\\')
				sep--;
			String stem = vtt.Mid(sep);             // "<date>-<videoid>.vtt"
			int dot = -1;
			for(int k = stem.GetLength() - 1; k >= 0; k--)
				if(stem[k] == '.') { dot = k; break; }
			if(dot >= 0)
				stem = stem.Left(dot);
			String twin = vtt.Mid(0, sep) + stem + ".txt";
			if(FileExists(twin))
				continue;
			if(!SaveFile(twin, SquawkFeed::NormalizeVtt(LoadFile(vtt)))) {
				Cerr() << "/squawk: failed writing " << twin << "\n";
				return 1;
			}
			normalized++;
		}
	}
	Cout() << "normalized " << normalized << " vtt(s)\n";

	// Stage B -- delta digest.
	SquawkFeed::DigestResult res = SquawkFeed::BuildDigest(opts);
	if(!res.ok) {
		Cerr() << "/squawk: digest failed: " << res.error << "\n";
		return 1;
	}
	Cout() << "digest: " << res.new_videos << " new videos across "
	       << res.channels << " channels -> " << res.md_path << "\n";

	// Stage C -- deliver when there is something new.
	if(res.new_videos <= 0 || res.md_path.IsEmpty()) {
		Cout() << "no new videos -- nothing to post\n";
		return 0;
	}
	String socket = GetEnv("SWEAGENT_SOCKET");
	if(socket.IsEmpty())
		socket = R"~(C:\Users\sblo\squawk\runtime\agent-runtime\sessions.sock)~";
	String recipient = GetEnv("SQUAWK_RECIPIENT");
	if(recipient.IsEmpty())
		recipient = "digest-receiver";
	String error;
	if(!SquawkFeed::PostDigestText(LoadFile(res.md_path), socket, recipient, error)) {
		Cerr() << "/squawk: post failed: " << error
		       << " -- digest stays in place for retry\n";
		return 1;
	}
	return 0;
}

// ---------------------------------------------------------------------------
// Task 13 -- headless per-message approval for held feed digests over the wire.
// One RequestBroker call against the live broker; a mirror of the /squawk special
// case (no agent involved). Server refusals pass through verbatim: unknown
// recipient session / pending message not found / active rate limit without
// --override. Returns process status (0 approved, 1 broker refusal, 2 usage).
// ---------------------------------------------------------------------------
static int RunApproveMessage(const Vector<String>& args) {
	bool override_limit = false;
	String session_id, message_id;
	for(int i = 0; i < args.GetCount(); i++) {
		const String& a = args[i];
		if(a == "--override")
			override_limit = true;
		else if(session_id.IsEmpty())
			session_id = a;
		else if(message_id.IsEmpty())
			message_id = a;
		else {
			Cerr() << "/approve-message: unexpected argument " << a << "\n";
			return 2;
		}
	}
	if(session_id.IsEmpty() || message_id.IsEmpty()) {
		Cerr() << "Usage: /approve-message <session-id> <message-id> [--override]\n";
		return 2;
	}
	String socket = GetEnv("SWEAGENT_SOCKET");
	if(socket.IsEmpty()) {
		Cerr() << "/approve-message: SWEAGENT_SOCKET must name the broker endpoint descriptor\n";
		return 2;
	}
	ValueMap request;
	request.Add("command", Value(String("approve_message")));
	request.Add("id", Value(session_id));
	request.Add("message_id", Value(message_id));
	if(override_limit)
		request.Add("override_limit", Value(true));
	ValueMap response;
	String error;
	if(!AgentSessionRuntime::RequestBroker(socket, request, response, error)) {
		Cerr() << "/approve-message: " << (error.IsEmpty() ? String("broker request failed") : error)
		       << "\n";
		return 1;
	}
	if(AsString(response["ok"]) != "true") {
		Value message = response["message"];
		Cerr() << "/approve-message: refused: "
		       << (message.Is<void>() ? String("the broker sent no reason") : AsString(message))
		       << "\n";
		return 1;
	}
	Cout() << "approved " << message_id << " for " << session_id
	       << (override_limit ? " (rate-limit override)\n" : "\n");
	return 0;
}

static void AddStandardTools(Agent& agent) {
	agent.AddTool(new ShellTool);
	agent.AddTool(new FileReadTool);
	agent.AddTool(new FileWriteTool);
	agent.AddTool(new FileEditTool);
	agent.AddTool(new ListDirTool);
	agent.AddTool(new TodoWriteTool);
	agent.AddTool(new MemorySaveTool);
	agent.AddTool(new MemorySearchTool);
	agent.AddTool(new PlansTasksTool);
	agent.AddTool(new PlansTaskSetTool);
	agent.AddTool(new GitTool);
	agent.AddTool(new CronCreateTool);
	agent.AddTool(new CronListTool);
	agent.AddTool(new CronDeleteTool);
	agent.AddTool(new SkillTool);
	agent.AddTool(new EconFeedTool);
	agent.AddTool(new WebSearchTool);
	agent.AddTool(new LspTool("clangd", "."));
	String mcp_cmd = GetEnv("SWEAGENT_MCP_COMMAND");
	if(!mcp_cmd.IsEmpty())
		agent.AddTool(new McpTool(mcp_cmd));
}

struct CliCommandInfo {
	const char *name;
	const char *description;
};

static const CliCommandInfo s_commands[] = {
	{ "/help", "Show SweAgent commands" },
	{ "/stats", "Usage and cost report" },
	{ "/todos", "Show stored todo list" },
	{ "/memory", "Search or list memory notes" },
	{ "/skills", "List workspace skills" },
	{ "/skill", "Load a skill" },
	{ "/new", "Clear the session; next message starts a new one" },
	{ "/session", "Show, resume or set the session" },
	{ "/sessions", "List stored sessions" },
	{ "/rewind", "Truncate session history" },
	{ "/fork", "Fork the current session" },
	{ "/export", "Export transcript as markdown" },
	{ "/usage", "Usage report and export" },
	{ "/cron", "Manage persistent cron jobs" },
	{ "/profile", "Apply a stored config profile" },
	{ "/profiles", "List stored profiles" },
	{ "/tools", "List registered agent tools" },
	{ "/auth", "Interactive auth setup (API key + model)" },
	{ "/models", "List the model catalog" },
	{ "/model", "Set and save the model" },
	{ "/show-thinking", "Show intermediate thinking lines" },
	{ "/hide-thinking", "Hide intermediate thinking lines" },
	{ "/theme", "Font-color theme: dark, light or none" },
};

CONSOLE_APP_MAIN {
	StdLogSetup(LOG_FILE | LOG_COUT);

	Agent agent(40);
	{
		String load_err;
		AuthStore::LoadSettings(agent.config, load_err);
		if(!load_err.IsEmpty())
			Cerr() << "WARNING: settings: " << load_err << "\n";
	}
	String ws = GetEnv("SWEAGENT_WORKSPACE");
	agent.config.workspace_dir = ws.IsEmpty() ? String(".") : ws;
	String session = GetEnv("SWEAGENT_SESSION");
	if(!session.IsEmpty())
		agent.config.session_id = session;
	String model = GetEnv("OPENROUTER_MODEL");
	if(!model.IsEmpty())
		agent.config.model_name = model;
	String pi = GetEnv("SWEAGENT_PRICE_IN");
	String po = GetEnv("SWEAGENT_PRICE_OUT");
	if(!pi.IsEmpty())
		agent.config.price_input_per_million = ScanDouble(pi);
	if(!po.IsEmpty())
		agent.config.price_output_per_million = ScanDouble(po);

	AddStandardTools(agent);

	AgentCli cli;
	cli.SetAgent(&agent);
	cli.SetLiveOutput(true);

	ConsoleToolApproval approval;
	approval.interactive = ConsoleInput::IsTty();
	approval.WhenReadAnswer = ReadApprovalAnswer;
	approval.WhenWrite = [](const String& text) {
		Cout() << text;
		Cout().Flush();
	};
	approval.Install(agent);

	String startup_cmd;
	const Vector<String>& argv = CommandLine();
	for(int i = 0; i < argv.GetCount(); i++) {
		if(argv[i] == "--help" || argv[i] == "-h") {
			Cout() << cli.HandleLine("/help");
			return;
		}
		if(argv[i] == "--one-shot") {
			if(i + 1 >= argv.GetCount()) {
				Cerr() << "Usage: SweAgentCli --one-shot \"<task>\"\n";
				SetExitCode(1);
				return;
			}
			if(argv[i + 1].StartsWith("/squawk")) {
				Vector<String> sa = Split(argv[i + 1], ' ', true);
				Vector<String> sub;               // drop the "/squawk" token itself
				for(int k = 1; k < sa.GetCount(); k++)
					sub.Add(sa[k]);
				SetExitCode(RunSquawkChain(sub));
				return;
			}
			if(argv[i + 1].StartsWith("/approve-message")) {
				Vector<String> aa = Split(argv[i + 1], ' ', true);
				Vector<String> sub;               // drop the command token itself
				for(int k = 1; k < aa.GetCount(); k++)
					sub.Add(aa[k]);
				SetExitCode(RunApproveMessage(sub));
				return;
			}
			Cout() << cli.HandleLine(argv[i + 1]) << "\n";
			SetExitCode(0);
			return;
		}
		startup_cmd = startup_cmd.IsEmpty() ? argv[i] : startup_cmd + " " + argv[i];
	}
	if(!agent.config.session_id.IsEmpty()) {
		AgentSession pre;
		if(SessionStore::Load(agent.config.workspace_dir, agent.config.session_id, pre))
			Cout() << "[session: " << agent.config.session_id << " - "
				<< pre.GetMessages().GetCount() << " messages]\n";
	}
	if(!startup_cmd.IsEmpty()) {
		String out = cli.HandleLine(startup_cmd);
		if(!out.IsEmpty())
			Cout() << out << "\n";
	}

	ReplSession repl;
	repl.Prompt("> ");
	repl.InstallSignalHandler();
	repl.AddSlashCommand("/help", "Show SweAgent commands", [&](const String&) {
		Cout() << cli.HandleLine("/help") << "\n";
	});
	repl.AddSlashCommand("/squawk", "Run the squawk pipeline (normalize/digest/post) [flags]",
	[&](const String& a) {
		Vector<String> sub = Split(a, ' ', true);
		if(RunSquawkChain(sub) != 0)
			Cout() << "[squawk: stage failed -- see errors above]\n";
	});
	repl.AddSlashCommand("/approve-message", "Release one held pending message by id [--override]",
	[&](const String& a) {
		Vector<String> sub = Split(a, ' ', true);
		RunApproveMessage(sub);
	});
	for(int i = 0; i < (int)(sizeof(s_commands) / sizeof(s_commands[0])); i++) {
		if(String(s_commands[i].name) == "/help")
			continue;
		String name = s_commands[i].name;
		String desc = s_commands[i].description;
		repl.AddSlashCommand(name, desc, [&, name](const String& args) {
			String line = args.IsEmpty() ? name : name + " " + args;
			String out = cli.HandleLine(line);
			if(!out.IsEmpty())
				Cout() << out << "\n";
		});
	}
	String pending_input;
	repl.WhenCommand = [&](const String& task_in) {
		String task = SanitizeLine(task_in);
		if(task.IsEmpty())
			return;
		volatile bool done = false;
		String out;
		pending_input.Clear();
		CoWork worker;
		worker & [&]{ out = cli.HandleLine(task); done = true; };
		while(!done) {
			if(s_prompt_active) {
				Sleep(20);
				continue;
			}
			{
				std::lock_guard<std::mutex> lock(s_stdin_lock);
				if(!s_prompt_active && ConsoleInput::PollKey(50, pending_input))
					cli.CancelTask();
			}
			if(!s_prompt_active && ReplSession::WasInterrupted()) {
				cli.CancelTask();
				ReplSession::ResetInterrupted();
			}
		}
		worker.Finish();
		if(!out.IsEmpty() && !cli.LastTaskStreamed())
			Cout() << out << "\n";
		while(pending_input.GetCount() > 0) {
			Vector<String> typed_lines = Split(pending_input, '\n', true);
			pending_input.Clear();
			for(int i = 0; i < typed_lines.GetCount(); i++) {
				String replay = SanitizeLine(typed_lines[i]);
				if(replay.IsEmpty())
					continue;
				if(replay == "/quit" || replay == "/exit") {
					repl.Stop();
					return;
				}
				String replay_out = cli.HandleLine(replay);
				if(!replay_out.IsEmpty() && !cli.LastTaskStreamed())
					Cout() << replay_out << "\n";
			}
		}
	};
	repl.WhenStop = [&]() {
		Cout() << "Bye.\n";
		String sid = agent.config.session_id;
		if(!sid.IsEmpty()) {
			Cout() << "Session: " << sid << "\n";
			Cout() << "Continue later: SWEAGENT_SESSION=" << sid << " bin/SweAgentCli"
				<< "  (or /session " << sid << ")\n";
		}
	};

	Cout() << "SweAgent CLI - type a task or /help for commands.\n";
	Cout() << (Agent::ApprovalRequired(agent.config.mode)
	           ? String("[tool approvals: on - shell, file_write and file_edit ask first]\n")
	           : "[tool approvals: off - mode " + agent.config.mode + "]\n");
	repl.Run();
	SetExitCode(0);
}
