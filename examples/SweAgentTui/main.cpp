#include <CtrlLib/CtrlLib.h>
#include <SweAgent/SweAgent.h>
#include <Manager/Manager.h>
#include <mutex>
#include <thread>
#ifdef PLATFORM_TUI
#include <CtrlCore/TuiFontSys.h>
#include <CtrlCore/TuiDraw.h>
#endif
#include <TerminalCore/Cell.h>
#include "Markdown.h"
#include "Theme.h"
#include "ThemeEdit.h"
#include "Popup.h"
#include "StartFlow.h"
#include "ThreadList.h"
#include "ThreadView.h"
#include "ConfigMenu.h"
#include "ToolApproval.h"
#include "Transcript.h"
#include "ExitSummary.h"
#include "FrontPage.h"
#include "Picker.h"
#include "Commands.h"
#include "Recall.h"
#include "InputArchive.h"
#include "QwenImport.h"
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <cstring>
#endif

using namespace Upp;

class ScriptedProvider : public LlmProvider {
public:
	Vector<ChatMessage> script;
	int next = 0;
	bool fail = false;
	bool wait_for_cancel = false;
	bool stream = false;
	std::atomic<bool> started{false};
	std::atomic<int> observed_tool_count{-1};
	std::atomic<bool>* cancel = nullptr;
	GenerationUsage usage;

	bool ChatCompletion(const Vector<ChatMessage>&, const Vector<Tool*>& tools, const String&,
	                    ChatMessage& response) override
	{
		started.store(true);
		observed_tool_count.store(tools.GetCount());
		if(wait_for_cancel) {
			int64 deadline = msecs() + 5000;
			while((!cancel || !cancel->load()) && msecs() < deadline)
				Sleep(2);
			return false;
		}
		if(fail || next >= script.GetCount())
			return false;
		response = script[next++];
		usage.prompt_tokens = 7;
		usage.completion_tokens = 3;
		usage.total_tokens = 10;
		return true;
	}

	bool ChatCompletion(const Vector<ChatMessage>&, const String&, String&) override
	{
		return false;
	}
	bool ChatCompletionStream(const Vector<ChatMessage>& messages, const Vector<Tool*>& tools,
	                          const String& model, ChatMessage& response,
	                          Function<void(const String&)> on_delta) override
	{
		if(!stream) return ChatCompletion(messages, tools, model, response);
		started.store(true);
		observed_tool_count.store(tools.GetCount());
		if(fail || next >= script.GetCount()) return false;
		response = script[next++];
		int split = response.content.GetCount() / 2;
		if(split > 0) on_delta(response.content.Left(split));
		on_delta(response.content.Mid(split));
		usage.prompt_tokens = 7; usage.completion_tokens = 3; usage.total_tokens = 10;
		return true;
	}

	bool LoadApiKey() override { return true; }
	Vector<String> GetAllowedModels() override { return Vector<String>(); }
	void SetCancelToken(std::atomic<bool>* token) override { cancel = token; }
	GenerationUsage GetLastUsage() const override { return usage; }
};

class FakeEchoTool : public Tool {
	std::atomic<int>* calls_;

public:
	explicit FakeEchoTool(std::atomic<int>* calls) : calls_(calls) {}

	String GetName() const override { return "fake_echo"; }
	String GetDescription() const override { return "Return a deterministic test observation."; }
	ValueMap GetParametersSchema() const override { return ValueMap(); }
	Value Execute(const ValueMap&, const String&) const override
	{
		if(calls_)
			calls_->fetch_add(1);
		return "fake tool observation";
	}
};

static ChatMessage MakeToolCall(const String& id)
{
	ChatMessage message;
	message.role = MessageRole::ASSISTANT;
	message.content = "Calling the deterministic test tool.";
	message.reasoning = "Use the fake tool for the vertical-slice test.";
	ToolCall call;
	call.id = id;
	call.name = "fake_echo";
	call.arguments = "{}";
	message.tool_calls.Add(call);
	return message;
}

static ChatMessage MakeAssistantText(const String& text)
{
	ChatMessage message;
	message.role = MessageRole::ASSISTANT;
	message.content = text;
	return message;
}

static String FakeTaskPrompt()
{
	return "Run the fake tool\nand return its result.";
}

// F1/F6 header label: the explicitly linked folder when there is one, else the session's own
// workspace directory (the runtime resolves it absolute) -- "(not configured)" now means
// genuinely unset instead of lying about a working session.
static String ThreadWorkspaceLabel(const AgentSessionInfo& info)
{
	return !info.linked_workspace.IsEmpty() ? info.linked_workspace : info.workspace_dir;
}

static String NewTestWorkspace()
{
	return AppendFileName(GetTempPath(), "sweagent_tui_" + SessionStore::GenerateId());
}

// The fake replays' session catalog, and the broker's agent-runtime folder next to it: beside
// the session workspace, not in it, so the agent's tools (an `ls` in the workspace) never see
// the runtime's own files. A workspace the caller named (SWEAGENT_WORKSPACE) gets "sessions" in
// its parent folder, so the broker socket path is no longer than it was inside the workspace
// (a unix socket path has ~107 bytes); a temporary one gets "<workspace>-sessions".
static String ReplayCatalog(const String& workspace)
{
	String named = GetEnv("SWEAGENT_WORKSPACE");
	String folder = named.GetCount() && NormalizePath(named) == NormalizePath(workspace)
	                ? AppendFileName(GetFileFolder(NormalizePath(workspace)), "sessions")
	                : workspace + "-sessions";
	return AppendFileName(folder, "catalog.json");
}

static bool Check(bool condition, const String& message)
{
	if(!condition)
		Cerr() << "FAIL: " << message << "\n";
	return condition;
}

static bool HasSuccessfulToolTranscript(const Conversation& conversation, const String& final_text)
{
	String call_id;
	bool has_user = false;
	bool has_action = false;
	bool has_observation = false;
	bool has_final = false;
	for(int id : conversation.GetPath()) {
		const ConversationMessage& message = conversation.Get(id);
		if(message.role == "user" && message.content == FakeTaskPrompt())
			has_user = true;
		if(message.role == "assistant" && !message.reasoning.IsEmpty() && message.tool_calls.GetCount()) {
			has_action = true;
			call_id = message.tool_calls[0].id;
		}
		if(message.role == "tool" && message.tool_call_id == call_id &&
		   message.content == "fake tool observation")
			has_observation = true;
		if(message.role == "assistant" && message.content == final_text && message.tool_calls.IsEmpty())
			has_final = true;
	}
	return has_user && has_action && has_observation && has_final;
}

static bool HasConversationText(const Conversation& conversation, const String& text)
{
	for(int id : conversation.GetPath())
		if(conversation.Get(id).content.Find(text) >= 0)
			return true;
	return false;
}

static bool RunFakeAgentTests()
{
	String workspace = NewTestWorkspace();
	RealizeDirectory(workspace);
	bool ok = true;
	{
		ScriptedProvider provider;
		provider.script.Add(MakeToolCall("tui-call-1"));
		provider.script.Add(MakeAssistantText("Fake run completed."));
		std::atomic<int> tool_calls{0};
		Agent agent(4);
		agent.SetProvider(&provider);
		agent.config.workspace_dir = workspace;
		String session_id = SessionStore::GenerateId();
		agent.config.session_id = session_id;
		agent.config.model_name = "fake/model";
		agent.AddTool(new FakeEchoTool(&tool_calls));
		int actions = 0;
		int observations = 0;
		int finished = 0;
		int errors = 0;
		agent.WhenAction = [&](const String&, const ValueMap&) { actions++; };
		agent.WhenObservation = [&](const String&, const String&) { observations++; };
		agent.WhenFinished = [&](const String&) { finished++; };
		agent.WhenError = [&](const String&) { errors++; };

		bool task_ok = agent.ExecuteTask(FakeTaskPrompt());
		ok &= Check(task_ok, "scripted Agent task completes");
		ok &= Check(actions == 1 && observations == 1 && finished == 1 && errors == 0,
		            "progress/action/observation/final events are delivered");
		ok &= Check(tool_calls.load() == 1, "fake tool executes once");
		ok &= Check(HasSuccessfulToolTranscript(agent.conversation, "Fake run completed."),
		            "user/tool-call/tool-result/final transcript stays paired");
		AgentSession stored;
		ok &= Check(SessionStore::Load(workspace, agent.config.session_id, stored),
		            "completed conversation is persisted through SessionStore");
		ok &= Check(HasSuccessfulToolTranscript(stored.conversation, "Fake run completed."),
		            "persisted session retains tool result and final response");
		Agent resumed(4);
		resumed.config.workspace_dir = workspace;
		ok &= Check(resumed.ResumeSession(session_id) &&
		            HasSuccessfulToolTranscript(resumed.conversation, "Fake run completed."),
		            "existing SI session API resumes the same conversation");
	}
	{
		ScriptedProvider provider;
		provider.fail = true;
		Agent agent(2);
		agent.SetProvider(&provider);
		agent.config.workspace_dir = workspace;
		agent.config.session_id = SessionStore::GenerateId();
		String error;
		agent.WhenError = [&](const String& text) { error = text; };
		bool task_ok = agent.ExecuteTask("trigger a deterministic provider error");
		ok &= Check(!task_ok && error.Find("LLM ChatCompletion request failed") >= 0,
		            "provider error reaches the Agent error callback");
	}
	{
		ScriptedProvider alpha_provider, beta_provider;
		alpha_provider.script.Add(MakeAssistantText("Alpha answer"));
		beta_provider.script.Add(MakeAssistantText("Beta answer"));
		Agent alpha(2), beta(2);
		alpha.SetProvider(&alpha_provider);
		beta.SetProvider(&beta_provider);
		alpha.config.workspace_dir = beta.config.workspace_dir = workspace;
		alpha.config.session_id = SessionStore::GenerateId();
		do beta.config.session_id = SessionStore::GenerateId();
		while(beta.config.session_id == alpha.config.session_id);
		String alpha_id = alpha.config.session_id, beta_id = beta.config.session_id;
		bool alpha_ok = alpha.ExecuteTask("Alpha prompt");
		bool beta_ok = beta.ExecuteTask("Beta prompt");
		Agent resumed_alpha(2), resumed_beta(2);
		resumed_alpha.config.workspace_dir = resumed_beta.config.workspace_dir = workspace;
		bool loaded_alpha = resumed_alpha.ResumeSession(alpha_id);
		bool loaded_beta = resumed_beta.ResumeSession(beta_id);
		Vector<String> sessions = SessionStore::List(workspace);
		ok &= Check(alpha_ok && beta_ok && loaded_alpha && loaded_beta &&
		            FindIndex(sessions, alpha_id) >= 0 && FindIndex(sessions, beta_id) >= 0,
		            "two independent sessions are created, listed and resumed");
		ok &= Check(alpha_provider.observed_tool_count.load() == 0 && beta_provider.observed_tool_count.load() == 0,
		            "both direct-agent sessions keep tools disabled");
		ok &= Check(HasConversationText(resumed_alpha.conversation, "Alpha answer") &&
		            !HasConversationText(resumed_alpha.conversation, "Beta answer") &&
		            HasConversationText(resumed_beta.conversation, "Beta answer") &&
		            !HasConversationText(resumed_beta.conversation, "Alpha answer"),
		            "resumed sessions retain isolated transcripts");
	}
	{
		ScriptedProvider provider;
		provider.wait_for_cancel = true;
		Agent agent(2);
		agent.SetProvider(&provider);
		agent.config.workspace_dir = workspace;
		agent.config.session_id = SessionStore::GenerateId();
		String error;
		agent.WhenError = [&](const String& text) { error = text; };
		std::atomic<bool> result{true};
		Thread worker;
		worker.Run([&] { result.store(agent.ExecuteTask("cancel this deterministic task")); });
		int64 deadline = msecs() + 3000;
		while(!provider.started.load() && msecs() < deadline)
			Sleep(5);
		bool started = provider.started.load();
		agent.Cancel();
		worker.Wait();
		ok &= Check(started && !result.load() && error.Find("Task cancelled by user") >= 0,
		            "Agent::Cancel interrupts a blocked provider and reports cancellation");
	}
	DeleteFolderDeep(workspace);
	if(ok)
		Cout() << "SweAgentTui deterministic tests passed.\n";
	return ok;
}

class SessionReplayProvider : public LlmProvider {
public:
	String reply;
	std::atomic<int> observed_tools{-1};
	std::atomic<bool> hold{false};
	std::atomic<bool> hold_second{false};
	bool markdown_chunks = false;
	std::atomic<bool> fail{false};
	std::atomic<bool>* cancel = nullptr;
	// Thread view replay: a prompt that asks to run something gets a shell tool
	// call first (the session has no tools, so it fails), and every request
	// reports noctium-like usage for the footer's token counter.
	bool thread_view = false;
	// Tools replay (APPROVED_TOOLS): a prompt with "run" gets a real shell call; the
	// answer reports its output or the denial.
	bool tools = false;
	std::atomic<int> tool_call_count{0};
	// Kilo transcript replay: a Markdown answer whose reasoning streams in two parts (held
	// until F12, then the answer until F6), and for a prompt with "run" a shell call with
	// 14 output lines.
	bool kilo = false;
	std::atomic<bool> hold_reasoning{false};
	// Kilo composer replay: a short answer with kilo-sized usage (21.4K in), and for the
	// compaction request (Agent::CompactionPrompt) a Markdown summary of 2.0K tokens, held
	// until F6 so the running compaction can be captured.
	bool composer = false;
	std::atomic<bool> hold_compact{false};
	std::atomic<int> composer_requests{0};
	std::atomic<int64> usage_in{0}, usage_out{0};
	explicit SessionReplayProvider(const String& text) : reply(text) {}
	bool ComposerReply(const Vector<ChatMessage>& messages, ChatMessage& response) {
		bool compact = messages.GetCount() && messages.Top().role == MessageRole::USER &&
		               messages.Top().content == Agent::CompactionPrompt();
		while(compact && hold_compact.load() && (!cancel || !cancel->load())) Sleep(5);
		if(cancel && cancel->load()) return false;
		composer_requests++;
		response = MakeAssistantText(compact ? String("## Summary\n\n- The user greeted the agent; it offered help.\n"
		                                              "- Nothing is in progress.\n\n**Next:** wait for the user's request.")
		                                     : String("Hello! How can I help?"));
		usage_in.store(compact ? 21500 : 21400);
		usage_out.store(compact ? 2000 : 120);
		return true;
	}
	ChatMessage Respond(const Vector<ChatMessage>& messages) {
		if(kilo && messages.GetCount()) {
			const ChatMessage& last = messages.Top();
			if(last.role == MessageRole::TOOL)
				return MakeAssistantText("The command printed the numbers **1** to **14**, one per line.");
			if(last.role == MessageRole::USER && last.content.Find("run") >= 0) {
				ChatMessage call;
				call.role = MessageRole::ASSISTANT;
				ToolCall& tc = call.tool_calls.Add();
				tc.id = Format("kilo-call-%d", ++tool_call_count);
				tc.name = "shell";
				tc.arguments = "{\"command\":\"seq 1 14\"}";
				return call;
			}
			ChatMessage answer = MakeAssistantText(reply);
			answer.reasoning = "Planning a short Markdown sample for the user.\n"
			                   "It should show a heading, a list, code, a quote, a link, a table and a diff.";
			return answer;
		}
		if(tools && messages.GetCount()) {
			const ChatMessage& last = messages.Top();
			if(last.role == MessageRole::TOOL)
				return MakeAssistantText(last.content.StartsWith("Error: the user denied") ? String("The command was denied.")
				                         : "Command output: " + TrimBoth(last.content));
			if(last.role == MessageRole::USER && last.content.Find("run") >= 0) {
				ChatMessage call;
				call.role = MessageRole::ASSISTANT;
				ToolCall& tc = call.tool_calls.Add();
				tc.id = Format("tools-call-%d", ++tool_call_count);
				tc.name = "shell";
				// The noctium flow replay (thread view and tools) asks for noctium's `ls`.
				tc.arguments = thread_view ? String("{\"command\":\"ls\"}")
				               : Format("{\"command\":\"printf 'hello from shell %d\\\\n'\"}", (int)tool_call_count);
				return call;
			}
		}
		if(thread_view && messages.GetCount()) {
			const ChatMessage& last = messages.Top();
			if(last.role == MessageRole::TOOL)
				return MakeAssistantText("I couldn't run `ls`: tools are not enabled in this build yet.");
			if(last.role == MessageRole::USER && last.content.Find("run") >= 0) {
				ChatMessage call;
				call.role = MessageRole::ASSISTANT;
				ToolCall& tc = call.tool_calls.Add();
				tc.id = Format("thread-view-call-%d", ++tool_call_count);
				tc.name = "shell";
				tc.arguments = "{\"command\":\"ls\"}";
				return call;
			}
		}
		return MakeAssistantText(reply);
	}
	GenerationUsage GetLastUsage() const override {
		GenerationUsage u;
		if(composer) { u.prompt_tokens = (int)usage_in.load(); u.completion_tokens = (int)usage_out.load();
		               u.total_tokens = u.prompt_tokens + u.completion_tokens; return u; }
		if(thread_view || tools) { u.prompt_tokens = 2234; u.completion_tokens = 12; u.total_tokens = 2246; }
		return u;
	}
	bool ChatCompletion(const Vector<ChatMessage>& messages, const Vector<Tool*>& tools, const String&, ChatMessage& response) override {
		observed_tools.store(tools.GetCount());
		if(composer) return ComposerReply(messages, response);
		while(hold.load() && (!cancel || !cancel->load())) Sleep(5);
		if(cancel && cancel->load()) return false;
		if(fail.load()) return false;
		response = Respond(messages);
		return true;
	}
	bool ChatCompletion(const Vector<ChatMessage>&, const String&, String&) override { return false; }
	bool ChatCompletionStream(const Vector<ChatMessage>& messages, const Vector<Tool*>& tools,
	                          const String& model, ChatMessage& response,
	                          Function<void(const String&)> on_delta) override {
		observed_tools.store(tools.GetCount());
		if(composer) {
			if(!ComposerReply(messages, response)) return false;
			on_delta(response.content);
			return true;
		}
		while(hold.load() && (!cancel || !cancel->load())) Sleep(5);
		if(cancel && cancel->load()) return false;
		if(fail.load()) return false;
		if(thread_view || tools) {
			response = Respond(messages);
			if(!response.content.IsEmpty()) on_delta(response.content);
			return true;
		}
		response = MakeAssistantText(reply);
		int split = markdown_chunks ? reply.Find("echo hello") + 10 : reply.GetCount() / 2;
		if(split > 0) on_delta(reply.Left(split));
		while(hold_second.load() && (!cancel || !cancel->load())) Sleep(5);
		if(cancel && cancel->load()) return false;
		on_delta(reply.Mid(split));
		return true;
	}
	bool ChatCompletionStreamWithReasoning(const Vector<ChatMessage>& messages, const Vector<Tool*>& tools,
	                                       const String& model, ChatMessage& response,
	                                       Function<void(const String&)> on_delta,
	                                       Function<void(const String&)> on_reasoning) override {
		if(!kilo)
			return LlmProvider::ChatCompletionStreamWithReasoning(messages, tools, model, response, on_delta, on_reasoning);
		observed_tools.store(tools.GetCount());
		auto stopped = [&] { return cancel && cancel->load(); };
		response = Respond(messages);
		if(!response.reasoning.IsEmpty()) {
			int split = response.reasoning.Find('\n') + 1;
			on_reasoning(response.reasoning.Left(split));
			while(hold_reasoning.load() && !stopped()) Sleep(5);
			on_reasoning(response.reasoning.Mid(split));
			while(hold.load() && !stopped()) Sleep(5);
		}
		if(stopped()) return false;
		int half = response.content.GetCount() / 2;
		if(half > 0) on_delta(response.content.Left(half));
		if(response.content.GetCount() > half) on_delta(response.content.Mid(half));
		return true;
	}
	bool LoadApiKey() override { return true; }
	Vector<String> GetAllowedModels() override { return Vector<String>(); }
	void SetCancelToken(std::atomic<bool>* token) override { cancel = token; }
};

// The kilo transcript replay's Markdown answer: every styled element of the captures.
static const char *KILO_MARKDOWN =
	"# Hello, world!\n\n"
	"Here's some **bold**, *italic*, and `inline code`.\n\n"
	"- First item\n- Second item\n\n"
	"> A quoted line for emphasis.\n\n"
	"```sh\nls -l\n```\n\n"
	"See [Avaa demo](https://example.com/demo) for more.\n\n"
	"| Nimi | Tila | Linkki |\n|---|---|---|\n| Demo | Valmis | [Avaa demo](https://example.com/demo) |\n\n"
	"```diff\n--- demo-before\n+++ demo-after\n@@\n title: Demo\n-status: draft\n+status: ready\n```\n";

static bool RunComposerWorkflowTests();

// B2: a session's view state (AgentSessionInfo::view) is stored in the catalog, survives a
// new runtime on the same catalog, and a catalog written without it still loads.
static bool RunViewStateTests()
{
	String workspace = NewTestWorkspace();
	RealizeDirectory(workspace);
	String catalog = AppendFileName(workspace, "catalog.json");
	SessionReplayProvider fake("View answer");
	auto factory = [&](const AgentSessionInfo&) -> LlmProvider* { return &fake; };
	AgentConfig config;
	config.workspace_dir = workspace;
	config.model_name = "fake/model";
	config.provider_endpoint = "http://127.0.0.1/fake";
	String id, error;
	bool ok = true;
	{
		AgentSessionRuntime runtime(catalog, factory, AgentSessionToolPolicy::NO_TOOLS);
		ok &= Check(runtime.Create("viewstate", config, id, error), "view state: a session");
		AgentSessionInfo before;
		runtime.GetInfo(id, before);
		ok &= Check(runtime.SetViewState(id, "think:0", "360000", error) && runtime.SetViewState(id, "turn:1", "360000", error) &&
		            runtime.SetViewState(id, "open:think:0", "1", error) && runtime.SetViewState(id, "seen:1", "1797685740", error) &&
		            runtime.SetViewState(id, "gone", "x", error) && runtime.SetViewState(id, "gone", String(), error),
		            "view state: entries are stored, an empty value removes one");
		ok &= Check(!runtime.SetViewState("no-such-session", "think:0", "1", error) && !runtime.SetViewState(id, String(), "1", error),
		            "view state: an unknown session or an empty key is rejected");
		AgentSessionInfo after;
		runtime.GetInfo(id, after);
		ok &= Check(after.updated == before.updated && after.modified == before.modified,
		            "view state: the session's times do not change");
	}
	{
		AgentSessionRuntime again(catalog, factory, AgentSessionToolPolicy::NO_TOOLS);
		AgentSessionInfo info;
		ok &= Check(again.GetInfo(id, info) && info.view.GetCount() == 4 && info.view.Get("think:0", String()) == "360000" &&
		            info.view.Get("turn:1", String()) == "360000" && info.view.Get("open:think:0", String()) == "1" &&
		            info.view.Get("seen:1", String()) == "1797685740" && info.view.Find("gone") < 0,
		            "view state: a new runtime on the catalog reads it back");
	}
	// A catalog written before the view state (no "view" key) loads with an empty one.
	String json = LoadFile(catalog);
	int at = json.Find("\"view\":{");
	if(at >= 0) {
		int end = json.Find("}", at);
		if(end > at) json = json.Left(at) + "\"older\":{}" + json.Mid(end + 1);
	}
	SaveFile(catalog, json);
	ok &= Check(json.Find("\"view\":") < 0, "view state: the test catalog has no view key");
	{
		AgentSessionRuntime older(catalog, factory, AgentSessionToolPolicy::NO_TOOLS);
		AgentSessionInfo info;
		if(!Check(older.GetInfo(id, info) && info.view.IsEmpty() && info.name == "viewstate",
		          "view state: a catalog without it loads with an empty view state")) {
			ok = false;
			Cerr() << "catalog: " << json << "\n";
		}
	}
	DeleteFolderDeep(workspace);
	return ok;
}

static bool RunFakeSessionTests()
{
	String workspace = NewTestWorkspace();
	RealizeDirectory(workspace);
	String catalog = AppendFileName(workspace, "catalog.json");
	SessionReplayProvider alpha("Alpha answer"), beta("Beta answer");
	AgentConfig config;
	config.workspace_dir = workspace;
	config.model_name = "fake/model";
	config.provider_endpoint = "http://127.0.0.1/fake";
	String a, b, error;
	bool ok = RunComposerWorkflowTests();
	std::mutex events_mutex;
	String streamed_alpha;
	int alpha_complete = 0, alpha_error = 0, alpha_cancelled = 0;
	int64 alpha_sequence = 0;
	bool alpha_sequence_ok = true;
	{
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo& info) -> LlmProvider* {
			return info.name == "Alpha" ? &alpha : &beta;
		}, AgentSessionToolPolicy::NO_TOOLS, AgentSessionTextStreamPolicy::TEXT_DELTAS);
		runtime.WhenStream = [&](const AgentSessionStreamEvent& event) {
			std::lock_guard<std::mutex> lock(events_mutex);
			if(event.session_id != a) return;
			if(event.sequence != alpha_sequence++) alpha_sequence_ok = false;
			if(event.kind == AgentSessionStreamKind::TEXT_DELTA) streamed_alpha << event.text;
			else {
				if(event.kind == AgentSessionStreamKind::COMPLETE) alpha_complete++;
				else if(event.kind == AgentSessionStreamKind::STREAM_ERROR) alpha_error++;
				else if(event.kind == AgentSessionStreamKind::CANCELLED) alpha_cancelled++;
				alpha_sequence = 0;
			}
		};
		ok &= Check(runtime.IsBrokerReady(), "isolated session broker starts");
		{
			// A second runtime on the same path finds our own live broker; the takeover cannot
			// signal the process it runs in, so it refuses -- and leaves the running broker whole.
			AgentSessionRuntime twin(catalog, [&](const AgentSessionInfo&) -> LlmProvider* { return &alpha; },
			                         AgentSessionToolPolicy::NO_TOOLS);
			ok &= Check(!twin.IsBrokerReady() && !twin.BrokerTakeover().IsEmpty(),
			            "a colliding runtime reports the takeover outcome instead of dying silently");
		}
		ok &= Check(runtime.IsBrokerReady(), "the refused takeover left the running broker alone");
		bool made_a = runtime.Create("Alpha", config, a, error);
		bool made_b = runtime.Create("Beta", config, b, error);
		ok &= Check(made_a && made_b && a != b && runtime.List().GetCount() == 2, "runtime creates two distinct sessions");
		bool sent_a = made_a && runtime.Send(a, "Alpha prompt", error);
		bool sent_b = made_b && runtime.Send(b, "Beta prompt", error);
		ok &= Check(sent_a && sent_b, "runtime accepts both fake prompts");
		AgentSessionInfo ia, ib;
		int64 deadline = msecs() + 5000;
		while(msecs() < deadline) {
			bool stream_done;
			{
				std::lock_guard<std::mutex> lock(events_mutex);
				stream_done = alpha_complete == 1;
			}
			if(runtime.GetInfo(a, ia) && runtime.GetInfo(b, ib) &&
			   ia.status == "ready" && ib.status == "ready" &&
			   alpha.observed_tools.load() >= 0 && beta.observed_tools.load() >= 0 && stream_done) break;
			Sleep(5);
		}
		Conversation ca, cb;
		ok &= Check(runtime.GetConversation(a, ca) && runtime.GetConversation(b, cb) &&
		            HasConversationText(ca, "Alpha answer") && !HasConversationText(ca, "Beta answer") &&
		            HasConversationText(cb, "Beta answer") && !HasConversationText(cb, "Alpha answer"),
		            "runtime session snapshots remain isolated");
		{
			std::lock_guard<std::mutex> lock(events_mutex);
			ok &= Check(streamed_alpha == "Alpha answer" && alpha_complete == 1 && alpha_sequence_ok &&
			            HasConversationText(ca, streamed_alpha) && ca.GetPath().GetCount() > 0,
			            "ordered deltas assemble once and COMPLETE reconciles to the final snapshot");
		}
		ok &= Check(alpha.observed_tools.load() == 0 && beta.observed_tools.load() == 0 &&
		            ia.status == "ready" && ib.status == "ready", "no-tools fake turns reach ready");
		alpha.hold.store(true);
		alpha.observed_tools.store(-1);
		bool sent_cancel = runtime.Send(a, "Cancel prompt", error);
		deadline = msecs() + 5000;
		while(msecs() < deadline) {
			if(runtime.GetInfo(a, ia) && ia.status == "running" && alpha.observed_tools.load() >= 0) break;
			Sleep(5);
		}
		bool entered = ia.status == "running" && alpha.observed_tools.load() >= 0;
		ok &= Check(entered && !runtime.Archive(a, error) && runtime.List(false).GetCount() == 2,
		            "a running session cannot be archived");
		bool paused = runtime.Pause(a, error);
		deadline = msecs() + 5000;
		while(msecs() < deadline) {
			if(runtime.GetInfo(a, ia) && ia.status == "paused") break;
			Sleep(5);
		}
		alpha.hold.store(false);
		bool resumed_after_cancel = runtime.Resume(a, false, error);
		ok &= Check(sent_cancel && entered && paused && ia.status == "paused" && resumed_after_cancel,
		            "running session stops and resumes through runtime API");
		{
			std::lock_guard<std::mutex> lock(events_mutex);
			ok &= Check(alpha_cancelled == 1, "cancelled turn emits one CANCELLED terminal event");
		}
		alpha.fail.store(true);
		bool sent_failure = runtime.Send(a, "Fail prompt", error);
		deadline = msecs() + 5000;
		while(msecs() < deadline) {
			if(runtime.GetInfo(a, ia) && ia.status == "error") break;
			Sleep(5);
		}
		ok &= Check(sent_failure && ia.status == "error" && !ia.last_error.IsEmpty(),
		            "failed runtime turn reports error status");
		{
			std::lock_guard<std::mutex> lock(events_mutex);
			ok &= Check(alpha_error == 1, "failed turn emits one ERROR terminal event");
		}
		alpha.fail.store(false);
	}
	String legacy_id;
	{
		AgentSession legacy;
		bool loaded = SessionStore::Load(workspace, a, legacy);
		do legacy_id = SessionStore::GenerateId();
		while(SessionStore::Exists(workspace, legacy_id));
		legacy.id = legacy_id;
		ok &= Check(loaded && SessionStore::Save(workspace, legacy), "legacy session fixture is persisted");
	}
	{
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo& info) -> LlmProvider* {
			return info.name == "Alpha" ? &alpha : &beta;
		}, AgentSessionToolPolicy::NO_TOOLS);
		Conversation ca, cb;
		bool restored = runtime.GetConversation(a, ca) && runtime.GetConversation(b, cb);
		AgentSessionInfo recovered_a, recovered_b;
		bool recovered = runtime.GetInfo(a, recovered_a) && runtime.GetInfo(b, recovered_b);
		ok &= Check(recovered && recovered_a.status == "paused" && recovered_b.status == "paused",
		            "recovered sessions report paused rather than inferred completion");
		bool resumed_a = runtime.Resume(a, false, error);
		bool resumed_b = runtime.Resume(b, false, error);
		ok &= Check(restored && resumed_a && resumed_b &&
		            HasConversationText(ca, "Alpha answer") && !HasConversationText(ca, "Beta answer") &&
		            HasConversationText(cb, "Beta answer") && !HasConversationText(cb, "Alpha answer"),
		            "runtime reloads and resumes both isolated session histories");
		String imported;
		bool imported_ok = runtime.Import("Imported", legacy_id, config, imported, error);
		Conversation ci;
		ok &= Check(imported_ok && imported == legacy_id && runtime.GetConversation(imported, ci) &&
		            HasConversationText(ci, "Alpha answer") && !HasConversationText(ci, "Beta answer"),
		            "existing SessionStore history imports with its original ID");
	}
	DeleteFolderDeep(workspace);
	return ok;
}

// F6 interrupt then steer, and the resume-after-quit wall behind it (Seppo's 2026-12-30 unix-user
// report): a user-typed pending message carries its own approval and must deliver on plain resume,
// while an external peer message stays held for explicit approval exactly as before.
static bool RunSteerRecoveryTests()
{
	String workspace = NewTestWorkspace();
	RealizeDirectory(workspace);
	String catalog = AppendFileName(workspace, "catalog.json");
	SessionReplayProvider steer_provider("Steer answer"), peer_provider("Peer answer");
	AgentConfig config;
	config.workspace_dir = workspace;
	config.model_name = "fake/model";
	config.provider_endpoint = "http://127.0.0.1/fake";
	auto factory = [&](const AgentSessionInfo& info) -> LlmProvider* {
		return info.name == "Steer" ? &steer_provider : &peer_provider;
	};
	String steer_id, peer_id, error;
	bool ok = true;
	{
		AgentSessionRuntime runtime(catalog, factory, AgentSessionToolPolicy::NO_TOOLS);
		ok &= Check(runtime.Create("Steer", config, steer_id, error) &&
		            runtime.Create("Peer", config, peer_id, error), "steer-recovery: both sessions created");
		ok &= Check(runtime.Send(steer_id, "first prompt", error) && runtime.Send(peer_id, "peer prompt", error),
		            "steer-recovery: baseline prompts accepted");
		AgentSessionInfo info;
		int64 deadline = msecs() + 5000;
		while(msecs() < deadline) {
			if(runtime.GetInfo(steer_id, info) && info.status == "ready" &&
			   runtime.GetInfo(peer_id, info) && info.status == "ready") break;
			Sleep(5);
		}
		ok &= Check(runtime.Pause(steer_id, error) && runtime.Pause(peer_id, error),
		            "steer-recovery: F6-equivalent pause succeeds on both");
		deadline = msecs() + 5000;
		while(msecs() < deadline) {
			if(runtime.GetInfo(steer_id, info) && info.status == "paused" &&
			   runtime.GetInfo(peer_id, info) && info.status == "paused") break;
			Sleep(5);
		}
		ok &= Check(info.status == "paused", "steer-recovery: sessions rest paused after interrupt");
	}
	{
		// Leg 1: the reported dead end. A fresh runtime over the same catalog is the
		// quit-and-relaunch recovery; a user steer typed into it must NOT raise needs_review,
		// and Resume(approve_pending=false) must deliver it.
		AgentSessionRuntime runtime(catalog, factory, AgentSessionToolPolicy::NO_TOOLS);
		AgentSessionInfo info;
		ok &= Check(runtime.GetInfo(steer_id, info) && info.status == "paused",
		            "steer-recovery: recovered session rests paused");
		ok &= Check(runtime.Send(steer_id, "steer while stopped", error), "steer-recovery: steer accepted");
		ok &= Check(runtime.GetInfo(steer_id, info) && !info.needs_review,
		            "steer-recovery: a user-typed steer is its own approval after recovery");
		ok &= Check(runtime.Resume(steer_id, false, error),
		            "steer-recovery: plain resume delivers the steer (the old wall is gone)");
		int64 deadline = msecs() + 5000;
		while(msecs() < deadline) {
			if(runtime.GetInfo(steer_id, info) && info.status == "ready" && info.pending_messages.IsEmpty()) break;
			Sleep(5);
		}
		Conversation c;
		ok &= Check(info.status == "ready" && info.pending_messages.IsEmpty() &&
		            runtime.GetConversation(steer_id, c) && HasConversationText(c, "Steer answer"),
		            "steer-recovery: the steered turn ran to ready");
	}
	{
		// Leg 2: the guard rail still holds. A peer-agent message into a recovered session is
		// kept for explicit approval; approve_pending=false refuses, true delivers it.
		AgentSessionRuntime runtime(catalog, factory, AgentSessionToolPolicy::NO_TOOLS);
		AgentSessionInfo info;
		bool waits = false;
		ok &= Check(runtime.SendFrom(peer_id, steer_id, "peer note", waits, error),
		            "steer-recovery: peer message queues into the recovered session");
		ok &= Check(runtime.GetInfo(steer_id, info) && info.needs_review && info.status == "needs review" &&
		            info.pending_messages.GetCount() == 1 && info.pending_messages.Top().sender == peer_id,
		            "steer-recovery: an external sender stays held for review");
		ok &= Check(!runtime.Resume(steer_id, false, error),
		            "steer-recovery: plain resume refuses while an external message awaits approval");
		ok &= Check(runtime.Resume(steer_id, true, error),
		            "steer-recovery: explicit approval delivers the held peer message");
		int64 deadline = msecs() + 5000;
		while(msecs() < deadline) {
			if(runtime.GetInfo(steer_id, info) && info.status == "ready" && info.pending_messages.IsEmpty()) break;
			Sleep(5);
		}
		ok &= Check(info.status == "ready" && info.pending_messages.IsEmpty(),
		            "steer-recovery: the approved message drains into a completed turn");
	}
	DeleteFolderDeep(workspace);
	return ok;
}

// DocEdit's one-pixel left border covers a whole terminal cell in TUI.
// Restore each visible visual line's first character after the base paint.
// Transcript paragraph styles (TranscriptStyle, TranscriptRole) are in Transcript.h.

// Field equality of two styled rows -- the streaming fast path in RenderConversation only
// appends a tail when every shared row is byte- and style-identical.
static bool SameStyledLine(const StyledLine& a, const StyledLine& b) {
	if(a.text != b.text || a.style != b.style || a.fill != b.fill ||
	   a.fill_from != b.fill_from || a.fill_to != b.fill_to || a.toggle != b.toggle ||
	   a.spans.GetCount() != b.spans.GetCount())
		return false;
	for(int i = 0; i < a.spans.GetCount(); i++)
		if(a.spans[i].from != b.spans[i].from || a.spans[i].count != b.spans[i].count ||
		   a.spans[i].style != b.spans[i].style || a.spans[i].paper != b.spans[i].paper)
			return false;
	return true;
}

class TuiDocEdit : public ThemeEdit {
 bool transcript_style_ = false;
 bool default_paper_ = false;
 String ghost_; // the idle hint drawn dimmed over an empty pane (kilo's placeholder)
 const ThemeRole *ink_role_ = nullptr;
 const ThemeRole *paper_role_ = nullptr;
 Vector<int> paragraph_styles_;
 Vector<StyledLine> styled_; // the styled transcript: one entry per paragraph (themes with message_panels)
 bool copy_on_select_ = false; // the theme's copy_on_select: selected cells in the selection roles
 void PaintStyledLine(Draw& w, const StyledLine& line, Fmt& fmt, int y, int p, int sell, int selh);

protected:
	// Lazy layout index (Seppo 2027-01-01, the sluggish-long-thread fix): the top-Y of every
	// paragraph (DocEdit's GetY convention) and its character position, maintained
	// incrementally through the line-vector hooks below. Paint/LineAt/SetSb then reach the
	// viewport by binary search instead of rescanning -- and re-wrapping -- the whole
	// document on every repaint; cost follows the visible rows and the changed tail.
	Vector<int64> tops_, charpos_;
	int           tops_upto_ = 0;      // valid prefix length of tops_/charpos_
	int           tops_cx_   = -1;     // wrap width the index was built for
	void TopsTruncate(int upto) {
		if(tops_upto_ > upto) {
			tops_.Remove(upto, tops_upto_ - upto);
			charpos_.Remove(upto, tops_upto_ - upto);
		}
		tops_upto_ = upto;
	}
	void EnsureTops(int upto) {
		upto = min(upto, para.GetCount());
		if(cx != tops_cx_) { TopsTruncate(0); tops_cx_ = cx; }
		while(tops_upto_ < upto) {
			int64 y = tops_upto_ ? tops_.Top() + GetHeight(tops_upto_ - 1) : 1;
			int64 c = tops_upto_ ? charpos_.Top() + GetLineLength(tops_upto_ - 1) + 1 : 0;
			tops_.Add(y);
			charpos_.Add(c);
			tops_upto_++;
		}
	}
	// The first paragraph whose box reaches into the viewport (heights are positive, so the
	// predicate is monotone and the search is a binary search over the index).
	int FirstVisibleRow() {
		int n = para.GetCount();
		if(!n)
			return 0;
		EnsureTops(n);
		int lo = 0, hi = n - 1;
		while(lo < hi) {
			int mid = (lo + hi) / 2;
			if(int(tops_[mid]) - 1 - int(sb) + GetHeight(mid) > 0)
				hi = mid;
			else
				lo = mid + 1;
		}
		return lo;
	}
	// The line-vector hooks keep the index aligned with DocEdit's own para vector. An insert
	// or remove shifts paragraphs, so validity only survives up to the change point; entries
	// past it are recomputed on demand (cached heights make the shared prefix free).
	void ClearLines() override { DocEdit::ClearLines(); TopsTruncate(0); }
	void InsertLines(int line, int count) override {
		DocEdit::InsertLines(line, count);
		TopsTruncate(min(tops_upto_, line));
		tops_.Insert(line, int64(0), count);
		charpos_.Insert(line, int64(0), count);
	}
	void RemoveLines(int line, int count) override {
		DocEdit::RemoveLines(line, count);
		tops_.Remove(line, count);
		charpos_.Remove(line, count);
		TopsTruncate(min(tops_upto_, line));
	}
	// Same scrollbar as DocEdit::SetSb, but the total comes from the maintained index instead
	// of an O(document) sum -- and stays exact, because the index IS the height table.
	void SetSb() override {
		Size sz = GetSize();
		cx = max(Draw::GetStdFontCy(), sz.cx - 2);
		sb.SetPage(sz.cy);
		int n = para.GetCount();
		EnsureTops(n);
		sb.SetTotal(n ? int(min<int64>(INT_MAX, tops_.Top() + GetHeight(n - 1))) + 2 : 3);
		PlaceCaret(false);
	}
public:
	// A mouse selection ended (themes with copy_on_select): the caller copies it.
	Event<> WhenSelected;
	// The selected cells get the theme's selection roles in PaintStyledLine; DocEdit's own
	// selection paper (whose rectangles need not match the cells) is left out.
	void CopyOnSelect() { copy_on_select_ = true; SetColor(PAPER_SELECTED, Null); }
	void LeftUp(Point p, dword flags) override {
		bool drag = HasCapture() || IsSelection();
		DocEdit::LeftUp(p, flags);
		if(copy_on_select_ && drag && IsSelection()) WhenSelected();
	}
	Event<> WhenViewportChanged;
	// A click on a block's toggle row (tool "…" / "Click to expand", "+ Thought").
	Event<const String&> WhenToggle;
	void SetStyledLines(Vector<StyledLine>&& lines) { styled_ = pick(lines); Refresh(); }
	void ClearStyledLines() { if(styled_.GetCount()) { styled_.Clear(); Refresh(); } }
	// Streaming fast path (Seppo 2027-01-01, the sluggish-long-thread fix): when a render only
	// GROWS the document -- the new text starts with the whole rendered text and every shared
	// row kept its style -- append just the delta instead of replacing the document. The
	// cached heights of the shared prefix survive, so a stream delta costs the delta, not the
	// conversation. The caller falls back to the full replace whenever these say no.
	bool StyledTailMatches(const Vector<StyledLine>& lines) const {
		if(styled_.GetCount() > lines.GetCount())
			return false;
		for(int i = 0; i < styled_.GetCount(); i++)
			if(!SameStyledLine(styled_[i], lines[i]))
				return false;
		return true;
	}
	void ExtendStyledLines(const Vector<StyledLine>& lines) {
		for(int i = styled_.GetCount(); i < lines.GetCount(); i++)
			styled_.Add(lines[i]);
	}
	bool StylesTailMatches(const Vector<int>& styles) const {
		if(paragraph_styles_.GetCount() > styles.GetCount())
			return false;
		for(int i = 0; i < paragraph_styles_.GetCount(); i++)
			if(paragraph_styles_[i] != styles[i])
				return false;
		return true;
	}
	void ExtendParagraphStyles(const Vector<int>& styles) {
		for(int i = paragraph_styles_.GetCount(); i < styles.GetCount(); i++)
			paragraph_styles_.Add(styles[i]);
	}
	// Append `suffix` (the exact tail growth over the current document) with ReplaceSnapshot's
	// follow semantics: stick to the bottom when it was already there (or forced), else restore
	// the reader's scroll and caret.
	void RetargetAppend(const String& suffix, bool force_bottom) {
		bool follow = force_bottom || AtBottom();
		EditPos old = GetEditPos();
		if(suffix.GetCount())
			Append(suffix);
		if(follow) { SetCursor(GetLength()); sb.End(); }
		else { SetCursor(min<int64>(old.cursor, GetLength())); sb.Set(old.sby); }
	}
	// The hint shown dimmed while the pane is empty; empty removes it. Right (the composer's
	// chord in SessionWindow) writes it into the edit as real text.
	void GhostHint(const String& hint) { if(ghost_ != hint) { ghost_ = hint; Refresh(); } }
	String Ghost() const { return ghost_; }
	// The transcript paper role (Null keeps the terminal default paper).
	void PaperRole(const ThemeRole& role) { paper_role_ = &role; }
	// The toggle key of the block at or above the cursor row, for the toggle key.
	String ToggleNearCursor() const {
		int pos = (int)min<int64>(GetCursor(), GetLength());
		int line = GetLinePos(pos);
		for(int i = min(line, styled_.GetCount() - 1); i >= 0; i--)
			if(styled_[i].toggle.GetCount()) return styled_[i].toggle;
		return String();
	}
	void LeftDown(Point p, dword flags) override {
		if(styled_.GetCount()) {
			int line = LineAt(p);
			if(line >= 0 && line < styled_.GetCount() && styled_[line].toggle.GetCount()) {
				SetFocus();
				WhenToggle(styled_[line].toggle);
				return;
			}
		}
		DocEdit::LeftDown(p, flags);
	}
	// The paragraph painted at p, by the same arithmetic as Paint: paragraph i starts at
	// y = 1 - sb + (heights above). The scroll position need not be a whole number of
	// cells, so DocEdit's GetMousePos (the pixel under p) can name the paragraph above
	// the one a TUI cell shows; in the TUI a paragraph owns the cell rows its text lands on.
	int LineAt(Point p) {
		int h = max(1, CellSize().cy);
		auto floor_div = [](int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); };
		int y = 1 - int(sb);
		for(int i = 0; i < para.GetCount() && y <= p.y + h; i++) {
			// The cached paragraph height IS fmt-lines * font-height + after (DocEdit::GetHeight),
			// so the hit test needs no wrap computation -- only the cheap cached sum.
			int height = GetHeight(i) - after;
#ifdef flagTUI
			int top = floor_div(y, h) * h;
#else
			int top = y - 1;
#endif
			if(p.y >= top && p.y < top + max(height, 1))
				return i;
			y += GetHeight(i);
		}
		return -1;
	}
	TuiDocEdit() { sb.WhenScroll = [this] { Scroll(); WhenViewportChanged(); }; }
	void TranscriptStyle() { transcript_style_ = true; }
	void SetParagraphStyles(const Vector<int>& styles) { paragraph_styles_ = clone(styles); Refresh(); }
	void TerminalDefaultPaper() { default_paper_ = true; NoBackground(); EofLine(false); }
	// Ink role for an editor that is not a transcript (the Input pane).
	void InkRole(const ThemeRole& role) { ink_role_ = &role; SetColor(TextCtrl::INK_NORMAL, role.Ink(SColorText())); }
	bool DispatchKey(dword key, int count = 1) { return DocEdit::Key(key, count); }
	bool AtBottom() const { return sb.Get() >= max(0, sb.GetTotal() - sb.GetPage()); }
	int ScrollPosition() const { return sb.Get(); }
	int ScrollMaximum() const { return max(0, sb.GetTotal() - sb.GetPage()); }
	int ScrollPage() const { return sb.GetPage(); }
	// Whole cells that fit on one row before DocEdit wraps it (its width less the scroll bar);
	// no limit (1 << 20) before the first layout.
	int TextColumns() const { return cx > 0 ? cx / max(1, CellSize().cx) : 1 << 20; }
	void PageUpView() { sb.PrevPage(); }
	void PageDownView() { sb.NextPage(); }
	// The scroll bar one cell wide, as the TUI skin makes it, so that the scroll overlay covers
	// it in GUI builds too (and the mouse still drags it under the overlay).
	void CellScrollBar() {
		static ScrollBar::Style style = ScrollBar::StyleDefault();
		style.barsize = style.thumbwidth = CellSize().cx;
		sb.SetStyle(style);
	}
	void EndView() { sb.End(); }
	void RestoreView(const EditPos& pos) { SetCursor(min<int64>(pos.cursor, GetLength())); sb.Set(pos.sby); }
	void ReplaceSnapshot(const String& text, bool force_bottom = false) {
		EditPos old = GetEditPos();
		bool follow = force_bottom || AtBottom();
		Set(text);
		if(follow) SetCursor(GetLength());
		else { SetCursor(min<int64>(old.cursor, GetLength())); sb.Set(old.sby); }
	}
	// The editor's own paper: the role paper or the default paper (TerminalDefaultPaper),
	// else DocEdit's paper color.
	void PaintPaper(Draw& w)
	{
		if(!default_paper_)
			w.DrawRect(GetSize(), color[IsShowEnabled() && !IsReadOnly() ? PAPER_NORMAL : PAPER_READONLY]);
		else if(paper_role_)
			PaintRoleBackground(w, GetSize(), *paper_role_);
		else
			PaintDefaultPaper(w, GetSize());
	}
	// Before text that is already drawn is drawn again in a role: in GUI builds the paper of `r`
	// again, so each glyph shows once (glyphs drawn twice look heavier). A TUI cell drawn again
	// replaces the old one, so TUI builds paint nothing here.
	void ClearForRedraw(Draw& w, const Rect& r)
	{
#ifndef PLATFORM_TUI
		w.Clip(r);
		PaintPaper(w);
		w.End();
#else
		(void)w; (void)r;
#endif
	}
	void Paint(Draw& w) override
	{
		if(default_paper_)
			PaintPaper(w);
		DocEdit::Paint(w);
#ifdef PLATFORM_TUI
		// The idle hint (kilo's placeholder) over an empty, unstyled pane: dimmed, from the
		// first text cell, clipped to what fits.
		if(ghost_.GetCount() && GetLength() == 0 && !styled_.GetCount()) {
			Size cs = CellSize();
			WString g = ToUnicode(ghost_, CHARSET_UTF8);
			int cells = max(0, (GetSize().cx - cs.cx) / cs.cx);
			if(g.GetCount() > cells) g = g.Left(cells);
			const ThemeRole& ghost_role = IsNull(ActiveTheme().muted.color) ? ActiveTheme().picker_muted : ActiveTheme().muted;
			w.DrawText(1, 1, g, ghost_role.Apply(font), ghost_role.Ink(color[INK_NORMAL]));
		}
#endif
		// Start at the first visible paragraph (binary search over the layout index): the
		// paragraphs above the viewport cost nothing per repaint however long the thread is.
		int i0 = FirstVisibleRow();
		int y = int(tops_[i0]) - 1 - int(sb);
		int pos = int(charpos_[i0]);
		int sell, selh;
		GetSelection32(sell, selh);
		for(int i = i0; i < para.GetCount() && y < GetSize().cy; i++) {
			WString raw = GetWLine(i);
			int style = i < paragraph_styles_.GetCount() ? paragraph_styles_[i] : 0;
			const ThemeRole& role = TranscriptRole(style);
			Fmt fmt = Format(raw);
			int p = pos;
			if(i < styled_.GetCount()) {
				PaintStyledLine(w, styled_[i], fmt, y, p, sell, selh);
				y += fmt.line.GetCount() * fmt.fi.GetHeight() + after;
				pos += GetLineLength(i) + 1;
				continue;
			}
			for(int line = 0; line < fmt.line.GetCount(); line++) {
				int first = fmt.line[line];
				int count = fmt.LineEnd(line) - first;
				if(count > 0 && y + fmt.fi.GetHeight() > 0) {
					Color ink = p >= sell && p < selh ? color[INK_SELECTED] :
					            IsShowEnabled() ? color[INK_NORMAL] : color[INK_DISABLED];
					if(transcript_style_ && !role.IsDefault() && !(p < selh && p + count > sell)) {
						ClearForRedraw(w, Rect(0, y, GetSize().cx, y + fmt.fi.GetHeight()));
						w.DrawText(1, y, ~fmt.text + first, role.Apply(font), role.Ink(ink),
						           count, fmt.width + first);
					}
#ifdef PLATFORM_TUI
					else {
						// DocEdit's one-pixel left border is the whole first cell in the TUI: put the
						// first character back (a GUI border pixel leaves it alone).
						if(p >= sell && p < selh) {
							Size cell = CellSize();
							w.DrawRect(0, y - 1, cell.cx, cell.cy, color[PAPER_SELECTED]);
						}
						w.DrawText(1, y, ~fmt.text + first, font, ink, 1, fmt.width + first);
					}
#endif
					// A Null role ink is the terminal's default ink, as in noctium (SGR 39).
					if(transcript_style_ && !(p < selh && p + count > sell))
						ApplyRoleInk(w, Rect(0, y - 1, GetSize().cx, y - 1 + fmt.fi.GetHeight()), role);
				}
				p += count;
				y += fmt.fi.GetHeight();
			}
			y += after;
			pos += GetLineLength(i) + 1;
		}
		if(ink_role_ && sell == selh)
			ApplyRoleInk(w, GetSize(), *ink_role_);
	}
};

// One styled row: the panel fill, the base ink, then each span with its role and
// paper. A row that touches the selection keeps DocEdit's selection painting.
void TuiDocEdit::PaintStyledLine(Draw& w, const StyledLine& line, Fmt& fmt, int y, int p, int sell, int selh)
{
	Size cell = CellSize();
	int h = fmt.fi.GetHeight();
	for(int vl = 0; vl < fmt.line.GetCount(); vl++, y += h) {
		int first = fmt.line[vl];
		int count = fmt.LineEnd(vl) - first;
		int start = p + first;
		if(y + h <= 0 || y - 1 >= GetSize().cy)
			continue;
		bool selected = start < selh && start + count > sell;
		if(selected && !copy_on_select_)
			continue;
		Rect row(0, y - 1, GetSize().cx, y - 1 + h);
		ClearForRedraw(w, Rect(0, y, GetSize().cx, y + h)); // DocEdit's own text of this row
		if(line.fill >= 0) {
			const ThemeRole& fill = TranscriptRole(line.fill);
			if(!IsNull(fill.color))
				w.DrawRect(line.fill_from * cell.cx, y - 1, max(0, line.fill_to - line.fill_from) * cell.cx, h, fill.Ink(Null));
		}
		Vector<int> xs; // x of each character of this visual line, and its end
		xs.Add(1);
		for(int k = 0; k < count; k++) xs.Add(xs.Top() + fmt.width[first + k]);
		const ThemeRole& base = TranscriptRole(line.style);
		if(count > 0) {
			auto base_text = [&](int a, int b) { // characters a..b of the row in the base role
				if(a < b)
					DrawCellText(w, xs[a - first], y, ~fmt.text + a, b - a, base.Apply(font), base.Ink(SColorText()),
					             fmt.width + a, Point(xs[a - first] - 1, y - 1));
			};
#ifdef PLATFORM_TUI
			base_text(first, first + count); // a span drawn later replaces its cells
#else
			// A glyph drawn twice looks heavier: the span characters are drawn by their span only
			// (the spans of a row are in order and do not overlap).
			int from = first;
			for(const StyledSpan& s : line.spans) {
				int a = max(s.from, first), b = min(s.from + s.count, first + count);
				if(a >= b) continue;
				base_text(from, a);
				from = max(from, b);
			}
			base_text(from, first + count);
#endif
			ApplyRoleInk(w, Rect(0, y - 1, xs.Top(), y - 1 + h), base);
		}
		for(const StyledSpan& s : line.spans) {
			int a = max(s.from, first), b = min(s.from + s.count, first + count);
			if(a >= b) continue;
			int xa = xs[a - first], xb = xs[b - first];
			if(s.paper >= 0) {
				const ThemeRole& paper = TranscriptRole(s.paper);
				if(!IsNull(paper.color)) w.DrawRect(xa - 1, y - 1, xb - xa, h, paper.Ink(Null));
			}
			const ThemeRole& role = TranscriptRole(s.style);
			DrawCellText(w, xa, y, ~fmt.text + a, b - a, role.Apply(font), role.Ink(base.Ink(SColorText())), fmt.width + a,
			             Point(xa - 1, y - 1));
			ApplyRoleInk(w, Rect(xa - 1, y - 1, xb - 1, y - 1 + h), role);
		}
		if(selected) {
			// Only the selected characters, inverted as kilo shows them (155503.338).
			const Theme& t = ActiveTheme();
			int a = max(sell - p, first), b = min(selh - p, first + count);
			if(a < b) {
				int xa = xs[a - first], xb = xs[b - first];
				w.DrawRect(xa - 1, y - 1, xb - xa, h, t.selection_bg.Ink(SColorHighlight()));
				w.DrawText(xa, y, ~fmt.text + a, t.selection_text.Apply(font), t.selection_text.Ink(SColorHighlightText()),
				           b - a, fmt.width + a);
			}
		}
		(void)row;
	}
}

class NoctiumScrollOverlay : public Ctrl {
	TuiDocEdit *edit_ = nullptr;
public:
	NoctiumScrollOverlay() { IgnoreMouse(); NoWantFocus(); Transparent(); }
	void Attach(TuiDocEdit& edit) { edit_ = &edit; edit.WhenViewportChanged = [this] { Refresh(); }; }
	void Paint(Draw& w) override {
		if(!edit_ || edit_->ScrollMaximum() <= 0) return;
#ifdef PLATFORM_TUI
		TuiDraw *tw = dynamic_cast<TuiDraw *>(&w);
		if(!tw) return;
		Size screen = TheTuiScreen().GetSize();
		Point origin = tw->GetOffset();
#endif
		Size cs = CellSize();
		int height = GetSize().cy / cs.cy;
		if(height <= 0) return;
#ifndef PLATFORM_TUI
		// Over the transcript's one-cell scroll bar: the transcript paper, the glyphs in the text role.
		const Theme& t = ActiveTheme();
		PaintRoleBackground(w, GetSize(), t.transcript_bg);
#endif
		int track = max(1, height - 2), steps = max(1, track - 1);
		int thumb = 1 + (int64)edit_->ScrollPosition() * steps / edit_->ScrollMaximum();
		for(int y = 0; y < height; y++) {
			int chr = height >= 3 ? (y == 0 ? 0x25b2 : y == height - 1 ? 0x25bc : y == thumb ? 0x2588 : 0x2502)
			                      : (y == min(height - 1, thumb) ? 0x2588 : 0x2502);
#ifdef PLATFORM_TUI
			int xcell = FloorDiv(origin.x, cs.cx), ycell = FloorDiv(origin.y + y * cs.cy, cs.cy);
			if(xcell < 0 || ycell < 0 || xcell >= screen.cx || ycell >= screen.cy ||
			   !w.IsPainting(0, y * cs.cy, cs.cx, cs.cy)) continue;
			VTCell cell;
			cell.chr = chr;
			TheTuiScreen().Fill(RectC(xcell, ycell, 1, 1), cell);
#else
			DrawCellText(w, 0, y * cs.cy, WString(chr, 1), Monospace(), t.text.Ink(SColorText()));
#endif
		}
	}
};

struct SessionDraft : Moveable<SessionDraft> {
	String          text;
	TextCtrl::EditPos edit_pos;
	bool            composer_focus = true;
};

// A pure modifier key (Shift, Ctrl, Alt down or up, with any modifier flags): the GUI sends them
// as keys of their own, a terminal does not.
static bool IsModifierKey(dword key)
{
	dword k = key & ~(K_KEYUP | K_SHIFT | K_CTRL | K_ALT);
	return k == K_SHIFT_KEY || k == K_CTRL_KEY || k == K_ALT_KEY;
}

static SessionDraft CaptureSessionDraft(TuiDocEdit& composer)
{
	SessionDraft draft;
	draft.text = ~composer;
	draft.edit_pos = composer.GetEditPos();
	draft.composer_focus = composer.HasFocus();
	return draft;
}

static void RestoreSessionDraft(TuiDocEdit& composer, const SessionDraft& draft)
{
	composer.Set(draft.text);
	composer.SetEditPos(draft.edit_pos);
}

static bool RunComposerWorkflowTests()
{
	bool ok = true;
	TuiDocEdit edit;
	edit.Set(String("ab"));
	edit.SetCursor(1);
	edit.DispatchKey('X');
	edit.DispatchKey(K_ENTER);
	edit.DispatchKey('Y');
	String inserted = ~edit;
	edit.DispatchKey(K_BACKSPACE);
	ok &= Check(inserted == "aX\nYb" && ~edit == "aX\nb",
	            "composer key sequence inserts a multiline draft and backspace deletes at the caret");
	edit.SetCursor(2);
	edit.DispatchKey(K_DELETE);
	ok &= Check(~edit == "aXb", "composer delete removes the character at the caret");
	edit.Set(String("alpha\nbeta"));
	edit.SetCursor(7);
	SessionDraft saved = CaptureSessionDraft(edit);
	edit.SetRect(0, 0, 120, 32); // A resize must not change draft text or the saved cursor.
	edit.SetRect(0, 0, 80, 24);
	bool resize_kept_draft = ~edit == saved.text && edit.GetEditPos().cursor == saved.edit_pos.cursor;
	edit.Set(String("temporary"));
	RestoreSessionDraft(edit, saved);
	ok &= Check(resize_kept_draft && ~edit == "alpha\nbeta" &&
	            edit.GetEditPos().cursor == saved.edit_pos.cursor,
	            "draft restoration preserves multiline text and cursor across resize and re-entry");
	const Theme& theme = ActiveTheme();
	ok &= Check(FindKeyCommand(K_F5, CW_INPUT, theme) == CMD_SEND && FindKeyCommand(K_F6, CW_HISTORY, theme) == CMD_STOP,
	            "the command table maps send and stop in a thread");
	// The focus commands are noctium's now -- the composer-panel themes keep the focus in the
	// prompt -- so their mapping is checked under noctium explicitly, whatever the running theme.
	{
		String old_theme = ActiveThemeName();
		SelectTheme("noctium");
		bool focus_mapped = FindKeyCommand(K_SHIFT_TAB, CW_HISTORY, ActiveTheme()) == CMD_FOCUS_INPUT;
		SelectTheme(old_theme);
		ok &= Check(focus_mapped, "noctium still focuses the Input pane with shift+tab");
	}
	ok &= Check(IsModifierKey(K_CTRL_KEY | K_CTRL) && IsModifierKey(K_SHIFT_KEY | K_SHIFT) && IsModifierKey(K_ALT_KEY) &&
	            IsModifierKey(K_CTRL_KEY | K_KEYUP) && !IsModifierKey(K_CTRL_D) && !IsModifierKey('!') && !IsModifierKey(K_F6),
	            "the fake clock skips pure modifier keys (Task78)");
	return ok;
}

class SweAgentTuiWindow : public TopWindow {
	ScriptedProvider fake_provider_;
	Agent agent_;
	std::atomic<int> fake_tool_calls_{0};
	Thread worker_;
	TuiDocEdit transcript_;
	TuiDocEdit composer_;
	Label status_;
	Button send_;
	Button stop_;
	std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
	String workspace_;
	String task_error_;
	bool busy_ = false;
	bool worker_started_ = false;
	bool smoke_mode_ = false;
	bool smoke_success_ = false;
	bool replay_mode_ = false;

	static String FormatConversation(const Conversation& conversation)
	{
		StringBuffer out;
		for(int id : conversation.GetPath()) {
			const ConversationMessage& message = conversation.Get(id);
			if(message.role == "system")
				continue;
			if(message.role == "user")
				out << "You:\n" << message.content << "\n\n";
			else if(message.role == "assistant") {
				if(!message.reasoning.IsEmpty())
					out << "Thinking:\n" << message.reasoning << "\n";
				if(!message.content.IsEmpty())
					out << "Assistant:\n" << message.content << "\n";
				for(const ToolCall& call : message.tool_calls)
					out << "Tool call " << call.name << " [" << call.id << "]\n" << call.arguments << "\n";
				if(!message.error.IsEmpty())
					out << "Error: " << message.error << "\n";
				out << "\n";
			}
			else if(message.role == "tool")
				out << "Tool result [" << message.tool_call_id << "]:\n" << message.content << "\n\n";
		}
		return String(out);
	}

	void PostStatus(const String& text)
	{
		auto guard = alive_;
		String copy = text;
		UPP::PostCallback([this, guard, copy] {
			if(guard->load())
				status_.SetText(copy);
		});
	}

	void SetConversationSnapshot(const Conversation& conversation)
	{
		Conversation snapshot = conversation;
		auto guard = alive_;
		UPP::PostCallback([this, guard, snapshot] {
			if(guard->load()) {
				transcript_.Set(FormatConversation(snapshot));
				transcript_.SetCursor(transcript_.GetLength());
			}
		});
	}

	void ConfigureLiveAgent()
	{
		String settings_error;
		AuthStore::LoadSettings(agent_.config, settings_error);
		workspace_ = GetEnv("SWEAGENT_WORKSPACE");
		if(workspace_.IsEmpty())
			workspace_ = agent_.config.workspace_dir.IsEmpty() || agent_.config.workspace_dir == "."
			                 ? GetCurrentDirectory()
			                 : agent_.config.workspace_dir;
		agent_.config.workspace_dir = workspace_;
		String session = GetEnv("SWEAGENT_SESSION");
		if(!session.IsEmpty())
			agent_.config.session_id = session;
		else if(agent_.config.session_id.IsEmpty())
			agent_.config.session_id = SessionStore::GenerateId();
		String model = GetEnv("OPENROUTER_MODEL");
		if(!model.IsEmpty())
			agent_.config.model_name = model;
		if(agent_.config.system_prompt.IsEmpty())
			// Same resolution as AgentSessionRuntime: local override, repo default,
			// compiled fallback -- never a divergent hardcoded prompt.
			agent_.config.system_prompt = PromptStore::Load(workspace_);
		if(!settings_error.IsEmpty())
			status_.SetText("Settings warning: " + settings_error);
		else
			status_.SetText("Ready. Tools are disabled in this initial vertical slice.");
	}

	void ConfigureSmokeAgent()
	{
		if(workspace_.IsEmpty())
			workspace_ = NewTestWorkspace();
		RealizeDirectory(workspace_);
		agent_.config.workspace_dir = workspace_;
		agent_.config.session_id = SessionStore::GenerateId();
		agent_.config.model_name = "fake/model";
		agent_.config.system_prompt = "Deterministic TUI smoke test.";
		fake_provider_.script.Add(MakeToolCall("smoke-call"));
		fake_provider_.script.Add(MakeAssistantText("Fake run completed."));
		agent_.SetProvider(&fake_provider_);
		agent_.AddTool(new FakeEchoTool(&fake_tool_calls_));
		status_.SetText("Running deterministic fake-provider smoke task...");
	}

	void FinishTask(bool success, const Conversation& snapshot, const String& error)
	{
		worker_.Wait();
		worker_started_ = false;
		busy_ = false;
		transcript_.Set(FormatConversation(snapshot));
		transcript_.SetCursor(transcript_.GetLength());
		composer_.Enable();
		send_.Enable();
		stop_.Disable();
		status_.SetText(success ? "Completed." :
		                error.IsEmpty() ? "Task stopped." : "Error: " + error);
		if(smoke_mode_) {
			smoke_success_ = success && fake_tool_calls_.load() == 1 &&
			                 HasSuccessfulToolTranscript(snapshot, "Fake run completed.");
			if(!replay_mode_)
				Break();
		}
	}

	void StartTask(String prompt)
	{
		if(busy_)
			return;
		prompt = TrimBoth(prompt);
		if(prompt.IsEmpty()) {
			status_.SetText("Enter a prompt first.");
			return;
		}
		busy_ = true;
		worker_started_ = true;
		task_error_.Clear();
		composer_.Disable();
		send_.Disable();
		stop_.Enable();
		status_.SetText("Agent running...");
		auto guard = alive_;
		worker_.Run([this, guard, prompt] {
			bool success = agent_.ExecuteTask(prompt);
			Conversation snapshot = agent_.conversation;
			String error = task_error_;
			UPP::PostCallback([this, guard, success, snapshot, error] {
				if(guard->load())
					FinishTask(success, snapshot, error);
			});
		});
	}

public:
	SweAgentTuiWindow(bool smoke_mode, const String& smoke_workspace = String(), bool replay_mode = false)
		: agent_(20), smoke_mode_(smoke_mode), replay_mode_(replay_mode)
	{
		Title("SuperIntelligence - CtrlCore TUI");
		SetRect(0, 0, 800, 560);
		Sizeable().Zoomable();
		transcript_.SetReadOnly();
		transcript_.SetFont(Monospace());
		composer_.SetFont(Monospace());
		send_.SetLabel("Send");
		stop_.SetLabel("Stop");
		stop_.Disable();
		Add(transcript_.HSizePosZ(8, 8).VSizePosZ(8, 132));
		Add(status_.HSizePosZ(8, 8).BottomPosZ(108, 24));
		Add(composer_.HSizePosZ(8, 184).BottomPosZ(8, 72));
		Add(send_.RightPosZ(92, 82).BottomPosZ(36, 28));
		Add(stop_.RightPosZ(8, 76).BottomPosZ(36, 28));
		send_.WhenAction = [this] { StartTask(composer_.ExpandPastes()); };
		stop_.WhenAction = [this] {
			if(busy_) {
				agent_.Cancel();
				status_.SetText("Stopping agent...");
			}
		};
		ConfigureLiveAgent();
		if(smoke_mode_) {
			if(!smoke_workspace.IsEmpty())
				workspace_ = smoke_workspace;
			ConfigureSmokeAgent();
			composer_.Set(FakeTaskPrompt());
			if(replay_mode_)
				status_.SetText("Replay ready: F5 runs, F10 exits.");
		}
		auto guard = alive_;
		agent_.WhenConversationChanged = [this, guard](const Conversation& conversation) {
			if(guard->load())
				SetConversationSnapshot(conversation);
		};
		agent_.WhenReasoning = [this, guard](const String& text) {
			if(guard->load())
				PostStatus("Thinking: " + text.Left(120));
		};
		agent_.WhenThought = [this, guard](const String& text) {
			if(guard->load())
				PostStatus("Assistant response received...");
		};
		agent_.WhenAction = [this, guard](const String& name, const ValueMap&) {
			if(guard->load())
				PostStatus("Running tool: " + name);
		};
		agent_.WhenObservation = [this, guard](const String& name, const String&) {
			if(guard->load())
				PostStatus("Tool completed: " + name);
		};
		agent_.WhenError = [this, guard](const String& error) {
			if(!guard->load())
				return;
			task_error_ = error;
			PostStatus("Error: " + error);
		};
		if(!smoke_mode_ && SessionStore::Exists(workspace_, agent_.config.session_id))
			agent_.ResumeSession(agent_.config.session_id);
		if(smoke_mode_ && !replay_mode_)
			UPP::PostCallback([this, guard] {
				if(guard->load())
					StartTask(composer_.ExpandPastes());
			});
	}
	bool Key(dword key, int count) override
	{
		if(replay_mode_ && key == K_F5) { StartTask(composer_.ExpandPastes()); return true; }
		if(replay_mode_ && key == K_F10 && !busy_) { Break(); return true; }
		return TopWindow::Key(key, count);
	}

	~SweAgentTuiWindow() override
	{
		alive_->store(false);
		if(worker_started_) {
			agent_.Cancel();
			worker_.Wait();
			worker_started_ = false;
		}
	}

	bool SmokeSucceeded() const { return smoke_success_; }
};

class NoctiumBar : public Label {
	const ThemeRole *background_ = &ActiveTheme().status_bg;
	const ThemeRole *text_ = &ActiveTheme().status_text;
	const ThemeRole *key_ = nullptr;
	bool endcap_ = false;
	Vector<String> segments_; // alternating label and key; empty = plain text
	String right_;
	int scanner_ = -1; // the working scanner's animation step; -1 = none
	String hint_key_, hint_label_; // right-aligned "esc exit shell mode" (themes with composer_panel)
public:
	// A key hint that ends two cells before the right edge, as kilo's hint row: the key in the
	// picker text role, the label muted.
	void Hint(const String& key, const String& label) {
		if(key != hint_key_ || label != hint_label_) { hint_key_ = key; hint_label_ = label; Refresh(); }
	}
	// The scanner over cells 3..10 of a plain bar (themes with the scanner flag).
	void Scanner(int tick) { if(tick != scanner_) { scanner_ = tick; Refresh(); } }
	// Footer hints: segments alternate label and key (keys use the key role), and
	// `right` is right-aligned, as in noctium's thread list footer.
	void Segments(const Vector<String>& segments, const String& right) {
		segments_ = clone(segments); right_ = right; SetText(JoinSegments(segments_) + " " + right_); Refresh();
	}
	void Plain() { segments_.Clear(); right_.Clear(); }
	// Plain text with a right-aligned part that ends one cell before the end cap
	// (noctium's busy input bar: "[time:2s req:1 tools:0] O₂").
	void Right(const String& right) { if(right != right_) { right_ = right; Refresh(); } }
	void Roles(const ThemeRole& background, const ThemeRole& text) { background_ = &background; text_ = &text; Refresh(); }
	void Endcap() { endcap_ = true; }
	void ShortcutColors(const ThemeRole& key) { key_ = &key; }
	void Paint(Draw& w) override {
		Font text_font = text_->Apply(Monospace());
		Color text_ink = text_->Ink(SColorLabel());
		w.DrawRect(GetSize(), background_->Ink(SColorFace()));
		if(segments_.GetCount()) {
			int cx = CellSize().cx, x = 0;
			for(int i = 0; i < segments_.GetCount(); i++) {
				WString part = ToUnicode(segments_[i], CHARSET_UTF8);
				bool key = (i & 1) && key_;
				w.DrawText(x, 0, part, key ? key_->Apply(Monospace()) : text_font, key ? key_->Ink(text_ink) : text_ink);
				x += part.GetCount() * cx;
			}
			WString right = ToUnicode(right_, CHARSET_UTF8);
			int rx = GetSize().cx - right.GetCount() * cx;
			if(rx <= x)
				right.Clear(), rx = GetSize().cx;
			// The gap is spaces in the text role too (noctium's footer is 30/46 throughout).
			if(rx > x)
				w.DrawText(x, 0, WString(' ', (rx - x) / cx), text_font, text_ink);
			if(right.GetCount())
				w.DrawText(rx, 0, right, text_font, text_ink);
			return;
		}
		// Spaces in the text role across the bar, so the whole row is 30/46 as in noctium.
		w.DrawText(0, 0, WString(' ', max(0, GetSize().cx / CellSize().cx)), text_font, text_ink);
		w.DrawText(0, 0, GetText(), text_font, text_ink);
		if(key_) {
			String line = GetText();
			const char *tokens[] = { "↑", "↓", "→", "←", "PgUp", "PgDn", "Home", "End", "Ctrl-d", "ESC" };
			for(const char *token : tokens) {
				int from = 0;
				while((from = line.Find(token, from)) >= 0) {
					int x = ToUnicode(line.Left(from), CHARSET_UTF8).GetCount() * CellSize().cx;
					w.DrawText(x, 0, ToUnicode(token, CHARSET_UTF8), key_->Apply(Monospace()), key_->Ink(text_ink));
					from += (int)strlen(token);
				}
			}
			int focus = line.Find("FocusInput:i");
			if(focus >= 0) {
				int x = ToUnicode(line.Left(focus + 11), CHARSET_UTF8).GetCount() * CellSize().cx;
				w.DrawText(x, 0, "i", key_->Apply(Monospace()), key_->Ink(text_ink));
			}
		}
		if(scanner_ >= 0) {
			int style[SCANNER_CELLS];
			wchar glyph[SCANNER_CELLS];
			ScannerFrame(scanner_, style, glyph);
			for(int i = 0; i < SCANNER_CELLS; i++) {
				const ThemeRole& role = ScannerRole(style[i]);
				w.DrawText((3 + i) * CellSize().cx, 0, WString(glyph[i], 1), role.Apply(Monospace()), role.Ink(text_ink));
			}
		}
		if(endcap_ && GetSize().cx >= 2 * CellSize().cx)
			w.DrawText(GetSize().cx - 2 * CellSize().cx, 0, ToUnicode("O₂", CHARSET_UTF8), text_font, text_ink);
		if(hint_key_.GetCount()) {
			const Theme& t = ActiveTheme();
			WString key = ToUnicode(hint_key_ + " ", CHARSET_UTF8), label = ToUnicode(hint_label_, CHARSET_UTF8);
			int cx = CellSize().cx;
			int x = GetSize().cx - (key.GetCount() + label.GetCount() + 2) * cx;
			w.DrawText(x, 0, key, t.picker_text.Apply(Monospace()), t.picker_text.Ink(text_ink));
			w.DrawText(x + key.GetCount() * cx, 0, label, t.picker_muted.Apply(Monospace()), t.picker_muted.Ink(text_ink));
			return;
		}
		if(endcap_ && right_.GetCount()) {
			WString right = ToUnicode(right_, CHARSET_UTF8);
			int rx = GetSize().cx - (right.GetCount() + 3) * CellSize().cx;
			if(rx > ToUnicode(GetText(), CHARSET_UTF8).GetCount() * CellSize().cx)
				w.DrawText(rx, 0, right, text_font, text_ink);
		}
	}
};

// ---- Kilo composer (themes with composer_panel): modes, the panel, the slash commands ----

static const char *AGENT_MODES[] = { "code", "ask", "debug", "orchestrator", "plan" };

static String ModeWord(const String& mode)
{
	String m = mode.IsEmpty() ? String("code") : mode;
	return ToUpper(m.Left(1)) + m.Mid(1);
}

static String NextAgentMode(const String& mode)
{
	int n = __countof(AGENT_MODES);
	for(int i = 0; i < n; i++)
		if(mode == AGENT_MODES[i]) return AGENT_MODES[(i + 1) % n];
	return AGENT_MODES[0];
}

static const ThemeRole& ModeRole(const String& mode, bool shell)
{
	const Theme& t = ActiveTheme();
	if(shell) return t.mode_shell;
	if(mode == "ask") return t.mode_ask;
	if(mode == "debug") return t.mode_debug;
	if(mode == "orchestrator") return t.mode_orchestrator;
	if(mode == "plan") return t.mode_plan;
	return t.mode_code;
}

// Copied transcript text without the panel bars and the indentation of the styled rows.
static String CopiedText(const WString& selection)
{
	String out;
	Vector<String> lines = Split(FromUnicode(selection, CHARSET_UTF8), '\n', false);
	for(int i = 0; i < lines.GetCount(); i++) {
		WString l = ToUnicode(lines[i], CHARSET_UTF8);
		int k = 0;
		while(k < l.GetCount() && k < 2 && l[k] == ' ') k++;
		if(k < l.GetCount() && l[k] == 0x2503) { // "  ┃  text"
			k++;
			int pad = 0;
			while(k < l.GetCount() && pad < 2 && l[k] == ' ') { k++; pad++; }
		}
		else
			while(k < l.GetCount() && k < 5 && l[k] == ' ') k++;
		if(i) out << "\n";
		out << TrimRight(FromUnicode(l.Mid(k), CHARSET_UTF8));
	}
	return out;
}

// The clipboard: in the TUI an OSC 52 write when the terminal takes it (TuiCapabilities::
// osc52_write), else only the application clipboard; in the GUI the platform clipboard.
static String CopyToClipboard(const String& text)
{
#ifdef PLATFORM_TUI
	bool osc52 = TheTuiTerminal().GetCapabilities().osc52_write;
	if(!osc52) TuiSuppressOsc52(true);
	WriteClipboardText(text);
	if(!osc52) TuiSuppressOsc52(false);
	return osc52 ? "osc52" : "app";
#else
	WriteClipboardText(text);
	return "platform";
#endif
}

// The composer panel behind the Input pane: the mode bar, the panel paper, the mode line
// ("Code  · model provider" or "Shell") and the bottom edge (152025.649, 154533.375).
class ComposerFrame : public Ctrl {
public:
	String mode = "code", model, provider;
	bool   shell = false;
	bool   yolo = false;
	// Above the Input pane, which shows through on the text rows (1 and 2): DocEdit draws its
	// first line one pixel down and scrolls to fit two more pixels than its lines, so the pane
	// is two rows and two pixels high and this frame covers those pixels on the mode line.
	ComposerFrame() { IgnoreMouse(); NoWantFocus(); Transparent(); }
	// The margins and the edge: kilo paints them in the screen color (154603.313).
	void Margin(Draw& w, Size sz) {
		PaintRoleBackground(w, sz, ActiveTheme().composer_screen);
	}
	void Set(const String& m, bool sh, const String& mo, const String& pr, bool yl = false) {
		if(m != mode || sh != shell || mo != model || pr != provider || yl != yolo) {
			mode = m; shell = sh; model = mo; provider = pr; yolo = yl;
			Refresh();
		}
	}
	void Paint(Draw& w) override {
		const Theme& t = ActiveTheme();
		Size cs = CellSize(), sz = GetSize();
		int cols = sz.cx / max(1, cs.cx), rows = sz.cy / max(1, cs.cy);
		if(rows < 2 || cols < 8) return;
		const ThemeRole& bar = ModeRole(mode, shell);
		Font f = Monospace();
		Color paper = t.composer_bg.Ink(SColorFace());
		for(int y = 0; y < rows; y++) {
			bool text = y >= 1 && y < rows - 2; // the Input pane's rows: only the margins
			Rect left(0, y * cs.cy, 2 * cs.cx, (y + 1) * cs.cy);
			w.Clipoff(left);
			Margin(w, left.GetSize());
			w.End();
			Rect right((cols - 2) * cs.cx, y * cs.cy, sz.cx, (y + 1) * cs.cy);
			w.Clipoff(right);
			Margin(w, right.GetSize());
			w.End();
			if(y == rows - 1) break; // the edge
			Rect cell(2 * cs.cx, y * cs.cy, 3 * cs.cx, (y + 1) * cs.cy);
			w.Clipoff(cell);
			Margin(w, cell.GetSize());
			w.End();
			DrawCellText(w, 2 * cs.cx, y * cs.cy, WString(0x2503, 1), f, bar.Ink(SColorText()));
			if(text) {
				w.DrawRect(3 * cs.cx, y * cs.cy, 2 * cs.cx, cs.cy, paper);
				w.DrawRect((cols - 3) * cs.cx, y * cs.cy, cs.cx, cs.cy, paper);
			}
			else
				// The rows outside the edit (the padding row, the mode line) keep the paper
				// between the walls in both looks -- but only between them: the margins stay
				// the screen colour, so the front page's box still floats on the dark screen
				// (Seppo, 2026-12-25: the black gaps above "Ask anything" went first).
				w.DrawRect(3 * cs.cx, y * cs.cy, (cols - 5) * cs.cx, cs.cy, paper);
		}
		int y = (rows - 2) * cs.cy, x = 5 * cs.cx;
		auto put = [&](const String& text, const ThemeRole& role) {
			WString wt = ToUnicode(text, CHARSET_UTF8);
			w.DrawText(x, y, wt, role.Apply(f), role.Ink(SColorText()));
			x += wt.GetCount() * cs.cx;
		};
		if(shell)
			put("Shell", t.mode_shell);
		else if(yolo) {
			// YOLO mode: show the mode in red to indicate tools run without asking
			put(ModeWord(mode) + " ", t.diff_del_text);
			put(" ", t.picker_text);
			put("\xc2\xb7", t.picker_muted);
			put(" " + model, t.picker_text);
			if(provider.GetCount()) put(" " + provider, t.picker_muted);
		}
		else {
			put(ModeWord(mode) + " ", bar);
			put(" ", t.picker_text);
			put("\xc2\xb7", t.picker_muted);
			put(" " + model, t.picker_text);
			if(provider.GetCount()) put(" " + provider, t.picker_muted);
		}
		int edge = (rows - 1) * cs.cy;
		Rect er(2 * cs.cx, edge, (cols - 2) * cs.cx, edge + cs.cy);
		w.Clipoff(er);
		Margin(w, er.GetSize());
		w.End();
		DrawCellText(w, 2 * cs.cx, edge, WString(0x2579, 1), f, bar.Ink(SColorText()));
		DrawCellText(w, 3 * cs.cx, edge, WString(0x2580, cols - 5), f, t.composer_bg.Ink(SColorFace()));
	}
};

// A notice in the top-right corner (themes with toasts): side bars, the text with two cells
// of padding, a padding row above and below (155503.338).
class ToastCtrl : public Ctrl {
public:
	String text;
	ToastCtrl() { IgnoreMouse(); NoWantFocus(); }
	void Paint(Draw& w) override {
		const Theme& t = ActiveTheme();
		Size cs = CellSize(), sz = GetSize();
		int cols = sz.cx / max(1, cs.cx), rows = sz.cy / max(1, cs.cy);
		Font f = Monospace();
		w.DrawRect(sz, t.toast_bg.Ink(SColorFace()));
		for(int y = 0; y < rows; y++) {
			DrawCellText(w, 0, y * cs.cy, WString(0x2503, 1), f, t.toast_bar.Ink(SColorText()));
			DrawCellText(w, (cols - 1) * cs.cx, y * cs.cy, WString(0x2503, 1), f, t.toast_bar.Ink(SColorText()));
		}
		w.DrawText(3 * cs.cx, cs.cy, ToUnicode(text, CHARSET_UTF8), t.toast_text.Apply(f), t.toast_text.Ink(SColorText()));
	}
};

class SessionWindow;

// ---- Task 9 D2: daemon attach mode ----------------------------------------------------
// Live launches attach to a session daemon instead of hosting sessions in-process (Seppo's
// Q1 auto-spawn decision): probe the broker path first, spawn SweAgentBrokerHost --daemon
// detached when nobody answers, then hand the runtime the attach flag so it forwards every
// operation over the RPC verbs. --embedded / SWEAGENT_NO_DAEMON=1 forces exactly today's
// in-process behavior, which stays the reference implementation for every replay suite.
static bool s_embedded_forced = false;
// --tty <endpoint> (Seppo, 2026-12-30): the serial console named on the command line. It joins
// new threads through config_ and attaches to the thread --session opens; afterwards the
// catalog remembers it per thread (runtime SetTty), so reopening needs no flag again.
static String s_cli_tty;

#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
// SweAgentBrokerHost ships beside the launcher symlinks in bin/, while /proc/self/exe (via
// GetExeFilePath) resolves into the per-config build folder: try the exe's own folder first,
// then its parent -- the two layouts uppbuilder produces both land on the host binary.
static String FindSweAgentBrokerHost()
{
	String dir = GetFileFolder(GetExeFilePath());
	if(dir.IsEmpty())
		return String();
	String candidate = AppendFileName(dir, "SweAgentBrokerHost");
	if(FileExists(candidate))
		return candidate;
	candidate = AppendFileName(AppendFileName(dir, ".."), "SweAgentBrokerHost");
	if(FileExists(candidate))
		return candidate;
	// The kernel resolves /proc/self/exe into the per-config cache folder, and sibling config
	// folders (Gui.Shared.Tui vs Shared) do NOT sit next to each other -- so neither candidate
	// above exists under uppbuilder's cache layout and auto-spawn silently never fired (found
	// during the 2026-12-30 daemon cycle: every lane fell back to embedded). The invocation
	// path itself still names bin/, where the TUI symlink and the host ship together.
	String cmdline = LoadFile("/proc/self/cmdline");
	if(!cmdline.IsVoid()) {
		int z = 0;
		while(z < cmdline.GetCount() && cmdline[z])
			z++;
		String argv0 = NormalizePath(cmdline.Left(z));
		if(argv0.Find('/') >= 0) {
			candidate = AppendFileName(GetFileFolder(argv0), "SweAgentBrokerHost");
			if(FileExists(candidate))
				return candidate;
		}
	}
	return String();
}

static void SpawnSweAgentBrokerDaemon(const String& catalog)
{
	String host = FindSweAgentBrokerHost();
	if(host.IsEmpty())
		return;
	pid_t pid = ::fork();
	if(pid != 0)
		return; // the UI carries on either way; attach re-probes below
	// Detached child: new session so terminal closes cannot signal it, stdio to /dev/null.
	::setsid();
	int null_fd = ::open("/dev/null", O_WRONLY);
	if(null_fd >= 0) {
		::dup2(null_fd, STDIN_FILENO);
		::dup2(null_fd, STDOUT_FILENO);
		::dup2(null_fd, STDERR_FILENO);
		if(null_fd > STDERR_FILENO)
			::close(null_fd);
	}
	// The catalog path rides along: without it the daemon resolves its OWN exe folder chain
	// (~/.config/u++/SweAgentBrokerHost/) and binds a socket no launching TUI ever probes --
	// the TUI then burns its whole respawn window and falls back to embedded while an orphan
	// daemon listens in the wrong place (found during the 2026-12-30 slow-startup report).
	// Same catalog => same agent-runtime/sessions.sock derivation, and the daemon loads the
	// very session list the launcher shows. Empty catalog keeps the host's own default.
	if(catalog.IsEmpty())
		::execl(~host, "SweAgentBrokerHost", "--daemon", nullptr);
	String host_c = host, catalog_c = catalog;
	::execl(~host_c, "SweAgentBrokerHost", ~catalog_c, "--daemon", nullptr);
	::_exit(127);
}
#endif

static SessionWindow* s_session_window = nullptr;
static bool SessionKeyHook(Ctrl*, dword key, int count);
static bool SessionPointerHook(Ctrl*, bool, int, Point, int, dword);
static std::atomic<int> s_late_callback_runs{0};
// Fake-provider replays use a fixed clock that advances one minute per key, so
// the thread list times are deterministic and still change. It starts at
// 2026-12-19 14:53:00 UTC, so the first `n` creates a thread at 02:54pm, the
// time of the noctium captures.
static std::atomic<int64> s_fake_now{1797691980};

static String ReconcileStreamedText(const String& snapshot_answer, const String& streamed)
{
	if(snapshot_answer.Find(streamed) == 0) return String();
	if(snapshot_answer.GetCount() <= streamed.GetCount() && streamed.Find(snapshot_answer) == 0)
		return streamed.Mid(snapshot_answer.GetCount());
	return streamed;
}

// The streamed buffer of a multi-response turn holds every response joined with "\n\n", marked
// by `starts` (character offsets; starts[0] == 0). Only the LAST response is still being generated
// -- earlier ones are persisted messages the transcript already shows -- so the live remainder is
// the suffix of whichever segment the persisted message matches, plus any later segments that
// raced ahead of persistence. Falls back to the flat rule when no boundaries are known.
static String ReconcileSegmentedRemainder(const String& snapshot_answer, const String& streamed,
                                          const Vector<int>& starts)
{
	if(snapshot_answer.IsEmpty())
		return streamed; // nothing persisted yet: show the whole live buffer, as before
	if(starts.GetCount() <= 1)
		return ReconcileStreamedText(snapshot_answer, streamed);
	for(int i = starts.GetCount() - 1; i >= 0; i--) {
		int begin = starts[i];
		// starts[] point past the "\n\n" joins, so a segment's own text ends two before the
		// next start (the final segment runs to the buffer end).
		int end = i + 1 < starts.GetCount() ? starts[i + 1] - 2 : streamed.GetCount();
		String seg = streamed.Mid(begin, end - begin);
		if(seg.Find(snapshot_answer) != 0)
			continue;
		String out = seg.Mid(snapshot_answer.GetCount());
		for(int j = i + 1; j < starts.GetCount(); j++) {
			int jb = starts[j];
			int je = j + 1 < starts.GetCount() ? starts[j + 1] - 2 : streamed.GetCount();
			if(!out.IsEmpty())
				out << "\n\n";
			out << streamed.Mid(jb, je - jb);
		}
		return out;
	}
	return ReconcileStreamedText(snapshot_answer, streamed);
}

// The --dry browse channel (Seppo, 2026-12-28 night): what /browse shows a scripted session
// without opening a popup -- one directory listing or file dump as plain text, and errors come
// back as text too, so a caller never has to raise an Execute() modal just to learn that a path
// does not exist. Free-standing so the headless suites can assert on it without a window.
static String DryBrowseListing(const String& start)
{
	String root = TrimBoth(start);
	if(root.IsEmpty())
		return "browse --dry: nothing to browse from; pass one: /browse --dry <path>";
	root = NormalizePath(root);
	const int CAP = 300;  // entries per section before omission kicks in
	const int FCAP = 400; // lines of a dumped file
	if(DirectoryExists(root)) {
		Vector<String> dirs, files;
		FindFile ff(AppendFileName(root, "*"));
		while(ff) {
			String name = ff.GetName();
			// Advance every pass: a `continue` past ff.Next() spins here forever on "."
			if(name != "." && name != "..")
				(ff.IsFolder() ? dirs : files).Add(name);
			ff.Next();
		}
		Sort(dirs);
		Sort(files);
		String out = Format("browse (dry) %s", root);
		out += Format("\n%d directories, %d files", dirs.GetCount(), files.GetCount());
		int omitted = 0;
		for(int i = 0; i < dirs.GetCount(); i++) {
			if(i < CAP) out += "\n" + dirs[i] + "/";
			else        omitted++;
		}
		for(int i = 0; i < files.GetCount(); i++) {
			if(i < CAP) out += "\n" + files[i];
			else        omitted++;
		}
		if(omitted)
			out += Format("\n... %d more omitted; descend with /browse --dry <folder>", omitted);
		return out;
	}
	String content = LoadFile(root);
	if(content.IsVoid())
		return Format("browse --dry: not a folder or readable file: %s", root);
	// A manual line walk: this tree's staged Split is not trustworthy for display caps.
	String out = Format("browse (dry) %s", root);
	int i = 0, lines = 0, shown = 0;
	bool truncated = false;
	while(i <= content.GetCount()) {
		int nl = content.Find('\n', i);
		if(nl < 0 && i >= content.GetCount())
			break;
		String line = nl < 0 ? content.Mid(i) : content.Mid(i, nl - i);
		lines++;
		if(shown < FCAP) { out += "\n" + line; shown++; }
		else             truncated = true;
		if(nl < 0)
			break;
		i = nl + 1;
	}
	if(truncated)
		out += Format("\n... %d more lines omitted", lines - shown);
	else
		out += Format("\n-- %d line%s", lines, lines == 1 ? "" : "s");
	return out;
}

static String SafeTranscriptText(const String& text)
{
	String out;
	for(int i = 0; i < text.GetCount(); i++) {
		byte c = (byte)text[i];
		out.Cat(c < 32 && c != '\n' && c != '\t' ? '?' : c == 127 ? '?' : c);
	}
	return out;
}

struct TranscriptPresentation {
    String text, previous;
    Vector<int> styles;
    bool at_start = true;
    void Put(const String& value, int style = TS_TEXT) {
        for(int i = 0; i < value.GetCount(); i++) {
            if(at_start) { styles.Add(style); at_start = false; }
            text.Cat(value[i]);
            if(value[i] == '\n') at_start = true;
        }
    }
    void Message(const String& role, const String& input) {
        if(input.IsEmpty()) return;
        bool assistant = role == "assistant";
        if(previous != role) {
            if(!text.IsEmpty()) Put("\n");
            Put(assistant ? "Octium:\n" : "You:\n", assistant ? TS_ASSISTANT_LABEL : TS_USER_LABEL);
            previous = role;
        }
        String content = SafeTranscriptText(input);
        bool fenced = false;
        int start = 0;
        while(start < content.GetCount()) {
            int end = content.Find('\n', start);
            if(end < 0) end = content.GetCount();
            String line = content.Mid(start, end - start);
            bool marker = assistant && line.StartsWith("```");
            if(marker && !fenced && start > 0) Put("\n");
            int style = assistant ? (fenced || marker ? TS_CODE : TS_ASSISTANT_TEXT) : TS_TEXT;
            Put(line, style);
            Put("\n", style);
            if(marker) fenced = !fenced;
            start = end + 1;
        }
    }
};

// The front page is a state of the session window now ("a conversation without a session
// yet"), not a separate modal: this panel carries only the decoration -- kilo's BZR block
// logo and the working directory along the bottom -- above the real composer edit.
class FrontPanel : public Ctrl {
public:
	void Paint(Draw& w) override {
		const Theme& t = ActiveTheme();
		w.DrawRect(GetSize(), t.screen_bg.Ink(SColorFace()));
		Size cs = CellSize();
		int cx = GetSize().cx / cs.cx, cy = GetSize().cy / cs.cy;
		const ThemeRole& logo_role = IsNull(t.exit_logo.color) ? t.popup_text : t.exit_logo;
		// Twice the size (Seppo, 2026-12-25): every glyph cell doubled sideways, every row
		// repeated below it. The exit summary keeps the small one -- this is the front page's.
		Vector<String> logo = BzrLogo();
		int lw = 0;
		Vector<WString> wide;
		for(const String& l : logo) {
			WString ws = ToUnicode(l, CHARSET_UTF8);
			WString big;
			for(int i = 0; i < ws.GetCount(); i++) big << ws[i] << ws[i];
			wide.Add(big);
			lw = max(lw, big.GetCount());
		}
		int lx = max(0, (cx - lw) / 2), ly = max(1, cy / 3 - 6);
		for(int i = 0; i < wide.GetCount(); i++) {
			w.DrawText(lx * cs.cx, (ly + 2 * i) * cs.cy, wide[i], logo_role.Apply(Monospace()), logo_role.Ink(SColorText()));
			w.DrawText(lx * cs.cx, (ly + 2 * i + 1) * cs.cy, wide[i], logo_role.Apply(Monospace()), logo_role.Ink(SColorText()));
		}
		if(cx > 24) {
			const ThemeRole& muted = IsNull(t.picker_muted.color) ? t.popup_text : t.picker_muted;
			w.DrawText(cs.cx, (cy - 1) * cs.cy, ToUnicode(GetCurrentDirectory().Left(cx - 2), CHARSET_UTF8),
			           muted.Apply(Monospace()), muted.Ink(SColorText()));
		}
	}
};

// The commands the pre-session screen answers to: send (which creates the thread), the front
// page itself (a no-op refresh), config, the agent mode, quit, the palette, switching to an
// existing thread, and the menu bar toggle (the bar shows on both screens). Everything else
// needs a thread.
static bool FrontPageCommand(int id) {
	switch(id) {
	case CMD_SEND: case CMD_FRONT: case CMD_CONFIG: case CMD_MODE: case CMD_QUIT: case CMD_PALETTE:
	case CMD_SESSIONS: case CMD_MENUBAR: case CMD_MEMORY: case CMD_TASKS: case CMD_BROWSE: case CMD_RESTART:
	case CMD_PEEK_NEW: case CMD_PEEKS: // peeks outlive any single thread; the front page drops them too
	case CMD_IMPORT_QWEN:               // an import makes a new thread; the front page offers it too
		return true;
	}
	return false;
}

class SessionWindow : public TopWindow {
	std::vector<std::unique_ptr<SessionReplayProvider>> providers_;
	VectorMap<String, SessionReplayProvider*> fake_by_name_; // by session id
	std::unique_ptr<AgentSessionRuntime> runtime_;
	AgentConfig config_;
	TuiDocEdit transcript_, composer_;
	TimeCallback tick_;
	String message_; // the last failed action, in the front page's footer until a key clears it
	bool popup_open_ = false;
	bool leader_ = false; // the ctrl+x chord is waiting for its follow-up key (kilo's <leader>)
	int64 quit_armed_ = 0; // ClockMs of the first Ctrl-D on an empty input (a second one quits)
	NoctiumScrollOverlay history_scroll_;
	NoctiumBar status_, header_, navigation_, menu_bar_;
	VectorMap<String, bool> saw_running_, completed_;
	VectorMap<String, SessionDraft> drafts_;
	InputArchive archive_;                  // MyAgentInputs backup (Seppo, 2027-01-01)
	VectorMap<String, String> archive_toasted_; // archived-turn failures, toasted once each
	VectorMap<String, int> peek_toasted_;   // answered-peek notices, toasted once each
	VectorMap<String, TextCtrl::EditPos> view_positions_;
	VectorMap<String, bool> view_follow_;
	VectorMap<String, String> stream_turns_, stream_text_;
	// Character offsets where each provider response's deltas began inside stream_text_. A turn
	// with several responses (tool rounds between) keeps the segments apart so reconciliation
	// compares against the message actually being streamed, not the whole fused buffer.
	VectorMap<String, Vector<int> > stream_seg_starts_;
	VectorMap<String, int64> stream_next_sequence_;
	String selected_id_, rendered_text_;
	bool details_ = false, fake_ = false, viewport_test_ = false, markdown_test_ = false;
	bool front_ = false; // the pre-session screen: a conversation without a session yet
	FrontPanel front_panel_;
	// The older 80x25 fake replays keep their diagnostic input bar ("SESSION <name>
	// <state>"); the live UI and the thread view replay show noctium's bar.
	bool thread_view_test_ = false, diagnostics_ = false;
	// --tools-replay: fake provider with real shell calls under APPROVED_TOOLS.
	bool tools_test_ = false, approval_pending_ = false;
	// The questionnaire side of the same machinery (Seppo 2026-12-30): a waiting ask_question
	// raise, and the request id deferred with ESC (ctrl+q reopens it, an empty Enter pops it).
	bool question_pending_ = false;
	String question_deferred_;
	// First-time popups are shown once per run (and never after "Don't show again").
	bool tips_shown_ = false, started_shown_ = false, running_shown_ = false, running_pending_ = false;
	VectorMap<String, int> known_tool_calls_;
	VectorMap<String, int64> turn_start_, answer_start_;
	TuiConfig prefs_; // Preferences from sweagenttui.json (reloaded after the configuration menu)
	std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
	// --kilo-transcript-replay: the fake provider of the kilo transcript look.
	bool kilo_test_ = false;
	// Styled transcript (themes with message_panels): block states, streamed reasoning
	// and the times the UI saw (durations of turns and Thought blocks, message times).
	BlockStates blocks_;
	VectorMap<String, String> stream_reasoning_;  // by session: the turn's reasoning deltas
	VectorMap<String, int> reasoning_mark_;       // by session: where the in-flight request's reasoning starts
	VectorMap<String, int> turn_assistants_;      // by session: assistant messages of the running turn (-1 = unknown)
	VectorMap<String, int64> reasoning_start_;    // by session: when the live reasoning began (ClockMs)
	VectorMap<String, String> reasoning_key_;     // by session: the block key of the live reasoning
	VectorMap<String, int64> thought_ms_;         // by block key
	VectorMap<String, int64> turn_clock_;         // by session: when the running turn began (ClockMs)
	VectorMap<String, int64> turn_ms_;            // by "<session>:<user message id>"
	Index<String> interrupted_;                   // "<session>:<user message id>" of turns stopped with F6
	VectorMap<String, Time> user_seen_;           // fake clock: when a user message was first shown
	TimeCallback anim_;                           // the working scanner (live; the fake clock drives replays)
	int scanner_ticks_ = 0;
	// Idle-CPU pacing (measured 2026-12-30 on g5/ppc64be): both live timers used to ask the runtime
	// for session status EVERY tick -- in attach mode that meant ~9 broker JSON-RPC round trips per
	// second, forever, burning a third of a core on a slow CPU. Stream/session events already push
	// the truth while anything is happening, so probes are now event-priority and back off hard
	// while nothing does (steady-state idle: one GetInfo per <=30 s instead of 9 per second).
	VectorMap<String, int> session_activity_ms_;
	dword busy_probe_next_ms_ = 0;
	int   busy_probe_misses_ = 0;
	// Async state cache (Seppo 2027-01-01: the TUI went unresponsive and the clock stopped
	// updating while the agent processed heavily). Hot paths used to run GetConversation +
	// GetInfo RPCs and a full transcript render synchronously on the UI thread per stream
	// delta; with a big context and a busy daemon each round trip could take seconds, starving
	// keys, ticks and redraws alike (same family as the recvfrom wedge). Now ONE worker fetches
	// conversation+info for the selected session, caches the pair under cache_mutex_, and posts
	// the render back through PostCallback; deltas only mark dirty and the coalescer caps the
	// render rate with a trailing run. Fake replays keep the old fully synchronous path.
	mutable std::mutex cache_mutex_;
	Conversation cached_conv_;
	AgentSessionInfo cached_info_;
	String cache_session_;
	bool cache_valid_ = false;
	std::atomic<int64> cache_ms_{0};             // when the cached pair was fetched
	std::atomic<int64> last_fetch_start_ms_{0};  // pacing reference for FetchStateAsync
	std::atomic<bool> fetch_inflight_{false};
	std::atomic<bool> fetch_dirty_{false};       // a request landed while a fetch was flying
	std::thread fetch_thread_;
	// The admin control bus listener (Seppo, 2027-01-02): while attached, one held broker
	// subscription watches for {"event":"control",...} lines an operator CLI sent through the
	// daemon's "admin" verb. Restart acts on them; unknown actions toast. Reconnects with a
	// stoppable backoff so shutdown never waits on it.
	std::thread admin_thread_;
	std::atomic<bool> admin_stop_{false};
	std::atomic<bool> admin_running_{false};
	int fetch_timer_token_ = 0;                  // one-shot trailing-fetch timer
	int64 approval_check_next_ms_ = 0;           // paces the List-driven approval/question scan
	// Toast-once markers for pendings in threads this window is NOT showing (Seppo ruling
	// 2027-01-01: automatic popups stay scoped to the selected thread): request ids already
	// announced. Tool-call ids are unique per daemon, so the maps stay tiny without pruning.
	VectorMap<String, int> question_toasted_;
	VectorMap<String, int> approval_toasted_;
	String last_opened_;                          // the last thread opened (for the exit summary)
	// Kilo composer (themes with composer_panel): the panel, '/' commands, '!' shell mode,
	// /compact; toasts; copy on select. --kilo-composer-replay: its fake provider.
	bool composer_test_ = false;
	ComposerFrame composer_frame_;
	PickerPanel slash_;                           // the slash popup above the composer
	ToastCtrl toast_;
	int64 toast_until_ = 0;                       // ClockMs() when the toast goes
	BusyNote busy_note_;                          // the input bar's note after a refused send
	VectorMap<String, HistoryBrowse> browse_;     // by session: Up/Down through its earlier prompts (Task51)
	// The --dry channel's listing per thread (Seppo, 2026-12-28 night): one ephemeral text rides
	// the next render as a local message; it never reaches the runtime or the model.
	VectorMap<String, String> browse_notes_;
	bool shell_mode_ = false;
	bool quit_confirmed_ = false; // F10 asks once per run, not every time (CMD_QUIT guard)
	// Memory record editing state (/memory -> ctrl+e): the composer temporarily holds the
	// record text; ctrl+s saves through the guarded path, esc restores the stashed input.
	String mem_edit_dir_, mem_edit_name_, mem_edit_draft_;
	bool mem_edit_mode_ = false;
	VectorMap<String, String> job_kind_;          // by session: "compact" or "shell" while that job runs
	VectorMap<String, String> turn_mode_;         // by group key: the agent mode its footer shows

	String StatusFor(const AgentSessionInfo& info) const {
		int i = completed_.Find(info.id);
		if(info.status == "ready" && i >= 0 && completed_[i]) return "completed";
		if(info.status == "paused" && !info.pending_messages.IsEmpty())
			return Format("paused, %d waiting", info.pending_messages.GetCount());
		if(info.status == "error") return "failed";
		if(info.status == "queued") return "waiting";
		return info.status;
	}
	int64 Now() const { return fake_ ? s_fake_now.load() : (int64)time(nullptr); }
	// The thread list is gone -- its footer with it. The front page's footer carries no
	// navigation keys; its right-hand text is the last failed action's message, or the app name.
	void UpdateFrontFooter() {
		navigation_.Segments(Vector<String>(), message_.IsEmpty() ? String("SweAgent") : message_);
	}
	// The front page's mode line names the default agent and the stored model until a thread
	// exists; the configuration menu refreshes it when it changes them there.
	void RefreshFrontModeLine() {
		if(!front_ || !ActiveTheme().composer_panel) return;
		AgentSessionInfo none;
		none.agent_mode = "code";
		none.provider_endpoint = config_.provider_endpoint;
		none.model_name = config_.model_name;
		UpdateComposerFrame(none);
	}
	PopupResult ShowPopup(const PopupSpec& spec) {
		popup_open_ = true;
		PopupResult r;
		Ptr<Ctrl> focus = GetFocusCtrl(); // a popup opened from a callback must give the focus back
		// Themes with picker_panels: the vendor and model choosers are pickers.
		r = RunPopupOrPicker(spec, [](const PopupSpec& s) { PopupBox box(s); return box.Run(); },
		                     spec.id == "vendor" ? VendorKeys() : Vector<bool>());
		popup_open_ = false;
		if(focus && focus->IsVisible() && focus->GetTopCtrl() == this) focus->SetFocus();
		if(running_pending_) {
			running_pending_ = false;
			auto guard = alive_;
			PostCallback([this, guard] { if(guard->load()) ShowRunningCommandsHint(); });
		}
		if(approval_pending_) {
			approval_pending_ = false;
			auto guard = alive_;
			PostCallback([this, guard] { if(guard->load()) CheckApprovals(); });
		}
		if(question_pending_) {
			question_pending_ = false;
			auto guard = alive_;
			PostCallback([this, guard] { if(guard->load()) CheckQuestions(); });
		}
		return r;
	}
	// Tool calls waiting for approval (APPROVED_TOOLS, approvals on): one popup at a
	// time, after any open popup. The first one in the open thread follows the
	// first-time "Running commands:" hint, so the two always come in that order.
	// Routing (Seppo ruling 2027-01-01): automatic scans pop ONLY the displayed thread's
	// approval -- the daemon can host more sessions than this window shows, and an invisible
	// modal must never grant something its watcher cannot see. Background approvals get one
	// toast each; force (explicit reopen) pops anything waiting.
	void CheckApprovals(bool force = false) {
		if(!runtime_) return;
		if(popup_open_) { approval_pending_ = true; return; }
		String pick_id, pick_name, bg_key, bg_name;
		for(const AgentSessionInfo& info : runtime_->List()) {
			AgentToolApproval approval;
			if(!runtime_->GetToolApproval(info.id, approval) || approval.session_id.IsEmpty())
				continue;
			if(pick_id.IsEmpty() && (force || (details_ && selected_id_ == info.id))) {
				pick_id = approval.session_id;
				pick_name = info.name;
			} else if(bg_key.IsEmpty()) {
				bg_key = approval.request_id;
				bg_name = info.name;
			}
		}
		if(!pick_id.IsEmpty()) {
			AgentToolApproval approval;
			runtime_->GetToolApproval(pick_id, approval);
			if(!running_shown_ && details_ && selected_id_ == approval.session_id &&
			   !IsHelpDismissed(RUNNING_COMMANDS_HELP))
				ShowRunningCommandsHint();
			AskToolApproval(*runtime_, approval.session_id, pick_name,
			                [this](const PopupSpec& spec) { return ShowPopup(spec); });
			return;
		}
		if(!bg_key.IsEmpty() && approval_toasted_.Find(bg_key) < 0) {
			approval_toasted_.Add(bg_key, 1);
			ShowToast("Approval waiting in \"" + bg_name + "\" -- open that thread to review it");
		}
	}
	// A question a running session waits on from its ask_question tool (Seppo 2026-12-30): the
	// questionnaire pops over any closed popup, one thread at a time. Esc defers per request id
	// -- ctrl+q reopens it, and typing into the composer answers it even while deferred.
	// Same selected-thread routing as CheckApprovals (Seppo 2027-01-01): cross-window hijack of
	// another thread's questionnaire was observed live -- a background grammar thread's ask
	// popped in whatever instance ticked first over the shared catalog.
	bool CheckQuestions(bool force = false) {
		if(!runtime_) return false;
		if(popup_open_) { question_pending_ = true; return false; }
		bool seen_any = false;
		for(const AgentSessionInfo& info : runtime_->List()) {
			AgentQuestion question;
			if(!runtime_->GetPendingQuestion(info.id, question))
				continue;
			seen_any = true;
			if(question.request_id == question_deferred_)
				continue;
			if(force || (details_ && selected_id_ == info.id)) {
				bool answered = AskQuestionnaire(*runtime_, question.session_id, info.name,
				                            [this](const PopupSpec& spec) { return ShowPopup(spec); });
				if(answered)
					question_deferred_.Clear();
				else {
					question_deferred_ = question.request_id;
					ShowToast("Question deferred -- type an answer any time, or ctrl+q to reopen");
				}
				return true;
			}
			if(question_toasted_.Find(question.request_id) < 0) {
				question_toasted_.Add(question.request_id, 1);
				ShowToast("Question waiting in \"" + info.name + "\" -- open that thread to answer");
			}
		}
		return seen_any;
	}
	// A first-time popup with OK / "Don't show again".
	void ShowHelpOnce(const char *id, const PopupSpec& spec) {
		if(IsHelpDismissed(id)) return;
		if(ShowPopup(spec).choice == 1) DismissHelp(id);
	}
	void ShowRunningCommandsHint() {
		if(running_shown_ || !details_ || IsHelpDismissed(RUNNING_COMMANDS_HELP)) return;
		if(popup_open_) { running_pending_ = true; return; }
		running_shown_ = true;
		ShowHelpOnce(RUNNING_COMMANDS_HELP, RunningCommandsSpec());
	}
	// The first tool call seen while the thread view is open (tools arrive with SI Task 45).
	void CheckToolCalls(const String& id, const TurnProgress& progress) {
		int& known = known_tool_calls_.GetAdd(id, 0);
		if(progress.tool_calls <= known) return;
		known = progress.tool_calls;
		if(running_shown_) return;
		auto guard = alive_;
		PostCallback([this, guard] { if(guard->load()) ShowRunningCommandsHint(); });
	}
	String CreateError(const String& error) const {
		return "Create failed: " + error + (config_.model_name.IsEmpty() ? " (press c, LLM config, Model)" : "");
	}
	// 'c': noctium's configuration menus. The SweAgent settings they change apply to
	// new threads and to idle threads that still follow the previous model or effort.
	void Configure() {
		AgentConfig before, after;
		String error;
		AuthStore::LoadSettings(before, error);
		RunConfigMenu([this](const PopupSpec& spec) { return ShowPopup(spec); });
		prefs_ = LoadTuiConfig();
		UpdateMenuBar(); // the preferences can toggle the menu bar itself
		Layout();
		AuthStore::LoadSettings(after, error);
		if(!fake_) { // fake-provider replays keep their fake endpoint and model
			config_.provider_endpoint = after.provider_endpoint;
			config_.api_key = after.api_key;
			config_.model_name = after.model_name;
			config_.thinking_effort = after.thinking_effort;
			ApplyConfigToSessions(*runtime_, before, after);
		}
		// Security "Require approvals": every thread, running ones from their next tool call.
		if(after.mode != before.mode) {
			config_.mode = after.mode;
			for(const AgentSessionInfo& info : runtime_->List())
				runtime_->SetApprovalMode(info.id, after.mode, error);
		}
		RefreshFrontModeLine();
	}
	static TranscriptPresentation FormatTranscript(const Conversation& conversation, int width = 70,
                                   int override_id = -1, const String& override_text = String()) {
        (void)width;
        TranscriptPresentation result;
        for(int id : conversation.GetPath()) {
            const ConversationMessage& msg = conversation.Get(id);
            if(msg.role == "system") continue;
            if(msg.role == "user") result.Message("user", msg.content);
            else if(msg.role == "assistant") {
                if(!msg.reasoning.IsEmpty()) result.Put("Thinking: " + SafeTranscriptText(msg.reasoning) + "\n");
                result.Message("assistant", msg.id == override_id ? override_text : msg.content);
                for(const ToolCall& call : msg.tool_calls)
                    result.Put("Tool call " + call.name + " [" + call.id + "]\n" + SafeTranscriptText(call.arguments) + "\n");
                if(!msg.error.IsEmpty()) result.Put("Error: " + SafeTranscriptText(msg.error) + "\n");
                if(!msg.finish.IsEmpty()) result.Put("Finish: " + SafeTranscriptText(msg.finish) + "\n");
                // Token usage is in the footer's counter, as in noctium, not in the history.
            }
            else if(msg.role == "tool") result.Put("Tool result [" + msg.tool_call_id + "]: " + SafeTranscriptText(ClipToolResult(msg.content, msg.tool_call_id == "browse-dry" ? 500 : 30)) + "\n");
        }
        return result;
    }

	int64 ClockMs() const { return fake_ ? s_fake_now.load() * 1000 : msecs(); }
	int   ScannerTick() const { return fake_ ? int(s_fake_now.load() / 60) : scanner_ticks_; }
	static String TurnKey(const String& sid, int user_id) { return sid + ":" + AsString(user_id); }
	// The styled transcript's view state is kept with the session (AgentSessionInfo::view), so a
	// thread reopened in a later run (--session) shows the same Thought and turn durations, block
	// states, footer modes and (fake clock) message times. Keys: "think:N" and "turn:<user id>" /
	// "turn:c<id>" (ms), "open:<block>" (1/0), "interrupted:<user id>", "mode:<group>" and
	// "seen:<user id>" (fake clock seconds). Only themes with message_panels show or store them.
	static String ViewSuffix(const String& sid, const String& key) {
		return sid.GetCount() && key.StartsWith(sid) && key.GetCount() > sid.GetCount() + 1 ? key.Mid(sid.GetCount() + 1)
		                                                                                     : String();
	}
	void SaveView(const String& sid, const String& key, const String& value) {
		if(!runtime_ || !ActiveTheme().message_panels || sid.IsEmpty() || key.IsEmpty()) return;
		String error;
		runtime_->SetViewState(sid, key, value, error);
	}
	void EndThought(const String& sid, int64 ms) {
		String key = reasoning_key_.Get(sid, String());
		thought_ms_.GetAdd(key) = ms;
		String suffix = ViewSuffix(sid, key);
		if(suffix.GetCount()) SaveView(sid, suffix, AsString(ms));
	}
	void LoadView(const AgentSessionInfo& info) {
		const String& sid = info.id;
		for(int i = 0; i < info.view.GetCount(); i++) {
			const String& k = info.view.GetKey(i);
			const String& v = info.view[i];
			auto after = [&](const char *prefix) { return k.StartsWith(prefix) ? k.Mid((int)strlen(prefix)) : String(); };
			String rest;
			if((rest = after("think:")).GetCount()) {
				if(thought_ms_.Find(sid + "/" + k) < 0) thought_ms_.Add(sid + "/" + k, ScanInt64(v));
			}
			else if((rest = after("turn:")).GetCount()) {
				if(turn_ms_.Find(sid + ":" + rest) < 0) turn_ms_.Add(sid + ":" + rest, ScanInt64(v));
			}
			else if((rest = after("open:")).GetCount()) {
				if(!blocks_.Has(sid + "/" + rest)) blocks_.Set(sid + "/" + rest, v == "1");
			}
			else if((rest = after("interrupted:")).GetCount())
				interrupted_.FindAdd(sid + ":" + rest);
			else if((rest = after("mode:")).GetCount()) {
				if(turn_mode_.Find(sid + ":" + rest) < 0) turn_mode_.Add(sid + ":" + rest, v);
			}
			else if((rest = after("seen:")).GetCount()) {
				if(user_seen_.Find(sid + ":" + rest) < 0) user_seen_.Add(sid + ":" + rest, LocalTimeOf(ScanInt64(v)));
			}
		}
	}
	static String SessionMode(const AgentSessionInfo& info) {
		String m = info.approval_mode.IsEmpty() ? String("confirm") : info.approval_mode;
		return ToUpper(m.Left(1)) + m.Mid(1);
	}
	// The footer's mode word: the approval mode (noctium-era footer), or with a composer
	// panel the agent mode the group ran in (remembered from its first showing).
	String FooterMode(const AgentSessionInfo& info, const String& key) {
		if(!ActiveTheme().composer_panel) return SessionMode(info);
		if(key.IsEmpty()) return ModeWord(info.agent_mode);
		int i = turn_mode_.Find(key);
		if(i < 0) {
			turn_mode_.Add(key, info.agent_mode); i = turn_mode_.GetCount() - 1;
			SaveView(info.id, "mode:" + ViewSuffix(info.id, key), info.agent_mode);
		}
		return ModeWord(turn_mode_[i]);
	}
	bool JobRunning(const String& sid, const char *kind) const {
		int i = job_kind_.Find(sid);
		return i >= 0 && job_kind_[i] == kind;
	}
	static Time LocalTimeOf(int64 t) {
		time_t tt = (time_t)t;
		struct tm a;
		if(!localtime_r(&tt, &a)) return Null;
		return Time(a.tm_year + 1900, a.tm_mon + 1, a.tm_mday, a.tm_hour, a.tm_min, a.tm_sec);
	}
	// The time under a user message: its creation time; with the fake clock, when it was first shown.
	String UserTime(const String& sid, const ConversationMessage& m) {
		if(!fake_) return FormatMessageTime(m.created);
		String key = TurnKey(sid, m.id);
		int i = user_seen_.Find(key);
		if(i < 0) {
			user_seen_.Add(key, LocalTimeOf(s_fake_now.load())); i = user_seen_.GetCount() - 1;
			SaveView(sid, "seen:" + AsString(m.id), AsString(s_fake_now.load()));
		}
		return FormatMessageTime(user_seen_[i]);
	}
	String TurnDuration(const String& sid, const Conversation& c, const Vector<int>& path, int end,
	                    const ConversationMessage *user) const {
		if(!user) return String();
		int i = turn_ms_.Find(TurnKey(sid, user->id));
		if(i >= 0) return FormatDuration(turn_ms_[i]);
		// Turns of earlier runs: from the message times (not with the fake clock).
		if(fake_ || end <= 0 || IsNull(user->created)) return String();
		Time last = c.Get(path[end - 1]).created;
		return IsNull(last) ? String() : FormatDuration(max<int64>(0, last - user->created) * 1000);
	}
	static bool FindToolResult(const Conversation& c, const Vector<int>& path, int from, int end,
	                           const String& id, String& result) {
		for(int k = from; k < end; k++) {
			const ConversationMessage& m = c.Get(path[k]);
			if(m.role == "tool" && m.tool_call_id == id) { result = m.content; return true; }
		}
		return false;
	}
	static bool HasToolCall(const Conversation& c, const Vector<int>& path, int from, int end, const String& id) {
		for(int k = from; k < end; k++)
			for(const ToolCall& call : c.Get(path[k]).tool_calls)
				if(call.id == id) return true;
		return false;
	}
	// The reasoning of the request in flight (streamed, not yet in the snapshot), and the
	// Thought durations: from its first delta until its assistant message arrives.
	String LiveReasoning(const String& sid, const Conversation& c, const Vector<int>& path, int turn_from, int thoughts) {
		int assistants = 0;
		const ConversationMessage *newest = nullptr;
		for(int k = turn_from; k < path.GetCount(); k++)
			if(c.Get(path[k]).role == "assistant") { assistants++; newest = &c.Get(path[k]); }
		String stream = stream_reasoning_.Get(sid, String());
		int& known = turn_assistants_.GetAdd(sid, -1);
		int& mark = reasoning_mark_.GetAdd(sid, 0);
		if(known < 0) known = assistants;
		else if(assistants != known) {
			known = assistants;
			mark = stream.GetCount();
			int s = reasoning_start_.Find(sid);
			if(s >= 0) {
				EndThought(sid, ClockMs() - reasoning_start_[s]);
				reasoning_start_.Remove(s);
			}
		}
		String live = stream.Mid(min(mark, stream.GetCount()));
		// A fast request whose message arrived before the UI saw its deltas.
		if(newest && !TrimBoth(newest->reasoning).IsEmpty() && TrimBoth(live) == TrimBoth(newest->reasoning)) {
			mark = stream.GetCount();
			live.Clear();
		}
		if(!TrimBoth(live).IsEmpty() && reasoning_start_.Find(sid) < 0) {
			reasoning_start_.Add(sid, ClockMs());
			reasoning_key_.GetAdd(sid) = sid + "/think:" + AsString(thoughts);
		}
		return TrimBoth(live).IsEmpty() ? String() : live;
	}
	String ThoughtDuration(const String& key) const {
		int i = thought_ms_.Find(key);
		return i >= 0 ? FormatDuration(thought_ms_[i]) : String();
	}
	// The styled transcript: user panels, Thought and tool blocks, answers and footers.
	TranscriptBuilder BuildStyledTranscript(const Conversation& c, const AgentSessionInfo& info, bool running,
	                                        int override_id, const String& override_text, const String& remainder,
	                                        int width) {
		const Theme& theme = ActiveTheme();
		TranscriptBuilder b;
		b.width = width;
		b.collapsible = theme.collapsible_blocks;
		b.literal = theme.markdown_literal;
		String sid = info.id, model = info.model_name;
		Vector<int> path;
		for(int id : c.GetPath())
			if(c.Get(id).role != "system") path.Add(id);
		int thoughts = 0;
		// A compaction job or a shell command runs after the last turn, which is complete.
		bool compacting = running && JobRunning(sid, "compact");
		bool shell_running = running && JobRunning(sid, "shell");
		if(compacting || shell_running) running = false;
		// Groups: a user message and what follows it; the user's shell commands (local
		// messages) and a compaction summary form groups of their own.
		auto kind = [&](int k) { const ConversationMessage& m = c.Get(path[k]);
		                         return m.local ? 1 : m.finish == Agent::COMPACTION_FINISH ? 2 : 0; };
		for(int i = 0; i < path.GetCount();) {
			int start = i;
			const ConversationMessage *user = nullptr;
			if(c.Get(path[i]).role == "user") user = &c.Get(path[i++]);
			int group = i < path.GetCount() && c.Get(path[i]).role != "user" ? kind(i) : 0;
			int end = i;
			if(group == 2) end = i + 1;
			else
				while(end < path.GetCount() && c.Get(path[end]).role != "user" && kind(end) == group) end++;
			bool last_turn = end >= path.GetCount();
			String group_key = TurnKey(sid, user ? user->id : path[start]);
			if(group == 2) {
				// The compaction (153933.786): the divider, the summary, "▣  Compaction · model · 8.6s".
				const ConversationMessage& m = c.Get(path[i]);
				b.Divider("Compaction");
				b.Blank();
				if(!TrimBoth(m.content).IsEmpty()) { b.Answer(m.content); b.Blank(); }
				int d = turn_ms_.Find(sid + ":c" + AsString(m.id));
				b.Footer("Compaction", m.model.GetCount() ? m.model : model, d >= 0 ? FormatDuration(turn_ms_[d]) : String());
				b.Blank();
				i = end;
				continue;
			}
			if(user) {
				b.UserPanel(user->content, theme.message_panels && prefs_.show_message_times ? UserTime(sid, *user) : String());
				b.Blank();
			}
			bool final_answer = false;
			for(int k = i; k < end; k++) {
				const ConversationMessage& m = c.Get(path[k]);
				if(m.role == "assistant") {
					if(m.model.GetCount()) model = m.model;
					if(!TrimBoth(m.reasoning).IsEmpty()) {
						String key = sid + "/think:" + AsString(thoughts++);
						b.Thought(key, m.reasoning, ThoughtDuration(key), blocks_.IsOpen(key), false);
						b.Blank();
					}
					String content = m.id == override_id ? override_text : m.content;
					if(!TrimBoth(content).IsEmpty()) { b.Answer(content); b.Blank(); }
					for(const ToolCall& call : m.tool_calls) {
						String result;
						bool has = FindToolResult(c, path, k + 1, end, call.id, result);
						String key = sid + "/tool:" + call.id;
						// A file-edit tool whose result arrived shows its change as kilo's +/- diff
						// instead of the one-line success text; the target folder is the one the
						// tools run in (linked workspace first, else the session's).
						Vector<FileDiffLine> diff = has ? FileEditDiff(call.name, call.arguments,
						                        !info.linked_workspace.IsEmpty() ? info.linked_workspace
						                                                        : info.workspace_dir)
						                            : Vector<FileDiffLine>();
						if(diff.GetCount())
							b.ToolBlockDiff(key, ToolHeader(call.name, call.arguments), diff, blocks_.IsOpen(key));
						else
							b.ToolBlock(key, ToolHeader(call.name, call.arguments), result, has, blocks_.IsOpen(key));
						b.Blank();
					}
					if(!m.error.IsEmpty()) { b.Error("Error: " + m.error); b.Blank(); }
					final_answer = m.tool_calls.IsEmpty() && m.error.IsEmpty() && !TrimBoth(content).IsEmpty();
				}
				else if(m.role == "tool") {
					if(!HasToolCall(c, path, start, k, m.tool_call_id)) {
						String key = sid + "/tool:" + m.tool_call_id;
						b.ToolBlock(key, m.tool_call_id == "browse-dry" ? String("Browse (dry)") : String("Tool result"),
						            m.content, true, blocks_.IsOpen(key));
						b.Blank();
					}
					final_answer = false;
				}
			}
			if(running && last_turn) {
				String live = LiveReasoning(sid, c, path, i, thoughts);
				if(!live.IsEmpty()) {
					String key = sid + "/think:" + AsString(thoughts);
					b.Thought(key, live, String(), blocks_.IsOpen(key), true);
					b.Blank();
				}
				if(!TrimBoth(remainder).IsEmpty()) { b.Answer(remainder); b.Blank(); }
				b.Footer(FooterMode(info, group_key), model, String());
				b.Blank();
			}
			else if(group == 1) {
				// The user's shell command: no model answer, so no duration (154603.313).
				b.Footer(FooterMode(info, group_key), model, String());
				b.Blank();
			}
			else if(!(last_turn && info.status == "error")) {
				String key = user ? TurnKey(sid, user->id) : String();
				String tail = !final_answer || interrupted_.Find(key) >= 0 ? String("interrupted")
				              : TurnDuration(sid, c, path, end, user);
				b.Footer(FooterMode(info, group_key), model, tail);
				b.Blank();
			}
			i = end;
		}
		if(compacting) {
			// The running compaction (153914.387): the divider and a footer without a duration.
			b.Divider("Compaction");
			b.Blank();
			if(!TrimBoth(remainder).IsEmpty()) { b.Answer(remainder); b.Blank(); }
			b.Footer("Compaction", model, String());
			b.Blank();
		}
		while(b.lines.GetCount() && b.lines.Top().text.IsEmpty() && b.lines.Top().fill < 0) b.lines.Drop();
		return b;
	}
	void ToggleBlock(const String& key) {
		blocks_.Toggle(key);
		String suffix = ViewSuffix(selected_id_, key);
		if(suffix.GetCount()) SaveView(selected_id_, "open:" + suffix, blocks_.IsOpen(key) ? "1" : "0");
		RefreshConversation();
		UpdateNavigation(transcript_.HasFocus());
		// The input bar's time now, not at the next 1 s tick (the fake clock moved with the key).
		UpdateSelectedStatus();
	}
	// State-fetch plumbing for the async cache (see the member block). sFetchState runs on the
	// worker thread; everything else here touches the cache or posts back to the UI thread.
	static bool sFetchState(AgentSessionRuntime *rt, const String& id, Conversation& conv, AgentSessionInfo& info) {
		if(!rt)
			return false;
		bool okc = rt->GetConversation(id, conv);
		rt->GetInfo(id, info);
		return okc;
	}
	bool FetchStateSync() {
		Conversation conv;
		AgentSessionInfo info;
		bool okc = sFetchState(runtime_.get(), selected_id_, conv, info);
		std::lock_guard<std::mutex> lock(cache_mutex_);
		cached_conv_ = conv;
		cached_info_ = info;
		cache_session_ = selected_id_;
		cache_valid_ = okc;
		cache_ms_ = msecs();
		return okc;
	}
	bool TakeCachedState(const String& id, Conversation& conv, AgentSessionInfo& info,
	                     int64 max_age_ms = (int64)1 << 60) const {
		std::lock_guard<std::mutex> lock(cache_mutex_);
		if(!cache_valid_ || cache_session_ != id)
			return false;
		if(msecs() - cache_ms_ > max_age_ms)
			return false;
		conv = cached_conv_;
		info = cached_info_;
		return true;
	}
	void StartFetch() {
		bool expected = false;
		if(!fetch_inflight_.compare_exchange_strong(expected, true)) {
			fetch_dirty_ = true;
			return;
		}
		last_fetch_start_ms_ = msecs();
		String id = selected_id_;
		auto guard = alive_;
		AgentSessionRuntime *rt = runtime_.get();
		// The previous worker clears fetch_inflight_ just BEFORE it finishes (posted callback and
		// return still to run), so a fresh StartFetch can legally arrive while that std::thread is
		// still joinable -- assigning over a joinable thread calls terminate() (crash.txt, 105).
		// Nobody joins mid-run anyway (the destructor only joins if still joinable at teardown),
		// so detach instead of blocking the UI thread on a join.
		if(fetch_thread_.joinable())
			fetch_thread_.detach();
		fetch_thread_ = std::thread([this, guard, rt, id] {
			Conversation conv;
			AgentSessionInfo info;
			bool okc = sFetchState(rt, id, conv, info);
			{
				std::lock_guard<std::mutex> lock(cache_mutex_);
				cached_conv_ = conv;
				cached_info_ = info;
				cache_session_ = id;
				cache_valid_ = okc;
				cache_ms_ = msecs();
			}
			fetch_inflight_ = false;
			PostCallback([this, guard, id] {
				if(!guard->load()) return;
				Conversation conv;
				AgentSessionInfo info;
				{
					std::lock_guard<std::mutex> lock(cache_mutex_);
					if(cache_session_ != id || !cache_valid_)
						return; // the thread moved on or the fetch failed; a newer run will render
					conv = cached_conv_;
					info = cached_info_;
				}
				RenderConversation(conv, info);
				UpdateStatus(info, stream_text_.Find(id) >= 0 ? String(" streaming") : String(), &conv);
				// The armed turn-end bookkeeping rides this fresh snapshot -- no second RPC.
				if(pending_turn_end_ && pending_turn_end_id_ == id) {
					pending_turn_end_ = false;
					RecordTurnEndWith(id, pending_turn_end_interrupted_, conv);
				}
				if(fetch_dirty_.exchange(false))
					FetchStateAsync(0);
			});
		});
	}
	// Coalesced async refresh for the hot paths: callers that must NOT block the UI thread.
	// Requests during a flying fetch set the dirty flag (one trailing run after it lands);
	// requests inside the gap window arm a one-shot timer instead of spawning threads per delta.
	void FetchStateAsync(int64 min_gap_ms = 120) {
		if(fake_ || !details_ || selected_id_.IsEmpty() || !runtime_) {
			RefreshConversation();
			return;
		}
		if(fetch_inflight_) {
			fetch_dirty_ = true;
			return;
		}
		int64 now = msecs();
		int64 elapsed = now - last_fetch_start_ms_;
		if(elapsed < min_gap_ms) {
			fetch_dirty_ = true;
			UPP::KillTimeCallback(&fetch_timer_token_);
			auto guard = alive_;
			UPP::SetTimeCallback(int(min_gap_ms - elapsed), [this, guard] {
				if(!guard->load()) return;
				if(!fetch_inflight_ && fetch_dirty_.exchange(false))
					StartFetch();
			}, &fetch_timer_token_);
			return;
		}
		StartFetch();
	}
	void RefreshConversation(bool initial = false) {
		if(selected_id_.IsEmpty() || !runtime_) return;
		if(!FetchStateSync()) return;
		Conversation conv;
		AgentSessionInfo info;
		{
			std::lock_guard<std::mutex> lock(cache_mutex_);
			conv = cached_conv_;
			info = cached_info_;
		}
		RenderConversation(conv, info, initial);
	}
	// The pure-UI render pass -- zero RPCs. snapshot/info arrive from the caller (sync fetch,
	// the async cache, or a replay provider); extracted from the old RefreshConversation body
	// so the worker thread can hand its fetched pair straight here through PostCallback.
	void RenderConversation(const Conversation& snapshot_in, const AgentSessionInfo& info, bool initial = false) {
		Conversation snapshot = snapshot_in;   // local copy: the browse-note splice mutates it
		{
			Size cell = CellSize();
			int width = cell.cx > 0 ? max(2, transcript_.GetSize().cx / cell.cx - 11) : 70;
			String streamed, snapshot_answer, remainder, live_src;
			int answer_id = -1, override_id = -1;
			int stream = stream_text_.Find(selected_id_);
			if(stream >= 0 && !stream_text_[stream].IsEmpty()) {
				streamed = stream_text_[stream];
				live_src = streamed;
				Vector<int> seg_starts;
				int sg = stream_seg_starts_.Find(selected_id_);
				if(sg >= 0) seg_starts = clone(stream_seg_starts_[sg]);
				Vector<int> path = snapshot.GetPath();
				if(!path.IsEmpty()) {
					const ConversationMessage& msg = snapshot.Get(path.Top());
					if(msg.role == "assistant" && !msg.content.IsEmpty()) { snapshot_answer = msg.content; answer_id = msg.id; }
				}
				remainder = ReconcileSegmentedRemainder(snapshot_answer, streamed, seg_starts);
				if(!snapshot_answer.IsEmpty()) {
					// The message being streamed is the LAST response of the turn; its live text
					// replaces it in place only when that segment continues the persisted content.
					String last_seg = seg_starts.GetCount()
					                ? streamed.Mid(seg_starts.Top(), streamed.GetCount() - seg_starts.Top())
					                : streamed;
					if(last_seg.StartsWith(snapshot_answer)) {
						override_id = answer_id;
						live_src = last_seg;
					}
				}
			}
			// The --dry channel's note rides this render only: appended after everything the
			// runtime persisted (so the reconciliation above still sees the real last message),
			// removed again before the progress checks touch the snapshot.
			int note_msg = -1;
			int note = browse_notes_.Find(selected_id_);
			if(note >= 0 && !selected_id_.IsEmpty()) {
				ConversationMessage& nm = snapshot.Add(snapshot.GetLast(), "tool", browse_notes_[note]);
				nm.local = true;
				nm.tool_call_id = "browse-dry";
				note_msg = nm.id;
			}
			if(ActiveTheme().message_panels) {
				bool running = info.status == "running" || info.status == "queued";
				// The window's columns: the rows end two cells before the right edge, as kilo's,
				// which leaves the scrollbar its own column. At most two more than fit in the
				// History pane, so no row wraps where the scroll bar is wider than a cell (GUI);
				// built again once if the new text shows or hides that scroll bar.
				auto columns = [&] { return cell.cx > 0 ? max(10, min(GetSize().cx / cell.cx, transcript_.TextColumns() + 2)) : 80; };
				for(int pass = 0, cols = columns(); pass < 2; pass++) {
					TranscriptBuilder b = BuildStyledTranscript(snapshot, info, running, override_id, live_src,
					                                            override_id < 0 ? remainder : String(), cols);
					if(info.status == "error" && !info.last_error.IsEmpty())
						b.Error("Error: " + ReadableTurnError(info.last_error));
					else if(running && !info.retry_notice.IsEmpty())
						b.Error(info.retry_notice);
					String text = b.Text();
					if(initial || text != rendered_text_) {
						// Pure tail growth (the streaming case): append the delta only. Any
						// structural change -- a block opened, a note spliced mid-thread, an
						// error line -- fails one of these checks and takes the full replace.
						bool tail = !initial && !rendered_text_.IsEmpty() &&
						            text.StartsWith(rendered_text_) &&
						            transcript_.StyledTailMatches(b.lines);
						if(tail) {
							transcript_.RetargetAppend(text.Mid(rendered_text_.GetCount()), false);
							transcript_.ExtendStyledLines(b.lines);
						}
						else {
							transcript_.SetStyledLines(pick(b.lines));
							transcript_.ReplaceSnapshot(text, initial);
						}
						rendered_text_ = text;
					}
					if(columns() == cols) break;
					cols = columns();
				}
			}
			else {
			TranscriptPresentation display = FormatTranscript(snapshot, width, override_id, live_src);
			if(override_id < 0 && !remainder.IsEmpty()) display.Message("assistant", remainder);
			// a failed turn (no key, bad model, HTTP error) ends with its error
			if(info.status == "error" && !info.last_error.IsEmpty())
				display.Put("Error: " + SafeTranscriptText(ReadableTurnError(info.last_error)) + "\n");
			else if((info.status == "running" || info.status == "queued") && !info.retry_notice.IsEmpty())
				display.Put(SafeTranscriptText(info.retry_notice) + "\n");
			if(initial || display.text != rendered_text_) {
				bool tail = !initial && !rendered_text_.IsEmpty() &&
				            display.text.StartsWith(rendered_text_) &&
				            transcript_.StylesTailMatches(display.styles);
				if(tail) {
					transcript_.RetargetAppend(display.text.Mid(rendered_text_.GetCount()), false);
					transcript_.ExtendParagraphStyles(display.styles);
				}
				else {
					transcript_.SetParagraphStyles(display.styles);
					transcript_.ReplaceSnapshot(display.text, initial);
				}
				rendered_text_ = display.text;
			}
			}
			if(note_msg >= 0)
				snapshot.Remove(note_msg); // the note was render-only; the snapshot goes on untouched
			CheckToolCalls(selected_id_, ConversationProgress(snapshot, false));
			int64 in, out;
			bool running = info.status == "running" || info.status == "queued";
			// A compaction or shell job is no turn: the counter keeps the last complete context.
			ConversationTokens(snapshot, in, out, running && job_kind_.Find(selected_id_) < 0);
			String tokens = TokenCounterText(in, out);
			if(tokens != tokens_) { tokens_ = tokens; UpdateNavigation(transcript_.HasFocus()); }
		}
		layout_render_cx_ = transcript_.GetSize().cx;
	}
	String tokens_;
	// The transcript width the last RenderConversation drew at; Layout() skips its re-render
	// while the width is unchanged (keystroke-driven relayouts cost nothing then).
	int    layout_render_cx_ = -1;
	// The ghost-hint cache (Seppo 2026-12-30): the reply suggestion extracted from the assistant
	// message `suggest_source_`; recomputed only when the newest answer changes. -1 = none yet.
	int    suggest_source_ = -1;
	String suggest_;
	// The input bar: noctium's idle and busy texts, or the replay diagnostics.
	void UpdateStatus(const AgentSessionInfo& info, const String& suffix = String(),
	                  const Conversation* conv = nullptr) {
		UpdateComposerFrame(info);
		if(diagnostics_) { composer_.GhostHint(String()); status_.SetText(SessionStatus(info) + suffix); return; }
		bool running = info.status == "running" || info.status == "queued";
		TurnProgress progress;
		Conversation snapshot;
		// The progress/hint pass used to fetch the whole conversation per call -- on the UI
		// thread, per stream delta. Take the caller's copy or the warm cache first; the sync
		// RPC remains only for a cold cache (thread just opened, broker path lost).
		bool have_snapshot = false;
		if(conv) {
			snapshot = *conv;
			have_snapshot = true;
		}
		else {
			// Any cache age is fine here: the status text itself rides on `info` (fresh from
			// the event), the snapshot only feeds progress phases and the reply ghost, and the
			// async fetcher refreshes both within a fraction of a second. The old sync
			// whole-conversation fallback froze the UI for about a second exactly when a turn
			// started -- right before the bar flipped to "Processing" (Seppo 2027-01-01) --
			// so a cold cache now skips the progress detail instead of blocking on an RPC.
			AgentSessionInfo cached;
			have_snapshot = TakeCachedState(info.id, snapshot, cached);
			if(!have_snapshot)
				FetchStateAsync(0); // warm the cache; this pass renders without progress detail
		}
		if(have_snapshot) progress = ConversationProgress(snapshot, running);
		// Seppo 2026-12-30: the theme's invite belongs to empty threads only. Once the conversation
		// has an answer, the ghost carries the operator-reply suggestion pulled from its tail; a
		// thread without one shows no hint at all rather than the static invite.
		String hint;
		if(!running && !shell_mode_ && ActiveTheme().composer_panel) {
			int last = -1;
			const Vector<int>& path = snapshot.GetPath();
			for(int i = path.GetCount() - 1; i >= 0; i--) {
				const ConversationMessage& m = snapshot.Get(path[i]);
				if(m.role == "assistant" && !m.local && !TrimBoth(m.content).IsEmpty()) { last = path[i]; break; }
			}
			if(last != suggest_source_) {
				suggest_source_ = last;
				suggest_ = last < 0 ? String() : SuggestedReplyFromText(snapshot.Get(last).content);
				// Seppo's flush moment (2027-01-01): the transition that raises the reply ghost
				// also writes the day's MyAgentInputs entries. The persisted keys make repeat
				// calls harmless, so RecordTurnEnd calls it too for the panel-less themes.
				if(!running && last >= 0)
					ArchiveFlush(info.id, snapshot);
			}
			hint = last < 0 && path.IsEmpty() ? ComposerIdleHint() : suggest_;
		}
		composer_.GhostHint(hint);
		int64 now = Now();
		int64 start = turn_start_.Get(info.id, now);
		if(running && progress.answering && answer_start_.Find(info.id) < 0) answer_start_.Add(info.id, now);
		int64 phase = progress.answering ? answer_start_.Get(info.id, now) : start;
		String bar = InputBarText(running, progress.answering, now - phase);
		if(busy_note_.Active(ClockMs(), running))
			bar = busy_note_.text;
		else if(running && prefs_.show_reasoning)
			bar = InputBarWithReasoning(bar, progress.reasoning);
		// The working scanner leads the bar while a turn runs (themes with the scanner flag).
		bool scanner = running && ActiveTheme().scanner;
		if(scanner)
			bar = String(' ', 3 + SCANNER_CELLS + 2) + "F6 interrupt  " + bar;
		status_.Scanner(scanner ? ScannerTick() : -1);
		status_.SetText(bar);
		status_.Right(InputBarRight(running, now - start, progress, info.max_steps));
		// Static key hints were the wrong use of this slot (Seppo): the right end now carries the
		// signal strip via UpdateNavigation; discovery lives in the palette ("?"/ctrl+p) and menu bar.
		status_.Hint(shell_mode_ ? "esc" : "", shell_mode_ ? "exit shell mode" : "");
	}
	// ---- the kilo composer (themes with composer_panel) ----
	void UpdateComposerFrame(const AgentSessionInfo& info) {
		if(!ActiveTheme().composer_panel) return;
		int v = FindStartVendor(info.provider_endpoint);
		bool yl = info.approval_mode == "yolo";
		composer_frame_.Set(info.agent_mode, shell_mode_, info.model_name, v >= 0 ? String(GetStartVendor(v).name) : String(), yl);
	}
	void SetShellMode(bool on) {
		if(shell_mode_ == on) return;
		shell_mode_ = on;
		HideSlash();
		UpdateSelectedStatus();
	}
	// Tab: Code -> Ask -> Debug -> Orchestrator -> Plan -> Code (152025.649). The runtime keeps
	// the mode with the thread; it applies from the next request.
	void CycleMode() {
		AgentSessionInfo info;
		if(!runtime_->GetInfo(selected_id_, info)) return;
		String error;
		if(!runtime_->SetAgentMode(info.id, NextAgentMode(info.agent_mode), error))
			status_.SetText("Mode change failed: " + error);
		else
			UpdateSelectedStatus();
	}
	Rect SlashAnchor() const {
		Size cs = CellSize(), sz = GetSize();
		int row = max(1, cs.cy), label_y = max(row, sz.cy - 7 * row);
		return Rect(0, label_y / row, sz.cx / max(1, cs.cx), sz.cy / row);
	}
	void HideSlash() { if(slash_.IsVisible()) { slash_.Hide(); Refresh(); } }
	// The slash popup follows the composer: "/" and a name without spaces.
	void UpdateSlash() {
		String text = ~composer_;
		bool show = ActiveTheme().composer_panel && (details_ || front_) && !shell_mode_ && composer_.HasFocus() &&
		            text.StartsWith("/") && text.FindFirstOf(" \t\n") < 0;
		if(!show) { HideSlash(); return; }
		Size cs = CellSize(), sz = GetSize();
		Size screen(sz.cx / max(1, cs.cx), sz.cy / max(1, cs.cy));
		if(!slash_.IsVisible()) {
			slash_.SetScreen(screen);
			slash_.Anchor(SlashAnchor());
			slash_.Set(SlashSpec());
		}
		slash_.SetQuery(text.Mid(1));
		if(slash_.GetMatchCount() == 0) { HideSlash(); return; }
		Rect box = slash_.Box();
		slash_.SetScreen(screen, box.TopLeft());
		slash_.SetRect(box.left * cs.cx, box.top * cs.cy, box.Width() * cs.cx, box.Height() * cs.cy);
		if(!slash_.IsVisible()) { slash_.Show(); }
		Refresh();
	}
	void ClearComposer() {
		composer_.Set(String());
		composer_.ClearPastes(); // the input starts over; its collapsed pastes go with it
		TextCtrl::EditPos empty;
		composer_.SetEditPos(empty);
		SyncComposerHeight();
	}
	// The Input pane's height follows the prompt's lines (the theme caps them): whatever changed
	// the text outside a keystroke -- a stash restore, the prompt history, a cleared draft --
	// re-runs the layout so the box shrinks with it. Typing itself syncs through the key hook.
	void SyncComposerHeight() { if(ActiveTheme().composer_panel && !popup_open_) Layout(); }
	// Enter on a command: a command with an argument is pre-filled ("/rename "), others run.
	void PickSlash(int item) {
		const PickerSpec& spec = slash_.GetSpec();
		if(item < 0 || item >= spec.items.GetCount()) return;
		HideSlash();
		const CommandDef& cmd = GetCommand(spec.items[item].value);
		if(cmd.args) {
			String text = String(cmd.slash) + " ";
			composer_.Set(text);
			composer_.SetCursor(composer_.GetLength());
			return;
		}
		ClearComposer();
		NoteCommandUse(cmd.id);
		RunCommand(cmd.id);
	}
	// "/name args" typed out: run it (Enter, Ctrl-D). A paste token in the argument is data the
	// command consumes, so it expands here too (qwen routes slash args the same way).
	bool RunCommandLine() {
		String text = TrimBoth(composer_.ExpandPastes());
		if(!ActiveTheme().composer_panel || !text.StartsWith("/")) return false;
		int sp = text.FindFirstOf(" \t\n");
		int id = FindSlashCommand(sp < 0 ? text : text.Left(sp));
		if(id < 0) return false;
		HideSlash();
		ClearComposer();
		NoteCommandUse(id);
		RunCommand(id, 0, sp < 0 ? String() : TrimBoth(text.Mid(sp)));
		return true;
	}
	// Where a key was pressed (CommandWhere): the front page has its one pane, the thread view
	// its Input, History and neither-focused positions.
	int KeyWhere() const {
		if(front_) return composer_.HasFocus() ? CW_INPUT : CW_OTHER;
		return composer_.HasFocus() ? CW_INPUT : transcript_.HasFocus() ? CW_HISTORY : CW_OTHER;
	}
	// Runs a command of the table (Commands.h): from its key (`key`), the palette or the slash
	// popup (key 0). False: the key does nothing here and goes on to the focused ctrl.
	bool RunCommand(int id, dword key = 0, const String& args = String()) {
		if(front_ && !FrontPageCommand(id)) return false; // the palette bypasses the key routing
		String error;
		switch(id) {
		case CMD_SEND: {
			if(front_) {
				String prompt = TrimBoth(composer_.ExpandPastes());
				if(prompt.IsEmpty()) {
					// Double Ctrl-D on an empty front-page input quits (same as noctium thread view)
					int64 now = ClockMs();
					if(quit_armed_ && now - quit_armed_ < 3000)
						Break();
					else {
						quit_armed_ = now;
						status_.SetText("Press Ctrl-D again to quit");
					}
					return true;
				}
				StartThreadFromMessage(prompt);
				return true;
			}
			if(QuestionIntercept()) return true; // a parked question answers before any busy gate
			if(IsSessionBusy()) { RejectBusy(BUSY_SEND_TEXT); return true; }
			// The composer-panel themes keep kilo's rule exactly (Seppo, 2026-12-25): Enter
			// submits and an empty prompt stays -- nothing to arm, quitting is f10. Noctium
			// keeps its own chord: with the input focused and empty, a second Ctrl-D within
			// 3 s quits. Replays (fake sessions) send empty drafts as they always did.
			if(ActiveTheme().composer_panel) {
				if(String(~composer_).IsEmpty()) return true; // the empty prompt stays put
				Send();
				return true;
			}
			if(!fake_ && String(~composer_).IsEmpty() && composer_.HasFocus()) {
				int64 now = ClockMs();
				if(quit_armed_ && now - quit_armed_ < 3000)
					Break();
				else {
					quit_armed_ = now;
					status_.SetText("Press Ctrl-D again to quit");
				}
				return true;
			}
			quit_armed_ = 0;
			Send();
			return true;
		}
		case CMD_STOP:
			if(!IsSessionBusy()) return false;
			if(fake_) {
				AgentSessionInfo info;
				if(runtime_->GetInfo(selected_id_, info)) {
					int i = fake_by_name_.Find(info.id);
					if(i >= 0) { fake_by_name_[i]->hold.store(false); fake_by_name_[i]->hold_compact.store(false); }
				}
			}
			else if(!runtime_->Pause(selected_id_, error)) status_.SetText("Stop failed: " + error);
			return true;
		case CMD_COMPACT: CompactThread(); return true;
		case CMD_COPY: CopyLastAnswer(); return true;
		case CMD_CONFIG:
			if(details_) { String id = selected_id_; Configure(); OpenSession(id); }
			else Configure();
			return true;
		case CMD_FRONT: if(!front_) ShowFront(); return true;
		case CMD_PALETTE: ShowPalette(); return true;
		case CMD_RENAME: {
			AgentSessionInfo info;
			if(args.IsEmpty()) RenameThread();
			else if(!runtime_->Rename(selected_id_, args, error)) ShowPopup(ThreadErrorSpec("Rename failed: " + error));
			else if(runtime_->GetInfo(selected_id_, info)) header_.SetText(ThreadTitle(info.name, ThreadWorkspaceLabel(info)));
			return true;
		}
		case CMD_WORKSPACE: Workspace(); return true;
		case CMD_TAG: {
			if(args.IsEmpty()) TagThread(selected_id_);
			else {
				String error;
				if(!runtime_->SetProject(selected_id_, args, error)) ShowPopup(ThreadErrorSpec("Tag failed: " + error));
			}
			return true;
		}
		case CMD_YOLO: {
			AgentSessionInfo info;
			if(!runtime_->GetInfo(selected_id_, info)) return false;
			String error;
			String next = info.approval_mode == "yolo" ? "confirm" : "yolo";
			if(!runtime_->SetApprovalMode(info.id, next, error))
				status_.SetText("YOLO toggle failed: " + error);
			else
				UpdateSelectedStatus();
			return true;
		}
		case CMD_SHELL_APPROVALS: {
			// Kilo-style switch from ctrl+p: flip the GLOBAL default (settings.yaml), not just
			// the open thread -- new threads inherit it, and idle threads adopt it at once
			// (same reach as Configure()'s Security item). Running threads keep their mode.
			AgentConfig cfg;
			String error;
			AuthStore::LoadSettings(cfg, error);
			String next = TrimBoth(cfg.mode) == "yolo" ? String("confirm") : String("yolo");
			cfg.mode = next;
			if(!AuthStore::SaveSettings(cfg, error)) {
				status_.SetText("Shell approvals change failed: " + error);
				return true;
			}
			config_.mode = next;
			for(const AgentSessionInfo& s : runtime_->List()) {
				if(s.status != "running" && s.status != "queued") {
					String serr;
					runtime_->SetApprovalMode(s.id, next, serr);
				}
			}
			RefreshFrontModeLine();
			UpdateSelectedStatus();
			status_.SetText(next == "confirm" ? String("Shell approvals ON by default -- new threads ask")
			                                  : String("Shell approvals OFF by default (YOLO)"));
			return true;
		}
		case CMD_TTY_ATTACH: TtyAttach(args); return true;
		case CMD_MOVE: if(!details_) return false; MoveThread(selected_id_); return true;
		case CMD_MODE: CycleMode(); return true;
		case CMD_MEMORY: ShowMemory(); return true;
		case CMD_TASKS: ShowTasks(); return true;
		case CMD_BROWSE: BrowseFiles(args); return true;
		case CMD_PEEK_NEW: NewPeek(args); return true;
		case CMD_PEEKS: ShowPeeks(); return true;
		case CMD_IMPORT_QWEN: ShowImportQwen(); return true;
		case CMD_SHELL:
			if(shell_mode_ || (key && !String(~composer_).IsEmpty())) return false; // '!' is text then
			if(!composer_.HasFocus()) { composer_.SetFocus(); FocusChanged(false); }
			SetShellMode(true);
			return true;
		case CMD_FOCUS_INPUT: composer_.SetFocus(); FocusChanged(false); return true;
		case CMD_FOCUS_HISTORY: if(!details_) return false; transcript_.SetFocus(); FocusChanged(true); return true;
		case CMD_BLOCK: {
			String block = transcript_.ToggleNearCursor();
			if(block.GetCount()) ToggleBlock(block);
			return true;
		}
		case CMD_HISTORY_PREV: return StepHistory(-1);
		case CMD_HISTORY_NEXT: return StepHistory(1);
		case CMD_STASH: StashDraft(); return true;
		case CMD_STASH_POP: {
			StashEntry e;
			if(!Recall().Pop(e)) ShowToast("The stash is empty");
			else RestoreDraft(e.text);
			return true;
		}
		case CMD_STASH_LIST: ShowStash(); return true;
		case CMD_PAGE_UP: transcript_.PageUpView(); UpdateSelectedStatus(); return true;
		case CMD_PAGE_DOWN: transcript_.PageDownView(); UpdateSelectedStatus(); return true;
		case CMD_END: transcript_.EndView(); UpdateSelectedStatus(); return true;
		case CMD_SESSIONS: ShowSessions(); return true;
		case CMD_MENUBAR:
			prefs_.menu_bar = !prefs_.menu_bar;
			if(!SaveTuiConfig(prefs_)) ShowPopup(ErrorSpec("failed to write " + GetTuiConfigPath()));
			UpdateMenuBar();
			Layout();
			ShowToast(prefs_.menu_bar ? "Menu bar shown -- alt+1..6 opens a menu" : "Menu bar hidden");
			return true;
		case CMD_QUIT: {
			// Beta exploration log #4 (HIGH): one F10 killed the whole app with no confirm --
			// mid-task that risks an accidental total exit. Threads survive in the catalog, but
			// ask first; once a quit is confirmed the rest of this run exits without asking again.
			if(!quit_confirmed_) {
				PopupSpec s;
				s.id = "quit-confirm";
				s.message = "Quit SweAgentTui?\n\n"
				            "Threads stay saved -- any of them can be reopened from the front page.";
				s.rows << "Quit" << "Stay";
				if(ShowPopup(s).choice != 0)
					return true;
				quit_confirmed_ = true;
			}
			Break();
			return true;
		}
		case CMD_RESTART: RestartSeat(true); return true;
		}
		return false;
	}
	// Re-exec over the launcher path (Seppo, 2027-01-01): a rebuild replaces the cache
	// file by rename while this process keeps running on the old inode; execv resolves
	// the PATH again and lands on the new binary -- same pid, same tty, the pane never
	// drops to a shell. Threads/history/pending questions live in the broker daemon and
	// survive; only an unsent composer draft is lost, hence the confirm. The admin control
	// bus (Seppo, 2027-01-02) calls this with confirm=false: the operator asked for it.
	void RestartSeat(bool confirm) {
		if(confirm) {
			PopupSpec s;
			s.id = "restart-confirm";
			s.message = "Restart SweAgentTui?\n\n"
			            "Threads, history and pending questions stay saved on the broker.\n"
			            "Text still unsent in the composer is lost.";
			s.rows << "Restart" << "Stay";
			if(ShowPopup(s).choice != 0)
				return;
		}
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
			std::string raw;
			{
				char buf[4096];
				int fd = ::open("/proc/self/cmdline", O_RDONLY);
				if(fd >= 0) {
					for(;;) {
						int n = ::read(fd, buf, sizeof(buf));
						if(n <= 0)
							break;
						raw.append(buf, (size_t)n);
					}
					::close(fd);
				}
			}
			Vector<String> args;
			size_t pos = 0;
			for(;;) {
				size_t z = raw.find('\0', pos);
				String a(raw.substr(pos, z == std::string::npos ? std::string::npos : z - pos).c_str());
				if(!a.IsEmpty())
					args.Add(a);
				if(z == std::string::npos)
					break;
				pos = z + 1;
			}
		if(args.IsEmpty()) {
			ShowPopup(ErrorSpec("cannot restart: no invocation path known"));
			return;
		}
		String path = args[0];
		if(::access(~path, R_OK | X_OK) != 0) {
			ShowPopup(ErrorSpec("cannot restart: " + path + " is not executable"));
			return;
		}
		std::vector<const char *> argv;
		for(int i = 0; i < args.GetCount(); i++)
			argv.push_back(~args[i]);   // the Strings above outlive every conversion
		argv.push_back(nullptr);
		::execv(~path, const_cast<char *const *>(argv.data()));
		ShowPopup(ErrorSpec("restart failed: " + path));
#else
		ShowPopup(ErrorSpec("restart is only supported on the Linux/BSD launcher builds"));
#endif
	}
	// ---- the admin control bus (Seppo, 2027-01-02) ----
	// While attached, one HELD broker subscription listens for the operator CLI's "admin"
	// verb relayed as {"event":"control",...} NDJSON lines. Only attach mode carries one;
	// the fake replays stay hermetic. Reconnects on a stoppable backoff so neither a dead
	// daemon nor a shutdown ever parks the thread.
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
	void StartAdminListener() {
		if(fake_ || admin_running_.load())
			return;
		if(!runtime_ || !runtime_->IsRemote())
			return;
		String path = runtime_->GetBrokerPath();
		if(path.IsEmpty())
			return;
		admin_stop_.store(false);
		admin_running_.store(true);
		auto guard = alive_;
		std::thread t([this, guard, path] { AdminListenLoop(guard, path); });
		if(t.joinable()) {
			if(admin_thread_.joinable())
				admin_thread_.detach(); // never assign over a worker that may still own it (SI 5ebed23)
			admin_thread_ = std::move(t);
		}
	}
	void WaitAdminStop(int ms) {
		for(int waited = 0; waited < ms && !admin_stop_.load(); waited += 50)
			Sleep(50);
	}
	void AdminListenLoop(std::shared_ptr<std::atomic<bool>> guard, String path) {
		const bool trace = !GetEnv("SWEAGENT_ADMIN_DEBUG").IsEmpty();
		if(trace)fprintf(stderr, "[admin] listen start path=%s\n", ~path);
		while(guard->load() && !admin_stop_.load()) {
			int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
			if(fd < 0) {
				WaitAdminStop(2000);
				continue;
			}
			// Plain socket() fds lack CLOEXEC by default; without this the subscription
			// would ride RestartSeat's execv into the new image and leak a daemon sink.
			::fcntl(fd, F_SETFD, ::fcntl(fd, F_GETFD) | FD_CLOEXEC);
			struct sockaddr_un addr;
			memset(&addr, 0, sizeof(addr));
			addr.sun_family = AF_UNIX;
			if(path.GetCount() >= (int)sizeof(addr.sun_path)) {
				::close(fd);
				WaitAdminStop(5000);
				continue;
			}
			strcpy(addr.sun_path, ~path);
			if(::connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
				::close(fd);
				WaitAdminStop(2000);
				continue;
			}
			timeval rtimeout = { 1, 0 }; // recv wakes每second at worst, so shutdown never waits on it
			::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rtimeout, sizeof(rtimeout));
			ValueMap req;
			req.Add("command", Value(String("subscribe")));
			String payload = AsJSON(Value(req)) + "\n";
			const char *data = ~payload;
			int remaining = payload.GetCount();
			bool subscribed = true;
			while(remaining > 0) {
				ssize_t sent = ::send(fd, data, remaining, MSG_NOSIGNAL);
				if(sent <= 0) {
					subscribed = false;
					break;
				}
				data += sent;
				remaining -= sent;
			}
			String acc;
			char buffer[4096];
			while(subscribed && guard->load() && !admin_stop_.load()) {
				ssize_t n = ::recv(fd, buffer, sizeof(buffer), 0);
				if(n > 0) {
					acc.Cat(buffer, n);
					if(trace)fprintf(stderr, "[admin] recv %d bytes\n", (int)n);
					int nl;
					while((nl = acc.Find('\n')) >= 0) {
						String line = acc.Left(nl);
						acc = acc.Mid(nl + 1);
						if(trace)fprintf(stderr, "[admin] line=%s\n", ~line);
						String check = line;
						TrimLeft(check);
						TrimRight(check);
						if(check.IsEmpty())
							continue;
						Value v;
						try { v = ParseJSON(line); }
						catch(...) { continue; }
						if(!v.Is<ValueMap>())
							continue;
						ValueMap m(v);
						Value ev = m.Get("event");
						if(!(ev.Is<String>() && AsString(ev) == "control"))
							continue;
						Value action_v = m.Get("action");
						String action = action_v.Is<String>() ? AsString(action_v) : String();
						Value params = m.Get("params");
						String pjson = params.Is<void>() ? String() : AsJSON(params);
						if(trace)fprintf(stderr, "[admin] dispatch action=%s\n", ~action);
						UPP::PostCallback([this, guard, action, pjson] {
							if(guard->load())
								HandleAdminControl(action, pjson);
						});
					}
					continue;
				}
				// The recv timeout (SO_RCVTIMEO) is NOT a disconnect: dropping the socket on
				// idle would blind the bus for the whole backoff window and lose relayed
				// lines. Only EOF or a real error reconnects.
				if(n == 0)
					break; // clean disconnect: daemon gone or took the path over
				if(errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
					continue; // idle tick -- stay subscribed, re-check the stop flags
				break;
			}
			::shutdown(fd, SHUT_RDWR);
			::close(fd);
			if(!admin_stop_.load())
				WaitAdminStop(2000); // reconnect backoff; the loop re-checks guard and stop
		}
		admin_running_.store(false);
	}
	void HandleAdminControl(const String& action, const String& params_json) {
		if(!GetEnv("SWEAGENT_ADMIN_DEBUG").IsEmpty())
			fprintf(stderr, "[admin] ui handle action=%s params=%s\n", ~action, ~params_json);
		if(action == "restart") {
			RestartSeat(false);
			return;
		}
		status_.SetText("Admin action '" + (action.IsEmpty() ? String("(none)") : action) +
		                "' is not handled by this seat");
	}
#else
	void StartAdminListener() {}
#endif
	// ---- Task51: prompt history and the stash ----
	// Up/Down in the Input pane (from its first / last line): the thread's earlier prompts
	// (HistoryBrowse). Shell commands come back in shell mode (themes with composer_panel only).
	bool StepHistory(int dir) {
		if(!details_ || selected_id_.IsEmpty()) return false;
		String text = ~composer_;
		int cursor = composer_.GetCursor(), line = composer_.GetLine(cursor);
		if(dir < 0 ? line > 0 : line < composer_.GetLineCount() - 1) return false;
		bool shells = ActiveTheme().composer_panel;
		HistoryBrowse& b = browse_.GetAdd(selected_id_);
		if(b.back > 0 && text != b.shown) b.Reset();
		// A shell mode the user switched on keeps its (empty) input as the draft.
		if(b.back == 0 && shell_mode_) return false;
		PromptEntry e;
		if(!b.Step(Recall().Prompts(selected_id_, shells), dir, text, e)) return false;
		HideSlash();
		composer_.Set(e.text);
		composer_.SetCursor(dir < 0 ? 0 : composer_.GetLength());
		SetShellMode(shells && e.shell);
		UpdateSelectedStatus();
		SyncComposerHeight();
		return true;
	}
	void ResetHistory() { int i = browse_.Find(selected_id_); if(i >= 0) browse_[i].Reset(); }
	void RestoreDraft(const String& text) {
		HideSlash();
		SetShellMode(false);
		composer_.Set(text);
		composer_.SetCursor(composer_.GetLength());
		ResetHistory();
		if(!composer_.HasFocus()) { composer_.SetFocus(); FocusChanged(false); }
		SyncComposerHeight();
	}
	// ctrl+s: the draft goes to the stash (Recall()) and the input is cleared. Expanded: the
	// stash outlives this composer's paste blobs (ClearComposer drops them), so a restored
	// draft must not carry a token with nothing behind it.
	void StashDraft() {
		String text = composer_.ExpandPastes();
		if(TrimBoth(text).IsEmpty()) { ShowToast("Nothing to stash"); return; }
		Recall().Push(text, selected_id_);
		ClearComposer();
		SetShellMode(false);
		ResetHistory();
		ShowToast(Format("Draft stashed (%d)", Recall().Stash().GetCount()));
	}
	// ---- Native Plans views (/memory, /tasks): the records and tasks live in the Plans
	// repositories (BazaarCore Manager package), reached through SweMemoryStore's resolution
	// so SWEAGENT_PLANS_ROOT / SetRootOverride isolate them like everywhere else. ----
	String FocusedWorkspace() {
		AgentSessionInfo info;
		if(details_ && runtime_ && runtime_->GetInfo(selected_id_, info)) {
			if(!info.linked_workspace.IsEmpty()) return info.linked_workspace;
			if(!info.workspace_dir.IsEmpty()) return info.workspace_dir;
		}
		return config_.workspace_dir;
	}
	// The project whose memory and tasks are in focus: the thread's project tag wins when it
	// names a registered project, the workspace scan-root heuristic is the fallback.
	String FocusedProjectSlug() {
		AgentSessionInfo info;
		if(details_ && runtime_ && runtime_->GetInfo(selected_id_, info) && !info.project.IsEmpty()) {
			String slug = SweMemoryStore::ProjectSlugForTag(info.project);
			if(!slug.IsEmpty())
				return slug;
		}
		return SweMemoryStore::ProjectSlugForWorkspace(FocusedWorkspace());
	}
	struct MemRow : Moveable<MemRow> {
		String dir;    // the scope directory
		String scope;  // "personal" or the project slug
		String name;
		String text;
		String author;
		int    modified = 0;
		bool   guarded = false;  // has any protection marker
		bool   penalized = false;
		Vector<String> topics;
	};
	static String MemRowInfo(const MemRow& row) {
		String s;
		if(row.guarded) {
			s = "[protected";
			if(row.penalized)
				s += ", penalized";
			s += "]";
		}
		if(!row.topics.IsEmpty()) {
			if(!s.IsEmpty()) s += " ";
			s += Join(row.topics, ",");
		}
		return s;
	}
	Vector<MemRow> MemoryRows() {
		Vector<MemRow> rows;
		auto add_scope = [&rows](const String& dir, const String& scope,
		                         const Vector<MemoryRecord>& records) {
			for(const MemoryRecord& rec : records) {
				MemRow r;
				r.dir = dir;
				r.scope = scope;
				r.name = rec.name;
				r.text = rec.text;
				r.author = rec.author;
				r.modified = rec.modified;
				r.guarded = rec.policy.protect || rec.policy.interval_secs > 0 ||
				             !rec.policy.questions.IsEmpty();
				r.penalized = rec.policy.penalty_until > MemoryNowEpoch();
				for(const String& t : rec.topics)
					r.topics.Add(t);
				rows.Add(pick(r));
			}
		};
		String pdir = SweMemoryStore::PersonalDir();
		if(!pdir.IsEmpty() && !config_.hide_personal_memory && !SweMemoryStore::PersonalExcluded())
			add_scope(pdir, "personal", MemoryListScope(pdir));
		String slug = FocusedProjectSlug();
		if(!slug.IsEmpty()) {
			String prj = SweMemoryStore::ProjectDirForSlug(slug);
			add_scope(prj, slug, MemoryListScope(prj));
		}
		return rows;
	}
	enum { MEM_VIEW = 1, MEM_EDIT = 2, MEM_ERASE = 3, MEM_TOGGLE_PERSONAL = 4 };
	void ShowMemory() {
		while(true) {
			Vector<MemRow> rows = MemoryRows();
			PickerSpec s;
			s.id = "memory";
			s.title = config_.hide_personal_memory ? "Memory records (personal hidden)" : "Memory records";
			s.placeholder = "Search records";
			s.large = true;
			for(int i = 0; i < rows.GetCount(); i++) {
				PickerItem& it = s.items.Add(PickerItem(rows[i].name, MemRowInfo(rows[i]), rows[i].scope));
				it.keywords = rows[i].text;
				it.value = i;
			}
			s.hints << "enter" << "view" << "ctrl+e" << "guarded edit" << "ctrl+d" << "erase"
			       << "ctrl+y" << (config_.hide_personal_memory ? "show personal" : "hide personal");
			s.actions.Add(PickerAction(K_CTRL_E, MEM_EDIT));
			s.actions.Add(PickerAction(K_CTRL_D, MEM_ERASE, "Press ctrl+d again to erase"));
			s.actions.Add(PickerAction(K_CTRL_Y, MEM_TOGGLE_PERSONAL));
			PickerResult r = RunPicker(s);
			if(r.action == MEM_TOGGLE_PERSONAL) {
				config_.hide_personal_memory = !config_.hide_personal_memory;
				if(!fake_) {
					String serr;
					if(!AuthStore::SaveSettings(config_, serr)) {
						ShowToast("Saving the toggle failed: " + serr);
						continue;
					}
				}
				ShowToast(config_.hide_personal_memory ? "Personal memory hidden from this view"
				                                       : "Personal memory shown in this view");
				continue;
			}
			if(r.action == MEM_EDIT && r.item >= 0) {
				EnterMemEdit(rows[r.item]);
				return;
			}
			if(r.action == MEM_ERASE && r.item >= 0) {
				if(MemoryDelete(rows[r.item].dir, rows[r.item].name))
					ShowToast(Format("Erased '%s' -- deletion is unguarded by design", rows[r.item].name));
				else
					ShowPopup(ErrorSpec("cannot erase '" + rows[r.item].name + "'"));
				continue;
			}
			if(r.item >= 0) {
				const MemRow& row = rows[r.item];
				String head = Format("%s   [%s]\nAuthor: %s\nModified: %d\nTopics: %s\n\n",
				                     row.name, row.scope,
				                     row.author.IsEmpty() ? "(unknown)" : row.author, row.modified,
				                     row.topics.IsEmpty() ? "(none)" : Join(row.topics, ", "));
				PopupSpec d;
				d.id = "memory-record";
				d.message = head + row.text;
				d.fill = true;
				RunPopup(d);
				continue;
			}
			return; // ESC
		}
	}
	// The composer becomes the record editor: its text is the draft, ctrl+s saves through the
	// guarded path (questionnaire answers asked one popup at a time), esc restores the input.
	void EnterMemEdit(const MemRow& row) {
		mem_edit_draft_ = String(~composer_);
		mem_edit_dir_ = row.dir;
		mem_edit_name_ = row.name;
		mem_edit_mode_ = true;
		HideSlash();
		SetShellMode(false);
		composer_.Set(row.text);
		composer_.SetCursor(composer_.GetLength());
		SyncComposerHeight();
		if(!composer_.HasFocus()) { composer_.SetFocus(); FocusChanged(false); }
		status_.SetText(Format("Editing memory '%s' in %s -- ctrl+s saves, esc discards",
		                       row.name, row.scope));
	}
	void ExitMemEdit(const String& status_text) {
		mem_edit_mode_ = false;
		composer_.Set(mem_edit_draft_);
		composer_.SetCursor(composer_.GetLength());
		SyncComposerHeight();
		mem_edit_dir_.Clear();
		mem_edit_name_.Clear();
		status_.SetText(status_text);
	}
	void CancelMemEdit() { ExitMemEdit("Memory edit discarded"); }
	void SaveMemEdit() {
		MemoryRecord rec;
		MemoryGet(mem_edit_dir_, mem_edit_name_, rec); // a missing record reads as unprotected
		Vector<String> answers;
		for(int i = 0; i < rec.policy.questions.GetCount(); i++) {
			PopupSpec q;
			q.id = "memory-question";
			q.message = Format("%d/%d  %s", i + 1, rec.policy.questions.GetCount(),
			                   rec.policy.questions[i].question);
			q.input = true;
			q.masked = false;
			PopupResult r = RunPopup(q);
			if(r.choice < 0)
				return; // esc drops the save attempt; the edit stays open
			answers.Add(r.input);
		}
		MemoryWriteResult w = MemorySet(mem_edit_dir_, mem_edit_name_, composer_.ExpandPastes(),
		                                "SweAgentTui", answers, MemoryNowEpoch());
		if(!w.ok) {
			String msg = "Refused: " + w.error;
			if(w.guard.wait_secs > 0)
				msg << Format("\nTry again in %d second(s).", w.guard.wait_secs);
			ShowPopup(ErrorSpec(msg));
			return;
		}
		ExitMemEdit(Format("Memory '%s' saved", mem_edit_name_));
	}
	// /tasks: the focused project's tasks that are not done or cancelled, grouped by phase.
	void ShowTasks() {
		String root = SweMemoryStore::PlansRoot();
		if(root.IsEmpty()) {
			ShowPopup(ErrorSpec("No Plans root is configured; ask the user to run "
			                    "'mgr config set root <path>' first."));
			return;
		}
		ManagerStore store;
		store.SetRootDir(root);
		store.ApplyConfigBindings();
		store.LoadAll();
		String slug = FocusedProjectSlug();
		if(slug.IsEmpty()) {
			ShowPopup(ErrorSpec("No managed project in focus.\nTag the thread with its project "
			                    "(#name, /tag) or link/focus its workspace folder."));
			return;
		}
		while(true) {
			Vector<const Task*> tasks;
			PickerSpec s;
			s.id = "tasks";
			s.title = "Tasks - " + slug;
			s.placeholder = "Search tasks";
			s.large = true;
			for(const Phase* ph : store.PhasesFor(slug)) {
				bool any = false;
				for(const Task* t : store.TasksForPhase(slug, ph->seq)) {
					String st = ToLower(t->status);
					if(st == "done" || st == "cancelled")
						continue;
					PickerItem& it = s.items.Add(PickerItem(Format("#%d %s", t->seq, t->title),
					                                        Format("%s u%d", st.IsEmpty() ? "open" : st,
					                                                t->urgency == 0 ? 3 : t->urgency),
					                                        Format("ph%d %s", ph->seq, ph->title)));
					it.keywords = t->description + " " + t->instructions;
					it.value = tasks.GetCount();
					tasks.Add(t);
					any = true;
				}
				if(!any)
					continue;
			}
			if(tasks.IsEmpty()) {
				ShowToast(Format("No open tasks in %s", slug));
				return;
			}
			s.hints << "enter" << "view";
			PickerResult r = RunPicker(s);
			if(r.item < 0)
				return;
			const Task* t = tasks[r.item];
			PopupSpec d;
			d.id = "task-record";
			d.message = Format("#%d  %s\nStatus: %s\nUrgency: %d%s\nParticipation: %s\n\nDescription:\n%s\n\n"
			                   "Instructions:\n%s\n\nResult:\n%s",
			                  t->seq, t->title, t->status.IsEmpty() ? "open" : t->status,
			                  t->urgency == 0 ? 3 : t->urgency,
			                  t->urgency_note.IsEmpty() ? String() : " (" + t->urgency_note + ")",
			                  t->participation,
			                  t->description.IsEmpty() ? String("(empty)") : t->description,
			                  t->instructions.IsEmpty() ? String("(empty)") : t->instructions,
			                  t->result.IsEmpty() ? String("(empty)") : t->result);
			d.fill = true;
			RunPopup(d);
		}
	}
	// /browse (Seppo batch 2026-12-28, survey U1/E6/U12): the runtime-tree file browser. It
	// starts at the thread's effective workspace (or `args` as an absolute start) and walks any
	// folder on disk with the memory/tasks picker machinery: enter opens a folder or views a
	// file, ctrl+y copies the selected file's contents out. Reading shared docs, questionnaires
	// and plans no longer forces a shell escape. Writes stay out of this surface on purpose.
	enum { BR_UP = -2, BR_COPY = 2 };
	void BrowseFiles(const String& start) {
		// The --dry / --dry-run channel: no picker, no popups -- the listing replaces this
		// thread's note and shows at the transcript end on the next render. Every outcome (a
		// listing, a dump, an error, an unknown flag) travels through the note so a scripted
		// session always sees the result in its captures.
		String arg = TrimBoth(start);
		if(arg.GetCount() && arg[0] == '-') {
			int sp = arg.Find(' ');
			String flag = sp < 0 ? arg : arg.Mid(0, sp);
			if(flag != "--dry" && flag != "--dry-run") {
				SetBrowseNote(Format("browse: unknown flag %s; use /browse [--dry|--dry-run] [path]", flag));
				return;
			}
			DryBrowse(sp < 0 ? String() : TrimBoth(arg.Mid(sp + 1)));
			return;
		}
		String root = start;
		if(root.IsEmpty()) {
			AgentSessionInfo info;
			if(runtime_ && runtime_->GetInfo(selected_id_, info))
				root = ThreadWorkspace(info);
		}
		if(root.IsEmpty() || !DirectoryExists(root)) {
			root = GetCurrentDirectory();
			if(root.IsEmpty()) {
				ShowPopup(ErrorSpec("No folder to browse from; pass one: /browse <path>"));
				return;
			}
		}
		root = NormalizePath(root);
		while(true) {
			if(!DirectoryExists(root)) {
				ShowPopup(ErrorSpec("Not a folder: " + root));
				return;
			}
			Vector<String> dirs, files;
			FindFile ff(AppendFileName(root, "*"));
			while(ff) {
				String name = ff.GetName();
				// Advance every pass: a `continue` past ff.Next() spins here forever on "."
				if(name != "." && name != "..")
					(ff.IsFolder() ? dirs : files).Add(name);
				ff.Next();
			}
			Sort(dirs);
			Sort(files);
			PickerSpec s;
			s.id = "browse";
			s.title = "Browse files - " + root;
			s.placeholder = "Filter names";
			s.large = true;
			Vector<String> paths; // parallel to the items: what Enter/copy acts on (".." has none)
			String parent = GetFileFolder(root);
			if(parent.GetCount() && parent != root) { // "/" has no way up
				PickerItem& up = s.items.Add(PickerItem("../", root, ""));
				up.value = BR_UP;
			}
			for(int i = 0; i < dirs.GetCount(); i++) {
				PickerItem& it = s.items.Add(PickerItem(dirs[i] + "/", String(), ""));
				it.value = paths.GetCount();
				paths.Add(AppendFileName(root, dirs[i]));
			}
			for(int i = 0; i < files.GetCount(); i++) {
				PickerItem& it = s.items.Add(PickerItem(files[i], String(), ""));
				it.value = paths.GetCount();
				paths.Add(AppendFileName(root, files[i]));
			}
			s.hints << "enter" << "open" << "ctrl+y" << "copy file";
			s.actions.Add(PickerAction(K_CTRL_Y, BR_COPY));
			PickerResult r = RunPicker(s);
			if(r.item < 0)
				return; // ESC
			if(r.action == BR_COPY) {
				if(r.item < 0 || r.value == BR_UP || DirectoryExists(paths[r.value])) {
					ShowToast("Select a file to copy");
					continue;
				}
				String content = LoadFile(paths[r.value]);
				if(content.IsVoid()) { ShowPopup(ErrorSpec("cannot read " + paths[r.value])); continue; }
				CopyToClipboard(content);
				ShowToast(Format("Copied %d bytes from %s", content.GetCount(), paths[r.value]));
				continue;
			}
			if(r.value == BR_UP) {
				root = GetFileFolder(root);
				continue;
			}
			String picked = paths[r.value];
			if(DirectoryExists(picked)) {
				root = picked;
				continue;
			}
			ViewBrowsedFile(picked);
		}
	}
	// The dry channel's two halves: build the listing, then park it on the thread. Without an
	// open thread there is no transcript to render into, so a toast carries the short version.
	void DryBrowse(const String& start) { SetBrowseNote(DryBrowseListing(start)); }
	void SetBrowseNote(const String& text) {
		if(selected_id_.IsEmpty()) {
			ShowToast(text.GetCount() > 70 ? text.Mid(0, 70) + "..." : text);
			return;
		}
		browse_notes_.GetAdd(selected_id_) = text; // replaces the thread's previous listing
		RefreshConversation();
	}
	void ViewBrowsedFile(const String& path) {
		String content = LoadFile(path);
		if(content.IsVoid()) {
			ShowPopup(ErrorSpec("cannot read " + path));
			return;
		}
		const int CAP = 4000;
		Vector<String> lines = Split(content, '\n', false);
		int shown = min(lines.GetCount(), CAP);
		PopupSpec p;
		p.id = "file-view";
		p.tall = true;
		for(int i = 0; i < shown; i++)
			p.rows.Add(lines[i]);
		if(p.rows.IsEmpty())
			p.rows.Add("(empty file)");
		p.message = Format("%s -- %d line%s%s   pgup/pgdn scroll, esc closes", path, shown,
		                   shown == 1 ? "" : "s",
		                   lines.GetCount() > CAP ? Format(" (first %d of %d)", CAP, lines.GetCount()) : String());
		RunPopup(p);
	}
	// ctrl+o, /stashes: the stashed drafts, newest first; the chosen one replaces the input.
	// Picker themes: kilo's Stash dialog (ctrl+d twice deletes, the list comes back); others:
	// a popup list.
	void ShowStash() {
		HideSlash();
		for(;;) {
			const Vector<StashEntry>& stash = Recall().Stash();
			if(stash.IsEmpty()) { ShowToast("The stash is empty"); return; }
			int index = -1;
			bool remove = false;
			if(ActiveTheme().picker_panels) {
				Ptr<Ctrl> was = GetFocusCtrl();
				popup_open_ = true;
				PickerResult r = RunPicker(StashPickerSpec(stash, RecallNow()));
				popup_open_ = false;
				if(was && was->IsVisible()) was->SetFocus();
				if(r.item < 0) return;
				index = r.value;
				remove = r.action == STASH_DELETE;
			}
			else {
				PopupResult r = ShowPopup(StashPopupSpec(stash, RecallNow()));
				index = StashPopupEntry(stash, r.choice);
				if(index < 0) return;
			}
			if(remove) { Recall().Remove(index); continue; }
			StashEntry e;
			if(Recall().Take(index, e)) RestoreDraft(e.text);
			return;
		}
	}
	// The menu bar (Seppo, 2026-12-25): hidden by default like kilo, toggled with alt+m,
	// /menubar or the preferences and kept in sweagenttui.json. While it shows, its sections
	// carry their numbers and alt+1..6 opens the nth as a picker of the section's commands.
	void UpdateMenuBar() {
		if(!prefs_.menu_bar) { menu_bar_.Hide(); return; }
		Vector<String> sections = MenuSections(), seg;
		for(int i = 0; i < sections.GetCount(); i++) {
			seg.Add(Format(" %d ", i + 1));
			seg.Add(sections[i] + (i + 1 < sections.GetCount() ? "   " : String()));
		}
		menu_bar_.Segments(seg, String());
		menu_bar_.Show();
	}
	void ShowMenu(int section) {
		HideSlash();
		Ptr<Ctrl> focus = GetFocusCtrl(); // as the palette: the focus goes back where it was
		popup_open_ = true;
		PickerResult r = RunPicker(MenuSectionSpec(MenuSections()[section], CW_THREAD, ActiveTheme()));
		popup_open_ = false;
		if(focus) focus->SetFocus();
		else if(details_) composer_.SetFocus();
		if(r.item >= 0) { NoteCommandUse(r.value); RunCommand(r.value); }
	}
	// ctrl+p, /help (themes with picker_panels): every command of this view with its keys; the
	// picked one runs where the focus was.
	void ShowPalette() {
		HideSlash();
		Ptr<Ctrl> focus = GetFocusCtrl();
		popup_open_ = true;
		PickerResult r = RunPicker(CommandPaletteSpec(CW_THREAD, ActiveTheme(), true));
		popup_open_ = false;
		if(focus) focus->SetFocus();
		else if(details_) composer_.SetFocus();
		if(r.item >= 0) { NoteCommandUse(r.value); RunCommand(r.value); }
	}
	// Task50, 'd' (or ctrl+d twice in the sessions picker): the runtime refuses a busy thread, and
	// keeps the thread if its file cannot be removed; both are shown in an error popup.
	bool DeleteThread(const String& id, bool ask) {
		AgentSessionInfo info;
		if(id.IsEmpty() || !runtime_->GetInfo(id, info)) return false;
		if(ask && ShowPopup(DeleteThreadSpec(info.name)).choice != 0) return false;
		String error;
		if(!runtime_->Delete(id, error)) { ShowPopup(ThreadErrorSpec("Delete failed: " + error)); return false; }
		drafts_.RemoveKey(id); view_positions_.RemoveKey(id); view_follow_.RemoveKey(id); browse_.RemoveKey(id);
		browse_notes_.RemoveKey(id);
		Recall().ForgetThread(id);
		if(last_opened_ == id) last_opened_.Clear();
		if(details_ && selected_id_ == id) { selected_id_.Clear(); ShowFront(); } // the open thread is gone: the front page
		return true;
	}
	// Task50, 'm': move the thread to another workspace folder (AgentSessionRuntime::Move): the
	// known folders, or one typed in.
	void MoveThread(const String& id) {
		AgentSessionInfo info;
		if(id.IsEmpty() || !runtime_->GetInfo(id, info)) return;
		String cwd = GetCurrentDirectory();
		Vector<String> targets = MoveTargets(runtime_->List(), ThreadWorkspace(info), FindGitRoot(cwd), cwd);
		PopupResult r = ShowPopup(MoveThreadSpec(info.name, targets));
		if(r.choice < 0) return;
		String folder;
		if(r.choice < targets.GetCount()) folder = targets[r.choice];
		else {
			PopupResult path = ShowPopup(MoveFolderSpec());
			folder = TrimBoth(path.input);
			if(path.choice < 0 || folder.IsEmpty()) return;
		}
		String error;
		if(!runtime_->Move(id, folder, error)) { ShowPopup(ThreadErrorSpec("Move failed: " + error)); return; }
		if(error.GetCount()) ShowPopup(ThreadErrorSpec(error)); // moved, an old copy was left behind
		if(runtime_->GetInfo(id, info)) {
			if(details_ && selected_id_ == id) header_.SetText(ThreadTitle(info.name, ThreadWorkspaceLabel(info)));
			ShowToast("Moved to " + ThreadWorkspace(info));
		}
	}
	// The thread list as a popup -- it is the list now. Opened by 'l', the ctrl+x l leader chord
	// and the palette's "Switch thread"; Enter opens one, ctrl+d (twice) deletes, ctrl+r renames,
	// ctrl+e archives or unarchives, ctrl+f pins, ctrl+t sets or clears the project tag, ctrl+a
	// switches the scope, typing filters (the archived threads appear under "Archived", "#name"
	// lists only the threads tagged with it), and after an action the picker comes back.
	void ShowSessions() {
		HideSlash();
		String focus = details_ ? selected_id_ : String();
		bool every = false; // Task51: ctrl+a lists the threads of all workspaces
		for(;;) {
			Vector<AgentSessionInfo> all = runtime_->List();
			Ptr<Ctrl> was = GetFocusCtrl();
			popup_open_ = true;
			PickerResult r = RunPicker(SessionsPickerSpec(all, details_ ? selected_id_ : String(), focus, Now(),
			                                              every ? String() : config_.workspace_dir));
			popup_open_ = false;
			if(was && was->IsVisible()) was->SetFocus();
			if(r.action == SESSION_SCOPE) {
				every = !every;
				if(r.item >= 0 && r.value >= 0 && r.value < all.GetCount()) focus = all[r.value].id;
				continue;
			}
			if(r.item < 0 || r.value < 0 || r.value >= all.GetCount()) return;
			String id = all[r.value].id;
			if(r.action == SESSION_PIN) {
				String error;
				if(!runtime_->SetPinned(id, !all[r.value].pinned, error)) ShowPopup(ThreadErrorSpec("Pin failed: " + error));
				focus = id;
				continue;
			}
			if(r.action == SESSION_ARCHIVE) {
				String error;
				bool arch = all[r.value].archived;
				if(!(arch ? runtime_->Restore(id, error) : runtime_->Archive(id, error)))
					ShowPopup(ThreadErrorSpec((arch ? "Unarchive failed: " : "Archive failed: ") + error));
				focus = id;
				continue;
			}
			if(r.action == SESSION_DELETE) {
				DeleteThread(id, false);
				continue;
			}
			if(r.action == SESSION_RENAME) {
				PopupResult name = ShowPopup(RenameThreadSpec(all[r.value].name));
				String error;
				if(name.choice >= 0 && TrimBoth(name.input) != all[r.value].name) {
					if(!runtime_->Rename(id, name.input, error)) ShowPopup(ThreadErrorSpec("Rename failed: " + error));
					else if(details_ && selected_id_ == id) header_.SetText(ThreadTitle(TrimBoth(name.input), all[r.value].linked_workspace));
				}
				focus = id;
				continue;
			}
			if(r.action == SESSION_TAG) {
				TagThread(id); // its own popup; the picker comes back with the row re-tagged
				focus = id;
				continue;
			}
			if(details_ && selected_id_ == id) return;
			OpenSession(id); // from the front page or another thread alike; OpenSession leaves the front page
			return;
		}
	}
	// /compact: one summarization request; its answer starts the next context.
	void CompactThread() {
		String error;
		if(IsSessionBusy()) { RejectBusy(BUSY_COMPACT_TEXT); return; }
		if(!runtime_->Compact(selected_id_, error)) { ShowToast("Compact failed: " + error); return; }
		job_kind_.GetAdd(selected_id_) = "compact";
		RefreshConversation();
	}
	// '!' shell mode, Enter: the command runs in the thread's workspace under the approval
	// setting (Security); its result is shown, never sent to the model.
	void RunShellCommand() {
		String command = TrimBoth(composer_.ExpandPastes()), error; // expanded raw: the shell runs what was pasted
		if(command.IsEmpty()) return;
		if(IsSessionBusy()) { RejectBusy(BUSY_RUN_TEXT); return; }
		if(!runtime_->RunShell(selected_id_, command, error)) { ShowToast("Shell failed: " + error); return; }
		Recall().AddPrompt(selected_id_, command, true);
		ArchiveCapture(command); // shell runs are user-authored too; they flush with the thread's next turn end
		ResetHistory();
		job_kind_.GetAdd(selected_id_) = "shell";
		ClearComposer();
		SetShellMode(false);
	}
	// A refused send or command while a turn runs (SI-TEST C6): the draft stays, the input bar
	// says why. The diagnostic bar of the older replays shows the text as it is.
	void RejectBusy(const char *text) {
		if(diagnostics_) { status_.SetText(text); return; }
		busy_note_.Set(text, ClockMs());
		UpdateSelectedStatus();
	}
	// A notice in the top-right corner for 5 s (themes with toasts); else in the input bar.
	void ShowToast(const String& text) {
		if(!ActiveTheme().toasts) { status_.SetText(text); return; }
		Size cs = CellSize(), sz = GetSize();
		int cols = sz.cx / max(1, cs.cx);
		int width = ToUnicode(text, CHARSET_UTF8).GetCount() + 6;
		toast_.text = text;
		toast_.SetRect((cols - 2 - width) * cs.cx, 2 * cs.cy, width * cs.cx, 3 * cs.cy);
		toast_.Show();
		toast_.Refresh();
		toast_until_ = ClockMs() + 5000;
		if(!fake_) { // replays: the fake clock ends it at the next key
			auto guard = alive_;
			static char toast_token; // Ctrl's member offsets assert id < sizeof(Ctrl); a token of our own does not
			UPP::KillTimeCallback(&toast_token);
			UPP::SetTimeCallback(5000, [this, guard] { if(guard->load()) HideToast(); }, &toast_token);
		}
	}
	void HideToast() { if(toast_.IsVisible()) { toast_.Hide(); Refresh(); } }
	void CopySelection() {
		String text = CopiedText(transcript_.GetSelectionW());
		if(text.IsEmpty()) return;
		CopyToClipboard(text);
		ShowToast("Copied to clipboard");
	}
	void CopyLastAnswer() {
		Conversation c;
		if(!runtime_->GetConversation(selected_id_, c)) return;
		String last;
		for(int id : c.GetPath()) {
			const ConversationMessage& m = c.Get(id);
			if(m.role == "assistant" && !m.local && !TrimBoth(m.content).IsEmpty()) last = m.content;
		}
		if(last.IsEmpty()) { ShowToast("Nothing to copy"); return; }
		CopyToClipboard(last);
		ShowToast("Copied to clipboard");
	}
	void UpdateSelectedStatus(const String& suffix = String()) {
		// Cache-first: the per-second tick used to spend a GetInfo (and inside UpdateStatus a
		// whole-conversation RPC) on the UI thread every second while a turn ran. A warm cache
		// answers the tick with zero RPCs; only a cold one probes synchronously (once -- the
		// probe also kicks the async fetcher, so the next ticks hit the cache).
		if(!details_ || !runtime_) return;
		Conversation conv;
		AgentSessionInfo info;
		if(TakeCachedState(selected_id_, conv, info, 2500)) {
			UpdateStatus(info, suffix, &conv);
			return;
		}
		if(fetch_inflight_ || msecs() - last_fetch_start_ms_ < 3000)
			return; // a fetch is covering this tick; skipping it beats parking the UI on an RPC
		if(runtime_->GetInfo(selected_id_, info)) {
			FetchStateAsync(0);
			UpdateStatus(info, suffix);
		}
	}
	void FocusChanged(bool history) {
		UpdateNavigation(history);
		if(diagnostics_) status_.SetText(history ? "What can I help with? | Focus: transcript" : "What can I help with? | Focus: composer");
		else UpdateSelectedStatus();
	}
	String SessionStatus(const AgentSessionInfo& info) const {
		String text = "What can I help with? | SESSION " + info.name + " " + StatusFor(info);
		if(viewport_test_)
			return text + Format(" VIEW %s %d/%d", transcript_.AtBottom() ? "bottom" : "away",
			                     transcript_.ScrollPosition(), transcript_.ScrollMaximum());
		return text + " | What can I help with?";
	}
	void UpdateNavigation(bool history) {
		if(!details_) return;
		// Seppo 2026-12-28: the bar should carry SIGNAL, not constant key hints. Link state and
		// the effective workspace are tonight's worst-failure families made visible (F5 silently
		// wrong Plans root, F14 jammed broker socket). Fake replays stay golden-clean: signals
		// only ride on real runs.
		String signals;
		if(!fake_ && runtime_) {
			AgentSessionInfo info;
			if(runtime_->GetInfo(selected_id_, info)) {
				String ws = ThreadWorkspace(info);
				if(ws.StartsWith("/home/"))
					ws = "~" + ws.Mid(5);
				if(!ws.IsEmpty())
					signals << Format("ws:%s", ws);
			}
			signals << (signals.IsEmpty() ? String() : String(" ")) << Format("broker:%s", runtime_->IsBrokerReady() ? "ok" : "LOST");
		}
		navigation_.Segments(ThreadViewFooterSegments(history, tokens_, signals), "SweAgent");
	}
	bool IsSessionBusy() const {
		AgentSessionInfo info;
		return details_ && runtime_ && runtime_->GetInfo(selected_id_, info) &&
		       (info.status == "running" || info.status == "queued");
	}
	// Event-first busy detection for the periodic timers. MarkSessionActivity stamps every piece of
	// pushed truth (status change, stream delta); while a stamp is fresh the session is treated as
	// active with ZERO runtime calls. Otherwise one paced probe stands in for the per-tick storm,
	// backing off exponentially across misses so a settled idle view costs almost nothing.
	void MarkSessionActivity(const String& id) {
		session_activity_ms_.GetAdd(id) = msecs();
		busy_probe_misses_ = 0;
	}
	bool SessionEventFresh(const String& id) const {
		int i = session_activity_ms_.Find(id);
		if(i < 0)
			return false;
		int age = int(msecs() - session_activity_ms_[i]);
		return age >= 0 && age < 3000;
	}
	bool SessionProbablyBusy() {
		dword now = msecs();
		if(int(now - busy_probe_next_ms_) < 0)
			return false;
		int shift = busy_probe_misses_ > 4 ? 4 : busy_probe_misses_;
		int pace = 2000 << shift;
		if(pace > 30000)
			pace = 30000;
		busy_probe_next_ms_ = now + pace;
		bool busy = IsSessionBusy();
		busy_probe_misses_ = busy ? 0 : busy_probe_misses_ + 1;
		return busy;
	}
	// Event-borne truth for the periodic gates: while the selected thread's turn has been seen
	// running (and no terminal event cleared it), the timers tick unconditionally. A long tool
	// run pushes nothing for minutes; once the 3 s activity stamp expired, only the PACED busy
	// probe kept the gates open, so "Processing(<time>)" froze for seconds and then jumped to
	// the real elapsed time (Seppo 2027-01-02). A missed terminal event self-corrects: the
	// heartbeat fetch refreshes the cached info the bar renders from within seconds.
	bool TurnKnownRunning() const {
		return details_ && !selected_id_.IsEmpty() && saw_running_.Get(selected_id_, false);
	}
	// What leaving an open conversation owes it: the draft, the view position and the access
	// time. The old thread list did this in ShowList(); the two states that remain owe it the
	// same when they take over from a conversation.
	void LeaveConversation() {
		if(!details_ || selected_id_.IsEmpty()) return;
		drafts_.GetAdd(selected_id_) = CaptureSessionDraft(composer_);
		view_positions_.GetAdd(selected_id_) = transcript_.GetEditPos();
		view_follow_.GetAdd(selected_id_, false) = transcript_.AtBottom();
		String error;
		runtime_->MarkAccessed(selected_id_, error); // leaving counts as an access, as in noctium
	}
	void ShowFront() {
		// The session-less conversation: the logo panel above the composer, everything that
		// belongs to a thread hidden. Ctrl-D sends -- StartThreadFromMessage creates the
		// thread named after the prompt. Esc stays here: the thread list is the sessions
		// picker now, opened from the palette, 'l' or the ctrl+x l chord.
		LeaveConversation();
		front_ = true; details_ = false;
		header_.Hide(); status_.Hide();
		transcript_.Hide(); history_scroll_.Hide();
		HideSlash(); HideToast();
		busy_note_.Clear(); shell_mode_ = false; message_.Clear();
		if(ActiveTheme().front_page) front_panel_.Show();
		composer_.Show();
		if(ActiveTheme().composer_panel) composer_frame_.Show();
		UpdateFrontFooter();
		composer_.Set(String());
		composer_.GhostHint(ActiveTheme().composer_panel ? ComposerIdleHint() : String());
		RefreshFrontModeLine();
		composer_.SetFocus();
		Layout(); // the front page centres the composer; the rects wait for no resize
	}
public:
	// A prompt sent from the front page: create the thread named after it, open it and send the
	// text like a typed Ctrl-D would (Send keeps its own checks, so a missing key still pops up).
	void StartThreadFromMessage(const String& text) {
		String id, error;
		bool created = runtime_->Create(FrontPageThreadName(text), config_, id, error);
		if(!created) {
			EnsureBrokerDaemon();   // recover from a daemon that died since attach, then retry once
			created = runtime_->Create(FrontPageThreadName(text), config_, id, error);
		}
		if(!created) {
			message_ = CreateError(error); UpdateFrontFooter(); // the front page keeps the error in its footer
			return;
		}
		OpenSession(id); // leaves the front page
		composer_.Set(text);
		Send();
	}
private:
	// The ctrl+x N quick switch: the thread of slot N (its number in the picker's gutter).
	void QuickSwitchSlot(int slot) {
		String id = PinnedSlotId(runtime_->List(), slot + 1);
		if(id.IsEmpty()) {
			ShowToast("No pinned thread in slot " + AsString(slot + 1));
			return;
		}
		OpenSession(id);
	}
	// The ctrl+x m model switch, as kilo's (151718.272): the chooser lists the current vendor's
	// models with its name muted, marks and preselects the current thread's model (●), and groups
	// the frequently chosen ones under "Recent". Chosen, it applies to this thread from its next
	// request and becomes the stored default too -- idle threads still following the old model
	// pick it up through ApplyConfigToSessions, as 'c' does. Outside a thread it only moves the
	// stored default.
	void SwitchModel() {
		if(fake_) return; // fake-provider replays keep their fake endpoint and model
		AgentConfig before;
		String error;
		AuthStore::LoadSettings(before, error);
		AgentSessionInfo info;
		bool have = details_ && selected_id_ != "" && runtime_->GetInfo(selected_id_, info);
		int v = FindStartVendor(have ? info.provider_endpoint : config_.provider_endpoint);
		String current = have ? info.model_name : config_.model_name;
		PopupRunner ask = [this](const PopupSpec& spec) { return ShowPopup(spec); };
		String model;
		if(!AskModel(ask, v < 0 ? 0 : v, current, model) || model.IsEmpty() || model == current) {
			if(model == current) UpdateSelectedStatus();
			return;
		}
		before.model_name = current;
		AgentConfig after = before;
		after.model_name = model;
		String serr;
		if(!AuthStore::SaveSettings(after, serr)) {
			ShowToast(String("Saving the model failed: ") + serr);
			return;
		}
		config_.model_name = model;
		ApplyConfigToSessions(*runtime_, before, after);
		if(have && !runtime_->SetModel(info.id, model, error)) {
			ShowToast(String("Model change failed: ") + error);
			return;
		}
		UpdateSelectedStatus(); // the composer's mode line names the model again
	}
	// The readline line cuts live in the shared edit control (ThemeEdit::ReadlineCut), so the
	// front page's prompt cuts exactly like this one does.
	void OpenSession(const String& open_id) {
		AgentSessionInfo info;
		if(!runtime_->GetInfo(open_id, info)) return;
		String error;
		if(info.status == "paused" || info.status == "needs review") {
			if(!runtime_->Resume(info.id, false, error)) { ShowToast(String("Resume failed: ") + error); return; }
		}
		LeaveConversation(); // the conversation we are in, if any, keeps its draft and view position
		runtime_->MarkAccessed(info.id, error);
		runtime_->GetInfo(info.id, info);
		LoadView(info);
		front_ = false; front_panel_.Hide(); // opening a thread leaves the front page behind
		selected_id_ = info.id; details_ = true;
		MarkSessionActivity(info.id); // a freshly opened view must animate/tick even before the first event
		last_opened_ = info.id;
		tokens_.Clear();
		UpdateNavigation(false);
		header_.SetText(ThreadTitle(info.name, ThreadWorkspaceLabel(info)));
		// The tool-call baseline used to fetch the whole conversation here AND again in the
		// initial refresh below -- two blocking full-graph RPCs per thread open, seconds of
		// frozen UI on long threads. One FetchStateSync feeds both (Seppo 2027-01-01).
		header_.Show(); status_.Show(); transcript_.Show(); composer_.Show(); history_scroll_.Show();
		if(ActiveTheme().composer_panel) composer_frame_.Show();
		shell_mode_ = false;
		int draft = drafts_.Find(info.id);
		SessionDraft initial_draft;
		if(draft >= 0)
			initial_draft = drafts_[draft];
		else
			initial_draft.text = diagnostics_ ? (markdown_test_ && GetEnv("SWEAGENT_STYLE_NEGATIVE") == "1" ?
			                     String("Octium:\n```sh\nUSER_SENTINEL\n```") : "Prompt " + info.name) : String();
		if(draft < 0)
			initial_draft.edit_pos.cursor = initial_draft.text.GetCount();
		RestoreSessionDraft(composer_, initial_draft);
		if(FetchStateSync()) { // the ONE whole-conversation RPC of the open: baseline + first paint
			Conversation snapshot;
			{
				std::lock_guard<std::mutex> lock(cache_mutex_);
				snapshot = cached_conv_;
			}
			known_tool_calls_.GetAdd(info.id) = ConversationProgress(snapshot, false).tool_calls;
			AgentSessionInfo cinfo;
			{
				std::lock_guard<std::mutex> lock(cache_mutex_);
				cinfo = cached_info_;
			}
			RenderConversation(snapshot, cinfo, true);
		}
		int saved = view_positions_.Find(info.id);
		int follow = view_follow_.Find(info.id);
		if(saved >= 0 && follow >= 0 && !view_follow_[follow])
			transcript_.RestoreView(view_positions_[saved]);
		// The composer-panel themes keep the focus in the prompt (Seppo, 2026-12-25): the
		// history is not focusable there and scrolls under it (pgup/pgdn, ctrl+end). Noctium
		// keeps its own rule -- the stored preference picks the pane.
		if(ActiveTheme().composer_panel)
			composer_.SetFocus();
		else if(draft >= 0 ? !drafts_[draft].composer_focus : prefs_.default_focus == "history")
			transcript_.SetFocus();
		else
			composer_.SetFocus();
		UpdateNavigation(!ActiveTheme().composer_panel && transcript_.HasFocus());
		UpdateStatus(info);
		Layout(); // the thread view's composer returns from the front page's centred one
		bool tips = !tips_shown_ && !IsHelpDismissed(THREAD_VIEW_HELP);
		// Preferences "Auto-prompt workspace setup when entering a thread": the 'w' flow
		// for a thread without a linked workspace, after the tips (one callback, so the
		// popups follow each other instead of nesting).
		bool workspace = prefs_.auto_workspace_prompt && info.linked_workspace.IsEmpty();
		if(tips || workspace) {
			tips_shown_ |= tips;
			auto guard = alive_;
			String id = info.id;
			PostCallback([this, guard, tips, workspace, id] {
				if(!guard->load() || !details_ || selected_id_ != id) return;
				if(tips) ShowHelpOnce(THREAD_VIEW_HELP, ThreadViewTipsSpec());
				if(workspace && details_ && selected_id_ == id) Workspace();
			});
		}
		// --tty <endpoint> at launch (Seppo, 2026-12-30): attach the serial console the command
		// names to the thread it opens; from then on the catalog remembers it per thread.
		if(!s_cli_tty.IsEmpty()) {
			String tty_error;
			if(runtime_->SetTty(info.id, s_cli_tty, tty_error))
				ShowToast(String("TTY attached: ") + info.tty_endpoint);
			else
				ShowToast(String("--tty failed: ") + tty_error);
		}
	}
	void RenameThread() {
		AgentSessionInfo info;
		if(!runtime_->GetInfo(selected_id_, info)) return;
		PopupResult r = ShowPopup(RenameThreadSpec(info.name));
		String error;
		if(r.choice < 0 || TrimBoth(r.input) == info.name) return;
		if(!runtime_->Rename(info.id, r.input, error)) { ShowPopup(ThreadErrorSpec("Rename failed: " + error)); return; }
		if(runtime_->GetInfo(info.id, info)) header_.SetText(ThreadTitle(info.name, ThreadWorkspaceLabel(info)));
	}
	// '/tag' or the picker's ctrl+t: set or clear the thread's project tag (an empty input clears).
	void TagThread(const String& id) {
		AgentSessionInfo info;
		if(id.IsEmpty() || !runtime_->GetInfo(id, info)) return;
		PopupResult r = ShowPopup(TagThreadSpec(info.name, info.project));
		String error;
		if(r.choice < 0 || TrimBoth(r.input) == info.project) return;
		if(!runtime_->SetProject(info.id, r.input, error)) { ShowPopup(ThreadErrorSpec("Tag failed: " + error)); return; }
		if(details_ && selected_id_ == info.id)
			ShowToast(TrimBoth(r.input).IsEmpty() ? String("Tag cleared") : String("Tagged ") + TrimBoth(r.input));
	}
	// ctrl+p -> "TTY attach" or /tty [endpoint] (Seppo, 2026-12-30): bridge a serial console
	// into the thread as its "tty" tool; an empty input detaches. After attaching, the reminder
	// popup carries the socat/screen command for reaching the same tty by hand.
	void TtyAttach(const String& arg) {
		AgentSessionInfo info;
		if(selected_id_.IsEmpty() || !runtime_->GetInfo(selected_id_, info)) {
			ShowToast(String("Open a thread first"));
			return;
		}
		String error;
		if(!arg.IsEmpty()) {
			if(!runtime_->SetTty(info.id, arg, error)) {
				ShowPopup(ThreadErrorSpec("TTY attach failed: " + error));
				return;
			}
		}
		else {
			PopupResult r = ShowPopup(TtyAttachSpec(info.name, info.tty_endpoint));
			if(r.choice < 0 || TrimBoth(r.input) == info.tty_endpoint)
				return; // ESC or unchanged
			if(!runtime_->SetTty(info.id, r.input, error)) {
				ShowPopup(ThreadErrorSpec("TTY attach failed: " + error));
				return;
			}
		}
		runtime_->GetInfo(info.id, info);
		if(info.tty_endpoint.IsEmpty())
			ShowToast(String("TTY cleared from ") + info.name);
		else {
			ShowPopup(TtyReminderSpec(info.tty_endpoint));
			ShowToast(String("TTY attached: ") + info.tty_endpoint);
		}
		UpdateSelectedStatus();
	}
	bool LinkWorkspace(const String& id, const String& folder) {
		String error;
		if(runtime_->LinkWorkspace(id, folder, error)) return true;
		ShowPopup(ThreadErrorSpec("Workspace setup failed: " + error));
		return false;
	}
	// 'w': link the thread to a git repository (the folder itself; no clone, no sandbox).
	void Workspace() {
		AgentSessionInfo info;
		if(!runtime_->GetInfo(selected_id_, info)) return;
		String id = info.id;
		if(!info.linked_workspace.IsEmpty()) {
			if(ShowPopup(WorkspaceLinkedSpec(info.linked_workspace)).choice == 1) LinkWorkspace(id, String());
		}
		else {
			if(!IsHelpDismissed(WORKSPACE_INTRO_HELP)) {
				PopupResult intro = ShowPopup(WorkspaceIntroSpec());
				if(intro.choice < 0) return;
				if(intro.choice == 1) DismissHelp(WORKSPACE_INTRO_HELP);
			}
			String cwd = GetCurrentDirectory(), repo = FindGitRoot(cwd);
			int choice = ShowPopup(WorkspaceChooserSpec(repo, cwd)).choice;
			bool choose = repo.IsEmpty() ? choice == 0 : choice == 1;
			if(!repo.IsEmpty() && choice == 0) LinkWorkspace(id, repo);
			else if(choose) {
				PopupResult path = ShowPopup(WorkspacePathSpec());
				String folder = TrimBoth(path.input);
				if(path.choice >= 0 && !folder.IsEmpty()) {
					String root = FindGitRoot(NormalizePath(ExpandHomePath(folder)));
					if(root.IsEmpty() || !DirectoryExists(NormalizePath(ExpandHomePath(folder))))
						ShowPopup(ThreadErrorSpec("Workspace setup failed: not a git repository: " + folder));
					else LinkWorkspace(id, root);
				}
			}
		}
		if(runtime_->GetInfo(id, info) && details_ && selected_id_ == id)
			header_.SetText(ThreadTitle(info.name, ThreadWorkspaceLabel(info)));
	}
	// The detached daemon can die mid-session (crash, OOM kill, manual cleanup); without a
	// respawn here every later Create/Send dead-ends with "agent message broker is not
	// running" until relaunch (105 report, 2026-12-30). Remote verbs are stateless per
	// request, so once the fresh daemon bound the same catalog path they work again.
	String broker_spawn_catalog_;
	void EnsureBrokerDaemon() {
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
		if(fake_ || s_embedded_forced || !runtime_ || !runtime_->IsRemote()) return;
		if(AgentSessionRuntime::ProbeDaemon() > 0) return;
		SpawnSweAgentBrokerDaemon(broker_spawn_catalog_);
		for(int i = 0; i < 24 && AgentSessionRuntime::ProbeDaemon() <= 0; i++)
			Sleep(250);
#endif
	}
	// A waiting questionnaire swallows the draft as its answer (Seppo 2026-12-30): the
	// session reads "running" while it parks on the question, so EVERY send entry must
	// consult this before any busy gate -- CMD_SEND rejected on IsSessionBusy() first and
	// the Enter never reached Send(), stranding the deferred answer as "draft preserved"
	// forever (live find on 105, 2026-12-31). An empty Enter pops the questionnaire itself.
	bool QuestionIntercept() {
		if(!details_ || selected_id_.IsEmpty())
			return false;
		AgentQuestion question;
		if(!runtime_->GetPendingQuestion(selected_id_, question))
			return false;
		String text = TrimBoth(composer_.ExpandPastes()); // the answer is the payload
		if(text.IsEmpty()) {
			AgentSessionInfo qinfo;
			runtime_->GetInfo(selected_id_, qinfo);
			if(AskQuestionnaire(*runtime_, selected_id_, qinfo.name,
			                    [this](const PopupSpec& spec) { return ShowPopup(spec); }))
				question_deferred_.Clear();
			return true;
		}
		String error;
		if(runtime_->AnswerQuestion(selected_id_, text, error)) {
			question_deferred_.Clear();
			Recall().AddPrompt(selected_id_, text, false);
			composer_.Set(String());
			TextCtrl::EditPos empty_pos;
			composer_.SetEditPos(empty_pos);
			status_.SetText("Question answered -- the agent continues");
			return true;
		}
		// Answering failed (the question ended meanwhile): fall through to the normal send.
		return false;
	}
	void Send() {
		String error;
		if(QuestionIntercept())
			return;
		AgentSessionInfo info;
		String pre_status; // where the session was BEFORE this send decides whether it must be resumed
		if(!selected_id_.IsEmpty() && runtime_->GetInfo(selected_id_, info)) {
			pre_status = info.status;
			if(info.status == "running" || info.status == "queued") {
				RejectBusy(BUSY_SEND_TEXT);
				return;
			}
		}
		String missing = fake_ || selected_id_.IsEmpty() ? String() : MissingKeyText(info);
		if(!missing.IsEmpty()) { ShowPopup(ThreadErrorSpec(missing)); return; } // the draft stays
		// As in noctium (145706.421), the popup shows before the message is sent: the text is
		// still in the input pane, the history has not got it yet and the input bar is idle.
		if(!started_shown_ && !IsHelpDismissed(THREAD_STARTED_HELP)) {
			started_shown_ = true;
			ShowHelpOnce(THREAD_STARTED_HELP, ThreadStartedSpec());
		}
		String text = composer_.ExpandPastes(); // every live "[Pasted Content N chars]" token becomes its raw blob here
		bool sent = !selected_id_.IsEmpty() && runtime_->Send(selected_id_, text, error);
		if(!sent) {
			EnsureBrokerDaemon();   // a broker that died since attach gets a fresh daemon…
			sent = !selected_id_.IsEmpty() && runtime_->Send(selected_id_, text, error);
		}
		if(!sent) { status_.SetText("Send failed: " + error); return; }
		// Sending into a stopped session means "resume me and steer", not "quietly queue"
		// (F6 interrupt then type: without this the paused worker never wakes and the steer
		// silently never runs). User-authored pendings approve themselves after recovery; a
		// still-held external feeder message keeps the gate closed and the reason lands in
		// the status bar instead of failing silently.
		if(pre_status == "paused" || pre_status == "needs review" || pre_status == "stopping") {
			AgentSessionInfo post;
			bool all_user = true;
			String rerr;
			if(runtime_->GetInfo(selected_id_, post)) {
				for(const AgentPendingMessage& m : post.pending_messages)
					all_user &= m.sender == "user";
			}
			if(!runtime_->Resume(selected_id_, all_user, rerr))
				status_.SetText("Steer queued but resume failed: " + rerr);
		}
		Recall().AddPrompt(selected_id_, text, false);
		ArchiveCapture(text); // MyAgentInputs: queued now, written at this turn's end
		ResetHistory();
		composer_.Set(String());
		composer_.ClearPastes(); // sent as raw text; the input starts over without its tokens
		TextCtrl::EditPos empty;
		composer_.SetEditPos(empty);
	}
	void OnChanged(const String& id) {
		AgentSessionInfo info;
		if(!runtime_ || !runtime_->GetInfo(id, info)) return;
		auto guard = alive_;
		PostCallback([this, guard, info] {
			if(!guard->load()) return;
			MarkSessionActivity(info.id);
			if(info.status == "running") {
				if(!saw_running_.Get(info.id, false)) {
					turn_clock_.GetAdd(info.id) = ClockMs();
					turn_start_.GetAdd(info.id) = Now();
					int a = answer_start_.Find(info.id);
					if(a >= 0) answer_start_.Remove(a);
				}
				saw_running_.GetAdd(info.id, false) = true; completed_.GetAdd(info.id, false) = false;
			}
			else if(info.status == "ready" && saw_running_.GetAdd(info.id, false)) {
				ArmTurnEnd(info.id, false);
				completed_.GetAdd(info.id, false) = true; saw_running_.GetAdd(info.id, false) = false;
			}
			else if(info.status == "error" || info.status == "paused") {
				if(saw_running_.Get(info.id, false)) ArmTurnEnd(info.id, info.status == "paused");
				saw_running_.GetAdd(info.id, false) = false; completed_.GetAdd(info.id, false) = false;
			}
			if(info.status == "ready" || info.status == "error" || info.status == "paused") {
				EndJob(info.id);
				// The terminal event must not read as fresh activity afterwards: MarkSessionActivity
				// above stamped it, and a fresh stamp keeps both periodic timers drawing for 3 s --
				// the animation re-showed the scanner right after the clear below and froze the
				// last frame for good once freshness ran out (Seppo 2026-12-30, second report).
				int ai = session_activity_ms_.Find(info.id);
				if(ai >= 0) session_activity_ms_.Remove(ai);
				// A terminal state ends the working animation for good: without this the last
				// raw frame freezes in the status bar forever (Seppo 2026-12-30: the scanner
				// stayed up after the process finished or was interrupted with F6). Cleared for
				// every session, not just the selected one, so switching threads cannot leave a
				// stale frame behind either.
				if(scanner_ticks_) {
					scanner_ticks_ = 0;
					status_.Scanner(-1);
				}
			}
			if(details_ && selected_id_ == info.id) {
				UpdateStatus(info);   // progress/hint ride the warm cache, not a fresh RPC
				FetchStateAsync(0);   // the change just landed: fetch+render promptly
				header_.SetText(ThreadTitle(info.name, ThreadWorkspaceLabel(info)));
			}
			// The approval/question scan lists every session over RPC; on a changed-event storm
			// that ran per event on the UI thread. Paced: an approval still surfaces within
			// three-quarters of a second, and the daemon's own waiting-call events retrigger it.
			if(msecs() >= approval_check_next_ms_) {
				approval_check_next_ms_ = msecs() + 750;
				CheckApprovals();
				CheckQuestions();
			}
		});
	}
	// The duration of the turn that just ended (by its user message), or that it was stopped.
	void EndJob(const String& sid) {
		int i = job_kind_.Find(sid);
		if(i < 0) return;
		bool compact = job_kind_[i] == "compact";
		job_kind_.Remove(i);
		if(compact && details_ && selected_id_ == sid) {
			AgentSessionInfo info;
			if(runtime_->GetInfo(sid, info) && info.status == "error")
				ShowToast("Compaction failed: " + ReadableTurnError(info.last_error));
		}
	}
	// The turn-end bookkeeping needs the finished graph; fetching it synchronously froze the
	// UI for about a second at EVERY turn end on long threads (same family as the pre-
	// "Processing" hang, Seppo 2027-01-01). The selected thread's bookkeeping rides the async
	// fetch the change event already kicks (drained in its callback with the fresh snapshot);
	// a background thread's fetch runs on a worker and posts the result back.
	bool pending_turn_end_ = false;
	String pending_turn_end_id_;
	bool pending_turn_end_interrupted_ = false;
	void ArmTurnEnd(const String& sid, bool interrupted) {
		if(details_ && selected_id_ == sid) {
			pending_turn_end_ = true;
			pending_turn_end_id_ = sid;
			pending_turn_end_interrupted_ = interrupted;
			return;
		}
		auto guard = alive_;
		AgentSessionRuntime *rt = runtime_.get();
		std::thread([this, guard, rt, sid, interrupted] {
			Conversation c;
			bool ok = rt && rt->GetConversation(sid, c);
			UPP::PostCallback([this, guard, sid, interrupted, c, ok] {
				if(guard->load() && ok)
					RecordTurnEndWith(sid, interrupted, c);
			});
		}).detach();
	}
	void RecordTurnEndWith(const String& sid, bool interrupted, const Conversation& c) {
		int job = job_kind_.Find(sid);
		if(job >= 0) {
			// A compaction's duration goes with its summary; a shell command has none.
			int clock = turn_clock_.Find(sid);
			if(job_kind_[job] == "compact" && clock >= 0 && c.context_start >= 0) {
				int64 ms = ClockMs() - turn_clock_[clock];
				turn_ms_.GetAdd(sid + ":c" + AsString(c.context_start)) = ms;
				SaveView(sid, "turn:c" + AsString(c.context_start), AsString(ms));
			}
			return;
		}
		int user = -1;
		for(int id : c.GetPath())
			if(c.Get(id).role == "user") user = id;
		if(user < 0) return;
		String key = TurnKey(sid, user);
		int i = turn_clock_.Find(sid);
		if(i >= 0) {
			int64 ms = ClockMs() - turn_clock_[i];
			turn_ms_.GetAdd(key) = ms;
			SaveView(sid, "turn:" + AsString(user), AsString(ms));
		}
		if(interrupted) {
			interrupted_.FindAdd(key);
			SaveView(sid, "interrupted:" + AsString(user), "1");
		}
		// The turn's MyAgentInputs entries land here for the themes without a reply ghost
		// (the kilo view already flushed at the ghost transition; keys dedup). The answered-peek
		// offer rides every real turn end too.
		ArchiveFlush(sid, c);
		OfferPeekPromotion(sid);
	}
	// ---- Peek notes + MyAgentInputs backup (Seppo, 2027-01-01) ----
	// Every operator send is queued for ~/Documents/MyAgentInputs; feeders never pass the
	// composer, so they stay out by construction. '!' shell commands ride along as user text.
	void ArchiveCapture(const String& text) {
		InputEntry e;
		e.session_id = selected_id_;
		AgentSessionInfo info;
		if(runtime_ && runtime_->GetInfo(selected_id_, info)) {
			e.session_name = info.name;
			e.workspace = info.workspace_dir;
		}
		e.text = text;
		archive_.Capture(e);
	}
	// The deterministic digest of one finished turn: what the conversation itself recorded after
	// its last input -- tool names, error count, finish reason, usage sum and the turn duration.
	InputDigest TurnDigestAfter(const String& sid, const Conversation& c, int anchor_id) {
		InputDigest d;
		bool past_anchor = false;
		int64 pin = 0, pout = 0;
		for(int id : c.GetPath()) {
			const ConversationMessage& m = c.Get(id);
			if(m.id == anchor_id) { past_anchor = true; continue; }
			if(!past_anchor) continue;
			for(const ToolCall& tc : m.tool_calls)
				d.tools.Add(tc.name);
			if(m.role == "assistant") {
				if(!m.error.IsEmpty())
					d.errors++;
				if(!m.finish.IsEmpty())
					d.finish = m.finish;
				pin += m.usage.prompt_tokens;
				pout += m.usage.completion_tokens;
			}
		}
		d.tokens_in = pin;
		d.tokens_out = pout;
		int i = turn_ms_.Find(TurnKey(sid, anchor_id));
		if(i >= 0)
			d.duration_ms = turn_ms_[i];
		return d;
	}
	// Writes this thread's pending prompts under the newest answer's key. Idempotent through
	// the persisted keys; failures toast once per turn and keep the entries for the next try.
	void ArchiveFlush(const String& sid, const Conversation& snapshot) {
		if(archive_.PendingCount() == 0)
			return;
		int anchor = -1; // the turn's newest operator input: the last prompt or local command
		const Vector<int>& path = snapshot.GetPath();
		for(int i = path.GetCount() - 1; i >= 0; i--) {
			const ConversationMessage& m = snapshot.Get(path[i]);
			if(m.role == "user" || m.local) { anchor = m.id; break; }
		}
		if(anchor < 0)
			return;
		String error;
		if(archive_.FlushThread(sid, anchor, TurnDigestAfter(sid, snapshot, anchor), error))
			return;
		String mark = sid + ":" + AsString(anchor);
		if(archive_toasted_.Find(mark) < 0) {
			archive_toasted_.Add(mark, error);
			ShowToast("Input archive failed: " + error);
		}
	}
	void ShowPeeks() {
		HideSlash();
		PeekStore store(PeekStore::DefaultPath());
		String error;
		Vector<PeekNote> notes = store.ReadAll(error);
		if(!error.IsEmpty()) { ShowToast("Peek store: " + error); return; }
		if(notes.IsEmpty()) { ShowToast("No peek notes yet -- /peek-new drops one"); return; }
		popup_open_ = true;
		PickerSpec spec;
		spec.id = "peeks";
		spec.title = "Peek notes";
		for(int i = 0; i < notes.GetCount(); i++) {
			PickerItem& it = spec.items.Add(PickerItem(String("[" + notes[i].Status() + "] ") + notes[i].title,
			                                           ""));
			it.keywords = notes[i].body;
			it.value = i;
		}
		PickerResult r = RunPicker(spec);
		popup_open_ = false;
		Ptr<Ctrl> was = GetFocusCtrl();
		if(was && was->IsVisible())
			was->SetFocus();
		if(r.item < 0 || r.value < 0 || r.value >= notes.GetCount())
			return;
		const PeekNote& n = notes[r.value];
		String answer = n.LastAnswer();
		// Full text, no head truncation: the view pages through it (Seppo, 2027-01-01 --
		// a 600-char clip made long steerings unreadable).
		String message = "[" + n.Status() + ", scope " + n.scope + "] " + n.title + "\n\n" + n.body;
		if(!answer.IsEmpty()) {
			String by;
			for(const PeekEvent& ev : n.events)
				if(ev.kind == "answer")
					by = ev.by;
			message += "\n\nAnswer from " + by + ":\n" + answer;
		}
		for(const PeekEvent& ev : n.events)
			if(ev.kind == "promote")
				message += "\n\nPromoted by " + ev.by + " into thread " + ev.text + ".";
		PopupSpec s;
		s.id = "peek-view";
		s.message = message;
		s.rows << "Close";
		s.fill = true;
		s.scroll = true;
		ShowPopup(s);
	}
	// The qwen session import (Seppo 2027-01-02): one-way bring-in. The picked conversation is
	// converted, staged into this workspace's store under qwen's own session uuid and imported
	// into the catalog like any thread -- nothing ever writes back to ~/.qwen.
	static String QwenWhen(int64 t) {
		if(t <= 0) return String();
		time_t tt = (time_t)t;
		struct tm a;
#ifdef PLATFORM_POSIX
		if(!localtime_r(&tt, &a)) return String();
#else
		localtime_s(&a, &tt);
#endif
		auto two = [](int v) { return String(v < 10 ? "0" : "") + AsString(v); };
		return AsString(a.tm_year + 1900) + "-" + two(a.tm_mon + 1) + "-" + two(a.tm_mday) +
		       " " + two(a.tm_hour) + ":" + two(a.tm_min);
	}
	void ShowImportQwen() {
		HideSlash();
		String error;
		Vector<QwenSessionInfo> found = ListQwenSessions(error);
		if(!error.IsEmpty()) { ShowToast("qwen sessions: " + error); return; }
		if(found.IsEmpty()) { ShowToast("No qwen sessions found"); return; }
		popup_open_ = true;
		PickerSpec spec;
		spec.id = "import-qwen";
		spec.title = "Import a qwen session";
		for(int i = 0; i < found.GetCount(); i++) {
			const QwenSessionInfo& s = found[i];
			String detail = s.project + " · " + AsString(s.messages) + " turn" + (s.messages == 1 ? "" : "s");
			String when = QwenWhen(s.updated);
			if(!when.IsEmpty()) detail << " · " << when;
			PickerItem& it = spec.items.Add(PickerItem(s.title.IsEmpty() ? String("(untitled)") : s.title, detail));
			it.keywords = s.cwd;
			it.value = i;
		}
		PickerResult r = RunPicker(spec);
		popup_open_ = false;
		Ptr<Ctrl> was = GetFocusCtrl();
		if(was && was->IsVisible())
			was->SetFocus();
		if(r.item < 0 || r.value < 0 || r.value >= found.GetCount())
			return;
		QwenSessionInfo chosen = found[r.value];
		String conv_error;
		Conversation conv;
		if(!ConvertQwenSession(chosen.path, conv, conv_error)) {
			ShowPopup(ThreadErrorSpec("Import failed: " + conv_error));
			return;
		}
		// Stage first: Import() only takes threads whose file already sits in the store.
		AgentSession staged;
		staged.id = chosen.session_id;
		staged.task = chosen.title;
		staged.created = staged.updated = chosen.updated;
		staged.conversation = conv;
		if(!SessionStore::Save(config_.workspace_dir, staged)) {
			ShowPopup(ThreadErrorSpec("Import failed: cannot stage the conversation"));
			return;
		}
		String name = chosen.title.IsEmpty() ? String("qwen import") : chosen.title;
		String id, imp_error;
		bool done = runtime_->Import(name, chosen.session_id, config_, id, imp_error);
		if(!done) {
			EnsureBrokerDaemon(); // recover from a daemon that died since attach, then retry once
			done = runtime_->Import(name, chosen.session_id, config_, id, imp_error);
		}
		if(!done) {
			ShowPopup(ThreadErrorSpec("Import failed: " + imp_error));
			return;
		}
		OpenSession(id);
	}
	void NewPeek(const String& prefill) {
		PopupSpec s;
		s.id = "peek-new";
		s.message = "New peek -- a speculative steering note. Its first line becomes the title.\n"
		            "A running agent may answer it; at the turn's end you decide whether it\n"
		            "becomes a real thread.";
		s.input = true;
		s.initial = prefill;
		PopupResult r = ShowPopup(s);
		String text = TrimBoth(r.input);
		if(r.choice < 0 || text.IsEmpty())
			return;
		PeekNote n;
		n.author = "operator";
		n.scope = "local";
		int nl = text.Find("\n");
		String title = nl >= 0 ? text.Mid(0, nl) : text;
		if(title.GetCount() > 80)
			title = title.Mid(0, 80);
		n.title = TrimBoth(title);
		n.body = text;
		String error;
		PeekStore store(PeekStore::DefaultPath());
		if(!store.Append(n, error))
			ShowToast("Peek not saved: " + error);
		else
			ShowToast("Peek dropped -- agents see it at their next turn start");
	}
	// At a turn end an answered-but-not-promoted peek is offered: on the SELECTED thread as a
	// popup (the 86d936c routing rule), anywhere else as a one-shot toast. Accepting creates a
	// seeded draft thread and links both ends with the promote event.
	void OfferPeekPromotion(const String& sid) {
		PeekStore store(PeekStore::DefaultPath());
		String error;
		Vector<PeekNote> notes = store.ReadAll(error);
		if(!error.IsEmpty())
			return; // a broken peek store must never block the frontend
		int target = -1;
		for(int i = notes.GetCount() - 1; i >= 0; i--) {
			// A declined offer sticks: the operator's "Not now" (or ESC) is recorded as a
			// dismiss event on the note, so a later turn end never re-asks about it.
			bool dismissed = false;
			for(const PeekEvent& ev : notes[i].events)
				if(ev.kind == "dismiss")
					dismissed = true;
			if(dismissed || notes[i].Status() != "answered")
				continue;
			target = i;
			break;
		}
		if(target < 0)
			return;
		PeekNote& n = notes[target];
		if(!(details_ && selected_id_ == sid)) {
			if(peek_toasted_.Find(n.id) >= 0)
				return;
			peek_toasted_.Add(n.id, 1);
			ShowToast("Peek '" + n.title + "' has an answer -- ctrl+x p to review");
			return;
		}
		// Full text, no clip: the reader pages through it (Seppo 2027-01-01 -- the old
		// 400-char head plus a natural-size box was unreadable and sat off-center).
		String seed = "The operator promoted this peek into the conversation.\n\n"
		            "Steering:\n" + n.body;
		String answer = n.LastAnswer();
		if(!answer.IsEmpty())
			seed << "\n\nAnswer received while it waited:\n" << answer;
		String message = "Make '" + n.title + "' the next move?\n\n" + seed +
		                 "\n\n\"Continue here\" loads the same text into THIS thread's composer "
		                 "as a reviewable draft; sending it while a turn runs may interrupt "
		                 "the current work.";
		PopupSpec s;
		s.id = "peek-promote";
		s.message = message;
		s.rows << "New thread from it" << "Continue here (may interrupt)" << "Not now";
		s.fill = true;
		s.scroll = true;
		int choice = ShowPopup(s).choice;
		if(choice < 0 || choice == 2) {
			// Remember the refusal on the note itself (append-only revision): the offer
			// must not come back at every following turn end -- Seppo 2027-01-01.
			PeekEvent d;
			d.kind = "dismiss";
			d.by = "operator";
			n.events.Add(d);
			String derr;
			store.Append(n, derr); // a failed write only means it may be re-offered later
			return;
		}
		String id, cerr;
		bool created = false;
		if(choice == 0) {
			created = runtime_->Create(FrontPageThreadName(n.title), config_, id, cerr);
			if(!created) {
				EnsureBrokerDaemon();   // recover from a daemon that died since attach, then retry once
				created = runtime_->Create(FrontPageThreadName(n.title), config_, id, cerr);
			}
			if(!created) {
				status_.SetText("Peek promote failed: " + cerr);
				return;
			}
			OpenSession(id);
			composer_.Set(seed);   // a seeded draft: the operator reviews it before Enter sends
		}
		else {
			// Continue here: same seeded draft, but in the thread already open.
			if(!(details_ && !selected_id_.IsEmpty()))
				return;
			composer_.Set(seed);
			ShowToast("Draft loaded in this thread -- Enter sends it (careful with a running turn)");
		}
		PeekEvent e;
		e.kind = "promote";
		e.by = "operator";
		e.text = created ? id : selected_id_;
		n.events.Add(e);
		String perr;
		if(!store.Append(n, perr))
			status_.SetText("Peek promoted, but the note did not save: " + perr);
	}
	void OnStream(const AgentSessionStreamEvent& event) {
		// Runtime events arrive on worker threads. Capture owned values before posting.
		String session_id = event.session_id, turn_id = event.turn_id;
		int64 sequence = event.sequence;
		AgentSessionStreamKind kind = event.kind;
		String delta = event.text, error = event.error;
		auto guard = alive_;
		PostCallback([this, guard, session_id, turn_id, sequence, kind, delta, error] {
			if(!guard->load() || !runtime_) return;
			MarkSessionActivity(session_id);
			bool reasoning = kind == AgentSessionStreamKind::REASONING_DELTA;
			bool boundary = kind == AgentSessionStreamKind::RESPONSE_START;
			if(kind == AgentSessionStreamKind::TEXT_DELTA || reasoning || boundary) {
				int turn = stream_turns_.Find(session_id);
				if(turn < 0 || stream_turns_[turn] != turn_id) {
					stream_turns_.GetAdd(session_id) = turn_id;
					stream_text_.GetAdd(session_id).Clear();
					stream_reasoning_.GetAdd(session_id).Clear();
					stream_seg_starts_.GetAdd(session_id).Clear();
					stream_seg_starts_.GetAdd(session_id).Add(0);
					reasoning_mark_.GetAdd(session_id) = 0;
					turn_assistants_.GetAdd(session_id) = -1;
					stream_next_sequence_.GetAdd(session_id) = 0;
				}
				int next = stream_next_sequence_.Find(session_id);
				if(next < 0 || stream_next_sequence_[next] != sequence) return;
				stream_next_sequence_.GetAdd(session_id) = sequence + 1;
				if(boundary) {
					// A new provider response began inside this turn (a tool round ended): keep
					// the two responses apart instead of fusing their texts into a run-on line.
					int rmark = stream_reasoning_.Find(session_id);
					if(rmark >= 0 && !stream_reasoning_[rmark].IsEmpty())
						stream_reasoning_[rmark] << "\n\n";
					int xt = stream_text_.Find(session_id);
					if(xt >= 0) {
						if(!stream_text_[xt].IsEmpty())
							stream_text_[xt] << "\n\n";
						stream_seg_starts_.GetAdd(session_id).Add(stream_text_[xt].GetCount());
					}
				}
				else {
					(reasoning ? stream_reasoning_ : stream_text_).GetAdd(session_id) << delta;
				}
				// Only the styled transcript shows streamed reasoning.
				if(reasoning && !ActiveTheme().message_panels) return;
			}
			else {
				int turn = stream_turns_.Find(session_id);
				if(turn >= 0 && stream_turns_[turn] == turn_id) {
					stream_turns_.Remove(turn);
					int text = stream_text_.Find(session_id);
					if(text >= 0) stream_text_.Remove(text);
					int segs = stream_seg_starts_.Find(session_id);
					if(segs >= 0) stream_seg_starts_.Remove(segs);
					int r = stream_reasoning_.Find(session_id);
					if(r >= 0) stream_reasoning_.Remove(r);
					if((r = reasoning_start_.Find(session_id)) >= 0) {
						EndThought(session_id, ClockMs() - reasoning_start_[r]);
						reasoning_start_.Remove(r);
					}
					int next = stream_next_sequence_.Find(session_id);
					if(next >= 0) stream_next_sequence_.Remove(next);
				}
				if(kind == AgentSessionStreamKind::STREAM_ERROR && !error.IsEmpty())
					status_.SetText("Stream error: " + error);
			}
			if(details_ && selected_id_ == session_id) {
				// The delta text already rides stream_text_ above; rendering waits for the
				// coalesced async fetch (~8 fps worst case, trailing run always lands) instead
				// of dragging a conversation RPC + full render through every single delta on
				// the UI thread. Boundaries and errors stay urgent (gap 0). Fake replays keep
				// the old synchronous path for determinism.
				if(fake_) {
					RefreshConversation();
					AgentSessionInfo info;
					if(runtime_->GetInfo(session_id, info))
						UpdateStatus(info, kind == AgentSessionStreamKind::TEXT_DELTA ? " streaming" : "");
				}
				else {
					bool hot = kind == AgentSessionStreamKind::TEXT_DELTA || reasoning;
					FetchStateAsync(hot ? 120 : 0);
				}
			}
		});
	}
public:
	static String RenderSnapshotForTest(const Conversation& conversation) { return FormatTranscript(conversation).text; }
	// The last thread opened in this run (for the exit summary).
	bool LastThread(String& id, String& name) const {
		AgentSessionInfo info;
		if(last_opened_.IsEmpty() || !runtime_ || !runtime_->GetInfo(last_opened_, info)) return false;
		id = info.id; name = info.name;
		return true;
	}
	void Layout() override {
		TopWindow::Layout();
		Size cs = CellSize(), sz = GetSize();
		int row = max(1, cs.cy), label_y = max(row, sz.cy - 7 * row);
		// The Input pane grows with the prompt's lines, up to the theme's cap (Seppo,
		// 2026-12-25). In the conversation the grown rows push the input bar and the composer
		// up, so the history gives them room; the two-row baseline keeps the old geometry.
		const Theme& lt = ActiveTheme();
		int edit_rows = 2;
		if(lt.composer_panel && !front_) {
			edit_rows = Clamp(composer_.GetLineCount(), 2, max(2, lt.composer_max_lines));
			label_y = max(row, label_y - (edit_rows - 2) * row);
		}
		// The menu bar (Seppo, 2026-12-25) takes the row under the title when enabled; the
		// panes below it slide down by that row.
		int mb = menu_bar_.IsVisible() ? row : 0;
		header_.SetRect(0, 0, sz.cx, row);
		menu_bar_.SetRect(0, row, sz.cx, row);
		transcript_.SetRect(0, row + mb, sz.cx, max(row, label_y - row - mb));
		// The front page's panel spans the window behind the centred composer (minus the bottom
		// bar, which it would paint over); in other states it stays out of the way entirely.
		front_panel_.SetRect(0, 0, sz.cx, front_ ? max(row, sz.cy - row) : max(row, label_y - row - mb));
		history_scroll_.SetRect(max(0, sz.cx - cs.cx), row + mb, cs.cx, max(row, label_y - row - mb));
		history_scroll_.Refresh();
		status_.SetRect(0, label_y, sz.cx, row);
		if(ActiveTheme().composer_panel) {
			// The panel (rows below the input bar): a padding row, two text rows from cell 5,
			// the mode line, the bottom edge. On the front page -- an empty conversation --
			// the same box insets one seventh of the width per side and centres itself both
			// ways instead of hanging at the bottom.
			if(front_) {
				// The centred box grows up from its five rows with the prompt's lines, to the
				// front page's own cap.
				int erows = Clamp(composer_.GetLineCount(), 2, max(2, lt.front_composer_max_lines));
				int m = max(2, (sz.cx / max(1, cs.cx) + 3) / 7);
				int fw = max(24 * cs.cx, sz.cx - 2 * m * cs.cx);
				int fh = (erows + 3) * row;
				// Snap the centring to whole cells: a half-cell origin desynchronises the
				// frame's row bookkeeping from the cell grid, and the frame's paper fill
				// then lands on the edit's rows instead of its own (Seppo, 2026-12-25).
				int fx = ((sz.cx - fw) / 2 / max(1, cs.cx)) * cs.cx;
				int fy = max(row, (((sz.cy - fh) / 2) / max(1, row)) * row);
				composer_frame_.SetRect(fx, fy, fw, fh);
				// One row below the padding, exactly like the thread view's edit relative
				// to its frame: the frame paints its text rows starting at row 1, so any
				// other offset leaves an unpainted row above the prompt (Seppo, 2026-12-25).
				composer_.SetRect(composer_frame_.GetRect().left + 5 * cs.cx,
				                  composer_frame_.GetRect().top + row,
				                  max(cs.cx, fw - 8 * cs.cx), erows * row + 2);
			}
			else {
				composer_frame_.SetRect(0, label_y + row, sz.cx, max(row, sz.cy - label_y - 2 * row));
				composer_.SetRect(5 * cs.cx, label_y + 2 * row, max(cs.cx, sz.cx - 8 * cs.cx), edit_rows * row + 2);
			}
			if(slash_.IsVisible()) UpdateSlash();
		}
		else
			composer_.SetRect(0, label_y + row, sz.cx, max(row, sz.cy - label_y - 2 * row));
		navigation_.SetRect(0, max(0, sz.cy - row), sz.cx, row);
		if(runtime_ && details_) {
			// Relayouts used to re-fetch and re-render the whole conversation each time. They
			// also fire per keystroke (the composer grows), so an unconditional cached re-render
			// made typing cost proportional to the thread length (Seppo 2027-01-01: "sluggish
			// to type prompt input"). The transcript only changes its wrapping with its WIDTH:
			// same width means nothing to redraw -- the fetch callbacks own every other render.
			if(fake_) {
				RefreshConversation();
			}
			else if(transcript_.GetSize().cx != layout_render_cx_) {
				Conversation conv;
				AgentSessionInfo info;
				if(TakeCachedState(selected_id_, conv, info))
					RenderConversation(conv, info);
				else
					FetchStateAsync(0);
			}
		}
	}
	SessionWindow(bool fake, const String& work, bool viewport_test = false, bool markdown_test = false,
	              bool thread_view_test = false, bool tools_test = false, bool kilo_test = false,
	              const String& open_id = String(), bool composer_test = false)
		: fake_(fake), viewport_test_(viewport_test), markdown_test_(markdown_test), thread_view_test_(thread_view_test),
		  tools_test_(tools_test), kilo_test_(kilo_test), composer_test_(composer_test), front_(true) {
		diagnostics_ = fake_ && !thread_view_test_ && !tools_test_ && !kilo_test_ && !composer_test_;
		Title("SweAgent sessions"); SetRect(0, 0, 800, 560); Sizeable().Zoomable();
		transcript_.SetReadOnly();
		transcript_.SetFont(Monospace()); composer_.SetFont(Monospace());
		const Theme& theme = ActiveTheme();
		header_.Roles(theme.header_bg, theme.header_text);
		status_.Roles(theme.status_bg, theme.status_text);
		status_.Endcap();
		navigation_.Roles(theme.nav_bg, theme.nav_text);
		navigation_.ShortcutColors(theme.nav_key);
		menu_bar_.Roles(theme.nav_bg, theme.nav_text);
		menu_bar_.ShortcutColors(theme.nav_key);
		transcript_.TerminalDefaultPaper();
		composer_.TerminalDefaultPaper();
		composer_.InkRole(theme.composer_text);
		transcript_.TranscriptStyle();
		transcript_.PaperRole(theme.transcript_bg);
		transcript_.WhenToggle = [this](const String& key) { ToggleBlock(key); };
		if(theme.copy_on_select) {
			transcript_.CopyOnSelect();
			transcript_.WhenSelected = [this] { CopySelection(); };
		}
		if(theme.composer_panel) {
			composer_.PaperRole(theme.composer_bg);
			slash_.WhenPick = [this](int item) { PickSlash(item); };
			slash_.WhenCancel = [this] { HideSlash(); };
			slash_.NoWantFocus();
		}
		transcript_.SetFrame(NullFrame()); composer_.SetFrame(NullFrame());
		transcript_.CellScrollBar(); // under history_scroll_
		// The front panel is the backmost layer: on the front page it spans the window behind
		// the centred composer, so nothing may be added after it over its area.
		Add(front_panel_); front_panel_.Hide();
		Add(transcript_.HSizePosZ(8, 8).VSizePosZ(8, 132));
		Add(composer_.HSizePosZ(8, 8).BottomPosZ(8, 72));
		if(theme.composer_panel) { Add(composer_frame_); composer_frame_.Hide(); }
		Add(status_.HSizePosZ(8, 8).BottomPosZ(108, 24));
		header_.SetText("Thread: SweAgent");
		UpdateNavigation(false);
		Add(header_); Add(navigation_);
		Add(menu_bar_); menu_bar_.Hide(); // the preference decides when it shows (UpdateMenuBar)
		history_scroll_.Attach(transcript_); Add(history_scroll_);
		Add(slash_); slash_.Hide();
		Add(toast_); toast_.Hide();
		String error;
		prefs_ = LoadTuiConfig();
		UpdateMenuBar();
		if(fake_) SetModelCatalogNetwork(false); // replays read only the fake models file
		if(!fake_) AuthStore::LoadSettings(config_, error);
		if(!s_cli_tty.IsEmpty()) config_.tty_endpoint = s_cli_tty; // --tty seeds every new thread
		if(!work.IsEmpty()) config_.workspace_dir = work;
		else if(config_.workspace_dir.IsEmpty() || config_.workspace_dir == ".") config_.workspace_dir = GetCurrentDirectory();
		if(fake_) { config_.model_name = "fake/model"; config_.provider_endpoint = "http://127.0.0.1/fake"; }
		String catalog = fake_ ? ReplayCatalog(work) : String();
		Function<LlmProvider*(const AgentSessionInfo&)> factory;
		if(fake_) factory = [this](const AgentSessionInfo& info) -> LlmProvider* {
			String reply = info.name + " answer";
			if(viewport_test_) {
				reply.Clear();
				for(int i = 0; i < 40; i++) reply << Format("History line %02d\n", i);
			}
			if(markdown_test_) reply = "# Title\n\nA **bold** and [link](https://x.test).\n```sh\necho hello\n```\n";
			if(thread_view_test_) reply = "Hello world! How can I help?";
			if(kilo_test_) reply = KILO_MARKDOWN;
			auto p = std::make_unique<SessionReplayProvider>(reply);
			p->composer = composer_test_;
			p->hold_compact.store(composer_test_);
			p->thread_view = thread_view_test_;
			p->tools = tools_test_;
			p->kilo = kilo_test_;
			p->hold_reasoning.store(kilo_test_);
			if(markdown_test_) { p->markdown_chunks = true; p->hold_second.store(true); }
			// Held until F6 (the thread view's "Thinking" state); the tools replay never holds.
			p->hold.store((!tools_test_ || thread_view_test_ || kilo_test_) && !composer_test_); SessionReplayProvider* raw = p.get();
			providers_.push_back(std::move(p)); fake_by_name_.GetAdd(info.id) = raw; return raw;
		};
		// The live UI runs the configured provider with SweAgent's tools under the approval
		// mode (Security); the older fake replays keep their tool-less sessions.
		AgentSessionToolPolicy tools = !fake_ || tools_test_ || kilo_test_ || composer_test_ ? AgentSessionToolPolicy::APPROVED_TOOLS
		                                                                   : AgentSessionToolPolicy::NO_TOOLS;
		// The kilo replay's shell call runs without asking (approvals off).
		if(kilo_test_) config_.mode = "yolo";
		// Reasoning streams too; only the styled transcript shows it while it arrives.
		// Task 9 D2: live launches ask for attach mode -- the runtime probes the broker path,
		// falls back to embedded hosting when nobody answers, and IsRemote() reports which
		// side won. Replays never attach (their whole point is hermetic in-process sessions).
		bool attach_requested = !fake_ && !s_embedded_forced;
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
		if(attach_requested) {
			// Q1 auto-spawn: nothing alive on the path -> start a detached daemon and give it
			// a moment to bind before the runtime's own probe decides attach-vs-embedded.
			// A live launch leaves `catalog` empty -- the runtime resolves the default
			// itself -- so mirror that resolution here or the daemon spawns without a
			// catalog and binds a socket beside ITS OWN config dir instead (cold-start
			// probe, 2026-12-30: 6.7 s fall-back-to-embedded). Saved for mid-session
			// respawns too (EnsureBrokerDaemon), not just this first probe.
			broker_spawn_catalog_ = catalog.IsEmpty() ? String(ConfigFile("neutral_agent_sessions.json")) : catalog;
			if(AgentSessionRuntime::ProbeDaemon() <= 0) {
				SpawnSweAgentBrokerDaemon(broker_spawn_catalog_);
				for(int i = 0; i < 24 && AgentSessionRuntime::ProbeDaemon() <= 0; i++)
					Sleep(250);
			}
		}
#endif
		runtime_ = std::make_unique<AgentSessionRuntime>(catalog, pick(factory), tools,
		                                                AgentSessionTextStreamPolicy::TEXT_AND_REASONING_DELTAS,
		                                                attach_requested);
		if(fake_) runtime_->SetClock([] { return s_fake_now.load(); });
		if(fake_) SetRecallClock([] { return s_fake_now.load(); }); // stash ages and frecency (Task51)
		runtime_->WhenChanged = [this](const String& id) { if(alive_->load()) OnChanged(id); };
		runtime_->WhenStream = [this](const AgentSessionStreamEvent& event) { if(alive_->load()) OnStream(event); };
		s_session_window = this; Ctrl::InstallKeyHook(SessionKeyHook);
		if(!GetEnv("SWEAGENT_POINTER_LOG").IsEmpty()) Ctrl::InstallMouseHook(SessionPointerHook);
		// The admin control bus starts only when attach won the probe (Seppo, 2027-01-02):
		// one held subscription relays operator CLI commands so a restart no longer needs
		// tmux send-keys into the pane.
		StartAdminListener();
		// Two states remain -- the front page and the conversation -- and every launch opens on
		// the front page; --session <id> posts its thread behind this one. ShowFront goes first
		// so the startup warnings below survive its fresh-page clear of the message.
		ShowFront();
		// A collision now resolves itself at startup (the runtime takes the broker path over from
		// the previous instance); say so in the footer, and name the holder when even that failed.
		// Attach mode prints its own ownership line first: which process holds the sessions.
		if(runtime_->IsRemote())
			message_ = Format("attached to the session broker of PID %d", runtime_->RemotePid());
		else if(!runtime_->IsBrokerReady())
			message_ = "Session broker unavailable; close the other owner" +
			           (runtime_->BrokerTakeover().IsEmpty() ? String() : "; " + runtime_->BrokerTakeover());
		else if(!runtime_->BrokerTakeover().IsEmpty())
			message_ = runtime_->BrokerTakeover();
		else if(attach_requested && !runtime_->AttachNote().IsEmpty())
			message_ = runtime_->AttachNote(); // attach asked for, daemon absent: running embedded
		else if(!error.IsEmpty()) message_ = "Settings warning: " + error;
		if(!message_.IsEmpty()) UpdateFrontFooter();
		// The front page's composer needs the same deferral: ShowFront ran above while the
		// window did not exist yet, so its SetFocus went nowhere and the first typed characters
		// landed as hotkeys ('l' opened the picker, 'c' the config popup).
		{
			auto guard = alive_;
			PostCallback([this, guard] { if(guard->load() && front_ && !popup_open_) { composer_.SetFocus(); FocusChanged(false); } });
		}
		// --session <id>: open that thread directly (the exit summary prints this command).
		if(!open_id.IsEmpty()) {
			AgentSessionInfo info;
			// Opened once the window is open (Run), so the Input or History pane really gets the
			// focus and the footer names it; here, in the constructor, SetFocus has no window yet.
			if(runtime_->GetInfo(open_id, info)) {
				auto guard = alive_;
				PostCallback([this, guard, open_id] { if(guard->load()) OpenSession(open_id); });
			}
			else { message_ = "No thread with session id " + open_id; UpdateFrontFooter(); }
		}
		// The working scanner moves with a UI timer; replays step it with the fake clock.
		if(ActiveTheme().scanner)
			anim_.Set(-120, [this] {
				if(fake_ || popup_open_ || !details_) return;
				if(!(TurnKnownRunning() || SessionEventFresh(selected_id_) || SessionProbablyBusy())) {
					// Belt for the OnChanged stamp drop: if a terminal event is ever missed the
					// gates close with the frame still up -- hide it once instead of freezing it.
					if(scanner_ticks_) {
						scanner_ticks_ = 0;
						status_.Scanner(-1);
					}
					return;
				}
				scanner_ticks_++;
				status_.Scanner(scanner_ticks_);
			});
		// Live times turn over without a key press; in the thread view the busy input bar
		// counts seconds. The front page has nothing to tick.
		tick_.Set(-1000, [this] {
			if(popup_open_) return;
			// Heartbeat: keep the state cache warm even when events go quiet (a long tool run
			// can leave minutes without a single pushed event), so ticks never fall back to
			// synchronous RPCs. Skipped in fake replays -- their clock drives everything.
			if(!fake_ && details_ && msecs() - cache_ms_ > 5000)
				FetchStateAsync(0);
			if(details_ && !diagnostics_ && (TurnKnownRunning() || SessionEventFresh(selected_id_) || SessionProbablyBusy()))
				UpdateSelectedStatus();
			// Re-scan approvals/questions on this same beat: a turn parked in WaitToolApproval
			// emits NO stream events, so the event-driven scan raced ahead of the approval
			// registering and nothing ever re-fired -- the gate popup stayed invisible while
			// the worker waited (Seppo's aria seat, 2027-01-01). The shared stamp keeps the
			// two scan paths from doubling up; the busy gate keeps it near-free when idle.
			if(!fake_ && details_ && (SessionEventFresh(selected_id_) || SessionProbablyBusy()) &&
			   msecs() >= approval_check_next_ms_) {
				approval_check_next_ms_ = msecs() + 750;
				CheckApprovals();
				CheckQuestions();
			}
		});
	}
	bool HandleKey(dword key) {
		if(popup_open_ || (key & K_KEYUP)) return false; // keys of a popup belong to the popup
		// Memory record editing (/memory -> ctrl+e): the composer holds the record text and only
		// the save/cancel chords are ours -- everything else types into the editor, so no send
		// key (enter/f5/ctrl+d) can fire while a record is open.
		if(mem_edit_mode_) {
			if(key == K_CTRL_S) { SaveMemEdit(); return true; }
			if(key == K_ESCAPE) { CancelMemEdit(); return true; }
			return false;
		}
		// Exploration logs (alpha/beta/gamma *-tui-exploration, all flag this first): "?" on an empty
		// composer fired a literal "?" request at the live agent -- tokens burned, junk thread created.
		// The conventional help key opens the command palette instead; a human who truly wants a
		// question mark just has another character in the pane by the time it matters. Works with or
		// without composer focus (the refocus guard below would otherwise swallow it as a letter).
		if(key == '?' && !shell_mode_ && !slash_.IsVisible() && (details_ || front_) &&
		   TrimBoth(String(~composer_)).IsEmpty()) {
			ShowPalette();
			return true;
		}
		if(fake_ && !IsModifierKey(key)) s_fake_now += 60; // the GUI sends Ctrl and Shift as keys of their own
		if(toast_.IsVisible() && ClockMs() >= toast_until_) HideToast();
		// The leader chord (kilo's <leader>, ctrl+x here): ctrl+x arms it, then 1-9 opens the nth
		// pinned thread (the picker's gutter slot numbers), l opens the sessions picker -- the
		// thread list as its popup -- m switches the model and p lists the peek notes; any other
		// follow-up cancels silently.
		if(leader_) {
			leader_ = false;
			if(key >= '1' && key <= '9') QuickSwitchSlot(key - '1');
			else if(key == 'l') ShowSessions();
			else if(key == 'm') SwitchModel();
			else if(key == 'p') ShowPeeks(); // the peek notes (Seppo, 2027-01-01)
			return true;
		}
		if(key == K_CTRL_X) {
			leader_ = true;
			return true;
		}
		// Reopen a deferred questionnaire (Seppo 2026-12-30): Esc parks it until this or the
		// composer answers it; without a waiting question the chord says so instead of nothing.
		if(key == K_CTRL_Q && details_) {
			question_deferred_.Clear();
			// Force: an explicit reopen reaches pendings in ANY thread, not just the displayed one.
			if(!CheckQuestions(true))
				ShowToast("No question is waiting");
			return true;
		}
		// The menu bar's sections while it shows: alt+1..6 opens the nth menu (Seppo, 2026-12-25).
		if(prefs_.menu_bar && key >= (dword)K_ALT_1 && key <= (dword)K_ALT_6) {
			ShowMenu((int)(key - (dword)K_ALT_1));
			return true;
		}
		// Alpha exploration #5 (CRITICAL): printable keys vanished with zero feedback whenever focus
		// had drifted off the composer (post-turn drift was reproducible nightly). Self-healing:
		// refocus and forward the key itself -- wherever focus went, typing lands in the draft.
		// Chords above already consumed their letters; shell mode and popups keep their own flows.
		if((details_ || front_) && !shell_mode_ && !popup_open_ && !composer_.HasFocus() &&
		   key >= ' ' && key < 0x7f) {
			composer_.SetFocus();
			FocusChanged(false);
			composer_.DispatchKey(key);
			return true;
		}
		// The kilo composer (themes with composer_panel): the slash popup, '!' shell mode and
		// "/name args" on Enter take their keys before the command table. The front page has
		// the same composer, so it takes these keys too.
		if((details_ || front_) && ActiveTheme().composer_panel && composer_.HasFocus()) {
			if(slash_.IsVisible()) {
				if(key == K_UP || key == K_DOWN || key == K_ENTER || key == K_ESCAPE || key == K_PAGEUP || key == K_PAGEDOWN)
					return slash_.Key(key, 1);
				if(key == K_TAB) return slash_.Key(K_ENTER, 1);
			}
			if(shell_mode_) {
				if(key == K_ESCAPE) { SetShellMode(false); return true; }
				if(key == K_ENTER || key == K_CTRL_D) { RunShellCommand(); return true; }
				if(key == K_BACKSPACE && String(~composer_).IsEmpty()) { SetShellMode(false); return true; }
			}
			// Double Ctrl-D on an empty front-page input quits (kilo/composer_panel themes override Ctrl-D)
			if(front_ && key == K_CTRL_D && String(~composer_).IsEmpty()) {
				int64 now = ClockMs();
				if(quit_armed_ && now - quit_armed_ < 3000)
					Break();
				else {
					quit_armed_ = now;
					status_.SetText("Press Ctrl-D again to quit");
				}
				return true;
			}
			// The newlines Enter no longer types (exact kilo bindings, Seppo 2026-12-25): Ctrl-J
			// arrives as Ctrl|K_J from the decoder's C0 table -- the TUI backend numbers the
			// letters as enumerators, not ASCII -- and Ctrl-Enter as Ctrl|K_ENTER where the
			// terminal can tell them apart at all.
			if(key == (dword)K_CTRL_J || key == (dword)K_CTRL_ENTER) {
				int pos = composer_.GetCursor();
				composer_.Insert(pos, "\n");
				composer_.SetCursor(pos + 1);
				SyncComposerHeight();
				return true;
			}
			// Whatever ghost is showing -- the theme's invite on an empty thread, the reply
			// suggestion after one (Seppo 2026-12-30) -- Right writes it into the empty edit;
			// Enter then sends what was accepted.
			if(key == K_RIGHT && !shell_mode_ && String(~composer_).IsEmpty()) {
				String hint = composer_.Ghost();
				if(hint.IsEmpty())
					return true; // nothing visible to accept
				composer_.Insert(0, hint);
				composer_.SetCursor(hint.GetCount());
				return true;
			}
			if((key == K_ENTER || key == K_CTRL_D) && RunCommandLine()) return true;
			auto guard = alive_; // after the composer has the key
			PostCallback([this, guard] { if(guard->load()) { UpdateSlash(); SyncComposerHeight(); } });
		}
		// A key on the front page dismisses the footer's error message, as it always did.
		if(!details_ && key != K_F10 && !message_.IsEmpty()) { message_.Clear(); UpdateFrontFooter(); }
		// The readline line cuts in the input edit: U before the cursor, K after it.
		if((key == K_CTRL_U || key == K_CTRL_K) && composer_.HasFocus()) {
			composer_.ReadlineCut(key == K_CTRL_U);
			return true;
		}
		// The command table (Commands.h): every command key of the view.
		int command = FindKeyCommand(key, KeyWhere(), ActiveTheme());
		if(command >= 0 && RunCommand(command, key)) return true;
		if(details_ && key == K_TAB && composer_.HasFocus()) {
			composer_.InsertTab();
			if(markdown_test_ && String(~composer_).Find('\t') >= 0)
				status_.SetText("Composer tab inserted");
			return true;
		}
		if(details_ && fake_ && key == K_F9) {
			AgentSessionInfo info;
			if(runtime_->GetInfo(selected_id_, info)) {
				int i = fake_by_name_.Find(info.id);
				if(i >= 0) {
					fake_by_name_[i]->fail.store(true);
					composer_.Set(String("Trigger fake failure"));
					Send();
				}
			}
			return true;
		}
		if(details_ && kilo_test_ && key == K_F12) { // the rest of the streamed reasoning
			int i = fake_by_name_.Find(selected_id_);
			if(i >= 0) fake_by_name_[i]->hold_reasoning.store(false);
			return true;
		}
		if(details_ && markdown_test_ && key == K_F12) {
			AgentSessionInfo info;
			if(runtime_->GetInfo(selected_id_, info)) {
				int i = fake_by_name_.Find(info.id);
				if(i >= 0) fake_by_name_[i]->hold_second.store(false);
			}
			return true;
		}
		if(details_ && viewport_test_ && key == K_F11) {
			AgentSessionInfo info;
			if(runtime_->GetInfo(selected_id_, info)) {
				int i = fake_by_name_.Find(info.id);
				if(i >= 0) {
					fake_by_name_[i]->hold.store(true);
					composer_.Set(String("Viewport update"));
					Send();
				}
			}
			return true;
		}
		return false;
	}
	~SessionWindow() override {
		// In viewport replay, queue a real update immediately before closing so
		// the post-destruction event-loop drain verifies the lifetime guard.
		if(viewport_test_ && runtime_ && !selected_id_.IsEmpty()) {
			OnChanged(selected_id_);
			PostCallback([] { s_late_callback_runs.fetch_add(1); });
		}
		tick_.Kill();
		anim_.Kill();
		// The control-bus worker goes FIRST: it owns the socket and can post renders that read
		// the UI, so nothing else tears down while it still lives. recv wakes within a second
		// (SO_RCVTIMEO) and the backoff sleeps check admin_stop_ every 50 ms, so the join is
		// bounded even against a daemon that never speaks.
		admin_stop_.store(true);
		if(admin_thread_.joinable())
			admin_thread_.join();
		// The state fetcher joins BEFORE anything is torn down: its worker reads runtime_ and
		// writes the cache, so no destructor step may run under it. Its posted render is
		// lifetime-guarded like every other callback here.
		UPP::KillTimeCallback(&fetch_timer_token_);
		if(fetch_thread_.joinable())
			fetch_thread_.join();
		alive_->store(false); Ctrl::DeinstallKeyHook(SessionKeyHook);
		if(!GetEnv("SWEAGENT_POINTER_LOG").IsEmpty()) Ctrl::DeinstallMouseHook(SessionPointerHook);
		s_session_window = nullptr;
		if(runtime_) runtime_->Shutdown();
	}
};

static bool SessionKeyHook(Ctrl*, dword key, int) {
	return s_session_window && s_session_window->HandleKey(key);
}

static bool SessionPointerHook(Ctrl *ctrl, bool, int event, Point p, int, dword)
{
	String path = GetEnv("SWEAGENT_POINTER_LOG");
	if(!ctrl || path.IsEmpty()) return false;
	const char *name = event == Ctrl::LEFTDOWN ? "down" : event == Ctrl::LEFTUP ? "up" :
	                   event == Ctrl::MOUSEMOVE && GetMouseLeft() ? "motion" : nullptr;
	if(name) {
		Point xy = ctrl->GetScreenRect().TopLeft() + p;
		Size cs = CellSize();
		SaveFile(path, LoadFile(path) + Format("%s %d,%d\n", name, xy.x / cs.cx, xy.y / cs.cy));
	}
	return false;
}

static bool RunViewportFormatTests()
{
	bool stream_reconcile = ReconcileStreamedText("", "hello") == "hello" &&
	                        ReconcileStreamedText("hel", "hello") == "lo" &&
	                        ReconcileStreamedText("hello", "hello").IsEmpty() &&
	                        ReconcileStreamedText("hello world", "hello").IsEmpty();
	// A multi-response turn streams as segments joined with "\n\n"; the remainder must be the
	// suffix of the segment the persisted message matches -- never a run-on across responses.
	Vector<int> seg23;
	seg23.Add(0);
	seg23.Add(7);                          // "first" + "\n\n" + "second half"
	bool segmented_reconcile =
	    ReconcileSegmentedRemainder("", "first\n\nsecond half", seg23) == "first\n\nsecond half" &&
	    ReconcileSegmentedRemainder("first", "first\n\nsecond half", seg23) == "second half" &&
	    ReconcileSegmentedRemainder("second ", "first\n\nsecond half", seg23) == "half" &&
	    ReconcileSegmentedRemainder("second half", "first\n\nsecond half", seg23).IsEmpty() &&
	    ReconcileSegmentedRemainder("nomatch", "first\n\nsecond half", seg23) == "first\n\nsecond half" &&
	    ReconcileSegmentedRemainder("hel", "hello", Vector<int>()) == "lo";
	bool ok = Check(stream_reconcile && segmented_reconcile,
	                "stream text reconciles with empty, partial and authoritative snapshots without duplication, "
	                "and multi-response turns keep their response boundaries");
	Conversation c;
	int root = c.Add(-1, "user", "Show details").id;
	int answer = c.Add(root, "assistant", "Working").id;
	ConversationMessage& msg = c.Get(answer);
	msg.reasoning = "Reasoning preserved";
	msg.finish = "tool_calls";
	msg.usage.prompt_tokens = 7; msg.usage.completion_tokens = 3; msg.usage.total_tokens = 10;
	ToolCall& call = msg.tool_calls.Add();
	call.name = "example"; call.id = "call-42"; call.arguments = "{\"x\":1}";
	int tool = c.AddToolResult(answer, "call-42", "paired observation").id;
	int failed = c.Add(tool, "assistant", "partial reply").id;
	c.Get(failed).error = "provider failed";
	c.Add(root, "assistant", "unselected alternate");
	c.SelectBranch(answer);
	String rendered = SessionWindow::RenderSnapshotForTest(c);
	ok &= Check(rendered.Find("Reasoning preserved") >= 0 &&
	                rendered.Find("Tool call example [call-42]") >= 0 &&
	                rendered.Find("{\"x\":1}") >= 0 &&
	                rendered.Find("Tool result [call-42]: paired observation") >= 0 &&
	                rendered.Find("Error: provider failed") >= 0 &&
	                rendered.Find("Finish: tool_calls") >= 0 &&
	                rendered.Find("Usage:") < 0 && rendered.Find("unselected alternate") < 0,
	                "snapshot rendering preserves branch, reasoning, paired tools and finish (usage is in the footer)");
	int64 in, out;
	ConversationTokens(c, in, out);
	ok &= Check(in == 7 && out == 3 && TokenCounterText(in, out) == "[tokens:{in:7 out:3}]",
	            "the footer token counter sums the branch usage");
	if(ok) Cout() << "VIEWPORT_FORMAT_PASS\n";
	return ok;
}

static bool RunMarkdownGoldenTests()
{
	struct Fixture { const char *name; const char *source; int width; };
	const Fixture cases[] = {
		{"headings", "# Heading\n## Subheading\n", 80},
		{"inline", "A **strong** and *soft* [site](https://x.test) and `x*y`.\n", 80},
		{"lists", "- alpha beta gamma\n+ delta\n1. first\n", 12},
		{"fence", "```cpp\nint x = 1;\n``` \n", 80},
		{"fence-narrow", "```\nabcdefghijkl\n```\n", 10},
		{"partial", "before\n```cpp\nint x = 1;\n", 80},
		{"malformed", "broken [link](https://x and **open\n", 80},
		{"unicode", "A界 e\xCC\x81 日\n", 6},
		{"control", "plain \x1b[31m\n", 80},
		{"stream-open", "Intro\n```sh\necho hello", 80},
		{"stream-closed", "Intro\n```sh\necho hello\n```\n", 80},
		{"plain", "plain text remains unchanged\nsecond line\n", 80},
	};
	String dir = GetEnv("SWEAGENT_MARKDOWN_GOLDENS");
	if(dir.IsEmpty()) dir = AppendFileName(GetCurrentDirectory(), "examples/SweAgentTui/markdown-goldens");
	bool ok = true;
	for(const Fixture& test : cases) {
		String path = AppendFileName(dir, String(test.name) + ".txt");
		String actual = RenderTuiMarkdown(test.source, test.width);
		String expected = LoadFile(path);
		bool match = FileExists(path) && actual == expected && actual == RenderTuiMarkdown(test.source, test.width);
		String description = String("Markdown golden ") + test.name;
		ok &= Check(match, ~description);
		if(!match) Cerr() << "actual " << test.name << ":\n" << actual << "\n";
		int cells = 0;
		for(wchar ch : ToUnicode(actual, CHARSET_UTF8)) {
			if(ch == '\n') { ok &= Check(cells <= test.width, "Markdown line fits cell width"); cells = 0; }
			else cells += max(0, GetCharWidth(ch));
		}
		ok &= Check(cells <= test.width, "Markdown final line fits cell width");
	}
	// Styled presentation (themes whose markdown_literal flag is off): kilo-*.txt goldens
	// with {style:text} markers; the literal goldens above stay as they are.
	const Fixture styled[] = {
		{"kilo-headings", "# Hello, world!\n## Sub *heading*\n", 80},
		{"kilo-inline", "Here's some **bold**, *italic*, and `inline code`; snake_case_name stays.\n", 80},
		{"kilo-lists", "- First item\n- Second item that wraps onto the next line\n  - nested\n1. one\n", 24},
		{"kilo-quote", "> A quoted line for emphasis.\n", 80},
		{"kilo-link", "See [Avaa demo](https://example.com/demo) now.\n", 80},
		{"kilo-table", "| Nimi | Tila | Linkki |\n|---|---|---|\n| Demo | Valmis | [Avaa demo](https://example.com/demo) |\n", 97},
		{"kilo-table-narrow", "| a | bbbbbbbbbb |\n|---|---|\n| 1 | two words |\n", 12},
		{"kilo-diff", "```diff\n--- demo-before\n+++ demo-after\n@@\n title: Demo\n-status: draft\n+status: ready\n```\n", 80},
		{"kilo-fence", "```sh\nls -l\n```\n", 80},
		{"kilo-stream-open", "Intro\n```sh\necho hello", 80},
		{"kilo-malformed", "broken [link](https://x and **open `tick\n", 80},
		{"kilo-unicode", "A\xe7\x95\x8c **\xe6\x97\xa5** e\xcc\x81\n", 6},
		{"kilo-control", "plain \x1b[31m\n", 80},
		{"kilo-rule", "above\n\n---\n", 10},
	};
	for(const Fixture& test : styled) {
		String path = AppendFileName(dir, String(test.name) + ".txt");
		Vector<MdLine> lines = RenderTuiMarkdownStyled(test.source, test.width);
		String actual = DumpMarkdownStyled(lines);
		bool match = FileExists(path) && actual == LoadFile(path) &&
		             actual == DumpMarkdownStyled(RenderTuiMarkdownStyled(test.source, test.width));
		String description = String("Markdown golden ") + test.name;
		ok &= Check(match, ~description);
		if(!match) Cerr() << "actual " << test.name << ":\n" << actual << "\n";
		for(const MdLine& l : lines) {
			int cells = 0;
			for(wchar ch : l.text) cells += max(0, GetCharWidth(ch));
			ok &= Check(cells <= test.width, "styled Markdown line fits cell width");
			int end = 0;
			for(const MdSpan& sp : l.spans) {
				ok &= Check(sp.from >= end && sp.count > 0 && sp.from + sp.count <= l.text.GetCount(), "spans are ordered and inside the line");
				end = sp.from + sp.count;
			}
		}
	}
	// The markup never reaches the screen in the styled form.
	String all = DumpMarkdownStyled(RenderTuiMarkdownStyled(KILO_MARKDOWN, 97));
	ok &= Check(all.Find("**") < 0 && all.Find("```") < 0 && all.Find("# Hello") < 0 && all.Find("|---") < 0,
	            "styled Markdown hides the markup characters");
	if(ok) Cout() << "MARKDOWN_GOLDEN_PASS\n";
	return ok;
}

// --test-composer-modes: the kilo composer's pieces without a terminal: modes and their
// roles, the slash popup's commands, copy cleanup, and through the runtime with the composer
// replay's fake provider: '!' shell commands (not sent, approval gate) and /compact.
static bool RunComposerModeTests()
{
	bool ok = true;
	String theme = ActiveThemeName();
	SelectTheme("kilo");
	const Theme& t = ActiveTheme();
	ok &= Check(t.composer_panel && t.picker_panels && t.toasts && t.copy_on_select && t.backdrop_alpha == 150,
	            "kilo: the composer flags of the role table");
	String m = "code", cycle;
	for(int i = 0; i < 5; i++) { m = NextAgentMode(m); cycle << ModeWord(m) << " "; }
	ok &= Check(cycle == "Ask Debug Orchestrator Plan Code ", "Tab cycles Code, Ask, Debug, Orchestrator, Plan");
	ok &= Check(ModeRole("ask", false).color == Color(255, 221, 0) && ModeRole("debug", false).color == Color(204, 167, 0) &&
	            ModeRole("orchestrator", false).color == Color(55, 148, 255) &&
	            ModeRole("code", false).color == Color(166, 160, 155) && ModeRole("plan", false).color == Color(166, 160, 155) &&
	            ModeRole("plan", true).color == Color(255, 221, 0), "mode colors (152025.649) and the amber shell mode");
	PickerSpec slash = SlashSpec();
	auto names = [&](const String& q) { String out; for(const PickerRow& r : PickerRows(slash, q)) out << slash.items[r.item].label << " "; return out; };
	ok &= Check(names("") == "/compact /copy /config /new /help /rename /workspace /tag /yolo /approvals /tty /memory /tasks /browse /unstash /stashes /menubar /quit /restart /peek-new /peeks /import-qwen /exit ",
	            "the slash popup lists every command");
	ok &= Check(names("com") == "/compact " && names("co") == "/compact /copy /config " && names("hlp") == "/help " &&
	            names("zz").IsEmpty(), "typing after / filters the commands by name");
	ok &= Check(FindSlashCommand("/compact") >= 0 && FindSlashCommand("/help") >= 0 && FindSlashCommand("/nope") < 0 &&
	            GetCommand(FindSlashCommand("/rename")).args && !GetCommand(FindSlashCommand("/compact")).args,
	            "/rename is pre-filled for its argument; the others run");
	Size screen(104, 54);
	PickerState st;
	st.cursor = 0;
	Vector<String> rows = PickerText(slash, st, screen, Rect(0, 47, 104, 54));
	ok &= Check(rows.GetCount() == 10 && rows[0].StartsWith("\xe2\x94\x83 /compact") && rows[6].StartsWith("\xe2\x94\x83 /workspace") &&
	            rows[7].StartsWith("\xe2\x94\x83 /tag") && rows[8].StartsWith("\xe2\x94\x83 /yolo") &&
	            rows[9].StartsWith("\xe2\x94\x83 /approvals"),
	            "the slash popup: ten rows right above the input bar (/approvals after /yolo)");
	ok &= Check(PickerLayout(slash, 7, screen, Rect(0, 47, 104, 54)).box == Rect(2, 40, 102, 47), "slash popup rows 40..46");
	ok &= Check(CopiedText(ToUnicode("     Hello! How can I help?", CHARSET_UTF8)) == "Hello! How can I help?" &&
	            CopiedText(ToUnicode("  \xe2\x94\x83  $ seq 1 12\n  \xe2\x94\x83  1   ", CHARSET_UTF8)) == "$ seq 1 12\n1" &&
	            CopiedText(ToUnicode("lo! How", CHARSET_UTF8)) == "lo! How", "copied text loses the panel bars and indentation");
	ok &= Check(FindSlashCommand("/help") == CMD_PALETTE && CommandPaletteSpec(CW_THREAD, t).title == "Commands",
	            "/help: the command palette (ctrl+p) with every command and its keys");
	// The runtime with the composer replay's provider.
	String workspace = NewTestWorkspace();
	RealizeDirectory(workspace);
	SessionReplayProvider fake("unused");
	fake.composer = true;
	AgentConfig config;
	config.workspace_dir = workspace;
	config.model_name = "fake/model";
	config.provider_endpoint = "http://127.0.0.1/fake";
	config.mode = "yolo";
	String id, error;
	{
		AgentSessionRuntime runtime(AppendFileName(workspace, "catalog.json"), [&](const AgentSessionInfo&) -> LlmProvider* { return &fake; },
		                            AgentSessionToolPolicy::APPROVED_TOOLS, AgentSessionTextStreamPolicy::TEXT_DELTAS);
		auto idle = [&] {
			AgentSessionInfo info;
			for(int64 end = msecs() + 5000; msecs() < end; Sleep(5))
				if(runtime.GetInfo(id, info) && info.status != "running" && info.status != "queued") return info.status == "ready";
			return false;
		};
		auto tokens = [&] { Conversation c; int64 in = 0, out = 0; runtime.GetConversation(id, c); ConversationTokens(c, in, out); return TokenCounterText(in, out); };
		ok &= Check(runtime.Create("composer", config, id, error) && runtime.Send(id, "hello", error) && idle(), "a first turn");
		String before = tokens();
		int requests = fake.composer_requests.load();
		ok &= Check(before == "[tokens:{in:21.40K out:120}]", ~("the turn's counter: " + before));
		ok &= Check(runtime.SetAgentMode(id, "plan", error) && runtime.RunShell(id, "seq 1 12", error) && idle(),
		            "a shell command in Plan mode (approvals off)");
		Conversation c;
		runtime.GetConversation(id, c);
		const ConversationMessage& result = c.Get(c.GetPath().Top());
		ok &= Check(result.role == "tool" && result.local && result.content.StartsWith("1\n2\n") && fake.composer_requests.load() == requests &&
		            tokens() == before, "the shell result is local: not sent, the counter unchanged");
		ok &= Check(runtime.SetApprovalMode(id, "confirm", error) && runtime.RunShell(id, "echo gated", error), "a gated shell command");
		AgentToolApproval approval;
		bool asked = false;
		for(int64 end = msecs() + 5000; msecs() < end && !asked; Sleep(5)) asked = runtime.GetToolApproval(id, approval);
		ok &= Check(asked && approval.tool == "shell" && approval.summary == "echo gated",
		            "with approvals on, the command waits for the approval gate");
		if(asked) runtime.DecideToolApproval(id, approval.request_id, AgentToolDecision::DENY, error);
		ok &= Check(idle(), "a denied command ends the job");
		runtime.GetConversation(id, c);
		ok &= Check(c.Get(c.GetPath().Top()).content.Find("denied") >= 0, "the denial is the shown result");
		ok &= Check(runtime.Compact(id, error) && idle(), "/compact");
		runtime.GetConversation(id, c);
		ok &= Check(c.context_start >= 0 && c.Get(c.context_start).finish == Agent::COMPACTION_FINISH &&
		            c.Get(c.context_start).content.StartsWith("## Summary") && tokens() == "[tokens:{in:2.00K out:0}]",
		            ~("the summary starts the context; the counter drops: " + tokens()));
	}
	DeleteFolderDeep(workspace);
	// The --dry browse channel's listing builder (Seppo, 2026-12-28 night): directories, files,
	// error texts and the file dump all come back as strings -- no popup can appear from them.
	{
		String dry_root = NewTestWorkspace();
		RealizeDirectory(dry_root);
		RealizeDirectory(AppendFileName(dry_root, "zeta-dir"));
		SaveFile(AppendFileName(dry_root, "alpha.txt"), "first");
		String listing = DryBrowseListing(dry_root);
		ok &= Check(listing.StartsWith("browse (dry) ") && listing.Find("\n1 directories, 1 files") >= 0 &&
		            listing.Find("\nzeta-dir/") >= 0 && listing.Find("\nalpha.txt") >= 0,
		            ~("the dry listing names both entries: " + listing));
		String missing = DryBrowseListing(AppendFileName(dry_root, "no-such-thing"));
		ok &= Check(missing.StartsWith("browse --dry: not a folder or readable file:"),
		            "a missing path answers with text, never a popup");
		ok &= Check(DryBrowseListing(String()).Find("nothing to browse from") >= 0,
		            "an empty argument explains itself in text");
		String doc = AppendFileName(dry_root, "doc.md");
		SaveFile(doc, "# Title\nline two\nline three\n");
		String dump = DryBrowseListing(doc);
		ok &= Check(dump.Find("# Title") >= 0 && dump.Find("line three") >= 0 && dump.Find("-- 3 lines") >= 0,
		            ~("the file dump shows its lines and count: " + dump));
	}
	SelectTheme(theme);
	if(ok) Cout() << "COMPOSER_MODES_TEST_PASS\n";
	return ok;
}

static int FindArgument(const Vector<String>& arguments, const String& wanted)
{
	for(int i = 0; i < arguments.GetCount(); i++)
		if(arguments[i] == wanted)
			return i;
	return -1;
}

GUI_APP_MAIN
{
	const Vector<String>& arguments = CommandLine();
	// Idle-CPU (g5 measurement 2026-12-30): U++'s TUI layer writes a full-screen snapshot to disk
	// every second by default -- measurable CPU plus the Dec-24 tuidump disk-fill hazard class.
	// SweAgentTui opts out unless asked: --tui-dump / --tui-dump-interval on the command line or
	// UPP_TUI_DUMP=1 in the environment still turn it on (the core's own arg scan re-enables after).
	if(GetEnv("UPP_TUI_DUMP").IsEmpty()) {
		bool explicit_dump = false;
		for(int i = 0; i < arguments.GetCount(); i++)
			if(arguments[i] == "--tui-dump" || arguments[i].StartsWith("--tui-dump-"))
				explicit_dump = true;
		if(!explicit_dump)
			SetEnv("UPP_TUI_DUMP", "0");
	}
	// Pin the MakeValue cache (units: KB) instead of letting Core re-derive its budget from
	// GetSystemMemoryStatus on every shrink pass. On tykki-bsd's FreeBSD the vm.vmtotal sysctls
	// return nonsense (a terabyte-scale "available"), the derived int budget collapses, and the
	// idle front-page seat burned ~27% CPU in __sysctlbyname alone (truss + gdb, 2027-01-02:
	// AdjustValueCache -> GetSystemMemoryStatus on the event-loop tick). Linux/macOS take cheap
	// sysconf paths, so this is invisible here but was the whole zone-worker CPU storm.
	SetupValueCache(64 * 1024, 200000);
	// --embedded / SWEAGENT_NO_DAEMON=1: force the pre-daemon in-process behavior (task 9 D2).
	if(FindArgument(arguments, "--embedded") >= 0 || !GetEnv("SWEAGENT_NO_DAEMON").IsEmpty())
		s_embedded_forced = true;
	int theme_arg = FindArgument(arguments, "--theme");
	if(theme_arg >= 0) {
		String name = theme_arg + 1 < arguments.GetCount() ? arguments[theme_arg + 1] : String();
		if(!SelectTheme(name)) {
			Cerr() << "SweAgentTui: " << (name.IsEmpty() ? String("--theme requires a name")
			                                            : "unknown theme '" + name + "'")
			       << "; available themes: "
			       << Join(ThemeNames(), ", ") << "\n";
			SetExitCode(2);
			return;
		}
	}
	int dump_theme = FindArgument(arguments, "--dump-theme");
	if(dump_theme >= 0) {
		// The role table of one theme as JSON, so replays read the expected colors from it.
		String json = ThemeJson(dump_theme + 1 < arguments.GetCount() ? arguments[dump_theme + 1] : String());
		if(json.IsEmpty()) {
			Cerr() << "SweAgentTui: --dump-theme needs one of: " << Join(ThemeNames(), ", ") << "\n";
			SetExitCode(2);
			return;
		}
		Cout() << json << "\n";
		return;
	}
	if(FindArgument(arguments, "--test-composer-modes") >= 0) {
		SetExitCode(RunComposerModeTests() ? 0 : 1);
		return;
	}
	if(FindArgument(arguments, "--test-commands") >= 0) {
		SetExitCode(RunCommandTests() ? 0 : 1);
		return;
	}
	if(FindArgument(arguments, "--test-recall") >= 0) {
		SetExitCode(RunRecallTests() ? 0 : 1);
		return;
	}
	if(FindArgument(arguments, "--test-session-actions") >= 0) {
		SetExitCode(RunSessionActionTests() ? 0 : 1);
		return;
	}
	if(FindArgument(arguments, "--test-picker") >= 0) {
		SetExitCode(RunPickerTests() ? 0 : 1);
		return;
	}
	if(FindArgument(arguments, "--test-front-page") >= 0) {
		SetExitCode(RunFrontPageTests() ? 0 : 1);
		return;
	}
	if(FindArgument(arguments, "--test-markdown") >= 0) {
		SetExitCode(RunMarkdownGoldenTests() ? 0 : 1);
		return;
	}
	if(FindArgument(arguments, "--test-viewport") >= 0) {
		SetExitCode(RunViewportFormatTests() ? 0 : 1);
		return;
	}
	if(FindArgument(arguments, "--test-sessions") >= 0) {
		bool ok = RunThreadListTests();
		ok &= RunFakeSessionTests();
		ok &= RunViewStateTests();
		ok &= RunSteerRecoveryTests();
		if(ok) Cout() << "SESSION_TEST_PASS\n";
		SetExitCode(ok ? 0 : 1);
		return;
	}
	if(FindArgument(arguments, "--test") >= 0) {
		SetExitCode(RunFakeAgentTests() ? 0 : 1);
		return;
	}
	if(FindArgument(arguments, "--test-thread-view") >= 0) {
		SetExitCode(RunThreadViewTests() ? 0 : 1);
		return;
	}
	if(FindArgument(arguments, "--test-start-flow") >= 0) {
		SetExitCode(RunStartFlowTests() ? 0 : 1);
		return;
	}
	if(FindArgument(arguments, "--test-config") >= 0) {
		SetExitCode(RunConfigTests() ? 0 : 1);
		return;
	}
	if(FindArgument(arguments, "--test-tools") >= 0) {
		SetExitCode(RunToolTests() ? 0 : 1);
		return;
	}
	if(FindArgument(arguments, "--test-input-archive") >= 0) {
		SetExitCode(RunInputArchiveTests() ? 0 : 1);
		return;
	}
	if(FindArgument(arguments, "--test-blocks") >= 0) {
		bool ok = RunBlockTests();
		ok &= RunExitSummaryTests();
		if(ok) Cout() << "EXIT_SUMMARY_TEST_PASS\n";
		SetExitCode(ok ? 0 : 1);
		return;
	}
	// --session <id>: open that thread directly after the start flow.
	int session_arg = FindArgument(arguments, "--session");
	String open_id = session_arg >= 0 && session_arg + 1 < arguments.GetCount() ? arguments[session_arg + 1] : String();
	if(session_arg >= 0 && open_id.IsEmpty()) {
		Cerr() << "SweAgentTui: --session requires a session id\n";
		SetExitCode(2);
		return;
	}
	// --tty <endpoint> (Seppo, 2026-12-30): a serial console -- unix socket or /dev/tty* device --
	// attached to new threads and to the thread --session opens. The catalog remembers it per
	// thread afterwards; ctrl+p -> "TTY attach" changes or clears it while running.
	int tty_arg = FindArgument(arguments, "--tty");
	String cli_tty = tty_arg >= 0 && tty_arg + 1 < arguments.GetCount() ? arguments[tty_arg + 1] : String();
	if(tty_arg >= 0 && cli_tty.IsEmpty()) {
		Cerr() << "SweAgentTui: --tty requires an endpoint path\n";
		SetExitCode(2);
		return;
	}
	if(!cli_tty.IsEmpty())
		s_cli_tty = String(NormalizePath(ExpandHomePath(cli_tty)));
	bool viewport_replay = FindArgument(arguments, "--viewport-replay") >= 0;
	bool markdown_replay = FindArgument(arguments, "--markdown-replay") >= 0;
	// --thread-view-replay: the fake-provider thread list and noctium's thread view.
	// --noctium-flow-replay: the whole noctium flow in one run: the start flow, then the
	// thread view's fake provider (held until F6) with a real `ls` under the approval gate.
	bool noctium_flow_replay = FindArgument(arguments, "--noctium-flow-replay") >= 0;
	bool thread_view_replay = FindArgument(arguments, "--thread-view-replay") >= 0 || noctium_flow_replay;
	// --tools-replay: the thread view with a fake provider whose shell calls run for real
	// (APPROVED_TOOLS): the approval popup, approve, deny, and Security approvals off.
	// --kilo-transcript-replay: the styled transcript with a fake provider: streamed reasoning,
	// a Markdown answer, a 14-line shell result; the workspace (SWEAGENT_WORKSPACE) is kept,
	// so the exit summary's --session command reopens the thread.
	bool kilo_replay = FindArgument(arguments, "--kilo-transcript-replay") >= 0;
	// --kilo-composer-replay: the kilo composer with a fake provider (a short answer of 21.4K
	// tokens; /compact's summary held until F6), approvals on for '!' shell commands.
	// --recall-replay (Task51): the same fake provider in any theme, for the prompt history, the
	// stash and the Recent sections (their files in the caller's fake HOME).
	bool composer_replay = FindArgument(arguments, "--kilo-composer-replay") >= 0 ||
	                       FindArgument(arguments, "--recall-replay") >= 0;
	// --session-actions-replay (Task50): the --sessions-replay fake provider in the workspace the
	// caller names (SWEAGENT_WORKSPACE), so its move popup lists the same folders in every run.
	bool actions_replay = FindArgument(arguments, "--session-actions-replay") >= 0;
	bool tools_replay = FindArgument(arguments, "--tools-replay") >= 0 || noctium_flow_replay;
	// --start-flow-replay: the normal start flow (in whatever HOME the caller
	// gives), then the fake-provider session list instead of live sessions.
	bool start_flow_replay = FindArgument(arguments, "--start-flow-replay") >= 0 || noctium_flow_replay;
	bool sessions_replay = FindArgument(arguments, "--sessions-replay") >= 0 || viewport_replay || markdown_replay ||
	                       start_flow_replay || thread_view_replay || tools_replay || kilo_replay ||
	                       composer_replay || actions_replay;
	bool start_flow = (start_flow_replay || !sessions_replay) && FindArgument(arguments, "--no-start-flow") < 0;
	bool replay = FindArgument(arguments, "--replay") >= 0;
	bool smoke = FindArgument(arguments, "--smoke") >= 0 || replay;
	if(!smoke) {
		if(start_flow_replay)
			SetModelCatalogNetwork(false); // the replay's model step reads its fake models file
		if(start_flow && !RunStartFlowUi())
			return;
		// The tools replay names its workspace in the approval popup, so both of its runs
		// use the folder it gives in SWEAGENT_WORKSPACE.
		// A replay keeps a workspace the caller names (and its catalog, see ReplayCatalog), so the exit
		// summary's command reopens the thread; a temporary one is removed when the app exits.
		bool named_work = sessions_replay && (tools_replay || kilo_replay || composer_replay || actions_replay) &&
		                  GetEnv("SWEAGENT_WORKSPACE").GetCount();
		String work = sessions_replay ? (named_work ? GetEnv("SWEAGENT_WORKSPACE") : NewTestWorkspace())
		                              : GetEnv("SWEAGENT_WORKSPACE");
		if(sessions_replay) RealizeDirectory(work);
		String last_id, last_name;
		{
			SessionWindow window(sessions_replay, work, viewport_replay, markdown_replay, thread_view_replay, tools_replay,
			                     kilo_replay, open_id, composer_replay);
			window.Run();
			window.LastThread(last_id, last_name);
		}
		if(last_id.GetCount()) {
			// After the TUI has left the alternate screen: the logo, the thread and how to reopen it.
			Vector<String> args;
			if(theme_arg >= 0) args << "--theme" << arguments[theme_arg + 1];
			String env, command;
			// A replay reopens with its own switch (its fake provider and clock) and workspace.
			static const char *replay_switches[] = {
				"--kilo-transcript-replay", "--kilo-composer-replay", "--recall-replay", "--session-actions-replay", "--noctium-flow-replay", "--tools-replay",
				"--thread-view-replay", "--start-flow-replay", "--markdown-replay", "--viewport-replay", "--sessions-replay",
			};
			if(sessions_replay)
				for(const char *s : replay_switches)
					if(FindArgument(arguments, s) >= 0) { args << s; break; }
			// A replay's HOME is its own fake one (settings, fake key): the command names it, so
			// running it never reads or writes the real HOME.
			if(named_work) env = "HOME=" + ShellQuote(GetEnv("HOME")) + " SWEAGENT_WORKSPACE=" + ShellQuote(work) + " ";
			if(sessions_replay && !named_work)
				command = "(replay: its temporary sessions are removed on exit; this thread cannot be reopened)";
			else
				command = env + ReopenCommand(GetExeFilePath(), args, last_id);
			SetExitSummary(ExitSummaryText(last_name, last_id, command, ExitSummaryColor(), ExitSummaryTruecolor()));
		}
		if(viewport_replay) {
			for(int i = 0; i < 10; i++) {
				Sleep(5);
				Ctrl::ProcessEvents();
			}
			if(s_late_callback_runs.load() != 0) {
				Cerr() << "VIEWPORT_TEARDOWN_FAIL\n";
				SetExitCode(1);
			}
			else Cout() << "VIEWPORT_TEARDOWN_PASS\n";
		}
		if(sessions_replay && !named_work) {
			DeleteFolderDeep(work);
			DeleteFolderDeep(GetFileFolder(ReplayCatalog(work)));
		}
		return;
	}
	String smoke_workspace;
	if(smoke) {
		smoke_workspace = NewTestWorkspace();
		RealizeDirectory(smoke_workspace);
	}
	bool smoke_ok = false;
	{
		SweAgentTuiWindow window(smoke, smoke_workspace, replay);
		window.Run();
		if(smoke)
			smoke_ok = window.SmokeSucceeded();
	}
	if(smoke) {
		DeleteFolderDeep(smoke_workspace);
		if(smoke_ok)
			Cout() << "TUI_SMOKE_PASS\n";
		else {
			Cerr() << "TUI_SMOKE_FAIL\n";
			SetExitCode(1);
		}
	}
}
