#include "Ctrl.h"

NAMESPACE_UPP

AgentTeamThread::AgentTeamThread(VfsValue& n) : VfsValueExt(n)
{
	LoadFromNode();
}

void AgentTeamThread::SyncToNode()
{
	AgentTeamData data;
	data.goal = goal;
	data.workspace_dir = workspace_dir;
	data.model_name = model_name;
	data.max_run_seconds = max_run_seconds;
	data.max_steps = max_steps;
	data.state.status = state.status;
	data.state.todos = clone(state.todos);
	data.state.agents = clone(state.agents);
	// VfsTreeApp workspace JSON persists VfsValue.value rather than its extension payload.
	val.value = StoreAsJson(data);
}

void AgentTeamThread::LoadFromNode()
{
	if(!IsString(val.value))
		return;
	AgentTeamData data;
	if(!LoadFromJson(data, AsString(val.value)))
		return;
	goal = data.goal;
	workspace_dir = data.workspace_dir;
	model_name = data.model_name;
	max_run_seconds = data.max_run_seconds;
	max_steps = data.max_steps;
	state.status = data.state.status;
	state.todos = pick(data.state.todos);
	state.agents = pick(data.state.agents);
}

void AgentTeamThread::Visit(Vis& v)
{
	String state_json;
	if(v.IsStoring())
		state_json = StoreAsJson(state);
	v("goal", goal)
	 ("workspace_dir", workspace_dir)
	 ("model_name", model_name)
	 ("max_run_seconds", max_run_seconds)
	 ("max_steps", max_steps)
	 ("state", state_json);
	if(v.IsLoading()) {
		state = AgentTeamState();
		if(state_json.GetCount())
			LoadFromJson(state, ~state_json);
		SyncToNode();
	}
}

AgentTeamCtrl::AgentTeamCtrl()
{
	CtrlLayout(*this);
	dashboard_host.Add(dashboard.SizePos());
	todos.AddColumn(t_("Task"), 4);
	todos.AddColumn(t_("Role"), 2);
	todos.AddColumn(t_("Status"), 2);
	max_run_seconds.MinMax(30, 3600);
	max_run_seconds.SetData(600);
	max_steps.MinMax(1, 50);
	max_steps.SetData(10);
	workspace_dir.SetData(".");
	stop.Disable();
	start.WhenAction = THISBACK(StartRun);
	stop.WhenAction = THISBACK(StopRun);
	goal.WhenAction = THISBACK(SyncToThread);
	workspace_dir.WhenAction = THISBACK(SyncToThread);
	max_run_seconds.WhenAction = THISBACK(SyncToThread);
	max_steps.WhenAction = THISBACK(SyncToThread);
	jobs.SetPoster([](Function<void()> callback) { UPP::PostCallback(pick(callback)); });
	SetStatus("Idle");
}

AgentTeamCtrl::~AgentTeamCtrl()
{
	alive->store(false);
	if(stop_requested)
		stop_requested->store(true);
	jobs.Shutdown(30000);
}

void AgentTeamCtrl::Paint(Draw& draw)
{
	draw.DrawRect(GetSize(), SColorFace());
}

std::shared_ptr<LlmProvider> AgentTeamCtrl::ResolveProvider(String& model_name, String& error)
{
	AiProvider *configured = AiManager().GetDefaultProvider();
	if(!configured) {
		error = "Select a default provider in AI Accounts & Providers";
		return nullptr;
	}
	String api_key = ExpandValueRefs(configured->api_key, SecretLookup());
	if(api_key.IsEmpty())
		api_key = GetEnv("OPENROUTER_API_KEY");
	if(api_key.IsEmpty()) {
		error = "The default provider has no API key configured";
		return nullptr;
	}
	auto provider = std::make_shared<OpenAiCompatibleProvider>();
	provider->api_key = api_key;
	provider->endpoint = configured->GetChatEndpoint();
	provider->timeout_secs = 30;
	model_name = configured->model;
	return provider;
}

bool AgentTeamCtrl::ConfirmWorkspace(const String& workspace)
{
	return PromptYesNo(Format("The Planner and workers can run shell and file tools in:\n\n%s\n\nStart the team?",
	                          workspace));
}

void AgentTeamCtrl::Data()
{
	if(!ext)
		return;
	AgentTeamThread& team = GetExt<AgentTeamThread>();
	goal.SetData(team.goal);
	workspace_dir.SetData(team.workspace_dir);
	max_run_seconds.SetData(team.max_run_seconds);
	max_steps.SetData(team.max_steps);
	dashboard.ClearAgents();
	for(const AgentTeamTranscript& agent : team.state.agents)
		dashboard.SetAgent(agent.id, agent.title, agent.status, agent.conversation);
	RefreshTodos();
	SetStatus(team.state.status.IsEmpty() ? "Idle" : team.state.status);
	UpdateControls();
}

void AgentTeamCtrl::SyncToThread()
{
	if(!ext || running)
		return;
	AgentTeamThread& team = GetExt<AgentTeamThread>();
	team.goal = goal.GetData();
	team.workspace_dir = workspace_dir.GetData();
	team.max_run_seconds = max_run_seconds.GetData();
	team.max_steps = max_steps.GetData();
	team.SyncToNode();
	WhenEditorChange();
}

void AgentTeamCtrl::StartRun()
{
	if(!ext || running || jobs.GetActive())
		return;
	SyncToThread();
	AgentTeamThread& team = GetExt<AgentTeamThread>();
	if(team.goal.IsEmpty()) {
		SetStatus("Enter a goal before starting the team");
		return;
	}
	String workspace = IsFullPath(team.workspace_dir)
	                 ? team.workspace_dir
	                 : AppendFileName(GetCurrentDirectory(), team.workspace_dir);
	workspace = NormalizePath(workspace);
	if(team.workspace_dir.IsEmpty() || !DirectoryExists(workspace)) {
		SetStatus("Choose an existing workspace directory");
		return;
	}
	String model_name = team.model_name;
	String provider_error;
	std::shared_ptr<LlmProvider> provider_instance = ResolveProvider(model_name, provider_error);
	if(!provider_instance) {
		SetStatus(provider_error);
		return;
	}
	if(!ConfirmWorkspace(workspace))
		return;

	AgentTeamConfig config;
	config.goal = team.goal;
	config.workspace_dir = workspace;
	config.model_name = model_name;
	config.worker_max_steps = max_steps.GetData();
	config.max_run_seconds = max_run_seconds.GetData();
	team.model_name = config.model_name;
	team.workspace_dir = workspace;
	workspace_dir.SetData(workspace);
	team.state = AgentTeamState();
	stop_requested = std::make_shared<std::atomic<bool>>(false);
	running = true;
	dashboard.ClearAgents();
	RefreshTodos();
	SetStatus("Starting");
	UpdateControls();
	WhenEditorChange();

	auto guard = alive;
	auto stop = stop_requested;
	auto result = std::make_shared<AgentTeamResult>();
	jobs.Run([=](std::atomic<bool>& jobs_cancel) {
		AgentTeamRunner runner;
		runner.provider = provider_instance.get();
		runner.WhenPlan = [=](const Vector<AgentTeamTodo>& plan) {
			if(!guard->load())
				return;
			auto copy = std::make_shared<Vector<AgentTeamTodo>>(clone(plan));
			UPP::PostCallback([=] {
				if(guard->load())
					ApplyPlan(clone(*copy));
			});
		};
		runner.WhenTodo = [=](int index, const AgentTeamTodo& todo) {
			if(!guard->load())
				return;
			AgentTeamTodo copy = todo;
			UPP::PostCallback([=] {
				if(guard->load())
					ApplyTodo(index, copy);
			});
		};
		runner.WhenAgent = [=](const String& id, const String& title, const String& agent_status,
		                       const Conversation& conversation) {
			if(!guard->load())
				return;
			String id_copy = id;
			String title_copy = title;
			String status_copy = agent_status;
			Conversation snapshot = clone(conversation);
			UPP::PostCallback([=] {
				if(guard->load())
					ApplyAgent(id_copy, title_copy, status_copy, snapshot);
			});
		};
		runner.WhenStatus = [=](const String& status) {
			if(!guard->load())
				return;
			String copy = status;
			UPP::PostCallback([=] {
				if(guard->load())
					SetStatus(copy);
			});
		};
		*result = runner.Run(config, [&] { return jobs_cancel.load() || stop->load(); });
	}, [=] {
		if(!guard->load())
			return;
		ApplyResult(*result);
	});
}

void AgentTeamCtrl::StopRun()
{
	if(!running || !stop_requested)
		return;
	stop_requested->store(true);
	SetStatus("Stop requested; waiting for the active agent operation");
	stop.Disable();
}

void AgentTeamCtrl::UpdateControls()
{
	goal.Enable(!running);
	workspace_dir.Enable(!running);
	max_run_seconds.Enable(!running);
	max_steps.Enable(!running);
	start.Enable(!running);
	stop.Enable(running && stop_requested && !stop_requested->load());
}

void AgentTeamCtrl::RefreshTodos()
{
	todos.SetCount(0);
	if(!ext)
		return;
	const AgentTeamThread& team = GetExt<AgentTeamThread>();
	for(const AgentTeamTodo& todo : team.state.todos)
		todos.Add(todo.title, todo.role, todo.status);
}

void AgentTeamCtrl::SetStatus(const String& text)
{
	status.SetLabel(text);
	if(ext) {
		GetExt<AgentTeamThread>().state.status = text;
		GetExt<AgentTeamThread>().SyncToNode();
		WhenEditorChange();
	}
}

void AgentTeamCtrl::ApplyPlan(Vector<AgentTeamTodo> plan)
{
	if(!ext)
		return;
	GetExt<AgentTeamThread>().state.todos = clone(plan);
	GetExt<AgentTeamThread>().SyncToNode();
	RefreshTodos();
	WhenEditorChange();
}

void AgentTeamCtrl::ApplyTodo(int index, AgentTeamTodo todo)
{
	if(!ext)
		return;
	auto& tasks = GetExt<AgentTeamThread>().state.todos;
	if(index < 0 || index >= tasks.GetCount())
		return;
	tasks[index] = pick(todo);
	GetExt<AgentTeamThread>().SyncToNode();
	RefreshTodos();
	WhenEditorChange();
}

void AgentTeamCtrl::ApplyAgent(String id, String title, String agent_status, Conversation conversation)
{
	if(!ext)
		return;
	AgentTeamState& state = GetExt<AgentTeamThread>().state;
	int index = -1;
	for(int i = 0; i < state.agents.GetCount(); i++)
		if(state.agents[i].id == id) {
			index = i;
			break;
		}
	if(index < 0) {
		index = state.agents.GetCount();
		state.agents.Add();
	}
	AgentTeamTranscript& agent = state.agents[index];
	agent.id = id;
	agent.title = title;
	agent.status = agent_status;
	agent.conversation = pick(conversation);
	GetExt<AgentTeamThread>().SyncToNode();
	dashboard.SetAgent(agent.id, agent.title, agent.status, agent.conversation);
	WhenEditorChange();
}

void AgentTeamCtrl::ApplyResult(const AgentTeamResult& result)
{
	if(!ext)
		return;
	AgentTeamThread& team = GetExt<AgentTeamThread>();
	team.state.todos = clone(result.todos);
	running = false;
	stop_requested.reset();
	RefreshTodos();
	SetStatus(result.status);
	UpdateControls();
}

END_UPP_NAMESPACE
