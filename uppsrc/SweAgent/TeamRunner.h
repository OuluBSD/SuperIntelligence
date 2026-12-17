struct AgentTeamTodo : Moveable<AgentTeamTodo> {
	String id;
	String title;
	String task;
	String role;
	String status;

	void Jsonize(JsonIO& io) {
		io("id", id)("title", title)("task", task)("role", role)("status", status);
	}
};

struct AgentTeamConfig {
	String goal;
	String workspace_dir;
	String model_name;
	int planner_max_steps = 3;
	int worker_max_steps = 10;
	int max_run_seconds = 600;
	int tool_timeout_seconds = 45;
};

struct AgentTeamResult {
	bool success = false;
	String status;
	Vector<AgentTeamTodo> todos;
};

// Plans at most three tasks, then runs their agents sequentially in one workspace.
class AgentTeamRunner {
public:
	LlmProvider *provider = nullptr;

	Event<const String&, const String&, const String&, const Conversation&> WhenAgent;
	Event<const Vector<AgentTeamTodo>&> WhenPlan;
	Event<int, const AgentTeamTodo&> WhenTodo;
	Event<const String&> WhenStatus;

	AgentTeamResult Run(const AgentTeamConfig& config, Function<bool()> cancel_requested);

private:
	bool Stopped(const AgentTeamConfig& config, int64 started, const Function<bool()>& cancel_requested,
	             AgentTeamResult& result);
	void SetStatus(AgentTeamResult& result, const String& status);
};
