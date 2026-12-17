#ifndef _SuperIntelligence_Ctrl_AgentTeamComponent_h_
#define _SuperIntelligence_Ctrl_AgentTeamComponent_h_

#include <Vfs/Ctrl/Ctrl.h>
#include <SuperIntelligence/Provider/Provider.h>
#include <SweAgent/SweAgent.h>
#include <SuperIntelligence/ConversationCtrl/ConversationCtrl.h>

NAMESPACE_UPP

struct AgentTeamTranscript : Moveable<AgentTeamTranscript> {
	String id;
	String title;
	String status;
	Conversation conversation;

	void Jsonize(JsonIO& io) {
		io("id", id)("title", title)("status", status)("conversation", conversation);
	}
};

struct AgentTeamState : Moveable<AgentTeamState> {
	String status;
	Vector<AgentTeamTodo> todos;
	Vector<AgentTeamTranscript> agents;

	void Jsonize(JsonIO& io) {
		io("status", status)("todos", todos)("agents", agents);
	}
};

struct AgentTeamData : Moveable<AgentTeamData> {
	String goal;
	String workspace_dir = GetCurrentDirectory();
	String model_name;
	int max_run_seconds = 600;
	int max_steps = 10;
	AgentTeamState state;

	void Jsonize(JsonIO& io) {
		io("goal", goal)("workspace_dir", workspace_dir)("model_name", model_name)
		  ("max_run_seconds", max_run_seconds)("max_steps", max_steps)("state", state);
	}
};

struct AgentTeamThread : VfsValueExt {
	CLASSTYPE(AgentTeamThread)

	String goal;
	String workspace_dir = GetCurrentDirectory();
	String model_name;
	int max_run_seconds = 600;
	int max_steps = 10;
	AgentTeamState state;

	AgentTeamThread(VfsValue& n);
	void Visit(Vis& v) override;
	void SyncToNode();
	void LoadFromNode();
};

class AgentTeamCtrl : public WithAgentTeamLayout<VfsValueExtCtrl> {
public:
	typedef AgentTeamCtrl CLASSNAME;

	AgentTeamCtrl();
	~AgentTeamCtrl() override;
	void Data() override;
	bool IsRunning() const { return running; }
	int GetDashboardCount() const { return dashboard.GetCount(); }
	void Paint(Draw& draw) override;
	void StartRun();
	void StopRun();

protected:
	virtual std::shared_ptr<LlmProvider> ResolveProvider(String& model_name, String& error);
	virtual bool ConfirmWorkspace(const String& workspace);

private:
	AgentDashboardCtrl dashboard;
	BackgroundJobs jobs;
	std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
	std::shared_ptr<std::atomic<bool>> stop_requested;
	bool running = false;

	void SyncToThread();
	void UpdateControls();
	void RefreshTodos();
	void SetStatus(const String& text);
	void ApplyPlan(Vector<AgentTeamTodo> tasks);
	void ApplyTodo(int i, AgentTeamTodo task);
	void ApplyAgent(String id, String title, String agent_status, Conversation conversation);
	void ApplyResult(const AgentTeamResult& result);
};

END_UPP_NAMESPACE

#endif
