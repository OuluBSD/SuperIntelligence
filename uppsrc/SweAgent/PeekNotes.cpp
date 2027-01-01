#include "SweAgent.h"
#include "PeekNotes.h"
#include <ctime>

NAMESPACE_UPP

static int64 sPeekEpoch()
{
	return (int64)time(nullptr);
}

// ---- store ------------------------------------------------------------------------------

String PeekStore::DefaultPath()
{
	// Test/isolation override first (the SWEAGENT_SETTINGS idiom): ConfigFile walks UP from
	// the executable folder to a writable .config and ignores $HOME, so a temporary-HOME test
	// cannot otherwise steer the store.
	String override_path = GetEnv("SWEAGENT_PEEKS");
	if(!override_path.IsEmpty())
		return override_path;
	// PIN THE PACKAGE NAME: plain ConfigFile("peeks.jsonl") resolves through each
	// process's OWN app name, so the daemon binary would open u++/SweAgentBrokerHost/
	// while the frontend reads u++/SweAgentTui/ -- splitting agent answers away from
	// the operator's view. Both sides must agree on one journal beside the catalog.
	String dir = AppendFileName(GetUserConfigDir(nullptr), GetConfigGroup());
	return AppendFileName(AppendFileName(dir, "SweAgentTui"), "peeks.jsonl");
}

String PeekStore::ZoneMirrorPath()
{
	return "/srv/zone/shared/peeks.jsonl";
}

PeekStore::PeekStore(const String& path)
	: path_(path)
{
}

bool PeekStore::Append(PeekNote& note, String& error)
{
	error.Clear();
	if(note.id.IsEmpty())
		note.id = SessionStore::GenerateId();
	if(note.created <= 0)
		note.created = sPeekEpoch();
	for(int i = 0; i < note.events.GetCount(); i++)
		if(note.events[i].at <= 0)
			note.events[i].at = sPeekEpoch();
	if(!DirectoryExists(GetFileFolder(path_)))
		RealizeDirectory(GetFileFolder(path_));
	FILE* f = fopen(~path_, "ab"); // same append discipline as the mailbox and the board
	if(!f) {
		error = "cannot open the peek store " + path_;
		return false;
	}
	String payload = AsJSON(StoreAsJsonValue(note));
	payload.Cat("\n");
	const char* data = ~payload;
	size_t want = payload.GetCount();
	size_t done = fwrite(data, 1, want, f);
	fclose(f);
	if(done != want) {
		error = "the peek journal write was short";
		return false;
	}
	// Zone scope mirrors BEST-EFFORT to the shared file; an unwritable share
	// silently stays HOME-local. Reads always fold from the HOME store only,
	// so the mirror can never fork the fold.
	if(note.scope == "zone") {
		String zone_dir = GetFileFolder(ZoneMirrorPath());
		if(DirectoryExists(zone_dir)) {
			FILE* z = fopen(~ZoneMirrorPath(), "ab");
			if(z) {
				fwrite(data, 1, want, z);
				fclose(z);
			}
		}
	}
	return true;
}

Vector<PeekNote> PeekStore::ReadAll(String& error) const
{
	error.Clear();
	Vector<PeekNote> out;
	String text = LoadFile(path_);
	if(text.IsVoid())
		return out; // no journal yet = empty store, not an error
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
		PeekNote note;
		try {
			LoadFromJsonValue(note, parsed);
		}
		catch(...) {
			continue;
		}
		bool replaced = false;
		for(int i = 0; i < out.GetCount(); i++) {
			if(out[i].id == note.id) {
				out[i] = pick(note); // last revision wins (fold rule)
				replaced = true;
				break;
			}
		}
		if(!replaced)
			out.Add(pick(note));
	}
	return out;
}

// ---- tools --------------------------------------------------------------------------------

String ListPeeksTool::GetDescription() const {
	return "List the operator's peek notes -- speculative steering threads dropped while a turn "
	       "runs. Every note folds to a status: 'pending' (no answer yet), 'answered' (a worker "
	       "answered via peek_answer; the answer waits there, outside every transcript) or "
	       "'promoted' (the operator turned it into a real conversation at turn end). Read-only; "
	       "check pending peeks at the start of your turn.";
}

ValueMap ListPeeksTool::GetParametersSchema() const {
	ValueMap schema;
	schema.Add("type", "object");
	ValueMap properties;
	schema.Add("properties", properties);
	return schema;
}

Value ListPeeksTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	PeekStore store(PeekStore::DefaultPath());
	String error;
	Vector<PeekNote> notes = store.ReadAll(error);
	if(!error.IsEmpty())
		return "Error: " + error + ".";
	if(notes.IsEmpty())
		return "No peek notes in the store.";
	String out = String();
	for(const PeekNote& n : notes) {
		String answer = n.LastAnswer();
		out += String(n.id) + " [" + n.Status() + "] (" + n.scope + ") \"" + n.title + "\"\n"
		     + "  body: " + n.body + "\n";
		if(!answer.IsEmpty())
			out += "  last answer: " + answer + "\n";
	}
	out += String("Use peek_answer(id, text) to answer a pending note; answers reach the "
	              "operator, who may promote one into a new conversation.");
	return out;
}

Vector<String> PeekAnswerTool::GetAliases() const {
	Vector<String> a;
	a.Add("peek_reply");
	return a;
}

String PeekAnswerTool::GetDescription() const {
	return "Answer one peek note (an operator's speculative steering thread). Parameters: id "
	       "(string, required: the note's id from list_peeks), text (string, required: the "
	       "answer). The answer NEVER enters any transcript -- it rides on the note until the "
	       "operator promotes the note into a real conversation, possibly seeded with your "
	       "answer. Your answering identity is pinned to this session's own id automatically.";
}

ValueMap PeekAnswerTool::GetParametersSchema() const {
	ValueMap properties;
	ValueMap id_p;
	id_p.Add("type", "string");
	id_p.Add("description", "The peek note's id.");
	properties.Add("id", id_p);
	ValueMap text_p;
	text_p.Add("type", "string");
	text_p.Add("description", "The answer payload.");
	properties.Add("text", text_p);
	ValueArray required;
	required.Add("id");
	required.Add("text");
	ValueMap schema;
	schema.Add("type", "object");
	schema.Add("properties", properties);
	schema.Add("required", required);
	return schema;
}

Value PeekAnswerTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	// The answerer is ALWAYS the dispatching session's id: no parameter speaks
	// for another identity -- same pinning invariant as the swarm mailbox.
	String by = TrimBoth(session_ctx.session_id);
	if(by.IsEmpty())
		return "Error: this session has no id; peek answers need a dispatched session.";
	String id = TrimBoth(AsString(args["id"]));
	if(id.IsEmpty())
		return "Error: missing required parameter 'id'.";
	String text = AsString(args["text"]);
	if(TrimBoth(text).IsEmpty())
		return "Error: missing required parameter 'text'.";
	PeekStore store(PeekStore::DefaultPath());
	String error;
	Vector<PeekNote> notes = store.ReadAll(error);
	if(!error.IsEmpty())
		return "Error: " + error + ".";
	bool found = false;
	for(int i = 0; i < notes.GetCount(); i++) {
		if(notes[i].id == id) {
			if(notes[i].Status() == "promoted") {
				found = true;
				break; // fall through to the promoted verdict below
			}
			PeekEvent e;
			e.kind = "answer";
			e.by = by;
			e.text = text;
			notes[i].events.Add(e);
			if(!store.Append(notes[i], error))
				return "Error: " + error + ".";
			found = true;
			return Format("Answered peek '%s' as %s; the operator sees it at turn end.", ~id, ~by);
		}
	}
	if(!found)
		return "Error: no peek note with id '" + id + "'.";
	return "Error: peek '" + id + "' is already promoted; its steering moved into a conversation.";
}

END_UPP_NAMESPACE