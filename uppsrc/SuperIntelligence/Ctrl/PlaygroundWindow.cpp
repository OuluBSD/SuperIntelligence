#include "Ctrl.h"

NAMESPACE_UPP

static String sLogLevelName(int level)
{
	switch(level) {
	case APPLOG_LEVEL_TRACE:   return "TRACE";
	case APPLOG_LEVEL_DEBUG:   return "DEBUG";
	case APPLOG_LEVEL_INFO:    return "INFO";
	case APPLOG_LEVEL_WARNING: return "WARN";
	case APPLOG_LEVEL_ERROR:   return "ERROR";
	default:                   return "?";
	}
}

static Conversation sAgentPreviewConversation(const String& task, const String& tool,
	                                             const String& result, const String& answer)
{
	Conversation c;
	c.title = task;
	c.system = "Synthetic Playground preview. This is not a live agent run.";
	int user = c.Add(-1, "user", task).id;
	ChatResult step;
	step.ok = true;
	step.model = "demo/agent";
	step.reasoning = "This scripted trace demonstrates the read-only agent dashboard.";
	step.finish_reason = "tool_calls";
	ToolCall& call = step.tool_calls.Add();
	call.id = "preview-call";
	call.name = tool;
	call.arguments = "{}";
	int assistant = c.AddResult(user, step).id;
	int tool_result = c.AddToolResult(assistant, call.id, result).id;
	c.Add(tool_result, "assistant", answer);
	return c;
}

PlaygroundDebugLog::PlaygroundDebugLog()
{
	list_.AddColumn("Time", 70);
	list_.AddColumn("Level", 55);
	list_.AddColumn("Channel", 110);
	list_.AddColumn("Message");
	list_.AddColumn("Location", 180);
	list_.SetLineCy(18);
	Add(list_.SizePos());
}

void PlaygroundDebugLog::AddRecord(const AppLogRecord& record)
{
	String time = Format("%02d:%02d:%02d", record.time.hour, record.time.minute, record.time.second);
	String location = record.file.IsEmpty() ? String() : record.file + ":" + IntStr(record.line);
	Color ink = SColorText();
	if(record.level == APPLOG_LEVEL_WARNING)
		ink = Color(160, 100, 0);
	else if(record.level == APPLOG_LEVEL_ERROR)
		ink = Color(200, 0, 0);
	else if(record.level == APPLOG_LEVEL_TRACE)
		ink = SColorDisabled();

	list_.Add(AttrText(time).Ink(ink), AttrText(sLogLevelName(record.level)).Ink(ink).Bold(),
	          AttrText(record.channel).Ink(ink), AttrText(record.message).Ink(ink),
	          AttrText(location).Ink(ink));
	list_.SetCursor(list_.GetCount() - 1);
}

void PlaygroundDebugLog::Clear()
{
	list_.Clear();
}

void RegisterPlaygroundComponents()
{
	static bool registered = false;
	if(registered)
		return;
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

PlaygroundWindow::PlaygroundWindow()
{
	RegisterPlaygroundComponents();
	Title("SuperIntelligence Playground").Sizeable().Zoomable();
	SetRect(0, 0, 1240, 760);

	AddFrame(menu_);
	menu_.Set(THISBACK(MainMenu));
	AddFrame(toolbar_);
	toolbar_.Set(THISBACK(UpdateToolBar));
	Add(status_.BottomPos(0, Ctrl::STDSIZE));

	main_tabs_.Add(agents_.SizePos(), "Agents");
	main_tabs_.Add(chat_.SizePos(), "Chat");
	main_tabs_.Add(debug_tab_.SizePos(), "Debug");
	main_tabs_.WhenSet = THISBACK(OnMainTabChanged);
	Add(main_tabs_.VSizePos().HSizePos());

	workspace_dock_.Add(app.SizePos());
	workspace_dock_.Title("Workspace").SizeHint(Size(380, 520));
	app.WhenTreeChanged = THISBACK(UpdateTitle);
	app.WhenNodeSelected = [this](VfsValue& node) {
		status_.Set(node.id + (node.type_hash ? " (" + Format("0x%X", (int64)node.type_hash) + ")" : ""));
	};

	chat_.WhenProviders = [](Vector<AiProvider>& providers, String& default_id) {
		AiProviderManager& manager = AiManager();
		for(int i = 0; i < manager.GetCount(); i++) {
			AiProvider& provider = providers.Add(manager[i]);
			if(provider.id.IsEmpty())
				provider.id = Nvl(provider.name, Format("p%d", i + 1));
		}
		if(AiProvider *provider = manager.GetDefaultProvider())
			default_id = Nvl(provider->id, provider->name);
	};
	chat_.WhenOpen = [this] { Log("conversation opened"); };
	chat_.WhenChange = [this] { Log("conversation changed"); };
	chat_.SetLayout(CHAT_BUBBLES);
	chat_.FillProviders();

	InitDemoWorkspace();
	LoadAgentPreview();
	UpdateTitle();
}

PlaygroundWindow::~PlaygroundWindow()
{
	chat_.Shutdown();
}

void PlaygroundWindow::DockInit()
{
	log_.WhenRecord = [this](const AppLogRecord& record) { debug_tab_.AddRecord(record); };
	for(const AppLogRecord& record : log_.GetRecords())
		debug_tab_.AddRecord(record);

	InitDockers();			// 1. Register the dock controls.
	ResetDockLayout();		// 2. Apply the C++ default layout.
	CacheDefaultLayout();	// 3. Cache the default for tabs without saved layouts.
	InitRegistry();			// 4a. Load AppRegistry.
	LoadAppState();			// 4b. Restore the selected main tab.
	if(!LoadUserLayout()) {		// 4c. Restore this tab's dock layout, if present.
		Log("layout: using C++ default");
	}

	chat_.SetStore(AppendFileName(registry_.GetStateDir(), "conversations"));
	chat_.FillProviders();
	loaded_ = true;
	toolbar_.Set(THISBACK(UpdateToolBar));
	Log("Playground docking initialized");
}

void PlaygroundWindow::Close()
{
	if(loaded_) {
		SaveUserLayout();
		SaveAppState();
		registry_.Save();
		Log("registry: saved");
	}
	TopWindow::Close();
}

void PlaygroundWindow::MainMenu(Bar& bar)
{
	bar.Add("App", THISBACK(MenuApp));
	bar.Add("Edit", THISBACK(MenuEdit));
	bar.Add("View", THISBACK(MenuView));
	bar.Add("Windows", THISBACK(MenuWindows));
	bar.Add("Help", THISBACK(MenuHelp));
}

void PlaygroundWindow::MenuApp(Bar& bar)
{
	FileMenu(bar);
	bar.Separator();
	bar.Add("AI Accounts & Providers...", [this] { RunAiSetupModal(); });
	bar.Separator();
	bar.Add("Exit", [this] { Close(); }).Key(K_ALT_F4);
}

void PlaygroundWindow::FileMenu(Bar& bar)
{
	bar.Add("New Workspace", CtrlImg::new_doc(), THISBACK(NewWorkspace)).Key(K_CTRL_N);
	bar.Add("Open Workspace...", CtrlImg::open(), THISBACK(OpenWorkspace)).Key(K_CTRL_O);
	bar.Add("Save Workspace", CtrlImg::save(), THISBACK(SaveWorkspace)).Key(K_CTRL_S);
	bar.Add("Save Workspace As...", CtrlImg::save_as(), THISBACK(SaveWorkspaceAs));
}

void PlaygroundWindow::MenuEdit(Bar& bar)
{
	int tab = main_tabs_.Get();
	if(tab == 0)
		ToolBarAgents(bar);
	else if(tab == 1)
		ToolBarChat(bar);
	else
		ToolBarDebug(bar);
	bar.Separator();
	bar.Add("Add Folder", [this] {
		String name = "New Folder";
		if(EditText(name, "New Folder", "Folder Name:"))
			app.AddNode(app.GetSelectedNode(), name, 0);
	});
	bar.Add("Refresh Workspace", [this] { app.SyncTree(); }).Key(K_F5);
}

void PlaygroundWindow::MenuView(Bar& bar)
{
	bar.Add("Reset Dock Layout", [this] {
		ResetDockLayout();
		if(loaded_)
			SaveUserLayout();
	});
	bar.Separator();
	bar.Add("Manage Dock Layouts...", [this] { DockManager(); });
	bar.Add("Save Layout As...", THISBACK(SaveLayoutAs));
	bar.Separator();
	bar.Add("Show Workspace", [this] { SetDockVisible(workspace_dock_, true); });
}

void PlaygroundWindow::MenuWindows(Bar& bar)
{
	bar.Sub("Dock Windows", [this](Bar& sub) { DockWindowMenu(sub); });
}

void PlaygroundWindow::MenuHelp(Bar& bar)
{
	bar.Add("About SuperIntelligence", [this] {
		PromptOK("SuperIntelligence Playground\n\n"
		         "U++ workspace for LLM conversations and agent traces.\n"
		         "Agent cards shown as PREVIEW are synthetic examples.");
	});
}

void PlaygroundWindow::ToolBarAgents(Bar& bar)
{
	bar.Add("Scripted Agent Preview", CtrlImg::undo(), THISBACK(LoadAgentPreview));
	bar.Add("Clear Agents", CtrlImg::remove(), [this] {
		agents_.ClearAgents();
		Log("agent dashboard cleared");
	});
}

void PlaygroundWindow::ToolBarChat(Bar& bar)
{
	chat_.ToolBar(bar);
}

void PlaygroundWindow::ToolBarDebug(Bar& bar)
{
	bar.Add("Clear Log", CtrlImg::remove(), [this] { debug_tab_.Clear(); });
}

void PlaygroundWindow::UpdateToolBar(Bar& bar)
{
	int tab = main_tabs_.Get();
	if(tab == 0)
		ToolBarAgents(bar);
	else if(tab == 1)
		ToolBarChat(bar);
	else
		ToolBarDebug(bar);
}

void PlaygroundWindow::OnMainTabChanged()
{
	int next = main_tabs_.Get();
	if(!loaded_ || next == current_tab_)
		return;

	SaveUserLayout();
	current_tab_ = next;
	if(!LoadUserLayout())
		SetDefaultLayout();
	toolbar_.Set(THISBACK(UpdateToolBar));
	Log(Format("main tab changed to %s", main_tabs_.GetItem(next).GetText()));
}

void PlaygroundWindow::InitDockers()
{
	workspace_dock_.Title("Workspace").SizeHint(Size(380, 520));
	if(!registered_) {
		Register(workspace_dock_);
		registered_ = true;
	}
}

void PlaygroundWindow::ResetDockLayout()
{
	for(DockableCtrl* dock : GetDockableCtrls())
		DockWindow::Close(*dock);
	DockLeft(workspace_dock_);
	Log("layout: reset to C++ default");
}

void PlaygroundWindow::CacheDefaultLayout()
{
	StringStream output;
	SerializeWindow(output);
	default_layout_data_ = output.GetResult();
}

void PlaygroundWindow::SetDefaultLayout()
{
	if(default_layout_data_.IsEmpty())
		return;
	for(DockableCtrl* dock : GetDockableCtrls())
		DockWindow::Close(*dock);
	StringStream input(default_layout_data_);
	SerializeWindow(input);
}

void PlaygroundWindow::SetDockVisible(DockableCtrl& dock, bool visible)
{
	if(!IsOpen()) {
		dock.Show(visible);
		return;
	}
	if(visible) {
		if(dock.IsHidden())
			RestoreDockerPos(dock, false);
	}
	else if(!dock.IsHidden())
		DockWindow::Close(dock);
}

void PlaygroundWindow::InitRegistry()
{
	registry_.Vendor("OuluBSD").AppId("SuperIntelligence").Profile("default").SetLog(&log_);
	registry_.Load();
}

String PlaygroundWindow::TabLayoutKey(int tab)
{
	switch(tab) {
	case 1: return "dock.layout.chat";
	case 2: return "dock.layout.debug";
	default: return "dock.layout.agents";
	}
}

bool PlaygroundWindow::LoadUserLayout()
{
	String data;
	if(!registry_.LoadBlob(TabLayoutKey(current_tab_), data))
		return false;
	StringStream input(data);
	SerializeWindow(input);
	return true;
}

void PlaygroundWindow::SaveUserLayout()
{
	if(!IsOpen())
		return;
	StringStream output;
	SerializeWindow(output);
	registry_.SaveBlob(TabLayoutKey(current_tab_), output.GetResult());
}

void PlaygroundWindow::LoadAppState()
{
	PlaygroundAppState state;
	if(!registry_.LoadJson("app.state", state))
		return;

	int tab = -1;
	for(int i = 0; i < main_tabs_.GetCount(); i++) {
		if(main_tabs_.GetItem(i).GetText() == state.active_tab_name) {
			tab = i;
			break;
		}
	}
	if(tab < 0 && state.active_tab_index >= 0 && state.active_tab_index < main_tabs_.GetCount())
		tab = state.active_tab_index;
	if(tab >= 0) {
		main_tabs_.Set(tab);
		current_tab_ = tab;
	}
}

void PlaygroundWindow::SaveAppState()
{
	int tab = main_tabs_.Get();
	if(tab < 0 || tab >= main_tabs_.GetCount())
		return;
	PlaygroundAppState state;
	state.active_tab_name = main_tabs_.GetItem(tab).GetText();
	state.active_tab_index = tab;
	registry_.SaveJson("app.state", state);
}

void PlaygroundWindow::SaveLayoutAs()
{
	String name;
	if(EditText(name, "Save Layout", "Name:") && !name.IsEmpty())
		SaveLayout(name);
}

void PlaygroundWindow::NewWorkspace()
{
	app.NewTree("Playground");
	InitDemoWorkspace();
	UpdateTitle();
	status_.Set("Created a new Playground workspace.");
}

void PlaygroundWindow::OpenWorkspace()
{
	FileSel selector;
	selector.Type("VFS Workspace (*.json)", "*.json");
	selector.AllFilesType();
	if(selector.ExecuteOpen("Open Workspace")) {
		if(app.LoadTree(selector.Get())) {
			UpdateTitle();
			status_.Set("Loaded: " + selector.Get());
		}
		else
			Exclamation("Failed to load workspace from: " + selector.Get());
	}
}

void PlaygroundWindow::SaveWorkspace()
{
	if(app.current_file_path.IsEmpty()) {
		SaveWorkspaceAs();
		return;
	}
	if(app.SaveTree(app.current_file_path))
		status_.Set("Saved: " + app.current_file_path);
	else
		Exclamation("Failed to save workspace.");
}

void PlaygroundWindow::SaveWorkspaceAs()
{
	FileSel selector;
	selector.Type("VFS Workspace (*.json)", "*.json");
	selector.AllFilesType();
	if(selector.ExecuteSaveAs("Save Workspace As")) {
		String path = selector.Get();
		if(GetFileExt(path).IsEmpty())
			path << ".json";
		if(app.SaveTree(path)) {
			UpdateTitle();
			status_.Set("Saved: " + path);
		}
		else
			Exclamation("Failed to save workspace.");
	}
}

void PlaygroundWindow::UpdateTitle()
{
	String title = "SuperIntelligence Playground";
	if(!app.current_file_path.IsEmpty())
		title << " - " << GetFileName(app.current_file_path);
	else
		title << " - [Untitled workspace]";
	Title(title);
}

void PlaygroundWindow::LoadAgentPreview()
{
	agents_.ClearAgents();
	agents_.SetAgent("orchestrator", "Orchestrator", "PREVIEW", sAgentPreviewConversation(
		"Coordinate the task", "mgr_todo_next", "Selected the next open project task.",
		"Workers have been assigned fixed roles."));
	agents_.SetAgent("supervisor", "Supervisor", "PREVIEW", sAgentPreviewConversation(
		"Watch worker progress", "check_deadlines", "All scripted workers have time remaining.",
		"No worker or orchestrator is stalled."));
	agents_.SetAgent("planner", "Planner", "PREVIEW", sAgentPreviewConversation(
		"Refine the project plan", "mgr_todo_list", "Found three dependent implementation steps.",
		"The todo list is ready for the orchestrator."));
	agents_.SetAgent("worker-research", "Research worker", "PREVIEW", sAgentPreviewConversation(
		"Inspect the APIs", "read_api", "DockWindow, ConversationCtrl and VfsTreeApp are available.",
		"The workspace can host the VFS tree as a dock."));
	agents_.SetAgent("worker-implement", "Implementation worker", "PREVIEW", sAgentPreviewConversation(
		"Build the desktop shell", "edit_files", "The UI remains on the existing U++ control stack.",
		"The shell is ready for runtime integration."));
	Log("loaded scripted agent dashboard preview");
}

void PlaygroundWindow::Log(const String& message)
{
	APPLOG_INFO(log_, "Playground", message);
}

void PlaygroundWindow::InitDemoWorkspace()
{
	VfsValue& root = app.GetRoot();
	root.id = "Playground";

	hash_t completion_type = TypedStringHasher<CompletionThread>("Completion");
	hash_t chat_type = TypedStringHasher<ChatThread>("ChatAI");
	hash_t agent_team_th = TypedStringHasher<AgentTeamThread>("AgentTeamThread");

	app.AddNode(&root, "Text Completion", completion_type);
	if(root.sub.GetCount() > 0 && root.sub[0].ext) {
		CompletionThread* thread = dynamic_cast<CompletionThread*>(&*root.sub[0].ext);
		if(thread)
			thread->prompt = "Write a quick C++ function to compute fibonacci numbers:";
	}

	app.AddNode(&root, "General Chat", chat_type);
	if(root.sub.GetCount() > 1 && root.sub[1].ext) {
		ChatThread* thread = dynamic_cast<ChatThread*>(&*root.sub[1].ext);
		if(thread) {
			int user = thread->conversation.Add(-1, "user", "Hello AI!").id;
			thread->conversation.Add(user, "assistant", "Hello! How can I assist you today?");
		}
	}
	app.AddNode(&root, "Agent Team", agent_team_th);

	app.SyncTree();
}

void RunAiPlayground()
{
	PlaygroundWindow().Run();
}

END_UPP_NAMESPACE
