#ifndef _SweAgent_McpClient_h_
#define _SweAgent_McpClient_h_

class McpProcessClient {
public:
	McpProcessClient();
	~McpProcessClient();

	bool Start(const String& command);
	void Stop();
	bool IsRunning() const;
	String GetError() const;

	bool Initialize(const String& client_name, int timeout_ms);
	Value Request(const String& method, const Value& params, int timeout_ms);
	void Notify(const String& method, const Value& params);
	Vector<Value> DrainNotifications();

	Vector<String> ListTools(int timeout_ms);
	Value CallTool(const String& tool_name, const Value& args, int timeout_ms);

private:
	bool WriteLine(const String& payload);
	bool ReadLine(String& line_out, int deadline_msecs);
	bool HarvestBuffer(int deadline_msecs);
	bool WaitReadable(int fd, int timeout_ms);

	int stdin_fd;
	int stdout_fd;
	int pid;
	int next_id;
	bool initialized;
	String protocol_version;
	String error;
	String read_buffer;
	Vector<Value> notifications;
};

class McpTool : public Tool {
public:
	McpTool(const String& server_command);
	virtual String GetName() const override { return "mcp"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;

private:
	static String ExtractContentText(const Value& contents);

	mutable One<McpProcessClient> client;
	String server_command;
	mutable String root_dir;
};

#endif
