#ifndef _SweAgent_AgentCli_h_
#define _SweAgent_AgentCli_h_

// A console frontend's tool approval gate (Agent::WhenApproveTool), with the shared
// ToolApprovalPolicy and AgentConfig::mode semantics of AgentSessionRuntime's APPROVED_TOOLS:
// mode "yolo" runs without asking; otherwise each call of a tool that NeedsApproval() asks
// deny / approve once / approve for the session. No answer (EOF, interrupt, empty line) or an
// unknown answer denies. Without a terminal (interactive = false) the call is denied without
// asking. Session approvals end when AgentConfig::session_id changes (/new, /session).
// Approve runs on the agent's thread; the frontend supplies the console I/O.
class ConsoleToolApproval {
public:
	// Reads one answer line; false = no answer (EOF or interrupted).
	Function<bool(String& answer)> WhenReadAnswer;
	// Writes the prompt and the outcome.
	Function<void(const String& text)> WhenWrite;
	bool interactive = true;

	void Install(Agent& agent);
	bool Approve(const AgentConfig& config, const ToolCall& call, const ValueMap& args);
	int  Prompts() const { return prompts; }

	// "d"/"n"/"no"/"deny", "o"/"y"/"yes"/"once", "s"/"a"/"always"/"session"; false = not an answer.
	static bool   ParseAnswer(const String& answer, AgentToolDecision& decision);
	static String PromptText(const ToolCall& call, const ValueMap& args, const String& directory);

private:
	void Write(const String& text) { if(WhenWrite) WhenWrite(text); }

	ToolApprovalPolicy policy;
	String policy_session;
	int prompts = 0;
};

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
