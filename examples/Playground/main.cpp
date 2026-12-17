#include <SuperIntelligence/Ctrl/Ctrl.h>
#include <plugin/png/png.h>
#include <math.h>

namespace Upp {
#ifdef UPP_HEAP
extern bool NoMemoryLeaksCheck;
#endif
}

using namespace Upp;

class PlaygroundScriptedProvider : public LlmProvider {
public:
	Vector<ChatMessage> script;
	std::atomic<int> calls_made{0};
	GenerationUsage last_usage;

	bool ChatCompletion(const Vector<ChatMessage>&, const Vector<Tool*>&, const String&,
	                    ChatMessage& response) override {
		int call = calls_made.fetch_add(1);
		if(call >= script.GetCount())
			return false;
		response = script[call];
		last_usage.prompt_tokens = 1;
		last_usage.completion_tokens = 1;
		last_usage.total_tokens = 2;
		return true;
	}

	bool ChatCompletion(const Vector<ChatMessage>&, const String&, String&) override {
		return false;
	}

	bool LoadApiKey() override { return true; }
	Vector<String> GetAllowedModels() override { return Vector<String>(); }
	GenerationUsage GetLastUsage() const override { return last_usage; }
};

class PlaygroundTestAgentTeamCtrl : public AgentTeamCtrl {
public:
	std::shared_ptr<LlmProvider> provider;
	String approved_workspace;

protected:
	std::shared_ptr<LlmProvider> ResolveProvider(String& model_name, String& error) override {
		model_name = "scripted/test";
		error.Clear();
		return provider;
	}

	bool ConfirmWorkspace(const String& workspace) override {
		approved_workspace = workspace;
		return true;
	}
};

GUI_APP_MAIN {
	const Vector<String>& cmd = CommandLine();

	PlaygroundWindow win;
	std::unique_ptr<PlaygroundScriptedProvider> test_session_provider;
	std::unique_ptr<AgentSessionRuntime> test_session_runtime;
	String test_session_root;
	if (cmd.GetCount() > 0 && cmd[0] == "--test") {
		Cout() << "Playground: Running automated self-test...\n";

		VfsValue& root = win.app.GetRoot();
		ASSERT(root.id == "Playground");
		ASSERT(root.sub.GetCount() == 3);
		ASSERT(root.sub[0].id == "AI Models");
		ASSERT(root.sub[0].sub.GetCount() == 5);
		ASSERT(root.sub[0].sub[0].id == "Text Completion");
		ASSERT(root.sub[0].sub[1].id == "General Chat");
		ASSERT(root.sub[0].sub[2].id == "Agent Team");
		ASSERT(root.sub[0].sub[3].id == "Chat");
		ASSERT(root.sub[0].sub[4].id == "Sessions");
		ASSERT(root.sub[1].id == "GUI Widget Demos");
		ASSERT(root.sub[1].sub.GetCount() == 1);
		ASSERT(root.sub[1].sub[0].id == "Agents Preview (Preview)");
		ASSERT(root.sub[2].id == "System");
		ASSERT(root.sub[2].sub.GetCount() == 1);
		ASSERT(root.sub[2].sub[0].id == "Debug");
		ASSERT(root.sub[0].sub[0].type_hash == TypedStringHasher<CompletionThread>("Completion"));
		ASSERT(root.sub[0].sub[1].type_hash == TypedStringHasher<ChatThread>("ChatAI"));
		ASSERT(root.sub[0].sub[2].type_hash == TypedStringHasher<AgentTeamThread>("AgentTeamThread"));
		ASSERT(root.sub[1].sub[0].type_hash == TypedStringHasher<AgentPreviewThread>("AgentPreview"));
		ASSERT(root.sub[2].sub[0].type_hash == TypedStringHasher<PlaygroundDebugThread>("PlaygroundDebug"));
		auto factory_category = [](hash_t type) {
			int index = VfsValueExtFactory::FindTypeHashFactory(type);
			return index >= 0 ? VfsValueExtFactory::List()[index].category : String();
		};
		ASSERT(factory_category(root.sub[0].sub[0].type_hash) == "AI Models");
		ASSERT(factory_category(root.sub[0].sub[1].type_hash) == "AI Models");
		ASSERT(factory_category(root.sub[0].sub[2].type_hash) == "AI Models");
		ASSERT(factory_category(root.sub[0].sub[3].type_hash) == "AI Models");
		ASSERT(factory_category(root.sub[0].sub[4].type_hash) == "AI Models");
		ASSERT(factory_category(root.sub[1].sub[0].type_hash) == "GUI Widget Demos");
		ASSERT(factory_category(root.sub[2].sub[0].type_hash) == "System");
		win.app.OnTreeCursor();
		ASSERT(dynamic_cast<CompletionCtrl*>(win.app.GetActiveCtrl()) != nullptr);
		int root_item = win.app.tree.GetChild(0, 0);
		auto select_view = [&](const String& id) {
			for(int i = 0; i < win.app.tree_nodes.GetCount(); i++) {
				if(win.app.tree_nodes[i] && win.app.tree_nodes[i]->id == id) {
					win.app.tree.SetCursor(i);
					win.app.OnTreeCursor();
					return true;
				}
			}
			return false;
		};
		ASSERT(root_item > 0);
		ASSERT(select_view("Text Completion"));
		ASSERT(dynamic_cast<CompletionCtrl*>(win.app.GetActiveCtrl()) != nullptr);
		ASSERT(select_view("General Chat"));
		ASSERT(dynamic_cast<ChatAiCtrl*>(win.app.GetActiveCtrl()) != nullptr);
		ASSERT(select_view("Agents Preview (Preview)"));
		AgentPreviewCtrl* preview = dynamic_cast<AgentPreviewCtrl*>(win.app.GetActiveCtrl());
		ASSERT(preview != nullptr && preview->dashboard.GetCount() == 5);
		preview->LoadPreview();
		ASSERT(preview->dashboard.GetCount() == 5);
		ASSERT(select_view("Chat"));
		PlaygroundChatCtrl* playground_chat = dynamic_cast<PlaygroundChatCtrl*>(win.app.GetActiveCtrl());
		ASSERT(playground_chat != nullptr);
		ASSERT(!playground_chat->IsLocalShellEnabled());
		ASSERT(playground_chat->chat.WhenTools(Conversation()).IsEmpty());
		String tool_workspace = AppendFileName(GetTempPath(), "playground_opt_in_tools_test");
		DeleteFolderDeep(tool_workspace);
		RealizeDirectory(tool_workspace);
		ASSERT(SaveFile(AppendFileName(tool_workspace, "fixture.txt"), "opt-in fixture"));
		ASSERT(!playground_chat->ConfigureLocalShell(tool_workspace, false));
		ASSERT(!playground_chat->IsLocalShellEnabled());
		ASSERT(playground_chat->chat.WhenTools(Conversation()).IsEmpty());
		ASSERT(playground_chat->ConfigureLocalShell(tool_workspace, true));
		ASSERT(playground_chat->IsLocalShellEnabled());
		String tools_json = playground_chat->chat.WhenTools(Conversation());
		ASSERT(tools_json.Find("shell") >= 0);
		ASSERT(tools_json.Find("file_read") >= 0);
		ASSERT(tools_json.Find("file_write") >= 0);
		ASSERT(tools_json.Find("file_edit") >= 0);
		ASSERT(tools_json.Find("list_dir") >= 0);
		ASSERT(tools_json.Find("Host access is unrestricted and not sandboxed") >= 0);
		ASSERT(tools_json.Find("selected workspace is only the working directory") >= 0);
		ToolCall list_call;
		list_call.name = "list_dir";
		ValueMap list_args;
		list_args.Add("path", ".");
		list_call.arguments = AsJSON(Value(list_args));
		std::atomic<bool> tool_cancel{false};
		bool tool_ok = false;
		String list_result = playground_chat->chat.WhenToolCall(String(), list_call, tool_ok, tool_cancel);
		ASSERT(tool_ok && list_result.Find("fixture.txt") >= 0);
		ToolCall shell_call;
		shell_call.name = "shell";
		ValueMap shell_args;
		shell_args.Add("command", "printf opt-in-shell > shell-result.txt");
		shell_call.arguments = AsJSON(Value(shell_args));
		String shell_result = playground_chat->chat.WhenToolCall(String(), shell_call, tool_ok, tool_cancel);
		ASSERT(tool_ok && shell_result == "(command completed with no output)");
		ASSERT(LoadFile(AppendFileName(tool_workspace, "shell-result.txt")) == "opt-in-shell");
		ToolCall read_call;
		read_call.name = "file_read";
		ValueMap read_args;
		read_args.Add("path", "fixture.txt");
		read_call.arguments = AsJSON(Value(read_args));
		String read_result = playground_chat->chat.WhenToolCall(String(), read_call, tool_ok, tool_cancel);
		ASSERT(tool_ok && read_result.Find("opt-in fixture") >= 0);
		ToolCall write_call;
		write_call.name = "file_write";
		ValueMap write_args;
		write_args.Add("path", "agent-created.txt");
		write_args.Add("content", "created by explicit tool call");
		write_call.arguments = AsJSON(Value(write_args));
		String write_result = playground_chat->chat.WhenToolCall(String(), write_call, tool_ok, tool_cancel);
		ASSERT(tool_ok && write_result.Find("successfully") >= 0);
		ASSERT(LoadFile(AppendFileName(tool_workspace, "agent-created.txt")) == "created by explicit tool call");
		ToolCall edit_call;
		edit_call.name = "file_edit";
		ValueMap edit_args;
		edit_args.Add("path", "shell-result.txt");
		edit_args.Add("old_string", "opt-in-shell");
		edit_args.Add("new_string", "opt-in-edited");
		edit_call.arguments = AsJSON(Value(edit_args));
		String edit_result = playground_chat->chat.WhenToolCall(String(), edit_call, tool_ok, tool_cancel);
		ASSERT(tool_ok && edit_result.Find("successfully") >= 0);
		ASSERT(LoadFile(AppendFileName(tool_workspace, "shell-result.txt")) == "opt-in-edited");
		playground_chat->DisableLocalShell();
		ASSERT(!playground_chat->IsLocalShellEnabled());
		ASSERT(playground_chat->chat.WhenTools(Conversation()).IsEmpty());
		shell_call.arguments = AsJSON(Value(shell_args));
		shell_result = playground_chat->chat.WhenToolCall(String(), shell_call, tool_ok, tool_cancel);
		ASSERT(!tool_ok && shell_result.Find("disabled") >= 0);
		ASSERT(LoadFile(AppendFileName(tool_workspace, "shell-result.txt")) == "opt-in-edited");
		DeleteFolderDeep(tool_workspace);
		ASSERT(select_view("Debug"));
		ASSERT(dynamic_cast<PlaygroundDebugLog*>(win.app.GetActiveCtrl()) != nullptr);
		ASSERT(select_view("Sessions"));
		AgentSessionsCtrl* sessions = dynamic_cast<AgentSessionsCtrl*>(win.app.GetActiveCtrl());
		ASSERT(sessions != nullptr && sessions->HasRuntime() && sessions->GetSessionCount() == 0);
		ASSERT(select_view("Text Completion"));
		AgentTeamThread* team = dynamic_cast<AgentTeamThread*>(&*root.sub[0].sub[2].ext);
		ASSERT(team != nullptr && team->goal.IsEmpty() && team->state.todos.IsEmpty());
		{
			Cout() << "  Testing Agent Team VFS start flow with scripted provider...\n";
			PlaygroundTestAgentTeamCtrl team_ctrl;
			team_ctrl.ext = team;
			team_ctrl.Data();
			ASSERT(!team_ctrl.IsRunning());

			String workspace = AppendFileName(GetTempPath(), "playground_agent_team_test");
			DeleteFolderDeep(workspace);
			RealizeDirectory(workspace);
			team->goal = "Inspect the fixture and summarize it.";
			team->workspace_dir = workspace;
			team->max_run_seconds = 30;
			team->max_steps = 3;
			team->SyncToNode();
			team_ctrl.Data();

			auto provider = std::make_shared<PlaygroundScriptedProvider>();
			ChatMessage plan;
			plan.role = MessageRole::ASSISTANT;
			plan.content = "[{\"title\":\"Inspect fixture\",\"task\":\"Read the fixture\",\"role\":\"Reviewer\"},"
			               "{\"title\":\"Summarize fixture\",\"task\":\"Summarize the fixture\",\"role\":\"Writer\"}]";
			provider->script.Add(plan);
			ChatMessage review;
			review.role = MessageRole::ASSISTANT;
			review.content = "The fixture is ready for summary.";
			provider->script.Add(review);
			ChatMessage summary;
			summary.role = MessageRole::ASSISTANT;
			summary.content = "The scripted workflow completed.";
			provider->script.Add(summary);
			team_ctrl.provider = provider;
			team_ctrl.StartRun();
			int64 end = msecs() + 5000;
			while(team_ctrl.IsRunning() && msecs() < end) {
				Ctrl::ProcessEvents();
				Sleep(5);
			}
			Ctrl::ProcessEvents();
			ASSERT(!team_ctrl.IsRunning());
			ASSERT(provider->calls_made.load() == 3 && team_ctrl.approved_workspace == NormalizePath(workspace));
			ASSERT(team->state.status == "Complete" && team->state.todos.GetCount() == 2);
			ASSERT(team->state.todos[0].status == "completed" && team->state.todos[1].status == "completed");
			ASSERT(team->state.agents.GetCount() == 3 && team_ctrl.GetDashboardCount() == 3);
			team_ctrl.ext = nullptr;
			DeleteFolderDeep(workspace);
		}
		{
			Cout() << "  Testing Agent Team shutdown during a shell operation...\n";
			String workspace = AppendFileName(GetTempPath(), "playground_agent_team_shutdown_test");
			DeleteFolderDeep(workspace);
			RealizeDirectory(workspace);
			VfsValue node;
			AgentTeamThread thread(node);
			thread.goal = "Start a long shell command in this temporary workspace.";
			thread.workspace_dir = workspace;
			thread.max_run_seconds = 30;
			thread.max_steps = 3;
			thread.SyncToNode();
			auto provider = std::make_shared<PlaygroundScriptedProvider>();
			ChatMessage plan;
			plan.role = MessageRole::ASSISTANT;
			plan.content = "[{\"title\":\"Long command\",\"task\":\"Start the slow command\",\"role\":\"Worker\"}]";
			provider->script.Add(plan);
			ChatMessage tool_call;
			tool_call.role = MessageRole::ASSISTANT;
			ToolCall& shell = tool_call.tool_calls.Add();
			shell.id = "shutdown-sleep";
			shell.name = "shell";
			shell.arguments = "{\"command\":\"exec sleep 10\"}";
			provider->script.Add(tool_call);
			int64 shutdown_ms = 0;
			bool tool_started = false;
			{
				auto team_ctrl = std::make_unique<PlaygroundTestAgentTeamCtrl>();
				team_ctrl->provider = provider;
				team_ctrl->ext = &thread;
				team_ctrl->Data();
				team_ctrl->StartRun();
				int64 wait_end = msecs() + 3000;
				while(team_ctrl->IsRunning() && !tool_started && msecs() < wait_end) {
					Ctrl::ProcessEvents();
					for(const AgentTeamTranscript& agent : thread.state.agents)
						for(const ChatMessage& message : agent.conversation.BuildPrompt())
							if(message.role == MessageRole::ASSISTANT && message.tool_calls.GetCount())
								tool_started = true;
					if(!tool_started)
						Sleep(5);
				}
				if(tool_started) {
					Sleep(100);
					int64 shutdown_started = msecs();
					team_ctrl->ext = nullptr;
					team_ctrl.reset();
					shutdown_ms = msecs() - shutdown_started;
				}
				else
					team_ctrl->StopRun();
			}
			ASSERT(tool_started && provider->calls_made.load() == 2 && shutdown_ms < 3000);
			DeleteFolderDeep(workspace);
		}

		// Test Completion component
		ASSERT(~root.sub[0].sub[0].ext != nullptr);
		CompletionThread* comp = dynamic_cast<CompletionThread*>(&*root.sub[0].sub[0].ext);
		ASSERT(comp != nullptr);
		ASSERT(!comp->prompt.IsEmpty());

		// Test Chat component
		ASSERT(~root.sub[0].sub[1].ext != nullptr);
		ChatThread* chat = dynamic_cast<ChatThread*>(&*root.sub[0].sub[1].ext);
		ASSERT(chat != nullptr);
		ASSERT(chat->conversation.GetPath().GetCount() >= 2);

		// Test 1: QTF token visualization formatting with probability shading and links
		{
			Cout() << "  Testing QTF token visualization formatting...\n";
			Vector<TokenLogprob> tokens;
			// Green: p >= 0.8
			TokenLogprob& t0 = tokens.Add(TokenLogprob("Hello", log(0.95)));
			t0.top_logprobs.Add(TokenCandidate("Hello", log(0.95)));
			t0.top_logprobs.Add(TokenCandidate("Hi", log(0.04)));

			// Yellow-green: p >= 0.5
			TokenLogprob& t1 = tokens.Add(TokenLogprob(" world", log(0.65)));
			t1.top_logprobs.Add(TokenCandidate(" world", log(0.65)));
			t1.top_logprobs.Add(TokenCandidate(" there", log(0.30)));

			// Orange-yellow: p >= 0.2
			TokenLogprob& t2 = tokens.Add(TokenLogprob(" from", log(0.35)));

			// Red-pink: p < 0.2
			TokenLogprob& t3 = tokens.Add(TokenLogprob(" AI", log(0.10)));

			String qtf = CompletionCtrl::FormatTokensQTF(tokens);
			ASSERT(qtf.Find("(185.245.185)") >= 0); // Green
			ASSERT(qtf.Find("(225.245.185)") >= 0); // Yellow-green
			ASSERT(qtf.Find("(255.230.170)") >= 0); // Orange-yellow
			ASSERT(qtf.Find("(255.195.195)") >= 0); // Red-pink
			ASSERT(qtf.Find("token:0") >= 0);
			ASSERT(qtf.Find("token:1") >= 0);
			ASSERT(qtf.Find("token:2") >= 0);
			ASSERT(qtf.Find("token:3") >= 0);

			// Test rendering in RichTextView
			RichTextView rtv;
			rtv.SetQTF(qtf);
		}

		// Test 2: Token candidate replacement
		{
			Cout() << "  Testing token candidate replacement...\n";
			VfsValue node;
			CompletionThread th(node);
			th.prompt = "The sky is blue";
			th.completion = "The sky is blue";

			TokenLogprob& t0 = th.tokens.Add(TokenLogprob("The", log(0.99)));
			TokenLogprob& t1 = th.tokens.Add(TokenLogprob(" sky", log(0.95)));
			TokenLogprob& t2 = th.tokens.Add(TokenLogprob(" is", log(0.90)));
			TokenLogprob& t3 = th.tokens.Add(TokenLogprob(" blue", log(0.70)));
			t3.top_logprobs.Add(TokenCandidate(" blue", log(0.70)));
			t3.top_logprobs.Add(TokenCandidate(" dark", log(0.25)));
			t3.top_logprobs.Add(TokenCandidate(" grey", log(0.05)));

			CompletionCtrl ctrl;
			ctrl.ext = &th;
			ctrl.Data();

			// Replace token 3 (" blue" -> " dark")
			ctrl.ReplaceToken(3, " dark");
			ASSERT(th.tokens[3].token == " dark");
			ASSERT(th.completion == "The sky is dark");
			ASSERT(th.prompt == "The sky is dark");

			String updated_qtf = CompletionCtrl::FormatTokensQTF(th.tokens);
			ASSERT(updated_qtf.Find(" dark") >= 0);
			ctrl.ext = nullptr;
		}

		// Test 3: SSE stream chunk delta appending
		{
			Cout() << "  Testing SSE stream chunk delta appending...\n";
			VfsValue node;
			CompletionThread th(node);
			th.prompt = "Tell me: ";
			th.completion = "";

			CompletionCtrl ctrl;
			ctrl.ext = &th;
			ctrl.Data();

			// Stream chunk 1
			String chunk1 = "data: {\"choices\":[{\"text\":\"Hello\",\"index\":0,\"logprobs\":{\"tokens\":[\"Hello\"],\"token_logprobs\":[-0.05],\"top_logprobs\":[{\"Hello\":-0.05}]}}]}\n\n";
			bool done1 = ctrl.AppendSSEChunk(chunk1);
			ASSERT(!done1);
			ASSERT(th.completion == "Hello");
			ASSERT(th.tokens.GetCount() == 1);
			ASSERT(th.tokens[0].token == "Hello");

			// Stream chunk 2
			String chunk2 = "data: {\"choices\":[{\"text\":\" AI\",\"index\":0,\"logprobs\":{\"tokens\":[\" AI\"],\"token_logprobs\":[-0.10],\"top_logprobs\":[{\" AI\":-0.10}]}}]}\n\n";
			bool done2 = ctrl.AppendSSEChunk(chunk2);
			ASSERT(!done2);
			ASSERT(th.completion == "Hello AI");
			ASSERT(th.tokens.GetCount() == 2);
			ASSERT(th.tokens[1].token == " AI");

			// Stream chunk 3 ([DONE])
			String chunk3 = "data: [DONE]\n\n";
			bool done3 = ctrl.AppendSSEChunk(chunk3);
			ASSERT(done3 == true);
			ASSERT(th.completion == "Hello AI");
			ASSERT(th.tokens.GetCount() == 2);

			ctrl.ext = nullptr;
		}

		// Test workspace serialization and CompletionThread JSON round-trip
		{
			Cout() << "  Testing workspace and CompletionThread serialization...\n";
			comp->tokens.Add(TokenLogprob("fib", log(0.9)));
			comp->tokens[0].top_logprobs.Add(TokenCandidate("fib", log(0.9)));
			comp->tokens[0].top_logprobs.Add(TokenCandidate("fibonacci", log(0.1)));

			// Test direct CompletionThread serialization (which exercises Visit)
			String comp_json = StoreAsJson(*comp);
			ASSERT(!comp_json.IsEmpty());

			VfsValue test_node;
			CompletionThread loaded_comp(test_node);
			LoadFromJson(loaded_comp, comp_json);
			ASSERT(loaded_comp.tokens.GetCount() == 1);
			ASSERT(loaded_comp.tokens[0].token == "fib");
			ASSERT(loaded_comp.tokens[0].top_logprobs.GetCount() == 2);
			ASSERT(loaded_comp.tokens[0].top_logprobs[1].token == "fibonacci");

			// Test tree save/load
			String temp_file = ConfigFile("test_playground_workspace.json");
			team->goal = "Persist the agent plan";
			team->workspace_dir = ".";
			team->state = AgentTeamState();
			team->state.status = "Complete";
			AgentTeamTodo persisted_todo;
			persisted_todo.id = "task-1";
			persisted_todo.title = "Inspect sources";
			persisted_todo.task = "List the source files";
			persisted_todo.role = "Reviewer";
			persisted_todo.status = "completed";
			team->state.todos.Add(persisted_todo);
			AgentTeamTranscript persisted_agent;
			persisted_agent.id = "worker-task-1";
			persisted_agent.title = "Reviewer: Inspect sources";
			persisted_agent.status = "Complete";
			persisted_agent.conversation.Add(-1, "user", "List the source files");
			team->state.agents.Add(persisted_agent);
			team->SyncToNode();
			bool save_ok = win.app.SaveTree(temp_file);
			ASSERT(save_ok);

			bool load_ok = win.app.LoadTree(temp_file);
			ASSERT(load_ok);
			ASSERT(win.app.GetRoot().id == "Playground");
			ASSERT(win.app.GetRoot().sub.GetCount() == 3);
			ASSERT(win.app.GetRoot().sub[0].id == "AI Models");
			ASSERT(win.app.GetRoot().sub[1].id == "GUI Widget Demos");
			ASSERT(win.app.GetRoot().sub[2].id == "System");
			AgentTeamThread loaded_team(win.app.GetRoot().sub[0].sub[2]);
			ASSERT(loaded_team.goal == "Persist the agent plan" && loaded_team.state.status == "Complete");
			ASSERT(loaded_team.state.todos.GetCount() == 1 && loaded_team.state.todos[0].status == "completed");
			ASSERT(loaded_team.state.agents.GetCount() == 1 &&
			       loaded_team.state.agents[0].conversation.GetPath().GetCount() == 1);

			VfsValue legacy;
			legacy.id = "Playground";
			legacy.Add("Before Preview");
			legacy.Add("Agents Preview", TypedStringHasher<AgentPreviewThread>("AgentPreview"));
			legacy.Add("After Preview");
			String legacy_file = ConfigFile("test_playground_legacy_workspace.json");
			ASSERT(SaveFile(legacy_file, StoreAsJson(legacy, true)));
			ASSERT(win.app.LoadTree(legacy_file));
			const VfsValue& loaded_legacy = win.app.GetRoot();
			ASSERT(loaded_legacy.sub.GetCount() == 3);
			ASSERT(loaded_legacy.sub[0].id == "Before Preview");
			ASSERT(loaded_legacy.sub[1].id == "Agents Preview");
			ASSERT(loaded_legacy.sub[2].id == "After Preview");
			ASSERT(win.app.LoadTree(temp_file));
			const VfsValue& restored_root = win.app.GetRoot();
			ASSERT(restored_root.sub.GetCount() == 3);
			ASSERT(restored_root.sub[0].id == "AI Models" && restored_root.sub[0].sub.GetCount() == 5);
			ASSERT(restored_root.sub[1].id == "GUI Widget Demos");
			ASSERT(restored_root.sub[2].id == "System");

			DeleteFile(temp_file);
			DeleteFile(legacy_file);
		}

		// Test 4: ChatThread serialization round-trip with SWE mode and agent steps; old trees still load
		{
			Cout() << "  Testing ChatThread serialization with SWE mode...\n";
			VfsValue node;
			ChatThread th(node);
			th.conversation.system = "You are an autonomous SWE agent.";
			th.conversation.model = "demo/model";
			th.temperature = 0.5;
			th.swe_mode = true;
			th.workspace_dir = "/tmp/test_workspace";
			th.max_steps = 15;
			Conversation& c = th.conversation;
			int u = c.Add(-1, "user", "Inspect repository").id;
			ConversationMessage& a = c.Add(u, "assistant", String());
			a.reasoning = "Listing files";
			ToolCall& tc = a.tool_calls.Add();
			tc.id = "c1"; tc.name = "list_dir"; tc.arguments = "{}";
			int t = c.AddToolResult(a.id, "c1", "main.cpp").id;
			c.Add(t, "assistant", "Found main.cpp");

			String json = StoreAsJson(th);
			ASSERT(json.Find("swe_mode") >= 0 && json.Find("workspace_dir") >= 0 && json.Find("conversation") >= 0);

			VfsValue loaded_node;
			ChatThread loaded_th(loaded_node);
			LoadFromJson(loaded_th, json);
			const Conversation& l = loaded_th.conversation;
			ASSERT(l.system == "You are an autonomous SWE agent." && l.model == "demo/model");
			ASSERT(loaded_th.temperature == 0.5 && loaded_th.swe_mode && loaded_th.max_steps == 15);
			ASSERT(loaded_th.workspace_dir == "/tmp/test_workspace");
			Vector<int> path = l.GetPath();
			ASSERT(path.GetCount() == 4);
			ASSERT(l.Get(path[1]).reasoning == "Listing files" && l.Get(path[1]).tool_calls.GetCount() == 1);
			ASSERT(l.Get(path[2]).role == "tool" && l.Get(path[2]).tool_call_id == "c1");
			ASSERT(l.Get(path[3]).content == "Found main.cpp");

			// a tree saved before the conversation: its own messages array
			String old = "{\"model_name\":\"gpt-4o\",\"system_instruction\":\"Old system\",\"swe_mode\":true,"
			             "\"messages\":[{\"role\":\"user\",\"content\":\"Inspect\"},{\"role\":\"thought\",\"content\":\"Listing\"},"
			             "{\"role\":\"action\",\"content\":\"list_dir({})\"},{\"role\":\"observation\",\"content\":\"main.cpp\"},"
			             "{\"role\":\"assistant\",\"content\":\"Found main.cpp\"}]}";
			VfsValue old_node;
			ChatThread old_th(old_node);
			LoadFromJson(old_th, old);
			const Conversation& o = old_th.conversation;
			Vector<int> op = o.GetPath();
			ASSERT(o.system == "Old system" && o.model == "gpt-4o" && op.GetCount() == 5);
			ASSERT(o.Get(op[1]).reasoning == "Listing" && o.Get(op[2]).tool_log == "list_dir({})");
			ASSERT(o.Get(op[3]).role == "tool" && o.Get(op[4]).content == "Found main.cpp");
		}

		// Test 5: ChatAiCtrl in SWE Agent mode: the agent's steps go into the conversation
		{
			Cout() << "  Testing ChatAiCtrl SWE Agent task execution...\n";
			VfsValue node;
			ChatThread th(node);
			th.swe_mode = true;
			th.workspace_dir = ".";
			th.max_steps = 5;

			ChatAiCtrl ctrl;
			ctrl.force_mock = true;
			ctrl.ext = &th;
			ctrl.Data();

			auto run = [&](const String& text) {
				ctrl.SendMessage(text);
				int64 end = msecs() + 20000;
				while (ctrl.IsBusy() && msecs() < end) {
					Ctrl::ProcessEvents();
					Sleep(5);
				}
				ASSERT(!ctrl.IsBusy());
			};
			run("Inspect repository contents");
			Vector<int> path = th.conversation.GetPath();
			bool user = false, reasoning = false, call = false, tool = false, answer = false;
			for (int id : path) {
				const ConversationMessage& m = th.conversation.Get(id);
				user |= m.role == "user" && m.content == "Inspect repository contents";
				reasoning |= m.reasoning.GetCount() > 0;
				call |= m.tool_calls.GetCount() > 0 && m.tool_calls[0].name == "list_dir";
				tool |= m.role == "tool" && m.tool_call_id == "call_mock_1";
				answer |= m.role == "assistant" && m.content.Find("SWE task completed") >= 0;
			}
			ASSERT(path.GetCount() >= 4 && user && reasoning && call && tool && answer);
			ASSERT(th.conversation.Get(path[0]).role == "user");     // no second copy of the task
			ASSERT(ctrl.chat.GetView().GetCount() == path.GetCount());

			int count_before = path.GetCount();
			run("Check git status");
			ASSERT(th.conversation.GetPath().GetCount() > count_before);
			ASSERT(ctrl.chat.GetView().GetCount() == th.conversation.GetPath().GetCount());

			ctrl.ClearMessages();
			ASSERT(th.conversation.messages.IsEmpty() && th.conversation.system == ctrl.chat.GetConversation().system);
			ctrl.ext = nullptr;
		}

		// Test 6: the provider dialog keeps AiManager()'s providers
		{
			Cout() << "  Testing the AI providers dialog...\n";
			AiSetupDlg dlg;
			Vector<AiProvider> v;
			dlg.editor.Get(v);
			ASSERT(v.GetCount() == AiManager().GetCount());
			dlg.Apply();
			ASSERT(v.GetCount() == AiManager().GetCount());
			for (int i = 0; i < v.GetCount(); i++)
				ASSERT(StoreAsJson(v[i]) == StoreAsJson(AiManager()[i]));
		}
		{
			Cout() << "  Testing neutral session grid with two offline agents...\n";
			test_session_root = AppendFileName(GetTempPath(), "playground_neutral_session_grid_test");
			String workspace_a = AppendFileName(test_session_root, "agent-a");
			String workspace_b = AppendFileName(test_session_root, "agent-b");
			String catalog = AppendFileName(test_session_root, "sessions.json");
			DeleteFolderDeep(test_session_root);
			RealizeDirectory(workspace_a);
			RealizeDirectory(workspace_b);
			test_session_provider = std::make_unique<PlaygroundScriptedProvider>();
			for(int i = 0; i < 12; i++) {
				ChatMessage reply;
				reply.role = MessageRole::ASSISTANT;
				reply.content = "Offline reply " + AsString(i + 1);
				test_session_provider->script.Add(reply);
			}
			test_session_runtime = std::make_unique<AgentSessionRuntime>(catalog,
				[&](const AgentSessionInfo&) { return test_session_provider.get(); });
			AgentConfig config_a;
			config_a.workspace_dir = workspace_a;
			config_a.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
			config_a.model_name = "test/mock";
			AgentConfig config_b = config_a;
			config_b.workspace_dir = workspace_b;
			String id_a, id_b, error;
			ASSERT(test_session_runtime->Create("Agent A", config_a, id_a, error));
			ASSERT(test_session_runtime->Create("Agent B", config_b, id_b, error));
			ASSERT(test_session_runtime->Send(id_a, "Inspect fixture A", error));
			ASSERT(test_session_runtime->Send(id_b, "Inspect fixture B", error));
			auto all_ready = [&] {
				AgentSessionInfo a, b;
				return test_session_provider->calls_made.load() >= 2 &&
				       test_session_runtime->GetInfo(id_a, a) && a.status == "ready" &&
				       test_session_runtime->GetInfo(id_b, b) && b.status == "ready";
			};
			int64 end = msecs() + 5000;
			while(!all_ready() && msecs() < end) {
				Ctrl::ProcessEvents();
				Sleep(5);
			}
			ASSERT(all_ready());
			bool waits_for_approval = false;
			ASSERT(test_session_runtime->SendFrom(id_a, id_b, "Please review this result.", waits_for_approval, error));
			ASSERT(!waits_for_approval);
			end = msecs() + 5000;
			while((test_session_provider->calls_made.load() < 3 || !all_ready()) && msecs() < end) {
				Ctrl::ProcessEvents();
				Sleep(5);
			}
			Conversation received;
			ASSERT(test_session_provider->calls_made.load() == 3);
			ASSERT(test_session_runtime->GetConversation(id_b, received));
			bool peer_message = false;
			for(int message_id : received.GetPath()) {
				const ConversationMessage& message = received.Get(message_id);
				peer_message |= message.role == "user" && message.content.Find("Message from peer agent Agent A") >= 0;
			}
			ASSERT(peer_message);
			ASSERT(select_view("Sessions"));
			sessions = dynamic_cast<AgentSessionsCtrl*>(win.app.GetActiveCtrl());
			ASSERT(sessions != nullptr);
			sessions->SetRuntime(test_session_runtime.get());
			Ctrl::ProcessEvents();
			sessions->Refresh();
			ASSERT(sessions->GetSessionCount() == 2);
			ASSERT(sessions->SubmitPrompt(id_a, "/model test/changed"));
			AgentSessionInfo model_info;
			ASSERT(test_session_runtime->GetInfo(id_a, model_info) && model_info.model_name == "test/changed");
			ASSERT(sessions->SubmitPrompt(id_a, "composer prompt"));
			end = msecs() + 5000;
			while((test_session_provider->calls_made.load() < 4 || !all_ready()) && msecs() < end) {
				Ctrl::ProcessEvents();
				Sleep(5);
			}
			ASSERT(test_session_provider->calls_made.load() == 4 && all_ready());
		}

		Cout() << "Playground: Automated self-test passed successfully!\n";
		String shot_dir;
		for(int i = 1; i < cmd.GetCount(); i++) {
			if(cmd[i].StartsWith("--shots="))
				shot_dir = cmd[i].Mid(8);
		}
		if(!shot_dir.IsEmpty()) {
			RealizeDirectory(shot_dir);
			win.SetRect(0, 0, 1024, 700);
			win.Open();
			win.Layout();
			Ctrl::ProcessEvents();
			Size shot_size = win.GetRect().GetSize();
			if(shot_size.cx < 1024 || shot_size.cy < 700) {
				Cerr() << "Playground: screenshot window is only "
				       << shot_size.cx << " x " << shot_size.cy << "\n";
				SetExitCode(1);
				win.Close();
				return;
			}
			ASSERT(win.HasWorkspacePanesInCorrectAreas());
			ImageDraw image(shot_size);
			win.DrawCtrl(image);
			bool saved = PNGEncoder().SaveFile(AppendFileName(shot_dir, "playground.png"), image);
			int screenshot_toolbar_height = win.GetToolbarHeight();
			auto save_toolbar_view = [&](const String& view_name, const String& file_name) {
				ASSERT(select_view(view_name));
				Ctrl::ProcessEvents();
				ASSERT(win.HasWorkspacePanesInCorrectAreas());
				ASSERT(win.GetToolbarHeight() == screenshot_toolbar_height);
				ImageDraw view_image(win.GetRect().GetSize());
				win.DrawCtrl(view_image);
				return PNGEncoder().SaveFile(AppendFileName(shot_dir, file_name), view_image);
			};
			bool populated_toolbar_saved = save_toolbar_view("Agents Preview (Preview)", "toolbar-populated.png");
			bool empty_toolbar_saved = save_toolbar_view("Text Completion", "toolbar-empty.png");
			for(int i = 0; i < win.app.tree_nodes.GetCount(); i++) {
				if(win.app.tree_nodes[i] && win.app.tree_nodes[i]->id == "Sessions") {
					win.app.tree.SetCursor(i);
					win.app.OnTreeCursor();
					if(auto *session_view = dynamic_cast<AgentSessionsCtrl*>(win.app.GetActiveCtrl())) {
						session_view->SetRuntime(test_session_runtime.get());
						session_view->Refresh();
					}
					break;
				}
			}
			Ctrl::ProcessEvents();
			ImageDraw sessions_image(win.GetRect().GetSize());
			win.DrawCtrl(sessions_image);
			bool sessions_saved = PNGEncoder().SaveFile(AppendFileName(shot_dir, "sessions-grid.png"), sessions_image);
			win.Close();
			ASSERT(saved);
			ASSERT(populated_toolbar_saved);
			ASSERT(empty_toolbar_saved);
			ASSERT(sessions_saved);

			AgentTeamThread team_data(win.app.GetRoot().sub[0].sub[2]);
			TopWindow team_window;
			AgentTeamCtrl team_ctrl;
			team_ctrl.ext = &team_data;
			team_ctrl.Data();
			team_window.SetRect(0, 0, 1024, 700);
			team_window.Add(team_ctrl.SizePos());
			team_window.Open();
			team_window.SetRect(0, 0, team_window.GetSize().cx, team_window.GetSize().cy);
			team_window.Layout();
			Ctrl::ProcessEvents();
			ImageDraw team_image(team_window.GetSize());
			team_window.DrawCtrl(team_image);
			bool team_saved = PNGEncoder().SaveFile(AppendFileName(shot_dir, "agent-team.png"), team_image);
			team_window.Close();
			team_ctrl.ext = nullptr;
			ASSERT(team_saved);
			Cout() << "  Saved Playground screenshot via DrawCtrl.\n";
		}
		if(!win.IsOpen()) {
			win.SetRect(0, 0, 1024, 700);
			win.Open();
		}
		Ctrl::ProcessEvents();
		ASSERT(win.HasWorkspacePanesInCorrectAreas());
		int toolbar_height = win.GetToolbarHeight();
		for(int i = 0; i < win.app.tree_nodes.GetCount(); i++) {
			if(win.app.tree_nodes[i] && win.app.tree_nodes[i]->id == "Sessions") {
				win.app.tree.SetCursor(i);
				win.app.OnTreeCursor();
				break;
			}
		}
		Ctrl::ProcessEvents();
		ASSERT(win.GetToolbarHeight() == toolbar_height);
		ASSERT(win.HasWorkspacePanesInCorrectAreas());
		win.app.tree.SetCursor(0);
		win.app.OnTreeCursor();
		Ctrl::ProcessEvents();
		ASSERT(win.app.GetActiveCtrl() == nullptr);
		ASSERT(win.GetToolbarHeight() == toolbar_height);
		ASSERT(win.HasWorkspacePanesInCorrectAreas());
		win.app.AddNode(&win.app.GetRoot(), "Toolbar Test Folder", 0);
		Vector<String> toolbar_views = {
			"Agents Preview (Preview)", "General Chat", "Chat", "Debug", "Text Completion",
			"Agent Team", "Sessions", "Toolbar Test Folder"
		};
		for(const String& view_name : toolbar_views) {
			bool selected = false;
			for(int i = 0; i < win.app.tree_nodes.GetCount(); i++) {
				if(win.app.tree_nodes[i] && win.app.tree_nodes[i]->id == view_name) {
					win.app.tree.SetCursor(i);
					win.app.OnTreeCursor();
					selected = true;
					break;
				}
			}
			ASSERT(selected);
			Ctrl::ProcessEvents();
			ASSERT(win.GetToolbarHeight() == toolbar_height);
			ASSERT(win.HasWorkspacePanesInCorrectAreas());
		}
		win.SetRect(0, 0, 900, 600);
		Ctrl::ProcessEvents();
		ASSERT(win.HasWorkspacePanesInCorrectAreas());
		win.SetRect(0, 0, 1240, 760);
		win.Close();
		{
			PlaygroundWindow restored;
			restored.Open();
			Ctrl::ProcessEvents();
			ASSERT(restored.HasWorkspacePanesInCorrectAreas());
			restored.Close();
		}
		if(test_session_runtime)
			test_session_runtime->Shutdown();
		win.app.ClearExtensionCtrl();
		win.app.GetRoot().sub.Clear();
		if(!test_session_root.IsEmpty())
			DeleteFolderDeep(test_session_root);
#ifdef UPP_HEAP
		NoMemoryLeaksCheck = true;
#endif
		return;
	}

	win.Run();
}
