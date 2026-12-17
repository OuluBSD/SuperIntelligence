#include "SweAgent.h"
#ifdef PLATFORM_LINUX
#include <signal.h>
#endif

NAMESPACE_UPP

namespace {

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

		Vector<String> shell_args;
		shell_args.Add("-c");
		shell_args.Add(command);
		LocalProcess process;
		const char *cwd = workspace_dir.IsEmpty() ? NULL : ~workspace_dir;
#ifdef PLATFORM_LINUX
		Vector<String> setsid_args;
		setsid_args.Add("bash");
		setsid_args.Add("-c");
		setsid_args.Add(command);
		if(!process.Start("setsid", setsid_args, NULL, cwd))
#else
		if(!process.Start("bash", shell_args, NULL, cwd))
#endif
			return "Error: failed to start shell.";

		int pid = 0;
#ifdef PLATFORM_LINUX
		pid = process.GetPid();
#endif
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
		worker.AddTool(new FileReadTool);
		worker.AddTool(new FileWriteTool);
		worker.AddTool(new FileEditTool);
		worker.AddTool(new ListDirTool);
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
