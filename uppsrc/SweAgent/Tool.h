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
