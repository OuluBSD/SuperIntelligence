#ifndef _SweAgent_Tool_h_
#define _SweAgent_Tool_h_

// Per-dispatch session context for scope-aware tools (memory, plans). The Agent
// fills it from its config before every tool call; the base hook is a no-op so
// only tools that care override SetSessionContext.
struct ToolSessionContext : Moveable<ToolSessionContext> {
	String project_tag;           // the thread's #project tag (raw text, may be empty)
	bool   hide_personal = false;  // mirrors AgentConfig.hide_personal_memory
	String session_id;            // dispatching session's id (board tools sign with it)
};

class Tool : public Moveable<Tool> {
public:
	virtual ~Tool() {}

	virtual String GetName() const = 0;
	virtual Vector<String> GetAliases() const { return Vector<String>(); }
	virtual String GetDescription() const = 0;
	virtual ValueMap GetParametersSchema() const = 0;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const = 0;
	// Called by the Agent right before Execute with the current session context.
	virtual void SetSessionContext(const ToolSessionContext& ctx) {}
	// True for tools that run commands or change files. A host that installs
	// Agent::WhenApproveTool is asked before each call of such a tool.
	virtual bool NeedsApproval() const { return false; }
	virtual Value ExecuteCancellable(const ValueMap& args, const String& workspace_dir,
	                                std::atomic<bool>* cancel) const {
		if(cancel && cancel->load())
			return "Error: tool cancelled before execution.";
		return Execute(args, workspace_dir);
	}
};

// OpenRouter shell tool (alias: bash)
class ShellTool : public Tool {
public:
	int timeout_seconds = 0;
	Vector<String> environment;
	void SetEnvironment(const String& name, const String& value);
	virtual String GetName() const override { return "shell"; }
	virtual Vector<String> GetAliases() const override;
	virtual bool NeedsApproval() const override { return true; }
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
	virtual Value ExecuteCancellable(const ValueMap& args, const String& workspace_dir,
	                                std::atomic<bool>* cancel) const override;
};
typedef ShellTool BashTool;

// Serial/console bridge (Seppo, 2026-12-30): reads from and writes to the session's attached
// tty -- a UNIX socket ("/home/sblo/freebsd-serial.sock") or a character device (/dev/tty*).
// The TtyChannel belongs to the runtime session (one per AgentSessionInfo::tty_endpoint);
// until an endpoint is attached (ctrl+p -> "TTY attach", /tty, or --tty at launch) calls get
// a plain "not attached" result instead of failing obscurely. Approval-gated like shell.
class TtyTool : public Tool {
public:
	TtyChannel* channel = nullptr; // owned by the runtime session; set at registration
	virtual String GetName() const override { return "tty"; }
	virtual Vector<String> GetAliases() const override;
	virtual bool NeedsApproval() const override { return true; }
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};

// The operator questionnaire (Seppo 2026-12-30): the model asks through this tool instead of
// writing choice lists into its reply. An ask carries ONE OR MORE questions (Seppo 2026-12-31:
// batch related decisions so the operator can switch between them and review an overview before
// submitting); a single-question ask still returns its answer verbatim. on_ask is installed by
// the session runtime at registration -- texts/options are parallel vectors (each options entry
// itself newline-joined, empty = free-form) -- and it publishes the batch to the operator
// channel, blocking until every question is answered or the session stops. Empty = no operator
// channel attached; every call then reports that. Not approval-gated: answering IS the
// interaction.
class AskQuestionTool : public Tool {
public:
	Function<String(const Vector<String>& texts, const Vector<String>& options)> on_ask;
	virtual String GetName() const override { return "ask_question"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};

// OpenRouter file_read tool (alias: view)
class FileReadTool : public Tool {
public:
	virtual String GetName() const override { return "file_read"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};
typedef FileReadTool ViewFileTool;

// OpenRouter file_write tool (alias: write)
class FileWriteTool : public Tool {
public:
	virtual String GetName() const override { return "file_write"; }
	virtual Vector<String> GetAliases() const override;
	virtual bool NeedsApproval() const override { return true; }
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};

// OpenRouter file_edit tool (alias: edit)
class FileEditTool : public Tool {
public:
	virtual String GetName() const override { return "file_edit"; }
	virtual Vector<String> GetAliases() const override;
	virtual bool NeedsApproval() const override { return true; }
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};
typedef FileEditTool EditFileTool;

// OpenRouter list_dir tool (alias: ls)
class ListDirTool : public Tool {
public:
	virtual String GetName() const override { return "list_dir"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};

#endif
