#ifndef _SweAgent_LspClient_h_
#define _SweAgent_LspClient_h_

class LspClient {
public:
	LspClient();
	~LspClient();

	bool Start(const String& command);
	void Stop();
	bool IsRunning() const;
	String GetError() const;

	bool Initialize(const String& root_path, int timeout_ms);
	bool DidOpen(const String& file_path, const String& text, const String& language_id);
	bool DidClose(const String& file_path);

	Value Request(const String& method, const Value& params, int timeout_ms);
	void Notify(const String& method, const Value& params);
	Vector<Value> DrainNotifications();
	bool IsOpen(const String& file_path) const;

private:
	bool WriteFrame(const String& payload);
	bool ReadMessage(String& payload_out, int deadline_msecs);
	bool HarvestBuffer(int deadline_msecs);
	bool WaitReadable(int fd, int timeout_ms);
	static String PathToUri(const String& path);

	int stdin_fd;
	int stdout_fd;
	int pid;
	int next_id;
	bool initialized;
	String error;
	String read_buffer;
	Index<String> open_files;
	Vector<Value> notifications;
};

#endif
