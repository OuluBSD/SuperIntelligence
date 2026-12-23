#include "SweAgent.h"

NAMESPACE_UPP

bool ToolApprovalPolicy::IsPreApproved(const String& mode, const String& tool) const
{
	return !Agent::ApprovalRequired(mode) || IsApprovedForSession(tool);
}

bool ToolApprovalPolicy::Decide(const String& tool, AgentToolDecision decision)
{
	if(decision == AgentToolDecision::APPROVE_FOR_SESSION)
		approved_tools.FindAdd(tool);
	return decision == AgentToolDecision::APPROVE_ONCE || decision == AgentToolDecision::APPROVE_FOR_SESSION;
}

String ToolApprovalPolicy::Summary(const ValueMap& args)
{
	for(const char *key : { "command", "cmd", "path", "file" })
		if(IsString(args[key]) && !IsNull(args[key]))
			return args[key];
	return String();
}

END_UPP_NAMESPACE
