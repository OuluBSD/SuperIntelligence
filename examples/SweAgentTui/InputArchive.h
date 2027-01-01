#ifndef _SweAgentTui_InputArchive_h_
#define _SweAgentTui_InputArchive_h_

#include <Core/Core.h>

namespace Upp {

// MyAgentInputs backup (Seppo, 2027-01-01): every prompt the OPERATOR sends through the
// composer lands in ~/Documents/MyAgentInputs/ as a personal record of what was asked of the
// agents, with a deterministic digest of what happened between the turns. Feeder/peer messages
// never pass the composer, so they stay out automatically. This is a TUI-local concern: the
// daemon knows nothing about it, and a write failure must never take the frontend down --
// callers surface errors as a toast once.
//
// Output pairs, one per day:
//   YYYY-MM-DD.md    human-readable: "## HH:MM -- <thread>", the verbatim prompt as a
//                    blockquote, then "**Between turns:** <digest>"
//   YYYY-MM-DD.jsonl mining sidecar: one object per entry, same fields plus the dedup key
// The dedup key (session id + the turn's user-message id) persists in archived.keys, so
// restarting the frontend never double-writes an entry.

struct InputEntry : Moveable<InputEntry> {
	int    id = 0;         // store-assigned order id; the flush removes exactly these
	int64 at = 0;          // epoch seconds when the operator sent it
	String session_id;     // the thread it went to
	String session_name;   // the thread's title
	String workspace;      // the thread's workspace folder
	String text;           // the prompt, verbatim
};

// Everything deterministic the archive records about a finished turn -- pulled from the
// conversation's own metadata after the last user message, never from a model call.
struct InputDigest : Moveable<InputDigest> {
	Vector<String> tools;      // tool-call names of the turn, in order
	int            errors = 0; // assistant messages that ended with an error
	String         finish;     // the final finish reason
	int64          tokens_in = 0, tokens_out = 0;
	int64          duration_ms = 0;

	String Text() const { // the "**Between turns:**" line's payload
		String tool_text;
		for(const String& t : tools) {
			if(tool_text.GetCount())
				tool_text << ", ";
			tool_text << t;
		}
		if(tool_text.IsEmpty())
			tool_text = "-";
		return String("tools: ") + tool_text + " | errors: " + AsString(errors) +
		       " | finish: " + (finish.IsEmpty() ? String("-") : finish) +
		       " | tokens: in " + AsString(tokens_in) + " / out " + AsString(tokens_out) +
		       " | took " + AsString((duration_ms + 500) / 1000) + " s";
	}
};

class InputArchive {
public:
	InputArchive();                 // resolves the default directory below
	void SetDirectory(const String& dir); // tests point it at a temporary HOME
	String GetDirectory() const { return dir_; }
	static String DefaultDirectory();     // ~/Documents/MyAgentInputs

	// Queues a sent prompt; written on the next Flush of its thread.
	void Capture(const InputEntry& e);
	int  PendingCount() const { return pending_.GetCount(); }
	const Vector<InputEntry>& GetPending() const { return pending_; }

	// Writes every pending entry OF THIS THREAD that the persisted keys do not know yet,
	// appending the day's .md and .jsonl. Entries keep their place on failure (the caller
	// retries at the next turn end); a duplicate key is dropped silently. False + error only
	// for real IO problems.
	bool FlushThread(const String& session_id, int user_message_id, const InputDigest& digest,
	                 String& error);

private:
	String dir_;
	Vector<InputEntry> pending_;
	int next_id_ = 1;
	Vector<String> keys_;       // loaded lazily from archived.keys
	bool keys_loaded_ = false;
	bool LoadKeys(String& error);
};

// --test-input-archive: the archive writes, dedups and survives failures in a temporary
// HOME without ever touching a broker. Declared here, implemented beside the module.
bool RunInputArchiveTests();

}

#endif