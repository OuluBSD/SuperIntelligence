#ifndef _SweAgent_BoardTool_h_
#define _SweAgent_BoardTool_h_

// Header-contract note: like its siblings, this file is included from INSIDE
// SweAgent.h's NAMESPACE_UPP block -- it must not open its own namespace. The
// Manager umbrella stays out of this header; the board needs only ContextBoard
// plus the Plans root resolution (MemoryTool.h), both package-local.

// Task 10 O2b: the context board as first-class AGENT tools (design:
// docs/swarm-orchestration-design.md, O2 "board consultation as agent tools").
// Workers consult before acting and claim/release around writes through these,
// so push/pull duality has a pull end for the board itself. The journal lives
// under the Plans root (<root>/.sweagent-board/board.jsonl), same resolution as
// the plans tools -- SWEAGENT_PLANS_ROOT isolates tests too.
//
// Identity: every call signs with the 'agent' parameter when given, else the
// session id from the dispatch context. Verdicts are deterministic (oldest live
// claim wins); confidence never changes a verdict (task 11 Q3).

class BoardConsultTool : public Tool {
public:
	virtual String GetName() const override { return "board_consult"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	// Read-only: never fences, appends nothing.
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
	void SetSessionContext(const ToolSessionContext& ctx) override { session_ctx = ctx; }
	ToolSessionContext session_ctx;
};

class BoardClaimTool : public Tool {
public:
	virtual String GetName() const override { return "board_claim"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	// AnnounceWrite: PROCEED means the caller holds the area until release or TTL
	// lapse; YIELD settles the attempt with an immediate abandon (no lingering fence).
	// Advisory journal append only -- no approval gate, like board reads.
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
	void SetSessionContext(const ToolSessionContext& ctx) override { session_ctx = ctx; }
	ToolSessionContext session_ctx;
};

class BoardReleaseTool : public Tool {
public:
	virtual String GetName() const override { return "board_release"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	// Settle the exchange: committed=true -> commit_ok, false -> abandon.
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
	void SetSessionContext(const ToolSessionContext& ctx) override { session_ctx = ctx; }
	ToolSessionContext session_ctx;
};

#endif