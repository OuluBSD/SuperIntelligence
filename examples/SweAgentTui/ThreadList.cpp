#include <CtrlLib/CtrlLib.h>
#include "ThreadList.h"
#include <time.h>

namespace Upp {

static const int s_column_cells[TC_COUNT] = { 11, 11, 21, 21, 21, 0 };

int ThreadColumnCells(int column)
{
	return column >= 0 && column < TC_COUNT ? s_column_cells[column] : 0;
}

static int Cells(const String& utf8)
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
	return "│ " + String(' ', inner - Cells(t)) + t + " ";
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
	if(label == "completed") return "done";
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
		w.DrawRect(0, 0, tw, sz.cy, paper.color);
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

PopupSpec NotAvailableSpec(const String& what)
{
	PopupSpec s;
	s.id = "not-available";
	s.message = what + " is not available yet.";
	s.rows << "OK";
	return s;
}

// ---- tests (run from --test-sessions) ----

static bool Expect(bool condition, const char *message)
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
	ok &= Expect(ThreadHeaderLine(80) == "│  Thread# │    State │      Last Modified │ Name",
	             "an 80-cell header leaves out Last Accessed and Created");
	ok &= Expect(ThreadHeaderLine() ==
	             "│  Thread# │    State │      Last Accessed │      Last Modified │            Created │ Name",
	             "thread header matches the capture");
	ok &= Expect(JoinSegments(ThreadFooterSegments(false, false, false)) ==
	             "Nav:↑/↓/PgUp/PgDn/Home/End Select:⏎ New:n Search:/ Config:c Quit:ESC",
	             "empty-list footer matches the capture");
	ok &= Expect(JoinSegments(ThreadFooterSegments(false, true, false)) ==
	             "Nav:↑/↓/PgUp/PgDn/Home/End Select:⏎ Archive:a New:n Search:/ Config:c Quit:ESC",
	             "footer with a thread adds Archive:a");
	ok &= Expect(JoinSegments(ThreadFooterSegments(true, true, false)) ==
	             "Nav:↑/↓/PgUp/PgDn/Home/End Select:⏎ Archive:a Config:c Exit Search:ESC",
	             "search-mode footer matches the capture");
	ok &= Expect(JoinSegments(ThreadFooterSegments(true, true, true)).Find(" Unarchive:u ") >= 0,
	             "an archived selection offers Unarchive:u");

	String old_tz = GetEnv("TZ");
	SetTz("UTC");
	const int64 now = 1797692040; // 2026-12-19 14:54:00 UTC
	ok &= Expect(FormatThreadTime(now, now) == "Today 02:54pm", "same day: Today 02:54pm");
	ok &= Expect(FormatThreadTime(now - 14 * 3600 - 54 * 60 + 5 * 60, now) == "Today 12:05am", "midnight hour is 12am");
	ok &= Expect(FormatThreadTime(now - 24 * 3600, now) == "Yesterday 02:54pm", "previous day: Yesterday");
	ok &= Expect(FormatThreadTime(now - 2 * 24 * 3600 + 3600, now) == "Dec 17 03:54pm", "this year: month and day");
	ok &= Expect(FormatThreadTime(now - 400LL * 24 * 3600, now) == "2025-11-14 02:54pm", "older: ISO date");
	ok &= Expect(FormatThreadTime(0, now).IsEmpty(), "no timestamp: empty");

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
	ok &= Expect(line == "│        1 │     idle │      Today 02:54pm │      Today 02:54pm │      Today 02:54pm │ testi",
	             "a thread row matches the capture");
	ok &= Expect(rows.GetCount() == 2 && rows[1].cells[TC_NUMBER] == ThreadCell(TC_NUMBER, "3"),
	             "archived threads are hidden and Thread# keeps catalog positions");
	ok &= Expect(rows.GetCount() == 2 && rows[1].cells[TC_MODIFIED] == ThreadCell(TC_MODIFIED, "Today 02:53pm") &&
	             rows[1].cells[TC_ACCESSED] == rows[1].cells[TC_MODIFIED],
	             "missing modified/accessed fall back to updated");
	rows = BuildThreadRows(all, label, now, true, "est");
	ok &= Expect(rows.GetCount() == 2 && rows[0].id == "0" && rows[1].id == "1" && rows[1].archived &&
	             rows[1].cells[TC_STATE] == ThreadCell(TC_STATE, "archived"),
	             "search matches substrings, includes archived threads");
	ok &= Expect(BuildThreadRows(all, label, now, true, "test").GetCount() == 1,
	             "search is case-sensitive");
	ok &= Expect(ThreadStateWord("completed", false) == "done" && ThreadStateWord("paused, 2 waiting", false) == "waiting" &&
	             ThreadStateWord("running", false) == "running" && ThreadStateWord("failed", false) == "failed",
	             "status labels map to short state words");
	SetTz(old_tz.IsEmpty() ? nullptr : ~old_tz);

	Size pane(104, 54);
	auto at = [&](const PopupSpec& s) { Size b = PopupBoxCells(s); return Rect(Point((pane.cx - b.cx) / 2, (pane.cy - b.cy) / 2), b); };
	ok &= Expect(at(NewThreadSpec()) == RectC(32, 24, 40, 5), "name popup is 40x5 at (32,24)");
	ok &= Expect(at(SearchThreadsSpec()) == RectC(27, 24, 49, 5), "search popup is 49x5 at (27,24)");
	ok &= Expect(at(FirstThreadSpec()) == RectC(34, 21, 35, 12), "first-thread popup is 35x12 at (34,21)");
	ok &= Expect(at(ConfigurationSpec()) == RectC(37, 23, 30, 8), "configuration popup is 30x8 at (37,23)");
	if(ok)
		Cout() << "THREAD_LIST_TEST_PASS\n";
	return ok;
}

}
