#include "SweAgent.h"
#include "BoardTool.h"

NAMESPACE_UPP

namespace {

// One ContextBoard per CALL, never cached: the class is single-threaded by design
// (task 11) and daemon-mode workers each have their own process anyway -- a shared
// global would need locking AND leak-free teardown for no real gain (replays stay
// cheap: unchanged journals cost one read plus a byte-compare, and prunes bound
// the journal). Constructed against the Plans root like the handoff prescribes.
ContextBoard *BoardFor(String& error) {
	String root = SweMemoryStore::PlansRoot();
	if(root.IsEmpty()) {
		error = "no Plans root is configured; the context board lives under it "
		        "(mgr config set root <path>, or SWEAGENT_PLANS_ROOT)";
		return nullptr;
	}
	return new ContextBoard(root); // owned by the caller; deleted before every return
}

// Caller identity: the explicit parameter wins, else the dispatching session's id.
String ResolveAgent(const ValueMap& args, const ToolSessionContext& ctx, String& error) {
	String agent = TrimBoth(AsString(args["agent"]));
	if(agent.IsEmpty())
		agent = TrimBoth(ctx.session_id);
	if(agent.IsEmpty()) {
		error = "no caller identity: pass 'agent' (the dispatching session has none)";
		return String();
	}
	return agent;
}

Vector<String> SplitList(const String& text) {
	Vector<String> out;
	int start = 0;
	while(start <= text.GetCount()) {
		int comma = text.Find(",", start);
		String piece = comma >= 0 ? text.Mid(start, comma - start) : text.Mid(start);
		start = comma >= 0 ? comma + 1 : text.GetCount() + 1;
		TrimBoth(piece);
		if(!piece.IsEmpty())
			out.Add(piece);
	}
	return out;
}

}

// ---- board_consult --------------------------------------------------------------------

Vector<String> BoardConsultTool::GetAliases() const {
	Vector<String> a;
	a.Add("board_check");
	return a;
}

String BoardConsultTool::GetDescription() const {
	return "Check the shared context board before acting: who holds an area, since when, until when, "
	       "and what they have touched. Parameters: area (string, required: repo-relative path or prefix, "
	       "optionally 'path:L12-L40'), op (string, optional: 'read' (default; never fences) or 'write' "
	       "(answers as a write would, appends nothing)), agent (string, optional: defaults to this "
	       "session's id). Read-only.";
}

ValueMap BoardConsultTool::GetParametersSchema() const {
	ValueMap properties;
	ValueMap area_p;
	area_p.Add("type", "string");
	area_p.Add("description", "The context area to check (path, prefix, or path:L12-L40).");
	properties.Add("area", area_p);
	ValueMap op_p;
	op_p.Add("type", "string");
	op_p.Add("description", "'read' (default) or 'write'.");
	properties.Add("op", op_p);
	ValueMap agent_p;
	agent_p.Add("type", "string");
	agent_p.Add("description", "Caller id; defaults to the session's own id.");
	properties.Add("agent", agent_p);
	ValueArray required;
	required.Add("area");
	ValueMap schema;
	schema.Add("type", "object");
	schema.Add("properties", properties);
	schema.Add("required", required);
	return schema;
}

Value BoardConsultTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String error;
	String agent = ResolveAgent(args, session_ctx, error);
	if(agent.IsEmpty())
		return "Error: " + error + ".";
	String area = TrimBoth(AsString(args["area"]));
	if(area.IsEmpty())
		return "Error: missing required parameter 'area'.";
	String op = TrimBoth(AsString(args["op"]));
	if(op.IsEmpty())
		op = "read";
	if(op != "read" && op != "write")
		return "Error: op must be 'read' or 'write'.";
	ContextBoard *board = BoardFor(error);
	if(!board)
		return "Error: " + error + ".";
	std::unique_ptr<ContextBoard> owner(board); // freed on every return path
	String berr;
	ContextBoard::Verdict v = board->Consult(agent, area, op, berr);
	if(!berr.IsEmpty())
		return "Error: " + berr + ".";
	StringBuffer sb;
	if(v.kind == ContextBoard::VerdictKind::PROCEED) {
		sb << Format("PROCEED (%s)\n", op);
		if(v.contended)
			sb << "Contended live claims overlap this area, but " << op << "s proceed.\n";
		else
			sb << "No live claims overlap.\n";
	}
	else {
		sb << Format("YIELD: '%s' holds %s since %lld; claim expires %lld without heartbeats.\n",
		              agent, v.holder_area, (long long)v.holder_since,
		              (long long)v.expires);
		sb << Format("Holder: %s\n", v.holder);
		if(!v.holder_touch.IsEmpty()) {
			sb << "Latest published touches:\n";
			for(int i = 0; i < v.holder_touch.GetCount(); i++)
				sb << Format("  %s\n", v.holder_touch[i]);
		}
		sb << "Stand down: retry later with jitter, or pick another area.\n";
	}
	return String(sb);
}

// ---- board_claim ----------------------------------------------------------------------

Vector<String> BoardClaimTool::GetAliases() const {
	Vector<String> a;
	a.Add("board_announce");
	return a;
}

String BoardClaimTool::GetDescription() const {
	return "Announce intent to write a context area on the shared board (FIFO: overlapping writes yield "
	       "to the OLDEST live claim). Parameters: area (string, required), ttl (number, optional seconds "
	       "of silence after which the claim dies; default 300), touch (string, optional comma-separated "
	       "lines/symbols touched so far -- the progress ledger others see), agent (string, optional: "
	       "defaults to this session's id). PROCEED means you hold the area until you release it or the TTL "
	       "lapses; YIELD settles your attempt immediately -- stand down and retry later or choose another "
	       "area. Re-announcing the same area refreshes your claim. Advisory journal append only.";
}

ValueMap BoardClaimTool::GetParametersSchema() const {
	ValueMap properties;
	ValueMap area_p;
	area_p.Add("type", "string");
	area_p.Add("description", "The context area to claim (path, prefix, or path:L12-L40).");
	properties.Add("area", area_p);
	ValueMap ttl_p;
	ttl_p.Add("type", "number");
	ttl_p.Add("description", "Claim lifetime in seconds of silence (default 300).");
	properties.Add("ttl", ttl_p);
	ValueMap touch_p;
	touch_p.Add("type", "string");
	touch_p.Add("description", "Comma-separated lines/symbols touched so far (progress ledger).");
	properties.Add("touch", touch_p);
	ValueMap agent_p;
	agent_p.Add("type", "string");
	agent_p.Add("description", "Caller id; defaults to the session's own id.");
	properties.Add("agent", agent_p);
	ValueArray required;
	required.Add("area");
	ValueMap schema;
	schema.Add("type", "object");
	schema.Add("properties", properties);
	schema.Add("required", required);
	return schema;
}

Value BoardClaimTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String error;
	String agent = ResolveAgent(args, session_ctx, error);
	if(agent.IsEmpty())
		return "Error: " + error + ".";
	String area = TrimBoth(AsString(args["area"]));
	if(area.IsEmpty())
		return "Error: missing required parameter 'area'.";
	// ScanInt, never a raw Value cast: models routinely send numbers as strings and
	// strictly-typed Values throw on mismatched conversions.
	int ttl = IsNull(args["ttl"]) ? 300 : ScanInt(AsString(args["ttl"]));
	if(ttl < 5 || ttl > 86400)
		ttl = 300;
	Vector<String> touch = SplitList(AsString(args["touch"]));
	ContextBoard *board = BoardFor(error);
	if(!board)
		return "Error: " + error + ".";
	std::unique_ptr<ContextBoard> owner(board); // freed on every return path
	String berr;
	// pick(): AnnounceWrite takes its Vector by value and staged copies are deleted.
	ContextBoard::Verdict v = board->AnnounceWrite(agent, area, pick(touch), 0.5, ttl, berr);
	if(!berr.IsEmpty())
		return "Error: " + berr + ".";
	if(v.kind == ContextBoard::VerdictKind::PROCEED) {
		int epoch = board->AreaEpoch(ContextBoard::NormalizeArea(area));
		return Format("PROCEED: you hold '%s' until board_release or the TTL lapses "
		              "(%d s; fencing epoch %d). Take the epoch now and re-check it before "
		              "landing work; record progress with touch lines via re-announcing.",
		              area, ttl, epoch);
	}
	StringBuffer sb;
	sb << Format("YIELD: '%s' already holds %s (since %lld, expires %lld).\n", agent,
	              v.holder_area, (long long)v.holder_since, (long long)v.expires);
	sb << Format("Holder: %s\n", v.holder);
	if(!v.holder_touch.IsEmpty()) {
		sb << "Their latest touches:\n";
		for(int i = 0; i < v.holder_touch.GetCount(); i++)
			sb << Format("  %s\n", v.holder_touch[i]);
	}
	sb << "Your attempt settled itself (no lingering fence). Retry later with jitter, "
	      "or pick another area.";
	return String(sb);
}

// ---- board_release --------------------------------------------------------------------

Vector<String> BoardReleaseTool::GetAliases() const {
	Vector<String> a;
	a.Add("board_settle");
	return a;
}

String BoardReleaseTool::GetDescription() const {
	return "Settle your context-board claim: outcome='commit' (default) records commit_ok (the work "
	       "landed), outcome='abandon' records abandon (released untouched). Parameters: area (string, "
	       "required), outcome (string, optional: 'commit' or 'abandon'), agent (string, optional: defaults "
	       "to this session's id). Every settlement bumps the area's fencing epoch.";
}

ValueMap BoardReleaseTool::GetParametersSchema() const {
	ValueMap properties;
	ValueMap area_p;
	area_p.Add("type", "string");
	area_p.Add("description", "The claimed context area.");
	properties.Add("area", area_p);
	ValueMap outcome_p;
	outcome_p.Add("type", "string");
	outcome_p.Add("description", "'commit' (default) or 'abandon'.");
	properties.Add("outcome", outcome_p);
	ValueMap agent_p;
	agent_p.Add("type", "string");
	agent_p.Add("description", "Caller id; defaults to the session's own id.");
	properties.Add("agent", agent_p);
	ValueArray required;
	required.Add("area");
	ValueMap schema;
	schema.Add("type", "object");
	schema.Add("properties", properties);
	schema.Add("required", required);
	return schema;
}

Value BoardReleaseTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String error;
	String agent = ResolveAgent(args, session_ctx, error);
	if(agent.IsEmpty())
		return "Error: " + error + ".";
	String area = TrimBoth(AsString(args["area"]));
	if(area.IsEmpty())
		return "Error: missing required parameter 'area'.";
	String outcome = ToLower(TrimBoth(AsString(args["outcome"])));
	if(outcome.IsEmpty())
		outcome = "commit";
	if(outcome != "commit" && outcome != "abandon")
		return "Error: outcome must be 'commit' or 'abandon'.";
	bool committed = outcome == "commit";
	ContextBoard *board = BoardFor(error);
	if(!board)
		return "Error: " + error + ".";
	std::unique_ptr<ContextBoard> owner(board); // freed on every return path
	String berr;
	if(!board->Release(agent, area, committed, berr))
		return "Error: " + berr + ".";
	return committed ? Format("Released '%s' as commit_ok; the area's fencing epoch advanced.", area)
	               : Format("Released '%s' as abandon (untouched).", area);
}

END_UPP_NAMESPACE