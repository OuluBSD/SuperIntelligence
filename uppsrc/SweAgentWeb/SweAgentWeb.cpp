#include <Core/Core.h>
#include <SweAgent/SweAgent.h>

using namespace Upp;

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

	AddStandardTools(agent);

	int port = 8090;
	const Vector<String>& argv = CommandLine();
	for(int i = 0; i < argv.GetCount(); i++) {
		if(argv[i] == "--port" && i + 1 < argv.GetCount())
			port = ScanInt(argv[++i]);
		if(argv[i] == "--help" || argv[i] == "-h") {
			Cout() << "Usage: SweAgentWeb [--port N]\n"
			       << "Serves the SweAgent chat UI; env: OPENROUTER_API_KEY, OPENROUTER_MODEL,\n"
			       << "SWEAGENT_WORKSPACE, SWEAGENT_SESSION, SWEAGENT_MCP_COMMAND.\n";
			return;
		}
	}

	AgentWebServer server(agent, port);
	if(!server.Start()) {
		Cerr() << "Failed to listen on port " << port << "\n";
		SetExitCode(1);
		return;
	}
	Cout() << "SweAgent web UI: http://127.0.0.1:" << port << "/\n";
	server.RunLoop();
}
