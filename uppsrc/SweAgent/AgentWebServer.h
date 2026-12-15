#ifndef _SweAgent_AgentWebServer_h_
#define _SweAgent_AgentWebServer_h_

class AgentWebServer {
public:
	AgentWebServer(Agent& agent, int port);

	bool Start();
	void Stop();
	bool IsRunning() const;
	int GetPort() const { return port; }

	bool PollRequest(int timeout_ms);
	void RunLoop();

	String HandleRequest(const String& method, const String& path, const String& body, int& status_code);

private:
	static String GetChatPage();

	Agent* agent;
	One<AgentCli> cli;
	int port;
	bool running;
	TcpSocket listener;
};

#endif
