#include "SweAgent.h"

#ifdef PLATFORM_POSIX
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <cstdlib>
#endif

NAMESPACE_UPP

#include "McpClient.h"

static ValueMap McpJsonSchema(const ValueMap& properties, const ValueArray& required) {
	ValueMap schema;
	schema.Add("type", "object");
	schema.Add("properties", properties);
	schema.Add("required", required);
	return schema;
}

static ValueMap McpStringParam(const String& description) {
	ValueMap p;
	p.Add("type", "string");
	p.Add("description", description);
	return p;
}

static ValueMap McpObjectParam(const String& description) {
	ValueMap p;
	p.Add("type", "object");
	p.Add("description", description);
	return p;
}

static String McpAsText(const Value& v) {
	return v.IsVoid() || IsNull(v) ? String() : AsString(v);
}

#ifdef PLATFORM_POSIX
McpProcessClient::McpProcessClient() {
	stdin_fd = -1;
	stdout_fd = -1;
	pid = -1;
	next_id = 1;
	initialized = false;
}

McpProcessClient::~McpProcessClient() {
	Stop();
}

bool McpProcessClient::IsRunning() const {
	if(pid <= 0)
		return false;
	int status = 0;
	return waitpid(pid, &status, WNOHANG) == 0;
}

String McpProcessClient::GetError() const {
	return error;
}

bool McpProcessClient::Start(const String& command) {
	if(IsRunning())
		return true;
	Stop();

	Vector<String> tokens;
	String current;
	for(int i = 0; i <= command.GetCount(); i++) {
		char c = i < command.GetCount() ? command[i] : ' ';
		if(c == ' ' || c == '\t') {
			if(!current.IsEmpty()) {
				tokens.Add(current);
				current.Clear();
			}
		}
		else
			current.Cat(c);
	}
	if(tokens.IsEmpty()) {
		error = "McpProcessClient: empty command";
		return false;
	}

	int in_pipe[2];
	int out_pipe[2];
	if(pipe(in_pipe) != 0 || pipe(out_pipe) != 0) {
		error = "McpProcessClient: pipe() failed";
		return false;
	}

	pid_t child = fork();
	if(child < 0) {
		close(in_pipe[0]); close(in_pipe[1]);
		close(out_pipe[0]); close(out_pipe[1]);
		error = "McpProcessClient: fork() failed";
		return false;
	}
	if(child == 0) {
		dup2(in_pipe[0], 0);
		dup2(out_pipe[1], 1);
		int devnull = open("/dev/null", O_WRONLY);
		if(devnull >= 0)
			dup2(devnull, 2);
		close(in_pipe[0]); close(in_pipe[1]);
		close(out_pipe[0]); close(out_pipe[1]);
		Vector<char *> argv;
		for(int i = 0; i < tokens.GetCount(); i++)
			argv.Add((char *)~tokens[i]);
		argv.Add(NULL);
		execvp(~tokens[0], argv.Begin());
		_exit(127);
	}

	close(in_pipe[0]);
	close(out_pipe[1]);
	stdin_fd = in_pipe[1];
	stdout_fd = out_pipe[0];
	int flags = fcntl(stdout_fd, F_GETFL, 0);
	if(flags >= 0)
		fcntl(stdout_fd, F_SETFL, flags | O_NONBLOCK);
	pid = child;
	next_id = 1;
	initialized = false;
	error.Clear();
	read_buffer.Clear();
	notifications.Clear();
	protocol_version.Clear();
	return true;
}

void McpProcessClient::Stop() {
	if(pid > 0) {
		if(IsRunning()) {
			kill(pid, SIGTERM);
			int64 deadline = msecs() + 500;
			while(msecs() < deadline) {
				int status = 0;
				if(waitpid(pid, &status, WNOHANG) == pid)
					break;
				Sleep(20);
			}
			int status = 0;
			if(waitpid(pid, &status, WNOHANG) == 0) {
				kill(pid, SIGKILL);
				waitpid(pid, &status, 0);
			}
		}
		pid = -1;
	}
	if(stdin_fd >= 0) {
		close(stdin_fd);
		stdin_fd = -1;
	}
	if(stdout_fd >= 0) {
		close(stdout_fd);
		stdout_fd = -1;
	}
	initialized = false;
	read_buffer.Clear();
	notifications.Clear();
	protocol_version.Clear();
}

bool McpProcessClient::WaitReadable(int fd, int timeout_ms) {
	if(fd < 0 || timeout_ms < 0)
		return false;
	pollfd pfd;
	pfd.fd = fd;
	pfd.events = POLLIN;
	pfd.revents = 0;
	return poll(&pfd, 1, timeout_ms) > 0 && (pfd.revents & (POLLIN | POLLHUP));
}

bool McpProcessClient::HarvestBuffer(int deadline_msecs) {
	char buf[8192];
	while(stdout_fd >= 0) {
		int64 now = msecs();
		int slice = (int)min((int64)20, max((int64)0, deadline_msecs - now));
		if(!WaitReadable(stdout_fd, slice))
			break;
		ssize_t n = read(stdout_fd, buf, sizeof(buf));
		if(n > 0)
			read_buffer.Cat(buf, (int)n);
		else if(n == 0) {
			error = "McpProcessClient: server closed the output stream";
			return false;
		}
		else if(errno != EAGAIN && errno != EWOULDBLOCK) {
			error = "McpProcessClient: read error";
			return false;
		}
	}
	return true;
}

bool McpProcessClient::ReadLine(String& line_out, int deadline_msecs) {
	for(;;) {
		HarvestBuffer(deadline_msecs);
		int eol = read_buffer.Find('\n');
		if(eol >= 0) {
			String line = read_buffer.Left(eol);
			read_buffer = read_buffer.Mid(eol + 1);
			if(line.GetCount() > 0 && line[line.GetCount() - 1] == '\r')
				line = line.Left(line.GetCount() - 1);
			line_out = line;
			return true;
		}
		if(msecs() >= deadline_msecs)
			return false;
		if(!WaitReadable(stdout_fd, 20))
			continue;
		char buf[8192];
		ssize_t n = read(stdout_fd, buf, sizeof(buf));
		if(n > 0)
			read_buffer.Cat(buf, (int)n);
		else if(n == 0) {
			error = "McpProcessClient: server closed the output stream";
			return false;
		}
		else if(errno != EAGAIN && errno != EWOULDBLOCK) {
			error = "McpProcessClient: read error";
			return false;
		}
	}
}

bool McpProcessClient::WriteLine(const String& payload) {
	if(stdin_fd < 0) {
		error = "McpProcessClient: server not running";
		return false;
	}
	String frame = payload + "\n";
	const char *data = ~frame;
	int total = frame.GetCount();
	int written = 0;
	while(written < total) {
		ssize_t n = write(stdin_fd, data + written, total - written);
		if(n > 0)
			written += (int)n;
		else if(n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
			if(!WaitReadable(-1, 100))
				continue;
		}
		else {
			error = "McpProcessClient: write error";
			return false;
		}
	}
	return true;
}

Value McpProcessClient::Request(const String& method, const Value& params, int timeout_ms) {
	if(!IsRunning()) {
		error = "McpProcessClient: server not running";
		return Value();
	}
	int id = next_id++;
	ValueMap msg;
	msg.Add("jsonrpc", "2.0");
	msg.Add("id", id);
	msg.Add("method", method);
	msg.Add("params", params);
	if(!WriteLine(AsJSON(Value(msg))))
		return Value();
	int64 deadline = msecs() + timeout_ms;
	for(;;) {
		String payload;
		if(!ReadLine(payload, (int)min<int64>(deadline, (int64)msecs() + 100)))
			break;
		Value v = ParseJSON(payload);
		if(!v.Is<ValueMap>())
			continue;
		ValueMap m = v;
		Value idv = m["id"];
		if(idv.IsVoid()) {
			notifications.Add(v);
			continue;
		}
		if((int)idv != id)
			continue;
		Value err = m["error"];
		if(!err.IsVoid()) {
			error = "McpProcessClient: server error on '" + method + "': " + AsJSON(err);
			return Value();
		}
		return m["result"];
	}
	error = "McpProcessClient: request '" + method + "' timed out";
	return Value();
}

void McpProcessClient::Notify(const String& method, const Value& params) {
	if(!IsRunning())
		return;
	ValueMap msg;
	msg.Add("jsonrpc", "2.0");
	msg.Add("method", method);
	msg.Add("params", params);
	WriteLine(AsJSON(Value(msg)));
}

bool McpProcessClient::Initialize(const String& client_name, int timeout_ms) {
	if(!IsRunning()) {
		error = "McpProcessClient: server not running";
		return false;
	}
	ValueMap capabilities;
	ValueMap info;
	info.Add("name", client_name);
	info.Add("version", "1.0");
	ValueMap params;
	params.Add("protocolVersion", "2024-11-05");
	params.Add("capabilities", Value(capabilities));
	params.Add("clientInfo", Value(info));
	Value result = Request("initialize", params, timeout_ms);
	if(result.IsVoid())
		return false;
	ValueMap empty;
	Notify("notifications/initialized", Value(empty));
	Value pv = result["protocolVersion"];
	if(pv.Is<String>())
		protocol_version = pv.ToString();
	initialized = true;
	return true;
}

Vector<Value> McpProcessClient::DrainNotifications() {
	int64 deadline = msecs() + 50;
	HarvestBuffer((int)deadline);
	for(;;) {
		int eol = read_buffer.Find('\n');
		if(eol < 0)
			break;
		String payload = read_buffer.Left(eol);
		read_buffer = read_buffer.Mid(eol + 1);
		if(payload.GetCount() > 0 && payload[payload.GetCount() - 1] == '\r')
			payload = payload.Left(payload.GetCount() - 1);
		Value v = ParseJSON(payload);
		if(v.Is<ValueMap>() && ((ValueMap)v)["id"].IsVoid())
			notifications.Add(v);
	}
	Vector<Value> out;
	out.Append(notifications);
	notifications.Clear();
	return out;
}

Vector<String> McpProcessClient::ListTools(int timeout_ms) {
	Vector<String> names;
	ValueMap params;
	Value result = Request("tools/list", Value(params), timeout_ms);
	if(result.IsVoid())
		return names;
	Value tools = result["tools"];
	if(!tools.Is<ValueArray>())
		return names;
	for(int i = 0; i < tools.GetCount(); i++) {
		String name = McpAsText(tools[i]["name"]);
		if(!name.IsEmpty())
			names.Add(name);
	}
	return names;
}

Value McpProcessClient::CallTool(const String& tool_name, const Value& args, int timeout_ms) {
	ValueMap params;
	params.Add("name", tool_name);
	params.Add("arguments", args);
	return Request("tools/call", Value(params), timeout_ms);
}

#else

// ---------------------------------------------------------------------------
// Non-POSIX builds: stdio child-process MCP servers are unavailable here.
// Every entry point mirrors the POSIX contract but fails gracefully with an
// explanatory error, so callers degrade instead of failing to link.
// ---------------------------------------------------------------------------

McpProcessClient::McpProcessClient() {
	stdin_fd = -1;
	stdout_fd = -1;
	pid = -1;
	next_id = 1;
	initialized = false;
}

McpProcessClient::~McpProcessClient() {
}

bool McpProcessClient::IsRunning() const {
	return false;
}

String McpProcessClient::GetError() const {
	return error;
}

bool McpProcessClient::Start(const String& command) {
	error = "McpProcessClient: MCP server support is not available on this platform";
	return false;
}

void McpProcessClient::Stop() {
	stdin_fd = -1;
	stdout_fd = -1;
	pid = -1;
	initialized = false;
	read_buffer.Clear();
	notifications.Clear();
	protocol_version.Clear();
}

bool McpProcessClient::WaitReadable(int fd, int timeout_ms) {
	return false;
}

bool McpProcessClient::HarvestBuffer(int deadline_msecs) {
	return true;
}

bool McpProcessClient::ReadLine(String& line_out, int deadline_msecs) {
	error = "McpProcessClient: server not running";
	return false;
}

bool McpProcessClient::WriteLine(const String& payload) {
	error = "McpProcessClient: server not running";
	return false;
}

Value McpProcessClient::Request(const String& method, const Value& params, int timeout_ms) {
	error = "McpProcessClient: server not running";
	return Value();
}

void McpProcessClient::Notify(const String& method, const Value& params) {
}

bool McpProcessClient::Initialize(const String& client_name, int timeout_ms) {
	error = "McpProcessClient: server not running";
	return false;
}

Vector<Value> McpProcessClient::DrainNotifications() {
	return Vector<Value>();
}

Vector<String> McpProcessClient::ListTools(int timeout_ms) {
	error = "McpProcessClient: server not running";
	return Vector<String>();
}

Value McpProcessClient::CallTool(const String& tool_name, const Value& args, int timeout_ms) {
	error = "McpProcessClient: server not running";
	return Value();
}

#endif // PLATFORM_POSIX

McpTool::McpTool(const String& server_command)
	: server_command(server_command)
{
}

Vector<String> McpTool::GetAliases() const {
	Vector<String> a;
	a.Add("mcp_client");
	return a;
}

String McpTool::GetDescription() const {
	return "Bridge to an MCP server via stdio (JSON-RPC 2.0). Operations: list, call. "
	       "'list' returns available server tools; 'call' invokes one with 'tool' "
	       "(string, required) and 'args' (object, optional).";
}

ValueMap McpTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("operation", McpStringParam("'list' (default) or 'call'."));
	properties.Add("tool", McpStringParam("Server tool name for 'call'."));
	properties.Add("args", McpObjectParam("Arguments object passed to the server tool."));
	ValueArray required;
	return McpJsonSchema(properties, required);
}

Value McpTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String op = AsString(args["operation"]);
	if(op.IsEmpty())
		op = "list";
	if(op != "list" && op != "call")
		return "Error: unknown operation '" + op + "'.";

	root_dir = workspace_dir;
	if(!client) {
		client.Create();
		if(!client->Start(server_command))
			return "Error: " + client->GetError();
		if(!client->Initialize("SweAgent", 30000))
			return "Error: " + client->GetError();
	}

	if(op == "list") {
		Vector<String> names = client->ListTools(30000);
		if(!client->GetError().IsEmpty())
			return "Error: " + client->GetError();
		if(names.GetCount() == 0)
			return "No MCP tools on server.";
		return "MCP server tools: " + Join(names, ", ");
	}

	String tool = AsString(args["tool"]);
	if(tool.IsEmpty())
		return "Error: missing required parameter 'tool' for operation 'call'.";
	Value av = args["args"];
	if(av.IsVoid()) {
		ValueMap empty_args;
		av = Value(empty_args);
	}
	Value result = client->CallTool(tool, av, 60000);
	if(result.IsVoid())
		return "Error: " + client->GetError();
	String text = ExtractContentText(result["content"]);
	if(text.IsEmpty())
		return "MCP tool returned no content.";
	Value err_flag = result["isError"];
	bool is_error = err_flag.Is<bool>() && (bool)err_flag;
	if(is_error)
		return "MCP tool error: " + text;
	return text;
}

String McpTool::ExtractContentText(const Value& contents) {
	if(contents.Is<ValueArray>()) {
		Vector<String> parts;
		for(int i = 0; i < contents.GetCount(); i++) {
			String s = ExtractContentText(contents[i]);
			if(!s.IsEmpty())
				parts.Add(s);
		}
		return Join(parts, "\n");
	}
	if(contents.Is<ValueMap>())
		return McpAsText(contents["text"]);
	return McpAsText(contents);
}

END_UPP_NAMESPACE
