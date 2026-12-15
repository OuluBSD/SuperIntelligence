#include "SweAgent.h"

NAMESPACE_UPP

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
		worker.AddTool(new ShellTool);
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
