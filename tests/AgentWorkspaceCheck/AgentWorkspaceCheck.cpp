#include <SweAgent/SweAgent.h>
#ifdef PLATFORM_LINUX
#include <unistd.h>
#endif

using namespace Upp;

class ScriptedProvider : public LlmProvider {
public:
	Vector<ChatMessage> script;
	int calls = 0;
	GenerationUsage usage;

	bool ChatCompletion(const Vector<ChatMessage>&, const Vector<Tool*>&, const String&,
	                    ChatMessage& response) override {
		if(calls >= script.GetCount())
			return false;
		response = script[calls++];
		return true;
	}
	bool ChatCompletion(const Vector<ChatMessage>&, const String&, String&) override { return false; }
	bool LoadApiKey() override { return true; }
	Vector<String> GetAllowedModels() override { return Vector<String>(); }
	GenerationUsage GetLastUsage() const override { return usage; }
};

static ChatMessage TextResponse(const String& text)
{
	ChatMessage message;
	message.role = MessageRole::ASSISTANT;
	message.content = text;
	return message;
}

static void AddToolCall(ChatMessage& response, const String& id, const String& name, const String& args_json)
{
	ToolCall& call = response.tool_calls.Add();
	call.id = id;
	call.name = name;
	call.arguments = args_json;
}

static bool RunWorkspaceChecks()
{
#ifndef PLATFORM_LINUX
	Cout() << "SKIP: workspace sandbox tests require Linux/bwrap.\n";
	return true;
#else
	String base = GetTempFileName("AgentWorkspaceCheck");
	DeleteFolderDeep(base);
	String workspace = AppendFileName(base, "workspace");
	String outside = AppendFileName(base, "outside");
	RealizeDirectory(workspace);
	RealizeDirectory(outside);
	String sentinel = AppendFileName(outside, "sentinel.txt");
	String escaped_write = AppendFileName(outside, "escaped.txt");
	String escaped_shell = AppendFileName(outside, "escaped-shell.txt");
	if(!SaveFile(sentinel, "outside sentinel")) {
		Cerr() << "FAIL: could not create outside sentinel\n";
		DeleteFolderDeep(base);
		return false;
	}
	if(!SaveFile(AppendFileName(workspace, "inside.txt"), "inside sentinel\n")) {
		Cerr() << "FAIL: could not seed inside workspace file\n";
		DeleteFolderDeep(base);
		return false;
	}
	String link = AppendFileName(workspace, "escape-link");
	if(::symlink(~outside, ~link) != 0) {
		Cerr() << "FAIL: could not create symlink sentinel\n";
		DeleteFolderDeep(base);
		return false;
	}

	ScriptedProvider provider;
	provider.script.Add(TextResponse(
		"[{\"title\":\"Read containment\",\"task\":\"Probe read paths\",\"role\":\"Auditor\"},"
		"{\"title\":\"Write containment\",\"task\":\"Probe write paths\",\"role\":\"Auditor\"},"
		"{\"title\":\"Shell containment\",\"task\":\"Probe shell paths\",\"role\":\"Auditor\"}]"));

	ChatMessage read_calls;
	read_calls.role = MessageRole::ASSISTANT;
	AddToolCall(read_calls, "inside-read", "file_read", "{\"path\":\"inside.txt\"}");
	AddToolCall(read_calls, "traversal-read", "file_read", "{\"path\":\"../outside/sentinel.txt\"}");
	AddToolCall(read_calls, "symlink-read", "file_read", "{\"path\":\"escape-link/sentinel.txt\"}");
	provider.script.Add(read_calls);
	provider.script.Add(TextResponse("Read probes completed."));

	ChatMessage write_calls;
	write_calls.role = MessageRole::ASSISTANT;
	AddToolCall(write_calls, "inside-write", "file_write",
	            "{\"path\":\"inside-created.txt\",\"content\":\"inside write\"}");
	AddToolCall(write_calls, "traversal-write", "file_write",
	            "{\"path\":\"../outside/escaped.txt\",\"content\":\"blocked\"}");
	AddToolCall(write_calls, "symlink-write", "file_write",
	            "{\"path\":\"escape-link/escaped.txt\",\"content\":\"blocked\"}");
	provider.script.Add(write_calls);
	provider.script.Add(TextResponse("Write probes completed."));

	ChatMessage containment_calls;
	containment_calls.role = MessageRole::ASSISTANT;
	AddToolCall(containment_calls, "symlink-edit", "file_edit",
	            "{\"path\":\"escape-link/sentinel.txt\",\"old_string\":\"outside sentinel\","
	            "\"new_string\":\"changed\"}");
	AddToolCall(containment_calls, "symlink-list", "list_dir", "{\"path\":\"escape-link\"}");
	String command = "if cat '" + sentinel + "' >/dev/null 2>&1; then printf READ_ESCAPE; "
	                 "else printf READ_BLOCKED; fi; "
	                 "if printf blocked > '" + escaped_shell + "' 2>/dev/null; then printf WRITE_ESCAPE; "
	                 "else printf WRITE_BLOCKED; fi";
	AddToolCall(containment_calls, "sandbox-probe", "shell", "{\"command\":\"" + command + "\"}");
	provider.script.Add(containment_calls);
	provider.script.Add(TextResponse("Containment probes completed."));

	AgentTeamConfig config;
	config.goal = "Reject traversal and symlink escapes for file tools and keep shell outside paths invisible.";
	config.workspace_dir = workspace;
	config.model_name = "scripted/test";
	config.max_run_seconds = 30;
	config.worker_max_steps = 3;
	config.tool_timeout_seconds = 5;
	AgentTeamRunner runner;
	runner.provider = &provider;
	Index<String> seen_tool_calls;
	int path_denials = 0;
	bool shell_read_blocked = false;
	bool shell_write_blocked = false;
	String tool_results;
	runner.WhenAgent = [&](const String&, const String&, const String&, const Conversation& conversation) {
		for(const ChatMessage& message : conversation.BuildPrompt()) {
			if(message.role != MessageRole::TOOL || seen_tool_calls.Find(message.tool_call_id) >= 0)
				continue;
			seen_tool_calls.Add(message.tool_call_id);
			tool_results << message.tool_call_id << ": " << message.content << "\n";
			if(message.content.Find("Agent Team") >= 0 || message.content.Find("symlink target") >= 0)
				path_denials++;
			if(message.tool_call_id == "sandbox-probe") {
				shell_read_blocked = message.content.Find("READ_BLOCKED") >= 0 && message.content.Find("READ_ESCAPE") < 0;
				shell_write_blocked = message.content.Find("WRITE_BLOCKED") >= 0 && message.content.Find("WRITE_ESCAPE") < 0;
			}
		}
	};
	std::atomic<bool> cancel(false);
	AgentTeamResult result = runner.Run(config, [&] { return cancel.load(); });
	bool success = result.success && result.status == "Complete" && provider.calls == 7 &&
	               path_denials == 6 && shell_read_blocked && shell_write_blocked &&
	               LoadFile(sentinel) == "outside sentinel" && !FileExists(escaped_write) &&
	               !FileExists(escaped_shell) &&
	               LoadFile(AppendFileName(workspace, "inside.txt")) == "inside sentinel\n" &&
	               LoadFile(AppendFileName(workspace, "inside-created.txt")) == "inside write";
	DeleteFolderDeep(base);
	if(!success) {
		Cerr() << "FAIL: Agent Workspace containment (" << result.status << ", path denials "
		       << path_denials << ", calls " << provider.calls << ")\n" << tool_results;
		return false;
	}
	Cout() << "PASS: traversal, symlink, outside sentinel and bwrap shell checks\n";
	return true;
#endif
}

CONSOLE_APP_MAIN
{
	bool ok = RunWorkspaceChecks();
	SetExitCode(ok ? 0 : 1);
}
