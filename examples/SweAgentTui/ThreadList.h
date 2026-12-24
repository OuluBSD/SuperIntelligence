#ifndef _SweAgentTui_ThreadList_h_
#define _SweAgentTui_ThreadList_h_
#include <SweAgent/SweAgent.h>
#include "Popup.h"
#include "Picker.h"

namespace Upp {

// The noctium thread list: columns Thread#, State, Last Accessed, Last Modified,
// Created and Name. Each cell text starts with the column separator, so the
// table lines up cell for cell with the 104x54 captures.
enum { TC_NUMBER, TC_STATE, TC_ACCESSED, TC_MODIFIED, TC_CREATED, TC_NAME, TC_COUNT };

int    ThreadColumnCells(int column);          // 11, 11, 21, 21, 21; the name takes the rest (0)
// Below 100 cells (noctium's 104x54 layout keeps all), Last Accessed and Created are
// left out so that the name stays visible, e.g. at 80x25.
bool   ThreadColumnVisible(int column, int width_cells);
String ThreadCell(int column, const String& text);
String ThreadHeaderLine(int width_cells = 104);

// "Today 02:54pm", "Yesterday 02:54pm", "Dec 17 02:54pm" (this year), else
// "2025-12-17 02:54pm"; empty for 0. Local time.
String FormatThreadTime(int64 t, int64 now);

// The State column: the session list's status label in noctium's short words
// (idle, also after a completed turn, running, paused, waiting, failed, review), or "archived".
String ThreadStateWord(const String& status_label, bool archived);

struct ThreadRow : Moveable<ThreadRow> {
	String id;
	bool   archived = false;
	String cells[TC_COUNT];
	ThreadRow() = default;
	ThreadRow(const ThreadRow& o) : id(o.id), archived(o.archived) { for(int i = 0; i < TC_COUNT; i++) cells[i] = o.cells[i]; }
	ThreadRow& operator=(const ThreadRow& o) { id = o.id; archived = o.archived; for(int i = 0; i < TC_COUNT; i++) cells[i] = o.cells[i]; return *this; }
	bool operator==(const ThreadRow& o) const;
};

// Rows in catalog order. Thread# is the position in the whole catalog, so it does
// not change when threads are archived. Without search, archived threads are
// hidden; in search mode the rows are all threads (archived included, as in
// octium) whose name contains `query` (case-sensitive).
Vector<ThreadRow> BuildThreadRows(const Vector<AgentSessionInfo>& all,
                                  Function<String (const AgentSessionInfo&)> status_label,
                                  int64 now, bool search, const String& query);

// Footer hints as alternating label and key segments ("Nav:", "↑", "/", "↓", ...).
// Archive (or Unarchive for an archived selection) appears only when a thread is
// selected; search mode drops New and Search and ends with "Exit Search:ESC".
Vector<String> ThreadFooterSegments(bool search, bool has_selection, bool selection_archived);
String         JoinSegments(const Vector<String>& segments);

// Paints a pre-formatted cell with the table roles. The paper role covers only
// the text cells, as in noctium, where the header and the selected row end with
// the name; the rest of the cell keeps the default paper.
class ThreadCellDisplay : public Display {
public:
	void PaintBackground(Draw& w, const Rect& r, const Value& q, Color ink, Color paper, dword style) const override;
	void Paint(Draw& w, const Rect& r, const Value& q, Color ink, Color paper, dword style) const override;
};

// The column header row above the table.
class ThreadHeader : public Ctrl {
public:
	ThreadHeader() { NoWantFocus(); IgnoreMouse(); }
	void Paint(Draw& w) override;
};

// ArrayCtrl with the six columns, one cell per character, no grid, no header
// (ThreadHeader draws it) and the terminal's default paper below the rows.
class ThreadTable : public ArrayCtrl {
	Vector<ThreadRow> rows_;
	void SetTabPixels(int i, int px);
public:
	ThreadTable();
	void Paint(Draw& w) override;
	void Layout() override;
	// Replaces the rows, keeping the cursor on `keep_id` if it is still listed
	// (otherwise on the same index, clamped). Returns false if nothing changed.
	bool SetRows(const Vector<ThreadRow>& rows, const String& keep_id);
	String SelectedId() const;
	bool   SelectedArchived() const;
	int    RowCount() const { return rows_.GetCount(); }
	const ThreadRow& Row(int i) const { return rows_[i]; }
};

// Popups of the thread list (Popup.h boxes; sizes match the captures).
PopupSpec NewThreadSpec();
PopupSpec SearchThreadsSpec();
PopupSpec FirstThreadSpec();
PopupSpec ConfigurationSpec();

// ---- Session list actions (Task50): delete, move, the sessions picker ----

// 'd': "Delete thread "<name>"?" with "Yes, delete it" and "No, keep it (ESC)", No focused.
PopupSpec DeleteThreadSpec(const String& name);
// 'm': the workspace folders to move a thread to: `current` (its workspace) first, then the other
// existing folders of `all` (each thread's workspace), `repo` and `cwd`, sorted, each once.
Vector<String> MoveTargets(const Vector<AgentSessionInfo>& all, const String& current, const String& repo,
                           const String& cwd);
// The folders as rows, the current one with "*" (a picker theme marks it), then "Another folder...".
PopupSpec MoveThreadSpec(const String& name, const Vector<String>& targets);
PopupSpec MoveFolderSpec(); // "Enter the path of a folder (ESC to cancel):"
// A thread's workspace as the user sees it: the linked folder, else where it is stored.
String ThreadWorkspace(const AgentSessionInfo& info);

// The day heading of the sessions picker: "Today", "Yesterday", "Dec 17", "2025-12-17".
String SessionDayLabel(int64 t, int64 now);
// The sessions picker (themes with picker_panels; kilo's ctrl+x l, 154008.419): the threads that
// are not archived, newest first, under their day; "●" on `current` (the open thread); the
// selection on `focus`; "running" after a busy one. Item values index `all`. Actions: ctrl+d
// deletes (a second ctrl+d confirms), ctrl+r renames.
// Task51 (kilo's pin/unpin and worktree scope): pinned threads come first under "Pinned"; ctrl+f
// pins or unpins the selected one. With a `scope` folder only the threads stored in or linked
// to it are listed (and the open, focused and pinned ones), titled "Threads (this workspace)";
// an empty scope lists all, "Threads (all workspaces)". ctrl+a switches (SESSION_SCOPE, also
// with nothing selected).
// Since the thread list became this picker alone: ctrl+e archives or unarchives the selected
// one (SESSION_ARCHIVE), and typing filters -- the archived threads stay listed only while a
// query is typed, under "Archived", as the old list's search mode showed them.
// The project tag: every thread carries at most one (AgentSessionInfo::project, SetProject);
// ctrl+t sets or clears the selected one (SESSION_TAG), a tagged row shows "#project" as its
// detail, and typing "#name" filters the list to the threads whose project starts with it
// (the title names the filter; text after the token still searches the names).
enum { SESSION_DELETE = 1, SESSION_RENAME = 2, SESSION_PIN = 3, SESSION_SCOPE = 4, SESSION_ARCHIVE = 5,
       SESSION_TAG = 6 };
PickerSpec SessionsPickerSpec(const Vector<AgentSessionInfo>& all, const String& current, const String& focus,
                              int64 now, const String& scope = String());
// A thread belongs to `folder`: it is stored there or linked to it.
bool       ThreadInWorkspace(const AgentSessionInfo& info, const String& folder);

// The id of the nth pinned thread in pin order (kilo's ctrl+x N quick switch); empty when fewer
// than n threads are pinned. Older catalogs without an order list after the ordered ones.
String     PinnedSlotId(const Vector<AgentSessionInfo>& all, int slot);

bool RunThreadListTests();
bool RunSessionActionTests();

}

#endif
