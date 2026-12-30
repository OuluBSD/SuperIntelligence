#ifndef _SweAgent_ApprovalPolicy_h_
#define _SweAgent_ApprovalPolicy_h_

// The user's decision on a tool call that needs approval (Tool::NeedsApproval).
enum class AgentToolDecision { DENY, APPROVE_ONCE, APPROVE_FOR_SESSION };

// The approval policy every frontend's gate (Agent::WhenApproveTool) applies, so the
// TUI's AgentSessionRuntime (APPROVED_TOOLS) and SweAgentCli decide the same way:
// AgentConfig::mode "yolo" runs without asking (Agent::ApprovalRequired), a tool
// approved for the session runs without asking again, anything else asks, and only
// APPROVE_ONCE / APPROVE_FOR_SESSION run the call. Not thread safe: the owner locks.
class ToolApprovalPolicy {
public:
	// True: run the call without asking.
	bool IsPreApproved(const String& mode, const String& tool) const;
	// Records the decision for `tool`; true = run the call.
	bool Decide(const String& tool, AgentToolDecision decision);
	bool IsApprovedForSession(const String& tool) const { return approved_tools.Find(tool) >= 0; }
	void Clear()                                        { approved_tools.Clear(); }
	// Seeds the remembered decisions from a restored session (AgentSessionInfo::approved_tools),
	// so a tool approved "for the session" keeps not asking after a daemon restart or resume.
	void Adopt(const Vector<String>& tools) {
		for(const String& t : tools)
			if(!t.IsEmpty() && approved_tools.Find(t) < 0)
				approved_tools.Add(t);
	}

	// What the call would do, for a prompt: the shell command, or the file path of a file tool.
	static String Summary(const ValueMap& args);

private:
	Index<String> approved_tools; // APPROVE_FOR_SESSION, by tool name
};

#endif
