#ifndef _SweAgent_PeekNotes_h_
#define _SweAgent_PeekNotes_h_

// Header-contract note: like its siblings, this file is included from INSIDE
// SweAgent.h's NAMESPACE_UPP block -- it must not open its own namespace.

// Peek notes (Seppo 2027-01-01 design): speculative steering threads. The
// operator drops a peek while a turn runs; agents may ANSWER a peek through
// peek_answer (the answer never touches the peer transcript), and at turn end
// the TUI offers to PROMOTE an answered peek into a real seeded conversation.
//
// Storage follows the swarm-mailbox discipline (SwarmOrchestrator.cpp's
// SwarmMailbox): an append-only JSONL journal where every line carries a full
// note revision keyed by id, folding takes the LAST line per id, junk lines
// skip, and identity fields are pinned by the writer -- never model-chosen
// text. HOME-local first (~/.config/u++/SweAgentTui/peeks.jsonl, beside the
// session catalog); zone-scoped notes ALSO mirror their lines best-effort to
// /srv/zone/shared/peeks.jsonl when that share is writable. The "network"
// scope exists as a field only: cross-machine transport waits for the
// cross-zone pillar (private-git channel).

struct PeekEvent : Moveable<PeekEvent> {
	String kind;      // "answer" | "promote"
	String by;        // pinned at append time (session id, or "operator")
	int64  at = 0;    // epoch seconds, stamped by the store
	String text;      // answer payload, or the promoted conversation's id

	void Jsonize(JsonIO& json) {
		json("kind", kind)("by", by)("at", at)("text", text);
	}
};

struct PeekNote : Moveable<PeekNote> {
	String  id;
	int64   created = 0;
	String  author;           // pinned from the dispatch context at first append
	String  title;
	String  body;             // the speculative steering itself
	String  scope = "local";  // "local" | "zone" | "network" (transport deferred)
	Vector<PeekEvent> events;

	String Status() const { // "pending" | "answered" | "promoted"
		bool promoted = false, answered = false;
		for(const PeekEvent& e : events) {
			if(e.kind == "promote")
				promoted = true;
			else if(e.kind == "answer")
				answered = true;
		}
		return promoted ? String("promoted") : (answered ? String("answered") : String("pending"));
	}

	String LastAnswer() const { // "" when none
		String out;
		for(const PeekEvent& e : events)
			if(e.kind == "answer")
				out = e.text;
		return out;
	}

	String PromoteRef() const { // the linked conversation id, "" when unpromoted
		for(const PeekEvent& e : events)
			if(e.kind == "promote")
				return e.text;
		return String();
	}

	void Jsonize(JsonIO& json) {
		json("id", id)("created", created)("author", author)("title", title)
		   ("body", body)("scope", scope)("events", events);
	}
};

class PeekStore {
public:
	static String DefaultPath();    // peeks.jsonl beside the shared session catalog
	static String ZoneMirrorPath(); // /srv/zone/shared/peeks.jsonl
	explicit PeekStore(const String& path);

	// Appends ONE full-revision line (a new note or a revised earlier one).
	// Fills id/created when unset, stamps event clocks, and -- for zone-scoped
	// notes -- mirrors the same line to the zone share best-effort (an
	// unwritable share silently stays local; the HOME store stays authoritative).
	bool Append(PeekNote& note, String& error);
	// Full replay folded by id (last line wins); junk lines skip like the board's.
	Vector<PeekNote> ReadAll(String& error) const;

	const String& GetPath() const { return path_; }

private:
	String path_;
};

// Worker-side reader (pending + answered peeks, folded status): the default
// prompt tells agents to check this at turn start, so operator steerings land
// without a push bus. Identity-free: nothing here speaks FOR anyone.
class ListPeeksTool : public Tool {
public:
	virtual String GetName() const override { return "list_peeks"; }
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};

// Worker-side answerer: appends an answer event to one peek. The answer NEVER
// enters the peer's transcript -- it waits there until the operator promotes
// the note into a real conversation. The answering identity is ALWAYS the
// dispatching session's id (SetSessionContext pinning, mailbox invariant).
class PeekAnswerTool : public Tool {
public:
	virtual String GetName() const override { return "peek_answer"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
	void SetSessionContext(const ToolSessionContext& ctx) override { session_ctx = ctx; }
	ToolSessionContext session_ctx;
};

#endif