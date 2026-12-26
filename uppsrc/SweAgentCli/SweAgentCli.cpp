#include <Core/Core.h>
#include <SweAgent/SweAgent.h>
#include <termios.h>
#include <unistd.h>
#include <poll.h>
#include <errno.h>
#include <atomic>
#include <mutex>

using namespace Upp;

// Tool approval prompts (ConsoleToolApproval) read stdin on the agent's thread while the
// REPL's main loop polls stdin for Esc: the main loop polls only while it holds
// s_stdin_lock and no prompt is active.
static std::mutex s_stdin_lock;
static std::atomic<bool> s_prompt_active{false};

// One answer line from the terminal (canonical mode); false = EOF or Ctrl+C.
static bool ReadApprovalAnswer(String& answer) {
	s_prompt_active = true;
	bool ok = false;
	{
		std::lock_guard<std::mutex> lock(s_stdin_lock);
		answer.Clear();
		for(;;) {
			if(ReplSession::WasInterrupted())
				break;
			pollfd pfd;
			pfd.fd = STDIN_FILENO;
			pfd.events = POLLIN;
			pfd.revents = 0;
			int n = poll(&pfd, 1, 100);
			if(n == 0 || (n < 0 && errno == EINTR))
				continue;
			if(n < 0)
				break;
			char c = 0;
			ssize_t r = read(STDIN_FILENO, &c, 1);
			if(r < 0 && errno == EINTR)
				continue;
			if(r != 1)
				break;
			if(c == '\n') {
				ok = true;
				break;
			}
			answer.Cat(c);
		}
	}
	s_prompt_active = false;
	return ok;
}

static bool PollEscKey(int timeout_ms, String& typed_sink) {
	termios oldt;
	if(tcgetattr(STDIN_FILENO, &oldt) != 0)
		return false;
	termios raw = oldt;
	raw.c_lflag &= ~(ICANON | ECHO);
	tcsetattr(STDIN_FILENO, TCSANOW, &raw);
	pollfd pfd;
	pfd.fd = STDIN_FILENO;
	pfd.events = POLLIN;
	pfd.revents = 0;
	bool esc = false;
	while(poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN)) {
		char c = 0;
		if(read(STDIN_FILENO, &c, 1) != 1)
			break;
		if((unsigned char)c == 27)
			esc = true;
		else
			typed_sink.Cat(c);
	}
	tcsetattr(STDIN_FILENO, TCSANOW, &oldt);
	return esc;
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
	approval.interactive = isatty(STDIN_FILENO);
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
				if(!s_prompt_active && PollEscKey(50, pending_input))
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
