#include "Ctrl.h"
#include <mutex>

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

AgentPreviewCtrl::AgentPreviewCtrl()
{
	Add(dashboard.SizePos());
}

void AgentPreviewCtrl::Data()
{
	LoadPreview();
}

void AgentPreviewCtrl::LoadPreview()
{
	dashboard.ClearAgents();
	dashboard.SetAgent("orchestrator", "Orchestrator", "PREVIEW", sAgentPreviewConversation(
		"Coordinate the task", "mgr_todo_next", "Selected the next open project task.",
		"Workers have been assigned fixed roles."));
	dashboard.SetAgent("supervisor", "Supervisor", "PREVIEW", sAgentPreviewConversation(
		"Watch worker progress", "check_deadlines", "All scripted workers have time remaining.",
		"No worker or orchestrator is stalled."));
	dashboard.SetAgent("planner", "Planner", "PREVIEW", sAgentPreviewConversation(
		"Refine the project plan", "mgr_todo_list", "Found three dependent implementation steps.",
		"The todo list is ready for the orchestrator."));
	dashboard.SetAgent("worker-research", "Research worker", "PREVIEW", sAgentPreviewConversation(
		"Inspect the APIs", "read_api", "DockWindow, ConversationCtrl and VfsTreeApp are available.",
		"The workspace can host the VFS tree as a dock."));
	dashboard.SetAgent("worker-implement", "Implementation worker", "PREVIEW", sAgentPreviewConversation(
		"Build the desktop shell", "edit_files", "The UI remains on the existing U++ control stack.",
		"The shell is ready for runtime integration."));
}

struct PlaygroundLocalToolAccess {
	mutable std::mutex mutex;
	bool enabled = false;
	String workspace;
	ShellTool shell;
	FileReadTool file_read;
	FileWriteTool file_write;
	FileEditTool file_edit;
	ListDirTool list_dir;

	PlaygroundLocalToolAccess()
	{
		shell.timeout_seconds = 45;
	}

	String GetToolsJson()
	{
		std::lock_guard<std::mutex> lock(mutex);
		if(!enabled)
			return String();
		Vector<Tool*> tools = { &shell, &file_read, &file_write, &file_edit, &list_dir };
		return OpenAiCompatibleProvider::ToolsJson(tools);
	}

	String Run(const ToolCall& call, bool& ok, std::atomic<bool>& cancel)
	{
		String root;
		{
			std::lock_guard<std::mutex> lock(mutex);
			if(!enabled) {
				ok = false;
				return "Error: local shell access is disabled.";
			}
			root = workspace;
		}
		if(cancel.load()) {
			ok = false;
			return "Error: tool cancelled before execution.";
		}
		Value parsed = ParseJSON(call.arguments);
		if(!parsed.Is<ValueMap>()) {
			ok = false;
			return "Error: tool arguments must be a JSON object.";
		}
		ValueMap args = parsed;
		Tool* tool = nullptr;
		Vector<Tool*> tools = { &shell, &file_read, &file_write, &file_edit, &list_dir };
		for(Tool* candidate : tools) {
			if(call.name == candidate->GetName()) {
				tool = candidate;
				break;
			}
			for(const String& alias : candidate->GetAliases())
				if(call.name == alias) {
					tool = candidate;
					break;
				}
			if(tool)
				break;
		}
		if(!tool) {
			ok = false;
			return "Error: unknown local tool: " + call.name;
		}
		Value result = tool->ExecuteCancellable(args, root, &cancel);
		String output = AsString(result);
		ok = !output.StartsWith("Error:");
		return output;
	}
};

PlaygroundChatCtrl::PlaygroundChatCtrl()
	: local_tool_access_(std::make_shared<PlaygroundLocalToolAccess>())
{
	Add(chat.SizePos());
	chat.SetStore(String());
	chat.SetLayout(CHAT_BUBBLES);
	local_shell_button_.SetLabel("Enable Local Shell...");
	local_shell_button_.Tip("Opt in to explicit shell and file-tool calls for one conversation.");
	local_shell_button_.WhenAction = THISBACK(PromptLocalShellOptIn);
	chat.AddHeaderCtrl(local_shell_button_, Zx(162));
	chat.WhenProviders = [](Vector<AiProvider>& providers, String& default_id) {
		AiProviderManager& manager = AiManager();
		for(int i = 0; i < manager.GetCount(); i++) {
			AiProvider& provider = providers.Add(manager[i]);
			if(provider.id.IsEmpty())
				provider.id = Nvl(provider.name, Format("p%d", i + 1));
		}
		if(AiProvider* provider = manager.GetDefaultProvider())
			default_id = Nvl(provider->id, provider->name);
	};
	auto access = local_tool_access_;
	chat.WhenTools = [access](const Conversation&) { return access->GetToolsJson(); };
	chat.WhenToolCall = [access](const String&, const ToolCall& call, bool& ok, std::atomic<bool>& cancel) {
		return access->Run(call, ok, cancel);
	};
	chat.WhenOpen = [this] { DisableLocalShell(); };
	chat.FillProviders();
}

PlaygroundChatCtrl::~PlaygroundChatCtrl()
{
	DisableLocalShell();
}

void PlaygroundChatCtrl::Data()
{
	chat.FillProviders();
	chat.SetLayout(CHAT_BUBBLES);
}

void PlaygroundChatCtrl::SetStorePath(const String& path)
{
	if(store_path_ == path)
		return;
	DisableLocalShell();
	store_path_ = path;
	chat.SetStore(path);
	chat.FillProviders();
}

bool PlaygroundChatCtrl::ConfigureLocalShell(const String& workspace, bool user_confirmed)
{
	if(!user_confirmed || !DirectoryExists(workspace))
		return false;
	{
		std::lock_guard<std::mutex> lock(local_tool_access_->mutex);
		local_tool_access_->workspace = workspace;
		local_tool_access_->enabled = true;
	}
	local_shell_button_.SetLabel("Disable Local Shell");
	chat.SetStatus("Local shell enabled for this conversation; host access is not sandboxed.");
	return true;
}

void PlaygroundChatCtrl::DisableLocalShell()
{
	if(!local_tool_access_)
		return;
	bool was_enabled = false;
	{
		std::lock_guard<std::mutex> lock(local_tool_access_->mutex);
		was_enabled = local_tool_access_->enabled;
		local_tool_access_->enabled = false;
		local_tool_access_->workspace.Clear();
	}
	if(was_enabled)
		chat.Stop();
	local_shell_button_.SetLabel("Enable Local Shell...");
}

bool PlaygroundChatCtrl::IsLocalShellEnabled() const
{
	std::lock_guard<std::mutex> lock(local_tool_access_->mutex);
	return local_tool_access_->enabled;
}

void PlaygroundChatCtrl::PromptLocalShellOptIn()
{
	if(IsLocalShellEnabled()) {
		DisableLocalShell();
		chat.SetStatus("Local shell disabled.");
		return;
	}
	TopWindow dialog;
	dialog.Title("Enable Local Shell Access").SetRect(0, 0, Zx(620), Zy(250));
	Label notice, workspace_label;
	EditString workspace;
	Option confirm;
	Button browse, enable, cancel;
	notice.SetText("Shell commands and file tools run as your operating-system user. "
	               "They can access files outside the selected working directory; this is not a sandbox.");
	workspace_label.SetText("Initial working directory");
	workspace.SetData(GetCurrentDirectory());
	confirm.SetLabel("I understand and explicitly enable host shell access for this conversation.");
	browse.SetLabel("Browse...");
	enable.SetLabel("Enable Local Shell");
	cancel.SetLabel("Cancel");
	dialog.Add(notice.HSizePosZ(12, 12).TopPosZ(14, 52));
	dialog.Add(workspace_label.LeftPosZ(12, 164).TopPosZ(78, 24));
	dialog.Add(workspace.HSizePosZ(182, 104).TopPosZ(78, 24));
	dialog.Add(browse.RightPosZ(12, 82).TopPosZ(78, 24));
	dialog.Add(confirm.HSizePosZ(12, 12).TopPosZ(118, 28));
	dialog.Add(enable.RightPosZ(104, 92).BottomPosZ(10, 28));
	dialog.Add(cancel.RightPosZ(12, 82).BottomPosZ(10, 28));
	browse.WhenAction = [&] {
		FileSel select;
		if(select.ExecuteSelectDir("Choose Local Shell Working Directory"))
			workspace.SetData(select.Get());
	};
	enable.Ok();
	cancel.Cancel();
	if(dialog.Execute() != IDOK)
		return;
	if(!confirm) {
		PromptOK("Explicitly confirm host shell access before enabling local tools.");
		return;
	}
	String selected = TrimBoth(~workspace);
	if(!ConfigureLocalShell(selected, true)) {
		PromptOK("Select an existing working directory first.");
		return;
	}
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

void PlaygroundDebugLog::Data()
{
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

struct AgentSessionsCtrl::Pane : ParentCtrl {
	AgentSessionsCtrl* owner = nullptr;
	AgentSessionRuntime* runtime = nullptr;
	String id;
	AgentSessionInfo info;
	Conversation conversation;
	Label title;
	Label status;
	ConversationView view;
	DocEdit composer;
	Button send;
	Button pause_resume;
	Button approve;

	explicit Pane(AgentSessionsCtrl* owner_, AgentSessionRuntime* runtime_)
		: owner(owner_), runtime(runtime_)
	{
		SetFrame(BlackFrame());
		Add(title.LeftPosZ(8, 320).TopPosZ(5, 20));
		Add(status.RightPosZ(8, 250).TopPosZ(5, 20));
		Add(view.HSizePosZ(6, 6).VSizePosZ(30, 112));
		view.SetLayout(CHAT_TERMINAL);
		view.SetEmptyText("Type a task below. This agent has no fixed team role.");
		Add(composer.HSizePosZ(6, 6).BottomPosZ(38, 68));
		composer.SetFont(Monospace(12));
		Add(send.RightPosZ(6, 82).BottomPosZ(6, 26));
		Add(pause_resume.RightPosZ(96, 88).BottomPosZ(6, 26));
		Add(approve.LeftPosZ(6, 150).BottomPosZ(6, 26));
		send.SetLabel("Send");
		pause_resume.SetLabel("Stop");
		approve.SetLabel("Approve queued");
		send.WhenAction = [=] {
			if(!owner || !runtime)
				return;
			if(owner->SubmitPrompt(id, ~composer))
				composer.Clear();
		};
		pause_resume.WhenAction = [=] {
			if(!runtime)
				return;
			if(info.status == "stopping") {
				PromptOK("Wait for the current model or shell operation to stop before resuming.");
				return;
			}
			String error;
			if(info.status == "paused") {
				bool approve_pending = false;
				if(info.needs_review)
					approve_pending = PromptYesNo("Pending messages may have been interrupted. Resume and deliver the reviewed queue?");
				if(!runtime->Resume(id, approve_pending, error))
					PromptOK(error);
			}
			else if(!runtime->Pause(id, error))
				PromptOK(error);
		};
		approve.WhenAction = [=] {
			if(!runtime)
				return;
			for(const AgentPendingMessage& message : info.pending_messages) {
				if(!message.rate_limited && !message.needs_review)
					continue;
				String error;
				if(runtime->ApprovePending(id, message.id, false, error))
					return;
				if(error.Find("one-shot override") >= 0 && PromptYesNo(error + "\nOverride this one message?")) {
					if(!runtime->ApprovePending(id, message.id, true, error))
						PromptOK(error);
					return;
				}
				if(error.Find("one-shot override") < 0)
					PromptOK(error);
				return;
			}
			PromptOK("There are no messages awaiting approval.");
		};
	}

	void SetData(const AgentSessionInfo& next, const Conversation& snapshot)
	{
		id = next.id;
		info = next;
		conversation = snapshot;
		title.SetText(next.name + "  [" + next.id + "]");
		String state = next.status;
		if(next.pending_messages.GetCount())
			state << " | queued " << next.pending_messages.GetCount();
		if(next.needs_review)
			state << " | review needed";
		status.SetText(state);
		view.SetConversation(&conversation);
		view.SetLayout(CHAT_TERMINAL);
		view.Rebuild();
		pause_resume.SetLabel(next.status == "stopping" ? "Stopping..." :
		                      next.status == "paused" ? "Resume" : "Stop");
		pause_resume.Enable(next.status != "stopping");
		approve.Show(next.needs_review || next.status == "rate limited");
		Refresh();
	}

	void Layout() override
	{
		ParentCtrl::Layout();
	}

	void Paint(Draw& draw) override
	{
		draw.DrawRect(GetSize(), SColorPaper());
		draw.DrawRect(0, 28, GetSize().cx, 1, SColorShadow());
	}
};

AgentSessionsCtrl::AgentSessionsCtrl()
{
	add_agent_.SetLabel("New Agent");
	add_agent_.WhenAction = THISBACK(CreateAgent);
	Add(add_agent_.TopPosZ(4, 24).LeftPosZ(6, 110));
	import_agent_.SetLabel("Import SweAgentCli...");
	import_agent_.WhenAction = THISBACK(ImportAgent);
	Add(import_agent_.TopPosZ(4, 24).LeftPosZ(122, 160));
	rate_limits_button_.SetLabel("Message Limits...");
	rate_limits_button_.WhenAction = THISBACK(ConfigureRateLimits);
	Add(rate_limits_button_.TopPosZ(4, 24).RightPosZ(8, 145));
	Add(empty_.VSizePosZ(36, 0).HSizePos());
	empty_.SetText("No neutral agent sessions yet. Create an agent to start a chat.");
	empty_.SetAlign(ALIGN_CENTER);
	Add(scroll_.RightPosZ(0, 14).VSizePosZ(34, 0));
	scroll_.SetLine(Zy(80));
	scroll_.WhenScroll = THISBACK(PositionPanes);
	Layout();
}

AgentSessionsCtrl::~AgentSessionsCtrl()
{
	alive_->store(false);
}

void AgentSessionsCtrl::Data()
{
	Refresh();
}

void AgentSessionsCtrl::SetRuntime(AgentSessionRuntime* runtime)
{
	if(runtime_ == runtime)
		return;
	runtime_ = runtime;
	if(runtime_) {
		std::weak_ptr<std::atomic<bool>> guard = alive_;
		runtime_->WhenChanged = [this, guard](const String&) {
			std::shared_ptr<std::atomic<bool>> active = guard.lock();
			if(!active || !active->load())
				return;
			PostCallback([this, guard] {
				std::shared_ptr<std::atomic<bool>> active = guard.lock();
				if(active && active->load())
					Refresh();
			});
		};
	}
	Refresh();
}

void AgentSessionsCtrl::Refresh()
{
	if(!runtime_) {
		empty_.Show();
		Layout();
		return;
	}
	Vector<AgentSessionInfo> sessions = runtime_->List();
	for(int i = (int)panes_.size() - 1; i >= 0; i--) {
		bool found = false;
		for(const AgentSessionInfo& info : sessions)
			found |= panes_[i]->id == info.id;
		if(!found) {
			RemoveChild(panes_[i].get());
			panes_.erase(panes_.begin() + i);
		}
	}
	for(const AgentSessionInfo& info : sessions) {
		Pane* pane = nullptr;
		for(const std::unique_ptr<Pane>& item : panes_)
			if(item->id == info.id) {
				pane = item.get();
				break;
			}
		if(!pane) {
			std::unique_ptr<Pane> item = std::make_unique<Pane>(this, runtime_);
			pane = item.get();
			panes_.push_back(std::move(item));
			Add(*pane);
		}
		Conversation snapshot;
		runtime_->GetConversation(info.id, snapshot);
		pane->SetData(info, snapshot);
	}
	empty_.Show(panes_.empty());
	Layout();
}

void AgentSessionsCtrl::Layout()
{
	Size size = GetSize();
	add_agent_.SetRect(Zx(6), Zy(4), Zx(110), Zy(24));
	import_agent_.SetRect(Zx(122), Zy(4), Zx(160), Zy(24));
	rate_limits_button_.SetRect(max(Zx(120), GetSize().cx - Zx(153)), Zy(4), Zx(145), Zy(24));
	empty_.SetRect(0, Zy(34), size.cx, max(0, size.cy - Zy(34)));
	if(panes_.empty()) {
		scroll_.Hide();
		scroll_.SetTotal(0);
		scroll_.SetPage(size.cy);
		return;
	}
	gap_ = Zx(8);
	scroll_width_ = Zx(14);
	int min_width = Zx(440);
	int min_height = Zy(370);
	int width = max(0, size.cx);
	int rows = 1;
	auto grid = [&](int cx) {
		columns_ = max(1, min(4, (cx + gap_) / (min_width + gap_)));
		rows = (panes_.size() + columns_ - 1) / columns_;
	};
	grid(width);
	int fit_height = rows ? (size.cy - Zy(34) - gap_ * (rows - 1)) / rows : size.cy;
	bool needs_scroll = fit_height < min_height;
	if(needs_scroll) {
		width = max(0, width - scroll_width_);
		grid(width);
		pane_height_ = min_height;
	}
	else
		pane_height_ = max(0, fit_height);
	pane_width_ = columns_ ? (width - gap_ * (columns_ - 1)) / columns_ : width;
	content_height_ = rows * pane_height_ + gap_ * (rows - 1);
	scroll_.Show(needs_scroll);
	scroll_.SetTotal(content_height_);
	scroll_.SetPage(max(0, size.cy - Zy(34)));
	scroll_.SetLine(max(1, pane_height_ / 4));
	PositionPanes();
}

void AgentSessionsCtrl::PositionPanes()
{
	int offset = scroll_.IsShown() ? scroll_.Get() : 0;
	for(int i = 0; i < (int)panes_.size(); i++) {
		int col = i % columns_;
		int row = i / columns_;
		int x = col * (pane_width_ + gap_);
		int y = Zy(34) + row * (pane_height_ + gap_) - offset;
		panes_[i]->SetRect(x, y, pane_width_, pane_height_);
		panes_[i]->Layout();
	}
	if(scroll_.IsShown())
		scroll_.SetRect(max(0, GetSize().cx - scroll_width_), Zy(34), scroll_width_,
		                max(0, GetSize().cy - Zy(34)));
}

void AgentSessionsCtrl::CreateAgent()
{
	if(!runtime_) {
		PromptOK("Agent session runtime is unavailable.");
		return;
	}
	if(!runtime_->IsBrokerReady()) {
		PromptOK("Local agent-message broker is unavailable. Close the other Playground instance first.");
		return;
	}
	OpenAiCompatibleProvider defaults;
	String name, workspace = GetCurrentDirectory(), endpoint = defaults.endpoint;
	String model = GetEnv("OPENROUTER_MODEL"), key_reference;
	if(AiProvider* provider = AiManager().GetDefaultProvider()) {
		endpoint = provider->GetChatEndpoint();
		if(model.IsEmpty())
			model = provider->model;
		if(provider->api_key.StartsWith("${"))
			key_reference = provider->api_key;
	}
	if(model.IsEmpty()) {
		Vector<String> models = defaults.GetAllowedModels();
		if(!models.IsEmpty())
			model = models[0];
	}
	TopWindow dialog;
	dialog.Title("New Neutral Agent").Sizeable().SetRect(0, 0, Zx(650), Zy(360));
	Label name_label, workspace_label, endpoint_label, model_label, key_label, warning;
	EditString name_edit, workspace_edit, endpoint_edit, model_edit, key_edit;
	Button browse, create, cancel;
	Option approve;
	name_label.SetText("Agent name");
	workspace_label.SetText("Workspace");
	endpoint_label.SetText("OpenAI-compatible endpoint");
	model_label.SetText("Model");
	key_label.SetText("API key reference (optional)");
	warning.SetText("Shell and file tools can access the host; the workspace is not a sandbox.");
	name_edit.SetText("Agent " + AsString(runtime_->List().GetCount() + 1));
	workspace_edit.SetText(workspace);
	endpoint_edit.SetText(endpoint);
	model_edit.SetText(model);
	key_edit.SetText(key_reference);
	approve.SetLabel("I approve shell and file-tool access to the selected workspace.");
	browse.SetLabel("Browse...");
	create.SetLabel("Create");
	cancel.SetLabel("Cancel");
	dialog.Add(name_label.LeftPosZ(12, 118).TopPosZ(14, 24));
	dialog.Add(name_edit.HSizePosZ(138, 12).TopPosZ(14, 24));
	dialog.Add(workspace_label.LeftPosZ(12, 118).TopPosZ(48, 24));
	dialog.Add(workspace_edit.HSizePosZ(138, 100).TopPosZ(48, 24));
	dialog.Add(browse.RightPosZ(12, 82).TopPosZ(48, 24));
	dialog.Add(endpoint_label.LeftPosZ(12, 118).TopPosZ(82, 24));
	dialog.Add(endpoint_edit.HSizePosZ(138, 12).TopPosZ(82, 24));
	dialog.Add(model_label.LeftPosZ(12, 118).TopPosZ(116, 24));
	dialog.Add(model_edit.HSizePosZ(138, 12).TopPosZ(116, 24));
	dialog.Add(key_label.LeftPosZ(12, 118).TopPosZ(150, 24));
	dialog.Add(key_edit.HSizePosZ(138, 12).TopPosZ(150, 24));
	dialog.Add(approve.LeftPosZ(138, 480).TopPosZ(190, 24));
	dialog.Add(warning.HSizePosZ(12, 12).TopPosZ(224, 36));
	dialog.Add(create.RightPosZ(100, 82).BottomPosZ(10, 26));
	dialog.Add(cancel.RightPosZ(12, 82).BottomPosZ(10, 26));
	browse.WhenAction = [&] {
		FileSel select;
		if(select.ExecuteSelectDir("Select Agent Workspace"))
			workspace_edit.SetData(select.Get());
	};
	create.Ok();
	cancel.Cancel();
	if(dialog.Execute() != IDOK)
		return;
	if(!approve) {
		PromptOK("Approve the workspace and host tool access before creating an agent.");
		return;
	}
	AgentConfig config;
	config.workspace_dir = ~workspace_edit;
	config.provider_endpoint = ~endpoint_edit;
	config.api_key = ~key_edit;
	config.model_name = ~model_edit;
	config.max_steps = 20;
	config.tool_timeout_secs = 45;
	String id, error;
	if(!runtime_->Create(~name_edit, config, id, error)) {
		PromptOK(error);
		return;
	}
	Refresh();
}

void AgentSessionsCtrl::ConfigureRateLimits()
{
	if(!runtime_)
		return;
	AgentMessageRateLimits limits = runtime_->GetRateLimits();
	TopWindow dialog;
	dialog.Title("Agent Pair Message Limits").SetRect(0, 0, Zx(470), Zy(265));
	Label minute_label, five_label, hour_label, six_label, note;
	EditIntSpin minute, five, hour, six;
	Button ok, cancel;
	minute_label.SetText("Messages per minute");
	five_label.SetText("Messages per 5 minutes");
	hour_label.SetText("Messages per hour");
	six_label.SetText("Messages per 6 hours");
	note.SetText("Agent-pair limits combine both directions; user messages are excluded.");
	minute.MinMax(1, 100000) <<= limits.per_minute;
	five.MinMax(1, 100000) <<= limits.per_five_minutes;
	hour.MinMax(1, 100000) <<= limits.per_hour;
	six.MinMax(1, 100000) <<= limits.per_six_hours;
	dialog.Add(minute_label.LeftPosZ(12, 210).TopPosZ(14, 24));
	dialog.Add(minute.RightPosZ(16, 100).TopPosZ(14, 24));
	dialog.Add(five_label.LeftPosZ(12, 210).TopPosZ(46, 24));
	dialog.Add(five.RightPosZ(16, 100).TopPosZ(46, 24));
	dialog.Add(hour_label.LeftPosZ(12, 210).TopPosZ(78, 24));
	dialog.Add(hour.RightPosZ(16, 100).TopPosZ(78, 24));
	dialog.Add(six_label.LeftPosZ(12, 210).TopPosZ(110, 24));
	dialog.Add(six.RightPosZ(16, 100).TopPosZ(110, 24));
	dialog.Add(note.HSizePosZ(12, 12).TopPosZ(150, 34));
	ok.SetLabel("Save");
	cancel.SetLabel("Cancel");
	dialog.Add(ok.RightPosZ(118, 82).BottomPosZ(10, 26));
	dialog.Add(cancel.RightPosZ(16, 82).BottomPosZ(10, 26));
	ok.Ok();
	cancel.Cancel();
	if(dialog.Execute() != IDOK)
		return;
	limits.per_minute = minute.GetData();
	limits.per_five_minutes = five.GetData();
	limits.per_hour = hour.GetData();
	limits.per_six_hours = six.GetData();
	runtime_->SetRateLimits(limits);
}

void AgentSessionsCtrl::ImportAgent()
{
	if(!runtime_ || !runtime_->IsBrokerReady()) {
		PromptOK("Local agent-message broker is unavailable.");
		return;
	}
	OpenAiCompatibleProvider defaults;
	String name = "Imported Agent";
	String session_id, workspace = GetCurrentDirectory();
	String endpoint = defaults.endpoint;
	String model = GetEnv("OPENROUTER_MODEL"), key_reference;
	if(AiProvider* provider = AiManager().GetDefaultProvider()) {
		endpoint = provider->GetChatEndpoint();
		if(model.IsEmpty())
			model = provider->model;
		if(provider->api_key.StartsWith("${"))
			key_reference = provider->api_key;
	}
	if(model.IsEmpty()) {
		Vector<String> models = defaults.GetAllowedModels();
		if(!models.IsEmpty())
			model = models[0];
	}
	TopWindow dialog;
	dialog.Title("Import SweAgentCli Session").SetRect(0, 0, Zx(700), Zy(375));
	Label name_label, id_label, workspace_label, endpoint_label, model_label, key_label, warning;
	EditString name_edit, id_edit, workspace_edit, endpoint_edit, model_edit, key_edit;
	Button browse, import, cancel;
	Option approve;
	name_label.SetText("Agent name");
	id_label.SetText("Existing session ID");
	workspace_label.SetText("SweAgentCli workspace");
	endpoint_label.SetText("OpenAI-compatible endpoint");
	model_label.SetText("Model");
	key_label.SetText("API key reference (optional)");
	warning.SetText("Close SweAgentCli first. Older CLI processes cannot be detected or locked; the workspace is not a sandbox.");
	name_edit.SetData(name);
	workspace_edit.SetData(workspace);
	endpoint_edit.SetData(endpoint);
	model_edit.SetData(model);
	key_edit.SetData(key_reference);
	approve.SetLabel("I confirm no CLI process is using this session and approve shell/file tools.");
	browse.SetLabel("Browse...");
	import.SetLabel("Import");
	cancel.SetLabel("Cancel");
	dialog.Add(name_label.LeftPosZ(12, 118).TopPosZ(12, 24));
	dialog.Add(name_edit.HSizePosZ(138, 12).TopPosZ(12, 24));
	dialog.Add(id_label.LeftPosZ(12, 118).TopPosZ(44, 24));
	dialog.Add(id_edit.HSizePosZ(138, 12).TopPosZ(44, 24));
	dialog.Add(workspace_label.LeftPosZ(12, 118).TopPosZ(76, 24));
	dialog.Add(workspace_edit.HSizePosZ(138, 100).TopPosZ(76, 24));
	dialog.Add(browse.RightPosZ(12, 82).TopPosZ(76, 24));
	dialog.Add(endpoint_label.LeftPosZ(12, 118).TopPosZ(108, 24));
	dialog.Add(endpoint_edit.HSizePosZ(138, 12).TopPosZ(108, 24));
	dialog.Add(model_label.LeftPosZ(12, 118).TopPosZ(140, 24));
	dialog.Add(model_edit.HSizePosZ(138, 12).TopPosZ(140, 24));
	dialog.Add(key_label.LeftPosZ(12, 118).TopPosZ(172, 24));
	dialog.Add(key_edit.HSizePosZ(138, 12).TopPosZ(172, 24));
	dialog.Add(approve.LeftPosZ(138, 530).TopPosZ(206, 24));
	dialog.Add(warning.HSizePosZ(12, 12).TopPosZ(238, 50));
	dialog.Add(import.RightPosZ(102, 82).BottomPosZ(10, 26));
	dialog.Add(cancel.RightPosZ(12, 82).BottomPosZ(10, 26));
	browse.WhenAction = [&] {
		FileSel select;
		if(select.ExecuteSelectDir("Select SweAgentCli Workspace"))
			workspace_edit.SetData(select.Get());
	};
	import.Ok();
	cancel.Cancel();
	if(dialog.Execute() != IDOK)
		return;
	if(!approve) {
		PromptOK("Confirm the workspace and that SweAgentCli is not using the selected session.");
		return;
	}
	AgentConfig config;
	config.workspace_dir = workspace_edit.GetData();
	config.provider_endpoint = endpoint_edit.GetData();
	config.api_key = key_edit.GetData();
	config.model_name = model_edit.GetData();
	config.max_steps = 20;
	config.tool_timeout_secs = 45;
	String imported_id, error;
	if(!runtime_->Import(name_edit.GetData(), id_edit.GetData(), config, imported_id, error)) {
		PromptOK(error);
		return;
	}
	Refresh();
}

bool AgentSessionsCtrl::SubmitPrompt(const String& id, const String& raw_text)
{
	if(!runtime_)
		return false;
	String text = TrimBoth(raw_text);
	if(text.IsEmpty())
		return true;
	int space = text.Find(' ');
	String command = space < 0 ? text : text.Left(space);
	String argument = space < 0 ? String() : TrimBoth(text.Mid(space + 1));
	AgentSessionInfo info;
	if(command == "/help") {
		PromptOK("/help  Show local REPL commands\n"
		         "/stats  Show session and usage\n"
	         "/tools  List available tools\n"
	         "/model [name]  Show or change this agent's model\n"
	         "/session [id]  Focus this or another agent chat\n"
		         "/sessions  List agent chats");
		return true;
	}
	if(command == "/sessions") {
		String list;
		for(const AgentSessionInfo& item : runtime_->List())
			list << item.name << "  " << item.id << "  " << item.status << "\n";
		PromptOK(list.IsEmpty() ? "No agent sessions." : list);
		return true;
	}
	if(command == "/session") {
		if(argument.IsEmpty())
			PromptOK("Current session: " + id);
		else
			FocusSession(argument);
		return true;
	}
	if(command == "/tools") {
		PromptOK("shell\nfile_read\nfile_write\nfile_edit\nlist_dir");
		return true;
	}
	if(command == "/stats") {
		if(!runtime_->GetInfo(id, info)) {
			PromptOK("Session not found.");
			return true;
		}
		PromptOK("Agent: " + info.name + "\nID: " + info.id + "\nStatus: " + info.status +
		         "\nModel: " + info.model_name + "\nWorkspace: " + info.workspace_dir +
		         "\nPending messages: " + AsString(info.pending_messages.GetCount()) +
			         "\n" + info.usage_report);
		return true;
	}
	if(command == "/model") {
		if(!argument.IsEmpty()) {
			String error;
			if(!runtime_->SetModel(id, argument, error))
				PromptOK(error);
			else
				Refresh();
		}
		else if(runtime_->GetInfo(id, info))
			PromptOK("Current model: " + info.model_name);
		return true;
	}
	String error;
	if(!runtime_->Send(id, text, error)) {
		PromptOK(error);
		return false;
	}
	return true;
}

void AgentSessionsCtrl::FocusSession(const String& id)
{
	for(int i = 0; i < (int)panes_.size(); i++) {
		if(panes_[i]->id != id)
			continue;
		int row = i / columns_;
		int top = row * (pane_height_ + gap_);
		if(scroll_.IsShown())
			scroll_.Set(top);
		PositionPanes();
		panes_[i]->composer.SetFocus();
		return;
	}
	PromptOK("Agent session not found: " + id);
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

	VfsValueExtFactory::Register<AgentPreviewThread>("AgentPreview", VFSEXT_COMPONENT, "agent_preview", "GUI Widget Demos");
	VfsValueExtFactory::RegisterCtrl<AgentPreviewThread, AgentPreviewCtrl>("AgentPreviewCtrl");

	VfsValueExtFactory::Register<PlaygroundChatThread>("PlaygroundChat", VFSEXT_COMPONENT, "playground_chat", "AI Models");
	VfsValueExtFactory::RegisterCtrl<PlaygroundChatThread, PlaygroundChatCtrl>("PlaygroundChatCtrl");

	VfsValueExtFactory::Register<PlaygroundDebugThread>("PlaygroundDebug", VFSEXT_COMPONENT, "playground_debug", "System");
	VfsValueExtFactory::RegisterCtrl<PlaygroundDebugThread, PlaygroundDebugLog>("PlaygroundDebugLog");

	VfsValueExtFactory::Register<AgentSessionsThread>("AgentSessions", VFSEXT_COMPONENT, "agent_sessions", "AI Models");
	VfsValueExtFactory::RegisterCtrl<AgentSessionsThread, AgentSessionsCtrl>("AgentSessionsCtrl");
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
	toolbar_spacer_.NoWantFocus();
	toolbar_.Set(THISBACK(UpdateToolBar));
	Add(status_.BottomPos(0, Ctrl::STDSIZE));

	app.UseExternalPanes();
	workspace_dock_.Add(app.tree.SizePos());
	Add(app.right_pane.SizePos());
	workspace_dock_.Title("Workspace").SizeHint(Size(360, 600));
	workspace_dock_.AllowDockLeft().AllowDockTop(false).AllowDockRight(false).AllowDockBottom(false);
	app.WhenTreeChanged = THISBACK(UpdateTitle);
	app.WhenNodeSelected = THISBACK(OnNodeSelected);

	InitRegistry();
	InitDemoWorkspace();
	UpdateTitle();
}

PlaygroundWindow::~PlaygroundWindow()
{
	ui_alive_->store(false);
}

void PlaygroundWindow::DockInit()
{
	std::weak_ptr<std::atomic<bool>> guard = ui_alive_;
	log_.WhenRecord = [this, guard](const AppLogRecord& record) {
		AppLogRecord copy = record;
		PostCallback([this, guard, copy] {
			std::shared_ptr<std::atomic<bool>> alive = guard.lock();
			if(alive && alive->load() && active_debug_)
				active_debug_->AddRecord(copy);
		});
	};

	InitDockers();			// 1. Register the dock controls.
	ResetDockLayout();		// 2. Apply the C++ default layout.
	CacheDefaultLayout();	// 3. Cache the default for tabs without saved layouts.
	LoadAppState();			// 4b. Restore the selected VFS view.
	if(!LoadUserLayout()) {		// 4c. Restore the main DockWindow layout, if present.
		Log("layout: using C++ default");
	}
	app.SyncTree();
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
	sessions_.Shutdown();
	TopWindow::Close();
}

bool PlaygroundWindow::HasWorkspacePanesInCorrectAreas()
{
	return workspace_dock_.IsDocked() && workspace_dock_.GetDockAlign() == DOCK_LEFT &&
	       static_cast<Ctrl&>(app.tree).GetParent() == &workspace_dock_ && app.right_pane.GetParent() == this &&
	       app.right_pane.GetSize().cx > Zx(200) && app.right_pane.GetSize().cy > Zy(200) &&
	       workspace_dock_.GetSize().cx < GetSize().cx * 3 / 4 &&
	       toolbar_.IsShown() && toolbar_.GetSize().cy >= ToolBar::GetStdHeight() &&
	       (!app.GetActiveCtrl() || app.GetActiveCtrl()->GetParent() == &app.right_pane);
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
	UpdateToolBar(bar);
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
	bar.Add("Reset Workspace Layout", [this] {
		ResetDockLayout();
		if(loaded_)
			SaveUserLayout();
	});
}

void PlaygroundWindow::MenuWindows(Bar& bar)
{
	bar.Sub("Dock Windows", [this](Bar& sub) { DockWindowMenu(sub); });
}

void PlaygroundWindow::MenuHelp(Bar& bar)
{
	bar.Add("About SuperIntelligence", [this] {
		PromptOK("SuperIntelligence Playground\n\n"
	         "U++ workspace for LLM conversations and agent sessions.\n"
	         "Agent cards shown as PREVIEW are synthetic examples.");
	});
}

void PlaygroundWindow::UpdateToolBar(Bar& bar)
{
	if(auto *preview = dynamic_cast<AgentPreviewCtrl*>(app.GetActiveCtrl())) {
		bar.Add("Reload Preview", CtrlImg::undo(), [preview] { preview->LoadPreview(); });
		bar.Add("Clear Agents", CtrlImg::remove(), [preview] { preview->dashboard.ClearAgents(); });
	}
	else if(auto *chat = dynamic_cast<PlaygroundChatCtrl*>(app.GetActiveCtrl()))
		chat->chat.ToolBar(bar);
	else if(auto *debug = dynamic_cast<PlaygroundDebugLog*>(app.GetActiveCtrl())) {
		bar.Add("Clear Log", CtrlImg::remove(), [this, debug] {
			log_.Clear();
			debug->Clear();
		});
	}
	if(&bar == &toolbar_)
		bar.Add(toolbar_spacer_);
}

void PlaygroundWindow::OnNodeSelected(VfsValue& node)
{
	active_debug_ = dynamic_cast<PlaygroundDebugLog*>(app.GetActiveCtrl());
	if(active_debug_) {
		active_debug_->Clear();
		for(const AppLogRecord& record : log_.GetRecords())
			active_debug_->AddRecord(record);
	}
	if(auto *chat = dynamic_cast<PlaygroundChatCtrl*>(app.GetActiveCtrl()))
		chat->SetStorePath(AppendFileName(registry_.GetStateDir(), "conversations"));
	if(auto *sessions = dynamic_cast<AgentSessionsCtrl*>(app.GetActiveCtrl()))
		sessions->SetRuntime(&sessions_);
	status_.Set(node.id + (node.type_hash ? " (" + Format("0x%X", (int64)node.type_hash) + ")" : ""));
	toolbar_.Set(THISBACK(UpdateToolBar));
	Log(Format("selected VFS view: %s", node.id));
}

void PlaygroundWindow::InitDockers()
{
	if(!registered_) {
		Register(workspace_dock_);
		registered_ = true;
	}
	WindowButtons(false, false, false);
}

void PlaygroundWindow::ResetDockLayout()
{
	LockLayout(false);
	for(DockableCtrl* docker : GetDockableCtrls())
		DockWindow::Close(*docker);
	DockLeft(workspace_dock_);
	LockLayout(true);
	ShowLockedHandles(true);
}

void PlaygroundWindow::CacheDefaultLayout()
{
	StringStream output;
	SerializeWindow(output);
	default_layout_data_ = output.GetResult();
}

void PlaygroundWindow::SetDefaultLayout()
{
	if(default_layout_data_.IsEmpty()) {
		ResetDockLayout();
		return;
	}
	StringStream input(default_layout_data_);
	SerializeWindow(input);
}

void PlaygroundWindow::InitRegistry()
{
	registry_.Vendor("OuluBSD").AppId("SuperIntelligence").Profile("default").SetLog(&log_);
	registry_.Load();
}

String PlaygroundWindow::TabLayoutKey(int tab)
{
	(void)tab;
	return "dock.layout.workspace.tree.v2";
}

bool PlaygroundWindow::LoadUserLayout()
{
	String data;
	if(!registry_.LoadBlob(TabLayoutKey(0), data))
		return false;
	StringStream input(data);
	SerializeWindow(input);
	if(workspace_dock_.IsDocked() && workspace_dock_.GetDockAlign() == DOCK_LEFT)
		return true;
	SetDefaultLayout();
	return false;
}

void PlaygroundWindow::SaveUserLayout()
{
	if(!IsOpen())
		return;
	StringStream output;
	SerializeWindow(output);
	registry_.SaveBlob(TabLayoutKey(0), output.GetResult());
}

void PlaygroundWindow::LoadAppState()
{
	PlaygroundAppState state;
	if(!registry_.LoadJson("app.state", state))
		return;

	String node_id = state.active_node_id;
	if(node_id.IsEmpty()) {
		if(state.active_tab_name == "Chat" || state.active_tab_index == 1)
			node_id = "Chat";
		else if(state.active_tab_name == "Debug" || state.active_tab_index == 2)
			node_id = "Debug";
		else
			node_id = "Agents Preview";
	}
	for(int i = 0; i < app.tree_nodes.GetCount(); i++) {
		if(app.tree_nodes[i] && app.tree_nodes[i]->id == node_id) {
			app.tree.SetCursor(i);
			return;
		}
	}
	if(node_id == "Agents Preview")
		for(int i = 0; i < app.tree_nodes.GetCount(); i++)
			if(app.tree_nodes[i] && app.tree_nodes[i]->id == "Agents Preview (Preview)") {
				app.tree.SetCursor(i);
				break;
			}
}

void PlaygroundWindow::SaveAppState()
{
	PlaygroundAppState state;
	if(VfsValue *node = app.GetSelectedNode())
		state.active_node_id = node->id;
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
	hash_t preview_type = TypedStringHasher<AgentPreviewThread>("AgentPreview");
	hash_t playground_chat_type = TypedStringHasher<PlaygroundChatThread>("PlaygroundChat");
	hash_t debug_type = TypedStringHasher<PlaygroundDebugThread>("PlaygroundDebug");
	hash_t sessions_type = TypedStringHasher<AgentSessionsThread>("AgentSessions");

	app.AddNode(&root, "AI Models", 0);
	VfsValue& ai_models = root.sub.Top();
	app.AddNode(&ai_models, "Text Completion", completion_type);
	if(ai_models.sub.GetCount() > 0 && ai_models.sub[0].ext) {
		CompletionThread* thread = dynamic_cast<CompletionThread*>(&*ai_models.sub[0].ext);
		if(thread)
			thread->prompt = "Write a quick C++ function to compute fibonacci numbers:";
	}

	app.AddNode(&ai_models, "General Chat", chat_type);
	if(ai_models.sub.GetCount() > 1 && ai_models.sub[1].ext) {
		ChatThread* thread = dynamic_cast<ChatThread*>(&*ai_models.sub[1].ext);
		if(thread) {
			int user = thread->conversation.Add(-1, "user", "Hello AI!").id;
			thread->conversation.Add(user, "assistant", "Hello! How can I assist you today?");
		}
	}
	app.AddNode(&ai_models, "Agent Team", agent_team_th);
	app.AddNode(&ai_models, "Chat", playground_chat_type);
	app.AddNode(&ai_models, "Sessions", sessions_type);

	app.AddNode(&root, "GUI Widget Demos", 0);
	VfsValue& demos = root.sub.Top();
	app.AddNode(&demos, "Agents Preview (Preview)", preview_type);

	app.AddNode(&root, "System", 0);
	VfsValue& system = root.sub.Top();
	app.AddNode(&system, "Debug", debug_type);

	app.SyncTree();
	for(int i = 0; i < app.tree_nodes.GetCount(); i++)
		if(app.tree_nodes[i] && app.tree_nodes[i]->id == "Text Completion") {
			app.tree.SetCursor(i);
			app.OnTreeCursor();
			break;
		}
}

void RunAiPlayground()
{
	PlaygroundWindow().Run();
}

END_UPP_NAMESPACE
