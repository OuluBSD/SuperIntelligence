#ifndef _SweAgent_AgentCli_h_
#define _SweAgent_AgentCli_h_

class AgentCli {
public:
	AgentCli();

	void SetAgent(Agent* agent);
	void StartNewChat();
	void CancelTask();
	void SetLiveOutput(bool live) { live_output = live; }
	bool LastTaskStreamed() const { return was_task_streamed; }
	bool SetTheme(const String& name);
	String HandleLine(const String& line);
	int AuthStage() const { return auth_stage; }
	String RunTask(const String& task);
	bool ShouldQuit() const;
	void ResetQuit();
	String LastOutput() const;
	Vector<String> GetCommandNames() const;

private:
	void ConnectEvents();
	String MdInline(const String& text) const;
	String RenderMarkdown(const String& md) const;
	void EnsureSession();
	void FlushThought();
	String ThemeWrap(const char* code, const String& s) const;
	String AuthWizardStep(const String& line);
	String ModelMenuStep(const String& line);
	String ApplyModelFilter(const String& expr);
	String CmdAuth(const Vector<String>& a);
	String CmdAuthStatus(const Vector<String>& a);
	String CmdModels(const Vector<String>& a);
	String CmdModel(const Vector<String>& a);
	String CmdHelp(const Vector<String>& a);
	String CmdStats(const Vector<String>& a);
	String CmdTodos(const Vector<String>& a);
	String CmdMemory(const Vector<String>& a);
	String CmdSkills(const Vector<String>& a);
	String CmdSkill(const Vector<String>& a);
	String CmdSession(const Vector<String>& a);
	String CmdSessions(const Vector<String>& a);
	String CmdRewind(const Vector<String>& a);
	String CmdFork(const Vector<String>& a);
	String CmdExport(const Vector<String>& a);
	String CmdUsage(const Vector<String>& a);
	String CmdCron(const Vector<String>& a);
	String CmdProfile(const Vector<String>& a);
	String CmdProfiles(const Vector<String>& a);
	String CmdTools(const Vector<String>& a);

	String FormatObservation(const String& observation) const;

	Agent* agent;
	bool should_quit;
	String last_output;
	String task_output;
	int auth_stage;
	String auth_pending_key;
	Vector<String> auth_models;
	Vector<String> auth_view;
	bool show_thinking = true;
	bool model_menu = false;
	bool live_output = false;
	bool was_task_streamed = false;
	int theme = 0;
	String pending_thought;
};

#endif
