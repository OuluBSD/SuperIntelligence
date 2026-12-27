#ifndef _SweAgent_SwarmOrchestrator_h_
#define _SweAgent_SwarmOrchestrator_h_

// Header-contract note: like its siblings, this file is included from INSIDE
// SweAgent.h's NAMESPACE_UPP block -- it must not open its own namespace, and
// stays free of Manager includes (the queue adapter lives in the .cpp, where
// <Manager/Manager.h> is allowed after the umbrella, PlansTool.cpp style).

// Task 10 O1 core: single-memory-repo swarm orchestration (design:
// docs/swarm-orchestration-design.md, APPROVED 2026-12-27). One orchestrator
// drives N workers through a virtual transport interface; ONE parameter picks
// the backend: ThreadWorkerTransport keeps every worker as a lean in-process
// AgentSessionRuntime session, ProcessWorkerTransport gives each worker its OWN
// backend process (SweAgentBrokerHost --daemon, per-worker catalog => isolated
// socket) reached over the attach protocol -- the slow stack Seppo ordered first
// so the TUI frontends get bug-hunted under real swarm load from day one.
//
// The push envelope is the trust unit (Seppo Q2): SwarmPush carries content ONLY
// -- no identity fields exist to forge. Each transport stamps `from` (its fixed
// identity) and `created` at delivery time, below the content layer, so a worker
// cannot spoof who sent what. Delivery fires WhenDelivered with the stamped
// envelope for telemetry and proofs. Worker-to-worker direct channels, mailbox
// retries and board-aware scheduling land in O2; this phase is transport,
// attributed injection, the minimal assignment loop and the budget envelope.

struct SwarmMessage : Moveable<SwarmMessage> {
	String from;               // transport-stamped sender identity (never caller-set)
	String to;                 // worker id or "*" (broadcast)
	Vector<String> tags;       // routing/semantic tags ("assignment", "brief", ...)
	Vector<String> projects;   // related project slugs (<org>/<repo>)
	String body;               // payload; may itself mention anything -- never trusted as identity
	int64 created = 0;         // transport clock at delivery

	void Jsonize(JsonIO& json) {
		json("from", from)("to", to)("tags", tags)("projects", projects)
		   ("body", body)("created", created);
	}
};

// Push intent WITHOUT identity: the anti-spoofing invariant is structural -- there
// is no member here that could carry a forged sender.
struct SwarmPush : Moveable<SwarmPush> {
	String to;
	Vector<String> tags;
	Vector<String> projects;
	String body;

	void Jsonize(JsonIO& json) {
		json("to", to)("tags", tags)("projects", projects)("body", body);
	}
};

// O2e swarm mailbox: an append-only JSONL bus under the Plans root
// (<root>/.sweagent-swarm/mail.jsonl), same shape as the board journal. The
// `sender` field is recorded by the APPEND side from the dispatch context (the
// session's own id -- never model-chosen text), and the delivering transport still
// stamps `from`/`created` below the content layer at injection time, so worker
// output can never manufacture identity lines. Consumers keep their own cursor;
// the orchestrator persists one per run owner so entries are never re-delivered.
struct SwarmMail : Moveable<SwarmMail> {
	String to;              // worker name or "*"
	Vector<String> tags;
	Vector<String> projects;
	String body;
	String sender;          // pinned at append time from the dispatch context
	int64 appended = 0;     // clock seconds stamped by Append when unset

	void Jsonize(JsonIO& json) {
		json("to", to)("tags", tags)("projects", projects)("body", body)
		   ("sender", sender)("appended", appended);
	}
};

class SwarmMailbox {
public:
	explicit SwarmMailbox(const String& plans_root);
	// Appends one entry (stamps `appended` when unset). False + error on failure.
	bool Append(SwarmMail& mail, String& error);
	// Full replay in arrival order; junk lines are skipped like the board's.
	Vector<SwarmMail> ReadAll(String& error) const;
	// Per-consumer delivery cursors (plain integer files beside the journal): the
	// count of lines already injected, so restarts never redeliver history.
	int64 ReadCursor(const String& consumer, String& error) const;
	bool WriteCursor(const String& consumer, int64 lines, String& error);

private:
	String dir_;   // <root>/.sweagent-swarm; mail.jsonl + cursor-<consumer> live here
};

// The worker-side sender (Seppo Q2 "messages push worker-to-worker"): appends to
// the swarm mailbox. The sender identity is ALWAYS the dispatching session's id --
// a 'from'/'sender' parameter does not exist here on purpose, which is what keeps
// the attributed-message invariant intact across processes.
class SwarmMessageTool : public Tool {
public:
	virtual String GetName() const override { return "swarm_message"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
	void SetSessionContext(const ToolSessionContext& ctx) override { session_ctx = ctx; }
	ToolSessionContext session_ctx;
};

struct SwarmWorkItem : Moveable<SwarmWorkItem> { // Moveable: the staged Vector gates on Upp guests
	int seq = 0;
	String title;
	String status = "open";
	int urgency = 3;          // 1 most urgent (Plans convention)
	String description;
	String instructions;

	void Jsonize(JsonIO& json) {
		json("seq", seq)("title", title)("status", status)("urgency", urgency)
		   ("description", description)("instructions", instructions);
	}
};

struct SwarmWorkerSpec : Moveable<SwarmWorkerSpec> {
	String name;              // unique within the swarm; becomes the session name
	String brief;             // role/goal text delivered as the spawn message
	String project_tag;       // plans/memory focus for the session (optional)
	String model_name;        // optional override; empty = backend default
	String workspace_dir;     // optional per-worker override; empty = swarm default

	void Jsonize(JsonIO& json) {
		json("name", name)("brief", brief)("project_tag", project_tag)
		   ("model_name", model_name)("workspace_dir", workspace_dir);
	}
};

struct SwarmBudget {
	int max_workers = 4;          // hard spawn cap
	int max_run_seconds = 600;    // wall ceiling for the whole run
	int steps_per_worker = 10;    // AgentConfig::max_steps ceiling per session
	double cost_limit = 3.0;      // per-session cost ceiling (config cost_limit)
};

struct SwarmAssignment : Moveable<SwarmAssignment> {
	int seq = 0;
	String title;
	String worker;            // receiving worker id
	bool delivered = false;
	bool refusal = false;     // true for cap refusals (no work item behind them)
	String reason;            // why NOT delivered/assigned (cap, budget, cancel, ...)

	void Jsonize(JsonIO& json) {
		json("seq", seq)("title", title)("worker", worker)("delivered", delivered)
		   ("refusal", refusal)("reason", reason);
	}
};

// O2a: a queued message that never reached its worker. Surfaced in the result and
// via WhenUndeliverable -- mailbox messages are NEVER silently dropped (design:
// "undeliverable-after-budget surfaces in the result").
struct SwarmUndeliverable : Moveable<SwarmUndeliverable> {
	String to;                // intended recipient (worker id or "*")
	Vector<String> tags;      // routing tags as sent
	String body;              // payload as sent (forensics; small by construction)
	String reason;            // why it never landed ("unknown worker ...", budget, ...)
	int attempts = 0;         // delivery attempts made before giving up
	int64 queued_at = 0;      // clock seconds when it entered the mailbox

	void Jsonize(JsonIO& json) {
		json("to", to)("tags", tags)("body", body)("reason", reason)
		   ("attempts", attempts)("queued_at", queued_at);
	}
};

struct SwarmResult : Moveable<SwarmResult> {
	bool success = false;
	String status;            // "completed" | "budget-exhausted" | "cancelled" | "error"
	Vector<SwarmAssignment> assignments;
	int pushes_sent = 0;      // deliveries confirmed by a transport (incl. briefs)
	int pushes_queued = 0;    // mailbox messages that needed at least one retry (O2a)
	Vector<SwarmUndeliverable> undeliverable; // messages that never landed (O2a)
	// O2c board-aware scheduling telemetry: Consult scans made before assignment and
	// assignment rounds skipped because a foreign claim held the item's area. These
	// counts ARE the shared-checkout tripwire signal (Seppo Q3: collision avoidance
	// must demonstrably work before one checkout stays the default).
	int board_consults = 0;
	int board_deferrals = 0;
	int mails_delivered = 0;   // swarm-mailbox entries injected during the run (O2e)
	int64 wall_ms = 0;
	String note;              // accounting summary / error detail

	void Jsonize(JsonIO& json) {
		json("success", success)("status", status)("pushes_sent", pushes_sent)
		   ("pushes_queued", pushes_queued)("board_consults", board_consults)
		   ("board_deferrals", board_deferrals)("mails_delivered", mails_delivered)
		   ("wall_ms", wall_ms)("note", note);
	}
};

// Virtual worker transport (Seppo Q1): the orchestrator never knows whether its
// workers are threads or processes. Implementations stamp every delivery.
class IWorkerTransport {
public:
	virtual ~IWorkerTransport() {}
	virtual String ModeName() const = 0;   // "thread" | "process" (reporting)
	virtual String Identity() const = 0;   // the value stamped as `from` on every push
	// Start one worker; the brief rides as the first stamped push ("brief" tag).
	virtual bool Spawn(const SwarmWorkerSpec& spec, String& error) = 0;
	// Deliver content to one worker (`to`) or all ("*"). Stamps from/created below
	// the content layer; fires WhenDelivered with the stamped envelope on success.
	virtual bool Push(const SwarmPush& content, String& error) = 0;
	// Mailbox relay delivery (O2e): the RECORDED sender identity (pinned by the
	// dispatch context when the message was appended -- never model-chosen text)
	// rides in the same stamped slot as the transport's own identity. Empty falls
	// back to Identity(); the default degrades to a plain Push.
	virtual bool PushAs(const String& stamped_from, const SwarmPush& content, String& error) {
		return Push(content, error);
	}
	// Current session status string ("ready"/"running"/... ; "" when unknown).
	virtual String WorkerStatus(const String& worker) = 0;
	// Blocks until the worker reports "ready" (or timeout_ms elapses). False on timeout.
	bool WaitReady(const String& worker, int timeout_ms);
	// Release everything (sessions and, in process mode, backend processes).
	virtual void StopAll() = 0;

	// Fires on the PUSHING thread with the stamped envelope after a successful delivery.
	Event<const SwarmMessage&> WhenDelivered;

protected:
	// Builds the canonical stamped envelope text delivered into sessions.
	static String BuildEnvelope(const String& from, const SwarmPush& content, int64 created);
};

// Lean mode: one embedded AgentSessionRuntime hosts every worker session. Workers run
// under APPROVED_TOOLS with an always-approve hook standing in for a human, so tool
// calls keep passing through the approval machinery where SWEAGENT_BOARD_ENFORCE can
// auto-deny contested writes before any grant surfaces.
class ThreadWorkerTransport : public IWorkerTransport {
public:
	// catalog: session catalog + broker home for these workers. base_config: merged
	// underneath each spawn (AuthStore-loaded defaults in live runs; test-minimal in
	// demos). provider_factory injects deterministic providers (owned by the caller).
	ThreadWorkerTransport(String catalog_path, AgentConfig base_config,
	                      Function<LlmProvider*(const AgentSessionInfo&)> provider_factory = {});
	virtual String ModeName() const { return "thread"; }
	virtual String Identity() const { return identity_; }
	virtual bool Spawn(const SwarmWorkerSpec& spec, String& error);
	virtual bool Push(const SwarmPush& content, String& error);
	virtual bool PushAs(const String& stamped_from, const SwarmPush& content, String& error);
	virtual String WorkerStatus(const String& worker);
	virtual void StopAll();
private:
	String identity_;
	AgentConfig base_config_;
	AgentSessionRuntime runtime_;
	// Parallel arrays, not a Map: this staged Core carries neither (Memory catalog).
	Vector<String> worker_names_;
	Vector<String> session_ids_;
	std::mutex mutex_;
};

// Slow-stack mode: one SweAgentBrokerHost --daemon process per worker (own catalog
// => own derived socket), an attach runtime per daemon, and a SweAgentTui frontend
// can join any of them (SWEAGENT_BROKER_SOCKET=<that socket>) as a monitor.
//
// Two ways daemons come to exist: default SPAWN (the transport launches each
// backend itself and waits for its READY line) and ADOPT (construct with
// adopt_existing=true): the harness already booted the backends -- however it
// likes, tmux-wrapped or not -- at the conventional catalog locations under
// scratch_root/workers/<name>/sessions.json, and the transport only attaches.
// Adoption is what makes external monitors and hand-rolled stacks first-class.
// Daemon-hosted workers keep the same unattended contract: each attach facade
// auto-approves relayed approval events (clean calls), while contested writes die
// at the daemon's enforcement fence before any raise ever surfaces.
class ProcessWorkerTransport : public IWorkerTransport {
public:
	// scratch_root: per-worker catalogs/dirs live under it. host_override: explicit
	// SweAgentBrokerHost binary; empty = PATH search. ready_timeout_secs bounds each
	// daemon boot probe. adopt_existing: attach-only mode (see above).
	ProcessWorkerTransport(String scratch_root, String host_override = String(),
	                       int ready_timeout_secs = 30, bool adopt_existing = false);
	~ProcessWorkerTransport();
	virtual String ModeName() const { return "process"; }
	virtual String Identity() const { return identity_; }
	virtual bool Spawn(const SwarmWorkerSpec& spec, String& error);
	virtual bool Push(const SwarmPush& content, String& error);
	virtual bool PushAs(const String& stamped_from, const SwarmPush& content, String& error);
	virtual String WorkerStatus(const String& worker);
	virtual void StopAll();
private:
	struct Daemon { // move-only by its unique_ptr members; held via unique_ptr below
		String worker;
		String workspace;         // per-worker override carried into the spawn call
		String model;             // optional model override for the daemon's defaults
		String catalog;
		std::unique_ptr<LocalProcess> process;   // the backend process
		std::unique_ptr<AgentSessionRuntime> client; // attach-mode facade
		String session_id;                        // the worker's session inside the daemon
		bool alive = false;
	};
	static String FindBrokerHost();
	bool BootDaemon(Daemon& d, String& error);   // launch + READY wait + attach + create
	bool AttachAndCreate(Daemon& d, String& error); // attach probe + session create (shared tail)
	String identity_;
	String scratch_root_;
	String host_override_;
	int ready_timeout_secs_;
	bool adopt_existing_;
	// Raw pointers with manual ownership: the staged Vector static-asserts away
	// std::unique_ptr elements, so ~ProcessWorkerTransport/StopAll delete them.
	Vector<Daemon*> daemons_;
	std::mutex mutex_;
};

struct SwarmConfig {
	String goal;                    // supervisor context woven into every assignment
	String workspace_dir;           // the ONE shared checkout (Seppo Q3)
	String plans_project;           // <org>/<repo> whose task queue feeds assignment;
	                                // empty falls back to inline_items below
	Vector<SwarmWorkItem> inline_items; // hermetic feed for demos/tests
	// O2a mailbox feed: messages delivered DURING the run through retrying mailboxes
	// (nudges from cron wiring, relays, supervisor steer). A message that cannot land
	// surfaces in SwarmResult::undeliverable instead of vanishing.
	Vector<SwarmPush> mail_pushes;
	// O2d supervisor nudges: when > 0, every nudge_every_secs the orchestrator pushes
	// a tagged "nudge" message to each spawned worker through the mailbox (continue,
	// consult the board, report progress). 0 = off. Worker-owned crons (CronScheduler
	// jobs executed inside their own sessions) are the companion mechanism; the tools
	// stay unregistered until a runtime-side executor exists -- supervisors nudge now.
	int nudge_every_secs = 0;
	// O2e file-based swarm mailbox (Seppo: "file-based swarm mailbox + broker relay
	// 'you got mail' signal"). When true, the run consumes
	// <PlansRoot>/.sweagent-swarm/mail.jsonl: entries appended by any session's
	// swarm_message tool are injected into their targets as transport-stamped turns.
	// Off by default so hermetic demos never touch a real Plans root. The broker-side
	// push signal that accelerates the tail is the flagged follow-up; delivery here
	// rides the assignment tick (sub-second under load).
	bool swarm_mailbox = false;
	SwarmBudget budget;
	Vector<SwarmWorkerSpec> workers;
	String transport = "thread";    // "thread" | "process"
	String process_root;            // scratch root for process-mode daemons
	bool adopt_daemons = false;     // process mode: attach to harness-booted backends
	                                // at <process_root>/workers/<name>/sessions.json
};

// The supervisor: spawns workers, walks the work list highest-urgency-first,
// pushes assigned items to idle workers, stops on budgets/cancel. Completion
// tracking through the Plans tools and board-aware gating land in O2; O1 counts
// DELIVERIES as assignments (the transport confirms every push).
class SwarmOrchestrator {
public:
	Event<const String&> WhenStatus;
	Event<const SwarmAssignment&> WhenAssigned;
	// O2a: fires on the orchestrator thread for every mailbox message that never
	// landed (before Run returns), so telemetry and proofs can watch drops live.
	Event<const SwarmUndeliverable&> WhenUndeliverable;
	// Deterministic provider injection for thread-mode demos/tests (owned by the
	// caller); ignored in process mode, where daemons load their own settings.
	Function<LlmProvider*(const AgentSessionInfo&)> provider_factory;
	SwarmResult Run(const SwarmConfig& config, Function<bool()> cancel_requested);
};

#endif