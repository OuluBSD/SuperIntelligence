#include "Ctrl.h"

NAMESPACE_UPP

static Conversation sAgentDemoConversation(const String& task, const String& tool, const String& result)
{
	Conversation c;
	c.title = task;
	c.system = "You are a demo agent.";
	int user = c.Add(-1, "user", task).id;
	ChatResult step;
	step.ok = true;
	step.model = "demo/agent";
	step.reasoning = "Inspect the relevant information before reporting progress.";
	step.finish_reason = "tool_calls";
	ToolCall& call = step.tool_calls.Add();
	call.id = "demo-call";
	call.name = tool;
	call.arguments = "{}";
	int assistant = c.AddResult(user, step).id;
	c.AddToolResult(assistant, call.id, result);
	return c;
}

class AgentDashboardDemo : public TopWindow {
public:
	typedef AgentDashboardDemo CLASSNAME;

	AgentDashboardCtrl dashboard;
	Conversation planner;
	Conversation researcher;

	AgentDashboardDemo()
	{
		Title("Agent dashboard preview");
		SetRect(0, 0, 1240, 760);
		Add(dashboard.SizePos());
		planner = sAgentDemoConversation("Plan the implementation", "list_tasks", "Review the task and define a small sequence of steps.");
		researcher = sAgentDemoConversation("Inspect the APIs", "read_api", "ConversationView renders the agent trace without an input composer.");
		dashboard.SetAgent("planner", "Planner", "Planning", planner);
		dashboard.SetAgent("researcher", "API researcher", "Inspecting", researcher);
		SetTimeCallback(-1200, THISBACK(CompleteAgents));
	}

	~AgentDashboardDemo()
	{
		KillTimeCallback();
	}

	void CompleteAgents()
	{
		int p = planner.GetLast();
		ConversationMessage& pm = planner.Add(p, "assistant", "Plan ready: inspect, implement, verify.");
		pm.reasoning = "The available task APIs make this sequence safe.";
		dashboard.SetAgent("planner", "Planner", "Complete", planner);

		int r = researcher.GetLast();
		ConversationMessage& rm = researcher.Add(r, "assistant", "The shared Trace view can show reasoning, tool calls and results.");
		rm.reasoning = "The view is display-only, so multiple workers can be inspected at once.";
		dashboard.SetAgent("researcher", "API researcher", "Complete", researcher);
	}
};

void RegisterPlaygroundComponents() {
	static bool registered = false;
	if (registered) return;
	registered = true;

	VfsValueExtFactory::Register<CompletionThread>("Completion", VFSEXT_COMPONENT, "completion", "AI Models");
	VfsValueExtFactory::RegisterCtrl<CompletionThread, CompletionCtrl>("CompletionCtrl");

	VfsValueExtFactory::Register<ChatThread>("ChatAI", VFSEXT_COMPONENT, "chat_ai", "AI Models");
	VfsValueExtFactory::RegisterCtrl<ChatThread, ChatAiCtrl>("ChatAiCtrl");

	VfsValueExtFactory::Register<AgentTeamThread>("AgentTeamThread", VFSEXT_COMPONENT, "agent_team", "AI Models");
	VfsValueExtFactory::RegisterCtrl<AgentTeamThread, AgentTeamCtrl>("AgentTeamCtrl");
}

INITIALIZER(PlaygroundComponents) {
	RegisterPlaygroundComponents();
}

PlaygroundWindow::PlaygroundWindow() {
	RegisterPlaygroundComponents();

	Title("AI Playground - SuperIntelligence");
	SetRect(0, 0, 1024, 700);
	// VfsTreeAppWindow constrains the workbench vertically; set its missing horizontal bounds.
	app.HSizePos();

	InitDemoWorkspace();
}

PlaygroundWindow::~PlaygroundWindow() {
}

void PlaygroundWindow::MainMenu(Bar& bar) {
	bar.Sub("File", THISBACK(FileMenu));
	bar.Sub("Edit", THISBACK(EditMenu));
	bar.Sub("AI", THISBACK(AiMenu));
	bar.Sub("View", THISBACK(ViewMenu));
	bar.Sub("Help", THISBACK(HelpMenu));
}

void PlaygroundWindow::AiMenu(Bar& bar) {
	bar.Add("Agent dashboard preview...", [] { AgentDashboardDemo().Run(); });
	bar.Add("AI Accounts & Providers...", [this] {
		RunAiSetupModal();
	});
}

void PlaygroundWindow::InitDemoWorkspace() {
	VfsValue& root = app.GetRoot();
	root.id = "Playground";

	hash_t comp_th = TypedStringHasher<CompletionThread>("Completion");
	hash_t chat_th = TypedStringHasher<ChatThread>("ChatAI");
	hash_t agent_team_th = TypedStringHasher<AgentTeamThread>("AgentTeamThread");

	app.AddNode(&root, "Text Completion", comp_th);
	if (root.sub.GetCount() > 0 && root.sub[0].ext) {
		CompletionThread* th = dynamic_cast<CompletionThread*>(&*root.sub[0].ext);
		if (th) {
			th->prompt = "Write a quick C++ function to compute fibonacci numbers:";
		}
	}

	app.AddNode(&root, "General Chat", chat_th);
	if (root.sub.GetCount() > 1 && root.sub[1].ext) {
		ChatThread* th = dynamic_cast<ChatThread*>(&*root.sub[1].ext);
		if (th) {
			int u = th->conversation.Add(-1, "user", "Hello AI!").id;
			th->conversation.Add(u, "assistant", "Hello! How can I assist you today?");
		}
	}
	app.AddNode(&root, "Agent Team", agent_team_th);

	app.SyncTree();
}

void RunAiPlayground() {
	PlaygroundWindow().Run();
}

END_UPP_NAMESPACE
