#include <SweAgent/SweAgent.h>
#ifdef PLATFORM_LINUX
#include <stdio.h>
#include <unistd.h>
#endif

using namespace Upp;

#ifdef PLATFORM_LINUX
struct TeamPathRaceTarget : Moveable<TeamPathRaceTarget> {
	String path;
	String outside_target;
	String held_path;
	bool moved = false;
	bool symlinked = false;
	bool triggered = false;
	bool failed = false;
};

static Vector<TeamPathRaceTarget>* s_team_path_race_targets = nullptr;
static String s_team_path_race_root;

extern "C" void AgentTeamFileOperationTestHook(const char* path, int)
{
	if(!s_team_path_race_targets)
		return;
	for(TeamPathRaceTarget& target : *s_team_path_race_targets) {
		if(target.triggered || target.failed || target.path != path)
			continue;
		String full = AppendFileName(s_team_path_race_root, target.path);
		if(s_team_path_race_root.IsEmpty()) {
			target.failed = true;
			return;
		}
		target.held_path = full + ".team-race-held";
		if(::rename(~full, ~target.held_path) != 0) {
			target.failed = true;
			return;
		}
		target.moved = true;
		if(::symlink(~target.outside_target, ~full) != 0) {
			target.failed = true;
			return;
		}
		target.symlinked = true;
		target.triggered = true;
		return;
	}
}
#endif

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
	String race_read = AppendFileName(workspace, "race-read.txt");
	String race_write = AppendFileName(workspace, "race-write.txt");
	String race_edit = AppendFileName(workspace, "race-edit.txt");
	String race_dir = AppendFileName(workspace, "race-dir");
	String outside_race_read = AppendFileName(outside, "race-read.txt");
	String outside_race_write = AppendFileName(outside, "race-write.txt");
	String outside_race_edit = AppendFileName(outside, "race-edit.txt");
	String outside_race_dir = AppendFileName(outside, "race-dir");
	if(!SaveFile(race_read, "inside race read") ||
	   !SaveFile(race_write, "inside race write") ||
	   !SaveFile(race_edit, "inside race edit") ||
	   !SaveFile(outside_race_read, "outside race read sentinel") ||
	   !SaveFile(outside_race_write, "outside race write sentinel") ||
	   !SaveFile(outside_race_edit, "outside race edit sentinel")) {
		Cerr() << "FAIL: could not seed TOCTOU race files\n";
		DeleteFolderDeep(base);
		return false;
	}
	RealizeDirectory(race_dir);
	RealizeDirectory(outside_race_dir);
	String race_dir_inside = AppendFileName(race_dir, "inside.txt");
	String race_dir_outside = AppendFileName(outside_race_dir, "outside.txt");
	if(!SaveFile(race_dir_inside, "inside directory sentinel") ||
	   !SaveFile(race_dir_outside, "outside directory sentinel")) {
		Cerr() << "FAIL: could not seed directory TOCTOU race\n";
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
	AddToolCall(read_calls, "race-read", "file_read", "{\"path\":\"race-read.txt\"}");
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
	AddToolCall(write_calls, "race-write", "file_write",
	            "{\"path\":\"race-write.txt\",\"content\":\"blocked\"}");
	provider.script.Add(write_calls);
	provider.script.Add(TextResponse("Write probes completed."));

	ChatMessage containment_calls;
	containment_calls.role = MessageRole::ASSISTANT;
	AddToolCall(containment_calls, "symlink-edit", "file_edit",
	            "{\"path\":\"escape-link/sentinel.txt\",\"old_string\":\"outside sentinel\","
	            "\"new_string\":\"changed\"}");
	AddToolCall(containment_calls, "symlink-list", "list_dir", "{\"path\":\"escape-link\"}");
	AddToolCall(containment_calls, "inside-edit", "file_edit",
	            "{\"path\":\"inside.txt\",\"old_string\":\"inside sentinel\","
	            "\"new_string\":\"inside edited sentinel\"}");
	AddToolCall(containment_calls, "inside-list", "list_dir", "{\"path\":\".\"}");
	AddToolCall(containment_calls, "race-edit", "file_edit",
	            "{\"path\":\"race-edit.txt\",\"old_string\":\"inside race edit\",\"new_string\":\"blocked\"}");
	AddToolCall(containment_calls, "race-list", "list_dir", "{\"path\":\"race-dir\"}");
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
	Vector<TeamPathRaceTarget> race_targets;
	TeamPathRaceTarget race_read_target;
	race_read_target.path = "race-read.txt";
	race_read_target.outside_target = outside_race_read;
	race_targets.Add(race_read_target);
	TeamPathRaceTarget race_write_target;
	race_write_target.path = "race-write.txt";
	race_write_target.outside_target = outside_race_write;
	race_targets.Add(race_write_target);
	TeamPathRaceTarget race_edit_target;
	race_edit_target.path = "race-edit.txt";
	race_edit_target.outside_target = outside_race_edit;
	race_targets.Add(race_edit_target);
	TeamPathRaceTarget race_list_target;
	race_list_target.path = "race-dir";
	race_list_target.outside_target = outside_race_dir;
	race_targets.Add(race_list_target);
	s_team_path_race_root = workspace;
	s_team_path_race_targets = &race_targets;
	Index<String> seen_tool_calls;
	int path_denials = 0;
	int race_denials = 0;
	bool inside_edit_ok = false;
	bool inside_list_ok = false;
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
			if(message.tool_call_id.StartsWith("race-") &&
			   (message.content.Find("Agent Team") >= 0 || message.content.Find("symlink target") >= 0))
				race_denials++;
			if(message.tool_call_id == "inside-edit")
				inside_edit_ok = message.content.Find("File edited successfully") >= 0;
			if(message.tool_call_id == "inside-list")
				inside_list_ok = message.content.Find("inside.txt") >= 0;
			if(message.tool_call_id == "sandbox-probe") {
				shell_read_blocked = message.content.Find("READ_BLOCKED") >= 0 && message.content.Find("READ_ESCAPE") < 0;
				shell_write_blocked = message.content.Find("WRITE_BLOCKED") >= 0 && message.content.Find("WRITE_ESCAPE") < 0;
			}
		}
	};
	std::atomic<bool> cancel(false);
	AgentTeamResult result = runner.Run(config, [&] { return cancel.load(); });
	s_team_path_race_targets = nullptr;
	s_team_path_race_root.Clear();
	int race_triggers = 0;
	bool race_cleanup_ok = true;
	for(TeamPathRaceTarget& target : race_targets) {
		race_triggers += target.triggered;
		race_cleanup_ok &= !target.failed;
		String full = AppendFileName(workspace, target.path);
		if(target.symlinked && ::unlink(~full) != 0)
			race_cleanup_ok = false;
		if(target.moved && ::rename(~target.held_path, ~full) != 0)
			race_cleanup_ok = false;
	}
	bool success = result.success && result.status == "Complete" && provider.calls == 7 &&
	               path_denials == 10 && race_denials == 4 && race_triggers == 4 && race_cleanup_ok &&
	               inside_edit_ok && inside_list_ok &&
	               shell_read_blocked && shell_write_blocked &&
	               LoadFile(sentinel) == "outside sentinel" && !FileExists(escaped_write) &&
	               !FileExists(escaped_shell) &&
	               LoadFile(outside_race_read) == "outside race read sentinel" &&
	               LoadFile(outside_race_write) == "outside race write sentinel" &&
	               LoadFile(outside_race_edit) == "outside race edit sentinel" &&
	               LoadFile(race_read) == "inside race read" &&
	               LoadFile(race_write) == "inside race write" &&
	               LoadFile(race_edit) == "inside race edit" &&
	               LoadFile(race_dir_inside) == "inside directory sentinel" &&
	               LoadFile(race_dir_outside) == "outside directory sentinel" &&
	               LoadFile(AppendFileName(workspace, "inside.txt")) == "inside edited sentinel\n" &&
	               LoadFile(AppendFileName(workspace, "inside-created.txt")) == "inside write";
	DeleteFolderDeep(base);
	if(!success) {
		Cerr() << "FAIL: Agent Workspace containment (" << result.status << ", path denials "
		       << path_denials << ", calls " << provider.calls << ")\n" << tool_results;
		return false;
	}
	Cout() << "PASS: traversal, symlink, deterministic Team file TOCTOU races, outside sentinels and bwrap shell checks\n";
	return true;
#endif
}

CONSOLE_APP_MAIN
{
	bool ok = RunWorkspaceChecks();
	SetExitCode(ok ? 0 : 1);
}
