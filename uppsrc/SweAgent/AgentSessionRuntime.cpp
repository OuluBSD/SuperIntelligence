#include "SweAgent.h"
#include <functional>
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#endif
#if defined(PLATFORM_WIN32)
// Raw Winsock for the loopback broker transport plus the kernel32 process calls used by the
// takeover escalation. Core.h already includes winsock2.h/ws2tcpip.h before windows.h on
// win32; these repeats are guarded no-ops that keep this file's dependencies visible at top.
// iphlpapi backs GetExtendedTcpTable -- the owner-PID lookup that tells a live broker from a
// recycled-port impostor when judging a leftover endpoint descriptor.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#pragma comment(lib, "iphlpapi.lib")
#endif

NAMESPACE_UPP

struct AgentSessionRuntime::RuntimeSession {
	AgentSessionInfo info;
	Agent agent;
	OpenAiCompatibleProvider provider;
	mutable std::mutex snapshot_mutex;
	Conversation snapshot;
	std::mutex wait_mutex;
	std::condition_variable wake;
	std::thread worker;
	std::atomic<bool> shutdown = false;
	std::atomic<bool> paused = true;
	std::atomic<bool> needs_review = false;
	std::mutex stream_mutex;
	String stream_turn_id;
	int64 stream_turn_count = 0;
	int64 stream_sequence = 0;
	String stream_error;
	bool stream_active = false;
	// The first response start of a turn is not relayed: the turn's own beginning already tells
	// consumers where accumulation starts, and keeping the wire identical for single-request
	// turns leaves every existing event-sequence consumer untouched.
	bool stream_first_response = true;
	bool recovered = false;
	// APPROVED_TOOLS: the tool call waiting for a decision; guarded by the runtime's mutex_.
	std::condition_variable approval_wake;
	bool approval_waiting = false;
	int approval_decision = -1; // AgentToolDecision, -1 = none yet
	AgentToolApproval approval;
	ToolApprovalPolicy approval_policy; // APPROVE_FOR_SESSION, by tool name
	// A compaction or a user's shell command waiting for the worker; guarded by the runtime's mutex_.
	std::atomic<int> job{0};      // JOB_NONE, JOB_COMPACT, JOB_SHELL
	String job_text;              // the shell command, or the compaction instructions
	// The session's serial console bridge (info.tty_endpoint); shared with its TtyTool, so
	// disabling never leaves the tool dangling. Null when no tty is attached.
	std::shared_ptr<TtyChannel> tty;
	// Questions raised through the session's ask_question tool, waiting for the operator's
	// answers (Seppo 2026-12-30, batched 2026-12-31); guarded by the runtime's mutex_, woken by
	// question_wake. The per-question answers live in question.items themselves -- partial fills
	// leave question_state at 0 until every item is answered or an explicit submit lands.
	std::condition_variable question_wake;
	bool question_waiting = false;
	int question_state = 0; // 0 = waiting, 1 = answered, anything else = voided
	AgentQuestion question;

	RuntimeSession() : agent(20) {}
};

enum { JOB_NONE, JOB_COMPACT, JOB_SHELL };

// SWEAGENT_BROKER_SOCKET overrides the broker socket path so isolated test runs
// do not collide with a live instance owning the default <catalog>/agent-runtime/sessions.sock.
// On Windows the same path holds a one-line JSON endpoint descriptor (loopback host/port/pid)
// instead of a bound socket file -- see the PLATFORM_WIN32 blocks at the bottom of this file.
static String ResolveBrokerSocketPath(const String& catalog_path)
{
	String override_path = GetEnv("SWEAGENT_BROKER_SOCKET");
	if(!override_path.IsEmpty())
		return override_path;
	return AppendFileName(AppendFileName(GetFileFolder(catalog_path), "agent-runtime"), "sessions.sock");
}

AgentSessionRuntime::AgentSessionRuntime(
	const String& catalog_path, Function<LlmProvider*(const AgentSessionInfo&)> provider_factory,
	AgentSessionToolPolicy tool_policy, AgentSessionTextStreamPolicy stream_policy,
	bool attach_remote)
	: catalog_path_(catalog_path.IsEmpty() ? ConfigFile("neutral_agent_sessions.json") : catalog_path),
	  broker_path_(ResolveBrokerSocketPath(catalog_path_)),
	  tool_policy_(tool_policy), stream_policy_(stream_policy)
{
	WhenProvider = pick(provider_factory);
	if(attach_remote) {
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
		// Probe the path a hosting instance would have bound (task 9 D2 attach decision,
		// Seppo Q1): a live owner answers server_info and this instance becomes a client --
		// no listener binds, the catalog stays untouched here, operations ride the verbs.
		ValueMap request;
		request.Add("command", Value(String("server_info")));
		ValueMap response;
		String error;
		if(RequestBroker(broker_path_, request, response, error)) {
			remote_ = true;
			Value pid = response["pid"];
			if(pid.Is<int>() || pid.Is<double>())
				remote_pid_ = (int)pid;
			remote_alive_.store(true);
			attach_thread_ = std::thread([this] { RunAttachSubscription(); });
			return;
		}
		// Nobody home: fall through to the normal embedded startup (which takes the path over
		// through the takeover ladder when a stale owner left it behind). Callers can ask the
		// example layer to spawn a daemon first; attachment itself never spawns.
		attach_note_ = "no session daemon answered; running embedded";
#else
		attach_note_ = "attach needs the POSIX socket transport; running embedded";
#endif
	}
	StartBroker();
	bool loaded = broker_ready_ && Load();
	if(!loaded && broker_ready_) {
		StopBroker();
		return;
	}
	if(broker_ready_)
		broker_thread_ = std::thread([this] { RunBroker(); });
}

AgentSessionRuntime::~AgentSessionRuntime()
{
	Shutdown();
}

// One JSON-line RPC round trip to the broker owner. The wire helper already bounds connect,
// send and reply reads, so a wedged daemon fails fast instead of parking the caller.
bool AgentSessionRuntime::RemoteCall(ValueMap& request, ValueMap& response, String& error) const
{
	error.Clear();
	if(shutting_down_) {
		error = "session runtime is shutting down";
		return false;
	}
	bool ok = RequestBroker(broker_path_, request, response, error);
	if(ok && AsString(response["ok"]) != "true") {
		Value message = response["message"];
		error = message.Is<void>()
		          ? String("the session broker refused the request")
		          : AsString(message);
		ok = false;
	}
	if(!ok)
		remote_alive_.store(false);
	else
		remote_alive_.store(true);
	return ok;
}

bool AgentSessionRuntime::RemoteSimple(const char* command, const String& id, String& error) const
{
	ValueMap request;
	request.Add("command", Value(String(command)));
	request.Add("id", Value(id));
	ValueMap response;
	return RemoteCall(request, response, error);
}

bool AgentSessionRuntime::RemoteKeyVal(const char* command, const String& id, const char* key,
                                       const String& value, String& error) const
{
	ValueMap request;
	request.Add("command", Value(String(command)));
	request.Add("id", Value(id));
	request.Add(key, Value(value));
	ValueMap response;
	return RemoteCall(request, response, error);
}

bool AgentSessionRuntime::RemoteBoolKey(const char* command, const String& id, const char* key,
                                        bool value, String& error) const
{
	ValueMap request;
	request.Add("command", Value(String(command)));
	request.Add("id", Value(id));
	request.Add(key, Value(value));
	ValueMap response;
	return RemoteCall(request, response, error);
}

void AgentMessageRateLimiter::Prune(int64 now)
{
	for(int i = events_.GetCount() - 1; i >= 0; i--)
		if(now - events_[i].timestamp > 6 * 60 * 60)
			events_.Remove(i);
}

bool AgentMessageRateLimiter::IsLimited(const String& sender, const String& recipient, int64 now)
{
	Prune(now);
	int per_minute = 0, per_five = 0, per_hour = 0, per_six = 0;
	for(const AgentMessageRateEvent& event : events_) {
		bool same_pair = (event.sender == sender && event.recipient == recipient) ||
		                 (event.sender == recipient && event.recipient == sender);
		if(!same_pair || event.timestamp > now)
			continue;
		int64 age = now - event.timestamp;
		if(age < 60) per_minute++;
		if(age < 5 * 60) per_five++;
		if(age < 60 * 60) per_hour++;
		if(age < 6 * 60 * 60) per_six++;
	}
	return per_minute >= limits_.per_minute || per_five >= limits_.per_five_minutes ||
	       per_hour >= limits_.per_hour || per_six >= limits_.per_six_hours;
}

void AgentMessageRateLimiter::Record(const String& sender, const String& recipient, int64 now)
{
	Prune(now);
	AgentMessageRateEvent event;
	event.sender = sender;
	event.recipient = recipient;
	event.timestamp = now;
	events_.Add(event);
}

AgentSessionRuntime::RuntimeSession* AgentSessionRuntime::FindLocked(const String& id) const
{
	for(const auto& session : sessions_)
		if(session->info.id == id)
			return session.get();
	return nullptr;
}

std::unique_ptr<AgentSessionRuntime::RuntimeSession>
AgentSessionRuntime::MakeSession(const AgentSessionInfo& info, bool recovered)
{
	std::unique_ptr<RuntimeSession> session = std::make_unique<RuntimeSession>();
	session->info = info;
	session->recovered = recovered;
	session->paused.store(info.status == "paused" || info.status == "needs review");
	session->needs_review.store(info.needs_review);
	// A tool approved "for this session" stops asking again across resume and daemon restarts.
	session->approval_policy.Adopt(info.approved_tools);
	Agent& agent = session->agent;
	agent.config.session_id = info.id;
	agent.config.workspace_dir = info.workspace_dir;
	agent.config.tool_dir = info.linked_workspace;
	agent.config.provider_endpoint = info.provider_endpoint;
	agent.config.api_key = info.api_key_reference;
	agent.config.model_name = info.model_name;
	agent.config.use_environment_model = false;
	agent.config.thinking_effort = info.thinking_effort;
	agent.config.mode = info.approval_mode;
	agent.tool_mode = info.agent_mode;
	agent.config.max_steps = info.max_steps;
	agent.config.tool_timeout_secs = info.shell_timeout_secs;
	agent.config.system_prompt = PromptStore::Load(info.workspace_dir);
	agent.config.project_tag = info.project;
	agent.config.tty_endpoint = info.tty_endpoint;
	if(!agent.config.api_key.IsEmpty() && !agent.config.api_key.StartsWith("${"))
		return nullptr;

	session->provider.endpoint = info.provider_endpoint;
	session->provider.api_key = info.api_key_reference;
	session->provider.allow_text_action_fallback = false;
	session->provider.timeout_secs = agent.config.timeout_secs;
	session->provider.thinking_effort = info.thinking_effort;
	LlmProvider* provider = WhenProvider ? WhenProvider(info) : nullptr;
	agent.SetProvider(provider ? provider : &session->provider);
	agent.max_steps = info.max_steps;
	if(tool_policy_ == AgentSessionToolPolicy::STANDARD_TOOLS ||
	   tool_policy_ == AgentSessionToolPolicy::APPROVED_TOOLS) {
		ShellTool* shell = new ShellTool;
		shell->SetEnvironment("SWEAGENT_SOCKET", broker_path_);
		shell->SetEnvironment("SWEAGENT_SESSION_ID", info.id);
		String path = GetEnv("PATH");
		String executable_dir = GetFileFolder(GetExeFilePath());
		String bin_dir = GetFileFolder(executable_dir);
		String path_prefix;
		if(!executable_dir.IsEmpty())
			path_prefix << executable_dir << ":";
		if(!bin_dir.IsEmpty() && bin_dir != executable_dir)
			path_prefix << bin_dir << ":";
		if(!path_prefix.IsEmpty())
			shell->SetEnvironment("PATH", path_prefix + path);
		agent.AddTool(shell);
		agent.AddTool(new FileReadTool);
		agent.AddTool(new FileWriteTool);
		agent.AddTool(new FileEditTool);
		agent.AddTool(new ListDirTool);
		agent.AddTool(new PlansTasksTool);
		agent.AddTool(new PlansTaskSetTool);
		// Task 10 O2b: the context board joins the standard set so swarm workers can
		// consult/claim/release areas themselves (pull end of the push/pull duality).
		agent.AddTool(new BoardConsultTool);
		agent.AddTool(new BoardClaimTool);
		agent.AddTool(new BoardReleaseTool);
		// Task 10 O2e: the swarm mailbox sender -- workers push attributed messages
		// to each other; identity is pinned to this session's id at append time.
		agent.AddTool(new SwarmMessageTool);
		// Peek notes (Seppo 2027-01-01): speculative steering threads. Agents read
		// the pending peeks at turn start and answer through the store; answers
		// stay out of transcripts until the operator promotes one. The answering
		// identity is pinned like the mailbox's.
		agent.AddTool(new ListPeeksTool);
		agent.AddTool(new PeekAnswerTool);
		if(agent.config.system_prompt.IsEmpty() ||
		   agent.config.system_prompt.Find("list_peeks") < 0)
			agent.config.system_prompt += "\n\nAt the start of every turn, call list_peeks "
			                              "and consider any 'pending' notes before proceeding; "
			                              "answer a relevant one with peek_answer.";
		// The shared Plans memory scopes join the standard set so sessions can
		// save/recall through the guarded path instead of shelling out to mgr.
		agent.AddTool(new MemorySaveTool);
		agent.AddTool(new MemorySearchTool);
		// The operator questionnaire joins the standard set (Seppo 2026-12-30): questions reach
		// the human as a selectable popup instead of prose choice lists in the reply. The raiser
		// publishes on this session's record and blocks its worker until an answer or a stop.
		AskQuestionTool* ask = new AskQuestionTool;
		RuntimeSession* ask_session = session.get();
		ask->on_ask = [this, ask_session](const Vector<String>& q_texts, const Vector<String>& q_options) {
			return RaiseQuestion(ask_session, q_texts, q_options);
		};
		agent.AddTool(ask);
		// The serial console bridge joins with its attachment (Seppo, 2026-12-30). A channel
		// that cannot connect yet (server still down at daemon load) stays registered: the
		// tool reports the state and Write reconnects when the peer comes back.
		if(!info.tty_endpoint.IsEmpty()) {
			session->tty = std::make_shared<TtyChannel>();
			String tty_error;
			if(!session->tty->Open(info.tty_endpoint, tty_error))
				LOG("AgentSessionRuntime: tty " << info.tty_endpoint << " not connected: " << tty_error);
			TtyTool* tty_tool = new TtyTool;
			tty_tool->channel = session->tty.get();
			agent.AddTool(tty_tool);
		}
	}

	if(SessionStore::Exists(info.workspace_dir, info.id)) {
		if(!agent.ResumeSession(info.id))
			return nullptr;
	}
	else
		agent.PersistSession();
	session->snapshot = agent.conversation;

	RuntimeSession* raw = session.get();
	if(tool_policy_ == AgentSessionToolPolicy::APPROVED_TOOLS)
		agent.WhenApproveTool = [this, raw](const ToolCall& call, const ValueMap& args) {
			return WaitToolApproval(raw, call, args);
		};
	auto delta_event = [this, raw](AgentSessionStreamKind kind) {
		return [this, raw, kind](const String& delta) {
			if(delta.IsEmpty())
				return;
			AgentSessionStreamEvent event;
			{
				std::lock_guard<std::mutex> lock(raw->stream_mutex);
				if(!raw->stream_active)
					return;
				event.session_id = raw->info.id;
				event.turn_id = raw->stream_turn_id;
				event.sequence = raw->stream_sequence++;
				event.kind = kind;
				event.text = delta;
			}
			if(WhenStream)
				WhenStream(event);
			RelayStreamEvent(event); // task 9 D2: same delta over the broker to attached clients
		};
	};
	if(stream_policy_ != AgentSessionTextStreamPolicy::NON_STREAMING)
		agent.WhenTextDelta = delta_event(AgentSessionStreamKind::TEXT_DELTA);
	if(stream_policy_ == AgentSessionTextStreamPolicy::TEXT_AND_REASONING_DELTAS)
		agent.WhenReasoningDelta = delta_event(AgentSessionStreamKind::REASONING_DELTA);
	// Boundary between the provider requests inside one turn (tool rounds). The leading marker
	// of a turn is swallowed so single-request event streams stay byte-identical to before.
	agent.WhenResponseStart = [this, raw] {
		std::lock_guard<std::mutex> lock(raw->stream_mutex);
		if(!raw->stream_active)
			return;
		if(raw->stream_first_response) {
			raw->stream_first_response = false;
			return;
		}
		AgentSessionStreamEvent event;
		event.session_id = raw->info.id;
		event.turn_id = raw->stream_turn_id;
		event.sequence = raw->stream_sequence++;
		event.kind = AgentSessionStreamKind::RESPONSE_START;
		if(WhenStream)
			WhenStream(event);
		RelayStreamEvent(event);
	};
	agent.WhenConversationChanged = [this, raw](const Conversation& conversation) {
		{
			std::lock_guard<std::mutex> snapshot_lock(raw->snapshot_mutex);
			raw->snapshot = conversation;
		}
		String id = raw->info.id;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			raw->info.updated = raw->info.modified = Now();
			raw->info.usage_report = raw->agent.UsageReport();
			SaveCatalogLocked();
		}
		Notify(id);
	};
	agent.WhenInputAccepted = [this, raw](const String& input) {
		String id = raw->info.id;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			for(int i = 0; i < raw->info.pending_messages.GetCount(); i++) {
				if(raw->info.pending_messages[i].text == input) {
					raw->info.pending_messages.Remove(i);
					break;
				}
			}
			raw->info.needs_review = false;
			for(const AgentPendingMessage& message : raw->info.pending_messages)
				if(message.needs_review || message.rate_limited)
					raw->info.needs_review = true;
			raw->needs_review.store(raw->info.needs_review);
			raw->info.updated = Now();
			SaveCatalogLocked();
		}
		Notify(id);
	};
	agent.WhenError = [this, raw](const String& error) {
		{
			std::lock_guard<std::mutex> stream_lock(raw->stream_mutex);
			if(raw->stream_active)
				raw->stream_error = error;
		}
		String id = raw->info.id;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			raw->info.last_error = error;
			raw->info.updated = Now();
			SaveCatalogLocked();
		}
		Notify(id);
	};
	agent.WhenRetry = [this, raw](const String& notice) {
		String id = raw->info.id;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			raw->info.retry_notice = notice;
			raw->info.updated = Now();
			SaveCatalogLocked();
		}
		Notify(id);
	};
	return session;
}

// The canonical form of a tty endpoint as the user typed it: trimmed, "~" expanded and
// normalized like every other path the runtime stores. Empty stays empty (detached).
static String sNormalizeTtyEndpoint(const String& raw)
{
	String clean = TrimBoth(raw);
	return clean.IsEmpty() ? String() : String(NormalizePath(ExpandHomePath(clean)));
}

// Tolerant inverse of sAddSessionJson for the remote backend: an older daemon build that
// predates a field simply leaves it at the struct default instead of failing the reply.
static String sJsonStr(const ValueMap& m, const char* key, const String& fallback = String())
{
	Value v = m[key];
	return v.Is<void>() ? fallback : AsString(v);
}

static int sJsonInt(const ValueMap& m, const char* key, int fallback = 0)
{
	Value v = m[key];
	if(v.Is<double>() || v.Is<int>())
		return (int)v;
	return fallback;
}

static bool sJsonBool(const ValueMap& m, const char* key, bool fallback = false)
{
	Value v = m[key];
	if(v.Is<bool>())
		return (bool)v;
	if(v.Is<String>())
		return AsString(v) == "true";
	return fallback;
}

static void sReadSessionJson(const ValueMap& m, AgentSessionInfo& info)
{
	info.id = sJsonStr(m, "id");
	info.name = sJsonStr(m, "name");
	info.status = sJsonStr(m, "status", "paused");
	info.project = sJsonStr(m, "project");
	info.model_name = sJsonStr(m, "model_name");
	info.workspace_dir = sJsonStr(m, "workspace_dir");
	// F1/F6: older catalogs carry a relative "." straight from settings.yaml -- resolve it
	// against the resolving process's cwd at read time so displays and scopes never see a bare dot.
	if(!info.workspace_dir.IsEmpty())
		info.workspace_dir = String(NormalizePath(ExpandHomePath(info.workspace_dir)));
	info.linked_workspace = sJsonStr(m, "linked_workspace");
	info.updated = sJsonInt(m, "updated");
	info.modified = sJsonInt(m, "modified");
	info.created = sJsonInt(m, "created");
	info.needs_review = sJsonBool(m, "needs_review");
	info.pinned = sJsonBool(m, "pinned");
	info.pin_order = sJsonInt(m, "pin_order");
	info.archived = sJsonBool(m, "archived");
	info.thinking_effort = sJsonInt(m, "thinking_effort");
	info.approval_mode = sJsonStr(m, "approval_mode", "confirm");
	info.agent_mode = sJsonStr(m, "agent_mode", "code");
	info.provider_endpoint = sJsonStr(m, "provider_endpoint");
	info.last_error = sJsonStr(m, "last_error");
	info.retry_notice = sJsonStr(m, "retry_notice");
	info.usage_report = sJsonStr(m, "usage_report");
	info.accessed = sJsonInt(m, "accessed");
	info.max_steps = sJsonInt(m, "max_steps"); // <= 0 = unlimited; absent key keeps that default
	info.shell_timeout_secs = sJsonInt(m, "shell_timeout_secs", 45);
	info.tty_endpoint = sJsonStr(m, "tty_endpoint");
	info.pending_messages.Clear();
	if(IsValueArray(m["pending"])) {
		ValueArray pending = m["pending"];
		for(int i = 0; i < pending.GetCount(); i++) {
			if(!IsValueMap(pending[i]))
				continue;
			AgentPendingMessage message;
			ValueMap pm(pending[i]);
			message.id = sJsonStr(pm, "id");
			message.sender = sJsonStr(pm, "sender");
			message.text = sJsonStr(pm, "text");
			message.created = sJsonInt(pm, "created");
			message.rate_limited = sJsonBool(pm, "rate_limited");
			message.needs_review = sJsonBool(pm, "needs_review");
			info.pending_messages.Add(message);
		}
	}
	info.view.Clear();
	if(IsValueMap(m["view"])) {
		ValueMap view = m["view"];
		for(int i = 0; i < view.GetCount(); i++)
			info.view.Add(AsString(view.GetKey(i)), AsString(view[i]));
	}
}

static bool SenderRequiresReview(const String& sender); // defined below with the disposition policy

bool AgentSessionRuntime::Load()
{
	if(remote_)
		return true; // an attached instance holds no local catalog
	if(!FileExists(catalog_path_))
		return true;
	String content = LoadFile(catalog_path_);
	AgentSessionCatalog saved;
	if(content.IsVoid() || !LoadFromJson(saved, ~content))
		return false;
	rate_limiter_.SetEvents(saved.message_events);
	rate_limiter_.SetLimits(saved.rate_limits);
	receipts_ = clone(saved.receipts);
	receipts_ = clone(saved.receipts);

	std::vector<std::unique_ptr<RuntimeSession>> loaded;
	for(const AgentSessionInfo& saved_info : saved.sessions) {
		AgentSessionInfo info = saved_info;
		if(info.id.IsEmpty() || info.workspace_dir.IsEmpty() || !DirectoryExists(info.workspace_dir))
			continue;
		// Review-after-recovery exists for messages from EXTERNAL feeders, whose content a
		// human never saw before the process died. A pending message the user typed themselves
		// is its own approval and must deliver on plain resume -- flagging it too turned an
		// F6-steer across a quit into a dead end (the TUI has no approve-pending UI). Recomputed
		// from the sender rather than trusted from disk: catalogs written under the old
		// force-everything policy carry needs_review=true on user messages and get healed here.
		info.needs_review = false;
		for(AgentPendingMessage& message : info.pending_messages) {
			message.needs_review = SenderRequiresReview(message.sender) || message.rate_limited;
			info.needs_review |= message.needs_review;
		}
		// Legacy catalogs persisted the old default cap of 20 per turn; 20 was never a deliberate
		// choice anywhere (demos/swarm use other explicit budgets), so heal those sessions to the
		// unlimited default instead of erroring mid-task again after the rebuild.
		if(info.max_steps == 20)
			info.max_steps = 0;
		info.status = info.needs_review ? "needs review" : "paused";
		std::unique_ptr<RuntimeSession> session = MakeSession(info, true);
		if(session)
			loaded.push_back(std::move(session));
	}
	std::lock_guard<std::mutex> lock(mutex_);
	if(!sessions_.empty())
		return false;
	sessions_ = std::move(loaded);
	return SaveCatalogLocked();
}

bool AgentSessionRuntime::Create(const String& name, const AgentConfig& config, String& id, String& error)
{
	if(remote_) {
		// spawn: the daemon applies its AuthStore-loaded defaults underneath these overrides.
		ValueMap request;
		request.Add("command", Value(String("spawn")));
		request.Add("name", Value(name));
		if(!config.workspace_dir.IsEmpty())
			request.Add("workspace_dir", Value(config.workspace_dir));
		if(!config.provider_endpoint.IsEmpty())
			request.Add("provider_endpoint", Value(config.provider_endpoint));
		if(!config.model_name.IsEmpty())
			request.Add("model_name", Value(config.model_name));
		if(!config.api_key.IsEmpty())
			request.Add("api_key", Value(config.api_key));
		request.Add("thinking_effort", Value(config.thinking_effort));
		ValueMap response;
		if(RemoteCall(request, response, error)) {
			id = AsString(response["id"]);
			return !id.IsEmpty();
		}
		return false;
	}
	if(!broker_ready_) {
		error = "local agent-message broker is unavailable or another Playground owns it" +
		        (broker_takeover_.IsEmpty() ? String() : " (" + broker_takeover_ + ")");
		return false;
	}
	String clean_name = TrimBoth(name);
	if(clean_name.IsEmpty()) {
		error = "agent name is required";
		return false;
	}
	String workspace = ExpandHomePath(config.workspace_dir);
	if(workspace.IsEmpty() || !DirectoryExists(workspace)) {
		error = "an existing workspace directory is required";
		return false;
	}
	if(!config.api_key.IsEmpty() && !config.api_key.StartsWith("${")) {
		error = "store API keys as a secret reference, not as plain text";
		return false;
	}
	if(config.model_name.IsEmpty() || config.provider_endpoint.IsEmpty()) {
		error = "provider endpoint and model are required";
		return false;
	}

	AgentSessionInfo info;
	info.id = SessionStore::GenerateId();
	info.name = clean_name;
	// Store the absolute path (F1/F6): a settings-carried "." otherwise lands in the catalog
	// verbatim and every surface downstream has to guess what it meant.
	info.workspace_dir = String(NormalizePath(workspace));
	info.provider_endpoint = config.provider_endpoint;
	info.api_key_reference = config.api_key;
	info.model_name = config.model_name;
	info.thinking_effort = minmax(config.thinking_effort, 0, 3);
	info.approval_mode = Nvl(TrimBoth(config.mode), String("confirm"));
	info.tty_endpoint = sNormalizeTtyEndpoint(config.tty_endpoint);
	info.max_steps = max(0, config.max_steps); // 0 keeps the unlimited (qwen-parity) default
	info.shell_timeout_secs = max(1, config.tool_timeout_secs > 0 ? config.tool_timeout_secs : 45);
	info.status = "ready";
	info.created = info.updated = info.modified = info.accessed = Now();
	std::unique_ptr<RuntimeSession> session = MakeSession(info, false);
	if(!session) {
		error = "failed to initialize agent session";
		return false;
	}
	String new_id = info.id;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(shutting_down_) {
			error = "session runtime is shutting down";
			return false;
		}
		sessions_.push_back(std::move(session));
		if(!SaveCatalogLocked()) {
			sessions_.pop_back();
			error = "failed to persist agent catalog";
			return false;
		}
	}
	id = new_id;
	Notify(id);
	return true;
}

bool AgentSessionRuntime::Import(const String& name, const String& session_id, const AgentConfig& config,
	                            String& id, String& error)
{
	if(remote_) {
		// The daemon runs the same embedded import on its side: the caller stages the session
		// file in the workspace store first (SessionStore::Save), then only name, id and the
		// workspace cross the wire -- provider defaults come from the daemon's AuthStore like
		// spawn's, and no key reference needs to travel.
		ValueMap request;
		request.Add("command", Value(String("import_session")));
		request.Add("name", Value(TrimBoth(name)));
		request.Add("id", Value(TrimBoth(session_id)));
		request.Add("workspace_dir", Value(config.workspace_dir));
		ValueMap response;
		if(RemoteCall(request, response, error)) {
			id = AsString(response["id"]);
			return !id.IsEmpty();
		}
		return false;
	}
	if(!broker_ready_) {
		error = "local agent-message broker is unavailable or another Playground owns it" +
		        (broker_takeover_.IsEmpty() ? String() : " (" + broker_takeover_ + ")");
		return false;
	}
	String clean_name = TrimBoth(name);
	String legacy_id = TrimBoth(session_id);
	String workspace = ExpandHomePath(config.workspace_dir);
	if(clean_name.IsEmpty() || legacy_id.IsEmpty() || workspace.IsEmpty() || !DirectoryExists(workspace)) {
		error = "agent name, existing workspace, and SweAgentCli session ID are required";
		return false;
	}
	if(!config.api_key.IsEmpty() && !config.api_key.StartsWith("${")) {
		error = "store API keys as a secret reference, not as plain text";
		return false;
	}
	if(config.provider_endpoint.IsEmpty() || config.model_name.IsEmpty()) {
		error = "provider endpoint and model are required to resume this session";
		return false;
	}
	if(!SessionStore::Exists(workspace, legacy_id)) {
		error = "SweAgentCli session was not found in the selected workspace";
		return false;
	}
	AgentSessionInfo info;
	info.id = legacy_id;
	info.name = clean_name;
	info.workspace_dir = String(NormalizePath(workspace)); // F1/F6: absolute, same as Create
	info.provider_endpoint = config.provider_endpoint;
	info.api_key_reference = config.api_key;
	info.model_name = config.model_name;
	info.thinking_effort = minmax(config.thinking_effort, 0, 3);
	info.approval_mode = Nvl(TrimBoth(config.mode), String("confirm"));
	info.tty_endpoint = sNormalizeTtyEndpoint(config.tty_endpoint);
	info.max_steps = max(0, config.max_steps); // 0 keeps the unlimited (qwen-parity) default
	info.shell_timeout_secs = max(1, config.tool_timeout_secs > 0 ? config.tool_timeout_secs : 45);
	info.status = "ready";
	info.created = info.updated = info.modified = info.accessed = Now();
	std::unique_ptr<RuntimeSession> session = MakeSession(info, false);
	if(!session) {
		error = "failed to read the existing SweAgentCli conversation";
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(shutting_down_) {
			error = "session runtime is shutting down";
			return false;
		}
		if(FindLocked(info.id)) {
			error = "session is already open in this Playground";
			return false;
		}
		sessions_.push_back(std::move(session));
		if(!SaveCatalogLocked()) {
			sessions_.pop_back();
			error = "failed to persist imported session";
			return false;
		}
	}
	id = legacy_id;
	Notify(id);
	return true;
}

bool AgentSessionRuntime::Send(const String& id, const String& text, String& error)
{
	String message = TrimBoth(text);
	if(remote_) {
		ValueMap request;
		request.Add("command", Value(String("send_message")));
		request.Add("id", Value(id));
		request.Add("text", Value(text));
		ValueMap response;
		return RemoteCall(request, response, error);
	}

	if(message.IsEmpty()) {
		error = "message is empty";
		return false;
	}
	RuntimeSession* session;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		if(shutting_down_ || session->shutdown.load()) {
			error = "agent session is shutting down";
			return false;
		}
		if(!QueueMessageLocked(*session, "user", message, false, error))
			return false;
	}
	session->wake.notify_one();
	Notify(id);
	return true;
}

// Disposition policy (Seppo, 2026-12-26): messages from these external feed
// senders are ALWAYS held for human review instead of being auto-queued into
// the recipient agent. Feed digests are observations for a human to inspect;
// silent auto-delivery would let them shape agent behaviour unreviewed.
static bool SenderRequiresReview(const String& sender)
{
	return sender == "squawk";
}

bool AgentSessionRuntime::QueueMessageLocked(RuntimeSession& recipient, const String& sender,
	                                         const String& text, bool rate_limited, String& error,
	                                         String* message_id)
{
	if(recipient.info.pending_messages.GetCount() >= 20) {
		error = "agent message queue is full (maximum 20)";
		return false;
	}
	AgentPendingMessage pending;
	pending.id = SessionStore::GenerateId();
	if(message_id)
		*message_id = pending.id;
	pending.sender = sender;
	pending.text = text;
	pending.created = Now();
	pending.rate_limited = rate_limited;
	// A user-typed message during recovery carries its own approval (Seppo 2026-12-30 steer
	// report); external senders -- peer agents into a recovered session, squawk always -- stay
	// held for review.
	pending.needs_review = sender != "user" && (recipient.recovered || SenderRequiresReview(sender));
	recipient.info.pending_messages.Add(pending);
	recipient.info.needs_review |= pending.needs_review;
	// The Resume gate reads the atomic, not info.needs_review: keep both in step here or a
	// queued external message sails straight through a plain resume (found by the steer-recovery
	// suite, 2026-12-30).
	recipient.needs_review.store(recipient.info.needs_review);
	recipient.info.status = recipient.info.needs_review ? "needs review" :
	                        rate_limited ? "rate limited" :
	                        recipient.paused.load() ? "paused" :
	                        recipient.agent.running.load() ? "running" : "queued";
	recipient.info.updated = recipient.info.modified = pending.created;
	if(!SaveCatalogLocked()) {
		recipient.info.pending_messages.Pop();
		error = "failed to persist queued message";
		return false;
	}
	if(!rate_limited && !pending.needs_review && !recipient.agent.QueueInput(text)) {
		recipient.info.pending_messages.Pop();
		recipient.info.needs_review = false;
		for(const AgentPendingMessage& item : recipient.info.pending_messages)
			recipient.info.needs_review |= item.needs_review || item.rate_limited;
		recipient.needs_review.store(recipient.info.needs_review);
		SaveCatalogLocked();
		error = "failed to queue message";
		return false;
	}
	if(!recipient.worker.joinable())
		recipient.worker = std::thread([this, target = &recipient] { RunSession(target); });
	return true;
}

bool AgentSessionRuntime::SendFrom(const String& sender_id, const String& recipient_id,
	                               const String& text, bool& waits_for_approval, String& error,
	                               const String& request_id)
{
	String message = TrimBoth(text);
	if(remote_) {
	error = "agent-to-agent messaging stays inside the owning process";
	return false;
	}
	
	waits_for_approval = false;
	if(message.IsEmpty() || message.GetCount() > 16 * 1024) {
		error = message.IsEmpty() ? "message is empty" : "message exceeds 16 KiB";
		return false;
	}
	RuntimeSession* recipient;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		RuntimeSession* sender = FindLocked(sender_id);
		recipient = FindLocked(recipient_id);
		if(!sender || !recipient) {
			error = "unknown sender or recipient agent session";
			return false;
		}
		if(sender == recipient) {
			error = "an agent cannot message itself";
			return false;
		}
		if(shutting_down_ || sender->shutdown.load() || recipient->shutdown.load()) {
			error = "agent session runtime is shutting down";
			return false;
		}
		int64 now = Now();
		String stable_request_id = TrimBoth(request_id);
		if(stable_request_id.IsEmpty())
			stable_request_id = SessionStore::GenerateId();
		if(stable_request_id.GetCount() > 128) {
			error = "request ID exceeds 128 bytes";
			return false;
		}
		PruneReceiptsLocked(now);
		for(const AgentMessageReceipt& receipt : receipts_) {
			if(receipt.request_id != stable_request_id)
				continue;
			if(receipt.sender != sender_id || receipt.recipient != recipient_id) {
				error = "request ID was already used for a different sender or recipient";
				return false;
			}
			waits_for_approval = receipt.waits_for_approval;
			error = "duplicate request; original message is already recorded";
			return true;
		}
		bool limited = rate_limiter_.IsLimited(sender_id, recipient_id, now);
		String peer_message = "Message from peer agent " + sender->info.name + " (" + sender_id + "):\n" + message;
		if(!limited) {
			rate_limiter_.Record(sender_id, recipient_id, now);
		}
		AgentMessageReceipt receipt;
		receipt.request_id = stable_request_id;
		receipt.sender = sender_id;
		receipt.recipient = recipient_id;
		receipt.timestamp = now;
		receipt.waits_for_approval = limited;
		receipts_.Add(receipt);
		if(!QueueMessageLocked(*recipient, sender_id, peer_message, limited, error,
		                       &receipts_.Top().message_id)) {
			receipts_.Pop();
			if(!limited) {
				Vector<AgentMessageRateEvent> events = clone(rate_limiter_.GetEvents());
				events.Pop();
				rate_limiter_.SetEvents(events);
			}
			return false;
		}
		waits_for_approval = limited;
	}
	recipient->wake.notify_one();
	Notify(recipient_id);
	if(waits_for_approval)
		error = "message saved; pair rate limit reached, awaiting user approval";
	return true;
}

void AgentSessionRuntime::PruneReceiptsLocked(int64 now)
{
	for(int i = receipts_.GetCount() - 1; i >= 0; i--) {
		bool pending = false;
		for(const auto& session : sessions_)
			for(const AgentPendingMessage& message : session->info.pending_messages)
				pending |= message.id == receipts_[i].message_id;
		if(!pending && now - receipts_[i].timestamp > 6 * 60 * 60)
			receipts_.Remove(i);
	}
}

bool AgentSessionRuntime::ApprovePending(const String& recipient_id, const String& message_id,
	                                    bool override_limit, String& error)
{
	RuntimeSession* recipient;
	if(remote_) {
	error = "message approval stays inside the owning process";
	return false;
	}
	
	{
		std::lock_guard<std::mutex> lock(mutex_);
		recipient = FindLocked(recipient_id);
		if(!recipient) {
			error = "unknown recipient session";
			return false;
		}
		int index = -1;
		for(int i = 0; i < recipient->info.pending_messages.GetCount(); i++)
			if(recipient->info.pending_messages[i].id == message_id) {
				index = i;
				break;
			}
		if(index < 0) {
			error = "pending message not found";
			return false;
		}
		AgentPendingMessage& message = recipient->info.pending_messages[index];
		int64 now = Now();
		if(message.rate_limited && !override_limit &&
		   rate_limiter_.IsLimited(message.sender, recipient_id, now)) {
			error = "pair rate limit is still active; approve with one-shot override to deliver now";
			return false;
		}
		bool add_rate_event = message.rate_limited && message.sender != "user";
		Vector<AgentMessageRateEvent> events_before = clone(rate_limiter_.GetEvents());
		if(add_rate_event)
			rate_limiter_.Record(message.sender, recipient_id, now);
		message.rate_limited = false;
		message.needs_review = false;
		recipient->info.needs_review = false;
		for(const AgentPendingMessage& pending : recipient->info.pending_messages)
			recipient->info.needs_review |= pending.needs_review || pending.rate_limited;
		recipient->needs_review.store(recipient->info.needs_review);
		for(AgentMessageReceipt& receipt : receipts_)
			if(receipt.message_id == message_id)
				receipt.waits_for_approval = false;
		if(!SaveCatalogLocked()) {
			message.rate_limited = add_rate_event;
			message.needs_review = true;
			recipient->info.needs_review = true;
			recipient->needs_review.store(true);
			if(add_rate_event)
				rate_limiter_.SetEvents(events_before);
			for(AgentMessageReceipt& receipt : receipts_)
				if(receipt.message_id == message_id)
					receipt.waits_for_approval = true;
			error = "failed to persist message approval";
			return false;
		}
		if(!recipient->agent.QueueInput(message.text)) {
			error = "failed to queue approved message";
			return false;
		}
		if(!recipient->worker.joinable())
			recipient->worker = std::thread([this, target = recipient] { RunSession(target); });
			recipient->info.status = recipient->paused.load() ? "paused" : "queued";
			recipient->info.updated = now;
			if(!SaveCatalogLocked()) {
				recipient->agent.Cancel();
				error = "failed to persist approved message delivery";
				return false;
			}
	}
	recipient->wake.notify_one();
	Notify(recipient_id);
	return true;
}

void AgentSessionRuntime::SetRateLimits(const AgentMessageRateLimits& limits)
{
	if(remote_) {
	return; // rate limits belong to the owning process
	}
	std::lock_guard<std::mutex> lock(mutex_);
	
	rate_limiter_.SetLimits(limits);
	SaveCatalogLocked();
}

AgentMessageRateLimits AgentSessionRuntime::GetRateLimits() const
{
	if(remote_) {
	return AgentMessageRateLimits(); // defaults; the daemon enforces its own
	}
	std::lock_guard<std::mutex> lock(mutex_);
	
	return rate_limiter_.GetLimits();
}

bool AgentSessionRuntime::Pause(const String& id, String& error)
{
	RuntimeSession* session;
	if(remote_) {
	return RemoteSimple("pause", id, error);
	}
	
	{
		std::lock_guard<std::mutex> lock(mutex_);
		session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		session->info.status = session->agent.running.load() ? "stopping" : "paused";
		session->paused.store(true);
		session->info.updated = Now();
		if(!SaveCatalogLocked()) {
			error = "failed to persist pause state";
			return false;
		}
	}
	session->agent.Cancel();
	{
		std::lock_guard<std::mutex> lock(mutex_); // a waiting tool call sees the cancel (denied)
	}
	session->approval_wake.notify_all();
	session->question_wake.notify_all(); // the waiting questionnaire sees the cancel too
	session->wake.notify_one();
	Notify(id);
	return true;
}

bool AgentSessionRuntime::Resume(const String& id, bool approve_pending, String& error)
{
	RuntimeSession* session;
	if(remote_) {
	return RemoteBoolKey("resume", id, "approve_pending", approve_pending, error);
	}
	
	{
		std::lock_guard<std::mutex> lock(mutex_);
		session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		if(session->agent.running.load()) {
			error = "agent is still stopping; wait for its current model/tool operation to exit";
			return false;
		}
		if(session->needs_review.load() && !approve_pending) {
			error = "pending messages need explicit approval after recovery";
			return false;
		}
		if(session->recovered) {
			if(approve_pending) {
				for(AgentPendingMessage& message : session->info.pending_messages) {
					if(message.rate_limited)
						continue;
					session->agent.QueueInput(message.text);
					message.needs_review = false;
				}
			}
			session->recovered = false;
			session->info.needs_review = false;
			for(const AgentPendingMessage& message : session->info.pending_messages)
				session->info.needs_review |= message.needs_review || message.rate_limited;
			session->needs_review.store(session->info.needs_review);
		}
		session->paused.store(false);
		session->info.status = session->agent.HasQueuedInput() ? "queued" : "ready";
		session->info.updated = Now();
		if(!SaveCatalogLocked()) {
			error = "failed to persist resume state";
			return false;
		}
		if(!session->worker.joinable())
			session->worker = std::thread([this, session] { RunSession(session); });
	}
	session->agent.cancel_requested.store(false);
	session->wake.notify_one();
	Notify(id);
	return true;
}

bool AgentSessionRuntime::SetModel(const String& id, const String& model, String& error)
{
	String selected = TrimBoth(model);
	if(remote_) {
	return RemoteKeyVal("set_model", id, "model", model, error);
	}
	
	if(selected.IsEmpty()) {
		error = "model name is required";
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		RuntimeSession* session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		if(session->agent.running.load()) {
			error = "model cannot be changed while this agent is running";
			return false;
		}
		String old_model = session->info.model_name;
		session->info.model_name = selected;
		session->agent.config.model_name = selected;
		session->info.updated = Now();
		if(!SaveCatalogLocked()) {
			session->info.model_name = old_model;
			session->agent.config.model_name = old_model;
			error = "failed to persist model selection";
			return false;
		}
	}
	Notify(id);
	return true;
}

bool AgentSessionRuntime::SetThinkingEffort(const String& id, int effort, String& error)
{
	if(remote_) {
		ValueMap request;
		request.Add("command", Value(String("set_thinking_effort")));
		request.Add("id", Value(id));
		request.Add("effort", Value(effort));
		ValueMap response;
		return RemoteCall(request, response, error);
	}
	if(effort < 0 || effort > 3) {
		error = "thinking effort must be 0 (model default), 1 (low), 2 (medium) or 3 (high)";
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		RuntimeSession* session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		if(session->info.status == "running" || session->info.status == "queued" ||
		   session->agent.running.load()) {
			error = "thinking effort cannot be changed while this agent is running";
			return false;
		}
		if(session->info.thinking_effort == effort)
			return true;
		int old = session->info.thinking_effort;
		int64 old_updated = session->info.updated;
		session->info.thinking_effort = effort;
		session->info.updated = Now();
		if(!SaveCatalogLocked()) {
			session->info.thinking_effort = old;
			session->info.updated = old_updated;
			error = "failed to persist thinking effort";
			return false;
		}
		session->agent.config.thinking_effort = effort;
		session->provider.thinking_effort = effort;
	}
	Notify(id);
	return true;
}

bool AgentSessionRuntime::SetApprovalMode(const String& id, const String& mode, String& error)
{
	String selected = TrimBoth(mode);
	if(remote_) {
	return RemoteKeyVal("set_approval_mode", id, "mode", mode, error);
	}
	
	if(selected.IsEmpty()) {
		error = "approval mode is required";
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		RuntimeSession* session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		if(session->info.approval_mode == selected)
			return true;
		String old = session->info.approval_mode;
		session->info.approval_mode = selected;
		session->info.updated = Now();
		if(!SaveCatalogLocked()) {
			session->info.approval_mode = old;
			error = "failed to persist approval mode";
			return false;
		}
		if(!session->agent.running.load())
			session->agent.config.mode = selected;
	}
	Notify(id);
	return true;
}

bool AgentSessionRuntime::IsAgentMode(const String& mode)
{
	for(const char *m : { "code", "ask", "debug", "orchestrator", "plan" })
		if(mode == m)
			return true;
	return false;
}

bool AgentSessionRuntime::SetViewState(const String& id, const String& key, const String& value, String& error)
{
	if(remote_) {
		ValueMap request;
		request.Add("command", Value(String("view_state")));
		request.Add("id", Value(id));
		request.Add("key", Value(key));
		request.Add("value", Value(value));
		ValueMap response;
		return RemoteCall(request, response, error);
	}
	if(key.IsEmpty()) {
		error = "empty view state key";
		return false;
	}
	std::lock_guard<std::mutex> lock(mutex_);
	RuntimeSession* session = FindLocked(id);
	if(!session) {
		error = "unknown agent session";
		return false;
	}
	VectorMap<String, String>& view = session->info.view;
	int i = view.Find(key);
	if(value.IsEmpty() ? i < 0 : i >= 0 && view[i] == value)
		return true;
	VectorMap<String, String> old = clone(view);
	if(value.IsEmpty()) view.Remove(i);
	else view.GetAdd(key) = value;
	if(!SaveCatalogLocked()) {
		view = pick(old);
		error = "failed to persist view state";
		return false;
	}
	return true;
}

bool AgentSessionRuntime::SetAgentMode(const String& id, const String& mode, String& error)
{
	String selected = ToLower(TrimBoth(mode));
	if(remote_) {
	return RemoteKeyVal("set_agent_mode", id, "mode", mode, error);
	}
	
	if(!IsAgentMode(selected)) {
		error = "unknown agent mode '" + mode + "' (code, ask, debug, orchestrator or plan)";
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		RuntimeSession* session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		if(session->info.agent_mode == selected)
			return true;
		String old = session->info.agent_mode;
		session->info.agent_mode = selected;
		session->info.updated = Now();
		if(!SaveCatalogLocked()) {
			session->info.agent_mode = old;
			error = "failed to persist agent mode";
			return false;
		}
		if(!session->agent.running.load())
			session->agent.tool_mode = selected;
	}
	Notify(id);
	return true;
}

bool AgentSessionRuntime::QueueJob(const String& id, int job, const String& text, String& error)
{
	RuntimeSession* session;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		if(shutting_down_ || session->shutdown.load()) {
			error = "agent session is shutting down";
			return false;
		}
		if(session->info.status == "running" || session->info.status == "queued" || session->info.status == "stopping" ||
		   session->agent.running.load() || session->agent.HasQueuedInput() || session->job.load() != JOB_NONE) {
			error = "the session is busy; wait for the current turn to end";
			return false;
		}
		if(session->paused.load()) {
			error = "the session is paused; resume it first";
			return false;
		}
		if(job == JOB_SHELL && tool_policy_ == AgentSessionToolPolicy::NO_TOOLS) {
			error = "this session has no shell tool";
			return false;
		}
		session->job_text = text;
		session->job.store(job);
		session->info.status = "queued";
		session->info.updated = Now();
		SaveCatalogLocked();
		if(!session->worker.joinable())
			session->worker = std::thread([this, session] { RunSession(session); });
	}
	{
		std::lock_guard<std::mutex> wait_lock(session->wait_mutex);
	}
	session->wake.notify_one();
	Notify(id);
	return true;
}

bool AgentSessionRuntime::Compact(const String& id, String& error, const String& instructions)
{
	if(remote_) {
		ValueMap request;
		request.Add("command", Value(String("compact")));
		request.Add("id", Value(id));
		request.Add("instructions", Value(instructions));
		ValueMap response;
		return RemoteCall(request, response, error);
	}
	return QueueJob(id, JOB_COMPACT, instructions, error);
}

bool AgentSessionRuntime::RunShell(const String& id, const String& command, String& error)
{
	String cmd = TrimBoth(command);
	if(remote_) {
		ValueMap request;
		request.Add("command", Value(String("run_shell")));
		request.Add("id", Value(id));
		request.Add("command_text", Value(command));
		ValueMap response;
		return RemoteCall(request, response, error);
	}

	if(cmd.IsEmpty()) {
		error = "the command is empty";
		return false;
	}
	return QueueJob(id, JOB_SHELL, cmd, error);
}

bool AgentSessionRuntime::GetToolApproval(const String& id, AgentToolApproval& approval) const
{
	if(remote_) {
		String error; // no out-param on this signature; RemoteCall's diagnosis is discarded
		ValueMap request;
		request.Add("command", Value(String("approvals")));
		request.Add("id", Value(id));
		ValueMap response;
		if(!RemoteCall(request, response, error))
			return false;
		if(!sJsonBool(response, "pending"))
			return false;
		if(!IsValueMap(response["approval"]))
			return false;
		ValueMap entry(response["approval"]);
		approval.request_id = sJsonStr(entry, "request_id");
		approval.tool = sJsonStr(entry, "tool");
		approval.arguments = sJsonStr(entry, "arguments");
		approval.summary = sJsonStr(entry, "summary");
		approval.directory = sJsonStr(entry, "directory");
		approval.created = sJsonInt(entry, "created");
		// The replies omit the redundant session id; callers key their UIs by it (the TUI's
		// approval poll stops at the first empty session_id), so fill it from the parameter.
		approval.session_id = id;
		return true;
	}
	std::lock_guard<std::mutex> lock(mutex_);
	RuntimeSession* session = FindLocked(id);
	if(!session || !session->approval_waiting || session->approval_decision >= 0)
		return false;
	approval = session->approval;
	return true;
}

bool AgentSessionRuntime::DecideToolApproval(const String& id, const String& request_id,
                                             AgentToolDecision decision, String& error)
{
	RuntimeSession* session;
	if(remote_) {
		ValueMap request;
		request.Add("command", Value(String("approve")));
		request.Add("id", Value(id));
		request.Add("request_id", Value(request_id));
		request.Add("decision", Value((int)decision));
		ValueMap response;
		return RemoteCall(request, response, error);
	}

	{
		std::lock_guard<std::mutex> lock(mutex_);
		session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		if(!session->approval_waiting || session->approval_decision >= 0 ||
		   session->approval.request_id != request_id) {
			error = "no tool call is waiting for this decision";
			return false;
		}
		session->approval_decision = (int)decision;
	}
	session->approval_wake.notify_all();
	return true;
}

bool AgentSessionRuntime::GetPendingQuestion(const String& id, AgentQuestion& question) const
{
	if(remote_) {
		String error; // no out-param on this signature; RemoteCall's diagnosis is discarded
		ValueMap request;
		request.Add("command", Value(String("question")));
		request.Add("id", Value(id));
		ValueMap response;
		if(!RemoteCall(request, response, error))
			return false;
		if(!sJsonBool(response, "pending"))
			return false;
		if(!IsValueMap(response["question"]))
			return false;
		ValueMap entry(response["question"]);
		question.request_id = sJsonStr(entry, "request_id");
		question.created = sJsonInt(entry, "created");
		if(IsValueArray(entry["items"])) {
			ValueArray items = entry["items"];
			for(int i = 0; i < items.GetCount() && question.count < s_MaxAskQuestions; i++) {
				if(!IsValueMap(items[i]))
					continue;
				ValueMap item(items[i]);
				question.items[question.count].text = sJsonStr(item, "text");
				question.items[question.count].options = sJsonStr(item, "options"); // one answer per line
				question.items[question.count].answer = sJsonStr(item, "answer");
				question.items[question.count].answered = sJsonBool(item, "answered");
				question.count++;
			}
		}
		if(question.count == 0) {
			// A pre-batch daemon publishes only the first (only) question as flat fields.
			question.items[0].text = sJsonStr(entry, "text");
			question.items[0].options = sJsonStr(entry, "options");
			question.count = question.items[0].text.IsEmpty() ? 0 : 1;
		}
		// The replies omit the redundant session id; callers key their UIs by it.
		question.session_id = id;
		return true;
	}
	std::lock_guard<std::mutex> lock(mutex_);
	RuntimeSession* session = FindLocked(id);
	if(!session || !session->question_waiting || session->question_state != 0)
		return false;
	question = session->question;
	return true;
}

bool AgentSessionRuntime::AnswerQuestion(const String& id, const String& answer, String& error)
{
	if(remote_) {
		ValueMap request;
		request.Add("command", Value(String("answer_question")));
		request.Add("id", Value(id));
		request.Add("answer", Value(answer));
		ValueMap response;
		return RemoteCall(request, response, error);
	}

	RuntimeSession* session;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		if(!session->question_waiting || session->question_state != 0) {
			error = "no question is waiting in this thread";
			return false;
		}
		// A batch answer fills its first open slot; the wait ends once every slot is filled.
		int slot = session->question.FirstUnanswered();
		if(slot < 0) {
			error = "every question of this ask is already answered";
			return false;
		}
		session->question.items[slot].answer = answer;
		session->question.items[slot].answered = true;
		if(session->question.AllAnswered())
			session->question_state = 1;
	}
	session->question_wake.notify_all();
	return true;
}

bool AgentSessionRuntime::AnswerQuestions(const String& id, const Vector<String>& answers, String& error)
{
	if(remote_) {
		ValueMap request;
		request.Add("command", Value(String("answer_question")));
		request.Add("id", Value(id));
		ValueArray list;
		for(int i = 0; i < answers.GetCount(); i++)
			list.Add(Value(answers[i]));
		request.Add("answers", list);
		ValueMap response;
		return RemoteCall(request, response, error);
	}

	RuntimeSession* session;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		if(!session->question_waiting || session->question_state != 0) {
			error = "no question is waiting in this thread";
			return false;
		}
		// The atomic overview submit: slots take their matching entry and the wait ends. An
		// empty entry keeps an earlier partial answer (composer fills land one by one); the TUI
		// gates blank submits itself, so this only ever merges, never blanks out progress.
		int n = session->question.AskCount();
		for(int i = 0; i < n; i++) {
			String answer = i < answers.GetCount() ? answers[i] : String();
			if(answer.IsEmpty() && session->question.items[i].answered)
				continue;
			session->question.items[i].answer = answer;
			session->question.items[i].answered = true;
		}
		session->question_state = 1;
	}
	session->question_wake.notify_all();
	return true;
}

// Task 11 B2: maps a gated tool call to its context area on the shared board --
// empty when the call has no mappable area, and the gate then never consults.
// File tools resolve their path against the directory the call would run in, so
// two sessions sharing a workspace agree on the area string; memory titles key
// their own namespace. Line-range specs ("path:L10-L40") ride through untouched --
// the board parses them at overlap time.
static String GateBoardArea(const String& tool, const ValueMap& args, const String& directory)
{
	if(tool == "file_write" || tool == "file_edit" || tool == "write" || tool == "edit") {
		String path = TrimBoth(AsString(args["path"]));
		if(path.IsEmpty())
			return String();
		if(!path.StartsWith("/"))
			path = AppendFileName(directory, path);
		return ContextBoard::NormalizeArea(path);
	}
	if(tool == "memory_save") {
		String title = TrimBoth(AsString(args["title"]));
		if(title.IsEmpty())
			return String();
		return "memory/" + ContextBoard::NormalizeArea(title);
	}
	return String();
}

// The claim TTL the gate announces with (Seppo decision 2026-12-27): short enough
// that a stalled writer's fence dies by expiry without any release machinery.
static const int kGateClaimTtlSecs = 60;

// The APPROVED_TOOLS gate (Agent::WhenApproveTool), on the session's worker thread.
bool AgentSessionRuntime::WaitToolApproval(RuntimeSession* raw, const ToolCall& call, const ValueMap& args)
{
	AgentToolApproval request;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(shutting_down_ || raw->shutdown.load() || raw->agent.cancel_requested.load())
			return false;
		if(raw->approval_policy.IsPreApproved(raw->info.approval_mode, call.name))
			return true;
		request.session_id = raw->info.id;
		request.request_id = call.id;
		request.tool = call.name;
		request.arguments = call.arguments;
		request.summary = ToolApprovalPolicy::Summary(args);
		request.directory = Nvl(raw->info.linked_workspace, raw->info.workspace_dir);
		request.created = Now();
		// Publication waits for the board announcement below: nobody may observe a
		// pending approval whose journal footprint does not exist yet.
	}
	// Task 11 B2 (Seppo decision 2026-12-27: auto-deny conflicts only): opt-in via
	// SWEAGENT_BOARD_ENFORCE=1, a contested write is denied WITHOUT a popup and the
	// verdict text rides DENIED_OBSERVATION parity into the transcript and the approval
	// stream; a clean call keeps its normal human approval below. Announcing claims with
	// the short gate TTL means expiry releases stale fences without any daemon; the
	// journal lives beside the plans repo root (Q1-A) so attached clients see it too.
	if(GetEnv("SWEAGENT_BOARD_ENFORCE") == "1") {
		String root = SweMemoryStore::PlansRoot();
		if(!root.IsEmpty()) {
			String area = GateBoardArea(call.name, args, request.directory);
			if(!area.IsEmpty()) {
				ContextBoard board(root);
				String berr;
				ContextBoard::Verdict v =
					board.AnnounceWrite(raw->info.id, area, Vector<String>(), 0.5, kGateClaimTtlSecs, berr);
				if(v.kind == ContextBoard::VerdictKind::YIELD && berr.IsEmpty()) {
					String deny = Format("%s The context board shows '%s' holding an open write claim "
					                     "on '%s'; retry after they release.",
					                     Agent::DENIED_OBSERVATION, ~v.holder, ~v.holder_area);
					raw->agent.SetNextDenialObservation(deny);
					RelayApproval(request, "resolved", (int)AgentToolDecision::DENY);
					return false;
				}
			}
		}
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		// The session may have died while the board was consulted -- publish nothing.
		if(shutting_down_ || raw->shutdown.load() || raw->agent.cancel_requested.load())
			return false;
		raw->approval = request;
		raw->approval_waiting = true;
		raw->approval_decision = -1;
	}
	Notify(request.session_id);
	// Task 9 D3: the raise rides the push channel too, so attached clients learn about the
	// waiting call without polling the approvals verb first.
	RelayApproval(request, "raised", -1);
	if(WhenToolApproval)
		WhenToolApproval(request);
	bool run;
	int final_decision = -1;
	{
		std::unique_lock<std::mutex> lock(mutex_);
		raw->approval_wake.wait(lock, [&] {
			return raw->approval_decision >= 0 || shutting_down_ || raw->shutdown.load() ||
			       raw->agent.cancel_requested.load();
		});
		final_decision = raw->approval_decision;
		if(raw->agent.cancel_requested.load() || shutting_down_ || raw->shutdown.load())
			final_decision = (int)AgentToolDecision::DENY;
		raw->approval_waiting = false;
		raw->approval_decision = -1;
		raw->approval = AgentToolApproval();
		run = raw->approval_policy.Decide(call.name, final_decision < 0 ? AgentToolDecision::DENY
		                                                                : (AgentToolDecision)final_decision);
		bool known = false;
		for(const String& t : raw->info.approved_tools)
			if(t == call.name) { known = true; break; }
		if(run && final_decision == (int)AgentToolDecision::APPROVE_FOR_SESSION && !known) {
			// Persist the remembered decision with the session so a resume or a daemon
			// restart does not resurrect the prompt for a tool already allowed here.
			raw->info.approved_tools.Add(call.name);
			raw->info.updated = Now();
			SaveCatalogLocked();
		}
	}
	Notify(request.session_id);
	// The resolution carries the decision for watchers (ManagerApp's view, replay logs); an
	// attached client that decided it locally does not need its own echo back.
	RelayApproval(request, "resolved", final_decision);
	return run;
}

// The ask_question wait (Seppo 2026-12-30, batched 2026-12-31): publish the questions, block the
// worker until the operator has answered them all -- or the session stops, which voids the wait
// exactly like a denied call. A single-question batch returns its answer verbatim, exactly the
// old contract; a multi-question batch returns numbered blocks pairing each answer with its Q.
String AgentSessionRuntime::RaiseQuestion(RuntimeSession* raw, const Vector<String>& texts, const Vector<String>& options)
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(shutting_down_ || raw->shutdown.load() || raw->agent.cancel_requested.load())
			return "Error: the session stopped before the question could be asked.";
		// Questions travel as one record of fixed slots: staged-Core Vectors are move-only here,
		// so the batch lives in AgentQuestion.items (a copy-safe array), never in a Vector member.
		int n = texts.GetCount();
		if(n > s_MaxAskQuestions)
			n = s_MaxAskQuestions;
		raw->question = AgentQuestion();
		raw->question.session_id = raw->info.id;
		raw->question.request_id = Format("ask-%lld", Now());
		raw->question.created = Now();
		for(int i = 0; i < n; i++) {
			raw->question.items[i].text = texts[i];
			raw->question.items[i].options = i < options.GetCount() ? options[i] : String();
		}
		raw->question.count = n;
		raw->question_state = 0;
		raw->question_waiting = true;
	}
	// The conversation-change push rides along with the tool call's own append; this Notify keeps
	// attached clients current even when the raise lands between two turns.
	Notify(raw->question.session_id);
	bool answered = false;
	String result;
	{
		std::unique_lock<std::mutex> lock(mutex_);
		raw->question_wake.wait(lock, [&] {
			return raw->question_state != 0 || shutting_down_ || raw->shutdown.load() ||
			       raw->agent.cancel_requested.load();
		});
		answered = raw->question_state == 1; // an answer that landed wins over a racing stop
		if(answered) {
			int n = raw->question.AskCount();
			if(n == 1)
				result = raw->question.items[0].answer; // the original verbatim contract
			else {
				StringBuffer out;
				for(int i = 0; i < n; i++) {
					if(i)
						out << "\n\n";
					out << Format("%d. %s\n   Answer: %s", i + 1, raw->question.items[i].text,
					              raw->question.items[i].answered && !raw->question.items[i].answer.IsEmpty() ?
					              raw->question.items[i].answer : String("(not answered)"));
				}
				result = String(out);
			}
		}
		raw->question_waiting = false;
		raw->question_state = 0;
		raw->question = AgentQuestion();
	}
	if(!answered)
		return "Error: the question was voided before an answer arrived (the session stopped or was "
		       "interrupted); continue without it, or ask again after resuming.";
	return result;
}

void AgentSessionRuntime::RunSession(RuntimeSession* session)
{
	for(;;) {
		{
			std::unique_lock<std::mutex> wait_lock(session->wait_mutex);
			session->wake.wait(wait_lock, [&] {
				return session->shutdown.load() ||
				       (!session->paused.load() && (session->agent.HasQueuedInput() || session->job.load() != JOB_NONE));
			});
			if(session->shutdown.load())
				return;
		}
		int job = JOB_NONE;
		String job_text;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if(session->paused.load())
				continue;
			job = session->job.exchange(JOB_NONE);
			job_text = session->job_text;
			session->job_text.Clear();
			session->info.status = "running";
			session->info.updated = Now();
			session->agent.config.mode = session->info.approval_mode;
			session->agent.tool_mode = session->info.agent_mode;
			SaveCatalogLocked();
		}
		Notify(session->info.id);
		bool stream_turn = stream_policy_ != AgentSessionTextStreamPolicy::NON_STREAMING && job != JOB_SHELL;
		if(stream_turn) {
			std::lock_guard<std::mutex> lock(session->stream_mutex);
			session->stream_turn_id = session->info.id + ":" + AsString(++session->stream_turn_count);
			session->stream_sequence = 0;
			session->stream_error.Clear();
			session->stream_first_response = true;
			session->stream_active = true;
		}
		bool ok = job == JOB_COMPACT ? session->agent.Compact(job_text, true)
		        : job == JOB_SHELL   ? session->agent.RunLocalCommand(job_text, true)
		        : session->agent.ExecuteTask(String(), true);
		String id = session->info.id;
		AgentSessionStreamEvent terminal;
		String turn_error;
		bool emit_terminal = false;
		if(stream_turn) {
			std::lock_guard<std::mutex> lock(session->stream_mutex);
			if(session->stream_active) {
				terminal.session_id = id;
				terminal.turn_id = session->stream_turn_id;
				terminal.sequence = session->stream_sequence++;
				turn_error = session->stream_error;
				session->stream_active = false;
				session->stream_turn_id.Clear();
				emit_terminal = true;
			}
		}
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if(session->paused.load() || session->agent.cancel_requested.load())
				session->info.status = "paused";
			else
				session->info.status = ok ? "ready" : "error";
			if(ok)
				session->info.last_error.Clear();
			else if(!session->agent.cancel_requested.load() && session->info.last_error.IsEmpty())
				session->info.last_error = "agent turn failed";
			session->info.retry_notice.Clear();   // the terminal state supersedes any live retry countdown
			session->info.updated = Now();
			SaveCatalogLocked();
		}
		Notify(id);
		if(emit_terminal) {
			if(ok)
				terminal.kind = AgentSessionStreamKind::COMPLETE;
			else if(turn_error == "Task cancelled by user" ||
			        (turn_error.IsEmpty() && (session->shutdown.load() ||
			         (session->paused.load() && session->agent.cancel_requested.load())))) {
				terminal.kind = AgentSessionStreamKind::CANCELLED;
				terminal.error = turn_error.IsEmpty() ? String("Task cancelled") : turn_error;
			}
			else {
				terminal.kind = AgentSessionStreamKind::STREAM_ERROR;
				terminal.error = turn_error.IsEmpty() ? String("agent turn failed") : turn_error;
			}
			if(WhenStream)
				WhenStream(terminal);
			RelayStreamEvent(terminal); // task 9 D2: turn terminal state rides the same relay
		}
	}
}

bool AgentSessionRuntime::GetInfo(const String& id, AgentSessionInfo& info) const
{
	if(remote_) {
		String error; // no out-param on this signature; RemoteCall's diagnosis is discarded
		ValueMap request;
		request.Add("command", Value(String("info")));
		request.Add("id", Value(id));
		ValueMap response;
		if(!RemoteCall(request, response, error))
			return false;
		sReadSessionJson(response, info);
		return true;
	}
	std::lock_guard<std::mutex> lock(mutex_);
	RuntimeSession* session = FindLocked(id);
	if(!session)
		return false;
	info = session->info;
	return true;
}

bool AgentSessionRuntime::GetConversation(const String& id, Conversation& conversation) const
{
	if(remote_) {
		String error; // no out-param on this signature; RemoteCall's diagnosis is discarded
		ValueMap request;
		request.Add("command", Value(String("transcript")));
		request.Add("id", Value(id));
		ValueMap response;
		if(!RemoteCall(request, response, error))
			return false;
		Value snapshot = response["conversation"];
		if(snapshot.Is<void>()) {
			error = "the session broker predates full transcript snapshots";
			return false;
		}
		try {
			LoadFromJsonValue(conversation, snapshot); // void-returning; shape errors throw
		}
		catch(const ValueTypeError&) {
			error = "unreadable transcript snapshot";
			return false;
		}
		catch(const JsonizeError&) {
			error = "unreadable transcript snapshot";
			return false;
		}
		return true;
	}
	std::lock_guard<std::mutex> lock(mutex_);
	RuntimeSession* session = FindLocked(id);
	if(!session)
		return false;
	std::lock_guard<std::mutex> snapshot_lock(session->snapshot_mutex);
	conversation = session->snapshot;
	return true;
}

Vector<AgentSessionInfo> AgentSessionRuntime::List(bool include_archived) const
{
	Vector<AgentSessionInfo> list;
	if(remote_) {
		String error; // no out-param on this signature; RemoteCall's diagnosis is discarded
		ValueMap request;
		request.Add("command", Value(String("list")));
		request.Add("include_archived", Value(include_archived));
		ValueMap response;
		if(!RemoteCall(request, response, error) || !IsValueArray(response["sessions"]))
			return list;
		ValueArray sessions = response["sessions"];
		for(int i = 0; i < sessions.GetCount(); i++) {
			if(!IsValueMap(sessions[i]))
				continue;
			AgentSessionInfo info;
			sReadSessionJson(ValueMap(sessions[i]), info);
			list.Add(info);
		}
		return list;
	}

	std::lock_guard<std::mutex> lock(mutex_);
	for(const auto& session : sessions_)
		if(include_archived || !session->info.archived)
			list.Add(session->info);
	return list;
}

bool AgentSessionRuntime::SetArchivedLocked(const String& id, bool archived, String& error)
{
	RuntimeSession* session = FindLocked(id);
	if(!session) {
		error = "unknown agent session";
		return false;
	}
	if(archived && (session->info.status == "running" || session->info.status == "queued")) {
		error = "stop the session before archiving it";
		return false;
	}
	if(session->info.archived == archived)
		return true;
	session->info.archived = archived;
	session->info.updated = Now();
	if(!SaveCatalogLocked()) {
		session->info.archived = !archived;
		error = "failed to persist agent catalog";
		return false;
	}
	return true;
}

bool AgentSessionRuntime::Archive(const String& id, String& error)
{
	{
	if(remote_) {
	return RemoteSimple("archive", id, error);
	}
	
		std::lock_guard<std::mutex> lock(mutex_);
		if(!SetArchivedLocked(id, true, error))
			return false;
	}
	Notify(id);
	return true;
}

bool AgentSessionRuntime::Restore(const String& id, String& error)
{
	{
	if(remote_) {
	return RemoteSimple("restore", id, error);
	}
	
		std::lock_guard<std::mutex> lock(mutex_);
		if(!SetArchivedLocked(id, false, error))
			return false;
	}
	Notify(id);
	return true;
}

bool AgentSessionRuntime::SetPinned(const String& id, bool pinned, String& error)
{
	{
	if(remote_) {
	return RemoteBoolKey("pin", id, "pinned", pinned, error);
	}
	
		std::lock_guard<std::mutex> lock(mutex_);
		RuntimeSession* session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		if(session->info.pinned == pinned)
			return true;
		session->info.pinned = pinned;
		if(pinned) {
			int top = 0; // the pin order continues after the highest existing one, as kilo's slots do
			for(const auto& other : sessions_)
				if(other.get() != session && other->info.pinned)
					top = max(top, other->info.pin_order);
			session->info.pin_order = top + 1;
		}
		else {
			session->info.pin_order = 0;
		}
		if(!SaveCatalogLocked()) {
			session->info.pinned = !pinned;
			error = "failed to persist agent catalog";
			return false;
		}
	}
	Notify(id);
	return true;
}

bool AgentSessionRuntime::Rename(const String& id, const String& name, String& error)
{
	String clean = TrimBoth(name);
	if(remote_) {
	return RemoteKeyVal("rename", id, "name", name, error);
	}
	
	if(clean.IsEmpty()) {
		error = "a session name is required";
		return false;
	}
	WString wide = clean.ToWString();
	if(wide.GetCount() > MAX_SESSION_NAME) {
		error = Format("a session name can have at most %d characters", (int)MAX_SESSION_NAME);
		return false;
	}
	for(wchar c : wide)
		if(c < 32 || c == 127) {
			error = "a session name cannot contain control characters";
			return false;
		}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(shutting_down_) {
			error = "session runtime is shutting down";
			return false;
		}
		RuntimeSession* session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		if(session->info.name == clean)
			return true;
		String old_name = session->info.name;
		int64 old_updated = session->info.updated, old_modified = session->info.modified;
		session->info.name = clean;
		// A rename is a change the user made to the thread: Last Modified follows it (SI-TEST C5).
		session->info.updated = session->info.modified = Now();
		if(!SaveCatalogLocked()) {
			session->info.name = old_name;
			session->info.updated = old_updated;
			session->info.modified = old_modified;
			error = "failed to persist agent catalog";
			return false;
		}
	}
	Notify(id);
	return true;
}

bool AgentSessionRuntime::SetProject(const String& id, const String& project, String& error)
{
	String clean = TrimBoth(project);
	if(remote_) {
	return RemoteKeyVal("tag", id, "tag", project, error);
	}
	
	for(wchar c : clean.ToWString())
		if(c < 32 || c == 127) {
			error = "a project tag cannot contain control characters";
			return false;
		}
	if(clean.ToWString().GetCount() > MAX_SESSION_NAME) {
		error = Format("a project tag can have at most %d characters", (int)MAX_SESSION_NAME);
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(shutting_down_) {
			error = "session runtime is shutting down";
			return false;
		}
		RuntimeSession* session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		if(session->info.project == clean)
			return true;
		String old_project = session->info.project;
		int64 old_updated = session->info.updated, old_modified = session->info.modified;
		session->info.project = clean;
		// The running agent picks the new tag up on its next tool dispatch.
		session->agent.config.project_tag = clean;
		// A tag is a change the user made to the thread, as a rename is: Last Modified follows it.
		session->info.updated = session->info.modified = Now();
		if(!SaveCatalogLocked()) {
			session->info.project = old_project;
			session->agent.config.project_tag = old_project;
			session->info.updated = old_updated;
			session->info.modified = old_modified;
			error = "failed to persist agent catalog";
			return false;
		}
	}
	Notify(id);
	return true;
}

bool AgentSessionRuntime::SetTty(const String& id, const String& endpoint, String& error)
{
	String clean = sNormalizeTtyEndpoint(endpoint);
	if(remote_) {
		return RemoteKeyVal("set_tty", id, "endpoint", endpoint, error);
	}
	if(!clean.IsEmpty()) {
		for(wchar c : clean.ToWString())
			if(c < 32 || c == 127) {
				error = "a tty endpoint cannot contain control characters";
				return false;
			}
		if(!FileExists(clean)) {
			error = "tty endpoint not found (is its server running?): " + clean;
			return false;
		}
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(shutting_down_) {
			error = "session runtime is shutting down";
			return false;
		}
		RuntimeSession* session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		if(session->info.tty_endpoint == clean)
			return true; // nothing to change
		String old_endpoint = session->info.tty_endpoint;
		int64 old_updated = session->info.updated;
		session->info.tty_endpoint = clean;
		session->agent.config.tty_endpoint = clean;
		if(clean.IsEmpty()) {
			// Detach: stop the bridge but keep the channel object -- the registered TtyTool
			// holds a raw pointer to it and simply reports "not attached" from here on.
			if(session->tty)
				session->tty->Close();
		}
		else {
			if(!session->tty)
				session->tty = std::make_shared<TtyChannel>();
			String tty_error;
			if(!session->tty->Open(clean, tty_error)) {
				// Roll the channel back to the previous attachment so config and channel agree.
				String ignored;
				session->tty->Open(old_endpoint, ignored);
				session->info.tty_endpoint = old_endpoint;
				session->agent.config.tty_endpoint = old_endpoint;
				error = "cannot connect to " + clean + ": " + tty_error;
				return false;
			}
		}
		session->info.updated = Now();
		if(!SaveCatalogLocked()) {
			session->info.tty_endpoint = old_endpoint;
			session->agent.config.tty_endpoint = old_endpoint;
			session->info.updated = old_updated;
			error = "failed to persist agent catalog";
			return false;
		}
	}
	Notify(id);
	return true;
}

bool AgentSessionRuntime::LinkWorkspace(const String& id, const String& path, String& error)
{
	String folder;
	if(remote_) {
	return RemoteKeyVal("link_workspace", id, "path", path, error);
	}
	
	if(!TrimBoth(path).IsEmpty()) {
		folder = NormalizePath(ExpandHomePath(TrimBoth(path)));
		while(folder.GetCount() > 1 && folder.EndsWith("/"))
			folder.Trim(folder.GetCount() - 1);
		if(!DirectoryExists(folder)) {
			error = "the workspace must be an existing folder";
			return false;
		}
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(shutting_down_) {
			error = "session runtime is shutting down";
			return false;
		}
		RuntimeSession* session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		if(session->info.status == "running" || session->info.status == "queued" ||
		   session->agent.running.load()) {
			error = "the workspace can be changed only while the thread is idle";
			return false;
		}
		if(session->info.linked_workspace == folder)
			return true;
		String old = session->info.linked_workspace;
		int64 old_updated = session->info.updated;
		session->info.linked_workspace = folder;
		session->info.updated = Now();
		if(!SaveCatalogLocked()) {
			session->info.linked_workspace = old;
			session->info.updated = old_updated;
			error = "failed to persist agent catalog";
			return false;
		}
		session->agent.config.tool_dir = folder;
	}
	Notify(id);
	return true;
}

bool AgentSessionRuntime::IsBusyLocked(const RuntimeSession& session) const
{
	const String& status = session.info.status;
	return status == "running" || status == "queued" || status == "stopping" ||
	       session.agent.running.load() || session.approval_waiting || session.job.load() != JOB_NONE ||
	       (!session.paused.load() && session.agent.HasQueuedInput());
}

static String SessionFilePath(const String& workspace_dir, const String& id)
{
	return AppendFileName(SessionStore::GetSessionDir(workspace_dir), id + ".json");
}

bool AgentSessionRuntime::Delete(const String& id, String& error)
{
	std::unique_ptr<RuntimeSession> removed;
	if(remote_) {
	return RemoteSimple("delete", id, error);
	}
	
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(shutting_down_) {
			error = "session runtime is shutting down";
			return false;
		}
		size_t at = 0;
		while(at < sessions_.size() && sessions_[at]->info.id != id)
			at++;
		if(at == sessions_.size()) {
			error = "unknown agent session";
			return false;
		}
		RuntimeSession& session = *sessions_[at];
		if(IsBusyLocked(session)) {
			error = "the thread is busy; stop it before deleting it";
			return false;
		}
		String file = SessionFilePath(session.info.workspace_dir, id);
		removed = std::move(sessions_[at]);
		sessions_.erase(sessions_.begin() + at);
		if(!SaveCatalogLocked()) {
			sessions_.insert(sessions_.begin() + at, std::move(removed));
			error = "failed to persist agent catalog";
			return false;
		}
		// The worker cannot start a turn now: it needs this lock and finds the session paused.
		if(FileExists(file) && !FileDelete(file)) {
			sessions_.insert(sessions_.begin() + at, std::move(removed));
			SaveCatalogLocked();
			error = "could not delete the conversation file " + file;
			return false;
		}
		removed->shutdown.store(true);
		removed->paused.store(true);
	}
	{
		std::lock_guard<std::mutex> wait_lock(removed->wait_mutex);
	}
	removed->approval_wake.notify_all();
	removed->question_wake.notify_all();
	removed->wake.notify_one();
	if(removed->worker.joinable())
		removed->worker.join();
	removed.reset();
	Notify(id);
	return true;
}

bool AgentSessionRuntime::Move(const String& id, const String& path, String& error)
{
	String folder = NormalizePath(ExpandHomePath(TrimBoth(path)));
	if(remote_) {
	return RemoteKeyVal("move", id, "folder", path, error);
	}
	
	while(folder.GetCount() > 1 && folder.EndsWith("/"))
		folder.Trim(folder.GetCount() - 1);
	if(TrimBoth(path).IsEmpty() || !DirectoryExists(folder)) {
		error = "the workspace must be an existing folder";
		return false;
	}
	String left_behind;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(shutting_down_) {
			error = "session runtime is shutting down";
			return false;
		}
		RuntimeSession* session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		AgentSessionInfo& info = session->info;
		bool same_storage = NormalizePath(info.workspace_dir) == folder;
		if(same_storage && (info.linked_workspace.IsEmpty() || info.linked_workspace == folder))
			return true;
		if(IsBusyLocked(*session)) {
			error = "the thread is busy; stop it before moving it";
			return false;
		}
		String from = SessionFilePath(info.workspace_dir, id), to = SessionFilePath(folder, id);
		bool copied = false;
		if(!same_storage) {
			if(FileExists(to)) {
				error = "the folder already has a conversation file with this thread's id: " + to;
				return false;
			}
			if(FileExists(from)) {
				AgentSession check;
				if(!RealizeDirectory(GetFileFolder(to)) || !FileCopy(from, to) ||
				   !SessionStore::Load(folder, id, check)) {
					FileDelete(to);
					error = "could not copy the conversation to " + to;
					return false;
				}
				copied = true;
			}
		}
		String old_dir = info.workspace_dir, old_link = info.linked_workspace;
		int64 old_updated = info.updated;
		info.workspace_dir = folder;
		info.linked_workspace = folder;
		info.updated = Now();
		if(!SaveCatalogLocked()) {
			info.workspace_dir = old_dir;
			info.linked_workspace = old_link;
			info.updated = old_updated;
			if(copied)
				FileDelete(to);
			error = "failed to persist agent catalog";
			return false;
		}
		session->agent.config.workspace_dir = folder;
		session->agent.config.tool_dir = folder;
		if(copied && !FileDelete(from))
			left_behind = from;
	}
	error.Clear();
	if(left_behind.GetCount())
		error = "moved; the old conversation file could not be removed: " + left_behind;
	Notify(id);
	return true;
}

bool AgentSessionRuntime::MarkAccessed(const String& id, String& error)
{
	{
	if(remote_) {
	return RemoteSimple("mark_accessed", id, error);
	}
	
		std::lock_guard<std::mutex> lock(mutex_);
		RuntimeSession* session = FindLocked(id);
		if(!session) {
			error = "unknown agent session";
			return false;
		}
		int64 old = session->info.accessed;
		session->info.accessed = Now();
		if(!SaveCatalogLocked()) {
			session->info.accessed = old;
			error = "failed to persist agent catalog";
			return false;
		}
	}
	Notify(id);
	return true;
}

void AgentSessionRuntime::SetClock(Function<int64()> clock)
{
	if(remote_) {
	return; // the owning process keeps its own clock
	}
	std::lock_guard<std::mutex> lock(clock_mutex_);
	
	clock_ = pick(clock);
}

int64 AgentSessionRuntime::Now() const
{
	std::lock_guard<std::mutex> lock(clock_mutex_);
	return clock_ ? clock_() : (int64)time(nullptr);
}

void AgentSessionRuntime::Shutdown()
{
	std::vector<RuntimeSession*> sessions;
	if(remote_) {
		// Detaching never touches the daemon: the sessions outlive this UI by design.
		attach_stop_.store(true);
		if(attach_thread_.joinable())
			attach_thread_.join();
		// No subscription runs anymore, so liveness reads false -- IsBrokerReady promises
		// "reachable right now", and a detached client is not attached.
		remote_alive_.store(false);
		return;
	}

	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(shutting_down_)
			return;
		shutting_down_ = true;
		for(const auto& session : sessions_) {
			session->shutdown.store(true);
			session->paused.store(true);
			session->info.status = "paused";
			session->info.updated = Now();
			session->agent.Cancel();
			sessions.push_back(session.get());
		}
		// Persist BEFORE StopBroker: SaveCatalogLocked refuses to write once broker_ready_ is
		// cleared (the second-instance guard), so stopping the listener first used to silently
		// drop exactly the paused-status catalog this shutdown exists to save.
		SaveCatalogLocked();
	}
	StopBroker();
	for(RuntimeSession* session : sessions) {
		session->approval_wake.notify_all();
		session->question_wake.notify_all();
		session->wake.notify_one();
	}
	for(RuntimeSession* session : sessions)
		if(session->worker.joinable())
			session->worker.join();
}

#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
// Connects to a broker socket with a bound: an owner that stopped accepting fills the accept
// queue until it overflows, and a plain blocking connect() then parks the caller here forever
// (a Dec-25 launch hung blank against exactly such a wedged owner). EINPROGRESS resolves through
// poll; -2 reports "not answering" apart from the plain failures so callers can tell a wedged
// holder from a gone one. The descriptor comes back blocking for the RPC caller.
static int sBrokerConnect(const String& path, int timeout_ms)
{
	int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
	if(fd < 0)
		return -1;
	// Close-on-exec is NOT the default for plain socket(): a self-restart (the admin control
	// bus re-execs the seat in place) would otherwise carry every held subscription into the
	// new image and leave the daemon pinning those sinks forever.
	::fcntl(fd, F_SETFD, ::fcntl(fd, F_GETFD) | FD_CLOEXEC);
	sockaddr_un address;
	memset(&address, 0, sizeof(address));
	address.sun_family = AF_UNIX;
	strncpy(address.sun_path, ~path, sizeof(address.sun_path) - 1);
	int flags = ::fcntl(fd, F_GETFL, 0);
	::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
	int rc = ::connect(fd, (sockaddr*)&address, sizeof(address));
	if(rc != 0) {
		if(errno != EINPROGRESS) {
			::close(fd);
			return -1;
		}
		pollfd watch = { fd, POLLOUT, 0 };
		rc = ::poll(&watch, 1, timeout_ms);
		if(rc <= 0) {
			::close(fd);
			return rc == 0 ? -2 : -1;
		}
		int pending = 0;
		socklen_t len = sizeof(pending);
		::getsockopt(fd, SOL_SOCKET, SO_ERROR, &pending, &len);
		if(pending != 0) {
			::close(fd);
			return -1;
		}
	}
	::fcntl(fd, F_SETFL, flags);
	return fd;
}

// Takes a broker path over from a live owner (StartBroker calls it): one SweAgentTui runs at
// a time (Seppo, 2026-12-25), so every collision comes from a rebuild that left an old owner
// running or from a second launch -- the newcomer claims the path instead of dying with
// "another Playground owns it". Asks the owner to release first ("takeover"; newer builds do),
// fire-and-forget since a wedged owner may never read it, then SIGTERM, then SIGKILL -- a
// stopped or wedged owner answers only the last. Returns empty once the path is free, else why
// the owner would not yield.
static String FreeBrokerPath(pid_t owner, const String& path)
{
	if(owner <= 0 || owner == ::getpid())
		return "the process holding the session broker could not be identified";
	auto listening = [&]() {
		int probe = sBrokerConnect(path, 100);
		if(probe >= 0)
			::close(probe);
		return probe >= 0;
	};
	int coop = sBrokerConnect(path, 250);
	if(coop >= 0) {
		// Best effort; older builds answer "unknown command" and nobody reads the reply.
		ValueMap request;
		request.Add("command", "takeover");
		String payload = AsJSON(Value(request)) + "\n";
		const char* data = ~payload;
		int remaining = payload.GetCount();
		while(remaining > 0) {
			ssize_t sent = ::send(coop, data, remaining, MSG_NOSIGNAL);
			if(sent <= 0)
				break;
			data += sent;
			remaining -= sent;
		}
		::close(coop);
	}
	// The displaced instance goes away whether it released politely or not -- one window at a
	// time, never a broker-less zombie. SIGTERM first; a stopped or wedged owner (Seppo's Guake
	// copy suspended mid-rebuild held the path this way) answers only the SIGKILL escalation.
	::kill(owner, SIGTERM);
	for(int i = 0; i < 30 && listening(); i++)
		Sleep(50);
	if(listening()) {
		::kill(owner, SIGKILL);
		for(int i = 0; i < 10 && listening(); i++)
			Sleep(50);
	}
	if(listening())
		return Format("PID %d kept the session broker", (int)owner);
	struct stat st;
	if(::lstat(~path, &st) == 0 && S_ISSOCK(st.st_mode))
		::unlink(~path); // a killed owner leaves its socket file behind
	return String();
}
#endif

#if defined(PLATFORM_WIN32)
// Windows transport decision (full rationale in C:\Users\sblo\squawk\windows-support-report.md):
// AF_UNIX exists on Win10+ but behaves differently enough from the Linux socket API that the
// broker listens on 127.0.0.1 instead and leaves a one-line JSON endpoint descriptor at the
// usual socket path: {"transport":"tcp","host":"127.0.0.1","port":N,"pid":P}. The wire protocol
// stays byte-for-byte the Linux one -- one JSON request line out, one JSON reply line back --
// only the carriage differs, so external producers reach it with stdlib sockets alone. The
// descriptor's pid field plays the role SO_PEERCRED gives on Linux and drives the takeover
// escalation below; the loopback-only bind plus the user-profile ACL inherited by the descriptor
// file stand in for the chmod 0600 the Linux socket file gets.
static std::atomic<int64_t> sWinBrokerListener = -1;

static void sEnsureWinsockStarted()
{
	ONCELOCK {
		WSADATA data;
		WSAStartup(MAKEWORD(2, 2), &data);
	}
}

// Reads the endpoint descriptor; false when missing, unreadable, or nonsense -- every caller
// reads that as "no broker is listening there".
static bool sReadBrokerEndpointFile(const String& path, int& port, int& pid)
{
	port = 0;
	pid = 0;
	String text = LoadFile(path);
	if(text.IsEmpty())
		return false;
	Value parsed = ParseJSON(text);
	if(!IsValueMap(parsed))
		return false;
	ValueMap endpoint(parsed);
	// The fork's Value has no AsInt(); ParseJSON yields numbers as doubles, so accept
	// either numeric flavor explicitly -- anything else (missing key, string, container)
	// leaves the field at 0 and fails the sanity check below.
	Value pv = endpoint["port"];
	Value idv = endpoint["pid"];
	if(pv.Is<double>() || pv.Is<int>())
		port = (int)pv;
	if(idv.Is<double>() || idv.Is<int>())
		pid = (int)idv;
	return port > 0 && port < 65536;
}

// Connects to the loopback endpoint with a bound, mirroring sBrokerConnect's contract: >=0 the
// connected socket, -1 refused or failed outright, -2 still connecting past the deadline (an
// overflowed accept queue). The fork pins _WIN32_WINNT to XP levels, so select()/WSAPoll are off
// the table: an EINPROGRESS-equivalent is polled through getpeername/SO_ERROR on a GetTickCount
// deadline instead. The descriptor comes back blocking for the RPC caller.
static int64_t sWinBrokerConnectPort(int port, int timeout_ms)
{
	SOCKET sock = ::socket(AF_INET, SOCK_STREAM, 0);
	if(sock == INVALID_SOCKET)
		return -1;
	sockaddr_in address;
	memset(&address, 0, sizeof(address));
	address.sin_family = AF_INET;
	address.sin_port = htons((u_short)port);
	address.sin_addr.s_addr = inet_addr("127.0.0.1");
	u_long nonblocking = 1;
	::ioctlsocket(sock, FIONBIO, &nonblocking);
	int rc = ::connect(sock, (sockaddr*)&address, sizeof(address));
	if(rc != 0) {
		int err = ::WSAGetLastError();
		if(err != WSAEWOULDBLOCK && err != WSAEINPROGRESS) {
			::closesocket(sock);
			return -1;
		}
		DWORD started = ::GetTickCount();
		for(;;) {
			Sleep(5);
			sockaddr_in peer;
			int peer_len = sizeof(peer);
			if(::getpeername(sock, (sockaddr*)&peer, &peer_len) == 0)
				break; // connected while we were watching
			int pending = 0;
			int pending_len = sizeof(pending);
			::getsockopt(sock, SOL_SOCKET, SO_ERROR, (char*)&pending, &pending_len);
			if(pending != 0) {
				::closesocket(sock);
				return -1;
			}
			if(::GetTickCount() - started >= (DWORD)timeout_ms) {
				::closesocket(sock);
				return -2;
			}
		}
	}
	nonblocking = 0;
	::ioctlsocket(sock, FIONBIO, &nonblocking);
	return (int64_t)sock; // loopback connects normally complete synchronously above
}

static int64_t sWinBrokerConnectPath(const String& path, int timeout_ms)
{
	sEnsureWinsockStarted();
	int port = 0;
	int pid = 0;
	if(!sReadBrokerEndpointFile(path, port, pid))
		return -1;
	return sWinBrokerConnectPort(port, timeout_ms);
}

// The Windows stand-in for SO_PEERCRED ownership: which pid owns the TCP LISTEN row on a
// given loopback port? StartBroker needs this to judge a leftover endpoint descriptor --
// a connect probe alone cannot tell "the described owner still serves here" from "some
// unrelated process recycled the port", and engaging the takeover ladder against an
// impostor would both fail (the dead pid cannot be terminated) and poke a foreign service.
// Returns the owning pid, -1 when no listener holds the port (definitively stale), or -2
// when the table could not be read (caller falls back to a plain reachability probe).
static int sWinListenerOwnerPid(int port)
{
	DWORD size = 0;
	DWORD rc = ::GetExtendedTcpTable(NULL, &size, TRUE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0);
	if(rc != ERROR_INSUFFICIENT_BUFFER)
		return -2;
	MIB_TCPTABLE_OWNER_PID *tbl = (MIB_TCPTABLE_OWNER_PID *)malloc(size);
	if(!tbl)
		return -2;
	rc = ::GetExtendedTcpTable(tbl, &size, TRUE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0);
	int owner = -1;
	if(rc == NO_ERROR) {
		for(DWORD i = 0; i < tbl->dwNumEntries; i++) {
			const MIB_TCPROW_OWNER_PID& row = tbl->table[i];
			if(row.dwState == MIB_TCP_STATE_LISTEN &&
			   ntohs((u_short)row.dwLocalPort) == (u_short)port) {
				owner = (int)row.dwOwningPid;
				break;
			}
		}
	}
	free(tbl);
	return owner;
}

// Windows counterpart of FreeBrokerPath: the descriptor file names the owner pid (the role
// SO_PEERCRED plays on Linux), so the ladder is the cooperative "takeover" RPC -- standing in
// for SIGTERM, since a Windows console process has no graceful termination signal -- then
// TerminateProcess (the SIGKILL analog) against an owner that keeps holding. Unlike the Linux
// side this does NOT kill an owner that released politely but stayed alive: a blind kill of a
// descriptor pid could hit a recycled one, and the leftover instance is harmless because
// SaveCatalogLocked refuses to persist without the broker. Returns empty once the path is free,
// else why the owner would not yield.
static String sWinFreeBrokerPath(int owner, const String& path)
{
	sEnsureWinsockStarted();
	if(owner <= 0 || owner == (int)::GetCurrentProcessId())
		return "the process holding the session broker could not be identified";
	auto listening = [&]() {
		int64 probe = sWinBrokerConnectPath(path, 100);
		if(probe >= 0)
			::closesocket((SOCKET)probe);
		return probe >= 0;
	};
	int64 coop = sWinBrokerConnectPath(path, 250);
	if(coop >= 0) {
		// Best effort; older builds answer "unknown command" and nobody reads the reply.
		ValueMap request;
		request.Add("command", "takeover");
		String payload = AsJSON(Value(request)) + "\n";
		const char* data = ~payload;
		int remaining = payload.GetCount();
		while(remaining > 0) {
			int sent = ::send((SOCKET)coop, data, remaining, 0);
			if(sent <= 0)
				break;
			data += sent;
			remaining -= sent;
		}
		::closesocket((SOCKET)coop);
	}
	for(int i = 0; i < 30 && listening(); i++)
		Sleep(50);
	if(listening()) {
		HANDLE process = ::OpenProcess(PROCESS_TERMINATE, FALSE, owner);
		if(process) {
			::TerminateProcess(process, 0);
			::CloseHandle(process);
		}
		for(int i = 0; i < 10 && listening(); i++)
			Sleep(50);
	}
	if(listening())
		return Format("PID %d kept the session broker", owner);
	FileDelete(path); // a killed owner leaves its descriptor behind
	return String();
}
#endif

void AgentSessionRuntime::StartBroker()
{
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
	String directory = GetFileFolder(broker_path_);
	if(directory.IsEmpty() || broker_path_.GetCount() >= (int)sizeof(sockaddr_un::sun_path))
		return;
	RealizeDirectory(directory);
	// Private by default; SWEAGENT_BROKER_GROUP_ACCESS=1 widens dir/socket to group rwx/rw
	// so a supervisor account sharing the agents' group can watch sockets live (task 14 G0:
	// agents wear real accounts, their overseer must not be locked out of the wire).
	bool share_access = GetEnv("SWEAGENT_BROKER_GROUP_ACCESS") == "1";
	::chmod(~directory, share_access ? 0770 : 0700);
	struct stat st;
	if(::lstat(~broker_path_, &st) == 0) {
		if(!S_ISSOCK(st.st_mode) || st.st_uid != ::getuid())
			return;
		int probe = sBrokerConnect(broker_path_, 750);
		if(probe >= 0) {
#if defined(PLATFORM_FREEBSD)
			// FreeBSD has no SO_PEERCRED/ucred here; getpeereid gives uid/gid instead, so the
			// ladder drops the pid-signal escalation: same-account live owners get the
			// cooperative release attempt, foreign-account holders are refused outright.
			uid_t puid = 0; gid_t pgrp = 0;
			bool same_owner = ::getpeereid(probe, &puid, &pgrp) == 0 && puid == ::geteuid();
			::close(probe);
			String why;
			if(!same_owner)
				why = "a broker owned by another account holds the path";
			else {
				ValueMap request;
				request.Add("command", "takeover");
				String payload = AsJSON(Value(request)) + "\n";
				const char* data = ~payload;
				int remaining = payload.GetCount();
				int coop = sBrokerConnect(broker_path_, 250);
				if(coop >= 0) {
					while(remaining > 0) {
						ssize_t sent = ::send(coop, data, remaining, MSG_NOSIGNAL);
						if(sent <= 0)
							break;
						data += sent;
						remaining -= sent;
					}
					::close(coop);
				}
				auto listening = [&]() {
					int p = sBrokerConnect(broker_path_, 100);
					if(p >= 0)
						::close(p);
					return p >= 0;
				};
				for(int i = 0; i < 30 && listening(); i++)
					Sleep(50);
				if(listening())
					why = "the live session broker would not yield";
				else
					::unlink(~broker_path_); // a released owner leaves its descriptor behind
			}
			broker_takeover_ = why.IsEmpty() ? String("took over the session broker from the previous instance of this account") : why;
			if(!why.IsEmpty())
				return;
#else
			struct ucred cred;
			socklen_t cred_len = sizeof(cred);
			pid_t owner = ::getsockopt(probe, SOL_SOCKET, SO_PEERCRED, &cred, &cred_len) == 0 ? cred.pid : 0;
			::close(probe);
			String why = FreeBrokerPath(owner, ~broker_path_);
			broker_takeover_ = why.IsEmpty() ? Format("took over the session broker from PID %d (the previous instance is closed)", (int)owner) : why;
			if(!why.IsEmpty())
				return;
#endif
		}
		else if(::unlink(~broker_path_) != 0)
			return;
		else if(probe == -2)
			// A holder that stopped answering gives no pid to signal; unlinking the path alone
			// takes it over -- its orphaned listener stays reachable by nobody.
			broker_takeover_ = "the previous instance stopped answering the broker; took the path over";
	}
	int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
	if(fd < 0)
		return;
	::fcntl(fd, F_SETFD, ::fcntl(fd, F_GETFD) | FD_CLOEXEC); // see sBrokerConnect: no leak across self-restart
	sockaddr_un address;
	memset(&address, 0, sizeof(address));
	address.sun_family = AF_UNIX;
	strncpy(address.sun_path, ~broker_path_, sizeof(address.sun_path) - 1);
	if(::bind(fd, (sockaddr*)&address, sizeof(address)) != 0 ||
	   ::chmod(~broker_path_, share_access ? 0660 : 0600) != 0 || ::listen(fd, 16) != 0) {
		::close(fd);
		::unlink(~broker_path_);
		return;
	}
	// Socket inodes do NOT pick up a setgid directory's group on Linux -- in shared mode
	// align the socket's group with the runtime directory's so supervisor accounts in the
	// same group can actually connect (found during task 14 G0 provisioning).
	if(share_access) {
		struct stat dirstat;
		if(::lstat(~directory, &dirstat) == 0) {
			// By-path chown, NOT fchown-on-fd: measured on Linux (task 14 G0), fchown on a
			// pre-listen AF_UNIX fd reports success yet leaves the inode's group untouched;
			// chown through the path applies correctly.
			::chown(~broker_path_, -1, dirstat.st_gid);
		}
	}
	broker_stop_.store(false);
	broker_fd_.store(fd);
	broker_ready_ = true;
#elif defined(PLATFORM_WIN32)
	sEnsureWinsockStarted();
	String directory = GetFileFolder(broker_path_);
	if(directory.IsEmpty())
		return;
	RealizeDirectory(directory);
	// The descriptor file stands in for the socket inode: a leftover one names the previous
	// owner (pid + loopback port), which drives the same probe/takeover/stale-sweep flow as the
	// lstat/probe/unlink sequence above.
	if(FileExists(broker_path_)) {
		int port = 0;
		int pid = 0;
		bool described = sReadBrokerEndpointFile(broker_path_, port, pid);
		int self_pid = (int)::GetCurrentProcessId();
		int owner_pid = described ? sWinListenerOwnerPid(port) : -2;
		bool verified_owner = described && pid > 0 && pid != self_pid && owner_pid == pid;
		// Reach for the connect probe only when the endpoint might really be the described
		// owner's: a verified owner, or an unreadable ownership table (plain-probe fallback).
		// A foreign listener or an empty port means the descriptor is litter -- sweep it
		// without touching whoever now holds the port.
		int64 probe = -1;
		if(described && (verified_owner || owner_pid == -2)) {
			probe = sWinBrokerConnectPort(port, 750);
			if(probe >= 0)
				::closesocket((SOCKET)probe);
		}
		if(probe >= 0) {
			String why = sWinFreeBrokerPath(pid, broker_path_);
			broker_takeover_ = why.IsEmpty() ? Format("took over the session broker from PID %d (the previous instance is closed)", pid) : why;
			if(!why.IsEmpty())
				return;
		}
		else {
			if(!FileDelete(broker_path_))
				return; // a stale descriptor we cannot clear: refuse to fight over the path
			if(verified_owner)
				broker_takeover_ = "the previous instance stopped answering the broker; took the path over";
		}
	}
	SOCKET fd = ::socket(AF_INET, SOCK_STREAM, 0);
	if(fd == INVALID_SOCKET)
		return;
	sockaddr_in address;
	memset(&address, 0, sizeof(address));
	address.sin_family = AF_INET;
	address.sin_addr.s_addr = inet_addr("127.0.0.1");
	address.sin_port = 0; // the OS picks the port; the descriptor publishes it below
	if(::bind(fd, (sockaddr*)&address, sizeof(address)) != 0 || ::listen(fd, 16) != 0) {
		::closesocket(fd);
		FileDelete(broker_path_);
		return;
	}
	sockaddr_in bound;
	int bound_len = sizeof(bound);
	::getsockname(fd, (sockaddr*)&bound, &bound_len);
	ValueMap endpoint;
	endpoint.Add("transport", "tcp");
	endpoint.Add("host", "127.0.0.1");
	endpoint.Add("port", ntohs(bound.sin_port));
	endpoint.Add("pid", (int)::GetCurrentProcessId());
	if(!SaveFile(broker_path_, AsJSON(Value(endpoint)) + "\n")) {
		::closesocket(fd);
		return;
	}
	broker_stop_.store(false);
	sWinBrokerListener.store((int64_t)fd);
	broker_ready_ = true;
#endif
}

void AgentSessionRuntime::StopBroker()
{
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
	if(!broker_ready_)
		return;
	broker_stop_.store(true);
	int fd = broker_fd_.exchange(-1);
	if(fd >= 0) {
		::shutdown(fd, SHUT_RDWR);
		::close(fd);
	}
	if(broker_thread_.joinable())
		broker_thread_.join();
	// Client handlers run concurrently (a held subscribe connection can outlive many RPCs);
	// the stop flag above unwinds their loops within ~200 ms, so joining here bounds cleanly.
	{
		std::lock_guard<std::mutex> lock(client_conns_mutex_);
		for(auto& conn : client_conns_)
			if(conn.thread.joinable())
				conn.thread.join();
		client_conns_.clear();
	}
	::unlink(~broker_path_);
	broker_ready_ = false;
#elif defined(PLATFORM_WIN32)
	if(!broker_ready_)
		return;
	broker_stop_.store(true);
	int64_t fd = sWinBrokerListener.exchange(-1);
	if(fd >= 0) {
		// Wake the blocked accept() with a self-connect before tearing the listener down, so
		// RunBroker always observes the stop flag instead of parking in accept forever.
		sockaddr_in bound;
		int bound_len = sizeof(bound);
		if(::getsockname((SOCKET)fd, (sockaddr*)&bound, &bound_len) == 0) {
			SOCKET wake = ::socket(AF_INET, SOCK_STREAM, 0);
			if(wake != INVALID_SOCKET) {
				sockaddr_in address;
				memset(&address, 0, sizeof(address));
				address.sin_family = AF_INET;
				address.sin_addr.s_addr = inet_addr("127.0.0.1");
				address.sin_port = bound.sin_port;
				::connect(wake, (sockaddr*)&address, sizeof(address));
				::closesocket(wake);
			}
		}
		::shutdown((SOCKET)fd, SD_BOTH);
		::closesocket((SOCKET)fd);
	}
	if(broker_thread_.joinable())
		broker_thread_.join();
	// Concurrent client handlers (task 9 D1): same unwind-and-join as the POSIX branch.
	{
		std::lock_guard<std::mutex> lock(client_conns_mutex_);
		for(auto& conn : client_conns_)
			if(conn.thread.joinable())
				conn.thread.join();
		client_conns_.clear();
	}
	FileDelete(broker_path_);
	broker_ready_ = false;
#endif
}

void AgentSessionRuntime::RunBroker()
{
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
	while(!broker_stop_.load()) {
		int server = broker_fd_.load();
		if(server < 0)
			return;
		int client = ::accept(server, nullptr, nullptr);
		if(client >= 0)
			::fcntl(client, F_SETFD, ::fcntl(client, F_GETFD) | FD_CLOEXEC); // embedded hosts also self-restart: no fd may survive execv
		if(client < 0) {
			if(broker_stop_.load())
				return;
			if(errno == EINTR)
				continue;
			Sleep(10);
			continue;
		}
		timeval timeout = { 3, 0 };
		::setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
		// Serve on our own thread: a held "subscribe" connection must not stop the broker
		// from answering other clients' RPCs while it streams. Finished handlers are reaped
		// between accepts so their stacks do not accumulate over a long daemon life.
		ReapBrokerClients();
		std::shared_ptr<std::atomic<bool>> done = std::make_shared<std::atomic<bool>>(false);
		std::thread th([this, client, done]() {
			HandleBrokerClient(client);
			::close(client);
			done->store(true);
		});
		std::lock_guard<std::mutex> lock(client_conns_mutex_);
		client_conns_.push_back(BrokerClientConn{std::move(th), done});
	}
#elif defined(PLATFORM_WIN32)
	sEnsureWinsockStarted();
	while(!broker_stop_.load()) {
		int64_t server = sWinBrokerListener.load();
		if(server < 0)
			return;
		SOCKET client = ::accept((SOCKET)server, nullptr, nullptr);
		if(client == INVALID_SOCKET) {
			if(broker_stop_.load())
				return;
			Sleep(10);
			continue;
		}
		if(broker_stop_.load()) {
			::closesocket(client); // StopBroker's wake-up connection, nothing to serve
			return;
		}
		DWORD timeout = 3000; // the POSIX side's timeval {3, 0} receive bound, in milliseconds
		::setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout));
		// Concurrent client handlers (task 9 D1): mirror of the POSIX accept loop above.
		ReapBrokerClients();
		std::shared_ptr<std::atomic<bool>> done = std::make_shared<std::atomic<bool>>(false);
		int64_t c = (int64_t)client;
		std::thread th([this, c, done]() {
			HandleBrokerClient(c);
			::closesocket((SOCKET)c);
			done->store(true);
		});
		std::lock_guard<std::mutex> lock(client_conns_mutex_);
		client_conns_.push_back(BrokerClientConn{std::move(th), done});
	}
#endif
}

// Joins every broker-client handler that has finished (its thread sets `done` just before
// exiting) and drops it from the tracking vector, so idle RPC connections do not pile up
// unreaped threads over a daemon's life. Called from the accept loop between accepts.
void AgentSessionRuntime::ReapBrokerClients()
{
	std::lock_guard<std::mutex> lock(client_conns_mutex_);
	for(size_t i = 0; i < client_conns_.size();) {
		if(client_conns_[i].done && client_conns_[i].done->load()) {
			if(client_conns_[i].thread.joinable())
				client_conns_[i].thread.join();
			client_conns_.erase(client_conns_.begin() + i);
		}
		else
			i++;
	}
}

// One parsed broker request map in, the reply map out: the list/send/takeover contract every
// platform's client loop serves -- HandleBrokerClient below is only the I/O shell around this,
// so the wire behavior cannot drift between transports. TAKEOVER asks the caller to release its
// listener; which socket/path mechanics that involves is platform-side, so the verdict comes
// back as an action instead of mutating broker state here.
enum AgentBrokerCommandAction {
	AGENT_BROKER_COMMAND_REPLIED,
	AGENT_BROKER_COMMAND_RELEASE_LISTENER,
	AGENT_BROKER_COMMAND_SUBSCRIBE   // task 9 D1: hold the connection, stream events
};

// The session snapshot shared by the "info"/"list" verbs and every push event payload.
// Keys only ever get added (ManagerApp treats these shapes as contracts); a client that
// ignores unknown fields rides along. api_key_reference stays OFF the wire on purpose --
// attached clients never need it and ${file:...} references deserve no extra exposure.
static void sAddSessionJson(const AgentSessionInfo& info, ValueMap& m)
{
	m.Add("event", Value(String("session")));
	m.Add("id", Value(info.id));
	m.Add("name", Value(info.name));
	m.Add("status", Value(info.status));
	m.Add("project", Value(info.project));
	m.Add("model_name", Value(info.model_name));
	m.Add("workspace_dir", Value(info.workspace_dir));
	m.Add("linked_workspace", Value(info.linked_workspace));
	m.Add("updated", Value((int)info.updated));
	m.Add("modified", Value((int)info.modified));
	m.Add("created", Value((int)info.created));
	m.Add("needs_review", Value(info.needs_review));
	m.Add("pinned", Value(info.pinned));
	m.Add("pin_order", Value(info.pin_order));
	m.Add("archived", Value(info.archived));
	m.Add("thinking_effort", Value(info.thinking_effort));
	m.Add("approval_mode", Value(info.approval_mode));
	m.Add("agent_mode", Value(info.agent_mode));
	m.Add("pending_messages", Value(info.pending_messages.GetCount()));
	// D2 attach surface: everything a forwarding TUI reads off an AgentSessionInfo copy.
	m.Add("provider_endpoint", Value(info.provider_endpoint));
	m.Add("last_error", Value(info.last_error));
	m.Add("retry_notice", Value(info.retry_notice));
	m.Add("usage_report", Value(info.usage_report));
	m.Add("accessed", Value((int)info.accessed));
	m.Add("max_steps", Value(info.max_steps));
	m.Add("shell_timeout_secs", Value(info.shell_timeout_secs));
	m.Add("tty_endpoint", Value(info.tty_endpoint));
	ValueArray pending;
	for(const AgentPendingMessage& message : info.pending_messages) {
		ValueMap entry;
		entry.Add("id", Value(message.id));
		entry.Add("sender", Value(message.sender));
		entry.Add("text", Value(message.text));
		entry.Add("created", Value((int)message.created));
		entry.Add("rate_limited", Value(message.rate_limited));
		entry.Add("needs_review", Value(message.needs_review));
		pending.Add(entry);
	}
	m.Add("pending", pending);
	ValueMap view_json;
	const Vector<String>& view_keys = info.view.GetKeys();
	for(int i = 0; i < view_keys.GetCount(); i++)
		view_json.Add(view_keys[i], Value(info.view[i]));
	m.Add("view", view_json);
}

static bool sWantBool(const ValueMap& args, const char* key, bool fallback)
{
	Value v = args[key];
	if(v.Is<void>())
		return fallback;
	if(v.Is<bool>())
		return (bool)v;
	if(v.Is<int>() || v.Is<double>())
		return v != 0;
	return fallback;
}

static AgentBrokerCommandAction sEvaluateBrokerCommand(AgentSessionRuntime& runtime, ValueMap& args,
                                                       ValueMap& response, String& error)
{
	String command = args["command"];
	bool ok = false;
	bool release = false;
	bool subscribe = false;
	if(command == "list") {
		ValueArray list;
		for(const AgentSessionInfo& info : runtime.List(sWantBool(args, "include_archived", true))) {
			ValueMap entry;
			sAddSessionJson(info, entry);
			list.Add(entry);
		}
		response.Add("sessions", list);
		ok = true;
	}
	else if(command == "send") {
		bool waits = false;
		ok = runtime.SendFrom(args["sender"], args["recipient"], args["text"], waits, error,
		                      args["request_id"]);
		response.Add("status", waits ? "waiting_for_approval" : "queued");
	}
	// The TUI's composer Send (one session, plain text) -- kept separate from the agent-to-agent
	// "send" above so neither wire contract moves.
	else if(command == "send_message") {
		ok = runtime.Send(AsString(args["id"]), AsString(args["text"]), error);
	}
	else if(command == "archive") {
		ok = runtime.Archive(AsString(args["id"]), error);
	}
	else if(command == "restore") {
		ok = runtime.Restore(AsString(args["id"]), error);
	}
	else if(command == "compact") {
		ok = runtime.Compact(AsString(args["id"]), error, TrimBoth(AsString(args["instructions"])));
	}
	else if(command == "run_shell") {
		// The shell text rides "command_text": the protocol's own "command" field names the verb.
		ok = runtime.RunShell(AsString(args["id"]), AsString(args["command_text"]), error);
	}
	else if(command == "approvals") {
		// Read-only view of the tool call this session waits on (APPROVED_TOOLS). ok stays true
		// with "pending": false when nothing waits -- absence is a normal state, not an error.
		AgentToolApproval approval;
		if(runtime.GetToolApproval(AsString(args["id"]), approval)) {
			ValueMap entry;
			entry.Add("request_id", Value(approval.request_id));
			entry.Add("tool", Value(approval.tool));
			entry.Add("arguments", Value(approval.arguments));
			entry.Add("summary", Value(approval.summary));
			entry.Add("directory", Value(approval.directory));
			entry.Add("created", Value((int)approval.created));
			response.Add("pending", true);
			response.Add("approval", entry);
		}
		else {
			response.Add("pending", false);
		}
		ok = true;
	}
	else if(command == "approve") {
		// Decision as the enum int (ApprovalPolicy.h): DENY / APPROVE_ONCE / APPROVE_FOR_SESSION.
		int decision = sJsonInt(args, "decision", 0);
		if(decision < 0 || decision > 2) {
			error = "unknown approval decision";
		}
		else {
			ok = runtime.DecideToolApproval(AsString(args["id"]), AsString(args["request_id"]),
			                                (AgentToolDecision)decision, error);
		}
	}
	else if(command == "approve_message") {
		// Per-message release of a held pending message (task 13). Dispatched host-locally like
		// every other verb -- ApprovePending's remote refusal guards client-side proxies only --
		// so review clients get the same selective path the in-process GUI has. Bulk resume keeps
		// its recovered-state drain per Seppo's 2026-12-27 ruling; this verb adds choice, not rule.
		ok = runtime.ApprovePending(AsString(args["id"]), AsString(args["message_id"]),
		                            sWantBool(args, "override_limit", false), error);
	}
	else if(command == "takeover") {
		ok = true;
		response.Add("message", "releasing");
		release = true;
	}
	// ---- Task 9 D1: attach-protocol verbs ----
	else if(command == "spawn") {
		// One creation path for daemon and clients: the default spawn config carries the
		// provider settings; per-call arguments override only what they name. The catalog
		// keeps ${file:...} indirection -- no resolved secret ever crosses this wire.
		String name = TrimBoth(AsString(args["name"]));
		if(name.IsEmpty()) {
			error = "spawn requires a name";
		}
		else {
			AgentConfig config = runtime.DefaultSpawnConfig();
			String workspace = TrimBoth(AsString(args["workspace_dir"]));
			if(!workspace.IsEmpty())
				config.workspace_dir = workspace;
			String endpoint = TrimBoth(AsString(args["provider_endpoint"]));
			if(!endpoint.IsEmpty())
				config.provider_endpoint = endpoint;
			String model = TrimBoth(AsString(args["model_name"]));
			if(!model.IsEmpty())
				config.model_name = model;
			String api_key = TrimBoth(AsString(args["api_key"]));
			if(!api_key.IsEmpty())
				config.api_key = api_key;
			Value effort = args["thinking_effort"];
			if(!effort.Is<void>()) {
				int e = (effort.Is<double>() || effort.Is<int>()) ? (int)effort : config.thinking_effort;
				config.thinking_effort = e < 0 ? 0 : (e > 3 ? 3 : e);
			}
			String id;
			ok = runtime.Create(name, config, id, error);
			if(ok)
				response.Add("id", Value(id));
		}
	}
	else if(command == "import_session") {
		// The attached half of Import(): the client staged a session file in the workspace's
		// store (SessionStore::Save); the daemon applies its AuthStore-loaded spawn defaults
		// underneath, then runs the same embedded import as F9 -- catalog entry included.
		AgentConfig config = runtime.DefaultSpawnConfig();
		String workspace = TrimBoth(AsString(args["workspace_dir"]));
		if(!workspace.IsEmpty())
			config.workspace_dir = workspace;
		String imported;
		ok = runtime.Import(TrimBoth(AsString(args["name"])), AsString(args["id"]), config, imported, error);
		if(ok)
			response.Add("id", Value(imported));
	}
	else if(command == "rename") {
		ok = runtime.Rename(AsString(args["id"]), TrimBoth(AsString(args["name"])), error);
	}
	else if(command == "delete") {
		ok = runtime.Delete(AsString(args["id"]), error);
	}
	else if(command == "pin") {
		ok = runtime.SetPinned(AsString(args["id"]), sWantBool(args, "pinned", true), error);
	}
	else if(command == "tag") {
		ok = runtime.SetProject(AsString(args["id"]), TrimBoth(AsString(args["tag"])), error);
	}
	else if(command == "set_tty") {
		ok = runtime.SetTty(AsString(args["id"]), TrimBoth(AsString(args["endpoint"])), error);
	}
	else if(command == "question") {
		// Read-only view of the questions this session waits on from its ask_question tool. ok
		// stays true with "pending": false when nothing waits -- absence is the normal state.
		AgentQuestion question;
		if(runtime.GetPendingQuestion(AsString(args["id"]), question)) {
			ValueMap entry;
			entry.Add("request_id", Value(question.request_id));
			ValueArray items;
			for(int i = 0; i < question.AskCount(); i++) {
				ValueMap item;
				item.Add("text", Value(question.Item(i).text));
				item.Add("options", Value(question.Item(i).options)); // one answer per line
				item.Add("answer", Value(question.Item(i).answer));
				item.Add("answered", Value(question.Item(i).answered));
				items.Add(item);
			}
			entry.Add("items", items);
			// The first question also rides as flat fields so pre-batch peers keep working.
			entry.Add("text", Value(question.AskCount() ? question.Item(0).text : String()));
			entry.Add("options", Value(question.AskCount() ? question.Item(0).options : String()));
			entry.Add("created", Value((int)question.created));
			response.Add("pending", true);
			response.Add("question", entry);
		}
		else {
			response.Add("pending", false);
		}
		ok = true;
	}
	else if(command == "answer_question") {
		// One answer fills the batch's first open slot; an "answers" array submits them all.
		if(IsValueArray(args["answers"])) {
			ValueArray list = args["answers"];
			Vector<String> answers;
			for(int i = 0; i < list.GetCount(); i++)
				answers.Add(AsString(list[i]));
			ok = runtime.AnswerQuestions(AsString(args["id"]), answers, error);
		}
		else {
			ok = runtime.AnswerQuestion(AsString(args["id"]), AsString(args["answer"]), error);
		}
	}
	else if(command == "link_workspace") {
		ok = runtime.LinkWorkspace(AsString(args["id"]), TrimBoth(AsString(args["path"])), error);
	}
	else if(command == "move") {
		ok = runtime.Move(AsString(args["id"]), TrimBoth(AsString(args["folder"])), error);
	}
	else if(command == "pause") {
		ok = runtime.Pause(AsString(args["id"]), error);
	}
	else if(command == "resume") {
		ok = runtime.Resume(AsString(args["id"]), sWantBool(args, "approve_pending", false), error);
	}
	else if(command == "view_state") {
		ok = runtime.SetViewState(AsString(args["id"]), AsString(args["key"]),
		                          AsString(args["value"]), error);
	}
	else if(command == "mark_accessed") {
		ok = runtime.MarkAccessed(AsString(args["id"]), error);
	}
	else if(command == "set_model") {
		ok = runtime.SetModel(AsString(args["id"]), TrimBoth(AsString(args["model"])), error);
	}
	else if(command == "set_agent_mode") {
		ok = runtime.SetAgentMode(AsString(args["id"]), TrimBoth(AsString(args["mode"])), error);
	}
	else if(command == "set_approval_mode") {
		ok = runtime.SetApprovalMode(AsString(args["id"]), TrimBoth(AsString(args["mode"])), error);
	}
	else if(command == "set_thinking_effort") {
		Value effort = args["effort"];
		int e = (effort.Is<void>() ? 0 : (int)effort);
		ok = runtime.SetThinkingEffort(AsString(args["id"]), e, error);
	}
	else if(command == "info") {
		AgentSessionInfo info;
		if(runtime.GetInfo(AsString(args["id"]), info)) {
			sAddSessionJson(info, response);
			ok = true;
		}
		else
			error = "unknown session";
	}
	else if(command == "transcript") {
		Conversation conversation;
		if(!runtime.GetConversation(AsString(args["id"]), conversation))
			error = "unknown session";
		else {
			ValueArray messages;
			for(int message_id : conversation.GetPath()) {
				const ConversationMessage& message = conversation.Get(message_id);
				ValueMap entry;
				entry.Add("role", Value(String(message.role)));
				entry.Add("content", Value(message.content));
				if(!message.tool_call_id.IsEmpty())
					entry.Add("tool_call_id", Value(message.tool_call_id));
				messages.Add(entry);
			}
			response.Add("messages", messages);
			response.Add("count", Value(messages.GetCount()));
			// Full-fidelity snapshot for attached clients: the whole Conversation through its
			// Jsonize (reasoning, tool calls, usage, branches, local messages), so the remote
			// backend never has to hand-rebuild fields. messages/count above stay for the D1
			// contract and quick counting.
			response.Add("conversation", StoreAsJsonValue(conversation));
			ok = true;
		}
	}
	else if(command == "subscribe") {
		// The I/O shell turns this into a held connection streaming NDJSON events; the
		// optional "ids" array filters to those sessions (absent or empty = all).
		ok = true;
		response.Add("subscribed", true);
		subscribe = true;
	}
	else if(command == "admin") {
		// The admin control bus (Seppo, 2027-01-02): an operator CLI reaches every seat of
		// this broker through one wire call. "status" answers here and now; every other
		// action relays to all attached frontends as a control line they act on themselves.
		Value action_v = args.Get("action");
		String action = action_v.Is<String>() ? TrimBoth(AsString(action_v)) : String();
		if(action.IsEmpty())
			error = "admin: an action is required";
		else if(action == "status") {
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
			response.Add("pid", Value((int)::getpid()));
#elif defined(PLATFORM_WIN32)
			response.Add("pid", Value((int)::GetCurrentProcessId()));
#else
			response.Add("pid", Value(0));
#endif
			response.Add("broker_path", Value(runtime.GetBrokerPath()));
			response.Add("sessions", Value(runtime.List().GetCount()));
			response.Add("subscribers", Value(runtime.BrokerSubscribers()));
			ok = true;
		}
		else {
			ValueMap relay;
			relay.Add("event", Value(String("control")));
			relay.Add("action", Value(action));
			Value params = args.Get("params");
			relay.Add("params", params.Is<ValueMap>() ? Value(params) : Value(ValueMap()));
			runtime.EmitBrokerControl(relay);
			response.Add("relayed", Value(true));
			response.Add("action", Value(action));
			response.Add("subscribers", Value(runtime.BrokerSubscribers()));
			ok = true;
		}
	}
	else if(command == "server_info") {
		// Identity of the process owning this broker: attach-mode clients print it in the
		// footer ("attached to the session broker of PID n"), ManagerApp's watching view can
		// correlate. Read-only, works on any runtime-hosting process (daemon, TUI, test host).
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
		response.Add("pid", Value((int)::getpid()));
#elif defined(PLATFORM_WIN32)
		response.Add("pid", Value((int)::GetCurrentProcessId()));
#else
		response.Add("pid", Value(0));
#endif
		response.Add("broker_path", Value(runtime.GetBrokerPath()));
		response.Add("sessions", Value(runtime.List().GetCount()));
		ok = true;
	}
	else
		error = "unknown command";
	response.Add("ok", ok);
	if(!error.IsEmpty())
		response.Add("message", error);
	if(release)
		return AGENT_BROKER_COMMAND_RELEASE_LISTENER;
	return subscribe ? AGENT_BROKER_COMMAND_SUBSCRIBE : AGENT_BROKER_COMMAND_REPLIED;
}

void AgentSessionRuntime::HandleBrokerClient(int64_t fd)
{
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
	String request;
	char buffer[2048];
	while(request.GetCount() <= 128 * 1024) {
		ssize_t count = ::recv((int)fd, buffer, sizeof(buffer), 0);
		if(count <= 0)
			return;
		int newline = -1;
		for(int i = 0; i < count; i++)
			if(buffer[i] == '\n') { newline = i; break; }
		request.Cat(buffer, newline >= 0 ? newline : count);
		if(newline >= 0)
			break;
	}
	Value parsed = ParseJSON(request);
	if(!IsValueMap(parsed))
		return;
	ValueMap args(parsed);
	ValueMap response;
	String error;
	AgentBrokerCommandAction action = sEvaluateBrokerCommand(*this, args, response, error);
	if(action == AGENT_BROKER_COMMAND_RELEASE_LISTENER) {
		// A newcomer claims this broker (one SweAgentTui at a time): release the listener and
		// the path at once so it can bind; our own process ends by the signal from its side.
		broker_stop_.store(true);
		int server = broker_fd_.exchange(-1);
		if(server >= 0) {
			::shutdown(server, SHUT_RDWR);
			::close(server);
		}
		::unlink(~broker_path_);
	}
	String output = AsJSON(Value(response)) + "\n";
	const char* data = ~output;
	int remaining = output.GetCount();
	while(remaining > 0) {
		ssize_t sent = ::send((int)fd, data, remaining, MSG_NOSIGNAL);
		if(sent <= 0)
			return;
		data += sent;
		remaining -= sent;
	}
	if(action == AGENT_BROKER_COMMAND_SUBSCRIBE) {
		// Task 9 D1 push channel: hold this connection past the bounded request/response
		// frame and stream state events until the client hangs up or the broker stops. The
		// caller closes the fd when we return.
		Vector<String> only;
		if(IsValueArray(args["ids"])) {
			ValueArray ids = args["ids"];
			for(int i = 0; i < ids.GetCount(); i++)
				only.Add(AsString(ids[i]));
		}
		// Bound event sends too: a subscriber that stops reading must not wedge its handler
		// thread (and with it daemon shutdown) once the socket buffer fills.
		timeval stimeout = { 1, 0 };
		::setsockopt((int)fd, SOL_SOCKET, SO_SNDTIMEO, &stimeout, sizeof(stimeout));
		int token = SubscribeBrokerEvents([fd](const String& line) {
			String out = line + "\n";
			const char* d = ~out;
			int rem = out.GetCount();
			while(rem > 0) {
				ssize_t sent = ::send((int)fd, d, rem, MSG_NOSIGNAL);
				if(sent <= 0)
					return;   // peer gone; the poll below notices and unwinds
				d += sent;
				rem -= sent;
			}
		}, only);
		if(token == 0)
			return;
		char drain[512];
		while(!broker_stop_.load()) {
			fd_set set;
			FD_ZERO(&set);
			FD_SET((int)fd, &set);
			timeval tval = { 0, 200000 };
			int rv = ::select((int)fd + 1, &set, nullptr, nullptr, &tval);
			if(rv < 0)
				break;
			if(rv > 0) {
				// Anything readable that is not EOF is protocol noise on a subscribe
				// connection; drop it rather than desync the stream.
				if(::recv((int)fd, drain, sizeof(drain), MSG_PEEK) == 0)
					break;
				::recv((int)fd, drain, sizeof(drain), 0);
			}
		}
		UnsubscribeBrokerEvents(token);
	}
#elif defined(PLATFORM_WIN32)
	// Same frame protocol as the Linux loop above -- one JSON request line in, one reply line
	// out -- carried by a loopback TCP connection instead of an AF_UNIX socket.
	String request;
	char buffer[2048];
	SOCKET sock = (SOCKET)fd;
	while(request.GetCount() <= 128 * 1024) {
		int count = ::recv(sock, buffer, sizeof(buffer), 0);
		if(count <= 0)
			return;
		int newline = -1;
		for(int i = 0; i < count; i++)
			if(buffer[i] == '\n') { newline = i; break; }
		request.Cat(buffer, newline >= 0 ? newline : count);
		if(newline >= 0)
			break;
	}
	Value parsed = ParseJSON(request);
	if(!IsValueMap(parsed))
		return;
	ValueMap args(parsed);
	ValueMap response;
	String error;
	AgentBrokerCommandAction action = sEvaluateBrokerCommand(*this, args, response, error);
	if(action == AGENT_BROKER_COMMAND_RELEASE_LISTENER) {
		// A newcomer claims this broker: release the listener and the descriptor file at once
		// so it can bind; our own process ends by the TerminateProcess from its side.
		broker_stop_.store(true);
		int64_t server = sWinBrokerListener.exchange(-1);
		if(server >= 0) {
			::shutdown((SOCKET)server, SD_BOTH);
			::closesocket((SOCKET)server);
		}
		FileDelete(broker_path_);
	}
	String output = AsJSON(Value(response)) + "\n";
	const char* data = ~output;
	int remaining = output.GetCount();
	while(remaining > 0) {
		int sent = ::send(sock, data, remaining, 0); // no MSG_NOSIGNAL here: Winsock has no SIGPIPE
		if(sent <= 0)
			return;
		data += sent;
		remaining -= sent;
	}
	if(action == AGENT_BROKER_COMMAND_SUBSCRIBE) {
		// Mirror of the Linux push-channel hold above on loopback TCP: one confirmation line
		// out (already sent), then NDJSON events until hang-up or broker stop. select() with a
		// short timeout keeps the loop responsive to broker_stop_; a readable socket that is not
		// an EOF peer is protocol noise we drop rather than desync the stream.
		Vector<String> only;
		if(IsValueArray(args["ids"])) {
			ValueArray ids = args["ids"];
			for(int i = 0; i < ids.GetCount(); i++)
				only.Add(AsString(ids[i]));
		}
		// Same send bound as the POSIX branch: an unread subscriber must not wedge shutdown.
		DWORD stimeout = 1000;
		::setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, (const char*)&stimeout, sizeof(stimeout));
		int token = SubscribeBrokerEvents([fd](const String& line) {
			String out = line + "\n";
			const char* d = ~out;
			int rem = out.GetCount();
			while(rem > 0) {
				int sent = ::send((SOCKET)fd, d, rem, 0);
				if(sent <= 0)
					return;   // peer gone; the poll below notices and unwinds
				d += sent;
				rem -= sent;
			}
		}, only);
		if(token == 0)
			return;
		char drain[512];
		while(!broker_stop_.load()) {
			fd_set set;
			FD_ZERO(&set);
			FD_SET((SOCKET)fd, &set);
			timeval tval = { 0, 200000 };
			int rv = ::select(0, nullptr, nullptr, &set, &tval);
			if(rv == SOCKET_ERROR)
				break;
			if(rv > 0 && FD_ISSET((SOCKET)fd, &set)) {
				char peeked[1] = { 0 };
				int r = ::recv(sock, peeked, 1, MSG_PEEK);
				if(r == 0)
					break;    // clean disconnect
				::recv(sock, drain, sizeof(drain), 0);
			}
		}
		UnsubscribeBrokerEvents(token);
	}
#else
	(void)fd;
#endif
}

static bool sRequestBrokerOnce(const String& socket_path, const ValueMap& request,
	                           ValueMap& response, String& error)
{
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
	if(socket_path.IsEmpty() || socket_path.GetCount() >= (int)sizeof(sockaddr_un::sun_path)) {
		error = "invalid local broker path";
		return false;
	}
	int fd = sBrokerConnect(socket_path, 750); // a wedged owner's overflowed queue must not park us
	if(fd < 0) {
		error = "agent message broker is not running";
		return false;
	}
	timeval timeout = { 3, 0 };
	::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
	String payload = AsJSON(Value(request)) + "\n";
	const char* data = ~payload;
	int remaining = payload.GetCount();
	while(remaining > 0) {
		ssize_t sent = ::send(fd, data, remaining, MSG_NOSIGNAL);
		if(sent <= 0) {
			::close(fd);
			error = "failed to send request to agent broker";
			return false;
		}
		data += sent;
		remaining -= sent;
	}
	String reply;
	char buffer[2048];
	// Transcript replies carry the whole conversation graph, so their size grows with the
	// session history -- a 128K cap truncated big transcripts into unparseable JSON and
	// GetConversation failed even though the broker answered fine. 64M only guards against
	// a runaway writer; the newline (or EOF) ends every real reply.
	const int max_reply = 64 * 1024 * 1024;
	while(reply.GetCount() <= max_reply) {
		ssize_t count = ::recv(fd, buffer, sizeof(buffer), 0);
		if(count <= 0)
			break;
		int newline = -1;
		for(int i = 0; i < count; i++)
			if(buffer[i] == '\n') { newline = i; break; }
		reply.Cat(buffer, newline >= 0 ? newline : count);
		if(newline >= 0)
			break;
	}
	::close(fd);
	Value parsed = ParseJSON(reply);
	if(!IsValueMap(parsed)) {
		error = "invalid response from agent broker";
		return false;
	}
	response = ValueMap(parsed);
	if(IsNull(response["ok"]) || AsString(response["ok"]) != "true") {
		error = response["message"];
		return false;
	}
	return true;
#elif defined(PLATFORM_WIN32)
	if(socket_path.IsEmpty()) {
		error = "invalid local broker path";
		return false;
	}
	sEnsureWinsockStarted();
	int port = 0;
	int pid = 0;
	if(!sReadBrokerEndpointFile(socket_path, port, pid)) {
		error = "agent message broker is not running";
		return false;
	}
	(void)pid; // the client needs the endpoint only; the owner pid matters to takeover callers
	int64_t fd = sWinBrokerConnectPort(port, 750); // a wedged owner must not park us either
	if(fd < 0) {
		error = "agent message broker is not running";
		return false;
	}
	SOCKET sock = (SOCKET)fd;
	DWORD timeout = 3000;
	::setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, (const char*)&timeout, sizeof(timeout));
	String payload = AsJSON(Value(request)) + "\n";
	const char* data = ~payload;
	int remaining = payload.GetCount();
	while(remaining > 0) {
		int sent = ::send(sock, data, remaining, 0);
		if(sent <= 0) {
			::closesocket(sock);
			error = "failed to send request to agent broker";
			return false;
		}
		data += sent;
		remaining -= sent;
	}
	String reply;
	char buffer[2048];
	// See the POSIX block above: transcript replies scale with session history.
	const int max_reply = 64 * 1024 * 1024;
	while(reply.GetCount() <= max_reply) {
		int count = ::recv(sock, buffer, sizeof(buffer), 0);
		if(count <= 0)
			break;
		int newline = -1;
		for(int i = 0; i < count; i++)
			if(buffer[i] == '\n') { newline = i; break; }
		reply.Cat(buffer, newline >= 0 ? newline : count);
		if(newline >= 0)
			break;
	}
	::closesocket(sock);
	Value parsed = ParseJSON(reply);
	if(!IsValueMap(parsed)) {
		error = "invalid response from agent broker";
		return false;
	}
	response = ValueMap(parsed);
	if(IsNull(response["ok"]) || AsString(response["ok"]) != "true") {
		error = response["message"];
		return false;
	}
	return true;
#else
	(void)socket_path;
	(void)request;
	(void)response;
	error = "local agent messaging is currently supported on Linux and Windows";
	return false;
#endif
}

bool AgentSessionRuntime::RequestBroker(const String& socket_path, const ValueMap& request,
	                                    ValueMap& response, String& error)
{
	response.Clear();
	error.Clear();
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD) || defined(PLATFORM_WIN32)
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
	if(socket_path.IsEmpty() || socket_path.GetCount() >= (int)sizeof(sockaddr_un::sun_path)) {
		error = "invalid local broker path";
		return false;
	}
#endif
	for(int attempt = 0; attempt < 2; attempt++) {
		ValueMap one_response;
		String one_error;
		if(sRequestBrokerOnce(socket_path, request, one_response, one_error)) {
			response = one_response;
			return true;
		}
		if(!one_response.IsEmpty()) {
			response = one_response;
			error = one_error;
			return false;
		}
		error = one_error;
	}
	return false;
#else
	(void)socket_path;
	(void)request;
	error = "local agent messaging is currently supported on Linux and Windows";
	return false;
#endif
}

// Task 9 D2 attach support: the path-resolution rule shared with instances that would bind,
// and a bounded server_info probe. Any transport-level success counts as alive (an older
// daemon answers "unknown command" without a pid -- that still reads as PID 0, so a caller
// spawning its own daemon takes the stale path over through the takeover ladder).
String AgentSessionRuntime::ResolveBrokerPathFor(const String& catalog_path)
{
	return ResolveBrokerSocketPath(catalog_path.IsEmpty() ? ConfigFile("neutral_agent_sessions.json")
	                                                      : catalog_path);
}

int AgentSessionRuntime::ProbeDaemon()
{
	ValueMap request;
	request.Add("command", Value(String("server_info")));
	ValueMap response;
	String error;
	if(!RequestBroker(ResolveBrokerPathFor(String()), request, response, error))
		return 0;
	Value pid = response["pid"];
	if(pid.Is<int>() || pid.Is<double>())
		return (int)pid;
	return 0;
}

bool AgentSessionRuntime::SaveCatalogLocked()
{
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD) || defined(PLATFORM_WIN32)
	// Only the process that owns the broker may persist: a second instance loads nothing and
	// would otherwise save its empty catalog over the owner's file (the Dec-24 thread-list loss).
	if(!broker_ready_)
		return false;
#endif
	AgentSessionCatalog catalog;
	for(const auto& session : sessions_)
		catalog.sessions.Add(session->info);
	catalog.message_events = clone(rate_limiter_.GetEvents());
	catalog.receipts = clone(receipts_);
	catalog.rate_limits = rate_limiter_.GetLimits();
	String parent = GetFileFolder(catalog_path_);
	if(!parent.IsEmpty())
		RealizeDirectory(parent);
	String temp = catalog_path_ + ".tmp";
	if(!SaveFile(temp, StoreAsJson(catalog)))
		return false;
#ifdef PLATFORM_POSIX
	if(!FileMove(temp, catalog_path_)) {
		FileDelete(temp);
		return false;
	}
	return true;
#else
	if(!SaveFile(catalog_path_, StoreAsJson(catalog))) {
		FileDelete(temp);
		return false;
	}
	FileDelete(temp);
	return true;
#endif
}

void AgentSessionRuntime::Notify(const String& id)
{
	if(WhenChanged)
		WhenChanged(id);
	EmitBrokerState(id);
}

// ---- Task 9 D1: broker push subscriptions ----

int AgentSessionRuntime::SubscribeBrokerEvents(std::function<void(const String&)> sink,
                                               const Vector<String>& only)
{
	if(!sink)
		return 0;
	std::shared_ptr<BrokerSink> entry = std::make_shared<BrokerSink>();
	entry->fn = sink;
	entry->only = clone(only); // staged Core Vector is move-only; deep copy for the sink list
	std::lock_guard<std::mutex> lock(broker_sinks_mutex_);
	entry->token = ++broker_sink_seq_;
	broker_sinks_.push_back(entry);
	return (int)entry->token;
}

void AgentSessionRuntime::UnsubscribeBrokerEvents(int token)
{
	if(token <= 0)
		return;
	std::lock_guard<std::mutex> lock(broker_sinks_mutex_);
	for(size_t i = 0; i < broker_sinks_.size(); i++)
		if(broker_sinks_[i]->token == token) {
			broker_sinks_.erase(broker_sinks_.begin() + i);
			return;
		}
}

// Every state change funnels through Notify on an unlocked runtime, so building the event
// payload here may take mutex_ (GetInfo). Each sink's own write mutex serializes emissions
// per subscription: concurrent Notifies never interleave a partial line on one socket, and
// a slow subscriber blocks only its own stream.
void AgentSessionRuntime::EmitBrokerState(const String& id)
{
	std::vector<std::shared_ptr<BrokerSink>> sinks;
	{
		std::lock_guard<std::mutex> lock(broker_sinks_mutex_);
		sinks = broker_sinks_;
	}
	if(sinks.empty())
		return;
	AgentSessionInfo info;
	bool known = GetInfo(id, info);
	if(!known) {
		// A deleted session still deserves a goodbye so attached clients drop it.
		ValueMap gone;
		gone.Add("event", Value(String("session_gone")));
		gone.Add("id", Value(id));
		DispatchSinkLines(AsJSON(Value(gone)), id);
		return;
	}
	ValueMap payload;
	sAddSessionJson(info, payload);
	String line = AsJSON(Value(payload));
	DispatchSinkLines(line, id);
}

// One NDJSON line to every interested subscriber, filtered against their "only" list
// (empty filter = everything). Session-state and stream relays both ride this; each sink
// serializes its own writes so concurrent emitters never interleave a partial line.
void AgentSessionRuntime::DispatchSinkLines(const String& line, const String& session_id)
{
	std::vector<std::shared_ptr<BrokerSink>> sinks;
	{
		std::lock_guard<std::mutex> lock(broker_sinks_mutex_);
		sinks = broker_sinks_;
	}
	for(auto& sink : sinks) {
		if(!sink->only.IsEmpty()) {
			bool matched = false;
			for(int i = 0; i < sink->only.GetCount(); i++)
				if(sink->only[i] == session_id) { matched = true; break; }
			if(!matched)
				continue;
		}
		std::lock_guard<std::mutex> write_lock(sink->write_mutex);
		sink->fn(line);
	}
}

// The control bus fan-out: unlike state and stream relays, a control line belongs to no
// single session, so the per-subscription "only" filters do not apply -- every subscriber
// (each attached seat) receives it. Serialized per sink exactly like DispatchSinkLines.
void AgentSessionRuntime::EmitBrokerControl(const ValueMap& payload)
{
	std::vector<std::shared_ptr<BrokerSink>> sinks;
	{
		std::lock_guard<std::mutex> lock(broker_sinks_mutex_);
		sinks = broker_sinks_;
	}
	String line = AsJSON(Value(payload));
	for(auto& sink : sinks) {
		std::lock_guard<std::mutex> write_lock(sink->write_mutex);
		sink->fn(line);
	}
}

int AgentSessionRuntime::BrokerSubscribers()
{
	std::lock_guard<std::mutex> lock(broker_sinks_mutex_);
	return (int)broker_sinks_.size();
}

// Task 9 D2: generation deltas cross the process boundary too, so an attached TUI keeps its
// live rendering instead of redrawing at turn end. Same worker-thread contract as WhenStream
// itself; no sinks registered (the common embedded case) costs one mutex round and nothing else.
void AgentSessionRuntime::RelayStreamEvent(const AgentSessionStreamEvent& event)
{
	{
		std::lock_guard<std::mutex> lock(broker_sinks_mutex_);
		if(broker_sinks_.empty())
			return;
	}
	ValueMap payload;
	payload.Add("event", Value(String("stream")));
	payload.Add("id", Value(event.session_id));
	payload.Add("turn", Value(event.turn_id));
	payload.Add("sequence", Value((int)event.sequence));
	payload.Add("kind", Value((int)event.kind));
	if(!event.text.IsEmpty())
		payload.Add("text", Value(event.text));
	if(!event.error.IsEmpty())
		payload.Add("error", Value(event.error));
	DispatchSinkLines(AsJSON(Value(payload)), event.session_id);
}

// Task 9 D3: approval raises and resolutions ride the push channel with their full payloads,
// so subscribers (attached UIs, watching views) see waiting calls and outcomes without an RPC
// per state change. Same no-sinks fast path as the stream relay.
void AgentSessionRuntime::RelayApproval(const AgentToolApproval& approval, const char* phase, int decision)
{
	{
		std::lock_guard<std::mutex> lock(broker_sinks_mutex_);
		if(broker_sinks_.empty())
			return;
	}
	ValueMap payload;
	payload.Add("event", Value(String("approval")));
	payload.Add("id", Value(approval.session_id));
	payload.Add("phase", Value(String(phase)));
	payload.Add("request_id", Value(approval.request_id));
	payload.Add("tool", Value(approval.tool));
	payload.Add("summary", Value(approval.summary));
	payload.Add("directory", Value(approval.directory));
	payload.Add("arguments", Value(approval.arguments));
	payload.Add("created", Value((int64)approval.created));
	payload.Add("decision", Value(decision));
	DispatchSinkLines(AsJSON(Value(payload)), approval.session_id);
}

// Task 9 D2 attach mode: hold one subscribe connection to the owning process and pump every
// event line into WhenChanged / WhenStream exactly as if the sessions were local. Reconnects
// with a bounded backoff while the object lives (a daemon restart or takeover is survivable);
// shutdown sets attach_stop_ and joins here.
void AgentSessionRuntime::RunAttachSubscription()
{
#if defined(PLATFORM_LINUX) || defined(PLATFORM_FREEBSD)
	String partial;
	while(!attach_stop_.load()) {
		int fd = sBrokerConnect(broker_path_, 250);
		if(fd < 0) {
			for(int wait = 0; wait < 8 && !attach_stop_.load(); wait++)
				Sleep(250);
			continue;
		}
		timeval timeout = { 1, 0 };
		::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
		String handshake = "{\"command\":\"subscribe\"}\n";
		const char* data = ~handshake;
		int remaining = handshake.GetCount();
		bool sent_all = true;
		while(remaining > 0) {
			ssize_t done = ::send(fd, data, remaining, MSG_NOSIGNAL);
			if(done <= 0) {
				sent_all = false;
				break;
			}
			data += done;
			remaining -= (int)done;
		}
		if(sent_all) {
			char chunk[8192];
			while(!attach_stop_.load()) {
				ssize_t n = ::recv(fd, chunk, sizeof(chunk), 0);
				if(n == 0)
					break;    // clean disconnect: the daemon ended or took the path over
				if(n < 0) {
					if(errno == EINTR)
						continue;
					break;    // timeout (EAGAIN) also lands here when idle -- harmless: loop on
				}
				partial.Cat(chunk, n);
				int nl;
				while((nl = partial.Find("\n")) >= 0) {
					String line = partial.Left(nl);
					partial.Remove(0, nl + 1);
					if(line.IsEmpty())
						continue;
					Value parsed = ParseJSON(line);
					if(!IsValueMap(parsed))
						continue;
					ValueMap m(parsed);
					String event = AsString(m["event"]);
					if(event == "session" || event == "session_gone") {
						String id = AsString(m["id"]);
						if(WhenChanged)
							WhenChanged(id);
					}
					else if(event == "approval" && AsString(m["phase"]) == "raised") {
						// Task 9 D3: a waiting tool call surfaced by the owner -- fire it like a
						// local one so approval UIs (and tests) see it without polling first. The
						// "resolved" phase is for watchers only; the deciding side already knows.
						AgentToolApproval approval;
						approval.session_id = AsString(m["id"]);
						approval.request_id = AsString(m["request_id"]);
						approval.tool = AsString(m["tool"]);
						approval.summary = AsString(m["summary"]);
						approval.directory = AsString(m["directory"]);
						approval.arguments = AsString(m["arguments"]);
						Value created = m["created"];
						if(created.Is<int>() || created.Is<double>())
							approval.created = (int64)(int)created;
						if(WhenToolApproval)
							WhenToolApproval(approval);
					}
					else if(event == "stream") {
						AgentSessionStreamEvent ev;
						ev.session_id = AsString(m["id"]);
						ev.turn_id = AsString(m["turn"]);
						Value seq = m["sequence"];
						if(seq.Is<int>() || seq.Is<double>())
							ev.sequence = (int64)(int)seq;
						Value kind = m["kind"];
						if(kind.Is<int>() || kind.Is<double>())
							ev.kind = (AgentSessionStreamKind)(int)kind;
						ev.text = AsString(m["text"]);
						ev.error = AsString(m["error"]);
						if(WhenStream)
							WhenStream(ev);
					}
				}
			}
		}
		::close(fd);
	}
#else
	// The POSIX transport carries held subscriptions today; other platforms never attach
	// (the constructor refuses before it gets here).
#endif
}

END_UPP_NAMESPACE
