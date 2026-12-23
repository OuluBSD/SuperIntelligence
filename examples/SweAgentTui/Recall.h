#ifndef _SweAgentTui_Recall_h_
#define _SweAgentTui_Recall_h_
#include "Picker.h"

namespace Upp {

// Task51 (kilo's prompt history, prompt stash and frecency; reimplemented): what the composer
// recalls. Three files next to the SweAgent settings (~/.sweagent, or the folder of
// SWEAGENT_SETTINGS), one JSON object a line, so a broken line costs only itself:
//   prompt-history.jsonl  {"thread":id,"text":...,"shell":true?}  the last 50 prompts of each thread
//   prompt-stash.jsonl    {"text":...,"time":t,"thread":id}       at most 50 stashed drafts, oldest first
//   frecency.jsonl        {"key":...,"count":n,"last":t}          later lines win; at most 1000 keys
// A missing file is empty; lines with unknown keys or a missing optional key load. The store
// rewrites a file whole when it dropped lines (broken or over the limit), else appends.

// The stores' clock in seconds (the replays' fake clock); default time(nullptr).
void   SetRecallClock(Function<int64 ()> clock);
int64  RecallNow();
// The folder of the three files: the folder of AuthStore::GetSettingsPath().
String RecallFolder();

struct PromptEntry : Moveable<PromptEntry> {
	String thread;
	String text;
	bool   shell = false; // a '!' shell command
};

struct StashEntry : Moveable<StashEntry> {
	String text;
	int64  time = 0;
	String thread; // where it was stashed (informational)
};

class RecallStore {
	String              folder_;
	Vector<PromptEntry> history_;
	Vector<StashEntry>  stash_;
	VectorMap<String, Tuple<int, int64>> frecency_; // key -> count, last use

	String Path(const char *name) const { return AppendFileName(folder_, name); }
	void   SaveHistory() const;
	void   SaveStash() const;
	void   SaveFrecency() const;

public:
	enum { MAX_HISTORY = 50, MAX_STASH = 50, MAX_FRECENCY = 1000 };

	// Reads the three files of `folder` (RecallFolder() if empty).
	void   Load(const String& folder = String());
	const String& Folder() const { return folder_; }

	// Prompt history: a sent prompt or shell command; the same text right after itself is kept once.
	void   AddPrompt(const String& thread, const String& text, bool shell);
	// The thread's prompts, oldest first; `shell` false leaves the shell commands out.
	Vector<PromptEntry> Prompts(const String& thread, bool shell = true) const;
	void   ForgetThread(const String& thread); // a deleted thread

	// Stash, oldest first.
	const Vector<StashEntry>& Stash() const { return stash_; }
	void   Push(const String& text, const String& thread);
	bool   Pop(StashEntry& entry);   // the newest one
	bool   Take(int i, StashEntry& entry); // restores entry i: it leaves the stash
	void   Remove(int i);

	// Frecency: Touch counts a use now; Score is uses / (1 + days since the last one).
	void   Touch(const String& key);
	double Score(const String& key, int64 now) const;
	int    Uses(const String& key) const;
	// The keys starting with `prefix`, best first (ties: the newer use first), at most `max`.
	Vector<String> Top(const String& prefix, int max, int64 now) const;
};

// The store of RecallFolder(), loaded on first use and again when that folder changes (tests
// and the start flow switch HOME or SWEAGENT_SETTINGS).
RecallStore& Recall();

// Browsing the prompt history with Up and Down in the composer (kilo's history.move): Up
// starts only from an empty composer and goes on while it still shows the recalled prompt
// unchanged; Down goes back towards the newest, then to the empty composer.
struct HistoryBrowse : Moveable<HistoryBrowse> {
	int    back = 0; // 0 = the composer's own (empty) text; n = the n-th newest prompt
	String shown;    // the text the last step put in the composer
	// dir -1 = Up (older), +1 = Down (newer). False: no step (the key moves the caret).
	bool   Step(const Vector<PromptEntry>& list, int dir, const String& text, PromptEntry& out);
	void   Reset() { back = 0; shown.Clear(); }
};

// "just now", "5m ago", "3h ago", "2d ago", then "2026-12-14".
String RecallAge(int64 t, int64 now);
// The first line of a draft, trimmed, at most `cells` characters ("…" when cut).
String StashPreview(const String& text, int cells = 50);
int    TextLines(const String& text);

// The stash list (newest first; item values index Recall().Stash()). Picker themes: kilo's
// Stash dialog: the preview, its age, "~N lines" right-aligned, ctrl+d twice deletes. Other
// themes: a popup list "<preview>  (<age>)"; its row r is stash entry StashPopupEntry(r).
enum { STASH_DELETE = 1 };
PickerSpec StashPickerSpec(const Vector<StashEntry>& stash, int64 now);
PopupSpec  StashPopupSpec(const Vector<StashEntry>& stash, int64 now);
int        StashPopupEntry(const Vector<StashEntry>& stash, int row);

// Frecency keys of the pickers: "model:<name>" for the model chooser, "command:<title>" for the
// command palette and slash commands.
String ModelRecallKey(const String& model);
// Up to `max` "Recent" copies (PickerItem::browse) of the items whose `key(item)` was used,
// best first, put before the others; their section is "Recent".
void   AddRecentSection(PickerSpec& spec, Function<String (const PickerItem&)> key, int max = 3);

bool RunRecallTests();

}

#endif
