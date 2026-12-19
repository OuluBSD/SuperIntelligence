#ifndef _SweAgentTui_ThreadList_h_
#define _SweAgentTui_ThreadList_h_
#include <SweAgent/SweAgent.h>
#include "Popup.h"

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
// (idle, running, paused, waiting, done, failed, review), or "archived".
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
PopupSpec NotAvailableSpec(const String& what);

bool RunThreadListTests();

}

#endif
