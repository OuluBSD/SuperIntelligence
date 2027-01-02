#ifndef _SweAgent_AgentSessionRuntime_h_
#define _SweAgent_AgentSessionRuntime_h_

struct AgentPendingMessage : Moveable<AgentPendingMessage> {
	String id;
	String sender;
	String text;
	int64 created = 0;
	bool rate_limited = false;
	bool needs_review = false;

	AgentPendingMessage() = default;
	AgentPendingMessage(const AgentPendingMessage& o)
		: id(o.id), sender(o.sender), text(o.text), created(o.created),
	  rate_limited(o.rate_limited), needs_review(o.needs_review) {}
	AgentPendingMessage(AgentPendingMessage&&) = default;
	AgentPendingMessage& operator=(const AgentPendingMessage& o) {
		id = o.id;
		sender = o.sender;
		text = o.text;
		created = o.created;
		rate_limited = o.rate_limited;
		needs_review = o.needs_review;
		return *this;
	}
	AgentPendingMessage& operator=(AgentPendingMessage&&) = default;

	void Jsonize(JsonIO& json) {
		json("id", id)
		    ("sender", sender)
		    ("text", text)
		    ("created", created)
		    ("rate_limited", rate_limited)
		    ("needs_review", needs_review);
	}
};

struct AgentMessageRateEvent : Moveable<AgentMessageRateEvent> {
	String sender;
	String recipient;
	int64 timestamp = 0;
	AgentMessageRateEvent() = default;
	AgentMessageRateEvent(const AgentMessageRateEvent& o)
		: sender(o.sender), recipient(o.recipient), timestamp(o.timestamp) {}
	AgentMessageRateEvent(AgentMessageRateEvent&&) = default;
	AgentMessageRateEvent& operator=(const AgentMessageRateEvent& o) {
		sender = o.sender;
		recipient = o.recipient;
		timestamp = o.timestamp;
		return *this;
	}
	AgentMessageRateEvent& operator=(AgentMessageRateEvent&&) = default;
	void Jsonize(JsonIO& json) { json("sender", sender)("recipient", recipient)("timestamp", timestamp); }
};

struct AgentMessageReceipt : Moveable<AgentMessageReceipt> {
	String request_id;
	String sender;
	String recipient;
	String message_id;
	int64 timestamp = 0;
	bool waits_for_approval = false;

	AgentMessageReceipt() = default;
	AgentMessageReceipt(const AgentMessageReceipt& o)
		: request_id(o.request_id), sender(o.sender), recipient(o.recipient), message_id(o.message_id),
		  timestamp(o.timestamp), waits_for_approval(o.waits_for_approval) {}
	AgentMessageReceipt(AgentMessageReceipt&&) = default;
	AgentMessageReceipt& operator=(const AgentMessageReceipt& o) {
		request_id = o.request_id;
		sender = o.sender;
		recipient = o.recipient;
		message_id = o.message_id;
		timestamp = o.timestamp;
		waits_for_approval = o.waits_for_approval;
		return *this;
	}
	AgentMessageReceipt& operator=(AgentMessageReceipt&&) = default;
	void Jsonize(JsonIO& json) {
		json("request_id", request_id)("sender", sender)("recipient", recipient)
		    ("message_id", message_id)("timestamp", timestamp)("waits_for_approval", waits_for_approval);
	}
};

struct AgentSessionInfo : Moveable<AgentSessionInfo> {
	String id;
	String name;
	String workspace_dir;
	String provider_endpoint;
	String api_key_reference;
	String model_name;
	String status = "paused";
	String usage_report;
	String last_error;
	String retry_notice;             // live network-retry countdown while the turn runs ("retrying in 30s ...");
	                                 // transient status, cleared when the turn ends; older catalogs simply lack it
	Vector<AgentPendingMessage> pending_messages;
	int max_steps = 0; // per-turn cap; <= 0 = unlimited (see AgentConfig::max_steps)
	int shell_timeout_secs = 45;
	int64 created = 0;
	int64 updated = 0;  // any catalog change, including status changes
	int64 modified = 0; // the conversation, its queue or its name changed; 0 in catalogs written before it
	int64 accessed = 0; // last MarkAccessed() (a UI opened or left it); 0 in older catalogs
	bool needs_review = false;
	bool archived = false; // hidden by List(false); missing in older catalogs = false
	bool pinned = false;   // a UI lists it first (SetPinned); missing in older catalogs = false
	// The pin's position in pin order, assigned by SetPinned as one past the highest existing
	// order; a UI shows it as the session's quick-switch slot number (kilo does). Unpinned or
	// missing in older catalogs = 0.
	int pin_order = 0;
	String linked_workspace; // folder the user linked (tools run there); empty = not configured
	int thinking_effort = 0; // AgentConfig::thinking_effort: 0 model default, 1 low, 2 medium, 3 high; 0 in older catalogs
	String approval_mode = "confirm"; // AgentConfig::mode for APPROVED_TOOLS: "yolo" runs tools without asking; older catalogs: confirm
	// Tools the user approved with "don't ask again in this thread" (APPROVE_FOR_SESSION), kept
	// here so the decision survives resume and daemon restarts -- the gate seeds its policy from
	// it on every load; missing in older catalogs = empty.
	Vector<String> approved_tools;
	// Agent::tool_mode of the next requests: "code" (all tools), "ask" (none), "plan" (tools that change
	// nothing), "debug" and "orchestrator" (all tools: a label only); older catalogs: code.
	String agent_mode = "code";
	// The user's project tag for the thread (SetProject); one per thread, empty = none; missing in
	// older catalogs = empty. A UI can filter its session lists by it ("#name" in the sessions picker).
	String project;
	// The serial console bridged into this thread as the "tty" tool (SetTty): a unix socket
	// path or a char device; empty = none; missing in older catalogs = empty.
	String tty_endpoint;
	// View state of a UI, kept with the session so a reopened thread looks as it did: the
	// SweAgentTui styled transcript stores Thought and turn durations, block open states and
	// message times here (keys and values are the UI's). Never sent to the model; missing in
	// older catalogs = empty.
	VectorMap<String, String> view;

	AgentSessionInfo() = default;
	AgentSessionInfo(const AgentSessionInfo& o)
		: id(o.id), name(o.name), workspace_dir(o.workspace_dir), provider_endpoint(o.provider_endpoint),
	  api_key_reference(o.api_key_reference), model_name(o.model_name), status(o.status), usage_report(o.usage_report),
	  last_error(o.last_error),
	  pending_messages(clone(o.pending_messages)), max_steps(o.max_steps),
	  shell_timeout_secs(o.shell_timeout_secs), created(o.created), updated(o.updated),
	  modified(o.modified), accessed(o.accessed), needs_review(o.needs_review), archived(o.archived), pinned(o.pinned),
	  pin_order(o.pin_order),
	  linked_workspace(o.linked_workspace), thinking_effort(o.thinking_effort), approval_mode(o.approval_mode),
	  approved_tools(clone(o.approved_tools)),
	  agent_mode(o.agent_mode), project(o.project), tty_endpoint(o.tty_endpoint), view(clone(o.view)) {}
	AgentSessionInfo(AgentSessionInfo&&) = default;
	AgentSessionInfo& operator=(const AgentSessionInfo& o) {
		id = o.id;
		name = o.name;
		workspace_dir = o.workspace_dir;
		provider_endpoint = o.provider_endpoint;
		api_key_reference = o.api_key_reference;
		model_name = o.model_name;
		status = o.status;
		usage_report = o.usage_report;
		last_error = o.last_error;
		pending_messages = clone(o.pending_messages);
		max_steps = o.max_steps;
		shell_timeout_secs = o.shell_timeout_secs;
		created = o.created;
		updated = o.updated;
		modified = o.modified;
		accessed = o.accessed;
		needs_review = o.needs_review;
		archived = o.archived;
		pinned = o.pinned;
		pin_order = o.pin_order;
		linked_workspace = o.linked_workspace;
		thinking_effort = o.thinking_effort;
		approval_mode = o.approval_mode;
		approved_tools = clone(o.approved_tools);
		agent_mode = o.agent_mode;
		project = o.project;
		tty_endpoint = o.tty_endpoint;
		view = clone(o.view);
		return *this;
	}
	AgentSessionInfo& operator=(AgentSessionInfo&&) = default;

	void Jsonize(JsonIO& json) {
		json("id", id)
		    ("name", name)
		    ("workspace_dir", workspace_dir)
		    ("provider_endpoint", provider_endpoint)
		    ("api_key_reference", api_key_reference)
		    ("model_name", model_name)
		    ("status", status)
		    ("usage_report", usage_report)
		    ("last_error", last_error)
		    ("pending_messages", pending_messages)
		    ("max_steps", max_steps)
		    ("shell_timeout_secs", shell_timeout_secs)
		    ("created", created)
		    ("updated", updated)
		    ("modified", modified)
		    ("accessed", accessed)
		    ("needs_review", needs_review)
		    ("archived", archived)
		    ("pinned", pinned)
		    ("pin_order", pin_order)
		    ("linked_workspace", linked_workspace)
		    ("thinking_effort", thinking_effort)
		    ("approval_mode", approval_mode)
		    ("approved_tools", approved_tools)
		    ("agent_mode", agent_mode)
		    ("project", project)
		    ("tty_endpoint", tty_endpoint)
		    .Var("view", view, [](JsonIO& io, VectorMap<String, String>& m) { StringMap(io, m); });
	}
};

struct AgentMessageRateLimits {
	int per_minute = 6;
	int per_five_minutes = 20;
	int per_hour = 100;
	int per_six_hours = 300;
};

struct AgentSessionCatalog : Moveable<AgentSessionCatalog> {
	Vector<AgentSessionInfo> sessions;
	Vector<AgentMessageRateEvent> message_events;
	Vector<AgentMessageReceipt> receipts;
	AgentMessageRateLimits rate_limits;
	void Jsonize(JsonIO& json) {
		json("sessions", sessions)("message_events", message_events)("receipts", receipts)
		    ("rate_limits", rate_limits.per_minute)("rate_limits_5m", rate_limits.per_five_minutes)
		    ("rate_limits_1h", rate_limits.per_hour)("rate_limits_6h", rate_limits.per_six_hours);
	}
};

class AgentMessageRateLimiter {
public:
	void SetLimits(const AgentMessageRateLimits& limits) { limits_ = limits; }
	const AgentMessageRateLimits& GetLimits() const { return limits_; }
	void SetEvents(const Vector<AgentMessageRateEvent>& events) { events_ = clone(events); }
	const Vector<AgentMessageRateEvent>& GetEvents() const { return events_; }
	bool IsLimited(const String& sender, const String& recipient, int64 now);
	void Record(const String& sender, const String& recipient, int64 now);

private:
	Vector<AgentMessageRateEvent> events_;
	AgentMessageRateLimits limits_;
	void Prune(int64 now);
};

// STANDARD_TOOLS: shell, file and list tools, run without asking. NO_TOOLS: none.
// APPROVED_TOOLS: the standard tools, and in a session whose approval_mode asks
// (Agent::ApprovalRequired) each call of a tool that NeedsApproval() waits for
// DecideToolApproval. Pause and Shutdown deny a waiting call.
enum class AgentSessionToolPolicy { STANDARD_TOOLS, NO_TOOLS, APPROVED_TOOLS };

// A tool call waiting for the user's decision (APPROVED_TOOLS).
struct AgentToolApproval : Moveable<AgentToolApproval> {
	String session_id;
	String request_id; // the tool call id
	String tool;       // "shell", "file_write", "file_edit"
	String arguments;  // the call's raw JSON arguments
	String summary;    // the shell command, or the file path of a file tool
	String directory;  // where it would run: the linked workspace, else the session workspace
	int64 created = 0;
};

// One question inside an ask_question batch (Seppo 2026-12-31). Explicit copy operations keep
// the enclosing record copy-assignable: staged-Core Vectors are move-only, so the batch rides
// in a fixed array sized by s_MaxAskQuestions instead.
struct AgentQuestionItem {
	String text;             // the question as the model phrased it
	String options;          // selectable answers, one per line; empty = free-form only
	String answer;           // what the operator gave for THIS question
	bool answered = false;
	AgentQuestionItem() {}
	AgentQuestionItem(const AgentQuestionItem& o)
		: text(o.text), options(o.options), answer(o.answer), answered(o.answered) {}
	AgentQuestionItem& operator=(const AgentQuestionItem& o) {
		if(this != &o) { text = o.text; options = o.options; answer = o.answer; answered = o.answered; }
		return *this;
	}
};

enum { s_MaxAskQuestions = 12 };

// The questions a running session raised through its ask_question tool, waiting for the
// operator's answers (Seppo 2026-12-30, batched 2026-12-31): the TUI shows them as a
// questionnaire popup with per-question pages and a review overview before submitting.
// One batch waits per session; a single-item batch behaves exactly like the old one-question ask.
struct AgentQuestion : Moveable<AgentQuestion> {
	String session_id;
	String request_id;
	AgentQuestionItem items[s_MaxAskQuestions];
	int count = 0;
	int64 created = 0;
	int AskCount() const { return count < 0 ? 0 : (count > s_MaxAskQuestions ? s_MaxAskQuestions : count); }
	const AgentQuestionItem& Item(int i) const { return items[i < 0 ? 0 : (i >= count ? count - 1 : i)]; }
	int AnsweredCount() const {
		int n = 0;
		for(int i = 0; i < AskCount(); i++)
			if(items[i].answered)
				n++;
		return n;
	}
	bool AllAnswered() const { return AskCount() > 0 && AnsweredCount() == AskCount(); }
	int FirstUnanswered() const {
		for(int i = 0; i < AskCount(); i++)
			if(!items[i].answered)
				return i;
		return -1;
	}
};

// TEXT_AND_REASONING_DELTAS also streams the visible reasoning (REASONING_DELTA events, in the same
// per-turn sequence as the text deltas).
enum class AgentSessionTextStreamPolicy { NON_STREAMING, TEXT_DELTAS, TEXT_AND_REASONING_DELTAS };

// STREAM_ERROR was ERROR until 2026-12-26: the Windows SDK's wingdi.h carries a legacy
// "#define ERROR 0" that Core.h's win32 branch pulls into every translation unit, and a
// macro-expanded enumerator is a syntax error -- keep new kinds away from WinAPI macro names.
// RESPONSE_START (appended last so older wire peers keep their kind values) marks the beginning
// of each provider request WITHIN a turn after the first one; accumulating consumers use it to
// keep multi-response turns from fusing into run-on text at the message boundaries.
enum class AgentSessionStreamKind { TEXT_DELTA, COMPLETE, STREAM_ERROR, CANCELLED, REASONING_DELTA, RESPONSE_START };

struct AgentSessionStreamEvent : Moveable<AgentSessionStreamEvent> {
	String session_id;
	String turn_id;
	int64 sequence = 0;
	AgentSessionStreamKind kind = AgentSessionStreamKind::TEXT_DELTA;
	String text;
	String error;
};

class AgentSessionRuntime : NoCopy {
public:
	// attach_remote (task 9 D2): ask to run attached to an already-listening broker instead of
	// hosting one -- no local listener binds, no catalog is loaded or written here, and every
	// operation forwards over the RPC verbs while a background subscription feeds WhenChanged /
	// WhenStream as if the sessions were local. Probed once at construction; when nothing alive
	// answers (or the platform lacks the POSIX transport this needs) the runtime falls back to
	// its normal embedded behavior, so callers can request attach unconditionally and check
	// IsRemote() to learn which mode they got. Callers that must never bind (tests, ingestion
	// hosts) keep using the default false.
	explicit AgentSessionRuntime(
		const String& catalog_path = String(),
		Function<LlmProvider*(const AgentSessionInfo&)> provider_factory = {},
		AgentSessionToolPolicy tool_policy = AgentSessionToolPolicy::STANDARD_TOOLS,
		AgentSessionTextStreamPolicy stream_policy = AgentSessionTextStreamPolicy::NON_STREAMING,
		bool attach_remote = false);
	~AgentSessionRuntime();
	AgentSessionToolPolicy GetToolPolicy() const { return tool_policy_; }
	// Which side of the wire this instance is on: false = embedded (hosts sessions), true =
	// attached (forwards them). RemotePid() is the owning process from its server_info reply
	// (0 until known); AttachNote() explains a fallback for the UI footer.
	bool IsRemote() const { return remote_; }
	int RemotePid() const { return remote_pid_; }
	String AttachNote() const { return attach_note_; }

	// Events run on the calling thread, including agent worker threads.
	Event<const String&> WhenChanged;
	// Optional provider injection for deterministic tests; the caller owns the returned provider.
	Function<LlmProvider*(const AgentSessionInfo&)> WhenProvider;
	// Synchronous worker-thread callback. Copy the event and marshal it to a UI thread if needed.
	Event<const AgentSessionStreamEvent&> WhenStream;
	// APPROVED_TOOLS: a tool call started waiting (worker thread, after WhenChanged).
	Event<const AgentToolApproval&> WhenToolApproval;

	bool Load();
	bool Create(const String& name, const AgentConfig& config, String& id, String& error);
	bool Import(const String& name, const String& session_id, const AgentConfig& config,
	            String& id, String& error);
	bool Send(const String& id, const String& text, String& error);
	bool SendFrom(const String& sender_id, const String& recipient_id, const String& text,
	              bool& waits_for_approval, String& error, const String& request_id = String());
	bool ApprovePending(const String& recipient_id, const String& message_id, bool override_limit,
	                    String& error);
	bool Pause(const String& id, String& error);
	bool Resume(const String& id, bool approve_pending, String& error);
	bool SetModel(const String& id, const String& model, String& error);
	// Reasoning effort for the session's next requests (AgentConfig::thinking_effort:
	// 0 = model default, 1 low, 2 medium, 3 high). Rejected while the session runs.
	bool SetThinkingEffort(const String& id, int effort, String& error);
	// The session's approval mode (AgentConfig::mode: "confirm", "human" or "yolo").
	// Allowed while the session runs; it applies to the next tool call.
	bool SetApprovalMode(const String& id, const String& mode, String& error);
	// The session's agent mode (AgentSessionInfo::agent_mode; IsAgentMode). Allowed while the
	// session runs; it applies to the next turn.
	bool SetAgentMode(const String& id, const String& mode, String& error);
	static bool IsAgentMode(const String& mode);
	// Stores one entry of the session's view state (AgentSessionInfo::view) in the catalog. An
	// empty value removes the key. Allowed while the session runs; it changes neither the
	// conversation nor the session's times and does not notify WhenChanged.
	bool SetViewState(const String& id, const String& key, const String& value, String& error);
	// Compaction (Agent::Compact): an idle session summarizes its conversation in one request
	// without tools; the summary becomes the start of the model's context. It runs on the session's
	// worker like a turn (status running, text deltas streamed, then ready or error). `instructions`
	// empty = Agent::CompactionPrompt().
	bool Compact(const String& id, String& error, const String& instructions = String());
	// Runs a command the user typed on the session's worker (Agent::RunLocalCommand): no model
	// request; under APPROVED_TOOLS it waits for DecideToolApproval like a model's shell call
	// (the session's approval mode and "don't ask again" apply). The call and its output are
	// local messages of the conversation (shown, never sent to the model). Idle sessions only;
	// NO_TOOLS sessions have no shell.
	bool RunShell(const String& id, const String& command, String& error);
	// The tool call this session is waiting on (APPROVED_TOOLS), if any.
	bool GetToolApproval(const String& id, AgentToolApproval& approval) const;
	// Decides the waiting call `request_id`. APPROVE_FOR_SESSION also approves later calls
	// of the same tool in this session until the runtime ends (not stored in the catalog).
	bool DecideToolApproval(const String& id, const String& request_id, AgentToolDecision decision,
	                        String& error);
	// The questions this session waits on from its ask_question tool, if any.
	bool GetPendingQuestion(const String& id, AgentQuestion& question) const;
	// Delivers one operator answer: it fills the batch's first unanswered question (partial
	// progress of a multi-question ask; the worker wakes when every question is answered).
	bool AnswerQuestion(const String& id, const String& answer, String& error);
	// Delivers the complete answer set atomically (the overview's "Submit answers"): every slot
	// takes the matching entry and the wait ends even if some entries are empty.
	bool AnswerQuestions(const String& id, const Vector<String>& answers, String& error);
	bool GetInfo(const String& id, AgentSessionInfo& info) const;
	bool GetConversation(const String& id, Conversation& conversation) const;
	// Catalog order. include_archived = false hides archived sessions.
	Vector<AgentSessionInfo> List(bool include_archived = true) const;
	// Archive hides a session from List(false); Restore brings it back. A running or
	// queued session cannot be archived. Neither changes the conversation.
	bool Archive(const String& id, String& error);
	bool Restore(const String& id, String& error);
	// Pins a session (AgentSessionInfo::pinned) or unpins it: a UI lists pinned sessions first.
	// Pinning appends to the pin order (pin_order); unpinning clears it.
	// Allowed in any state, also while it runs; only the catalog entry changes (not updated or
	// modified, so the session keeps its place in time-ordered lists).
	bool SetPinned(const String& id, bool pinned, String& error);
	// Renames a session. The name is trimmed; an empty name, a name longer than
	// MAX_SESSION_NAME characters or with control characters, and an unknown id are
	// rejected. Duplicate names are allowed. Safe while the session runs: only the
	// catalog entry changes, not the conversation, workspace, provider or tools.
	// A new name sets updated and modified (Last Modified); the same name changes nothing.
	enum { MAX_SESSION_NAME = 128 };
	bool Rename(const String& id, const String& name, String& error);
	// Sets the session's project tag (AgentSessionInfo::project): trimmed; control characters and
	// names longer than MAX_SESSION_NAME are rejected; an empty string clears the tag. A new value
	// sets updated and modified (Last Modified), as a rename does; the same value changes nothing.
	// Safe while the session runs: only the catalog entry changes, not the conversation or tools.
	bool SetProject(const String& id, const String& project, String& error);
	// Attaches (or detaches, with an empty endpoint) the session's serial console: a unix socket
	// path or a character device, expanded like a workspace path and required to exist. The next
	// tool dispatches see it through AgentConfig::tty_endpoint; the "tty" tool appears with the
	// first turn. Allowed while the session runs -- the channel swap is mutex-guarded and one
	// in-flight call may still reach the old endpoint. A new value sets updated; the same value
	// changes nothing. Connection failure leaves the previous state untouched.
	bool SetTty(const String& id, const String& endpoint, String& error);
	// Links the session to a folder (for example a git repository): its tools run
	// there from the next turn on. The conversation stays where it is stored
	// (workspace_dir). An empty path removes the link. Only an idle session (not
	// running or queued) can be linked, and the path must be an existing folder.
	bool LinkWorkspace(const String& id, const String& path, String& error);
	// Deletes a session: its catalog entry and its conversation file
	// (<workspace_dir>/.sweagent/sessions/<id>.json). Only an idle session can be deleted
	// (not running, queued, stopping, waiting for a tool approval or with a job or input
	// about to run); a paused one can. If the file cannot be removed, the session stays in
	// the catalog and the call fails. The session's worker ends before this returns.
	bool Delete(const String& id, String& error);
	// Moves a session to another workspace folder (SweAgent's form of moving a session to
	// another project directory): its conversation file moves to <folder>/.sweagent/sessions
	// (copied, read back, then the old file removed) and the folder becomes its workspace
	// (workspace_dir and linked_workspace), so its tools run there from the next turn on.
	// Only an idle session (as for Delete) can be moved; the folder must exist and must not
	// hold another conversation file with this id. Moving to where it already is changes
	// nothing. If the old file cannot be removed after the move, the call still succeeds
	// and `error` names the copy that was left behind.
	bool Move(const String& id, const String& folder, String& error);
	// Records that a user opened or left the session (AgentSessionInfo::accessed).
	bool MarkAccessed(const String& id, String& error);
	// Seconds since the epoch for every timestamp the runtime writes; the default is
	// time(nullptr). Deterministic tests and replays install a fake clock.
	void SetClock(Function<int64()> clock);
	int64 Now() const;
	String GetBrokerPath() const { return broker_path_; }
	// Embedded: this instance's own listener. Attached: the daemon last proved reachable
	// (true after a successful RPC, false once one fails -- UIs can show that as offline).
	bool IsBrokerReady() const { return remote_ ? remote_alive_.load() : broker_ready_; }
	// What startup did about a broker path a previous instance still held: empty when there
	// was no collision, else what happened ("took over ... from PID n") or why it failed.
	String BrokerTakeover() const { return broker_takeover_; }
	AgentMessageRateLimits GetRateLimits() const;
	static bool RequestBroker(const String& socket_path, const ValueMap& request,
	                          ValueMap& response, String& error);
	// Attach-mode support for UIs that may spawn the daemon themselves (task 9 D2): the broker
	// path an embedded instance would bind for a given catalog (env override included), and a
	// bounded liveness probe answering with the owner's PID -- 0 means nobody home (an older
	// daemon without server_info also reads as 0: spawning a new one takes the path over).
	static String ResolveBrokerPathFor(const String& catalog_path);
	static int ProbeDaemon();
	void SetRateLimits(const AgentMessageRateLimits& limits);

	// ---- Task 9 (agent daemons + attach protocol), phase D1 ----
	// The config the "spawn" broker RPC creates sessions from when the caller passes no
	// per-call overrides. A daemon installs its AuthStore-loaded settings here at startup;
	// the catalog keeps ${file:...} indirection only -- never a resolved secret.
	void SetDefaultSpawnConfig(const AgentConfig& config) { default_spawn_config_ = config; }
	const AgentConfig& DefaultSpawnConfig() const { return default_spawn_config_; }
	// Push subscription: sink is called on every state change with one NDJSON line
	// ({"event":"session",...}; no trailing newline), filtered to `only` when non-empty.
	// Sinks fire on worker threads and may block -- the runtime serializes them per
	// subscription, so a slow subscriber delays only itself. Returns the unsubscribe
	// token (0 on failure).
	int SubscribeBrokerEvents(std::function<void(const String&)> sink,
	                          const Vector<String>& only = Vector<String>());
	void UnsubscribeBrokerEvents(int token);
	// The admin control bus (Seppo, 2027-01-02): one NDJSON line to EVERY subscriber,
	// ignoring the per-session filters -- attached seats act on {"event":"control",...}
	// lines themselves (restart et al). BrokerSubscribers() counts the live subscriptions,
	// which the "admin"/"status" answer reports back to the sender.
	void EmitBrokerControl(const ValueMap& payload);
	int  BrokerSubscribers();

	void Shutdown();

private:
	struct RuntimeSession;
	String catalog_path_;
	String broker_path_;
	AgentSessionToolPolicy tool_policy_ = AgentSessionToolPolicy::STANDARD_TOOLS;
	AgentSessionTextStreamPolicy stream_policy_ = AgentSessionTextStreamPolicy::NON_STREAMING;
	mutable std::mutex mutex_;
	mutable std::mutex clock_mutex_;
	Function<int64()> clock_;
	std::vector<std::unique_ptr<RuntimeSession>> sessions_;
	AgentMessageRateLimiter rate_limiter_;
	Vector<AgentMessageReceipt> receipts_;
	bool shutting_down_ = false;
	bool broker_ready_ = false;
	std::atomic<bool> broker_stop_ = false;
	std::atomic<int> broker_fd_ = -1;
	std::thread broker_thread_;
	String broker_takeover_;
	AgentConfig default_spawn_config_;

	// Broker push subscriptions (task 9 D1). One entry per held "subscribe" connection;
	// each carries its own write mutex so concurrent Notify calls never interleave a
	// partial line on the same socket. Guarded by broker_sinks_mutex_.
	struct BrokerSink {
		int64 token = 0;
		Vector<String> only;   // session-id filter; empty = every session
		std::mutex write_mutex;
		std::function<void(const String&)> fn;
	};
	std::mutex broker_sinks_mutex_;
	std::vector<std::shared_ptr<BrokerSink>> broker_sinks_;
	int64 broker_sink_seq_ = 0;
	// Concurrent broker clients (task 9 D1): a held "subscribe" connection streams events for
	// as long as the peer watches, so accepting cannot stay serial -- every accepted client is
	// served on its own thread. Each carries a done flag so finished handlers can be reaped
	// (and their stacks released) between accepts instead of piling up over the daemon's life.
	struct BrokerClientConn {
		std::thread thread;
		std::shared_ptr<std::atomic<bool>> done;
	};
	std::mutex client_conns_mutex_;
	std::vector<BrokerClientConn> client_conns_;
	void ReapBrokerClients();
	void EmitBrokerState(const String& id);
	void DispatchSinkLines(const String& line, const String& session_id);
	void RelayStreamEvent(const AgentSessionStreamEvent& event);
	// Task 9 D3: approval raise/resolution lines for subscribers (phase "raised"/"resolved").
	void RelayApproval(const AgentToolApproval& approval, const char* phase, int decision);

	// ---- Task 9 D2: attach mode internals ----
	bool remote_ = false;
	int remote_pid_ = 0;
	// mutable: const queries (GetInfo/List RPCs through RemoteCall) record liveness -- std
	// atomics only promise constness for loads, never for stores.
	mutable std::atomic<bool> remote_alive_{false};
	String attach_note_;
	std::atomic<bool> attach_stop_{false};
	std::thread attach_thread_;
	// One RPC round trip to the owning process (the daemon when attached). Returns false with
	// `error` explaining; a dead daemon surfaces as a connection failure the caller may retry.
	bool RemoteCall(ValueMap& request, ValueMap& response, String& error) const;
	bool RemoteSimple(const char* command, const String& id, String& error) const;
	bool RemoteKeyVal(const char* command, const String& id, const char* key,
	                  const String& value, String& error) const;
	bool RemoteBoolKey(const char* command, const String& id, const char* key,
	                   bool value, String& error) const;
	// Held-subscription pump: subscribe once, dispatch every NDJSON line to WhenChanged /
	// WhenStream / WhenToolApproval, reconnect with backoff while the object lives. POSIX-only
	// body; other platforms never start it.
	void RunAttachSubscription();

	RuntimeSession* FindLocked(const String& id) const;
	std::unique_ptr<RuntimeSession> MakeSession(const AgentSessionInfo& info, bool recovered);
	void RunSession(RuntimeSession* session);
	bool WaitToolApproval(RuntimeSession* session, const ToolCall& call, const ValueMap& args);
	String RaiseQuestion(RuntimeSession* session, const Vector<String>& texts, const Vector<String>& options);
	bool QueueJob(const String& id, int job, const String& text, String& error);
	bool SaveCatalogLocked();
	void Notify(const String& id);
	void StartBroker();
	void StopBroker();
	void RunBroker();
	// int64 so a Windows SOCKET (UINT_PTR) fits without truncation; POSIX fds are ints anyway.
	void HandleBrokerClient(int64_t fd);
	void PruneReceiptsLocked(int64 now);
	bool SetArchivedLocked(const String& id, bool archived, String& error);
	bool IsBusyLocked(const RuntimeSession& session) const;
	bool QueueMessageLocked(RuntimeSession& recipient, const String& sender, const String& text,
	                        bool rate_limited, String& error, String* message_id = nullptr);
};

#endif
