#include "SweAgent.h"
#ifdef PLATFORM_LINUX
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/openat2.h>
#include <limits.h>
#include <signal.h>
#include <stdlib.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#if defined(__GNUC__) || defined(__clang__)
extern "C" void AgentTeamFileOperationTestHook(const char*, int) __attribute__((weak));
#endif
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

String TeamOpenError(const String& path, int error)
{
	if(error == ELOOP || error == EXDEV)
		return "Error: symlink target is outside the Agent Team workspace: " + path;
	if(error == ENOENT)
		return "Error: path does not exist inside the Agent Team workspace: " + path;
	return "Error: Agent Team path cannot be opened safely: " + path;
}

bool ReadTeamFd(int fd, String& content)
{
	StringBuffer buffer;
	char chunk[8192];
	for(;;) {
		ssize_t count = ::read(fd, chunk, sizeof(chunk));
		if(count == 0)
			break;
		if(count < 0) {
			if(errno == EINTR)
				continue;
			return false;
		}
		buffer.Cat(chunk, (int)count);
	}
	content = String(buffer);
	return true;
}

bool WriteTeamFd(int fd, const String& content)
{
	int written = 0;
	while(written < content.GetCount()) {
		ssize_t count = ::write(fd, ~content + written, content.GetCount() - written);
		if(count < 0) {
			if(errno == EINTR)
				continue;
			return false;
		}
		if(count == 0)
			return false;
		written += (int)count;
	}
	return true;
}

#endif

#ifdef PLATFORM_LINUX
class AgentTeamWorkspace {
	int root_fd_ = -1;

	int OpenRelativeFallback(const String& path, int flags, mode_t mode) const
	{
		Vector<String> parts;
		int start = 0;
		for(int i = 0; i <= path.GetCount(); i++) {
			if(i == path.GetCount() || path[i] == '/') {
				String part = path.Mid(start, i - start);
				if(!part.IsEmpty() && part != ".")
					parts.Add(part);
				start = i + 1;
			}
		}
		if(parts.IsEmpty())
			return ::dup(root_fd_);

		int current = ::dup(root_fd_);
		if(current < 0)
			return -1;
		for(int i = 0; i < parts.GetCount(); i++) {
			bool last = i == parts.GetCount() - 1;
			int next = last
				? ::openat(current, ~parts[i], flags | O_CLOEXEC | O_NOFOLLOW, mode)
				: ::openat(current, ~parts[i], O_PATH | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
			::close(current);
			if(next < 0)
				return -1;
			if(last)
				return next;
			current = next;
		}
		::close(current);
		errno = EINVAL;
		return -1;
	}

public:
	AgentTeamWorkspace() = default;
	~AgentTeamWorkspace()
	{
		if(root_fd_ >= 0)
			::close(root_fd_);
	}

	bool Open(const String& workspace, String& error)
	{
		String root = CanonicalPath(workspace);
		if(root.IsEmpty() || !DirectoryExists(root)) {
			error = "Error: Agent Team workspace is unavailable.";
			return false;
		}
		root_fd_ = ::open(~root, O_PATH | O_DIRECTORY | O_CLOEXEC);
		if(root_fd_ < 0) {
			error = "Error: Agent Team workspace cannot be opened safely.";
			return false;
		}
		return true;
	}

	int OpenRelative(String path, int flags, mode_t mode, String& error) const
	{
		if(path.IsEmpty()) {
			errno = ENOENT;
			error = "Error: path is required.";
			return -1;
		}
		if(IsFullPath(path) || HasParentComponent(path)) {
			errno = EACCES;
			error = "Error: Agent Team paths must be relative and cannot contain '..'.";
			return -1;
		}
		if(path.IsEmpty())
			path = ".";
#if defined(__GNUC__) || defined(__clang__)
		if(AgentTeamFileOperationTestHook)
			AgentTeamFileOperationTestHook(~path, flags);
#endif

		int fd = -1;
#ifdef SYS_openat2
		struct open_how how = {};
		how.flags = (uint64_t)(flags | O_CLOEXEC);
		how.mode = (uint64_t)mode;
		how.resolve = RESOLVE_BENEATH | RESOLVE_NO_MAGICLINKS;
		fd = (int)::syscall(SYS_openat2, root_fd_, ~path, &how, sizeof(how));
		if(fd >= 0)
			return fd;
		if(errno != ENOSYS && errno != E2BIG && errno != EINVAL) {
			error = TeamOpenError(path, errno);
			return -1;
		}
#endif
		fd = OpenRelativeFallback(path, flags, mode);
		if(fd < 0)
			error = TeamOpenError(path, errno);
		return fd;
	}
};

static Value ReadTeamFile(AgentTeamWorkspace& workspace, const ValueMap& args, const String& path)
{
	String error;
	int fd = workspace.OpenRelative(path, O_RDONLY, 0, error);
	if(fd < 0)
		return error;
	struct stat info;
	if(::fstat(fd, &info) != 0 || !S_ISREG(info.st_mode)) {
		::close(fd);
		return "Error: could not read file: " + path;
	}
	String content;
	bool read_ok = ReadTeamFd(fd, content);
	::close(fd);
	if(!read_ok)
		return "Error: could not read file: " + path;
	Vector<String> lines = Split(content, '\n', false);
	int offset = IsNull(args["offset"]) ? 1 : max(1, (int)args["offset"]);
	int limit = IsNull(args["limit"]) ? 2000 : max(1, (int)args["limit"]);
	int start = offset - 1;
	int end = min(start + limit, lines.GetCount());
	StringBuffer result;
	int long_lines = 0;
	for(int i = start; i < end; i++) {
		String line = lines[i];
		if(line.GetCount() > 2000) {
			line = line.Left(2000) + "… [line truncated]";
			long_lines++;
		}
		result << line << "\n";
	}
	String output(result);
	if(end < lines.GetCount() || long_lines > 0)
		output << "\n[Hint: Showing lines " << offset << "-" << end
		       << " of " << lines.GetCount() << ". Use offset=" << (end + 1) << " to continue.]";
	return output;
}
#else
class AgentTeamWorkspace {};
static Value ReadTeamFile(AgentTeamWorkspace&, const ValueMap&, const String&)
{
	return "Error: Agent Team file access requires a supported workspace sandbox.";
}
#endif

class AgentTeamFileReadTool : public FileReadTool {
	std::shared_ptr<AgentTeamWorkspace> workspace_;

public:
	explicit AgentTeamFileReadTool(std::shared_ptr<AgentTeamWorkspace> workspace)
		: workspace_(pick(workspace)) {}

	Value Execute(const ValueMap& args, const String&) const override
	{
		String path = args["path"];
		if(path.IsEmpty())
			path = args["file"];
		return workspace_ ? ReadTeamFile(*workspace_, args, path)
		                  : Value("Error: Agent Team workspace is unavailable.");
	}
};

class AgentTeamFileWriteTool : public FileWriteTool {
	std::shared_ptr<AgentTeamWorkspace> workspace_;

public:
	explicit AgentTeamFileWriteTool(std::shared_ptr<AgentTeamWorkspace> workspace)
		: workspace_(pick(workspace)) {}

	Value Execute(const ValueMap& args, const String&) const override
	{
#ifdef PLATFORM_LINUX
		String path = args["path"];
		if(path.IsEmpty())
			return "Error: missing required parameter 'path'.";
		String error;
		int fd = workspace_ ? workspace_->OpenRelative(path, O_WRONLY | O_CREAT | O_TRUNC,
		                                               0666, error) : -1;
		if(fd < 0)
			return workspace_ ? error : "Error: Agent Team workspace is unavailable.";
		struct stat info;
		bool ok = ::fstat(fd, &info) == 0 && S_ISREG(info.st_mode) &&
		          WriteTeamFd(fd, String(args["content"]));
		::close(fd);
		if(!ok)
			return "Error: failed to write file: " + path;
		return "File written successfully: " + path;
#else
		return "Error: Agent Team file access requires a supported workspace sandbox.";
#endif
	}
};

class AgentTeamFileEditTool : public FileEditTool {
	std::shared_ptr<AgentTeamWorkspace> workspace_;

public:
	explicit AgentTeamFileEditTool(std::shared_ptr<AgentTeamWorkspace> workspace)
		: workspace_(pick(workspace)) {}

	Value Execute(const ValueMap& args, const String&) const override
	{
#ifdef PLATFORM_LINUX
		String path = args["path"];
		if(path.IsEmpty())
			path = args["file"];
		if(path.IsEmpty())
			return "Error: missing required parameter 'path'.";
		String error;
		int fd = workspace_ ? workspace_->OpenRelative(path, O_RDWR, 0, error) : -1;
		if(fd < 0)
			return workspace_ ? error : "Error: Agent Team workspace is unavailable.";
		struct stat info;
		String content;
		bool ok = ::fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && ReadTeamFd(fd, content);
		String result;
		if(ok && !IsNull(args["content"])) {
			content = args["content"];
			result = "File written successfully: " + path;
		}
		else if(ok) {
			String old_text = args["old_string"];
			String new_text = args["new_string"];
			if(old_text.IsEmpty()) {
				content = new_text;
				result = "File created successfully: " + path;
			}
			else {
				int pos = content.Find(old_text);
				if(pos < 0)
					ok = false;
				else {
					content = content.Left(pos) + new_text + content.Mid(pos + old_text.GetLength());
					result = "File edited successfully: " + path;
				}
			}
		}
		if(ok)
			ok = ::lseek(fd, 0, SEEK_SET) >= 0 && ::ftruncate(fd, 0) == 0 && WriteTeamFd(fd, content);
		::close(fd);
		if(!ok) {
			if(!IsNull(args["content"]))
				return "Error: failed to write file: " + path;
			if(!String(args["old_string"]).IsEmpty())
				return "Error: old_string not found in file: " + path;
			return "Error: could not read or edit file: " + path;
		}
		return result;
#else
		return "Error: Agent Team file access requires a supported workspace sandbox.";
#endif
	}
};

class AgentTeamListDirTool : public ListDirTool {
	std::shared_ptr<AgentTeamWorkspace> workspace_;

public:
	explicit AgentTeamListDirTool(std::shared_ptr<AgentTeamWorkspace> workspace)
		: workspace_(pick(workspace)) {}

	Value Execute(const ValueMap& args, const String&) const override
	{
#ifdef PLATFORM_LINUX
		String path = args["path"];
		if(path.IsEmpty())
			path = ".";
		String error;
		int fd = workspace_ ? workspace_->OpenRelative(path, O_RDONLY | O_DIRECTORY, 0, error) : -1;
		if(fd < 0)
			return workspace_ ? error : "Error: Agent Team workspace is unavailable.";
		DIR* directory = ::fdopendir(fd);
		if(!directory) {
			::close(fd);
			return "Error: directory cannot be listed inside the Agent Team workspace: " + path;
		}
		Vector<String> entries;
		for(struct dirent* item = ::readdir(directory); item; item = ::readdir(directory)) {
			String name = item->d_name;
			if(name.IsEmpty() || name == "." || name == "..")
				continue;
			String child = path == "." ? name : AppendFileName(path, name);
			String child_error;
			int child_fd = workspace_->OpenRelative(child, O_RDONLY | O_DIRECTORY, 0, child_error);
			bool is_directory = child_fd >= 0;
			if(child_fd >= 0)
				::close(child_fd);
			entries.Add(name + (is_directory ? "/" : ""));
		}
		::closedir(directory);
		Sort(entries);
		StringBuffer result;
		for(const String& name : entries)
			result << name << "\n";
		return String(result);
#else
		return "Error: Agent Team file access requires a supported workspace sandbox.";
#endif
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
	auto team_workspace = std::make_shared<AgentTeamWorkspace>();
#ifdef PLATFORM_LINUX
	String workspace_error;
	if(!team_workspace->Open(config.workspace_dir, workspace_error)) {
		SetStatus(result, workspace_error);
		return result;
	}
#endif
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
		worker.AddTool(new AgentTeamFileReadTool(team_workspace));
		worker.AddTool(new AgentTeamFileWriteTool(team_workspace));
		worker.AddTool(new AgentTeamFileEditTool(team_workspace));
		worker.AddTool(new AgentTeamListDirTool(team_workspace));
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
