#ifndef _SweAgent_TtyChannel_h_
#define _SweAgent_TtyChannel_h_

// The serial/console bridge behind the "tty" tool (Seppo, 2026-12-30): one endpoint per
// session -- a UNIX socket ("/home/sblo/freebsd-serial.sock") or a character device
// (/dev/ttyUSB*, /dev/ttyS*) -- held open with a reader thread so bytes that arrive between
// two tool calls are buffered instead of lost. The runtime owns one channel per session that
// carries AgentSessionInfo::tty_endpoint; TtyTool holds a pointer to it. Thread-safe: the
// agent worker writes/drains while SetTty may swap endpoints from the UI thread.
class TtyChannel {
public:
	TtyChannel() {}
	~TtyChannel() { Close(); }

	// Connects to `endpoint` and keeps it attached. Devices open raw 8N1 at 115200 baud.
	// Returns false with the reason in `error` and leaves the channel detached; Open("") 
	// detaches. A connected channel survives transient disconnects: Write retries the
	// connection once, so a server restart mid-mission recovers on the next call.
	bool Open(const String& endpoint, String& error);
	void Close(); // detach and stop the reader
	String GetEndpoint() const;

	bool Write(const String& text, String& error);
	// Waits up to wait_ms for output (returning early once the line went quiet), then hands
	// over everything received since the last Drain. Overflow past the internal cap drops
	// the oldest bytes and says so in the returned text.
	String Drain(int wait_ms);

private:
	mutable std::mutex mutex_;
	std::thread reader;
	std::atomic<bool> stop_flag{false};
	int fd = -1;
	String endpoint;      // the configured endpoint; "" when detached
	String incoming;      // received bytes, kept until drained
	int dropped = 0;      // bytes discarded by the cap since the last Drain
	static constexpr int MAX_INCOMING = 1 << 20;

	void ReaderLoop();
	bool Connect(String& error); // under mutex_: open fd + start the reader
};

#endif