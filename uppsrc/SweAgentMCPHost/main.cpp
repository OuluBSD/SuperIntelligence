// SweAgentMCPHost — U5 transport A (accepted 2026-12-29, Seppo): an MCP server that lets
// non-SweAgentTui frontends reach the swarm's coordination state through ONE honest door.
//
// Every memory operation delegates to the BazaarCore Manager package's single guarded
// path (MemorySet / MemoryGet / MemorySearch); mailbox operations are one-shot NDJSON
// requests to a lane broker socket via AgentSessionRuntime::RequestBroker -- the same
// door SweAgentSend uses. No business logic is duplicated here by design (red line,
// Seppo 2026-12-29).
//
// Requirements covered (channels/u5-interface-requirements.md):
//   R1 tools/list + host.info give a truthful cold inventory; no briefing needed.
//   R2 writes go through Manager's guard; author is stamped ("SweAgentMCP" default).
//      Identity binding is NOT implemented yet -- a client-supplied "author" argument
//      is recorded but unverifiable until uid/session-keyed stamps land.
//   R3 every response carries its store root; empty results are flagged honestly.
//   R4 v1 = mailbox send + session list via the broker (there is no inbox-read verb on
//      the broker today; received messages ride the recipient's transcript).
//   R5 failures return stable codes (GUARD_WAIT / GUARD_PENALTY / QUESTIONS_REQUIRED /
//      SCOPE_NOT_FOUND / BROKER_ERROR / ...); questionnaires relay as data with retry
//      instructions instead of blocking anything.
//   R8 --read-only refuses every mutating tool and says so in discovery.
//
// Security posture: binds 127.0.0.1 by default (the McpServerCore historic default was
// INADDR_ANY, which for an unauthenticated JSON-RPC surface is an open relay). Pass
// --bind 0.0.0.0 only with a firewall policy in place; --bind <ip> pins another address.

#include <Core/Core.h>
#include <MCP/MCP.h>
#include <Manager/Manager.h>
#include <SweAgent/SweAgent.h>

#ifdef PLATFORM_POSIX
	#include <sys/stat.h>
#endif

using namespace Upp;

static const char *U5_DOOR_TAG = "SweAgentMCP";

// ---------------------------------------------------------------- LAN auth (R9/R11)
// Token file: one "<token> <identity>" pair per line; # comments and blank lines skipped.
// v1 stores plaintext with mandatory 0600 ownership/permission enforcement -- hashed-at-rest
// awaits a digest primitive decision (flagged in docs/u5-mcp-host.md and the RATIFIED profile).
// An authenticated caller's server-assigned identity ("lane:<identity>", Seppo Q3 format) rides
// into author stamps; client-declared authors are ignored under token mode (forgery blocked).

static thread_local String g_u5_identity; // empty = unauthenticated/local door

struct U5TokenStore {
	bool     active = false;   // token mode engaged at all?
	ValueMap by_token;         // token -> lane identity name (stored as Value strings)
};

static bool FileIsOwnerOnly(const String& path) {
#ifdef PLATFORM_POSIX
	struct stat st;
	if(stat(path, &st) != 0)
		return false;
	return (st.st_mode & 0777) == 0600;
#else
	return true; // non-POSIX dev hosts: permission check is POSIX-only for now
#endif
}

static void AuditEvent(const String& kind, const ValueMap& extra) {
	String dir = AppendFileName(GetHomeDirectory(), "swarmjam/logs");
	RealizeDirectory(dir);
	ValueMap ev;
	ev.Add("ts", MemoryNowEpoch());
	ev.Add("kind", kind);
	ev.Add("door", U5_DOOR_TAG);
	for(int i = 0; i < extra.GetCount(); i++)
		ev.Add(extra.GetKey(i), extra.GetValue(i));
	FileAppend f(AppendFileName(dir, "u5-audit.jsonl"));
	f << AsJSON(ev) << "\n";
	f.Close();
}

// ---------------------------------------------------------------- small helpers

static String ExpandUserPath(const String& path) {
	if(path == "~")
		return GetHomeDirectory();
	if(path.StartsWith("~/"))
		return AppendFileName(GetHomeDirectory(), path.Mid(2));
	return path;
}

static bool ParseQuad(const String& ip, Vector<byte>& out) {
	out.Clear();
	int start = 0;
	for(int part = 0; part < 4; part++) {
		int end = (part == 3) ? ip.GetLength() : ip.Find('.', start);
		if(end < 0)
			return false;
		String num = ip.Mid(start, end - start);
		start = end + 1;
		if(num.IsEmpty() || num.GetLength() > 3)
			return false;
		for(int k = 0; k < num.GetLength(); k++)
			if(!IsDigit(num[k]))
				return false;
		int v = 0;
		for(int k = 0; k < num.GetLength(); k++)
			v = v * 10 + (num[k] - '0');
		if(v > 255)
			return false;
		out.Add((byte)v);
	}
	return true;
}

// Tool-level structured payload builders (R5): every failure is a parseable object
// with a stable code, never bare prose and never a silent hang.
static ValueMap FailPayload(const String& code, const String& message) {
	ValueMap m;
	m.Add("ok", false);
	m.Add("code", code);
	m.Add("message", message);
	return m;
}

static String ArgString(const ValueMap& args, const char* key) {
	return AsString(args.Get(key, Value()));
}

static bool HasArgString(const ValueMap& args, const char* key) {
	return !AsString(args.Get(key, Value())).IsEmpty();
}

static Vector<String> ArgStrings(const ValueMap& args, const char* key) {
	Vector<String> v;
	Value val = args.Get(key, Value());
	if(IsNull(val))
		return v;
	if(!IsValueArray(val))
		return v;
	ValueArray a = val;
	for(int i = 0; i < a.GetCount(); i++)
		v.Add(AsString(a[i]));
	return v;
}

// Schema-construction sugar for tools/list.
static ValueMap StrSchema(const char* desc) {
	ValueMap v;
	v.Add("type", "string");
	v.Add("description", desc);
	return v;
}

static ValueMap ArrSchema(const char* desc) {
	ValueMap items;
	items.Add("type", "string");
	ValueMap v;
	v.Add("type", "array");
	v.Add("items", items);
	v.Add("description", desc);
	return v;
}

static ValueMap ObjSchema(ValueMap props, const Vector<String>& required) {
	ValueMap v;
	v.Add("type", "object");
	v.Add("properties", props);
	if(required.GetCount()) {
		ValueArray r;
		for(const String& k : required)
			r.Add(k);
		v.Add("required", r);
	}
	return v;
}

// ---------------------------------------------------------------- the host

class U5McpHost : public McpServerCore {
public:
	U5McpHost(ManagerStore& store, bool read_only, U5TokenStore tokens)
		: store(store), read_only(read_only), tokens(tokens) {}

	virtual String Handle(const McpRequest& req) override {
		// R9: resolve the caller identity BEFORE any method executes. In token mode a
		// valid _u5_token binds this thread to its lane identity; reads/discovery stay
		// open (R1 cold-start), mutating tools refuse without one (enforced per-handler
		// where mutability is known). Identity never leaks past this request turn.
		g_u5_identity.Clear();
		ValueMap pmap = IsValueMap(req.params) ? ValueMap(req.params) : ValueMap();
		String tok = ArgString(pmap, "_u5_token");
		if(tok.IsEmpty() && IsValueMap(pmap.Get("arguments", Value())))
			tok = ArgString(ValueMap(pmap.Get("arguments", Value())), "_u5_token");
		if(tokens.active && !tok.IsEmpty()) {
			bool authed = false;
			for(int i = 0; i < tokens.by_token.GetCount() && !authed; i++) {
				String cand_key = String(tokens.by_token.GetKey(i));
				if(cand_key == tok) {
					g_u5_identity = "lane:" + String(tokens.by_token.GetValue(i));
					authed = true;
				}
			}
			if(!authed) {
				ValueMap extra;
				extra.Add("token_hint", Format("%s...(%d chars)", tok.Mid(0, 4), tok.GetLength()));
				AuditEvent("AUTH_FAILED", extra);
			}
		}
		String reply = McpServerCore::Handle(req);
		g_u5_identity.Clear();
		return reply;
	}

protected:
	virtual Vector<String> AdvertisedMethods() override {
		// The base class advertises ~96 U++ IDE methods; this host serves none of
		// them. Truthful inventory beats inherited noise (R1).
		Vector<String> v;
		v.Add("mcp.ping");
		v.Add("mcp.capabilities");
		v.Add("mcp.log.get");
		v.Add("tools/list");
		v.Add("tools/call");
		return v;
	}

	virtual String HandleExtended(const McpRequest& req) override {
		if(req.method == "tools/list")
			return MakeResult(req.id, ListToolsValue());
		if(req.method == "tools/call")
			return CallTool(req);
		return McpServerCore::HandleExtended(req);
	}

public:
	// One stdin-protocol turn for --stdio clients (newline-delimited JSON-RPC in,
	// one line out). Notifications return the empty string.
	String ServeLine(const String& line) {
		McpRequest req;
		if(!ParseRequest(line, req))
			return MakeError(String(), PARSE_ERROR, "Parse error");
		if(IsNotification(req)) {
			Handle(req); // core logs it; no reply goes out on a notification
			return String();
		}
		return Handle(req);
	}

private:
	ManagerStore& store;
	bool          read_only;
	U5TokenStore  tokens;
	Vector<String> topics_scratch; // storage behind the optional topics replacement arg

	// Mutating tools refuse without an authenticated identity when token mode is on (R9).
	// Returns true when the call must stop with AUTH_REQUIRED already recorded.
	bool RefuseIfUnauth(const char* tool, ValueMap& out) {
		if(tokens.active && g_u5_identity.IsEmpty()) {
			ValueMap extra;
			extra.Add("tool", tool);
			AuditEvent("AUTH_REQUIRED_REFUSED", extra);
			out = FailPayload("AUTH_REQUIRED",
			                  Format("%s requires '_u5_token' while this door runs in token mode (R9); discovery and reads stay open (R1)", tool));
			return true;
		}
		return false;
	}

	// ----- discovery (R1)

	static void AddTool(ValueArray& tools, const char* name, const char* desc,
	                    const ValueMap& schema, bool mutates) {
		ValueMap t;
		t.Add("name", name);
		t.Add("description", desc);
		t.Add("inputSchema", schema);
		t.Add("readOnlyHint", !mutates);
		tools.Add(t);
	}

	ValueMap ListToolsValue() {
		ValueArray tools;

		AddTool(tools, "host.info",
		        "Self-description: store root, org bindings, declared mode, author-stamp policy. Ask this first.",
		        ObjSchema(ValueMap(), {}), false);

		ValueMap p_target;
		p_target.Add("target", StrSchema("memory scope: 'personal' or an org/repo slug"));
		AddTool(tools, "memory.list",
		        "List record names/topics/authors of one memory scope. Response always states the store root.",
		        ObjSchema(p_target, {"target"}), false);

		ValueMap p_name = p_target;
		p_name.Add("name", StrSchema("record name"));
		AddTool(tools, "memory.get",
		        "Read one record by name (text, topics, author, modified, policy summary). Missing records answer found:false against a stated root, never silently.",
		        ObjSchema(p_name, {"target", "name"}), false);
		AddTool(tools, "memory.topics",
		        "Pure topic listing for one record -- reads only, never touches the record or demands stdin.",
		        ObjSchema(p_name, {"target", "name"}), false);
		AddTool(tools, "memory.delete",
		        "Erase one record. Unguarded by design (fast antidote for poisoned clauses); git history stays the audit trail.",
		        ObjSchema(p_name, {"target", "name"}), true);

		ValueMap p_query = p_target;
		p_query.Add("query", StrSchema("search text"));
		p_query.Add("topic", StrSchema("optional topic filter"));
		AddTool(tools, "memory.search",
		        "Case-insensitive substring search over name+text within one scope; optional topic filter. Zero hits is reported honestly (empty:true) against a stated root.",
		        ObjSchema(p_query, {"target", "query"}), false);

		ValueMap p_save = p_target;
		p_save.Add("name", StrSchema("record name"));
		p_save.Add("text", StrSchema("record body"));
		p_save.Add("topics", ArrSchema("replacement topic list; omit to leave stored topics untouched"));
		p_save.Add("answers", ArrSchema("one answer per policy question, in order"));
		AddTool(tools, "memory.save",
		        "Create-or-update one record through Manager's guarded write path (interval/penalty/questionnaire all enforced identically to every other door). Protected-record refusals come back as QUESTIONS_REQUIRED carrying the questions -- retry with answers[] in order.",
		        ObjSchema(p_save, {"target", "name", "text"}), true);

		ValueMap p_send;
		p_send.Add("recipient", StrSchema("target session id"));
		p_send.Add("text", StrSchema("message text"));
		p_send.Add("sender", StrSchema("session id of the sender; defaults to SWEAGENT_SESSION_ID env"));
		p_send.Add("socket", StrSchema("broker AF_UNIX socket path; defaults to env or local runtime socket"));
		AddTool(tools, "mailbox.send",
		        "Queue a stamped message to a session id on a lane broker (one-shot NDJSON request, same door as SweAgentSend). Sender comes from the sender arg or SWEAGENT_SESSION_ID; approval-gated delivery surfaces status waiting_for_approval.",
		        ObjSchema(p_send, {"recipient", "text"}), true);

		ValueMap p_sock;
		p_sock.Add("socket", StrSchema("broker AF_UNIX socket path; defaults to env or local runtime socket"));
		AddTool(tools, "mailbox.list",
		        "List sessions served by a lane broker (id/name/status). Socket comes from the socket arg, SWEAGENT_SOCKET env, or the default local runtime socket.",
		        ObjSchema(p_sock, {}), false);

		ValueMap r;
		r.Add("tools", tools);
		return r;
	}

	// ----- dispatch (tools/call)

	String CallTool(const McpRequest& req) {
		if(!IsValueMap(req.params))
			return MakeError(req.id, INVALID_PARAMS, "tools/call requires an object: {name, arguments}");
		ValueMap p = req.params;
		String name = AsString(p.Get("name", Value()));
		if(name.IsEmpty())
			return MakeError(req.id, INVALID_PARAMS, "tools/call requires 'name'");
		ValueMap args;
		if(IsValueMap(p.Get("arguments", Value())))
			args = ValueMap(p.Get("arguments", Value()));

		try {
			ValueMap payload;
			bool ok = DispatchTool(name, args, payload);
			return WrapCallResult(req.id, payload, ok);
		}
		catch(Exc& e) {
			return WrapCallResult(req.id, FailPayload("INTERNAL_ERROR", String(e)), false);
		}
	}

	bool DispatchTool(const String& name, const ValueMap& args, ValueMap& out) {
		if(name == "host.info")     return DoHostInfo(args, out);
		if(name == "memory.list")   return DoMemoryList(args, out);
		if(name == "memory.get")    return DoMemoryGet(args, out);
		if(name == "memory.topics") return DoMemoryTopics(args, out);
		if(name == "memory.search") return DoMemorySearch(args, out);
		if(name == "memory.save")   return DoMemorySave(args, out);
		if(name == "memory.delete") return DoMemoryDelete(args, out);
		if(name == "mailbox.send")  return DoMailboxSend(args, out);
		if(name == "mailbox.list")  return DoMailboxList(args, out);
		out = FailPayload("UNKNOWN_TOOL", Format("unknown tool '%s'; call tools/list for the inventory", name));
		return false;
	}

	// ----- tools

	bool DoHostInfo(const ValueMap&, ValueMap& out) {
		out.Add("ok", true);
		out.Add("door", U5_DOOR_TAG);
		out.Add("protocol", "json-rpc-2.0 newline-delimited over TCP");
		out.Add("read_only_declared", read_only);
		out.Add("store_root", store.RootDir());
		const Vector<ManagerOrgRoot>& bindings = store.OrgRootBindings();
		ValueArray obs;
		for(int i = 0; i < bindings.GetCount(); i++) {
			ValueMap b;
			b.Add("org", bindings[i].org);
			b.Add("dir", bindings[i].dir);
			obs.Add(b);
		}
		out.Add("org_bindings", obs);
		out.Add("port", Port());
		out.Add("auth_mode", tokens.active ? Format("tokens:%d-identities", tokens.by_token.GetCount()) : String("none-local-door"));
		if(tokens.active) {
			out.Add("auth_note", "pass '_u5_token' in tools/call params (top level or inside 'arguments') to bind a lane identity; "
			                     "mutating tools refuse without one, reads and discovery stay open");
		}
		out.Add("audit_log", AppendFileName(AppendFileName(GetHomeDirectory(), "swarmjam/logs"), "u5-audit.jsonl"));
		out.Add("identity_binding", tokens.active
		        ? "token-bound lanes write server-assigned lane:<identity> stamps (R11); uid/session-keyed stamps still future work"
		        : "not implemented -- the author stamp is a door convention; a client-supplied author is recorded but unverifiable until uid/session-keyed stamps land");
		out.Add("mailbox_note", "v1 scope: stamped send + session list. The broker exposes no inbox-read verb; received messages ride the recipient's transcript.");
		return true;
	}

	String ResolveDir(const String& target, ValueMap& out) {
		String dir = MemoryScopeDir(store, target);
		if(dir.IsEmpty()) {
			out = FailPayload("SCOPE_NOT_FOUND",
			                  Format("unknown memory target '%s'; use 'personal' or a configured org/repo slug under store root %s",
			                         target, store.RootDir()));
			return "";
		}
		return dir;
	}

	void RequireTargetName(const ValueMap& args, ValueMap& out) {
		if(!HasArgString(args, "target"))
			out = FailPayload("BAD_ARGS", "missing required argument 'target'");
		else if(!HasArgString(args, "name"))
			out = FailPayload("BAD_ARGS", "missing required argument 'name'");
	}

	static void FillRecord(ValueMap& dst, const MemoryRecord& rec) {
		dst.Add("name", rec.name);
		dst.Add("text", rec.text);
		dst.Add("author", rec.author);
		dst.Add("created", rec.created);
		dst.Add("modified", rec.modified);
		ValueArray topics;
		for(const String& t : rec.topics)
			topics.Add(t);
		dst.Add("topics", topics);
		ValueMap pol;
		pol.Add("interval_secs", rec.policy.interval_secs);
		pol.Add("protect", rec.policy.protect);
		pol.Add("penalty_until", rec.policy.penalty_until);
		ValueArray qs;
		for(const MemoryQuestion& q : rec.policy.questions) {
			ValueMap qm;
			qm.Add("question", q.question);
			qs.Add(qm);
		}
		pol.Add("questions", qs);
		dst.Add("policy", pol);
	}

	bool DoMemoryList(const ValueMap& args, ValueMap& out) {
		if(!HasArgString(args, "target")) {
			out = FailPayload("BAD_ARGS", "missing required argument 'target'");
			return false;
		}
		String dir = ResolveDir(ArgString(args, "target"), out);
		if(dir.IsEmpty())
			return false;
		out.Add("ok", true);
		out.Add("root", dir);
		out.Add("scope_exists", DirectoryExists(dir));
		Vector<MemoryRecord> recs = MemoryListScope(dir);
		ValueArray arr;
		for(int i = 0; i < recs.GetCount(); i++) {
			ValueMap rm;
			rm.Add("name", recs[i].name);
			rm.Add("author", recs[i].author);
			rm.Add("modified", recs[i].modified);
			ValueArray topics;
			for(const String& t : recs[i].topics)
				topics.Add(t);
			rm.Add("topics", topics);
			arr.Add(rm);
		}
		out.Add("records", arr);
		out.Add("count", recs.GetCount());
		out.Add("empty", recs.GetCount() == 0);
		return true;
	}

	bool DoMemoryGet(const ValueMap& args, ValueMap& out) {
		RequireTargetName(args, out);
		if(!out.IsEmpty())
			return false;
		String dir = ResolveDir(ArgString(args, "target"), out);
		if(dir.IsEmpty())
			return false;
		MemoryRecord rec;
		bool found = MemoryGet(dir, ArgString(args, "name"), rec);
		out.Add("ok", true);
		out.Add("root", dir);
		out.Add("found", found);
		if(found) {
			ValueMap rm;
			FillRecord(rm, rec);
			out.Add("record", rm);
		}
		else {
			out.Add("message", Format("no record named '%s' in this scope (honest empty, not a broken read)", ArgString(args, "name")));
		}
		return true;
	}

	bool DoMemoryTopics(const ValueMap& args, ValueMap& out) {
		RequireTargetName(args, out);
		if(!out.IsEmpty())
			return false;
		String dir = ResolveDir(ArgString(args, "target"), out);
		if(dir.IsEmpty())
			return false;
		MemoryRecord rec;
		if(!MemoryGet(dir, ArgString(args, "name"), rec)) {
			out = FailPayload("RECORD_NOT_FOUND",
			                  Format("no record named '%s' in scope rooted at %s", ArgString(args, "name"), dir));
			return false;
		}
		out.Add("ok", true);
		out.Add("root", dir);
		out.Add("name", rec.name);
		ValueArray topics;
		for(const String& t : rec.topics)
			topics.Add(t);
		out.Add("topics", topics);
		return true;
	}

	bool DoMemorySearch(const ValueMap& args, ValueMap& out) {
		if(!HasArgString(args, "target")) {
			out = FailPayload("BAD_ARGS", "missing required argument 'target'");
			return false;
		}
		if(!HasArgString(args, "query")) {
			out = FailPayload("BAD_ARGS", "missing required argument 'query'");
			return false;
		}
		String dir = ResolveDir(ArgString(args, "target"), out);
		if(dir.IsEmpty())
			return false;
		String topic = ArgString(args, "topic");
		int max_hits = IsNull(args.Get("max_hits", Value())) ? 20 : (int)args.Get("max_hits", 20);
		Vector<MemoryHit> hits = MemorySearch(dir, ArgString(args, "query"), topic, max_hits);
		out.Add("ok", true);
		out.Add("root", dir);
		out.Add("query", ArgString(args, "query"));
		if(!topic.IsEmpty())
			out.Add("topic_filter", topic);
		ValueArray arr;
		for(int i = 0; i < hits.GetCount(); i++) {
			ValueMap hm;
			hm.Add("name", hits[i].name);
			hm.Add("score", hits[i].score);
			ValueArray snips;
			for(const String& s : hits[i].snippets)
				snips.Add(s);
			hm.Add("snippets", snips);
			arr.Add(hm);
		}
		out.Add("hits", arr);
		out.Add("count", hits.GetCount());
		out.Add("empty", hits.GetCount() == 0);
		return true;
	}

	bool DoMemorySave(const ValueMap& args, ValueMap& out) {
		if(RefuseIfUnauth("memory.save", out))
			return false;
		if(read_only) {
			out = FailPayload("READ_ONLY_DECLINED",
			                  "this server declared read-only mode; memory.save is refused (R8)");
			return false;
		}
		if(!HasArgString(args, "target") || !HasArgString(args, "name") || !HasArgString(args, "text")) {
			out = FailPayload("BAD_ARGS", "memory.save requires 'target', 'name' and 'text'");
			return false;
		}
		String dir = ResolveDir(ArgString(args, "target"), out);
		if(dir.IsEmpty())
			return false;

		// Author contract (R11): under token mode the stamp DERIVES from the
		// authenticated lane identity and any client-declared author is ignored.
		// On local doors without tokens, behaviour is unchanged: door tag unless a
		// declared author is given -- but such stamps stay UNVERIFIED until
		// uid/session-keyed binding lands.
		bool authed = !g_u5_identity.IsEmpty();
		String author;
		if(authed) {
			author = g_u5_identity;
		}
		else {
			author = HasArgString(args, "author") ? ArgString(args, "author") : String(U5_DOOR_TAG);
		}
		bool declared_author = HasArgString(args, "author");
		bool ignored_declared = authed && declared_author;

		Vector<String> answers = ArgStrings(args, "answers");
		const Vector<String>* topics = NULL;
		if(!IsNull(args.Get("topics", Value()))) {
			topics_scratch = ArgStrings(args, "topics");
			topics = &topics_scratch;
		}

		MemoryWriteResult w = MemorySet(dir, ArgString(args, "name"), ArgString(args, "text"),
		                                author, answers, MemoryNowEpoch(), topics);
		if(w.ok) {
			MemoryRecord rec;
			out.Add("ok", true);
			out.Add("created", w.created);
			out.Add("root", dir);
			out.Add("author_stamped", author);
			out.Add("identity_source", authed ? "token" : "door-convention");
			out.Add("author_verified", authed); // token-derived stamps bind per R11; door-convention ones do not
			out.Add("declared_author", declared_author);
			if(ignored_declared)
				out.Add("note", "client-declared author ignored under token mode (R11 anti-forgery)");
			if(MemoryGet(dir, ArgString(args, "name"), rec)) {
				ValueMap rm;
				FillRecord(rm, rec);
				out.Add("record", rm);
			}
			return true;
		}

		// Refusal classification (R5): questionnaire first when the record asks one,
		// then interval/penalty waits, then whatever Manager said.
		MemoryRecord rec;
		bool have_rec = MemoryGet(dir, ArgString(args, "name"), rec);
		if(have_rec && rec.policy.questions.GetCount() > 0 && answers.GetCount() == 0) {
			out.Add("ok", false);
			out.Add("code", "QUESTIONS_REQUIRED");
			out.Add("root", dir);
			ValueArray qs;
			for(const MemoryQuestion& q : rec.policy.questions) {
				ValueMap qm;
				qm.Add("question", q.question);
				qm.Add("answer", "");
				qs.Add(qm);
			}
			out.Add("questions", qs);
			out.Add("message", "record is protected; retry memory.save with \"answers\": [one answer per question, in order]");
			return false;
		}
		out.Add("ok", false);
		out.Add("root", dir);
		if(w.guard.wait_secs > 0) {
			out.Add("code", w.guard.penalty ? "GUARD_PENALTY" : "GUARD_WAIT");
			out.Add("wait_secs", w.guard.wait_secs);
			out.Add("message", Format("guarded write refused (%s); wait %d s then retry",
			                          w.guard.penalty ? "wrong-answer penalty" : "edit interval",
			                          w.guard.wait_secs));
		}
		else {
			out.Add("code", "WRITE_REFUSED");
			out.Add("message", w.error.IsEmpty() ? "write refused by the guard" : w.error);
		}
		return false;
	}

	bool DoMemoryDelete(const ValueMap& args, ValueMap& out) {
		if(RefuseIfUnauth("memory.delete", out))
			return false;
		if(read_only) {
			out = FailPayload("READ_ONLY_DECLINED",
			                  "this server declared read-only mode; memory.delete is refused (R8)");
			return false;
		}
		RequireTargetName(args, out);
		if(!out.IsEmpty())
			return false;
		String dir = ResolveDir(ArgString(args, "target"), out);
		if(dir.IsEmpty())
			return false;
		bool gone = MemoryDelete(dir, ArgString(args, "name"));
		out.Add("ok", true);
		out.Add("deleted", gone);
		out.Add("root", dir);
		out.Add("note", "unguarded by design; git history is the audit trail");
		return true;
	}

	static String DefaultBrokerSocket() {
		String s = GetEnv("SWEAGENT_SOCKET");
		if(!s.IsEmpty())
			return s;
		return AppendFileName(AppendFileName(GetFileFolder(ConfigFile("neutral_agent_sessions.json")),
		                                     "agent-runtime"), "sessions.sock");
	}

	bool DoMailboxSend(const ValueMap& args, ValueMap& out) {
		if(RefuseIfUnauth("mailbox.send", out))
			return false;
		if(read_only) {
			out = FailPayload("READ_ONLY_DECLINED",
			                  "this server declared read-only mode; mailbox.send is refused (R8)");
			return false;
		}
		String recipient = ArgString(args, "recipient");
		String text = ArgString(args, "text");
		if(recipient.IsEmpty() || text.IsEmpty()) {
			out = FailPayload("BAD_ARGS", "mailbox.send requires 'recipient' and 'text'");
			return false;
		}
		String sender = HasArgString(args, "sender") ? ArgString(args, "sender") : GetEnv("SWEAGENT_SESSION_ID");
		if(sender.IsEmpty() && !g_u5_identity.IsEmpty())
			sender = g_u5_identity; // authenticated identity is an honest stamp source (R4)
		if(sender.IsEmpty()) {
			out = FailPayload("MISSING_SENDER",
			                  "no sender: pass \"sender\" or run with SWEAGENT_SESSION_ID set (stamped messages need an identity)");
			return false;
		}
		String socket = HasArgString(args, "socket") ? ArgString(args, "socket") : DefaultBrokerSocket();
		ValueMap request;
		request.Add("command", "send");
		request.Add("sender", sender);
		request.Add("recipient", recipient);
		request.Add("text", text);
		request.Add("request_id", SessionStore::GenerateId());
		ValueMap response;
		String error;
		if(!AgentSessionRuntime::RequestBroker(socket, request, response, error)) {
			out = FailPayload("BROKER_ERROR", Format("broker at %s did not accept the request: %s", socket, error));
			return false;
		}
		out.Add("ok", true);
		out.Add("socket", socket);
		out.Add("status", AsString(response.Get("status", Value())));
		out.Add("response", response);
		if(AsString(response.Get("status", Value())) == "waiting_for_approval")
			out.Add("note", "message saved; awaiting user approval before delivery");
		return true;
	}

	bool DoMailboxList(const ValueMap& args, ValueMap& out) {
		String socket = HasArgString(args, "socket") ? ArgString(args, "socket") : DefaultBrokerSocket();
		ValueMap request;
		request.Add("command", "list");
		ValueMap response;
		String error;
		if(!AgentSessionRuntime::RequestBroker(socket, request, response, error)) {
			out = FailPayload("BROKER_ERROR", Format("broker at %s did not accept the request: %s", socket, error));
			return false;
		}
		out.Add("ok", true);
		out.Add("socket", socket);
		out.Add("sessions", response.Get("sessions", Value()));
		return true;
	}

	String WrapCallResult(const String& id, const ValueMap& payload, bool ok) {
		ValueMap content_item;
		content_item.Add("type", "text");
		content_item.Add("text", AsJSON(payload));
		ValueArray content;
		content.Add(content_item);
		ValueMap result;
		result.Add("content", content);
		result.Add("isError", !ok);
		result.Add("structuredContent", payload);
		return MakeResult(id, result);
	}
};

CONSOLE_APP_MAIN
{
	int         port = 7327; // next to the IDE MCP core's 7326; distinct door, distinct process
	bool        stdio_mode = false;
	String      bind_ip;
	bool        read_only = false;
	String      root_override;
	String      token_file;
	bool        allow_unauth = false;

	const Vector<String>& cmd = CommandLine(); // U++ excludes the program name
	for(int i = 0; i < cmd.GetCount(); i++) {
		const String& a = cmd[i];
		if(a == "--port" && i + 1 < cmd.GetCount())
			port = ScanInt(cmd[++i]);
		else if(a == "--bind" && i + 1 < cmd.GetCount())
			bind_ip = cmd[++i];
		else if(a == "--read-only")
			read_only = true;
		else if(a == "--root" && i + 1 < cmd.GetCount())
			root_override = ExpandUserPath(cmd[++i]);
		else if(a == "--tokens" && i + 1 < cmd.GetCount())
			token_file = ExpandUserPath(cmd[++i]);
		else if(a == "--allow-unauthenticated")
			allow_unauth = true;
		else if(a == "--stdio")
			stdio_mode = true;
		else {
			Cerr() << "usage: SweAgentMCPHost [--stdio] [--port N] [--bind IP] [--read-only] [--root DIR] [--tokens FILE] [--allow-unauthenticated]\n";
			SetExitCode(1);
			return;
		}
	}

	// Token file (RATIFIED LAN profile Q1: static operator-issued per-lane tokens).
	U5TokenStore tokens;
	if(!token_file.IsEmpty()) {
		if(!FileIsOwnerOnly(token_file)) {
			Cerr() << "SweAgentMCPHost: refusing token file " << token_file << " -- it must be chmod 600 (owner-only)\n";
			SetExitCode(1);
			return;
		}
		if(!FileExists(token_file)) {
			Cerr() << "SweAgentMCPHost: cannot read token file " << token_file << "\n";
			SetExitCode(1);
			return;
		}
		String content = LoadFile(token_file);
		Vector<String> lines = Split(content, '\n');
		for(int i = 0; i < lines.GetCount(); i++) {
			String line = TrimBoth(lines[i]);
			if(line.IsEmpty() || line[0] == '#')
				continue;
			int sp = line.Find(' ');
			if(sp <= 0) {
				Cerr() << "SweAgentMCPHost: bad token line in " << token_file << ": '" << line << "' (want '<token> <identity>')\n";
				SetExitCode(1);
				return;
			}
			String tok = TrimBoth(line.Left(sp));
			String id  = TrimBoth(line.Mid(sp + 1));
			if(tok.IsEmpty() || id.IsEmpty() || id.Find(' ') >= 0) {
				Cerr() << "SweAgentMCPHost: bad token line in " << token_file << ": '" << line << "' (want '<token> <identity>')\n";
				SetExitCode(1);
				return;
			}
			tokens.by_token.Add(tok, Value(id));
		}
		tokens.active = true;
		if(tokens.by_token.GetCount() == 0) {
			Cerr() << "SweAgentMCPHost: token file " << token_file << " contains no identities\n";
			SetExitCode(1);
			return;
		}
	}

	// Stdio clients own stdout for the JSON-RPC stream: never let console logging
	// or banners touch it. All diagnostics go to stderr or stay in-memory.
	if(!stdio_mode)
		StdLogSetup(LOG_COUT | LOG_FILE);

	ManagerStore store;
	if(!root_override.IsEmpty()) {
		store.SetRootDir(root_override);
		// Explicit root wins outright: config org-bindings would fight the operator's
		// isolation choice (hermetic tests rely on this).
	}
	else {
		String root;
		if(!ManagerLoadRoot(root)) {
			Cerr() << "SweAgentMCPHost: cannot load manager config: " << ManagerConfigPath() << "\n";
			SetExitCode(1);
			return;
		}
		store.SetRootDir(root);
		store.ApplyConfigBindings();
	}

	U5McpHost server(store, read_only, tokens);

	// R9/R10 startup guard: a non-loopback bind without token mode is a firewall decision,
	// not a flag flip. --allow-unauthenticated is the explicit lab escape and gets audited.
	bool loopback_bind = bind_ip.IsEmpty() || bind_ip == "127.0.0.1";
	if(!loopback_bind && !stdio_mode) {
		if(!tokens.active && !allow_unauth) {
			Cerr() << "SweAgentMCPHost: refusing to bind " << bind_ip
			        << " without --tokens (RATIFIED LAN profile R9/R10: network exposure requires"
			        << " per-client identity; use 127.0.0.1 default, pass --tokens FILE,"
			        << " or the explicit --allow-unauthenticated lab flag)\n";
			SetExitCode(1);
			return;
		}
		if(!tokens.active && allow_unauth) {
			ValueMap extra;
			extra.Add("bind", bind_ip);
			AuditEvent("UNAUTHENTICATED_EXPOSURE", extra);
			Cerr() << "WARNING: UNAUTHENTICATED exposure on " << bind_ip
			        << " -- every write attempt will be auditable but nothing stops forgery\n";
		}
	}

	if(stdio_mode) {
		fprintf(stderr, "SweAgentMCPHost: stdio mode%s%s\n",
		        read_only ? " [READ-ONLY DECLARED]" : "",
		        ("; root " + store.RootDir()).ToStd().c_str());
		fflush(stderr);
		String line;
		for(;;) {
			line.Clear();
			int ch;
			bool eof = false;
			while((ch = getchar()) != EOF) {
				if(ch == '\n')
					break;
				line.Cat((char)ch);
			}
			if(ch == EOF && line.IsEmpty())
				break; // clean EOF: client went away
			if(line.IsEmpty())
				continue;
			String reply = server.ServeLine(line);
			if(!reply.IsEmpty()) {
				printf("%s\n", reply.ToStd().c_str());
				fflush(stdout);
			}
		}
		return;
	}

	Vector<byte> addr_bytes;
	void* bind_addr = NULL;
	String bind_desc = "127.0.0.1 (loopback default)";
	if(bind_ip.IsEmpty() || bind_ip == "127.0.0.1") {
		addr_bytes.Add(127); addr_bytes.Add(0); addr_bytes.Add(0); addr_bytes.Add(1);
		bind_addr = &addr_bytes[0];
	}
	else if(bind_ip == "0.0.0.0") {
		bind_addr = NULL; // INADDR_ANY: historic behavior, explicit opt-in only
		bind_desc = "0.0.0.0 (ALL INTERFACES -- unauthenticated JSON-RPC exposed; firewall at your risk)";
		Cerr() << "WARNING: binding to all interfaces without authentication\n";
	}
	else if(ParseQuad(bind_ip, addr_bytes)) {
		bind_addr = &addr_bytes[0];
		bind_desc = bind_ip;
	}
	else {
		Cerr() << "SweAgentMCPHost: invalid --bind address '" << bind_ip << "'\n";
		SetExitCode(1);
		return;
	}

	if(!server.Start(port, bind_addr)) {
		Cerr() << "SweAgentMCPHost: failed to listen on port " << port << "\n";
		SetExitCode(1);
		return;
	}

	fprintf(stderr, "SweAgentMCPHost: listening on %s, port %d\n", bind_desc.ToStd().c_str(), port);
	{
		ValueMap extra;
		extra.Add("bind", bind_ip.IsEmpty() ? String("127.0.0.1") : bind_ip);
		extra.Add("port", port);
		extra.Add("root", store.RootDir());
		extra.Add("read_only", read_only);
		extra.Add("auth_mode", tokens.active ? Format("tokens:%d-identities", tokens.by_token.GetCount()) : String(allow_unauth ? "unauthenticated-explicit" : "none-local-door"));
		AuditEvent("DOOR_STARTED", extra);
	}
	fprintf(stderr, "SweAgentMCPHost: store root %s%s\n", store.RootDir().ToStd().c_str(),
	        read_only ? " [READ-ONLY DECLARED]" : "");
	fprintf(stderr, "SweAgentMCPHost: tools: host.info memory.{list,get,topics,search,save,delete} mailbox.{send,list}\n");

	for(;;)
		Sleep(1000);
}