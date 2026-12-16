#include <SweAgent/SweAgent.h>

using namespace Upp;

CONSOLE_APP_MAIN
{
	const Vector<String>& cmd = CommandLine();
	if(cmd.IsEmpty() || cmd[0] == "--help" || cmd[0] == "-h") {
		Cout() << "SweAgentSend list\n"
		       << "SweAgentSend send <recipient-id> <message>\n"
		       << "Agent sends use SWEAGENT_SESSION_ID supplied by the owning Playground.\n";
		return;
	}
	String socket_path = GetEnv("SWEAGENT_SOCKET");
	if(socket_path.IsEmpty())
		socket_path = AppendFileName(AppendFileName(GetFileFolder(ConfigFile("neutral_agent_sessions.json")),
	                                                   "agent-runtime"), "sessions.sock");
	ValueMap request;
	if(cmd[0] == "list")
		request.Add("command", "list");
	else if(cmd[0] == "send" && cmd.GetCount() >= 3) {
		String sender = GetEnv("SWEAGENT_SESSION_ID");
		if(sender.IsEmpty()) {
			Cout() << "SweAgentSend: send is available only in an agent session shell.\n";
			SetExitCode(2);
			return;
		}
		String text;
		for(int i = 2; i < cmd.GetCount(); i++) {
			if(!text.IsEmpty())
				text.Cat(' ');
			text << cmd[i];
		}
		request.Add("command", "send");
		request.Add("sender", sender);
		request.Add("recipient", cmd[1]);
		request.Add("text", text);
		request.Add("request_id", SessionStore::GenerateId());
	}
	else {
		Cout() << "SweAgentSend: invalid command; use --help.\n";
		SetExitCode(2);
		return;
	}
	ValueMap response;
	String error;
	if(!AgentSessionRuntime::RequestBroker(socket_path, request, response, error)) {
		Cout() << "SweAgentSend: " << error << "\n";
		SetExitCode(2);
		return;
	}
	if(cmd[0] == "list") {
		ValueArray sessions = response["sessions"];
		for(int i = 0; i < sessions.GetCount(); i++) {
			ValueMap session = sessions[i];
			Cout() << AsString(session["id"]) << "\t" << AsString(session["name"])
			       << "\t" << AsString(session["status"]) << "\n";
		}
	}
	else {
		Cout() << (AsString(response["status"]) == "waiting_for_approval"
		               ? "Message saved; awaiting user approval.\n"
		               : "Message queued.\n");
	}
}
