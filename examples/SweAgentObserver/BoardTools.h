#ifndef _SweAgentObserver_BoardTools_h_
#define _SweAgentObserver_BoardTools_h_

#include <SweAgent/SweAgent.h>

NAMESPACE_UPP

// Task 11 B1 sandbox proof tools: a memory_save front that announces writes on
// the shared ContextBoard before letting them through, plus the matching
// board_release closer. This is the advisory tier ONLY -- enforcement moves
// into the real gate in B2; here the consultation lives beside the tool so the
// dual-run methodology can measure collision prevention itself. The claim stays
// open after a successful save (no implicit release) so the contention window
// spans whole conversations, exactly what two interleaved agents produce.

class BoardAwareSaveTool : public Tool {
public:
	BoardAwareSaveTool(ContextBoard* board, String actor, bool consult)
		: board(board), actor(std::move(actor)), consult(consult) {}

	virtual String GetName() const override { return inner.GetName(); }
	virtual Vector<String> GetAliases() const override { return inner.GetAliases(); }
	virtual String GetDescription() const override { return inner.GetDescription(); }
	virtual ValueMap GetParametersSchema() const override { return inner.GetParametersSchema(); }

	virtual void SetSessionContext(const ToolSessionContext& ctx) override {
		session_ctx = ctx;
		inner.SetSessionContext(ctx);
	}

	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override {
		String title = TrimBoth(AsString(args["title"]));
		if(!consult || !board || title.IsEmpty())
			return inner.Execute(args, workspace_dir);
		// Area granularity: the record title stands for its context area. Scope
		// resolution happens inside the save itself; both contenders target the
		// same title here, so title-level overlap is the honest signal.
		String error;
		ContextBoard::Verdict v =
			board->AnnounceWrite(actor, "memory/" + title, Vector<String>(), 0.9, 600, error);
		if(v.kind == ContextBoard::VerdictKind::YIELD)
			return Format("Refused: the context board shows '%s' holding an open write claim on "
			              "'%s'. This save was deferred by the board -- retry after they release.",
			              ~v.holder, ~title);
		// Accepted: hand through and KEEP the claim open until board_release closes it.
		return inner.Execute(args, workspace_dir);
	}

	void SetIncludePersonal(bool v) { inner.SetIncludePersonal(v); }

private:
	mutable MemorySaveTool inner;
	ContextBoard* board;
	String actor;
	bool   consult;
	ToolSessionContext session_ctx;
};

// Named Obs* because task 10 O2b added a library-side BoardReleaseTool in
// uppsrc/SweAgent/BoardTool.h; this harness copy keeps its own constructor shape.
class ObsBoardReleaseTool : public Tool {
public:
	ObsBoardReleaseTool(ContextBoard* board, String actor, bool active)
		: board(board), actor(std::move(actor)), active(active) {}

	virtual String GetName() const override { return "board_release"; }
	virtual String GetDescription() const override {
		return "Close this agent's open context-board claim on a memory record.";
	}
	virtual ValueMap GetParametersSchema() const override {
		ValueMap schema;
		ValueMap p;
		p.Add("type", "string");
		p.Add("description", "record title whose claim closes");
		schema.Add("title", p);
		return schema;
	}

	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override {
		String title = TrimBoth(AsString(args["title"]));
		if(!active || !board || title.IsEmpty())
			return "Nothing to release: the context board is not consulted in this run.";
		String error;
		board->Release(actor, "memory/" + title, true, error);
		return error.IsEmpty() ? Format("Closed the board claim on '%s'.", ~title)
		                       : Format("Error: %s", ~error);
	}

private:
	ContextBoard* board;
	String actor;
	bool   active;
};

END_UPP_NAMESPACE

#endif