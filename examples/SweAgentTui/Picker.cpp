#include "Picker.h"
#include "Recall.h"
#include "Popup.h"
#ifdef PLATFORM_TUI
#include <CtrlCore/TuiFontSys.h>
#include <CtrlCore/TuiDraw.h>
#endif
#include <TerminalCore/Cell.h>

namespace Upp {

static WString W(const String& s) { return ToUnicode(s, CHARSET_UTF8); }

static int CellsOf(const WString& s)
{
	int n = 0;
	for(wchar c : s) n += max(0, GetCharWidth(c));
	return n;
}

// The longest prefix of `s` that fits `cells`.
static WString Clip(const WString& s, int cells)
{
	WString out;
	int used = 0;
	for(wchar c : s) {
		int cw = max(0, GetCharWidth(c));
		if(used + cw > cells) break;
		out.Cat(c);
		used += cw;
	}
	return out;
}

int PickerFuzzyScore(const String& query, const String& text)
{
	WString q = ToLower(W(query)), t = ToLower(W(text));
	if(q.IsEmpty()) return 0;
	int score = 0, from = 0, prev = -2, first = -1;
	for(int i = 0; i < q.GetCount(); i++) {
		int at = -1;
		for(int k = from; k < t.GetCount(); k++)
			if(t[k] == q[i]) { at = k; break; }
		if(at < 0) return -1;
		if(first < 0) first = at;
		score += 1;
		if(at == prev + 1) score += 5;                  // consecutive letters
		if(at == 0 || !IsLetter(t[at - 1]) && !IsDigit(t[at - 1])) score += 8; // a word start
		prev = at;
		from = at + 1;
	}
	int sub = t.Find(q);
	if(sub == 0) score += 40;
	else if(sub > 0) score += 20;
	score -= min(15, prev - first + 1 - q.GetCount()); // spread-out matches score less
	return max(0, score);
}

// A "#token" typed into a search: the lowercased token after the '#'. The picker then lists only
// items whose tag (PickerItem::tag -- a sessions thread's project) starts with it; any text after
// the token still fuzzy-matches. "#" alone lists every tagged item.
static bool TagQuery(const String& query, String& token)
{
	String q = TrimBoth(query);
	if(q.Left(1) != "#") return false;
	int sp = q.Find(' ', 1);
	token = ToLower(sp < 0 ? q.Mid(1) : q.Mid(1, sp - 1));
	return true;
}

Vector<int> PickerMatches(const PickerSpec& spec, const String& query)
{
	String tag_token;
	bool tagged = TagQuery(query, tag_token);
	String rest = query; // the text after "#token" still fuzzy-matches; without '#' it is the query
	if(tagged) {
		String q = TrimBoth(query);
		int sp = q.Find(' ', 1);
		rest = sp < 0 ? String() : q.Mid(sp + 1);
	}
	Vector<int> out;
	Vector<int> score;
	for(int i = 0; i < spec.items.GetCount(); i++) {
		const PickerItem& it = spec.items[i];
		if(it.browse && !TrimBoth(query).IsEmpty()) continue;
		if(it.search_only && TrimBoth(query).IsEmpty()) continue;
		// An untagged item never survives "#...", and the token matches the tag's start.
		if(tagged && (it.tag.IsEmpty() || ToLower(TrimBoth(it.tag)).Left(tag_token.GetCount()) != tag_token)) continue;
		int s = PickerFuzzyScore(rest, it.label);
		if(s >= 0) s += 1000; // a name match ranks above a detail or keyword match
		else if(!spec.dropdown) s = max(PickerFuzzyScore(rest, it.detail), PickerFuzzyScore(rest, it.keywords));
		if(s < 0) continue;
		out.Add(i);
		score.Add(TrimBoth(query).IsEmpty() ? 0 : s);
	}
	Vector<int> order;
	for(int i = 0; i < out.GetCount(); i++) order.Add(i);
	StableSort(order, [&](int a, int b) { return score[a] > score[b]; });
	Vector<int> sorted;
	for(int i : order) sorted.Add(out[i]);
	return sorted;
}

Vector<PickerRow> PickerRows(const PickerSpec& spec, const String& query)
{
	Vector<PickerRow> rows;
	Vector<int> m = PickerMatches(spec, query);
	if(spec.dropdown) {
		for(int i : m) rows.Add().item = i;
		return rows;
	}
	// Sections in order of their best item; within a section the items keep the spec order.
	VectorMap<String, Vector<int>> groups;
	for(int i : m) groups.GetAdd(spec.items[i].section).Add(i);
	for(int g = 0; g < groups.GetCount(); g++) Sort(groups[g]);
	for(int g = 0; g < groups.GetCount(); g++) {
		if(g) rows.Add();
		if(groups.GetKey(g).GetCount()) rows.Add().heading = groups.GetKey(g);
		for(int i : groups[g]) rows.Add().item = i;
	}
	return rows;
}

PickerGeometry PickerLayout(const PickerSpec& spec, int rows, Size screen, const Rect& anchor)
{
	PickerGeometry g;
	if(spec.dropdown) {
		int n = min(rows, spec.max_rows > 0 ? spec.max_rows : 10);
		g.list_rows = n;
		g.box = Rect(anchor.left + 2, anchor.top - n, anchor.right - 2, anchor.top);
		g.list_top = g.box.top;
		return g;
	}
	int width = min(spec.large ? 88 : 60, max(12, screen.cx - 2));
	int most = spec.max_rows > 0 ? spec.max_rows : max(1, screen.cy / 2 - 6);
	int n = max(1, min(rows, most));
	int height = 3 + (spec.search ? 2 : 0) + n + (spec.hints.GetCount() ? 2 : 0) + 1;
	int x = max(0, (screen.cx - width) / 2), y = max(0, (screen.cy - height + 1) / 2);
	g.box = RectC(x, y, width, height);
	g.list_top = y + 3 + (spec.search ? 2 : 0);
	g.list_rows = n;
	return g;
}

const ThemeRole& PickerThemeRole(int role)
{
	const Theme& t = ActiveTheme();
	switch(role) {
	case PK_BG:             return t.picker_bg;
	case PK_TITLE:          return t.picker_title;
	case PK_MUTED:          return t.picker_muted;
	case PK_SECTION:        return t.picker_section;
	case PK_SELECTED_BG:    return t.picker_selected_bg;
	case PK_SELECTED_TEXT:
	case PK_SELECTED_PLAIN: return t.picker_selected_text;
	case PK_OK:             return t.picker_ok;
	case PK_SLOT:           return t.picker_section; // kilo draws its slot numbers in the accent tone
	case PK_BORDER:         return t.picker_border;
	case PK_DANGER:         return t.picker_danger;
	default:                return t.picker_text;
	}
}

static PickerRun Run(int x, const WString& text, int role)
{
	PickerRun r;
	r.x = x; r.text = text; r.role = role;
	return r;
}

Vector<PickerLine> PickerLines(const PickerSpec& spec, const PickerState& state, Size screen, const Rect& anchor)
{
	Vector<PickerLine> lines;
	Vector<PickerRow> rows = PickerRows(spec, state.query);
	PickerGeometry g = PickerLayout(spec, rows.GetCount(), screen, anchor);
	const Rect& b = g.box;
	if(spec.dropdown) {
		for(int i = 0; i < g.list_rows && state.top + i < rows.GetCount(); i++) {
			const PickerItem& it = spec.items[rows[state.top + i].item];
			bool sel = rows[state.top + i].item == state.cursor;
			PickerLine& l = lines.Add();
			l.y = b.top + i;
			l.fill_x = b.left + 1;
			l.fill_cx = max(0, b.Width() - 2);
			l.fill_role = sel ? PK_SELECTED_BG : PK_BG;
			l.runs.Add(Run(b.left, WString(0x2503, 1), PK_BORDER));
			l.runs.Add(Run(b.right - 1, WString(0x2503, 1), PK_BORDER));
			int nx = b.left + 2, dx = nx + spec.name_cells + 1;
			l.runs.Add(Run(nx, Clip(W(it.label), spec.name_cells), sel ? PK_SELECTED_PLAIN : PK_TEXT));
			int room = b.right - 2 - dx;
			if(room > 0 && it.detail.GetCount())
				l.runs.Add(Run(dx, Clip(W(it.detail), room), sel ? PK_SELECTED_PLAIN : PK_MUTED));
		}
		return lines;
	}
	for(int y = b.top; y < b.bottom; y++) {
		PickerLine& l = lines.Add();
		l.y = y;
		l.fill_x = b.left;
		l.fill_cx = b.Width();
		l.fill_role = PK_BG;
	}
	auto row = [&](int y) -> PickerLine& { return lines[y - b.top]; };
	int left = b.left + 4, right = b.right - 4; // text columns
	PickerLine& title = row(b.top + 1);
	String title_text = spec.title;
	// While "#token" filters the list the title names the filter ("Threads (all workspaces) #ou").
	String tag_token;
	if(TagQuery(state.query, tag_token))
		title_text += " #" + tag_token;
	title.runs.Add(Run(left, Clip(W(title_text), max(0, right - 4 - left)), PK_TITLE));
	title.runs.Add(Run(right - 3, W("esc"), PK_MUTED));
	if(spec.search)
		row(b.top + 3).runs.Add(Run(left, Clip(W(state.query.IsEmpty() ? spec.placeholder : state.query), right - left),
		                            PK_MUTED));
	if(rows.IsEmpty())
		row(g.list_top).runs.Add(Run(left, W("No matches"), PK_MUTED));
	for(int i = 0; i < g.list_rows && state.top + i < rows.GetCount(); i++) {
		const PickerRow& r = rows[state.top + i];
		int y = g.list_top + i;
		if(!r.IsItem()) {
			if(r.heading.GetCount())
				row(y).runs.Add(Run(left, Clip(W(r.heading), right - left), PK_SECTION));
			continue;
		}
		const PickerItem& it = spec.items[r.item];
		bool sel = r.item == state.cursor;
		bool confirm = r.item == state.confirm;
		PickerLine bar;
		PickerLine& l = sel ? lines.Add(bar) : row(y);
		if(sel) {
			l.y = y;
			l.fill_x = b.left + 1;
			l.fill_cx = b.Width() - 2;
			l.fill_role = confirm ? PK_DANGER : PK_SELECTED_BG;
		}
		int text = sel ? PK_SELECTED_TEXT : PK_TEXT, muted = sel ? PK_SELECTED_TEXT : PK_MUTED;
		// The left gutter: a pinned item's slot number first (kilo's quick slots), then "●" on the
		// current item, else "✓" on a ready one (151642.004).
		if(it.pin_slot > 0)
			l.runs.Add(Run(b.left + 2, W(AsString(it.pin_slot)), sel ? PK_SELECTED_PLAIN : PK_SLOT));
		else if(it.current)
			l.runs.Add(Run(b.left + 2, WString(0x25cf, 1), sel ? PK_SELECTED_PLAIN : PK_TEXT));
		else if(it.ok)
			l.runs.Add(Run(b.left + 2, WString(0x2713, 1), sel ? PK_SELECTED_PLAIN : PK_OK));
		int x = left;
		WString shortcut = W(it.shortcut);
		int end = right - (shortcut.GetCount() ? CellsOf(shortcut) + 2 : 0);
		WString label = Clip(W(confirm ? state.confirm_text : it.label), max(0, end - x));
		l.runs.Add(Run(x, label, text));
		x += CellsOf(label);
		if(it.detail.GetCount() && x + 1 < end && !confirm) {
			WString detail = Clip(W(it.detail), end - x - 1);
			l.runs.Add(Run(x + 1, detail, muted));
		}
		if(shortcut.GetCount())
			l.runs.Add(Run(right - CellsOf(shortcut), shortcut, muted));
	}
	// Overflow cues at the inner right edge when the list is taller than the viewport, as
	// kilo keeps a scrollbar glyph there: "▲" with rows above, "▼" with rows below.
	if(rows.GetCount() > g.list_rows) {
		int gx = b.right - 2;
		if(state.top > 0)
			row(g.list_top).runs.Add(Run(gx, WString(0x25b2, 1), PK_MUTED));
		if(state.top + g.list_rows < rows.GetCount())
			row(g.list_top + g.list_rows - 1).runs.Add(Run(gx, WString(0x25bc, 1), PK_MUTED));
	}
	if(spec.hints.GetCount()) {
		PickerLine& h = row(b.bottom - 2);
		int x = left;
		for(int i = 0; i + 1 < spec.hints.GetCount() + 1; i += 2) {
			WString label = W(spec.hints[i]);
			WString key = i + 1 < spec.hints.GetCount() ? W(" " + spec.hints[i + 1]) : WString();
			if(x + CellsOf(label) + CellsOf(key) > right) break;
			h.runs.Add(Run(x, label, PK_TEXT));
			x += CellsOf(label);
			if(key.GetCount()) h.runs.Add(Run(x, key, PK_MUTED));
			x += CellsOf(key) + 2;
		}
	}
	return lines;
}

Vector<String> PickerText(const PickerSpec& spec, const PickerState& state, Size screen, const Rect& anchor)
{
	Vector<PickerRow> rows = PickerRows(spec, state.query);
	PickerGeometry g = PickerLayout(spec, rows.GetCount(), screen, anchor);
	Vector<WString> grid;
	for(int y = g.box.top; y < g.box.bottom; y++)
		grid.Add(WString(' ', g.box.Width()));
	for(const PickerLine& l : PickerLines(spec, state, screen, anchor))
		for(const PickerRun& r : l.runs)
			for(int k = 0; k < r.text.GetCount(); k++) {
				int x = r.x - g.box.left + k, y = l.y - g.box.top;
				if(y >= 0 && y < grid.GetCount() && x >= 0 && x < grid[y].GetCount())
					grid[y].Set(x, r.text[k]);
			}
	Vector<String> out;
	for(const WString& w : grid) out.Add(TrimRight(FromUnicode(w, CHARSET_UTF8)));
	return out;
}

Color DimColor(Color c, int alpha)
{
	if(IsNull(c) || c.GetSpecial() >= 0 || alpha <= 0)
		return c;
	int keep = 255 - minmax(alpha, 0, 255);
	auto f = [&](int v) { return (v * keep + 127) / 255; };
	return Color(f(c.GetR()), f(c.GetG()), f(c.GetB()));
}

// ---- PickerPanel ----

PickerPanel::PickerPanel()
{
	WantFocus();
}

Rect PickerPanel::Box() const
{
	return PickerLayout(spec_, rows_.GetCount(), screen_, anchor_).box;
}

int PickerPanel::GetMatchCount() const
{
	int n = 0;
	for(const PickerRow& r : rows_) n += r.IsItem();
	return n;
}

void PickerPanel::Set(const PickerSpec& spec)
{
	spec_ = spec;
	state_ = PickerState();
	rows_ = PickerRows(spec_, String());
	int focus = spec_.focus;
	if(focus < 0)
		for(int i = 0; i < spec_.items.GetCount(); i++)
			if(spec_.items[i].current) { focus = i; break; }
	state_.cursor = -1;
	for(const PickerRow& r : rows_)
		if(r.IsItem() && (focus < 0 || r.item == focus)) { state_.cursor = r.item; break; }
	if(state_.cursor < 0)
		for(const PickerRow& r : rows_)
			if(r.IsItem()) { state_.cursor = r.item; break; }
	Reveal();
	Refresh();
}

void PickerPanel::ClearConfirm()
{
	if(state_.confirm < 0) return;
	state_.confirm = -1;
	state_.confirm_text.Clear();
	confirm_key_ = 0;
	Refresh();
}

void PickerPanel::Rebuild(bool keep_cursor)
{
	ClearConfirm();
	rows_ = PickerRows(spec_, state_.query);
	bool found = false;
	for(const PickerRow& r : rows_) found |= r.IsItem() && r.item == state_.cursor;
	if(!keep_cursor || !found) {
		state_.cursor = -1;
		for(const PickerRow& r : rows_)
			if(r.IsItem()) { state_.cursor = r.item; break; }
	}
	state_.top = 0;
	Reveal();
	Refresh();
}

void PickerPanel::SetQuery(const String& query)
{
	if(query == state_.query && rows_.GetCount()) return;
	state_.query = query;
	Rebuild(false);
}

void PickerPanel::Reveal()
{
	int n = PickerLayout(spec_, rows_.GetCount(), screen_, anchor_).list_rows;
	int at = -1;
	for(int i = 0; i < rows_.GetCount(); i++)
		if(rows_[i].IsItem() && rows_[i].item == state_.cursor) { at = i; break; }
	if(at < 0) { state_.top = 0; return; }
	if(at < state_.top) // a section's first item brings its heading along
		state_.top = at > 0 && !rows_[at - 1].IsItem() && rows_[at - 1].heading.GetCount() ? at - 1 : at;
	else if(at >= state_.top + n)
		state_.top = at - n + 1;
	state_.top = minmax(state_.top, 0, max(0, rows_.GetCount() - n));
}

void PickerPanel::Move(int delta, bool wrap)
{
	Vector<int> items;
	for(const PickerRow& r : rows_)
		if(r.IsItem()) items.Add(r.item);
	if(items.IsEmpty()) return;
	ClearConfirm();
	int pos = max(0, FindIndex(items, state_.cursor));
	int n = items.GetCount();
	pos = wrap ? ((pos + delta) % n + n) % n : minmax(pos + delta, 0, n - 1);
	state_.cursor = items[pos];
	Reveal();
	Refresh();
}

// The page keys move ten items at a time, exactly as kilo's dialogs do (dialog.select.page_up
// runs move(-10) through the same bounded step): past an end the overshoot lands on the far
// side once -- never cycling. A viewport-sized step used to run modulo the item count, which
// flipped the direction whenever the list fit the screen.
void PickerPanel::MovePage(int direction)
{
	Vector<int> items;
	for(const PickerRow& r : rows_)
		if(r.IsItem()) items.Add(r.item);
	if(items.IsEmpty()) return;
	ClearConfirm();
	int pos = max(0, FindIndex(items, state_.cursor));
	int next = pos + 10 * direction;
	if(next < 0) next = items.GetCount() - 1;
	else if(next >= items.GetCount()) next = 0;
	state_.cursor = items[next];
	Reveal();
	Refresh();
}

void PickerPanel::CaptureBackdrop()
{
	backdrop_.Clear();
	backdrop_size_ = Size(0, 0);
#ifdef PLATFORM_TUI
	int alpha = ActiveTheme().backdrop_alpha;
	TuiScreen& screen = TheTuiScreen();
	Size sz = screen.GetSize();
	for(int y = 0; y < sz.cy; y++)
		for(int x = 0; x < sz.cx; x++) {
			VTCell& c = backdrop_.Add(screen.At(x, y));
			c.ink = DimColor(c.ink, alpha);
			c.paper = DimColor(c.paper, alpha);
		}
	backdrop_size_ = sz;
#endif
}

bool PickerPanel::Key(dword key, int count)
{
	// Key releases and pure modifier keys (the GUI sends both) neither act nor drop a mark.
	dword bare = key & ~(K_KEYUP | K_SHIFT | K_CTRL | K_ALT);
	if((key & K_KEYUP) || bare == K_SHIFT_KEY || bare == K_CTRL_KEY || bare == K_ALT_KEY)
		return !spec_.dropdown;
	for(const PickerAction& a : spec_.actions)
		if(a.key && a.key == key) {
			if(state_.cursor < 0 && !a.any) return true;
			if(a.confirm.GetCount() && !(state_.confirm == state_.cursor && confirm_key_ == key)) {
				state_.confirm = state_.cursor;
				state_.confirm_text = a.confirm;
				confirm_key_ = key;
				Refresh();
				return true;
			}
			int item = state_.cursor;
			ClearConfirm();
			WhenAction(a.code, item);
			return true;
		}
	ClearConfirm();
	switch(key) {
	case K_UP:       Move(-1); return true;
	case K_DOWN:     Move(1); return true;
	// Whole-page moves step ten items and wrap at the ends once, as kilo's palette does (its
	// note: at the end of the list the next Page down returns to the top).
	case K_PAGEUP:   MovePage(-1); return true;
	case K_PAGEDOWN: MovePage(1); return true;
	case K_HOME:     Move(-(int)rows_.GetCount(), false); return true;
	case K_END:      Move(rows_.GetCount(), false); return true;
	case K_ENTER:
		if(state_.cursor >= 0) WhenPick(state_.cursor);
		return true;
	case K_ESCAPE:
		WhenCancel();
		return true;
	}
	if(spec_.search && !spec_.dropdown) {
		if(key == K_BACKSPACE) {
			if(state_.query.GetCount()) {
				WString q = W(state_.query);
				SetQuery(FromUnicode(q.Left(q.GetCount() - 1), CHARSET_UTF8));
			}
			return true;
		}
		if(key >= ' ' && key < K_CHAR_LIM && key != 127) {
			SetQuery(state_.query + FromUnicode(WString((wchar)key, 1), CHARSET_UTF8));
			return true;
		}
	}
	return !spec_.dropdown; // a modal panel keeps every key
}

void PickerPanel::LeftDown(Point p, dword)
{
	Size cs = CellSize();
	Point c(origin_.x + p.x / max(1, cs.cx), origin_.y + p.y / max(1, cs.cy));
	PickerGeometry g = PickerLayout(spec_, rows_.GetCount(), screen_, anchor_);
	if(!g.box.Contains(c)) {
		if(!spec_.dropdown) WhenCancel();
		return;
	}
	int r = state_.top + c.y - g.list_top;
	if(c.y >= g.list_top && c.y < g.list_top + g.list_rows && r >= 0 && r < rows_.GetCount() && rows_[r].IsItem()) {
		state_.cursor = rows_[r].item;
		Refresh();
		WhenPick(state_.cursor);
	}
}

void PickerPanel::MouseWheel(Point, int zdelta, dword)
{
	Move(zdelta < 0 ? 1 : -1, false);
}

void PickerPanel::Paint(Draw& w)
{
	Size cs = CellSize(), sz = GetSize();
	PickerGeometry g = PickerLayout(spec_, rows_.GetCount(), screen_, anchor_);
	if(!spec_.dropdown) {
		bool done = false;
#ifdef PLATFORM_TUI
		// Around the panel: the screen as it was when the picker opened, dimmed.
		if(TuiDraw *tw = dynamic_cast<TuiDraw *>(&w)) {
			Size tsz = TheTuiScreen().GetSize();
			Point at = tw->GetOffset();
			for(int y = 0; y < sz.cy; y += cs.cy)
				for(int x = 0; x < sz.cx; x += cs.cx) {
					int sx = FloorDiv(at.x + x, cs.cx), sy = FloorDiv(at.y + y, cs.cy);
					if(sx < 0 || sy < 0 || sx >= tsz.cx || sy >= tsz.cy || !w.IsPainting(x, y, cs.cx, cs.cy))
						continue;
					VTCell blank;
					blank.chr = ' ';
					const VTCell& from = sx < backdrop_size_.cx && sy < backdrop_size_.cy
					                     ? backdrop_[sy * backdrop_size_.cx + sx] : blank;
					TheTuiScreen().Fill(RectC(sx, sy, 1, 1), from);
				}
			done = true;
		}
#endif
		if(!done)
			w.DrawRect(sz, DimColor(ActiveTheme().screen_bg.Ink(SColorPaper()), ActiveTheme().backdrop_alpha));
	}
	for(const PickerLine& l : PickerLines(spec_, state_, screen_, anchor_)) {
		int y = (l.y - origin_.y) * cs.cy;
		if(l.fill_cx > 0) {
			const ThemeRole& fill = PickerThemeRole(l.fill_role);
			w.DrawRect((l.fill_x - origin_.x) * cs.cx, y, l.fill_cx * cs.cx, cs.cy, fill.Ink(SColorPaper()));
		}
		for(const PickerRun& r : l.runs) {
			const ThemeRole& role = PickerThemeRole(r.role);
			Font f = role.Apply(Monospace());
			// Both plain forms drop the role's bold: kilo bolds neither dropdown text nor slot digits.
			if(r.role == PK_SELECTED_PLAIN || r.role == PK_SLOT) f.NoBold();
			w.DrawText((r.x - origin_.x) * cs.cx, y, r.text, f, role.Ink(SColorText()));
		}
	}
	(void)g;
}

namespace {
struct PickerWindow : TopWindow {
	PickerPanel panel;
	PickerWindow() { FrameLess(); Add(panel.SizePos()); }
	bool Key(dword key, int count) override { return panel.Key(key, count); }
};
}

PickerResult RunPicker(const PickerSpec& spec)
{
	PickerResult result;
	PickerWindow win;
	Size cs = CellSize();
#ifdef PLATFORM_TUI
	Size screen = TheTuiScreen().GetSize();
#else
	Size screen = PopupScreenCells();
#endif
	win.panel.SetScreen(screen);
	win.panel.Set(spec);
#ifdef PLATFORM_TUI
	// The screen as it is now: a popup closed just before (the start flow's welcome box) is
	// painted away first, so the backdrop does not keep it.
	Ctrl::ProcessEvents();
#endif
	win.panel.CaptureBackdrop();
	win.SetRect(0, 0, screen.cx * cs.cx, screen.cy * cs.cy);
	int picked = -1, action = 0;
	win.panel.WhenPick = [&](int item) { picked = item; action = 0; win.Break(IDOK); };
	win.panel.WhenAction = [&](int code, int item) { picked = item; action = code; win.Break(IDOK); };
	win.panel.WhenCancel = [&] { win.Break(IDCANCEL); };
	win.ActiveFocus(win.panel);
	win.Execute();
	result.query = win.panel.GetQuery();
	if(picked >= 0 && picked < spec.items.GetCount()) {
		result.item = picked;
		result.value = spec.items[picked].value;
		result.action = action;
	}
	else
		result.action = action; // an `any` action without a selected item
	return result;
}

bool PopupAsPicker(const PopupSpec& popup, PickerSpec& picker, const Vector<bool>& ready)
{
	if(!ActiveTheme().picker_panels || (popup.id != "vendor" && popup.id != "model" && popup.id != "move"))
		return false;
	picker = PickerSpec();
	picker.id = popup.id;
	if(popup.id == "move") {
		// Task50, kilo's "Move session" (dialog-move-session): the folders under "Current" and
		// "Other", the current one marked; rows that are no folder ("Another folder...") last.
		picker.title = "Move thread";
		picker.large = true;
		for(int i = 0; i < popup.rows.GetCount(); i++) {
			String label = popup.rows[i];
			bool current = label.EndsWith("*");
			if(current) label.Trim(label.GetCount() - 1);
			bool folder = label.StartsWith("/") || label.StartsWith("~");
			PickerItem& it = picker.items.Add(PickerItem(label, String(), current ? "Current" : folder ? "Other" : ""));
			it.current = current;
			it.value = i;
		}
		picker.hints << "Move" << "enter" << "Cancel" << "esc";
		return true;
	}
	bool model = popup.id == "model";
	// "Choose a OpenRouter model:" names the vendor of the models.
	String vendor;
	if(model) {
		String m = popup.message;
		int a = m.Find("Choose a "), b = m.Find(" model:");
		if(a >= 0 && b > a) vendor = m.Mid(a + 9, b - a - 9);
	}
	picker.title = model ? "Select model" : "Connect a provider";
	picker.large = model;
	picker.search = true;
	// The vendor list starts on its first row, as kilo's provider picker; the model picker on
	// the current model (151718.272).
	picker.focus = model ? -1 : 0;
	for(int i = 0; i < popup.rows.GetCount(); i++) {
		String label = popup.rows[i];
		bool current = label.EndsWith("*");
		if(current) label.Trim(label.GetCount() - 1);
		PickerItem& it = picker.items.Add(PickerItem(label, model ? vendor : String()));
		it.current = current;
		it.ok = !model && i < ready.GetCount() && ready[i];
		it.value = i;
	}
	if(model) {
		// Task51: the models chosen most (frecency) first again under "Recent".
		AddRecentSection(picker, [](const PickerItem& it) { return ModelRecallKey(it.label); });
		picker.hints << "Choose" << "enter" << "Cancel" << "esc";
	}
	return true;
}

PopupResult RunPopupOrPicker(const PopupSpec& spec, Function<PopupResult (const PopupSpec&)> popup,
                             const Vector<bool>& ready)
{
	PickerSpec picker;
	PopupResult out;
	if(!PopupAsPicker(spec, picker, ready))
		out = popup(spec);
	else {
		PickerResult r = RunPicker(picker);
		out.choice = r.item < 0 ? -1 : r.value;
	}
	// Task51: a chosen model counts for the model picker's Recent section (both themes).
	if(spec.id == "model" && out.choice >= 0 && out.choice < spec.rows.GetCount()) {
		String label = spec.rows[out.choice];
		if(label.EndsWith("*")) label.Trim(label.GetCount() - 1);
		Recall().Touch(ModelRecallKey(label));
	}
	return out;
}

// ---- --test-picker ----

static bool PickerExpect(bool condition, const char *message)
{
	if(!condition)
		Cerr() << "FAIL: " << message << "\n";
	return condition;
}

static PickerSpec PaletteSample()
{
	PickerSpec s;
	s.id = "palette";
	s.title = "Commands";
	auto add = [&](const char *label, const char *section, const char *shortcut = "") {
		PickerItem& it = s.items.Add(PickerItem(label, String(), section));
		it.shortcut = shortcut;
	};
	add("Switch model", "Suggested", "ctrl+x m");
	add("Stash prompt", "Prompt");
	add("Connect provider", "Provider");
	add("Switch session", "Session", "ctrl+x l");
	add("Copy session transcript", "Session");
	add("Disable code concealment", "Session", "ctrl+x h");
	add("Toggle MCPs", "Agent");
	return s;
}

bool RunPickerTests()
{
	bool ok = true;
	Size screen(104, 54);
	// Fuzzy subsequence matching.
	ok &= PickerExpect(PickerFuzzyScore("conn", "Connect provider") > PickerFuzzyScore("conn", "Copy session transcript"),
	                   "a prefix scores above a spread-out match");
	ok &= PickerFuzzyScore("conn", "Copy session transcript") >= 0 && PickerFuzzyScore("conn", "Disable code concealment") >= 0;
	ok &= PickerExpect(PickerFuzzyScore("conn", "Switch model") < 0 && PickerFuzzyScore("xyz", "Connect") < 0,
	                   "letters out of order or missing do not match");
	ok &= PickerExpect(PickerFuzzyScore("", "anything") == 0 && PickerFuzzyScore("CON", "connect") > 0,
	                   "an empty query matches everything; case is ignored");
	// Filtering keeps the sections and regroups them by their best item (154117.281).
	PickerSpec palette = PaletteSample();
	Vector<PickerRow> rows = PickerRows(palette, "conn");
	String shape;
	for(const PickerRow& r : rows) shape << (r.IsItem() ? palette.items[r.item].label : r.heading.GetCount() ? "#" + r.heading : String("-")) << "|";
	ok &= PickerExpect(shape == "#Provider|Connect provider|-|#Session|Copy session transcript|Disable code concealment|",
	                   ~("filtered rows: " + shape));
	rows = PickerRows(palette, String());
	ok &= PickerExpect(rows.GetCount() == 7 + 5 + 4 && rows[0].heading == "Suggested" && rows[2].heading.IsEmpty() &&
	                   !rows[2].IsItem(), "without a query every section is listed in order with a blank row between");
	// Height follows the matches: 12 rows at (22,21) for three matches in two sections (154117.281).
	PickerGeometry g = PickerLayout(palette, PickerRows(palette, "conn").GetCount(), screen);
	ok &= PickerExpect(g.box == RectC(22, 21, 60, 12) && g.list_top == 26 && g.list_rows == 6,
	                   "the filtered palette is 60x12 at (22,21) with the list from row 26");
	g = PickerLayout(palette, 100, screen);
	ok &= PickerExpect(g.list_rows == 21 && g.box.Height() == 27, "a long list shows screen rows / 2 - 6 rows");
	// The model picker (151718.272): large, a hint row, 29 rows at (8,13), hint on row 40.
	PickerSpec models;
	models.title = "Select model";
	models.large = true;
	models.hints << "Connect provider" << "ctrl+a" << "Favorite" << "ctrl+f";
	for(int i = 0; i < 30; i++) {
		PickerItem& it = models.items.Add(PickerItem(Format("Model %d", i), "OpenAI", i < 10 ? "" : "OpenAI"));
		it.current = i == 3;
	}
	g = PickerLayout(models, PickerRows(models, String()).GetCount(), screen);
	ok &= PickerExpect(g.box == RectC(8, 13, 88, 29) && g.list_top == 18 && g.list_rows == 21,
	                   "the model picker is 88x29 at (8,13) with 21 list rows");
	PickerState st;
	st.cursor = 3;
	Vector<String> text = PickerText(models, st, screen);
	ok &= PickerExpect(text.GetCount() == 29 && text[1] == "    Select model" + String(' ', 65) + "esc" &&
	                   text[3] == "    Search" && text[5] == "    Model 0 OpenAI" && text[8] == "  \xe2\x97\x8f Model 3 OpenAI" &&
	                   text[27] == "    Connect provider ctrl+a  Favorite ctrl+f",
	                   "title, esc, search placeholder, items with details, the current dot and the hint row");
	// Selection bar: one cell in from each side, bold dark text; the dot non-bold.
	bool bar = false;
	for(const PickerLine& l : PickerLines(models, st, screen))
		if(l.fill_role == PK_SELECTED_BG) {
			bar = l.y == 21 && l.fill_x == 9 && l.fill_cx == 86 && l.runs.GetCount() == 3 &&
			      l.runs[0].role == PK_SELECTED_PLAIN && l.runs[0].x == 10 && l.runs[1].role == PK_SELECTED_TEXT &&
			      l.runs[1].x == 12;
		}
	ok &= PickerExpect(bar, "the selection bar spans cells 9..94 of the current row; the dot sits at cell 10");
	// The sessions picker shape (154008.419): two list rows, 10 rows at (8,22).
	PickerSpec sessions;
	sessions.large = true;
	sessions.title = "Sessions";
	sessions.hints << "rename" << "ctrl+r";
	sessions.items.Add(PickerItem("New session", String(), "Today")).current = true;
	g = PickerLayout(sessions, PickerRows(sessions, String()).GetCount(), screen);
	ok &= PickerExpect(g.box == RectC(8, 22, 88, 10), "a two-row list gives a 10-row panel at (8,22)");
	// No matches keeps one row.
	g = PickerLayout(palette, PickerRows(palette, "qqq").GetCount(), screen);
	st = PickerState();
	st.query = "qqq";
	text = PickerText(palette, st, screen);
	ok &= PickerExpect(g.list_rows == 1 && text.GetCount() == 7 && text[5] == "    No matches" && text[3] == "    qqq",
	                   "no matches: one 'No matches' row and the typed query in the search row");
	// Project tags ("#name"): a prefix filter over the items' tags, case-insensitive; untagged
	// items never match; text after the token still searches the names; the title names the filter.
	PickerSpec threads;
	threads.title = "Threads";
	PickerItem& ta = threads.items.Add(PickerItem("alpha"));
	ta.tag = "OuluBSD";
	PickerItem& tb = threads.items.Add(PickerItem("beta"));
	tb.tag = "kilo";
	threads.items.Add(PickerItem("gamma")); // untagged
	Vector<int> m = PickerMatches(threads, "#ou");
	ok &= PickerExpect(m.GetCount() == 1 && threads.items[m[0]].label == "alpha" &&
	                   PickerMatches(threads, "#KILO").GetCount() == 1 &&
	                   PickerMatches(threads, "#o").GetCount() == 1 &&
	                   PickerMatches(threads, "#").GetCount() == 2 &&
	                   PickerMatches(threads, "#ou bet").IsEmpty(),
	                   "\"#\" filter: prefix, case-insensitive, untagged out, text after the token searches");
	st = PickerState();
	st.query = "#ou";
	st.cursor = 0;
	text = PickerText(threads, st, screen);
	ok &= PickerExpect(!text.IsEmpty() && text[1].StartsWith("    Threads #ou"), "the title names an active filter: " +
	                   (text.IsEmpty() ? String() : text[1]));
	// The dropdown form (153839.186): rows right above the anchor, bars at the sides, two columns.
	PickerSpec slash;
	slash.dropdown = true;
	slash.items.Add(PickerItem("/compact", "Compact session"));
	slash.items.Add(PickerItem("/copy", "Copy the last answer"));
	slash.items.Add(PickerItem("/help", "Show the keys"));
	for(int i = 0; i < 12; i++) slash.items.Add(PickerItem(Format("/extra%d", i), "more"));
	Rect anchor(0, 47, 104, 53);
	g = PickerLayout(slash, PickerRows(slash, String()).GetCount(), screen, anchor);
	ok &= PickerExpect(g.box == Rect(2, 37, 102, 47) && g.list_rows == 10, "the slash popup: 10 rows 37..46, cells 2..101");
	st = PickerState();
	st.query = "co";
	st.cursor = 0;
	text = PickerText(slash, st, screen, anchor);
	ok &= PickerExpect(text.GetCount() == 2 && text[0].StartsWith("\xe2\x94\x83 /compact" + String(' ', 24) + "Compact session") &&
	                   text[1].StartsWith("\xe2\x94\x83 /copy"), "the filtered slash popup shrinks to its matches");
	Vector<PickerLine> dl = PickerLines(slash, st, screen, anchor);
	ok &= PickerExpect(dl.GetCount() == 2 && dl[0].y == 45 && dl[0].fill_role == PK_SELECTED_BG && dl[0].fill_x == 3 &&
	                   dl[0].fill_cx == 98 && dl[0].runs[1].x == 101 && dl[0].runs[3].x == 36,
	                   "the dropdown sits on the anchor; selection cells 3..100, bars at 2 and 101, description at 36");
	// Dimming: black at alpha 150 over kilo's colors (154117.281).
	ok &= PickerExpect(DimColor(Color(250, 250, 249), 150) == Color(103, 103, 103) &&
	                   DimColor(Color(255, 221, 0), 150) == Color(105, 91, 0) &&
	                   DimColor(Color(12, 10, 9), 150) == Color(5, 4, 4) && IsNull(DimColor(Null, 150)) &&
	                   DimColor(Color::Special(3), 150) == Color::Special(3),
	                   "the backdrop dims RGB colors as black at alpha 150; Null and palette slots stay");
	// Palette slots (Task72): the terminal's palette in the TUI, xterm's default palette in the GUI,
	// one mapping for every role lookup.
	ok &= PickerExpect(SlotRgb(0) == Black() && SlotRgb(4) == Color(0, 0, 238) && SlotRgb(6) == Color(0, 205, 205) &&
	                   SlotRgb(12) == Color(92, 92, 255) && SlotRgb(15) == White(), "xterm's default palette for slots 0..15");
#ifdef PLATFORM_TUI
	Color slot6 = Color::Special(6);
#else
	Color slot6 = SlotRgb(6);
#endif
	ThemeRole slot_role;
	slot_role.color = Color::Special(6);
	ok &= PickerExpect(ThemeColor(Color::Special(6)) == slot6 && slot_role.Ink(Red()) == slot6 && IsNull(ThemeColor(Null)) &&
	                   ThemeColor(Color(1, 2, 3)) == Color(1, 2, 3), "a slot role paints its slot (TUI) or the slot's RGB (GUI)");
	// The panel control: cursor movement, wrap, typing and the initial current item.
	PickerPanel p;
	p.SetScreen(screen);
	p.Set(models);
	ok &= PickerExpect(p.GetCursorItem() == 3, "the current item is selected first");
	p.Key(K_UP, 1); p.Key(K_UP, 1); p.Key(K_UP, 1); p.Key(K_UP, 1);
	ok &= PickerExpect(p.GetCursorItem() == 29, "Up on the first item wraps to the last");
	p.Key('1', 1); p.Key('2', 1);
	ok &= PickerExpect(p.GetQuery() == "12" && p.GetCursorItem() == 12 && p.GetMatchCount() == 1,
	                   "typing filters and selects the first match");
	p.Key(K_BACKSPACE, 1);
	ok &= PickerExpect(p.GetQuery() == "1" && p.GetMatchCount() == 12, "Backspace edits the query");
	int picked = -1;
	p.WhenPick = [&](int i) { picked = i; };
	p.Key(K_ENTER, 1);
	ok &= PickerExpect(picked == p.GetCursorItem() && picked >= 0, "Enter picks the selected item");
	// Actions (Task50): the first ctrl+d marks the item (its confirm text on the danger bar), the
	// second acts; a move or another key drops the mark; key releases and modifiers do not.
	PickerSpec acts = sessions;
	acts.items.Add(PickerItem("Other thread", String(), "Today"));
	acts.actions.Add(PickerAction(K_CTRL_D, 1, "Press ctrl+d again to confirm"));
	acts.actions.Add(PickerAction(K_CTRL_R, 2));
	PickerPanel ap;
	ap.SetScreen(screen);
	ap.Set(acts);
	int code = -1, item = -1;
	ap.WhenAction = [&](int c, int i) { code = c; item = i; };
	ap.Key(K_CTRL_D, 1);
	ap.Key(K_CTRL_D | K_KEYUP, 1);
	ap.Key(K_CTRL_KEY | K_KEYUP, 1);
	text = PickerText(acts, ap.GetState(), screen);
	bool danger = false;
	for(const PickerLine& l : PickerLines(acts, ap.GetState(), screen))
		danger |= l.fill_role == PK_DANGER && l.y == 28 && l.fill_x == 9 && l.fill_cx == 86;
	ok &= PickerExpect(code < 0 && ap.GetState().confirm == 0 && text.GetCount() == 11 &&
	                   text[6] == "  \xe2\x97\x8f Press ctrl+d again to confirm" && danger,
	                   "the first ctrl+d marks the item: its confirm text on the picker_danger bar");
	ap.Key(K_CTRL_D, 1);
	ok &= PickerExpect(code == 1 && item == 0 && ap.GetState().confirm < 0, "the second ctrl+d acts on it");
	code = -1;
	ap.Key(K_CTRL_D, 1);
	ap.Key(K_DOWN, 1);
	ap.Key(K_CTRL_D, 1);
	ok &= PickerExpect(code < 0 && ap.GetState().confirm == 1 && ap.GetCursorItem() == 1,
	                   "a cursor move drops the mark; ctrl+d marks the next item");
	ap.Key('q', 1);
	ap.Key(K_BACKSPACE, 1);
	ok &= PickerExpect(code < 0 && ap.GetState().confirm < 0, "another key drops the mark");
	ap.Key(K_CTRL_R, 1);
	ok &= PickerExpect(code == 2 && item == ap.GetCursorItem(), "an action without a confirm text acts at once");
	// The provider and model choosers become pickers only where the role table says so.
	String theme = ActiveThemeName();
	PopupSpec vendor;
	vendor.id = "vendor";
	vendor.message = "Choose an LLM vendor:";
	vendor.rows << "Anthropic" << "Google" << "OpenAI" << "OpenRouter*";
	PopupSpec chooser;
	chooser.id = "model";
	chooser.message = "Choose a OpenRouter model:";
	chooser.rows << "openai/gpt-6-luna" << "openai/gpt-6.1-terra*";
	PickerSpec vp, mp;
	SelectTheme("noctium");
	ok &= PickerExpect(!PopupAsPicker(vendor, vp) && !PopupAsPicker(chooser, mp), "noctium keeps its popup boxes");
	ok &= PickerExpect(IsNull(ActiveTheme().screen_bg.color), "noctium: Null papers keep the Chameleon paper in the GUI");
	SelectTheme("kilo");
	ok &= PickerExpect(ActiveTheme().screen_bg.Ink(Null) == Color(12, 10, 9) && IsNull(ActiveTheme().table_bg.color),
	                   "kilo: Null papers (the thread rows) show the dark screen paper in the GUI (Task74)");
	Vector<bool> ready;
	ready << false << false << true << true;
	ok &= PickerExpect(PopupAsPicker(vendor, vp, ready) && PopupAsPicker(chooser, mp), "kilo: picker_panels");
	ok &= PickerExpect(vp.title == "Connect a provider" && !vp.large && vp.focus == 0 && vp.items.GetCount() == 4 &&
	                   vp.items[3].label == "OpenRouter" && vp.items[3].current && vp.items[3].ok && !vp.items[0].ok &&
	                   vp.items[2].ok && vp.items[3].value == 3, "the vendor picker: ✓ for a key, ● for the current one");
	PickerState vs;
	vs.cursor = 0;
	Vector<String> vt = PickerText(vp, vs, screen);
	ok &= PickerExpect(vt.GetCount() == 10 && vt[7] == "  \xe2\x9c\x93 OpenAI" && vt[8] == "  \xe2\x97\x8f OpenRouter" &&
	                   PickerLayout(vp, 4, screen).box == RectC(22, 22, 60, 10),
	                   "the gutter: \xe2\x9c\x93 for a vendor with a key, \xe2\x97\x8f for the current one; 60x10 at (22,22)");
	ok &= PickerExpect(mp.title == "Select model" && mp.large && mp.focus < 0 && mp.items[1].label == "openai/gpt-6.1-terra" &&
	                   mp.items[1].current && mp.items[1].detail == "OpenRouter" && mp.hints.GetCount() == 4,
	                   "the model picker: model, provider, the current model selected first");
	PopupSpec other;
	other.id = "welcome";
	ok &= PickerExpect(!PopupAsPicker(other, vp), "other popups stay popup boxes");
	SelectTheme(theme);
	if(ok) Cout() << "PICKER_TEST_PASS\n";
	return ok;
}

}
