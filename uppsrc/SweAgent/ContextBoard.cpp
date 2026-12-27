#include "SweAgent.h"
#include "ContextBoard.h"

NAMESPACE_UPP

// ---- ContextBoard (task 11 B1): the FIFO context-area message board ----
// Journal semantics live in ContextBoard.h; this file is the mechanics: atomic
// appends, full-replay verdicts, fencing epochs and settled-exchange pruning.
// Staged-Core note: no library Split/Min/IEquals here by design -- manual scans
// only (see memory upp-staged-split-empty-vector).

static const char* sBoardDirName = ".sweagent-board";
static const char* sJournalName  = "board.jsonl";

String ContextBoard::NormalizeArea(const String& path_or_prefix)
{
	String a = TrimBoth(path_or_prefix);
	while(a.GetCount() >= 2 && a.Left(2) == "./")
		a = a.Mid(2);
	// Collapse duplicate slashes; keep a leading "/" as-is (absolute areas allowed
	// for tool-side paths outside any repo root).
	String out;
	bool last_slash = false;
	for(int i = 0; i < a.GetCount(); i++) {
		char c = a[i];
		if(c == '\\')
			c = '/';
		if(c == '/') {
			if(!last_slash && !out.IsEmpty())
				out.Cat('/');
			last_slash = true;
			continue;
		}
		last_slash = false;
		out.Cat(c);
	}
	return out;
}

// Line-range specs (B2): "path", "path:L7" or "path:L12-L40". The suffix is matched
// case-insensitively at the END of the normalized area only; a malformed spec stays
// part of the name (whole-area semantics), so junk can never silently widen a claim.
bool ContextBoard::ParseLineRange(const String& area_norm, String& base, int& lo, int& hi)
{
	const int BIG = 0x3fffffff;
	base = area_norm;
	lo = 1;
	hi = BIG;
	int colon = -1;
	for(int i = 0; i + 1 < area_norm.GetCount(); i++)
		if((area_norm[i] == ':' || area_norm[i] == ':') && (area_norm[i + 1] == 'L' || area_norm[i + 1] == 'l'))
			colon = i; // last occurrence wins
	if(colon < 0)
		return false;
	String spec = area_norm.Mid(colon + 2);
	if(spec.IsEmpty())
		return false;
	// Digits, optional '-', optional digits. Nothing else may appear.
	int dash = spec.Find('-');
	auto all_digits = [](const String& t) {
		if(t.IsEmpty())
			return false;
		for(int i = 0; i < t.GetCount(); i++)
			if(t[i] < '0' || t[i] > '9')
				return false;
		return true;
	};
	if(dash < 0) {
		if(!all_digits(spec))
			return false;
		lo = hi = ScanInt(spec);
	}
	else {
		auto strip_l = [](String t) { // "L12" and "12" both name a line; keep it tolerant
			t = TrimBoth(t);
			if(!t.IsEmpty() && (t[0] == 'L' || t[0] == 'l'))
				t = t.Mid(1);
			return TrimBoth(t);
		};
		String left = strip_l(spec.Left(dash)), right = strip_l(spec.Mid(dash + 1));
		if(left.IsEmpty() && right.IsEmpty())
			return false; // a bare '-' is no range at all
		if(!left.IsEmpty() && !all_digits(left))
			return false;
		if(!right.IsEmpty() && !all_digits(right))
			return false;
		lo = left.IsEmpty() ? 1 : ScanInt(left);
		hi = right.IsEmpty() ? BIG : ScanInt(right);
		if(lo > hi) {
			int t = lo;
			lo = hi;
			hi = t;
		}
	}
	base = area_norm.Left(colon);
	return !base.IsEmpty();
}

bool ContextBoard::Overlaps(const String& a_norm, const String& b_norm)
{
	if(a_norm == b_norm)
		return true;
	String abyte, bbase;
	int alo = 1, ahi = 0x3fffffff, blo = 1, bhi = 0x3fffffff;
	bool arange = ParseLineRange(a_norm, abyte, alo, ahi);
	bool brange = ParseLineRange(b_norm, bbase, blo, bhi);
	String abase = arange ? abyte : a_norm;
	String bbase_n = brange ? bbase : b_norm;
	auto covers = [](const String& parent, const String& child) {
		return child.GetCount() > parent.GetCount() &&
		       child.Left(parent.GetCount()) == parent && child[parent.GetCount()] == '/';
	};
	if(!(abase == bbase_n || covers(abase, bbase_n) || covers(bbase_n, abase)))
		return false;
	if(!arange || !brange)
		return true; // an unspecced area covers whole files and every window inside them
	return alo <= bhi && blo <= ahi;
}

ContextBoard::ContextBoard(const String& root_dir)
	: journal_path_(AppendFileName(AppendFileName(root_dir, sBoardDirName), sJournalName))
{
}

int64 ContextBoard::Now() const
{
	return clock_ ? clock_() : (int64)time(nullptr);
}

bool ContextBoard::Append(BoardMessage& msg, String& error)
{
	error.Clear();
	if(msg.agent.IsEmpty() || NormalizeArea(msg.area).IsEmpty()) {
		error = "board message needs an agent and a non-empty area";
		return false;
	}
	msg.area = NormalizeArea(msg.area);
	if(msg.created <= 0)
		msg.created = Now();
	Value v = StoreAsJsonValue(msg);
	String line = AsJSON(v);
	String folder = GetFileFolder(journal_path_);
	if(!folder.IsEmpty() && !DirectoryExists(folder))
		RealizeDirectory(folder);
	FILE* f = fopen(~journal_path_, "ab");
	if(!f) {
		error = Format("cannot open the board journal %s", ~journal_path_);
		return false;
	}
	String payload = line;
	payload.Cat("\n");
	const char* data = ~payload;
	size_t want = payload.GetCount();
	size_t done = fwrite(data, 1, want, f);
	fclose(f);
	if(done != want) {
		error = "the board journal write was short";
		return false;
	}
	return true;
}

void ContextBoard::ApplyLine(const String& line_text, int index,
                             Vector<LiveClaim>& claims, Vector<BoardMessage>& out) const
{
	if(TrimBoth(line_text).IsEmpty())
		return;
	Value parsed = ParseJSON(line_text);
	if(!IsValueMap(parsed))
		return;
	BoardMessage msg;
	try {
		LoadFromJsonValue(msg, parsed); // shape errors throw; junk lines are skipped
	}
	catch(...) {
		return;
	}
	int slot = -1;
	for(int i = 0; i < claims.GetCount(); i++)
		if(claims[i].agent == msg.agent && claims[i].area == msg.area) {
			slot = i;
			break;
		}
	if(msg.kind == "predict") {
		if(slot >= 0 && claims[slot].op == "read" && msg.op == "write") {
			// A read prediction upgrading to a write claim: restart the exchange.
			claims.Remove(slot);
			slot = -1;
		}
		if(slot < 0) {
			LiveClaim c;
			c.agent = msg.agent;
			c.area = msg.area;
			c.raw_area = msg.area;
			c.op = msg.op;
			c.first = index;
			c.line = index;
			c.since = msg.created;
			c.ttl = msg.ttl;
			c.touch = clone(msg.touch);
			claims.Add(pick(c));
		}
		else {
			claims[slot].line = index;
			claims[slot].ttl = msg.ttl;
			if(!msg.touch.IsEmpty())
				claims[slot].touch = clone(msg.touch);
		}
	}
	else if(msg.kind == "heartbeat") {
		if(slot >= 0) {
			claims[slot].line = index;
			claims[slot].ttl = msg.ttl;
			if(!msg.touch.IsEmpty()) // the ledger republishes progress, never erases it
				claims[slot].touch = clone(msg.touch);
		}
		// A heartbeat without a prior claim is ignored: nothing to extend.
	}
	else if(msg.kind == "commit_ok" || msg.kind == "abandon") {
		if(slot >= 0)
			claims.Remove(slot);
	}
	out.Add(pick(msg)); // moved last: claim bookkeeping above reads msg fields
}

void ContextBoard::Replay(Vector<LiveClaim>& claims, Vector<BoardMessage>& out) const
{
	claims.Clear();
	out.Clear();
	String text = LoadFile(journal_path_);
	if(text.IsVoid())
		return;
	int index = 0;
	int start = 0;
	while(start <= text.GetCount()) {
		int nl = text.Find("\n", start);
		String line_text = nl >= 0 ? text.Mid(start, nl - start) : text.Mid(start);
		start = nl >= 0 ? nl + 1 : text.GetCount() + 1;
		index++;
		ApplyLine(line_text, index, claims, out);
	}
}

// Brings cache_ in line with the journal on disk (B3 hardening). Three cases:
// unchanged -> nothing to do; GREW (cached text is an exact prefix) -> parse only the
// new tail and fold it into the cached state, so a busy swarm's append-then-consult
// cycle costs one line per step instead of re-parsing everything (the announce path
// was quadratic without this); anything else (rewrite/prune, foreign truncate) ->
// full replay. Content comparisons rather than size/mtime because this staged Core
// exposes neither cleanly, and byte-compare stays cheap.
void ContextBoard::RefreshCache() const
{
	String text = LoadFile(journal_path_);
	if(text.IsVoid())
		text.Clear(); // absent journal == empty one
	if(cache_.valid && cache_.text == text)
		return;
	if(cache_.valid && text.GetCount() > cache_.text.GetCount() &&
	   text.Left(cache_.text.GetCount()) == cache_.text) {
		int index = cache_.messages.GetCount(); // arrival numbering continues seamlessly
		int start = cache_.text.GetCount();     // journals always end in '\n' (Append/Prune)
		while(start <= text.GetCount()) {
			int nl = text.Find("\n", start);
			String line_text = nl >= 0 ? text.Mid(start, nl - start) : text.Mid(start);
			start = nl >= 0 ? nl + 1 : text.GetCount() + 1;
			index++;
			ApplyLine(line_text, index, cache_.claims, cache_.messages);
		}
		cache_.text = text;
		return;
	}
	Vector<LiveClaim> claims;
	Vector<BoardMessage> messages;
	Replay(claims, messages);
	cache_.claims.Clear();
	cache_.messages.Clear();
	for(int i = 0; i < claims.GetCount(); i++)
		cache_.claims.Add(pick(claims[i]));
	for(int i = 0; i < messages.GetCount(); i++)
		cache_.messages.Add(pick(messages[i]));
	cache_.text = text;
	cache_.valid = true;
}

ContextBoard::Verdict ContextBoard::Consult(const String& agent, const String& area,
                                            const String& op, String& error) const
{
	error.Clear();
	RefreshCache();
	const Vector<LiveClaim>& claims = cache_.claims;
	const Vector<BoardMessage>& all = cache_.messages;
	String target = NormalizeArea(area);
	if(target.IsEmpty()) {
		error = "consult needs a non-empty area";
		return Verdict();
	}
	int64 now = Now();
	Verdict v;
	const LiveClaim* holder = nullptr;
	bool saw_read = false;
	for(const LiveClaim& c : claims) {
		if(!Overlaps(c.area, target))
			continue;
		int64 last_touch = c.line < all.GetCount() ? all[c.line - 1].created : c.since;
		if(now > last_touch + c.ttl)
			continue; // expired without heartbeats
		if(c.agent == agent)
			continue; // your own claim never blocks you
		if(c.op != "write") {
			saw_read = true;
			continue;
		}
		if(!holder || c.first < holder->first)
			holder = &c;
	}
	if(holder && op != "read") { // reads never fence, whatever overlaps them
		v.kind = VerdictKind::YIELD;
		v.holder = holder->agent;
		v.holder_area = holder->raw_area;
		v.holder_since = holder->since;
		int64 last_touch = holder->line < all.GetCount() ? all[holder->line - 1].created
		                                                     : holder->since;
		v.expires = last_touch + holder->ttl;
		v.holder_touch = clone(holder->touch); // latest touched-lines publication (B2)
		return v;
	}
	v.contended = saw_read || holder != nullptr;
	return v;
}

bool ContextBoard::AnnounceRead(const String& agent, const String& area, Vector<String> touch,
                                double confidence, int ttl, String& error)
{
	BoardMessage msg;
	msg.kind = "predict";
	msg.agent = agent;
	msg.area = area;
	msg.op = "read";
	msg.touch = clone(touch);
	msg.confidence = confidence;
	msg.ttl = ttl;
	return Append(msg, error);
}

ContextBoard::Verdict ContextBoard::AnnounceWrite(const String& agent, const String& area,
                                                  Vector<String> touch, double confidence,
                                                  int ttl, String& error)
{
	BoardMessage msg;
	msg.kind = "predict";
	msg.agent = agent;
	msg.area = area;
	msg.op = "write";
	msg.touch = clone(touch);
	msg.confidence = confidence;
	msg.ttl = ttl;
	if(!Append(msg, error))
		return Verdict();
	Verdict v = Consult(agent, area, "write", error);
	if(v.kind == VerdictKind::YIELD) {
		// A yielded attempt must not linger as a live claim -- the deferral would fence
		// the very holder it deferred to. Settle it immediately: the journal still shows
		// the attempt (predict + abandon), but only real holders stay unsettled.
		BoardMessage ab;
		ab.kind = "abandon";
		ab.agent = agent;
		ab.area = msg.area;
		String ign;
		Append(ab, ign);
	}
	return v;
}

bool ContextBoard::Renew(const String& agent, const String& area, int ttl, String& error)
{
	BoardMessage msg;
	msg.kind = "heartbeat";
	msg.agent = agent;
	msg.area = area;
	msg.ttl = ttl;
	return Append(msg, error);
}

bool ContextBoard::RepublishTouch(const String& agent, const String& area, Vector<String> lines,
                                  int ttl, String& error)
{
	BoardMessage msg;
	msg.kind = "heartbeat";
	msg.agent = agent;
	msg.area = area;
	msg.touch = clone(lines);
	msg.ttl = ttl;
	return Append(msg, error);
}

bool ContextBoard::Release(const String& agent, const String& area, bool committed, String& error)
{
	BoardMessage msg;
	msg.kind = committed ? "commit_ok" : "abandon";
	msg.agent = agent;
	msg.area = area;
	return Append(msg, error);
}

int ContextBoard::AreaEpoch(const String& area) const
{
	String target = NormalizeArea(area);
	RefreshCache();
	const Vector<BoardMessage>& all = cache_.messages;
	int epoch = 1;
	for(const BoardMessage& m : all)
		if((m.kind == "commit_ok" || m.kind == "abandon") && Overlaps(m.area, target))
			epoch++;
	return epoch;
}

bool ContextBoard::TokenFresh(const String& area, int token_at_claim) const
{
	return AreaEpoch(area) == token_at_claim;
}

Vector<BoardMessage> ContextBoard::Journal() const
{
	// Deliberately not cache-served: it hands back copies and cache entries are
	// move-only; callers here are reports/tests, never hot paths.
	Vector<BoardMessage> all;
	Vector<LiveClaim> ignore;
	Replay(ignore, all);
	return all;
}

int ContextBoard::Prune(int64 before, String& error)
{
	error.Clear();
	RefreshCache();
	const Vector<BoardMessage>& all = cache_.messages;
	if(all.IsEmpty())
		return 0;
	// Mark droppable indices: every line of a settled exchange whose terminal is older
	// than `before`. An exchange runs from its first publish until its release; a key
	// reopened after a release starts a fresh exchange that pruning must not touch.
	// (Plain Vector<int> marks -- the staged Core tree keeps Vector<T>(n, fill) away.)
	Vector<int> drops;
	// An exchange runs from its opening predict until its release; a reopened key
	// starts a fresh exchange whose lines pruning must not touch. Track the open
	// start per owner key by linear scan (staged Core has no HashMap), and drop only
	// the key's OWN lines inside the window -- foreign lines interleaved between the
	// predict and the release stay put.
	Vector<String> open_keys;
	Vector<int>    open_starts;
	for(int i = 0; i < all.GetCount(); i++) {
		const BoardMessage& m = all[i];
		String key = m.agent + "\x1f" + m.area;
		int slot = -1;
		for(int j = 0; j < open_keys.GetCount(); j++)
			if(open_keys[j] == key) {
				slot = j;
				break;
			}
		if(m.kind == "predict") {
			if(slot < 0) {
				open_keys.Add(key);
				open_starts.Add(i);
			}
			// Re-predicts on an open exchange keep the original start: heartbeat-like.
		}
		else if(m.kind == "commit_ok" || m.kind == "abandon") {
			if(slot >= 0 && m.created < before) {
				int from = open_starts[slot];
				for(int j = from; j <= i; j++)
					if(all[j].agent == m.agent && all[j].area == m.area)
						drops.Add(j);
			}
			if(slot >= 0) {
				open_keys.Remove(slot);
				open_starts.Remove(slot);
			}
		}
	}
	int removed = 0;
	String kept;
	for(int i = 0; i < all.GetCount(); i++) {
		if(FindIndex(drops, i) >= 0) {
			removed++;
			continue;
		}
		Value v = StoreAsJsonValue(all[i]);
		kept.Cat(AsJSON(v));
		kept.Cat("\n");
	}
	String temp = journal_path_ + ".tmp";
	if(!SaveFile(temp, kept)) {
		FileDelete(temp);
		error = "cannot stage the pruned journal";
		return 0;
	}
	if(!FileMove(temp, journal_path_)) {
		FileDelete(temp);
		error = "cannot replace the journal with its pruned form";
		return 0;
	}
	return removed;
}

END_UPP_NAMESPACE