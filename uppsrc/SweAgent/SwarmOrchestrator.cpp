#include "SweAgent.h"
#include "SwarmOrchestrator.h"

// The Plans queue adapter needs the Manager store (PlansTool.cpp pattern: the
// umbrella first, Manager after it -- never inside a package header).
#include <Manager/Manager.h>
#ifdef PLATFORM_LINUX
#include <sys/socket.h>
#include <sys/un.h>
#include <cstring>
#endif

NAMESPACE_UPP

// Staged-Core note: no library Now()/Map/Pair here by design -- manual equivalents
// below (same discipline as ContextBoard.cpp).
static int64 sSwarmEpoch()
{
	return (int64)time(nullptr);
}

#ifdef PLATFORM_LINUX
// Readiness gate for hand-booted backends: a bare AF_UNIX connect answers "a live
// owner holds this socket" without constructing anything. The daemon's stdout is
// block-buffered off a pipe, so its READY line is useless mid-run; and building an
// attach runtime BEFORE the owner answers would fall through to embedded mode and
// bind (or even take over) our own socket. Probe raw first, construct second.
static bool sSocketAnswers(const String& path)
{
	if(path.GetCount() >= sizeof(sockaddr_un::sun_path))
		return false; // would not fit the address struct anyway
	int fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
	if(fd < 0)
		return false;
	struct sockaddr_un addr;
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	strcpy(addr.sun_path, ~path);
	bool ok = ::connect(fd, (struct sockaddr*)&addr, sizeof(addr)) == 0;
	::close(fd);
	return ok;
}
#endif

// ---- shared envelope mechanics ----------------------------------------------------

String IWorkerTransport::BuildEnvelope(const String& from, const SwarmPush& content,
                                       int64 created)
{
	String sb;
	sb.Cat("[swarm-message]\n");
	// Identity lines are stamped HERE and nowhere else: a worker's own output can
	// never produce them, only a transport delivery can. Always present, even when
	// empty, so the shape is canonical and proofs can rely on it.
	sb.Cat("from: ");
	sb.Cat(from);
	sb.Cat("\n");
	sb.Cat("to: ");
	sb.Cat(content.to);
	sb.Cat("\n");
	sb.Cat("tags: ");
	for(int i = 0; i < content.tags.GetCount(); i++) {
		if(i)
			sb.Cat(", ");
		sb.Cat(content.tags[i]);
	}
	sb.Cat("\nprojects: ");
	for(int i = 0; i < content.projects.GetCount(); i++) {
		if(i)
			sb.Cat(", ");
		sb.Cat(content.projects[i]);
	}
	sb.Cat("\ncreated: ");
	sb.Cat(Format("%lld", (long long)created));
	sb.Cat("\n---\n");
	sb.Cat(content.body);
	return sb;
}

bool IWorkerTransport::WaitReady(const String& worker, int timeout_ms)
{
	int64 deadline = sSwarmEpoch() + timeout_ms / 1000 + 1;
	while(sSwarmEpoch() <= deadline) {
		if(WorkerStatus(worker) == "ready")
			return true;
		Sleep(25);
	}
	return WorkerStatus(worker) == "ready";
}

// ---- thread transport ----------------------------------------------------------------

// Workers are unattended: no human sits behind their tool approvals. APPROVED_TOOLS
// keeps every state-changing call on the approval path (so SWEAGENT_BOARD_ENFORCE
// can auto-deny contested writes BEFORE any grant surfaces) and the hook below acts
// as the always-present "user": a clean call is approved once it reaches us, a
// contested one never does because the gate denies it earlier in WaitToolApproval.
ThreadWorkerTransport::ThreadWorkerTransport(String catalog_path, AgentConfig base_config,
                                             Function<LlmProvider*(const AgentSessionInfo&)> provider_factory)
	: identity_("thread-swarm"),
	  base_config_(pick(base_config)),
	  runtime_(catalog_path, pick(provider_factory), AgentSessionToolPolicy::APPROVED_TOOLS)
{
	runtime_.WhenToolApproval = [this](const AgentToolApproval& req) {
		String err;
		runtime_.DecideToolApproval(req.session_id, req.request_id, AgentToolDecision::APPROVE_ONCE, err);
	};
}

bool ThreadWorkerTransport::Spawn(const SwarmWorkerSpec& spec, String& error)
{
	if(spec.name.IsEmpty()) {
		error = "worker name is required";
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(int i = 0; i < worker_names_.GetCount(); i++)
			if(worker_names_[i] == spec.name) {
				error = Format("worker '%s' already exists", ~spec.name);
				return false;
			}
	}
	AgentConfig config = base_config_;
	config.workspace_dir = spec.workspace_dir.IsEmpty() ? config.workspace_dir : spec.workspace_dir;
	if(!spec.model_name.IsEmpty())
		config.model_name = spec.model_name;
	config.project_tag = spec.project_tag;
	String id;
	if(!runtime_.Create(spec.name, config, id, error)) {
		if(error.IsEmpty())
			error = "session create failed";
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		worker_names_.Add(spec.name);
		session_ids_.Add(id);
	}
	// The brief rides as the first stamped push so every worker's history starts
	// with an attributed instruction, identically in both transport modes.
	if(!spec.brief.IsEmpty()) {
		SwarmPush brief;
		brief.to = spec.name;
		brief.tags.Add("brief");
		if(!spec.project_tag.IsEmpty())
			brief.projects.Add(spec.project_tag);
		brief.body = spec.brief;
		String berr;
		if(!Push(brief, berr)) {
			error = "worker started but its brief was not delivered: " + berr;
			return false;
		}
	}
	return true;
}

bool ThreadWorkerTransport::Push(const SwarmPush& content, String& error)
{
	return PushAs(identity_, content, error);
}

bool ThreadWorkerTransport::PushAs(const String& stamped_from, const SwarmPush& content,
                                   String& error)
{
	error.Clear();
	if(content.to.IsEmpty()) {
		error = "push needs a target worker (or \"*\" for broadcast)";
		return false;
	}
	Vector<String> targets;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if(content.to == "*") {
			for(int i = 0; i < session_ids_.GetCount(); i++)
				targets.Add(session_ids_[i]);
		}
		else {
			bool found = false;
			for(int i = 0; i < worker_names_.GetCount(); i++)
				if(worker_names_[i] == content.to) {
					targets.Add(session_ids_[i]);
					found = true;
					break;
				}
			if(!found) {
				error = Format("unknown worker '%s'", ~content.to);
				return false;
			}
		}
	}
	if(targets.IsEmpty()) {
		error = "no workers to deliver to";
		return false;
	}
	SwarmMessage msg;
	msg.from = stamped_from.IsEmpty() ? identity_ : stamped_from; // stamped below the content layer
	msg.to = content.to;
	msg.tags = clone(content.tags);
	msg.projects = clone(content.projects);
	msg.body = content.body;
	msg.created = sSwarmEpoch();
	String envelope = BuildEnvelope(msg.from, content, msg.created);
	for(int i = 0; i < targets.GetCount(); i++) {
		String serr;
		if(!runtime_.Send(targets[i], envelope, serr))
			error.Cat(serr + "; ");
	}
	if(!error.IsEmpty()) {
		error.Left(error.GetCount() - 2); // drop the trailing "; "
		return false;
	}
	WhenDelivered(msg); // fires on the pushing thread (our caller), never a worker's
	return true;
}

String ThreadWorkerTransport::WorkerStatus(const String& worker)
{
	std::lock_guard<std::mutex> lock(mutex_);
	for(int i = 0; i < worker_names_.GetCount(); i++)
		if(worker_names_[i] == worker) {
			AgentSessionInfo info;
			if(!runtime_.GetInfo(session_ids_[i], info))
				return String();
			return info.status;
		}
	return String();
}

void ThreadWorkerTransport::StopAll()
{
	runtime_.Shutdown();
}

// ---- process transport ---------------------------------------------------------------

String ProcessWorkerTransport::FindBrokerHost()
{
	// SweAgentBrokerHost ships beside the launcher symlinks in bin/ while this code
	// may resolve into the per-config build folder: try the exe's folder, then its
	// parent (the two layouts uppbuilder produces), then walk PATH.
	String dir = GetFileFolder(GetExeFilePath());
	if(!dir.IsEmpty()) {
		String candidate = AppendFileName(dir, "SweAgentBrokerHost");
		if(FileExists(candidate))
			return candidate;
		candidate = AppendFileName(AppendFileName(dir, ".."), "SweAgentBrokerHost");
		if(FileExists(candidate))
			return candidate;
	}
	String path = GetEnv("PATH");
	int start = 0;
	while(start <= path.GetCount()) {
		int colon = path.Find(":", start);
		String entry = colon >= 0 ? path.Mid(start, colon - start) : path.Mid(start);
		start = colon >= 0 ? colon + 1 : path.GetCount() + 1;
		if(entry.IsEmpty())
			continue;
		String candidate = AppendFileName(entry, "SweAgentBrokerHost");
		if(FileExists(candidate))
			return candidate;
	}
	return String();
}

ProcessWorkerTransport::ProcessWorkerTransport(String scratch_root, String host_override,
                                               int ready_timeout_secs, bool adopt_existing)
	: identity_("process-swarm"),
	  scratch_root_(scratch_root),
	  host_override_(host_override),
	  ready_timeout_secs_(ready_timeout_secs),
	  adopt_existing_(adopt_existing)
{
}

ProcessWorkerTransport::~ProcessWorkerTransport()
{
	StopAll();
}

bool ProcessWorkerTransport::BootDaemon(Daemon& d, String& error)
{
	error.Clear();
	String root = scratch_root_ + "/workers/" + d.worker;
	d.catalog = AppendFileName(root, "sessions.json");
	RealizeDirectory(root);
	String host = host_override_;
	if(host.IsEmpty())
		host = FindBrokerHost();
	if(host.IsEmpty()) {
		error = "SweAgentBrokerHost binary not found (build it or pass an override)";
		return false;
	}
	d.process = std::make_unique<LocalProcess>();
	String cmdline = "\"" + host + "\" \"" + d.catalog + "\" --daemon";
	if(!d.process->Start(cmdline)) {
		error = "cannot start the backend process for '" + d.worker + "'";
		return false;
	}
#ifndef PLATFORM_LINUX
	d.process->Kill();
	error = "process transport needs the POSIX socket transport (Linux)";
	return false;
#else
	// Readiness = the derived socket answers a raw connect (the daemon's buffered
	// stdout proves nothing mid-run). Only once it answers do we construct the
	// attach facade -- an earlier construction would fall through to embedded mode
	// and bind/take over our own socket path.
	String socket_path = AppendFileName(AppendFileName(root, "agent-runtime"), "sessions.sock");
	int64 deadline = msecs() + ready_timeout_secs_ * 1000;
	while(msecs() <= deadline) {
		if(!d.process->IsRunning()) {
			error = Format("daemon for '%s' died during boot", ~d.worker);
			return false;
		}
		if(sSocketAnswers(socket_path) && AttachAndCreate(d, error))
			return true;
		Sleep(300);
	}
	error = Format("daemon for '%s' did not answer on %s within %d s", ~d.worker,
	               ~socket_path, ready_timeout_secs_);
	return false;
#endif
}

bool ProcessWorkerTransport::AttachAndCreate(Daemon& d, String& error)
{
	error.Clear();
	// One attach facade per daemon: same catalog => same derived socket => the probe
	// answers a live owner. If it does not, say so instead of silently embedding.
	d.client = std::make_unique<AgentSessionRuntime>(d.catalog,
		Function<LlmProvider*(const AgentSessionInfo&)>(),
		AgentSessionToolPolicy::APPROVED_TOOLS, AgentSessionTextStreamPolicy::NON_STREAMING,
		true);
	if(!d.client->IsRemote()) {
		error = Format("no daemon answering for '%s' at %s (%s)", ~d.worker, ~d.catalog,
		               ~d.client->AttachNote());
		d.client.reset();
		return false;
	}
	// Same unattended contract as the lean transport: the daemon relays each waiting
	// call up as an approval event and this hook stands in for the absent human. A
	// contested write never reaches us -- the daemon's enforcement fence denies it
	// before any raise -- so auto-approving here can never override the board.
	AgentSessionRuntime *client = d.client.get();
	client->WhenToolApproval = [client](const AgentToolApproval& req) {
		String err;
		client->DecideToolApproval(req.session_id, req.request_id, AgentToolDecision::APPROVE_ONCE, err);
	};
	AgentConfig config;
	config.workspace_dir = d.workspace;
	config.model_name = d.model;
	String sid;
	if(!d.client->Create(d.worker, config, sid, error)) {
		if(error.IsEmpty())
			error = "spawn on the daemon failed";
		return false;
	}
	d.session_id = sid;
	d.alive = true;
	return true;
}

bool ProcessWorkerTransport::Spawn(const SwarmWorkerSpec& spec, String& error)
{
	if(spec.name.IsEmpty()) {
		error = "worker name is required";
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for(int i = 0; i < daemons_.GetCount(); i++)
			if(daemons_[i]->worker == spec.name) {
				error = Format("worker '%s' already exists", ~spec.name);
				return false;
			}
	}
	Daemon *d = new Daemon(); // owned by daemons_ once linked; deleted here on any failure
	d->worker = spec.name;
	d->workspace = spec.workspace_dir;
	d->model = spec.model_name;
	String root = scratch_root_ + "/workers/" + spec.name;
	String berr;
	if(adopt_existing_) {
		// Harness-booted backend: conventional catalog location, attach only.
		RealizeDirectory(root);
		d->catalog = AppendFileName(root, "sessions.json");
		if(!AttachAndCreate(*d, berr)) {
			error = berr;
			delete d;
			return false;
		}
	}
	else if(!BootDaemon(*d, berr)) {
		error = berr;
		delete d;
		return false;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		daemons_.Add(d);
	}
	if(!spec.brief.IsEmpty()) {
		SwarmPush brief;
		brief.to = spec.name;
		brief.tags.Add("brief");
		if(!spec.project_tag.IsEmpty())
			brief.projects.Add(spec.project_tag);
		brief.body = spec.brief;
		String perr;
		if(!Push(brief, perr)) {
			error = "daemon started but its brief was not delivered: " + perr;
			return false;
		}
	}
	return true;
}

bool ProcessWorkerTransport::Push(const SwarmPush& content, String& error)
{
	return PushAs(identity_, content, error);
}

bool ProcessWorkerTransport::PushAs(const String& stamped_from, const SwarmPush& content,
                                    String& error)
{
	error.Clear();
	if(content.to.IsEmpty()) {
		error = "push needs a target worker (or \"*\" for broadcast)";
		return false;
	}
	SwarmMessage msg;
	msg.from = stamped_from.IsEmpty() ? identity_ : stamped_from; // stamped below the content layer
	msg.to = content.to;
	msg.tags = clone(content.tags);
	msg.projects = clone(content.projects);
	msg.body = content.body;
	msg.created = sSwarmEpoch();
	String envelope = BuildEnvelope(msg.from, content, msg.created);
	std::lock_guard<std::mutex> lock(mutex_);
	int sent = 0;
	for(int i = 0; i < daemons_.GetCount(); i++) {
		Daemon& d = *daemons_[i];
		if(!d.alive || (content.to != "*" && d.worker != content.to))
			continue;
		String serr;
		if(!d.client->Send(d.session_id, envelope, serr))
			error.Cat(Format("%s: %s; ", ~d.worker, ~serr));
		else
			sent++;
	}
	if(sent == 0) {
		if(error.IsEmpty())
			error = Format("unknown worker '%s'", ~content.to);
		return false;
	}
	if(!error.IsEmpty())
		return false;
	WhenDelivered(msg);
	return true;
}

String ProcessWorkerTransport::WorkerStatus(const String& worker)
{
	std::lock_guard<std::mutex> lock(mutex_);
	for(int i = 0; i < daemons_.GetCount(); i++) {
		Daemon& d = *daemons_[i];
		if(d.worker != worker || !d.alive || !d.client)
			continue;
		AgentSessionInfo info;
		if(!d.client->GetInfo(d.session_id, info))
			return String();
		return info.status;
	}
	return String();
}

void ProcessWorkerTransport::StopAll()
{
	std::lock_guard<std::mutex> lock(mutex_);
	for(int i = 0; i < daemons_.GetCount(); i++) {
		Daemon *d = daemons_[i];
		if(!d)
			continue;
		if(d->client)
			d->client->Shutdown(); // detach client side; the daemon drains on its signal
		if(d->process) {
			d->process->Kill();
			d->process->GetExitCode(); // reap; scratch catalogs need no drain-persist
			d->process.reset();
		}
		d->alive = false;
		delete d; // raw ownership (staged Vector rejects unique_ptr elements)
	}
	daemons_.Clear();
}

// ---- O2e swarm mailbox ------------------------------------------------------------------

SwarmMailbox::SwarmMailbox(const String& plans_root)
	: dir_(AppendFileName(plans_root, ".sweagent-swarm"))
{
}

bool SwarmMailbox::Append(SwarmMail& mail, String& error)
{
	error.Clear();
	if(mail.to.IsEmpty() || mail.body.IsEmpty()) {
		error = "swarm mail needs a target ('*' allowed) and a body";
		return false;
	}
	if(mail.sender.IsEmpty()) {
		error = "swarm mail needs a sender recorded from the dispatch context";
		return false;
	}
	if(mail.appended <= 0)
		mail.appended = sSwarmEpoch();
	if(!DirectoryExists(dir_))
		RealizeDirectory(dir_);
	FILE* f = fopen(~(dir_ + "/mail.jsonl"), "ab"); // same append discipline as the board
	if(!f) {
		error = "cannot open the swarm mailbox " + dir_ + "/mail.jsonl";
		return false;
	}
	String payload = AsJSON(StoreAsJsonValue(mail));
	payload.Cat("\n");
	const char* data = ~payload;
	size_t want = payload.GetCount();
	size_t done = fwrite(data, 1, want, f);
	fclose(f);
	if(done != want) {
		error = "the swarm mailbox write was short";
		return false;
	}
	return true;
}

Vector<SwarmMail> SwarmMailbox::ReadAll(String& error) const
{
	error.Clear();
	Vector<SwarmMail> out;
	String text = LoadFile(dir_ + "/mail.jsonl");
	if(text.IsVoid())
		return out; // no journal yet = empty bus, not an error
	int pos = 0;
	while(pos <= text.GetCount()) {
		int nl = text.Find("\n", pos);
		String line = nl >= 0 ? text.Mid(pos, nl - pos) : text.Mid(pos);
		pos = nl >= 0 ? nl + 1 : text.GetCount() + 1;
		if(TrimBoth(line).IsEmpty())
			continue;
		Value parsed = ParseJSON(line);
		if(!IsValueMap(parsed))
			continue; // junk lines skip, like the board's replay
		SwarmMail mail;
		try {
			LoadFromJsonValue(mail, parsed);
		}
		catch(...) {
			continue;
		}
		out.Add(pick(mail));
	}
	return out;
}

int64 SwarmMailbox::ReadCursor(const String& consumer, String& error) const
{
	error.Clear();
	String text = TrimBoth(LoadFile(dir_ + "/cursor-" + consumer));
	if(text.IsVoid() || text.IsEmpty())
		return 0;
	int64 v = ScanInt(text);
	return v < 0 ? 0 : v;
}

bool SwarmMailbox::WriteCursor(const String& consumer, int64 lines, String& error)
{
	error.Clear();
	if(!DirectoryExists(dir_))
		RealizeDirectory(dir_);
	return SaveFile(dir_ + "/cursor-" + consumer, Format("%lld", (long long)lines));
}

Vector<String> SwarmMessageTool::GetAliases() const {
	Vector<String> a;
	a.Add("swarm_mail");
	return a;
}

String SwarmMessageTool::GetDescription() const {
	return "Send an attributed message to another swarm worker (or \"*\" for all) through the shared "
	       "swarm mailbox; the delivering transport stamps its identity below your content, so you cannot "
	       "forge who sent what -- your session's own id is recorded automatically. Parameters: to (string, "
	       "required: the worker's name or '*'), body (string, required), tags (string, optional comma- separated "
	       "routing tags like 'question' or 'fyi'), projects (string, optional comma-separated <org>/<repo> slugs "
	       "the message relates to).";
}

ValueMap SwarmMessageTool::GetParametersSchema() const {
	ValueMap properties;
	ValueMap to_p;
	to_p.Add("type", "string");
	to_p.Add("description", "Target worker name, or '*' for every worker.");
	properties.Add("to", to_p);
	ValueMap body_p;
	body_p.Add("type", "string");
	body_p.Add("description", "The message payload.");
	properties.Add("body", body_p);
	ValueMap tags_p;
	tags_p.Add("type", "string");
	tags_p.Add("description", "Comma-separated routing tags.");
	properties.Add("tags", tags_p);
	ValueMap projects_p;
	projects_p.Add("type", "string");
	projects_p.Add("description", "Comma-separated <org>/<repo> slugs the message relates to.");
	properties.Add("projects", projects_p);
	ValueArray required;
	required.Add("to");
	required.Add("body");
	ValueMap schema;
	schema.Add("type", "object");
	schema.Add("properties", properties);
	schema.Add("required", required);
	return schema;
}

Value SwarmMessageTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	// The sender is ALWAYS the dispatching session's id: no parameter can speak for
	// another identity -- that pinning is what keeps the mailbox honest across processes.
	String sender = TrimBoth(session_ctx.session_id);
	if(sender.IsEmpty())
		return "Error: this session has no id; swarm messages need a dispatched session as sender.";
	String to = TrimBoth(AsString(args["to"]));
	if(to.IsEmpty())
		return "Error: missing required parameter 'to'.";
	String body = AsString(args["body"]);
	if(TrimBoth(body).IsEmpty())
		return "Error: missing required parameter 'body'.";
	String root = SweMemoryStore::PlansRoot();
	if(root.IsEmpty())
		return "Error: no Plans root is configured; the swarm mailbox lives under it.";
	SwarmMailbox mailbox(root);
	SwarmMail mail;
	mail.to = to;
	mail.body = body;
	mail.sender = sender;
	{
		String list = AsString(args["tags"]);
		int pos = 0;
		while(pos <= list.GetCount()) {
			int comma = list.Find(",", pos);
			String piece = comma >= 0 ? list.Mid(pos, comma - pos) : list.Mid(pos);
			pos = comma >= 0 ? comma + 1 : list.GetCount() + 1;
			piece = TrimBoth(piece);
			if(!piece.IsEmpty())
				mail.tags.Add(piece);
		}
		list = AsString(args["projects"]);
		pos = 0;
		while(pos <= list.GetCount()) {
			int comma = list.Find(",", pos);
			String piece = comma >= 0 ? list.Mid(pos, comma - pos) : list.Mid(pos);
			pos = comma >= 0 ? comma + 1 : list.GetCount() + 1;
			piece = TrimBoth(piece);
			if(!piece.IsEmpty())
				mail.projects.Add(piece);
		}
	}
	String error;
	if(!mailbox.Append(mail, error))
		return "Error: " + error + ".";
	return Format("Queued for '%s' (sent as %s); the delivering transport stamps identity at injection.",
	              to, sender);
}

// ---- orchestrator ----------------------------------------------------------------------

namespace {

// Insertion selection by (urgency, seq): queues are small, and the staged Core
// keeps generic sort helpers away. Applied to EVERY work list -- plans-fed or
// inline -- so assignment order never depends on the feed's arrival order.
void SortItemsByPriority(Vector<SwarmWorkItem>& items)
{
	for(int i = 1; i < items.GetCount(); i++) {
		SwarmWorkItem key = pick(items[i]);
		int j = i - 1;
		while(j >= 0 && (items[j].urgency > key.urgency ||
		                (items[j].urgency == key.urgency && items[j].seq > key.seq))) {
			items[j + 1] = pick(items[j]);
			j--;
		}
		items[j + 1] = pick(key);
	}
}

// Reads one project's task queue straight from the Manager store (same resolution
// as the plans tools: SweMemoryStore::PlansRoot + org bindings). Tasks already
// done/cancelled stay out; everything else is a candidate, highest urgency first.
Vector<SwarmWorkItem> PlansQueueItems(const String& slug, String& error)
{
	error.Clear();
	static ManagerStore store;
	static String loaded_for;
	String root = SweMemoryStore::PlansRoot();
	if(root.IsEmpty()) {
		error = "no Plans root is configured (mgr config set root ...)";
		return Vector<SwarmWorkItem>();
	}
	if(loaded_for != root) {
		store.SetRootDir(root);
		store.ApplyConfigBindings();
		loaded_for = root;
	}
	if(slug.IsEmpty() || !store.FindProject(slug)) {
		error = Format("project '%s' not found under %s", ~slug, ~root);
		return Vector<SwarmWorkItem>();
	}
	Vector<SwarmWorkItem> items;
	Vector<const Phase*> phases = store.PhasesFor(slug);
	for(int pi = 0; pi < phases.GetCount(); pi++) {
		Vector<const Task*> tasks = store.TasksForPhase(slug, phases[pi]->seq);
		for(int ti = 0; ti < tasks.GetCount(); ti++) {
			const Task& t = *tasks[ti];
			if(t.status == "done" || t.status == "cancelled")
				continue;
			SwarmWorkItem item;
			item.seq = t.seq;
			item.title = t.title;
			item.status = t.status.IsEmpty() ? "open" : t.status;
			item.urgency = t.urgency == 0 ? 3 : t.urgency;
			item.description = t.description;
			item.instructions = t.instructions;
			items.Add(item);
		}
	}
	SortItemsByPriority(items);
	return items;
}

String AssignmentBody(const String& goal, const SwarmWorkItem& item)
{
	String sb;
	sb.Cat(Format("ASSIGNMENT task #%d (urgency u%d): %s\n\n", item.seq, item.urgency,
	              ~item.title));
	if(!goal.IsEmpty()) {
		sb.Cat("Swarm goal: ");
		sb.Cat(goal);
		sb.Cat("\n\n");
	}
	if(!item.description.IsEmpty()) {
		sb.Cat("Description:\n");
		sb.Cat(item.description);
		sb.Cat("\n\n");
	}
	if(!item.instructions.IsEmpty()) {
		sb.Cat("Instructions:\n");
		sb.Cat(item.instructions);
		sb.Cat("\n\n");
	}
	sb.Cat("When done, record the result. If this item came from the project queue, claim it\n"
	       "with plans_task_set (status \"in-progress\") first. Before writing anywhere, check\n"
	       "the context board for open claims on your areas (board handoff notes apply).");
	return sb;
}

// O2a mailbox record: one supervisor/nudge message in flight. Transient delivery
// failures keep it queued (retried every tick within the wall budget); "unknown
// worker" is permanent -- the roster cannot change under a running orchestrator.
struct QueuedMail : Moveable<QueuedMail> {
	String to;
	SwarmPush content;
	int attempts = 0;
	int64 queued_at = 0;
	bool delivered = false;
	bool permanent = false; // fatal reason recorded; stop retrying
	bool queued = false;    // spent time in the mailbox (drives pushes_queued)
	String reason;          // last failure text
};

// O2c item->area mapping v1 (design doc, deliberate-reuse section): an explicit
// "areas:" marker anywhere in the task text wins; else path-like tokens in the
// description/instructions (must contain '/', carry a short file-extension tail,
// and never look like URLs); else NO areas -- an area-less item is always
// assignable. Symbol-level inference stays out of scope.
namespace {

int sNextSep(const String& s, const Vector<String>& seps, int from) {
	int best = -1;
	for(int k = 0; k < seps.GetCount(); k++) {
		int p = s.Find(seps[k], from);
		if(p >= 0 && (best < 0 || p < best))
			best = p;
	}
	return best;
}

}

Vector<String> ItemAreas(const SwarmWorkItem& item) {
	Vector<String> areas;
	auto add_area = [&](const String& raw) {
		String a = TrimBoth(raw);
		a.Replace("\\", "/");
		while(a.GetCount() > 2 && a.Left(2) == "./")
			a = a.Mid(2); // Mid returns fresh; the discard-as-statement trap is real here
		if(a.IsEmpty() || a == ".")
			return;
		if(areas.GetCount() < 8)
			areas.Add(a);
	};
	Vector<String> comma_sep;
	comma_sep.Add(",");
	comma_sep.Add(";");
	Vector<String> word_sep;
	word_sep.Add(" ");
	word_sep.Add("\t");
	word_sep.Add(",");
	word_sep.Add(";");
	auto scan_text = [&](const String& text, bool marker_first) {
		int pos = 0;
		while(pos <= text.GetCount()) {
			int nl = text.Find("\n", pos);
			String line = nl >= 0 ? text.Mid(pos, nl - pos) : text.Mid(pos);
			pos = nl >= 0 ? nl + 1 : text.GetCount() + 1;
			int marker = ToLower(line).Find("areas:");
			if(marker >= 0) {
				String rest = line.Mid(marker + 6);
				int start = 0;
				for(;;) {
					int sep = sNextSep(rest, comma_sep, start);
					String piece = sep >= 0 ? rest.Mid(start, sep - start) : rest.Mid(start);
					add_area(piece);
					if(sep < 0)
						break;
					start = sep + 1;
				}
				if(marker_first && !areas.IsEmpty())
					return true; // the explicit marker wins over token scanning
				continue;
			}
			// Token scan: whitespace/comma separated path-like words.
			int start = 0;
			for(;;) {
				int sep = sNextSep(line, word_sep, start);
				String tok = sep >= 0 ? line.Mid(start, sep - start) : line.Mid(start);
				if(tok.Find("/") >= 0 && tok.Find("http") != 0) {
					int dot = tok.ReverseFind(".");
					int tail = dot >= 0 ? tok.GetCount() - dot - 1 : 0;
					if(dot >= 0 && dot >= tok.Find("/") && tail >= 1 && tail <= 5)
						add_area(tok);
				}
				if(sep < 0)
					break;
				start = sep + 1;
			}
		}
		return false;
	};
	scan_text(item.instructions, true);
	if(areas.IsEmpty())
		scan_text(item.description + " " + item.title, false);
	return areas;
}

}

SwarmResult SwarmOrchestrator::Run(const SwarmConfig& config, Function<bool()> cancel_requested)
{
	SwarmResult result;
	int64 t0 = msecs();
	String error;

	// Transport choice: ONE parameter (Seppo Q1). Scratch roots keep runs hermetic;
	// process-mode trees are left on disk for forensics, thread scratch is cleaned.
	String scratch = AppendFileName(GetTempPath(),
		Format("sweagent_swarm_%lld", (long long)sSwarmEpoch()));
	IWorkerTransport *transport = nullptr;
	std::unique_ptr<IWorkerTransport> owned;
	if(config.transport == "process") {
		String root = config.process_root.IsEmpty() ? scratch : config.process_root;
		auto t = std::make_unique<ProcessWorkerTransport>(root, String(), 30,
		                                                  config.adopt_daemons);
		transport = t.get();
		owned = pick(t);
	}
	else {
		if(config.transport != "thread" && !config.transport.IsEmpty()) {
			result.status = "error";
			result.note = "unknown transport '" + config.transport + "' (thread|process)";
			return result;
		}
		RealizeDirectory(scratch);
		AgentConfig base;
		base.workspace_dir = config.workspace_dir;
		base.max_steps = config.budget.steps_per_worker;
		base.cost_limit = config.budget.cost_limit;
		String settings_error;
		AuthStore::LoadSettings(base, settings_error); // live defaults when available; tests inject providers anyway
		auto t = std::make_unique<ThreadWorkerTransport>(AppendFileName(scratch, "sessions.json"),
		                                                 pick(base), provider_factory);
		transport = t.get();
		owned = pick(t);
	}

	int delivered_count = 0;
	transport->WhenDelivered = [&](const SwarmMessage&) { delivered_count++; };
	if(WhenStatus)
		WhenStatus(Format("transport=%s identity=%s", ~transport->ModeName(),
		                  ~transport->Identity()));

	// Spawn phase honors the hard cap: beyond budget.max_workers, extra specs are
	// refused loudly rather than quietly dropped.
	int spawned = 0;
	for(int i = 0; i < config.workers.GetCount(); i++) {
		const SwarmWorkerSpec& spec = config.workers[i];
		if(spawned >= config.budget.max_workers) {
			SwarmAssignment refused;
			refused.refusal = true;
			refused.title = "worker '" + spec.name + "' refused (cap " +
			               Format("%d", config.budget.max_workers) + ")";
			refused.worker = spec.name;
			refused.reason = "worker cap reached";
			result.assignments.Add(pick(refused));
			if(WhenAssigned)
				WhenAssigned(result.assignments[result.assignments.GetCount() - 1]);
			continue;
		}
		String werr;
		if(!transport->Spawn(spec, werr)) {
			result.status = "error";
			result.note = "spawn failed for '" + spec.name + "': " + werr;
			result.wall_ms = msecs() - t0;
			transport->StopAll();
			if(config.transport != "process")
				DeleteFolderDeep(scratch);
			return result;
		}
		spawned++;
	}

	// O2a mailbox: supervisor/nudge messages ride retrying mailboxes from here on.
	// Seeded AFTER spawning so target validation sees the real roster; every message
	// gets one direct attempt, queues on transient failure, and is swept into
	// result.undeliverable at the end -- a mailbox message is never silently dropped.
	Vector<QueuedMail> mail;
	int pushes_queued = 0;
	for(int i = 0; i < config.mail_pushes.GetCount(); i++) {
		QueuedMail qm;
		qm.to = config.mail_pushes[i].to;
		// Field-wise copy: SwarmPush's Vector members make elementwise copy illegal.
		qm.content.to = config.mail_pushes[i].to;
		qm.content.tags = clone(config.mail_pushes[i].tags);
		qm.content.projects = clone(config.mail_pushes[i].projects);
		qm.content.body = config.mail_pushes[i].body;
		qm.queued_at = sSwarmEpoch();
		String perr;
		if(transport->Push(qm.content, perr))
			qm.delivered = true; // straight through; no mailbox residue to sweep
		else {
			qm.attempts = 1;
			qm.queued = true;
			qm.reason = perr;
			if(perr.Find("unknown worker") >= 0)
				qm.permanent = true; // the roster cannot grow under a running orchestrator
		}
		mail.Add(pick(qm));
	}
	auto flush_mail = [&]() {
		for(int i = 0; i < mail.GetCount(); i++) {
			QueuedMail& qm = mail[i];
			if(qm.delivered || qm.permanent)
				continue;
			String perr;
			if(transport->Push(qm.content, perr)) {
				qm.delivered = true;
				if(qm.queued)
					pushes_queued++; // needed the mailbox before it landed
			}
			else {
				qm.attempts++;
				qm.reason = perr;
			}
		}
	};
	auto sweep_mail = [&](const String& leftover_reason) {
		for(int i = 0; i < mail.GetCount(); i++) {
			const QueuedMail& qm = mail[i];
			if(qm.delivered)
				continue;
			SwarmUndeliverable bad;
			bad.to = qm.to;
			bad.tags = clone(qm.content.tags);
			bad.body = qm.content.body;
			bad.reason = qm.permanent ? qm.reason : leftover_reason;
			bad.attempts = qm.attempts;
			bad.queued_at = qm.queued_at;
			result.undeliverable.Add(pick(bad));
			if(WhenUndeliverable)
				WhenUndeliverable(result.undeliverable[result.undeliverable.GetCount() - 1]);
		}
		mail.Clear();
	};
	// Bounded retry: keeps flushing while ANY message is still queued and the wall
	// budget lasts. Permanent failures do not hold the drain open.
	auto drain_mail = [&]() {
		int64 ceil_ms = (int64)config.budget.max_run_seconds * 1000;
		while(msecs() - t0 <= ceil_ms) {
			bool pending = false;
			for(int i = 0; i < mail.GetCount(); i++)
				if(!mail[i].delivered && !mail[i].permanent)
					pending = true;
			if(!pending)
				return;
			flush_mail();
			Sleep(50);
		}
	};

	// Work list: inline feed wins (hermetic demos/tests), else the Plans queue.
	// Field-wise copy: the Moveable guest gate deletes Vector's elementwise copy.
	Vector<SwarmWorkItem> items;
	for(int i = 0; i < config.inline_items.GetCount(); i++) {
		const SwarmWorkItem& src = config.inline_items[i];
		SwarmWorkItem item;
		item.seq = src.seq;
		item.title = src.title;
		item.status = src.status;
		item.urgency = src.urgency;
		item.description = src.description;
		item.instructions = src.instructions;
		items.Add(pick(item));
	}
	if(items.IsEmpty() && !config.plans_project.IsEmpty()) {
		items = PlansQueueItems(config.plans_project, error);
		if(!error.IsEmpty()) {
			result.status = "error";
			result.note = error;
			sweep_mail("run aborted before delivery (queue error)");
			result.pushes_sent = delivered_count;
			result.pushes_queued = pushes_queued;
			result.wall_ms = msecs() - t0;
			transport->StopAll();
			if(config.transport != "process")
				DeleteFolderDeep(scratch);
			return result;
		}
	}
	SortItemsByPriority(items); // inline feeds arrive in arbitrary order too
	if(items.IsEmpty()) {
		result.success = true;
		result.status = "completed";
		result.note = "no work items to assign";
		drain_mail(); // a nudge-only run still delivers its mailbox messages, retried
		sweep_mail("still queued when the run ended with no work items");
		result.pushes_sent = delivered_count;
		result.pushes_queued = pushes_queued;
		result.wall_ms = msecs() - t0;
		transport->StopAll();
		if(config.transport != "process")
			DeleteFolderDeep(scratch);
		return result;
	}

	// Assignment loop: highest-urgency-first over UNCONTESTED items only (O2c): every
	// candidate's areas get a read-only Consult ("write" view, appends nothing) against
	// the shared board; a YIELD defers the item to a later tick -- uncontested items
	// flow past it meanwhile, and the consult/deferral counters are the tripwire
	// telemetry Seppo gated the shared checkout on (Q3). Completion tracking itself
	// stays worker-driven (plans_task_set + board_release in hand); O1 counted DELIVERIES.
	std::unique_ptr<ContextBoard> owned_board;
	String board_root = SweMemoryStore::PlansRoot();
	if(!board_root.IsEmpty())
		owned_board.reset(new ContextBoard(board_root)); // RAII: every return path frees it
	// O2e mailbox consumption: entries appended by any session's swarm_message tool
	// are injected into their targets here, with the transport stamping the RECORDED
	// sender below the content layer (PushAs). The per-owner cursor makes restarts
	// non-redelivering; undeliverable targets surface exactly like mailbox_pushes'.
	std::unique_ptr<SwarmMailbox> owned_mailbox;
	int64 mail_cursor = 0;
	if(config.swarm_mailbox && !board_root.IsEmpty()) {
		owned_mailbox.reset(new SwarmMailbox(board_root));
		String cerr;
		mail_cursor = owned_mailbox->ReadCursor("orchestrator", cerr);
	}
	bool cancelled = false;
	bool budget_hit = false;
	int assigned = 0;
	int nudges_sent = 0;
	int64 last_nudge_ms = t0;
	Vector<int> taken; // item indexes already assigned this run
	while(assigned < items.GetCount()) {
		if(cancel_requested && cancel_requested()) {
			cancelled = true;
			break;
		}
		if(msecs() - t0 > (int64)config.budget.max_run_seconds * 1000) {
			budget_hit = true;
			break;
		}
		flush_mail(); // mailbox rides along every tick, assignments included
		// O2e: relay fresh swarm-mail entries into their targets (sender identity
		// rides in the stamped slot; created is this delivery's clock).
		if(owned_mailbox) {
			String merr;
			Vector<SwarmMail> mails = owned_mailbox->ReadAll(merr);
			for(int i = (int)mail_cursor; i < mails.GetCount(); i++) {
				const SwarmMail& src = mails[i];
				SwarmPush relay;
				relay.to = src.to;
				relay.tags = clone(src.tags);
				relay.projects = clone(src.projects);
				relay.body = src.body;
				String perr;
				bool ok = transport->PushAs(src.sender, relay, perr);
				if(ok) {
					result.mails_delivered++;
					mail_cursor = i + 1;
				}
				else if(perr.Find("unknown worker") >= 0) {
					SwarmUndeliverable bad;
					bad.to = src.to;
					bad.tags = clone(src.tags);
					bad.body = src.body;
					bad.reason = perr;
					bad.attempts = 1;
					bad.queued_at = src.appended;
					result.undeliverable.Add(pick(bad));
					if(WhenUndeliverable)
						WhenUndeliverable(result.undeliverable[result.undeliverable.GetCount() - 1]);
					mail_cursor = i + 1; // dead target: recorded, never retried forever
				}
				else
					break; // transient failure: this entry retries next tick
			}
			if(mail_cursor > 0) {
				String werr;
				owned_mailbox->WriteCursor("orchestrator", mail_cursor, werr);
			}
		}
		// O2d: the supervisor pushes too -- periodic nudges ride the same mailboxes,
		// so a nudge that cannot land surfaces as undeliverable like any other message.
		if(config.nudge_every_secs > 0 &&
		   msecs() - last_nudge_ms >= (int64)config.nudge_every_secs * 1000) {
			last_nudge_ms = msecs();
			for(int wi = 0; wi < spawned && wi < config.workers.GetCount(); wi++) {
				QueuedMail qm;
				qm.to = config.workers[wi].name;
				qm.content.to = qm.to;
				qm.content.tags.Add("nudge");
				qm.content.body = "Supervisor nudge: continue your assigned work; consult the "
				                  "context board before writes; record progress with plans_task_set.";
				qm.queued_at = sSwarmEpoch();
				qm.queued = true;
				nudges_sent++;
				mail.Add(pick(qm));
			}
			flush_mail(); // deliver now rather than a tick later
		}
		// Pick the highest-priority undelivered item the board does not contest.
		int item_idx = -1;
		for(int i = 0; i < items.GetCount(); i++) {
			bool got = false;
			for(int t = 0; t < taken.GetCount(); t++)
				if(taken[t] == i) {
					got = true;
					break;
				}
			if(got)
				continue;
			if(owned_board) {
				String berr;
				Vector<String> areas = ItemAreas(items[i]);
				bool contested = false;
				for(int a = 0; a < areas.GetCount(); a++) {
					ContextBoard::Verdict v =
						owned_board->Consult("orchestrator", areas[a], "write", berr);
					result.board_consults++;
					if(v.kind == ContextBoard::VerdictKind::YIELD) {
						contested = true;
						break;
					}
				}
				if(contested) {
					result.board_deferrals++;
					continue; // retry this item on a later tick
				}
			}
			item_idx = i;
			break;
		}
		if(item_idx < 0) {
			Sleep(200); // everything left is contended; poll cheaply, never storm
			continue;
		}
		String ready_worker;
		for(int wi = 0; wi < config.workers.GetCount(); wi++) {
			String status = transport->WorkerStatus(config.workers[wi].name);
			if(status == "ready") {
				ready_worker = config.workers[wi].name;
				break;
			}
		}
		if(ready_worker.IsEmpty()) {
			Sleep(50);
			continue;
		}
		SwarmPush push;
		push.to = ready_worker;
		push.tags.Add("assignment");
		if(!config.plans_project.IsEmpty())
			push.projects.Add(config.plans_project);
		push.body = AssignmentBody(config.goal, items[item_idx]);
		SwarmAssignment outcome;
		outcome.seq = items[item_idx].seq;
		outcome.title = items[item_idx].title;
		outcome.worker = ready_worker;
		String perr;
		outcome.delivered = transport->Push(push, perr);
		if(!outcome.delivered)
			outcome.reason = perr;
		taken.Add(item_idx);
		assigned++;
		result.assignments.Add(pick(outcome));
		if(WhenAssigned)
			WhenAssigned(result.assignments[result.assignments.GetCount() - 1]);
	}

	// O2a: retry queued mailbox messages within the remaining budget (a cancelled run
	// does NOT wait -- its leftovers are swept with the cancellation reason), then
	// surface every message that never landed. Never silently dropped.
	if(!cancelled && !budget_hit)
		drain_mail();
	sweep_mail(cancelled ? String("run cancelled before delivery")
	                     : String("wall ceiling reached before delivery"));

	transport->StopAll();
	if(cancelled) {
		result.status = "cancelled";
		result.note = Format("%d/%d items delivered before cancellation", assigned,
		                     items.GetCount());
	}
	else if(budget_hit) {
		result.status = "budget-exhausted";
		result.note = Format("wall ceiling %d s hit with %d/%d items delivered",
		                     config.budget.max_run_seconds, assigned, items.GetCount());
	}
	else {
		result.success = true;
		result.status = "completed";
		int refused = 0;
		int delivered_assignments = 0;
		for(int i = 0; i < result.assignments.GetCount(); i++) {
			const SwarmAssignment& a = result.assignments[i];
			if(a.refusal)
				refused++;
			else if(a.delivered)
				delivered_assignments++;
		}
		result.note = Format("%d/%d items delivered to %d spawned workers (%d refusals)",
		                     delivered_assignments, items.GetCount(), spawned, refused);
	}
	result.pushes_sent = delivered_count;
	result.pushes_queued = pushes_queued;
	if(pushes_queued > 0 || !result.undeliverable.IsEmpty())
		result.note.Cat(Format(" [mailbox: %d retried, %d undeliverable]", pushes_queued,
		                       result.undeliverable.GetCount()));
	if(owned_board)
		result.note.Cat(Format(" [board: %d consults, %d deferrals]", result.board_consults,
		                       result.board_deferrals));
	else
		result.note.Cat(" [board: gating off -- no Plans root configured]");
	if(nudges_sent > 0)
		result.note.Cat(Format(" [nudges: %d]", nudges_sent));
	if(result.mails_delivered > 0 || owned_mailbox)
		result.note.Cat(Format(" [swarm-mail: %d delivered]", result.mails_delivered));
	result.wall_ms = msecs() - t0;
	result.note.Cat(" [scratch: ");
	result.note.Cat(scratch);
	result.note.Cat("]");
	if(config.transport != "process")
		DeleteFolderDeep(scratch);
	return result;
}

END_UPP_NAMESPACE