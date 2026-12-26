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

#ifdef PLATFORM_POSIX
LspClient::LspClient() {
	stdin_fd = -1;
	stdout_fd = -1;
	pid = -1;
	next_id = 1;
	initialized = false;
}

LspClient::~LspClient() {
	Stop();
}

String LspClient::PathToUri(const String& path) {
	return "file://" + path;
}

bool LspClient::IsRunning() const {
	if(pid <= 0)
		return false;
	int status = 0;
	return waitpid(pid, &status, WNOHANG) == 0;
}

String LspClient::GetError() const {
	return error;
}

bool LspClient::Start(const String& command) {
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
		error = "LspClient: empty command";
		return false;
	}

	int in_pipe[2];
	int out_pipe[2];
	if(pipe(in_pipe) != 0 || pipe(out_pipe) != 0) {
		error = "LspClient: pipe() failed";
		return false;
	}

	pid_t child = fork();
	if(child < 0) {
		close(in_pipe[0]); close(in_pipe[1]);
		close(out_pipe[0]); close(out_pipe[1]);
		error = "LspClient: fork() failed";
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
	open_files.Clear();
	return true;
}

void LspClient::Stop() {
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
	open_files.Clear();
}

bool LspClient::WaitReadable(int fd, int timeout_ms) {
	if(fd < 0 || timeout_ms < 0)
		return false;
	pollfd pfd;
	pfd.fd = fd;
	pfd.events = POLLIN;
	pfd.revents = 0;
	return poll(&pfd, 1, timeout_ms) > 0 && (pfd.revents & (POLLIN | POLLHUP));
}

bool LspClient::HarvestBuffer(int deadline_msecs) {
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
			error = "LspClient: server closed the output stream";
			return false;
		}
		else if(errno != EAGAIN && errno != EWOULDBLOCK) {
			error = "LspClient: read error";
			return false;
		}
	}
	return true;
}

static int FindHeaderEnd(const String& buffer) {
	for(int i = 0; i + 3 < buffer.GetCount(); i++) {
		if(buffer[i] == '\r' && buffer[i + 1] == '\n' && buffer[i + 2] == '\r' && buffer[i + 3] == '\n')
			return i;
	}
	return -1;
}

static int ParseContentLength(const String& header_block) {
	int pos = 0;
	while(pos < header_block.GetCount()) {
		int eol = header_block.Find("\r\n", pos);
		if(eol < 0)
			eol = header_block.GetCount();
		String line = header_block.Mid(pos, eol - pos);
		int colon = line.Find(":");
		if(colon > 0) {
			String name = TrimBoth(line.Left(colon));
			if(name == "Content-Length" || name == "content-length")
				return ScanInt(TrimBoth(line.Mid(colon + 1)));
		}
		pos = eol + 2;
	}
	return -1;
}

bool LspClient::ReadMessage(String& payload_out, int deadline_msecs) {
	for(;;) {
		HarvestBuffer(deadline_msecs);
		int header_end = FindHeaderEnd(read_buffer);
		if(header_end >= 0) {
			int content_length = ParseContentLength(read_buffer.Left(header_end));
			if(content_length < 0) {
				error = "LspClient: missing Content-Length header";
				return false;
			}
			int body_start = header_end + 4;
			if(read_buffer.GetCount() >= body_start + content_length) {
				payload_out = read_buffer.Mid(body_start, content_length);
				read_buffer = read_buffer.Mid(body_start + content_length);
				return true;
			}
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
			error = "LspClient: server closed the output stream";
			return false;
		}
		else if(errno != EAGAIN && errno != EWOULDBLOCK) {
			error = "LspClient: read error";
			return false;
		}
	}
}

bool LspClient::WriteFrame(const String& payload) {
	if(stdin_fd < 0) {
		error = "LspClient: server not running";
		return false;
	}
	String frame = "Content-Length: " + IntStr(payload.GetCount()) + "\r\n\r\n" + payload;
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
			error = "LspClient: write error";
			return false;
		}
	}
	return true;
}

Value LspClient::Request(const String& method, const Value& params, int timeout_ms) {
	if(!IsRunning()) {
		error = "LspClient: server not running";
		return Value();
	}
	int id = next_id++;
	ValueMap msg;
	msg.Add("jsonrpc", "2.0");
	msg.Add("id", id);
	msg.Add("method", method);
	msg.Add("params", params);
	if(!WriteFrame(AsJSON(Value(msg)))) {
		return Value();
	}
	int64 deadline = msecs() + timeout_ms;
	for(;;) {
		String payload;
		if(!ReadMessage(payload, (int)min<int64>(deadline, (int64)msecs() + 100)))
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
			error = "LspClient: server error on '" + method + "': " + AsJSON(err);
			return Value();
		}
		return m["result"];
	}
	error = "LspClient: request '" + method + "' timed out";
	return Value();
}

void LspClient::Notify(const String& method, const Value& params) {
	if(!IsRunning())
		return;
	ValueMap msg;
	msg.Add("jsonrpc", "2.0");
	msg.Add("method", method);
	msg.Add("params", params);
	WriteFrame(AsJSON(Value(msg)));
}

bool LspClient::Initialize(const String& root_path, int timeout_ms) {
	if(!IsRunning()) {
		error = "LspClient: server not running";
		return false;
	}
	ValueMap capabilities;
	ValueMap params;
	params.Add("processId", Value());
	params.Add("rootUri", PathToUri(root_path));
	params.Add("capabilities", Value(capabilities));
	Value result = Request("initialize", params, timeout_ms);
	if(result.IsVoid())
		return false;
	ValueMap empty;
	Notify("initialized", Value(empty));
	initialized = true;
	return true;
}

bool LspClient::DidOpen(const String& file_path, const String& text, const String& language_id) {
	if(!IsRunning()) {
		error = "LspClient: server not running";
		return false;
	}
	String key = PathToUri(file_path);
	if(open_files.Find(key) >= 0)
		return true;
	ValueMap td;
	td.Add("uri", key);
	td.Add("languageId", language_id);
	td.Add("version", 1);
	td.Add("text", text);
	ValueMap params;
	params.Add("textDocument", Value(td));
	Notify("textDocument/didOpen", Value(params));
	open_files.Add(key);
	return true;
}

bool LspClient::DidClose(const String& file_path) {
	String key = PathToUri(file_path);
	int i = open_files.Find(key);
	if(i < 0)
		return true;
	ValueMap td;
	td.Add("uri", key);
	ValueMap params;
	params.Add("textDocument", Value(td));
	Notify("textDocument/didClose", Value(params));
	open_files.Remove(i);
	return true;
}

Vector<Value> LspClient::DrainNotifications() {
	int64 deadline = msecs() + 50;
	HarvestBuffer(deadline);
	for(;;) {
		int header_end = FindHeaderEnd(read_buffer);
		if(header_end < 0)
			break;
		int content_length = ParseContentLength(read_buffer.Left(header_end));
		if(content_length < 0)
			break;
		int body_start = header_end + 4;
		if(read_buffer.GetCount() < body_start + content_length)
			break;
		String payload = read_buffer.Mid(body_start, content_length);
		read_buffer = read_buffer.Mid(body_start + content_length);
		Value v = ParseJSON(payload);
		if(v.Is<ValueMap>() && ((ValueMap)v)["id"].IsVoid())
			notifications.Add(v);
	}
	Vector<Value> out;
	out.Append(notifications);
	notifications.Clear();
	return out;
}

bool LspClient::IsOpen(const String& file_path) const {
	return open_files.Find(PathToUri(file_path)) >= 0;
}
#else

// Windows (and any non-POSIX build): Start()/Stop() and the frame I/O drive the server
// process through fork + execvp and raw pipe fds, which have no one-file equivalent here.
// Like TeamRunner's AgentTeamWorkspace fallback this keeps the package compiling and every
// entry point fails gracefully with a clear message, so LspTool reports "unavailable"
// instead of dragging <unistd.h> into the build.
LspClient::LspClient() {
	stdin_fd = -1;
	stdout_fd = -1;
	pid = -1;
	next_id = 1;
	initialized = false;
}

LspClient::~LspClient() {
}

bool LspClient::Start(const String& command) {
	error = "LspClient: language server support is not available on this platform";
	return false;
}

void LspClient::Stop() {
	initialized = false;
	read_buffer.Clear();
	notifications.Clear();
	open_files.Clear();
}

bool LspClient::IsRunning() const {
	return false;
}

String LspClient::GetError() const {
	return error;
}

bool LspClient::Initialize(const String& root_path, int timeout_ms) {
	error = "LspClient: server not running";
	return false;
}

bool LspClient::DidOpen(const String& file_path, const String& text, const String& language_id) {
	error = "LspClient: server not running";
	return false;
}

bool LspClient::DidClose(const String& file_path) {
	error = "LspClient: server not running";
	return false;
}

Value LspClient::Request(const String& method, const Value& params, int timeout_ms) {
	error = "LspClient: server not running";
	return Value();
}

void LspClient::Notify(const String& method, const Value& params) {
}

Vector<Value> LspClient::DrainNotifications() {
	return Vector<Value>();
}

bool LspClient::IsOpen(const String& file_path) const {
	return false;
}

bool LspClient::WriteFrame(const String& payload) {
	error = "LspClient: server not running";
	return false;
}

bool LspClient::ReadMessage(String& payload_out, int deadline_msecs) {
	error = "LspClient: server not running";
	return false;
}

bool LspClient::HarvestBuffer(int deadline_msecs) {
	return true;
}

bool LspClient::WaitReadable(int fd, int timeout_ms) {
	return false;
}

String LspClient::PathToUri(const String& path) {
	return "file://" + path;
}
#endif

END_UPP_NAMESPACE
