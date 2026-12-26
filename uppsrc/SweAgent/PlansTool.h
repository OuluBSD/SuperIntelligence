#ifndef _SweAgent_PlansTool_h_
#define _SweAgent_PlansTool_h_

// Native Plans task/todo tools (Seppo, SuperIntelligence task 5): agents drive the
// Manager store through these instead of shelling out to ~/bin/mgr. Reads never
// need approval; writes go through the approval gate like file_write does. The
// Plans root comes from the manager configuration (SweMemoryStore::PlansRoot, so
// SWEAGENT_PLANS_ROOT and SetRootOverride isolate tests too).

class PlansTasksTool : public Tool {
public:
	virtual String GetName() const override { return "plans_tasks"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	// Read-only listing and detail; no approval needed.
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
	// Dispatch-time session context: the thread's project tag wins over the
	// workspace heuristic when 'project' is omitted.
	void SetSessionContext(const ToolSessionContext& ctx) override { session_ctx = ctx; }
	ToolSessionContext session_ctx;
};

class PlansTaskSetTool : public Tool {
public:
	virtual String GetName() const override { return "plans_task_set"; }
	virtual Vector<String> GetAliases() const override;
	virtual bool NeedsApproval() const override { return true; }
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
	void SetSessionContext(const ToolSessionContext& ctx) override { session_ctx = ctx; }
	ToolSessionContext session_ctx;
};

#endif