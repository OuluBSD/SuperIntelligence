#include "SweAgent.h"
#ifdef PLATFORM_LINUX
#include <errno.h>
#include <limits.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/stat.h>
#endif

NAMESPACE_UPP

namespace {

#ifdef PLATFORM_LINUX
String CanonicalPath(const String& path)
{
	char resolved[PATH_MAX];
	if(!realpath(~path, resolved))
		return Null;
	return NormalizePath(String(resolved));
}

bool IsWithinWorkspace(const String& root, const String& path)
{
	if(root == "/")
		return path.StartsWith("/");
	return path == root || path.StartsWith(root + "/");
}

bool HasParentComponent(const String& path)
{
	int start = 0;
	for(int i = 0; i <= path.GetCount(); i++) {
		if(i == path.GetCount() || path[i] == '/' || path[i] == '\\') {
			if(path.Mid(start, i - start) == "..")
				return true;
			start = i + 1;
		}
	}
	return false;
}

bool ResolveTeamPath(const String& workspace, String path, bool allow_missing_leaf,
	                 String& resolved, String& error)
{
	String root = CanonicalPath(workspace);
	if(root.IsEmpty() || !DirectoryExists(root)) {
		error = "Error: Agent Team workspace is unavailable.";
		return false;
	}
	if(path.IsEmpty()) {
		error = "Error: path is required.";
		return false;
	}
	if(IsFullPath(path) || HasParentComponent(path)) {
		error = "Error: Agent Team paths must be relative and cannot contain '..'.";
		return false;
	}
	String candidate = NormalizePath(AppendFileName(root, path));
	if(!IsWithinWorkspace(root, candidate)) {
		error = "Error: path is outside the Agent Team workspace.";
		return false;
	}
	struct stat info;
	if(lstat(~candidate, &info) == 0) {
		String real = CanonicalPath(candidate);
		if(real.IsEmpty() || !IsWithinWorkspace(root, real)) {
			error = "Error: symlink target is outside the Agent Team workspace.";
			return false;
		}
		resolved = real;
		return true;
	}
	if(errno != ENOENT) {
		error = "Error: path cannot be checked safely.";
		return false;
	}
	if(!allow_missing_leaf) {
		error = "Error: path does not exist inside the Agent Team workspace.";
		return false;
	}
	String parent = GetFileFolder(candidate);
	String real_parent = CanonicalPath(parent);
	if(real_parent.IsEmpty() || !IsWithinWorkspace(root, real_parent)) {
		error = "Error: parent directory must exist inside the Agent Team workspace.";
		return false;
	}
	resolved = AppendFileName(real_parent, GetFileName(candidate));
	if(!IsWithinWorkspace(root, resolved)) {
		error = "Error: path is outside the Agent Team workspace.";
		return false;
	}
	return true;
}
#endif

class AgentTeamFileReadTool : public FileReadTool {
public:
	Value Execute(const ValueMap& args, const String& workspace) const override
	{
		String path = args["path"];
		if(path.IsEmpty())
			path = args["file"];
		String resolved, error;
#ifdef PLATFORM_LINUX
		if(!ResolveTeamPath(workspace, path, false, resolved, error))
			return error;
#else
		return "Error: Agent Team file access requires a supported workspace sandbox.";
#endif
		ValueMap safe_args = args;
		safe_args.Set("path", resolved);
		return FileReadTool::Execute(safe_args, String());
	}
};

class AgentTeamFileWriteTool : public FileWriteTool {
public:
	Value Execute(const ValueMap& args, const String& workspace) const override
	{
		String path = args["path"];
		String resolved, error;
#ifdef PLATFORM_LINUX
		if(!ResolveTeamPath(workspace, path, true, resolved, error))
			return error;
#else
		return "Error: Agent Team file access requires a supported workspace sandbox.";
#endif
		ValueMap safe_args = args;
		safe_args.Set("path", resolved);
		return FileWriteTool::Execute(safe_args, String());
	}
};

class AgentTeamFileEditTool : public FileEditTool {
public:
	Value Execute(const ValueMap& args, const String& workspace) const override
	{
		String path = args["path"];
		if(path.IsEmpty())
			path = args["file"];
		String resolved, error;
#ifdef PLATFORM_LINUX
		if(!ResolveTeamPath(workspace, path, false, resolved, error))
			return error;
#else
		return "Error: Agent Team file access requires a supported workspace sandbox.";
#endif
		ValueMap safe_args = args;
		safe_args.Set("path", resolved);
		return FileEditTool::Execute(safe_args, String());
	}
};

class AgentTeamListDirTool : public ListDirTool {
public:
	Value Execute(const ValueMap& args, const String& workspace) const override
	{
		String path = args["path"];
		if(path.IsEmpty())
			path = ".";
		String resolved, error;
#ifdef PLATFORM_LINUX
		if(!ResolveTeamPath(workspace, path, false, resolved, error))
			return error;
#else
		return "Error: Agent Team file access requires a supported workspace sandbox.";
#endif
		ValueMap safe_args = args;
		safe_args.Set("path", resolved);
		return ListDirTool::Execute(safe_args, String());
	}
};

String ShellQuote(const String& value)
{
	String quoted = "'";
	for(int i = 0; i < value.GetCount(); i++) {
		if(value[i] == '\'')
			quoted << "'\\''";
		else
			quoted.Cat(value[i]);
	}
	quoted << "'";
	return quoted;
}

void AppendToolOutput(String& out, const String& chunk, bool& truncated)
{
	const int max_output = 256 * 1024;
	int room = max_output - out.GetCount();
	if(room <= 0) {
		truncated = true;
		return;
	}
	int take = min(room, chunk.GetCount());
	if(take)
		out.Cat(~chunk, take);
	if(take < chunk.GetCount())
		truncated = true;
}

void TerminateTeamShell(LocalProcess& process, int pid)
{
#ifdef PLATFORM_LINUX
	if(pid > 0) {
		if(::kill(-pid, SIGTERM) < 0) {
			process.Kill();
			return;
		}
		int64 grace_end = msecs() + 500;
		while(process.IsRunning() && msecs() < grace_end)
			Sleep(10);
		if(process.IsRunning() && ::kill(-pid, SIGKILL) < 0)
			process.Kill();
		return;
	}
#endif
	process.Kill();
}

class AgentTeamShellTool : public ShellTool {
public:
	Function<bool()> should_stop;
	int timeout_seconds = 45;

	Value Execute(const ValueMap& args, const String& workspace_dir) const override
	{
		return ExecuteCancellable(args, workspace_dir, nullptr);
	}

	Value ExecuteCancellable(const ValueMap& args, const String& workspace_dir,
	                         std::atomic<bool>* cancel) const override
	{
		String command = args["command"];
		if(command.IsEmpty())
			command = args["cmd"];
		if(command.IsEmpty())
			return "Error: missing required parameter 'command'.";
#ifdef PLATFORM_LINUX
		String root = CanonicalPath(workspace_dir);
		if(root.IsEmpty() || !DirectoryExists(root))
			return "Error: Agent Team workspace is unavailable.";
		String bwrap = GetFileOnPath("bwrap", GetEnv("PATH"), false);
		if(bwrap.IsEmpty())
			return "Error: bwrap sandbox is unavailable; Agent Team shell execution is disabled.";

		Vector<String> bwrap_args;
		bwrap_args.Add(bwrap);
		bwrap_args.Add("--die-with-parent");
		bwrap_args.Add("--unshare-all");
		bwrap_args.Add("--unshare-net");
		bwrap_args.Add("--ro-bind");
		bwrap_args.Add("/usr");
		bwrap_args.Add("/usr");
		bwrap_args.Add("--symlink");
		bwrap_args.Add("/usr/bin");
		bwrap_args.Add("/bin");
		if(DirectoryExists("/usr/lib")) {
			bwrap_args.Add("--symlink");
			bwrap_args.Add("/usr/lib");
			bwrap_args.Add("/lib");
		}
		if(DirectoryExists("/usr/lib64")) {
			bwrap_args.Add("--symlink");
			bwrap_args.Add("/usr/lib64");
			bwrap_args.Add("/lib64");
		}
		bwrap_args.Add("--dev");
		bwrap_args.Add("/dev");
		bwrap_args.Add("--proc");
		bwrap_args.Add("/proc");
		bwrap_args.Add("--tmpfs");
		bwrap_args.Add("/tmp");
		bwrap_args.Add("--dir");
		bwrap_args.Add("/workspace");
		bwrap_args.Add("--bind");
		bwrap_args.Add(root);
		bwrap_args.Add("/workspace");
		bwrap_args.Add("--chdir");
		bwrap_args.Add("/workspace");
		bwrap_args.Add("--");
		bwrap_args.Add("/usr/bin/env");
		bwrap_args.Add("-i");
		bwrap_args.Add("PATH=/usr/bin:/bin");
		bwrap_args.Add("HOME=/tmp");
		bwrap_args.Add("LANG=C");
		bwrap_args.Add("/bin/bash");
		bwrap_args.Add("-c");
		bwrap_args.Add(command);
		static const char sandbox_env[] = "PATH=/usr/bin:/bin\0HOME=/tmp\0LANG=C\0\0";
		LocalProcess process;
		if(!process.Start2("setsid", bwrap_args, sandbox_env, NULL))
#else
		return "Error: Agent Team shell sandbox is only supported on Linux.";
#endif
		return "Error: failed to start bwrap sandbox.";
#ifdef PLATFORM_LINUX
		int pid = process.GetPid();
		int64 started = msecs();
		String output;
		bool truncated = false;
		while(process.IsRunning()) {
			String out, err;
			process.Read2(out, err);
			AppendToolOutput(output, out, truncated);
			AppendToolOutput(output, err, truncated);
			if((cancel && cancel->load()) || (should_stop && should_stop())) {
				TerminateTeamShell(process, pid);
				if(truncated)
					output << "\n[command output truncated]";
				return "Error: shell command cancelled by Agent Team.\n" + output;
			}
			if(timeout_seconds > 0 && msecs() - started >= (int64)timeout_seconds * 1000) {
				TerminateTeamShell(process, pid);
				if(truncated)
					output << "\n[command output truncated]";
				return "Error: shell command timed out after " + Format("%d", timeout_seconds) + " seconds.\n" + output;
			}
			Sleep(10);
		}

		String tail;
		int exit_code = process.Finish(tail);
		AppendToolOutput(output, tail, truncated);
		if(truncated)
			output << "\n[command output truncated]";
		if(exit_code != 0)
			return "Exit code " + Format("%d", exit_code) + ":\n" + output;
		return output.IsEmpty() ? "(command completed with no output)" : output;
#endif
	}
};

}

void AgentTeamRunner::SetStatus(AgentTeamResult& result, const String& status)
{
	result.status = status;
	if(WhenStatus)
		WhenStatus(result.status);
}

bool AgentTeamRunner::Stopped(const AgentTeamConfig& config, int64 started,
	                          const Function<bool()>& cancel_requested, AgentTeamResult& result)
{
	if(cancel_requested && cancel_requested()) {
		if(result.status != "Stopped")
			SetStatus(result, "Stopped");
		return true;
	}
	if(config.max_run_seconds > 0 && msecs() - started >= (int64)config.max_run_seconds * 1000) {
		if(result.status != "Deadline exceeded")
			SetStatus(result, "Deadline exceeded");
		return true;
	}
	return false;
}

AgentTeamResult AgentTeamRunner::Run(const AgentTeamConfig& config, Function<bool()> cancel_requested)
{
	AgentTeamResult result;
	int64 started = msecs();
	if(!provider) {
		SetStatus(result, "No provider configured");
		return result;
	}
	if(config.goal.IsEmpty() || config.workspace_dir.IsEmpty()) {
		SetStatus(result, "A goal and workspace are required");
		return result;
	}
	if(Stopped(config, started, cancel_requested, result))
		return result;

	SetStatus(result, "Planning");
	Agent planner(max(1, config.planner_max_steps));
	planner.SetProvider(provider);
	planner.config.model_name = config.model_name;
	planner.config.workspace_dir = config.workspace_dir;
	planner.config.system_prompt =
		"You are the Planner for a software agent team. Return only a JSON array with one to three tasks. "
		"Each object must have non-empty string fields title, task, and role. Make tasks ordered, concrete, and "
		"small enough for one worker. Do not execute tools or include prose outside the JSON array.";
	planner.WhenConversationChanged = [&](const Conversation& c) {
		if(Stopped(config, started, cancel_requested, result))
			planner.Cancel();
		if(WhenAgent)
			WhenAgent("planner", "Planner", "Planning", c);
	};
	if(!planner.ExecuteTask("Break this goal into an ordered todo list:\n" + config.goal)) {
		bool stopped = Stopped(config, started, cancel_requested, result);
		if(WhenAgent)
			WhenAgent("planner", "Planner", stopped ? result.status : "Failed", planner.conversation);
		if(!stopped)
			SetStatus(result, "Planner failed");
		return result;
	}
	if(WhenAgent)
		WhenAgent("planner", "Planner", "Complete", planner.conversation);
	if(Stopped(config, started, cancel_requested, result))
		return result;
	int last = planner.conversation.GetLast();
	String plan_json = last < 0 ? String() : planner.conversation.Get(last).content;
	Value plan = ParseJSON(plan_json);
	if(!IsValueArray(plan)) {
		SetStatus(result, "Planner returned invalid JSON");
		return result;
	}
	ValueArray items = plan;
	if(items.IsEmpty() || items.GetCount() > 3) {
		SetStatus(result, "Planner must return one to three tasks");
		return result;
	}
	for(int i = 0; i < items.GetCount(); i++) {
		if(!IsValueMap(items[i])) {
			SetStatus(result, "Planner task must be an object");
			return result;
		}
		ValueMap item = items[i];
		AgentTeamTodo& todo = result.todos.Add();
		todo.id = Format("task-%d", i + 1);
		todo.title = TrimBoth(AsString(item.Get("title")));
		todo.task = TrimBoth(AsString(item.Get("task")));
		todo.role = TrimBoth(AsString(item.Get("role")));
		todo.status = "pending";
		if(todo.title.IsEmpty() || todo.task.IsEmpty() || todo.role.IsEmpty()) {
			result.todos.Clear();
			SetStatus(result, "Planner tasks require title, task and role");
			return result;
		}
	}
	if(WhenPlan)
		WhenPlan(result.todos);
	SetStatus(result, "Running");

	for(int i = 0; i < result.todos.GetCount(); i++) {
		if(Stopped(config, started, cancel_requested, result))
			return result;
		AgentTeamTodo& todo = result.todos[i];
		todo.status = "in_progress";
		if(WhenTodo)
			WhenTodo(i, todo);

		Agent worker(max(1, config.worker_max_steps));
		worker.SetProvider(provider);
		worker.config.model_name = config.model_name;
		worker.config.workspace_dir = config.workspace_dir;
		worker.config.system_prompt = "You are the " + todo.role + " in a supervised agent team. Complete only the assigned task and report verified results.";
		auto *shell = new AgentTeamShellTool;
		shell->timeout_seconds = max(1, config.tool_timeout_seconds);
		shell->should_stop = [&] { return Stopped(config, started, cancel_requested, result); };
		worker.AddTool(shell);
		worker.AddTool(new AgentTeamFileReadTool);
		worker.AddTool(new AgentTeamFileWriteTool);
		worker.AddTool(new AgentTeamFileEditTool);
		worker.AddTool(new AgentTeamListDirTool);
		String worker_id = "worker-" + todo.id;
		String title = todo.role + ": " + todo.title;
		worker.WhenConversationChanged = [&](const Conversation& c) {
			if(Stopped(config, started, cancel_requested, result))
				worker.Cancel();
			if(WhenAgent)
				WhenAgent(worker_id, title, "Running", c);
		};
		worker.WhenAction = [&](const String&, const ValueMap&) {
			if(Stopped(config, started, cancel_requested, result))
				worker.Cancel();
		};
		worker.WhenObservation = [&](const String&, const String&) {
			if(Stopped(config, started, cancel_requested, result))
				worker.Cancel();
		};
		bool ok = worker.ExecuteTask(todo.task);
		bool stopped = Stopped(config, started, cancel_requested, result);
		if(!ok || stopped) {
			todo.status = result.status == "Deadline exceeded" || result.status == "Stopped"
			                  ? result.status : "failed";
			if(WhenTodo)
				WhenTodo(i, todo);
			if(WhenAgent)
				WhenAgent(worker_id, title, todo.status, worker.conversation);
			if(result.status != "Deadline exceeded" && result.status != "Stopped")
				SetStatus(result, "Worker failed: " + todo.title);
			return result;
		}
		todo.status = "completed";
		if(WhenTodo)
			WhenTodo(i, todo);
		if(WhenAgent)
			WhenAgent(worker_id, title, "Complete", worker.conversation);
	}

	result.success = true;
	SetStatus(result, "Complete");
	return result;
}

END_UPP_NAMESPACE
