#include "Ctrl.h"

NAMESPACE_UPP

class MockSweProvider : public LlmProvider {
public:
	int step = 0;
	String task_name;

	MockSweProvider(const String& task = "") : task_name(task) {}

	virtual bool ChatCompletion(const Vector<ChatMessage>& messages,
	                            const Vector<Tool*>& tools,
	                            const String& model,
	                            ChatMessage& response_msg) override
	{
		step++;
		if (step == 1) {
			response_msg.role = MessageRole::ASSISTANT;
			response_msg.reasoning = "Analyzing task and inspecting repository structure.";
			response_msg.content = "I will list the workspace directory to inspect available files.";
			ToolCall& tc = response_msg.tool_calls.Add();
			tc.id = "call_mock_1";
			tc.name = "list_dir";
			tc.arguments = "{\"path\":\".\"}";
			return true;
		}
		else {
			response_msg.role = MessageRole::ASSISTANT;
			response_msg.reasoning = "Task completed successfully.";
			response_msg.content = "SWE task completed: workspace analyzed and verified.";
			return true;
		}
	}

	virtual bool ChatCompletion(const Vector<ChatMessage>& messages,
	                            const String& model,
	                            String& content_result) override
	{
		content_result = "SWE task completed: workspace analyzed and verified.";
		return true;
	}

	virtual bool LoadApiKey() override { return true; }
	virtual Vector<String> GetAllowedModels() override {
		Vector<String> m;
		m.Add("mock-model");
		return m;
	}
};

ChatThread::ChatThread(VfsValue& n) : VfsValueExt(n) {
	conversation.system = "You are an intelligent AI assistant.";
}

ChatThread::~ChatThread() {
}

Conversation ChatThread::FromLegacy(const Value& messages) {
	Conversation c;
	for (int i = 0; i < messages.GetCount(); i++) {
		String role = messages[i]["role"];
		String text = messages[i]["content"];
		int last = c.GetLast();
		if (role == "user" || role == "assistant")
			c.Add(last, role, text);
		else if (role == "thought")
			c.Add(last, "assistant", String()).reasoning = text;
		else if (role == "action")
			c.Add(last, "assistant", String()).tool_log = text;
		else if (role == "observation")
			c.Add(last, "tool", text);
		else if (role == "error")
			c.Add(last, "assistant", String()).error = text;
		else
			c.Add(last, "assistant", text);
	}
	return c;
}

void ChatThread::Visit(Vis& v) {
	String conv_json;
	if (v.IsStoring())
		conv_json = StoreAsJson(conversation);
	v
		("temperature", temperature)
		("swe_mode", swe_mode)
		("workspace_dir", workspace_dir)
		("max_steps", max_steps)
		("conversation", conv_json);
	if (v.IsLoading()) {
		conversation = Conversation();
		if (conv_json.GetCount())
			LoadFromJson(conversation, conv_json);
		else if (v.mode == Vis::MODE_JSON) {           // an old tree: settings and messages of its own
			const Value& old = v.json->Get();
			conversation = FromLegacy(old["messages"]);
			conversation.system = old["system_instruction"];
			conversation.model = old["model_name"];
		}
	}
}

ChatAiCtrl::ChatAiCtrl() {
	CtrlLayout(*this);
	Add(chat.HSizePosZ(256, 4).VSizePosZ(4, 4));

	temperature.MinMax(0.0, 2.0);
	temperature.SetInc(0.05);
	max_steps.MinMax(1, 100);
	max_steps.SetData(10);
	swe_mode.SetData(1);
	workspace_dir.SetData(String("."));

	system_instruction.WhenAction = THISBACK(SyncToThread);
	temperature.WhenAction = THISBACK(SyncToThread);
	swe_mode.WhenAction = [=] { SyncToThread(); chat.SetLayout(swe_mode ? CHAT_TRACE : CHAT_BUBBLES); };
	workspace_dir.WhenAction = THISBACK(SyncToThread);
	max_steps.WhenAction = THISBACK(SyncToThread);
	clear_chat.WhenAction = THISBACK(ClearMessages);

	chat.SetStore(String());
	chat.WhenProviders = [](Vector<AiProvider>& v, String& def) {
		auto& mgr = AiManager();
		for (int i = 0; i < mgr.GetCount(); i++) {
			AiProvider& p = v.Add(mgr[i]);
			if (p.id.IsEmpty())
				p.id = Nvl(p.name, Format("p%d", i + 1));
		}
		if (AiProvider *d = mgr.GetDefaultProvider())
			def = Nvl(d->id, d->name);
	};
	chat.WhenOptions = [=](ChatOptions& o) {
		if (ext)
			o.temperature = GetExt<ChatThread>().temperature;
	};
	chat.WhenGenerate = [=](int user_id) {
		if (ext && GetExt<ChatThread>().swe_mode)
			ExecuteSweTask(user_id);
		else
			chat.Generate(user_id);
	};
	chat.WhenChange = THISBACK(FromChat);
	chat.SetLayout(CHAT_TRACE);
	chat.FillProviders();
}

ChatAiCtrl::~ChatAiCtrl() {
	chat.Shutdown();
}

void ChatAiCtrl::Data() {
	if (!ext) return;
	ChatThread& th = GetExt<ChatThread>();

	system_instruction.SetData(th.conversation.system);
	temperature.SetData(th.temperature);
	swe_mode.SetData(th.swe_mode);
	workspace_dir.SetData(th.workspace_dir);
	max_steps.SetData(th.max_steps);
	chat.FillProviders();
	chat.SetLayout(th.swe_mode ? CHAT_TRACE : CHAT_BUBBLES);
	chat.SetConversation(th.conversation);
}

void ChatAiCtrl::SyncToThread() {
	if (!ext) return;
	ChatThread& th = GetExt<ChatThread>();

	th.conversation.system = system_instruction.GetData();
	chat.GetConversation().system = th.conversation.system;
	th.temperature = temperature.GetData();
	th.swe_mode = swe_mode.GetData();
	th.workspace_dir = workspace_dir.GetData();
	th.max_steps = max_steps.GetData();

	WhenEditorChange();
}

void ChatAiCtrl::FromChat() {
	if (!ext) return;
	GetExt<ChatThread>().conversation = clone(chat.GetConversation());
	WhenEditorChange();
}

void ChatAiCtrl::SendMessage(const String& text) {
	SyncToThread();
	chat.InsertInput(text);
	chat.Send();
}

void ChatAiCtrl::ExecuteSweTask(int user_id) {
	if (!ext || chat.GetConversation().Find(user_id) < 0) return;
	ChatThread& th = GetExt<ChatThread>();
	String task = chat.GetConversation().Get(user_id).content;
	String workspace = th.workspace_dir.IsEmpty() ? String(".") : th.workspace_dir;
	String system = th.conversation.system;
	String model = chat.GetConversation().model;
	int steps = th.max_steps;
	bool mock = force_mock;

	// A real provider when one has a key (the default provider, else $OPENROUTER_API_KEY), else the script.
	String key, endpoint;
	if (!mock) {
		AiProvider* def_p = AiManager().GetDefaultProvider();
		if (def_p && def_p->api_key.GetCount()) {
			key = ExpandValueRefs(def_p->api_key, SecretLookup());
			if (def_p->base_url.GetCount())
				endpoint = def_p->GetChatEndpoint();
			if (model.IsEmpty())
				model = def_p->model;
		}
		else
			key = GetEnv("OPENROUTER_API_KEY");
	}
	if (key.IsEmpty())
		mock = true;

	int gen = chat.BeginWork(mock ? "Agent running (scripted provider: no API key)..." : "Agent running...");
	auto steps_out = std::make_shared<Conversation>();
	auto ok = std::make_shared<bool>(false);
	auto alive = chat.GetAlive();
	chat.Jobs().Run([=](std::atomic<bool>& cancel) {
		Agent agent(steps);
		agent.config.workspace_dir = workspace;
		agent.config.model_name = model;
		agent.config.system_prompt = system;
		agent.AddTool(new ShellTool);
		agent.AddTool(new FileReadTool);
		agent.AddTool(new FileWriteTool);
		agent.AddTool(new FileEditTool);
		agent.AddTool(new ListDirTool);
		auto status = [&](const String& s) {
			if (cancel)
				agent.Cancel();
			PostCallback([=] { if (*alive && chat.IsCurrent(gen)) chat.SetStatus(s); });
		};
		agent.WhenAction = [&](const String& name, const ValueMap&) { status(Format("Step %d: %s", agent.step, name)); };
		agent.WhenObservation = [&](const String& name, const String&) { status(Format("Step %d: %s done", agent.step, name)); };
		MockSweProvider mock_prov(task);
		OpenAiCompatibleProvider real;
		if (mock)
			agent.SetProvider(&mock_prov);
		else {
			real.api_key = key;
			if (endpoint.GetCount())
				real.endpoint = endpoint;
			agent.SetProvider(&real);
		}
		*ok = agent.ExecuteTask(task);
		if (!*ok && agent.session_error.GetCount())
			agent.conversation.Add(agent.conversation.GetLast(), "assistant", String()).error = agent.session_error;
		*steps_out = pick(agent.conversation);
	}, [=] {
		if (!chat.EndWork(gen))
			return;
		Conversation& c = chat.GetConversation();
		if (c.Find(user_id) < 0)
			return;
		// The agent's transcript is its system prompt, the task, then its steps: append the steps.
		int parent = user_id;
		Vector<int> path = steps_out->GetPath();
		for (int i = 0; i < path.GetCount(); i++) {
			const ConversationMessage& m = steps_out->Get(path[i]);
			if (i == 0 && m.role == "user")
				continue;
			ConversationMessage& n = c.Add(parent, m.role, String());
			int id = n.id;
			n.CopyFrom(m);
			n.id = id;
			n.parent = parent;
			n.selected_child = -1;
			parent = id;
		}
		chat.Save();
		chat.Rebuild();
		chat.SetStatus(*ok ? Format("Agent finished in %d messages", path.GetCount() - 1) : String("Agent stopped or failed"));
	});
}

void ChatAiCtrl::ClearMessages() {
	if (!ext || chat.IsBusy()) return;
	ChatThread& th = GetExt<ChatThread>();
	Conversation c;
	c.system = th.conversation.system;
	c.model = th.conversation.model;
	c.provider = th.conversation.provider;
	th.conversation = clone(c);
	chat.SetConversation(c);
	WhenEditorChange();
}

END_UPP_NAMESPACE
