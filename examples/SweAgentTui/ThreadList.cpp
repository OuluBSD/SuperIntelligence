#include <CtrlLib/CtrlLib.h>
#include "ThreadList.h"
#include <time.h>

namespace Upp {

static const int s_column_cells[TC_COUNT] = { 11, 11, 21, 21, 21, 0 };

int ThreadColumnCells(int column)
{
	return column >= 0 && column < TC_COUNT ? s_column_cells[column] : 0;
}

static int ListCells(const String& utf8)
{
	return ToUnicode(utf8, CHARSET_UTF8).GetCount();
}

static String FitCells(const String& utf8, int cells)
{
	WString w = ToUnicode(utf8, CHARSET_UTF8);
	return w.GetCount() > cells ? FromUnicode(w.Left(cells), CHARSET_UTF8) : utf8;
}

String ThreadCell(int column, const String& text)
{
	// "│" + " " + right-aligned text + " "; the name is left-aligned after "│ ".
	int cells = ThreadColumnCells(column);
	if(cells == 0)
		return "│ " + text;
	int inner = cells - 3;
	String t = FitCells(text, inner);
	return "│ " + String(' ', inner - ListCells(t)) + t + " ";
}

bool ThreadColumnVisible(int column, int width_cells)
{
	return width_cells >= 100 || (column != TC_ACCESSED && column != TC_CREATED);
}

String ThreadHeaderLine(int width_cells)
{
	const char *titles[TC_COUNT] = { "Thread#", "State", "Last Accessed", "Last Modified", "Created", "Name" };
	String line;
	for(int i = 0; i < TC_COUNT; i++)
		if(ThreadColumnVisible(i, width_cells))
			line << ThreadCell(i, titles[i]);
	return line;
}

static bool LocalTm(int64 t, struct tm& out)
{
	time_t tt = (time_t)t;
#ifdef PLATFORM_POSIX
	return localtime_r(&tt, &out) != nullptr;
#else
	struct tm *p = localtime(&tt);
	if(!p) return false;
	out = *p;
	return true;
#endif
}

String FormatThreadTime(int64 t, int64 now)
{
	struct tm a, b;
	if(t <= 0 || !LocalTm(t, a) || !LocalTm(now, b))
		return String();
	int hour = a.tm_hour % 12;
	String clock = Format("%02d:%02d%s", hour ? hour : 12, a.tm_min, a.tm_hour < 12 ? "am" : "pm");
	auto same_day = [](const struct tm& x, const struct tm& y) {
		return x.tm_year == y.tm_year && x.tm_mon == y.tm_mon && x.tm_mday == y.tm_mday;
	};
	if(same_day(a, b))
		return "Today " + clock;
	struct tm y = b;
	y.tm_mday -= 1;
	y.tm_isdst = -1;
	time_t yt = mktime(&y);
	struct tm yesterday;
	if(yt != (time_t)-1 && LocalTm(yt, yesterday) && same_day(a, yesterday))
		return "Yesterday " + clock;
	static const char *months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
	                                "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
	if(a.tm_year == b.tm_year)
		return Format("%s %d ", months[minmax(a.tm_mon, 0, 11)], a.tm_mday) + clock;
	return Format("%04d-%02d-%02d ", a.tm_year + 1900, a.tm_mon + 1, a.tm_mday) + clock;
}

String ThreadStateWord(const String& label, bool archived)
{
	if(archived) return "archived";
	if(label == "ready") return "idle";
	if(label == "completed") return "idle"; // as in noctium after a turn (150412.713)
	if(label == "needs review") return "review";
	if(label == "rate limited") return "limited";
	if(label.StartsWith("paused,")) return "waiting";
	return FitCells(label, 8);
}

bool ThreadRow::operator==(const ThreadRow& o) const
{
	if(id != o.id || archived != o.archived)
		return false;
	for(int i = 0; i < TC_COUNT; i++)
		if(cells[i] != o.cells[i])
			return false;
	return true;
}

Vector<ThreadRow> BuildThreadRows(const Vector<AgentSessionInfo>& all,
                                  Function<String (const AgentSessionInfo&)> status_label,
                                  int64 now, bool search, const String& query)
{
	Vector<ThreadRow> rows;
	for(int i = 0; i < all.GetCount(); i++) {
		const AgentSessionInfo& info = all[i];
		if(search ? info.name.Find(query) < 0 : info.archived)
			continue;
		// Catalogs written before accessed/modified existed fall back to updated/created.
		int64 modified = info.modified ? info.modified : info.updated ? info.updated : info.created;
		int64 accessed = info.accessed ? info.accessed : modified;
		ThreadRow& r = rows.Add();
		r.id = info.id;
		r.archived = info.archived;
		r.cells[TC_NUMBER] = ThreadCell(TC_NUMBER, AsString(i + 1));
		r.cells[TC_STATE] = ThreadCell(TC_STATE, ThreadStateWord(status_label ? status_label(info) : info.status,
		                                                         info.archived));
		r.cells[TC_ACCESSED] = ThreadCell(TC_ACCESSED, FormatThreadTime(accessed, now));
		r.cells[TC_MODIFIED] = ThreadCell(TC_MODIFIED, FormatThreadTime(modified, now));
		r.cells[TC_CREATED] = ThreadCell(TC_CREATED, FormatThreadTime(info.created, now));
		r.cells[TC_NAME] = ThreadCell(TC_NAME, info.name);
	}
	return rows;
}

Vector<String> ThreadFooterSegments(bool search, bool has_selection, bool selection_archived)
{
	Vector<String> s;
	s << "Nav:" << "↑" << "/" << "↓" << "/" << "PgUp" << "/" << "PgDn" << "/" << "Home" << "/" << "End"
	  << " Select:" << "⏎";
	if(has_selection) {
		if(selection_archived) s << " Unarchive:" << "u";
		else s << " Archive:" << "a";
	}
	if(search)
		s << " Config:" << "c" << " Exit Search:" << "ESC";
	else
		s << " New:" << "n" << " Search:" << "/" << " Config:" << "c" << " Quit:" << "ESC";
	return s;
}

String JoinSegments(const Vector<String>& segments)
{
	String out;
	for(const String& s : segments)
		out << s;
	return out;
}

// Paints `text` at the origin of the current offset: default paper over `sz`, the
// paper role behind the text cells only, then the text with the text role.
static void PaintRoleText(Draw& w, Size sz, const WString& text, const ThemeRole& paper, const ThemeRole& ink)
{
	Size cs = CellSize();
	int tw = min(sz.cx, text.GetCount() * cs.cx);
	PaintDefaultPaper(w, sz);
	if(!IsNull(paper.color))
		w.DrawRect(0, 0, tw, sz.cy, paper.Ink(Null));
	w.DrawText(0, 0, text, ink.Apply(Monospace()), ink.Ink(SColorText()));
	ApplyRoleInk(w, Size(tw, sz.cy), ink);
}

void ThreadCellDisplay::PaintBackground(Draw& w, const Rect& r, const Value&, Color, Color, dword) const
{
	if(r.IsEmpty())
		return;
	w.Offset(r.TopLeft());
	PaintDefaultPaper(w, r.GetSize());
	w.End();
}

void ThreadCellDisplay::Paint(Draw& w, const Rect& r, const Value& q, Color, Color, dword style) const
{
	const Theme& t = ActiveTheme();
	bool cursor = style & CURSOR;
	w.Offset(r.TopLeft());
	PaintRoleText(w, r.GetSize(), ToUnicode(AsString(q), CHARSET_UTF8),
	              cursor ? t.table_cursor_bg : t.table_bg, cursor ? t.table_cursor_text : t.table_text);
	w.End();
}

void ThreadHeader::Paint(Draw& w)
{
	const Theme& t = ActiveTheme();
	int cells = GetSize().cx / max(1, CellSize().cx);
	PaintRoleText(w, GetSize(), ToUnicode(ThreadHeaderLine(cells), CHARSET_UTF8), t.table_header_bg, t.table_header_text);
}

static const ThreadCellDisplay& CellDisplay()
{
	static ThreadCellDisplay display;
	return display;
}

ThreadTable::ThreadTable()
{
	for(int i = 0; i < TC_COUNT; i++)
		AddColumn().SetDisplay(CellDisplay()).Margin(0);
	NoHeader();
	NoGrid();
	SetFrame(NullFrame());
	NoBackground();
	Transparent(false);
	HeaderObject().Absolute();
	AutoHideSb();
	SetLineCy(CellSize().cy);
}

void ThreadTable::Paint(Draw& w)
{
	PaintDefaultPaper(w, GetSize());
	ArrayCtrl::Paint(w);
}

void ThreadTable::SetTabPixels(int i, int px)
{
	// SetTabRatio scales by the layout zoom (Zxf) and truncates; undo the zoom
	// and add half a pixel so the column is exactly px wide.
	HeaderCtrl& h = HeaderObject();
	if(h.GetTabWidth(i) != px)
		h.SetTabRatio(i, InvZxf(px + 0.5));
}

void ThreadTable::Layout()
{
	ArrayCtrl::Layout();
	if(HeaderObject().GetCount() < TC_COUNT) // still adding columns
		return;
	// The whole control width, so the columns line up with ThreadHeader even
	// when the scroll bar takes the last cell.
	int cx = max(1, CellSize().cx), cells = GetRect().Width() / cx, fixed = 0;
	HeaderCtrl& h = HeaderObject();
	for(int i = 0; i < TC_NAME; i++) {
		bool visible = ThreadColumnVisible(i, cells);
		if(h.IsTabVisible(i) != visible)
			h.ShowTab(i, visible);
		if(visible) {
			SetTabPixels(i, ThreadColumnCells(i) * cx);
			fixed += ThreadColumnCells(i);
		}
	}
	int name = max(cx, GetSize().cx - fixed * cx);
	SetTabPixels(TC_NAME, name);
}

bool ThreadTable::SetRows(const Vector<ThreadRow>& rows, const String& keep_id)
{
	bool same = rows.GetCount() == rows_.GetCount();
	for(int i = 0; same && i < rows.GetCount(); i++)
		same = rows[i] == rows_[i];
	if(same)
		return false;
	int old = GetCursor();
	rows_ = clone(rows);
	SetCount(rows_.GetCount());
	for(int i = 0; i < rows_.GetCount(); i++)
		for(int c = 0; c < TC_COUNT; c++)
			Set(i, c, rows_[i].cells[c]);
	int at = -1;
	for(int i = 0; i < rows_.GetCount(); i++)
		if(rows_[i].id == keep_id)
			at = i;
	if(at < 0 && rows_.GetCount())
		at = minmax(old, 0, rows_.GetCount() - 1);
	if(at >= 0)
		SetCursor(at);
	else
		KillCursor();
	Refresh();
	return true;
}

String ThreadTable::SelectedId() const
{
	int i = GetCursor();
	return i >= 0 && i < rows_.GetCount() ? rows_[i].id : String();
}

bool ThreadTable::SelectedArchived() const
{
	int i = GetCursor();
	return i >= 0 && i < rows_.GetCount() && rows_[i].archived;
}

PopupSpec NewThreadSpec()
{
	PopupSpec s;
	s.id = "new-thread";
	s.message = "Enter new thread name (ESC to cancel):";
	s.input = true;
	s.masked = false;
	s.spare_rows = 1;
	return s;
}

PopupSpec SearchThreadsSpec()
{
	PopupSpec s;
	s.id = "search";
	s.message = "Search threads (case-sensitive, ESC to cancel):";
	s.input = true;
	s.masked = false;
	s.spare_rows = 1;
	return s;
}

PopupSpec FirstThreadSpec()
{
	PopupSpec s;
	s.id = "first-thread";
	s.message = "You've made your first thread.\n"
	            "\n"
	            "Tips:\n"
	            "- Enter opens the selected thread\n"
	            "- '/' searches threads\n"
	            "- 'a' archives a thread\n"
	            "- 'u' unarchives a thread";
	s.rows << "OK" << "Don't show again";
	return s;
}

PopupSpec ConfigurationSpec()
{
	PopupSpec s;
	s.id = "configuration";
	s.message = "Configuration:";
	s.rows << "LLM config" << "Preferences" << "Security" << "Back";
	s.min_width = 28; // the captured box is 28 cells wide inside
	return s;
}

// ---- Session list actions (Task50) ----

PopupSpec DeleteThreadSpec(const String& name)
{
	PopupSpec s;
	s.id = "delete-thread";
	s.message = "Delete thread \"" + name + "\"?\n"
	            "\n"
	            "Its conversation is deleted for good.";
	s.rows << "Yes, delete it" << "No, keep it (ESC)";
	s.focus = 1;
	return s;
}

String ThreadWorkspace(const AgentSessionInfo& info)
{
	return info.linked_workspace.GetCount() ? info.linked_workspace : info.workspace_dir;
}

Vector<String> MoveTargets(const Vector<AgentSessionInfo>& all, const String& current, const String& repo,
                           const String& cwd)
{
	Index<String> seen;
	Vector<String> others;
	auto add = [&](const String& folder) {
		String f = folder.GetCount() ? NormalizePath(folder) : String();
		if(f.IsEmpty() || f == NormalizePath(current) || seen.Find(f) >= 0 || !DirectoryExists(f)) return;
		seen.Add(f);
		others.Add(f);
	};
	for(const AgentSessionInfo& info : all)
		add(ThreadWorkspace(info));
	add(repo);
	add(cwd);
	Sort(others);
	Vector<String> out;
	if(current.GetCount()) out.Add(NormalizePath(current));
	out.Append(others);
	return out;
}

PopupSpec MoveThreadSpec(const String& name, const Vector<String>& targets)
{
	PopupSpec s;
	s.id = "move";
	s.message = "Move thread \"" + name + "\" to the workspace folder:";
	for(int i = 0; i < targets.GetCount(); i++)
		s.rows.Add(i ? targets[i] : targets[i] + "*");
	s.rows.Add("Another folder...");
	s.tall = true;
	return s;
}

PopupSpec MoveFolderSpec()
{
	PopupSpec s;
	s.id = "move-folder";
	s.message = "Enter the path of a folder (ESC to cancel):";
	s.input = true;
	s.masked = false;
	s.spare_rows = 1;
	s.min_width = 60;
	return s;
}

String SessionDayLabel(int64 t, int64 now)
{
	String text = FormatThreadTime(t, now); // "<day> hh:mmxm"
	int sp = text.ReverseFind(' ');
	return sp > 0 ? text.Left(sp) : text;
}

static String WorkspaceKey(const String& folder)
{
	String f = NormalizePath(folder);
	while(f.GetCount() > 1 && f.EndsWith("/")) f.Trim(f.GetCount() - 1);
	return f;
}

bool ThreadInWorkspace(const AgentSessionInfo& info, const String& folder)
{
	String f = WorkspaceKey(folder);
	return (info.workspace_dir.GetCount() && WorkspaceKey(info.workspace_dir) == f) ||
	       (info.linked_workspace.GetCount() && WorkspaceKey(info.linked_workspace) == f);
}

PickerSpec SessionsPickerSpec(const Vector<AgentSessionInfo>& all, const String& current, const String& focus,
                              int64 now, const String& scope)
{
	PickerSpec s;
	s.id = "sessions";
	s.title = scope.GetCount() ? "Threads (this workspace)" : "Threads (all workspaces)";
	s.placeholder = "Search  #name lists a project's threads";
	s.large = true;
	auto when = [&](int i) { return all[i].modified > 0 ? all[i].modified : all[i].updated; };
	// The archived threads no longer have the list's search mode to fall back on: they join the
	// picker as search-only rows under "Archived", listed while a query is typed.
	Vector<int> order, archived_order;
	for(int i = 0; i < all.GetCount(); i++) {
		const AgentSessionInfo& info = all[i];
		if(scope.GetCount() && !info.pinned && info.id != current && info.id != focus && !ThreadInWorkspace(info, scope))
			continue;
		(info.archived ? archived_order : order).Add(i);
	}
	StableSort(order, [&](int a, int b) {
		if(all[a].pinned != all[b].pinned) return all[a].pinned;
		// Both pinned: the pin order decides (kilo lists pins in the order they were pinned).
		if(all[a].pinned && all[a].pin_order != all[b].pin_order) return all[a].pin_order < all[b].pin_order;
		return when(a) > when(b);
	});
	StableSort(archived_order, [&](int a, int b) { return when(a) > when(b); });
	// Kilo numbers the first nine pins as quick-switch slots and shows the number in the row's
	// gutter. The numbering follows the pin order whatever the scope or query leaves visible.
	VectorMap<String, int> slot;
	for(int i : order) {
		const AgentSessionInfo& info = all[i];
		if(info.pinned && slot.GetCount() < 9 && slot.Find(info.id) < 0)
			slot.Add(info.id, slot.GetCount() + 1);
	}
	for(int i : order) {
		const AgentSessionInfo& info = all[i];
		bool busy = info.status == "running" || info.status == "queued";
		// A tagged thread shows its project as the detail ("#oulubsd"); a running one keeps "running".
		String detail = busy ? String("running") : info.project.IsEmpty() ? String() : String("#") + info.project;
		PickerItem& it = s.items.Add(PickerItem(info.name, detail,
		                                        info.pinned ? String("Pinned") : SessionDayLabel(when(i), now)));
		it.current = info.id == current;
		int at = slot.Find(info.id); // past the ninth pin there is no number
		it.pin_slot = info.pinned && at >= 0 ? slot[at] : 0;
		it.tag = info.project; // "#name" in the search filters by it
		it.value = i;
		if(info.id == focus) s.focus = s.items.GetCount() - 1;
	}
	for(int i : archived_order) {
		const AgentSessionInfo& info = all[i];
		PickerItem& it = s.items.Add(PickerItem(info.name, String("archived"), String("Archived")));
		it.search_only = true; // hidden until a query is typed, then filtered like any other row
		it.tag = info.project;
		it.value = i;
	}
	s.hints << "delete" << "ctrl+d" << "rename" << "ctrl+r" << "pin" << "ctrl+f" << "archive" << "ctrl+e"
	        << "tag" << "ctrl+t" << (scope.GetCount() ? "all" : "this workspace") << "ctrl+a";
	s.actions.Add(PickerAction(K_CTRL_D, SESSION_DELETE, "Press ctrl+d again to confirm"));
	s.actions.Add(PickerAction(K_CTRL_R, SESSION_RENAME));
	s.actions.Add(PickerAction(K_CTRL_F, SESSION_PIN));
	s.actions.Add(PickerAction(K_CTRL_A, SESSION_SCOPE, String(), true));
	s.actions.Add(PickerAction(K_CTRL_E, SESSION_ARCHIVE));
	s.actions.Add(PickerAction(K_CTRL_T, SESSION_TAG));
	return s;
}

String PinnedSlotId(const Vector<AgentSessionInfo>& all, int slot)
{
	if(slot < 1) return String();
	Vector<int> pinned;
	for(int i = 0; i < all.GetCount(); i++)
		if(all[i].pinned) pinned.Add(i);
	StableSort(pinned, [&](int a, int b) {
		if(all[a].pin_order == 0 || all[b].pin_order == 0)
			return all[a].pin_order != 0 && all[b].pin_order == 0; // older catalogs (no order) list last
		return all[a].pin_order < all[b].pin_order;
	});
	return slot <= pinned.GetCount() ? all[pinned[slot - 1]].id : String();
}

// ---- tests (run from --test-sessions) ----

static bool ListExpect(bool condition, const char *message)
{
	if(!condition)
		Cerr() << "FAIL: " << message << "\n";
	return condition;
}

static void SetTz(const char *tz)
{
#ifdef PLATFORM_POSIX
	if(tz) setenv("TZ", tz, 1); else unsetenv("TZ");
	tzset();
#endif
}

bool RunThreadListTests()
{
	bool ok = true;
	// Exact strings of the noctium captures (145318.288, 145524.576, 150948.171).
	ok &= ListExpect(ThreadHeaderLine(80) == "│  Thread# │    State │      Last Modified │ Name",
	             "an 80-cell header leaves out Last Accessed and Created");
	ok &= ListExpect(ThreadHeaderLine() ==
	             "│  Thread# │    State │      Last Accessed │      Last Modified │            Created │ Name",
	             "thread header matches the capture");
	ok &= ListExpect(JoinSegments(ThreadFooterSegments(false, false, false)) ==
	             "Nav:↑/↓/PgUp/PgDn/Home/End Select:⏎ New:n Search:/ Config:c Quit:ESC",
	             "empty-list footer matches the capture");
	ok &= ListExpect(JoinSegments(ThreadFooterSegments(false, true, false)) ==
	             "Nav:↑/↓/PgUp/PgDn/Home/End Select:⏎ Archive:a New:n Search:/ Config:c Quit:ESC",
	             "footer with a thread adds Archive:a");
	ok &= ListExpect(JoinSegments(ThreadFooterSegments(true, true, false)) ==
	             "Nav:↑/↓/PgUp/PgDn/Home/End Select:⏎ Archive:a Config:c Exit Search:ESC",
	             "search-mode footer matches the capture");
	ok &= ListExpect(JoinSegments(ThreadFooterSegments(true, true, true)).Find(" Unarchive:u ") >= 0,
	             "an archived selection offers Unarchive:u");

	String old_tz = GetEnv("TZ");
	SetTz("UTC");
	const int64 now = 1797692040; // 2026-12-19 14:54:00 UTC
	ok &= ListExpect(FormatThreadTime(now, now) == "Today 02:54pm", "same day: Today 02:54pm");
	ok &= ListExpect(FormatThreadTime(now - 14 * 3600 - 54 * 60 + 5 * 60, now) == "Today 12:05am", "midnight hour is 12am");
	ok &= ListExpect(FormatThreadTime(now - 24 * 3600, now) == "Yesterday 02:54pm", "previous day: Yesterday");
	ok &= ListExpect(FormatThreadTime(now - 2 * 24 * 3600 + 3600, now) == "Dec 17 03:54pm", "this year: month and day");
	ok &= ListExpect(FormatThreadTime(now - 400LL * 24 * 3600, now) == "2025-11-14 02:54pm", "older: ISO date");
	ok &= ListExpect(FormatThreadTime(0, now).IsEmpty(), "no timestamp: empty");

	Vector<AgentSessionInfo> all;
	const char *names[] = { "testi", "Test two", "other" };
	for(int i = 0; i < 3; i++) {
		AgentSessionInfo& info = all.Add();
		info.id = AsString(i);
		info.name = names[i];
		info.status = "ready";
		info.created = info.modified = info.accessed = now;
	}
	all[1].archived = true;
	all[2].modified = 0; // an older catalog
	all[2].updated = now - 60;
	all[2].accessed = 0;
	auto label = [](const AgentSessionInfo& info) { return info.status; };
	Vector<ThreadRow> rows = BuildThreadRows(all, label, now, false, String());
	String line = rows.GetCount() ? rows[0].cells[0] + rows[0].cells[1] + rows[0].cells[2] + rows[0].cells[3] +
	                                rows[0].cells[4] + rows[0].cells[5] : String();
	ok &= ListExpect(line == "│        1 │     idle │      Today 02:54pm │      Today 02:54pm │      Today 02:54pm │ testi",
	             "a thread row matches the capture");
	ok &= ListExpect(rows.GetCount() == 2 && rows[1].cells[TC_NUMBER] == ThreadCell(TC_NUMBER, "3"),
	             "archived threads are hidden and Thread# keeps catalog positions");
	ok &= ListExpect(rows.GetCount() == 2 && rows[1].cells[TC_MODIFIED] == ThreadCell(TC_MODIFIED, "Today 02:53pm") &&
	             rows[1].cells[TC_ACCESSED] == rows[1].cells[TC_MODIFIED],
	             "missing modified/accessed fall back to updated");
	rows = BuildThreadRows(all, label, now, true, "est");
	ok &= ListExpect(rows.GetCount() == 2 && rows[0].id == "0" && rows[1].id == "1" && rows[1].archived &&
	             rows[1].cells[TC_STATE] == ThreadCell(TC_STATE, "archived"),
	             "search matches substrings, includes archived threads");
	ok &= ListExpect(BuildThreadRows(all, label, now, true, "test").GetCount() == 1,
	             "search is case-sensitive");
	ok &= ListExpect(ThreadStateWord("completed", false) == "idle" && ThreadStateWord("paused, 2 waiting", false) == "waiting" &&
	             ThreadStateWord("running", false) == "running" && ThreadStateWord("failed", false) == "failed",
	             "status labels map to short state words");
	SetTz(old_tz.IsEmpty() ? nullptr : ~old_tz);

	Size pane(104, 54);
	auto at = [&](const PopupSpec& s) { Size b = PopupBoxCells(s); return Rect(Point((pane.cx - b.cx) / 2, (pane.cy - b.cy) / 2), b); };
	ok &= ListExpect(at(NewThreadSpec()) == RectC(32, 24, 40, 5), "name popup is 40x5 at (32,24)");
	ok &= ListExpect(at(SearchThreadsSpec()) == RectC(27, 24, 49, 5), "search popup is 49x5 at (27,24)");
	ok &= ListExpect(at(FirstThreadSpec()) == RectC(34, 21, 35, 12), "first-thread popup is 35x12 at (34,21)");
	ok &= ListExpect(at(ConfigurationSpec()) == RectC(37, 23, 30, 8), "configuration popup is 30x8 at (37,23)");
	if(ok)
		Cout() << "THREAD_LIST_TEST_PASS\n";
	return ok;
}

// --test-session-actions (Task50): the delete and move popups, the move targets, the sessions
// picker and its kilo form; the runtime side is SweAgentDemo test 52.
bool RunSessionActionTests()
{
	bool ok = true;
	String old_tz = GetEnv("TZ");
	SetTz("UTC");
	const int64 now = 1797692040; // 2026-12-19 14:54:00 UTC
	ok &= ListExpect(SessionDayLabel(now, now) == "Today" && SessionDayLabel(now - 86400, now) == "Yesterday" &&
	                 SessionDayLabel(now - 2 * 86400, now) == "Dec 17" &&
	                 SessionDayLabel(now - 400LL * 86400, now) == "2025-11-14" && SessionDayLabel(0, now).IsEmpty(),
	                 "day labels: Today, Yesterday, Dec 17, 2025-11-14");
	// The delete question: No is focused, so Enter right after 'd' keeps the thread.
	PopupSpec del = DeleteThreadSpec("alpha");
	ok &= ListExpect(del.message == "Delete thread \"alpha\"?\n\nIts conversation is deleted for good." &&
	                 del.rows.GetCount() == 2 && del.rows[0] == "Yes, delete it" && del.focus == 1,
	                 "delete popup: the question, Yes and No, No focused");
	Size pane(104, 54);
	Size box = PopupBoxCells(del);
	ok &= ListExpect(box.cx < pane.cx && box.cy == 2 + 3 + 1 + 2, "the delete popup fits: message, blank, two rows");
	// Move targets: the thread's workspace first; every other existing folder once, sorted.
	String root = AppendFileName(GetTempPath(), "sweagenttui-move-targets-" + AsString(Random()));
	String a = AppendFileName(root, "a"), b = AppendFileName(root, "b"), c = AppendFileName(root, "c");
	RealizeDirectory(a); RealizeDirectory(b); RealizeDirectory(c);
	Vector<AgentSessionInfo> all;
	const char *names[] = { "alpha", "beta", "gamma", "delta" };
	for(int i = 0; i < 4; i++) {
		AgentSessionInfo& info = all.Add();
		info.id = AsString(i);
		info.name = names[i];
		info.status = "ready";
		info.workspace_dir = b;
		info.created = info.modified = info.updated = now - 10 * i;
	}
	all[1].linked_workspace = c;
	all[2].workspace_dir = AppendFileName(root, "missing");
	Vector<String> targets = MoveTargets(all, b, a, b);
	ok &= ListExpect(targets.GetCount() == 3 && targets[0] == b && targets[1] == a && targets[2] == c,
	                 "move targets: the current folder, then the others sorted, missing folders left out");
	ok &= ListExpect(ThreadWorkspace(all[1]) == c && ThreadWorkspace(all[0]) == b, "a linked folder is the workspace");
	PopupSpec move = MoveThreadSpec("alpha", targets);
	ok &= ListExpect(move.id == "move" && move.rows.GetCount() == 4 && move.rows[0] == b + "*" && move.rows[1] == a &&
	                 move.rows[3] == "Another folder...", "move popup rows: current with *, then Another folder...");
	DeleteFolderDeep(root);
	// The sessions picker: newest first under its day, archived ones left out, the open thread
	// marked, the focus on the selected one, a running one says so; ctrl+d and ctrl+r act.
	all[1].modified = now - 86400;
	all[3].archived = true;
	all[2].status = "running";
	PickerSpec sp = SessionsPickerSpec(all, "2", "1", now);
	String shape;
	for(const PickerRow& r : PickerRows(sp, String()))
		shape << (r.IsItem() ? sp.items[r.item].label + (sp.items[r.item].current ? "*" : "") +
		                       (sp.items[r.item].detail.GetCount() ? "(" + sp.items[r.item].detail + ")" : String())
		                     : r.heading.GetCount() ? "#" + r.heading : String("-")) << "|";
	ok &= ListExpect(shape == "#Today|alpha|gamma*(running)|-|#Yesterday|beta|", "sessions picker rows: " + shape);
	ok &= ListExpect(sp.title == "Threads (all workspaces)" && sp.large && sp.items[sp.focus].label == "beta" &&
	                 sp.items[sp.focus].value == 1 && sp.actions.GetCount() == 6 &&
	                 sp.actions[0].key == K_CTRL_D && sp.actions[0].code == SESSION_DELETE &&
	                 sp.actions[0].confirm == "Press ctrl+d again to confirm" &&
	                 sp.actions[1].key == K_CTRL_R && sp.actions[1].confirm.IsEmpty() &&
	                 sp.actions[4].key == K_CTRL_E && sp.actions[4].code == SESSION_ARCHIVE &&
	                 sp.actions[4].confirm.IsEmpty() &&
	                 sp.actions[5].key == K_CTRL_T && sp.actions[5].code == SESSION_TAG &&
	                 sp.actions[5].confirm.IsEmpty(),
	                 "sessions picker: title, focus, values index the catalog, ctrl+d confirms, ctrl+r, ctrl+e and ctrl+t at once");
	bool archived_row = false;
	for(const PickerRow& r : PickerRows(sp, "delta"))
		if(r.IsItem() && sp.items[r.item].label == "delta")
			archived_row = sp.items[r.item].search_only && sp.items[r.item].detail == "archived" &&
			               sp.items[r.item].section == "Archived";
	ok &= ListExpect(archived_row, "typing lists the archived thread under \"Archived\"");
	// Project tags: a tagged row carries its project as the tag and shows "#project" as the detail;
	// typing "#name" lists only the threads whose project starts with it (case-insensitive), text
	// after the token still searches the names, and untagged threads never match.
	all[1].project = "Kilo";
	PickerSpec tagged = SessionsPickerSpec(all, "2", "1", now);
	bool beta_tag = false;
	for(const PickerItem& it : tagged.items)
		beta_tag |= it.label == "beta" && it.tag == "Kilo" && it.detail == "#Kilo";
	auto labels = [&](const String& q) {
		String out;
		for(const PickerRow& r : PickerRows(tagged, q))
			if(r.IsItem()) out << tagged.items[r.item].label << ",";
		return out;
	};
	String only = labels("#kil"), named = labels("#kil bet"), unmatched = labels("#nope");
	ok &= ListExpect(beta_tag && only == "beta," && named == "beta," && unmatched.IsEmpty(),
	                 "tags: the detail, \"#kil\", \"#kil bet\" and \"#nope\": " + only + "|" + named + "|" + unmatched);
	all[1].project.Clear();
	PickerState st;
	st.cursor = 0;
	Vector<String> text = PickerText(sp, st, pane);
	// The hint row holds five pairs at the 88-cell panel: the scope pair (whose unscoped label is
	// the long "this workspace") is what does not fit anymore -- the title names the scope.
	ok &= ListExpect(text.GetCount() >= 12 && text[1] == "    Threads (all workspaces)" + String(' ', 53) + "esc" &&
	                 text[5] == "    Today" && text[6] == "    alpha" && text[7].StartsWith("  \xe2\x97\x8f gamma running") &&
	                 text[text.GetCount() - 2] == "    delete ctrl+d  rename ctrl+r  pin ctrl+f  archive ctrl+e  tag ctrl+t",
	                 "sessions picker text: " + (text.GetCount() >= 8 ? text[1] + "|" + text[6] + "|" + text[7] : String()));
	// Task51: ctrl+f pins (at once), ctrl+a switches the scope even with nothing selected; a pinned
	// thread comes first under "Pinned"; the scope keeps the open, focused and pinned threads.
	ok &= ListExpect(sp.actions[2].key == K_CTRL_F && sp.actions[2].code == SESSION_PIN && sp.actions[2].confirm.IsEmpty() &&
	                 sp.actions[3].key == K_CTRL_A && sp.actions[3].code == SESSION_SCOPE && sp.actions[3].any,
	                 "sessions picker: ctrl+f pins, ctrl+a switches the scope");
	all[1].pinned = true;
	auto picker_shape = [&](const PickerSpec& p) {
		String out;
		for(const PickerRow& r : PickerRows(p, String()))
			out << (r.IsItem() ? p.items[r.item].label : r.heading.GetCount() ? "#" + r.heading : String("-")) << "|";
		return out;
	};
	String pinned = picker_shape(SessionsPickerSpec(all, "2", "1", now));
	ok &= ListExpect(pinned == "#Pinned|beta|-|#Today|alpha|gamma|", "a pinned thread first: " + pinned);
	// The pin order decides the order inside "Pinned", and the slot numbers follow it in the gutter.
	all[1].pin_order = 1;
	all[0].pinned = true; all[0].pin_order = 2;
	PickerSpec two = SessionsPickerSpec(all, "2", "1", now);
	int beta_slot = -1, alpha_slot = -1, gamma_row = -1;
	for(int i = 0; i < two.items.GetCount(); i++) {
		if(two.items[i].label == "beta") beta_slot = two.items[i].pin_slot;
		if(two.items[i].label == "alpha") alpha_slot = two.items[i].pin_slot;
		if(two.items[i].label == "gamma") gamma_row = i;
	}
	st.cursor = gamma_row;
	bool digit_row = false;
	for(const String& ln : PickerText(two, st, pane))
		digit_row |= ln.Find("  1 beta") >= 0;
	ok &= ListExpect(picker_shape(two) == "#Pinned|beta|alpha|-|#Today|gamma|" && beta_slot == 1 && alpha_slot == 2 &&
	                 digit_row, "the pin order lists and numbers the slots: " + picker_shape(two));
	{
		Vector<AgentSessionInfo> ten;
		for(int i = 0; i < 10; i++) {
			AgentSessionInfo& info = ten.Add();
			info.id = AsString(i);
			info.name = AsString(i);
			info.status = "ready";
			info.created = info.modified = info.updated = now - i;
			info.pinned = true;
			info.pin_order = i + 1;
		}
		int top = 0;
		for(const PickerItem& it : SessionsPickerSpec(ten, "", "", now).items)
			top = max(top, it.pin_slot);
		ok &= ListExpect(top == 9, "only nine slots get numbers: " + AsString(top));
	}
	// The ctrl+x N quick switch resolves the same pin order outside the picker.
	ok &= ListExpect(PinnedSlotId(all, 1) == "1" && PinnedSlotId(all, 2) == "0" && PinnedSlotId(all, 3).IsEmpty() &&
	                 PinnedSlotId(all, 0).IsEmpty(),
	                 "slots resolve in pin order, past the pins nothing");
	all[0].pinned = true; all[0].pin_order = 2; // alpha pinned after beta despite the catalog order
	ok &= ListExpect(PinnedSlotId(all, 1) == "1" && PinnedSlotId(all, 2) == "0", "the pin order decides, not the catalog order");
	all[0].pin_order = 0; // an older catalog entry without an order lists last
	ok &= ListExpect(PinnedSlotId(all, 1) == "1" && PinnedSlotId(all, 2) == "0", "unorderd pins list after the ordered ones");
	all[0].pinned = false;
	all[0].pinned = false;
	all[0].workspace_dir = a; all[1].workspace_dir = a; all[2].workspace_dir = a;
	all[0].linked_workspace.Clear(); all[2].linked_workspace.Clear();
	all[0].workspace_dir = b;
	all[2].linked_workspace = b + "/";
	PickerSpec scoped = SessionsPickerSpec(all, "", "", now, b);
	ok &= ListExpect(scoped.title == "Threads (this workspace)" && picker_shape(scoped) == "#Pinned|beta|-|#Today|alpha|gamma|" &&
	                 scoped.hints[10] == "all" && scoped.hints[9] == "ctrl+t",
	                 "scope b: stored or linked there, and the pinned one: " + picker_shape(scoped));
	all[1].pinned = false;
	String none = AppendFileName(root, "none");
	scoped = SessionsPickerSpec(all, "", "", now, none);
	ok &= ListExpect(scoped.items.IsEmpty(), "a folder without threads: none listed");
	scoped = SessionsPickerSpec(all, "2", "0", now, none);
	ok &= ListExpect(picker_shape(scoped) == "#Today|alpha|gamma|", "the open and the focused thread stay listed: " +
	                 picker_shape(scoped));
	ok &= ListExpect(ThreadInWorkspace(all[2], b) && !ThreadInWorkspace(all[1], b) && ThreadInWorkspace(all[1], a + "/"),
	                 "ThreadInWorkspace: stored or linked, a trailing / is the same folder");
	// The move popup as kilo's "Move session" picker: Current, Other, then Another folder.
	String theme = ActiveThemeName();
	PickerSpec mp;
	SelectTheme("noctium");
	ok &= ListExpect(!PopupAsPicker(move, mp), "noctium: the move popup stays a popup box");
	SelectTheme("kilo");
	ok &= ListExpect(PopupAsPicker(move, mp) && mp.title == "Move thread" && mp.items.GetCount() == 4 &&
	                 mp.items[0].current && mp.items[0].label == b && mp.items[0].section == "Current" &&
	                 mp.items[1].section == "Other" && mp.items[3].section.IsEmpty() && mp.items[3].value == 3,
	                 "kilo: the move popup is a picker with Current and Other");
	shape.Clear();
	for(const PickerRow& r : PickerRows(mp, String()))
		shape << (r.IsItem() ? String("item") : r.heading.GetCount() ? "#" + r.heading : String("-")) << "|";
	ok &= ListExpect(shape == "#Current|item|-|#Other|item|item|-|item|", "move picker rows: " + shape);
	SelectTheme(theme);
	SetTz(old_tz.IsEmpty() ? nullptr : ~old_tz);
	if(ok)
		Cout() << "SESSION_ACTIONS_TEST_PASS\n";
	return ok;
}

}
