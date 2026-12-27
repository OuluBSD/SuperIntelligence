#ifndef _SweAgent_ContextBoard_h_
#define _SweAgent_ContextBoard_h_

// Header-contract note: like its siblings, this file is included from INSIDE
// SweAgent.h's NAMESPACE_UPP block -- it must not open its own namespace, and
// must stay Core-only (no Manager umbrella: it nests namespaces and shadows
// ::Upp::Format for every file that pulls SweAgent.h).

// Task 11 B1 core: the FIFO context-area message board (design:
// docs/fifo-board-rw-fencing-design.md, approved 2026-12-27). One append-only
// JSON-line journal per shared plans repo root (<root>/.sweagent-board/board.jsonl);
// agents announce writes over context areas (repo-relative paths or prefixes)
// with confidence values and TTLs, consult before touching overlapping areas,
// and release on commit/abandon. Write/write overlap yields to the holder; ties
// break oldest-line-wins (Seppo Q3), so verdicts are deterministic for scripted
// tests. Reads never fence anything. A per-area fencing token (the area's epoch:
// 1 + settled releases) lets a later commit verifier spot stale writers.
//
// Ordering authority is LINE ORDER in the journal, not any sequence number:
// concurrent appends of sub-4KiB lines through O_APPEND arrive atomically enough
// for notices, and replay derives all state from the file itself -- no daemon,
// no locks beyond the atomic append, git-durable. The board is advisory here:
// it answers "contested? by whom?", enforcement tiers land in B2+.
//
// Not thread-safe across instances by design. Replays carry a content-keyed parse
// cache (B3): an unchanged journal costs one read plus a byte-compare, so the consult
// hot path of a busy swarm stays flat as the journal grows between appends.

struct BoardMessage : Moveable<BoardMessage> {
	String kind;                // "predict" | "heartbeat" | "commit_ok" | "abandon"
	String agent;               // publisher id (session id, harness actor name, ...)
	String area;                // normalized context area (path or prefix)
	String op = "write";        // predict only: "read" | "write"
	Vector<String> touch;       // best-effort touched lines/symbols, republished freely
	double confidence = 0.5;    // informs messaging only, never the verdict (Q3)
	int    ttl = 300;           // seconds of silence after which the claim dies
	int64 created = 0;          // clock seconds, stamped by Append when left 0

	void Jsonize(JsonIO& json) {
		json("kind", kind)("agent", agent)("area", area)("op", op)("touch", touch)
		   ("confidence", confidence)("ttl", ttl)("created", created);
	}
};

class ContextBoard {
public:
	enum class VerdictKind { PROCEED, YIELD };

	struct Verdict : Moveable<Verdict> {
		VerdictKind kind = VerdictKind::PROCEED;
		bool contended = false;   // live claims overlap, but this op may proceed
		String holder;            // YIELD: who holds the area; empty when proceeding
		String holder_area;       // the held area as published (may be an ancestor)
		int64 holder_since = 0;   // its first journal line's time
		int64 expires = 0;        // claim expiry without heartbeats
		Vector<String> holder_touch; // the holder's latest published touched lines (ledger, B2)
	};

	explicit ContextBoard(const String& root_dir);

	void SetClock(Function<int64()> clock) { clock_ = pick(clock); }
	int64 Now() const;

	// Appends one message (stamps `created` when unset). False + error on write failure.
	bool Append(BoardMessage& msg, String& error);

	// Convenience announcements over Append. AnnounceWrite returns the Consult verdict
	// right after its own predict line: PROCEED means the caller holds the area. A YIELD
	// settles the attempt with an immediate abandon so the deferral leaves no live claim.
	bool AnnounceRead(const String& agent, const String& area, Vector<String> touch,
	                  double confidence, int ttl, String& error);
	Verdict AnnounceWrite(const String& agent, const String& area, Vector<String> touch,
	                      double confidence, int ttl, String& error);
	bool Renew(const String& agent, const String& area, int ttl, String& error);
	// Touched-lines ledger (B2): republishes the claim's heartbeat carrying the lines
	// touched so far, so consulters see progress, not just intent. Empty `lines` keeps
	// the previous publication.
	bool RepublishTouch(const String& agent, const String& area, Vector<String> lines,
	                    int ttl, String& error);
	// committed=true -> commit_ok (work landed), false -> abandon (released untouched).
	bool Release(const String& agent, const String& area, bool committed, String& error);

	// The consultation itself: fresh replay, then overlap scan. op is "read" or "write";
	// reads always PROCEED (contended when someone holds), writes YIELD to the oldest
	// live foreign write-claim covering the area.
	Verdict Consult(const String& agent, const String& area, const String& op, String& error) const;

	// Fencing tokens: the area's epoch is 1 + settled releases touching it (releases of
	// exact or overlapping areas). TokenFresh(area, epoch_at_claim) says whether nothing
	// has released since the writer took its token -- a stale writer fails this check.
	int AreaEpoch(const String& area) const;
	bool TokenFresh(const String& area, int token_at_claim) const;

	// Full journal replay in arrival order (reports, ManagerApp projections, tests).
	Vector<BoardMessage> Journal() const;
	// Drops settled exchanges older than `before` (every line whose area exchange closed
	// and whose timestamp is older); live/unsettled lines are kept whatever their age.
	// Rewrites the journal atomically. Returns the number of lines removed.
	int Prune(int64 before, String& error);

	static String NormalizeArea(const String& path_or_prefix);

private:
	struct LiveClaim : Moveable<LiveClaim> {
		String agent;
		String area;         // normalized, as published
		String raw_area;     // as published (reporting)
		String op;
		int    first = 0;    // arrival index of the claim line (order authority)
		int    line = 0;     // arrival index of its latest activity line
		int64 since = 0;     // created of the claim line
		int    ttl = 0;      // latest published ttl
		Vector<String> touch; // latest published touched-lines publication (B2 ledger)
	};
	// Replays the journal into live/unsettled claims plus the full message list.
	void Replay(Vector<LiveClaim>& claims, Vector<BoardMessage>& out) const;
	void RefreshCache() const; // content-keyed parse cache over Replay (B3 hardening)
	// Folds one journal line into claim/message state (shared by Replay and the
	// cache's grown-tail merge; `index` is the arrival position, order authority).
	void ApplyLine(const String& line_text, int index,
	               Vector<LiveClaim>& claims, Vector<BoardMessage>& out) const;
	static bool Overlaps(const String& a_norm, const String& b_norm);
	// Splits "path" or "path:L7" / "path:L12-L40" into base + inclusive line window
	// (missing bounds unbounded); false when no range spec -- base = whole input.
	static bool ParseLineRange(const String& area_norm, String& base, int& lo, int& hi);

	String journal_path_;
	Function<int64()> clock_;

	// B3 long-run hardening: replays cache their parsed state keyed on the journal's
	// full text -- an unchanged journal costs one read plus a byte-compare instead of
	// re-parsing every line (the consult hot path of a busy swarm). Content-keyed
	// rather than size/mtime-keyed because this staged Core exposes neither cleanly;
	// the read itself stays cheap on page cache. Single-threaded like the rest of the
	// class (replays already are).
	struct ReplayCache {
		String text;
		bool valid = false;
		Vector<LiveClaim> claims;
		Vector<BoardMessage> messages;
	};
	mutable ReplayCache cache_;
};

#endif