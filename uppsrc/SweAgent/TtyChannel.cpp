#include "SweAgent.h"
#include "TtyChannel.h"

#ifdef PLATFORM_POSIX
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <termios.h>
#include <cerrno>
#include <cstring>
#endif

NAMESPACE_UPP

#ifdef PLATFORM_POSIX

static bool sIsUnixSocket(const String& path)
{
	struct stat st;
	return ::stat(~path, &st) == 0 && S_ISSOCK(st.st_mode);
}

// Under mutex_: open the descriptor for the configured endpoint. The caller keeps the lock
// across this and the reader start; failures leave fd = -1 and explain themselves in error.
bool TtyChannel::Connect(String& error)
{
	if(endpoint.IsEmpty()) {
		error = "no tty endpoint is set";
		return false;
	}
	int fresh = -1;
	if(sIsUnixSocket(endpoint)) {
		fresh = ::socket(AF_UNIX, SOCK_STREAM, 0);
		if(fresh < 0) {
			error = String("socket() failed: ") + strerror(errno);
			return false;
		}
		struct sockaddr_un addr;
		memset(&addr, 0, sizeof(addr));
		addr.sun_family = AF_UNIX;
		if(endpoint.GetCount() >= (int)sizeof(addr.sun_path)) {
			::close(fresh);
			error = "tty endpoint path is too long";
			return false;
		}
		::strncpy(addr.sun_path, ~endpoint, sizeof(addr.sun_path) - 1);
		if(::connect(fresh, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
			int why = errno;
			::close(fresh);
			error = String("cannot connect to ") + endpoint + ": " + strerror(why);
			return false;
		}
	}
	else {
		struct stat st;
		if(::stat(~endpoint, &st) != 0 || !S_ISCHR(st.st_mode)) {
			error = "tty endpoint is neither a socket nor a character device: " + endpoint;
			return false;
		}
		fresh = ::open(~endpoint, O_RDWR | O_NOCTTY | O_NONBLOCK);
		if(fresh < 0) {
			error = String("cannot open ") + endpoint + ": " + strerror(errno);
			return false;
		}
		struct termios raw;
		if(::tcgetattr(fresh, &raw) == 0) {
			// Raw 8N1 passthrough: no local echo (consoles echo themselves), no output
			// post-processing, and HUPCL off so detaching does not power the port down.
			raw.c_iflag = 0;
			raw.c_oflag = 0;
			raw.c_lflag = 0;
			raw.c_cflag = (raw.c_cflag & (CS8 | CSIZE)) | CREAD | CLOCAL;
			::cfsetispeed(&raw, B115200);
			::cfsetospeed(&raw, B115200);
			raw.c_cflag &= ~(unsigned)HUPCL;
			raw.c_cc[VMIN] = 0;
			raw.c_cc[VTIME] = 0;
			::tcsetattr(fresh, TCSANOW, &raw);
		}
	}
	fd = fresh;
	if(reader.joinable())
		reader.detach(); // a previous reader ended on EOF; never join here (the caller holds the lock)
	reader = std::thread([this] { ReaderLoop(); });
	return true;
}

void TtyChannel::ReaderLoop()
{
	char buf[4096];
	while(!stop_flag.load()) {
		int current = fd; // snapshot: Close may pull the descriptor between polls
		if(current < 0) {
			Sleep(50);
			continue;
		}
		struct pollfd pfd = { current, POLLIN, 0 };
		int pr = ::poll(&pfd, 1, 100);
		if(pr <= 0)
			continue;
		ssize_t n = ::read(current, buf, sizeof(buf));
		if(n > 0) {
			std::lock_guard<std::mutex> lock(mutex_);
			if(fd < 0)
				continue; // closed underneath us; drop the straggler
			incoming.Cat(buf, (int)n);
			if(incoming.GetCount() > MAX_INCOMING) {
				dropped += incoming.GetCount() - MAX_INCOMING;
				incoming = incoming.Mid(incoming.GetCount() - MAX_INCOMING);
			}
		}
		else if(n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
			// EOF or a real error: the peer went away (or the device was unplugged). End this
			// reader; the endpoint stays configured and Write reconnects once the peer is back.
			std::lock_guard<std::mutex> lock(mutex_);
			if(fd >= 0) {
				::close(fd);
				fd = -1;
			}
			break;
		}
	}
}

#else // no POSIX terminals here: connecting always explains why

bool TtyChannel::Connect(String& error)
{
	error = "tty channels need a POSIX system (socket or character device)";
	return false;
}

void TtyChannel::ReaderLoop() {}

#endif

bool TtyChannel::Open(const String& ep, String& error)
{
	String clean = TrimBoth(ep);
	std::thread old;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		stop_flag = true;
		if(fd >= 0) {
#ifdef PLATFORM_POSIX
			::shutdown(fd, SHUT_RDWR);
			::close(fd);
#endif
			fd = -1;
		}
		old.swap(reader); // join outside the lock: the reader takes it too
		endpoint = clean;
		incoming.Clear();
		dropped = 0;
	}
	if(old.joinable())
		old.join();
	if(clean.IsEmpty())
		return true; // detaching is always fine
	stop_flag = false;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		// A failed connect keeps the endpoint CONFIGURED (detached state): the tool stays
		// useful -- Write retries the connection, so a server that comes back later recovers
		// without the user re-attaching. Callers that want strict feedback check the result.
		if(!Connect(error))
			return false;
	}
	return true;
}

void TtyChannel::Close()
{
	std::thread old;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		stop_flag = true;
		if(fd >= 0) {
#ifdef PLATFORM_POSIX
			::shutdown(fd, SHUT_RDWR);
			::close(fd);
#endif
			fd = -1;
		}
		old.swap(reader);
		endpoint.Clear();
		incoming.Clear();
		dropped = 0;
	}
	if(old.joinable())
		old.join();
}

String TtyChannel::GetEndpoint() const
{
	std::lock_guard<std::mutex> lock(mutex_);
	return endpoint;
}

bool TtyChannel::Write(const String& text, String& error)
{
	std::lock_guard<std::mutex> lock(mutex_);
	if(endpoint.IsEmpty()) {
		error = "no tty endpoint is set";
		return false;
	}
	if(fd < 0 && !Connect(error)) { // best-effort reconnect after a peer restart
		if(error.IsEmpty())
			error = "tty is not connected";
		return false;
	}
	const char *data = ~text;
	int left = text.GetCount();
	while(left > 0 && !stop_flag.load()) {
#ifdef PLATFORM_POSIX
		ssize_t n = ::write(fd, data, (size_t)left);
		if(n > 0) {
			data += n;
			left -= (int)n;
			continue;
		}
		if(n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
			struct pollfd pfd = { fd, POLLOUT, 0 };
			if(::poll(&pfd, 1, 200) <= 0) {
				error = "tty write timed out";
				return false;
			}
			continue;
		}
		error = String("tty write failed: ") + strerror(errno);
		return false;
#else
		error = "tty channels need a POSIX system";
		return false;
#endif
	}
	return true;
}

String TtyChannel::Drain(int wait_ms)
{
	if(wait_ms < 0)
		wait_ms = 0;
	if(wait_ms > 15000)
		wait_ms = 15000;
	// Wait for the line to go quiet (interactive consoles pause between prompts): return as
	// soon as bytes arrived and then nothing for 200 ms, but never longer than wait_ms.
	int64 end = msecs() + wait_ms;
	bool got_any = false;
	int64 last_byte = 0;
	String collected;
	while(msecs() < end) {
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if(!incoming.IsEmpty()) {
				got_any = true;
				last_byte = msecs();
				collected.Cat(incoming);
				incoming.Clear();
			}
		}
		if(got_any && msecs() - last_byte >= 200)
			break;
#ifdef PLATFORM_POSIX
		if(fd >= 0) {
			struct pollfd pfd = { fd, POLLIN, 0 };
			int pr = ::poll(&pfd, 1, 50);
			if(pr > 0)
				continue; // the reader thread appends; re-check the buffer
			if(pr < 0 && errno != EINTR)
				break;
		}
		else
			Sleep(20);
#else
		Sleep(20);
#endif
	}
	std::lock_guard<std::mutex> lock(mutex_);
	String out;
	if(dropped > 0)
		out << Format("[first %d byte(s) dropped: buffer cap reached]\n", dropped);
	dropped = 0;
	out.Cat(collected);
	out.Cat(incoming);
	incoming.Clear();
	if(out.IsEmpty() && !got_any && wait_ms > 0)
		out = Format("(no tty output within %d ms)", wait_ms);
	return out;
}

END_UPP_NAMESPACE