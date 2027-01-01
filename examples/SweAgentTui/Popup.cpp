#include "Popup.h"
#ifdef PLATFORM_TUI
#include <CtrlCore/TuiFontSys.h>
#include <CtrlCore/TuiDraw.h>
#endif
#include <TerminalCore/Cell.h>

namespace Upp {

Size CellSize()
{
#ifdef PLATFORM_TUI
	return TuiCellSize();
#else
	Font f = Monospace();
	return Size(max(1, f.GetAveWidth()), max(1, f.GetCy()));
#endif
}

void PaintDefaultPaper(Draw& w, Size sz)
{
#ifdef PLATFORM_TUI
	// DrawRect(Null) is transparent in CtrlCore; clear only visible cells
	// through the TUI cell buffer so the terminal's default paper survives.
	if(TuiDraw *tw = dynamic_cast<TuiDraw *>(&w)) {
		Size cell = CellSize(), screen = TheTuiScreen().GetSize();
		Point origin = tw->GetOffset();
		for(int y = 0; y < sz.cy; y += cell.cy)
			for(int x = 0; x < sz.cx; x += cell.cx) {
				int sx = FloorDiv(origin.x + x, cell.cx), sy = FloorDiv(origin.y + y, cell.cy);
				if(sx >= 0 && sy >= 0 && sx < screen.cx && sy < screen.cy &&
				   w.IsPainting(x, y, cell.cx, cell.cy)) {
					VTCell blank; blank.chr = ' ';
					TheTuiScreen().Fill(RectC(sx, sy, 1, 1), blank);
				}
			}
	}
#else
	w.DrawRect(sz, ActiveTheme().screen_bg.Ink(SColorPaper()));
#endif
}

void PaintRoleBackground(Draw& w, Size sz, const ThemeRole& role)
{
	if(IsNull(role.color))
		PaintDefaultPaper(w, sz);
	else
		w.DrawRect(sz, role.Ink(Null));
}

void ApplyRoleInk(Draw& w, Size sz, const ThemeRole& role)
{
	ApplyRoleInk(w, Rect(sz), role);
}

void ApplyRoleInk(Draw& w, const Rect& r, const ThemeRole& role)
{
	if(!IsNull(role.color))
		return;
#ifdef PLATFORM_TUI
	if(TuiDraw *tw = dynamic_cast<TuiDraw *>(&w)) {
		Size cell = CellSize(), screen = TheTuiScreen().GetSize();
		Point origin = tw->GetOffset();
		for(int y = r.top; y < r.bottom; y += cell.cy)
			for(int x = r.left; x < r.right; x += cell.cx) {
				int sx = FloorDiv(origin.x + x, cell.cx), sy = FloorDiv(origin.y + y, cell.cy);
				if(sx >= 0 && sy >= 0 && sx < screen.cx && sy < screen.cy &&
				   w.IsPainting(x, y, cell.cx, cell.cy))
					TheTuiScreen().At(sx, sy).ink = Null;
			}
	}
#endif
}

#ifndef PLATFORM_TUI
// The part of cell `r` that a bar or block glyph covers in a terminal; empty for other characters.
static Rect BlockGlyphRect(wchar c, const Rect& r)
{
	int half = r.Height() / 2, bar = max(2, r.Width() / 4), left = r.left + (r.Width() - bar) / 2;
	switch(c) {
	case 0x2503: return Rect(left, r.top, left + bar, r.bottom);            // ┃
	case 0x2579: return Rect(left, r.top, left + bar, r.top + half);        // ╹
	case 0x2580: return Rect(r.left, r.top, r.right, r.top + half);         // ▀
	case 0x2584: return Rect(r.left, r.top + half, r.right, r.bottom);      // ▄
	case 0x2588: return r;                                                  // █
	}
	return Rect(0, 0, 0, 0);
}
#endif

void DrawCellText(Draw& w, int x, int y, const wchar *text, int n, Font font, Color ink, const int *dx, Point cell)
{
#ifndef PLATFORM_TUI
	Size cs = CellSize();
	if(IsNull(cell)) cell = Point(x, y);
	Buffer<wchar> rest(max(n, 1));
	bool blocks = false;
	for(int i = 0, cx = cell.x; i < n; i++) {
		int advance = dx ? dx[i] : cs.cx;
		Rect r = BlockGlyphRect(text[i], RectC(cx, cell.y, advance, cs.cy));
		rest[i] = r.IsEmpty() ? text[i] : ' ';
		if(!r.IsEmpty()) { w.DrawRect(r, ink); blocks = true; }
		cx += advance;
	}
	if(blocks) {
		w.DrawText(x, y, ~rest, font, ink, n, dx);
		return;
	}
#endif
	w.DrawText(x, y, text, font, ink, n, dx);
}

void DrawCellText(Draw& w, int x, int y, const WString& text, Font font, Color ink)
{
	DrawCellText(w, x, y, ~text, text.GetCount(), font, ink);
}

static int Cells(const String& utf8)
{
	return ToUnicode(utf8, CHARSET_UTF8).GetCount();
}

static const int ROW_CODE = 100; // Break codes for rows: clear of IDOK and IDCANCEL

Size PopupScreenCells()
{
	Size cs = CellSize();
#ifdef PLATFORM_TUI
	(void)cs;
	return TheTuiScreen().GetSize();
#else
	Ctrl *w = Ctrl::GetActiveWindow();
	while(w && dynamic_cast<PopupBox *>(w) && w->GetOwner())
		w = w->GetOwner()->GetTopCtrl();
	Size area = w ? w->GetSize() : Ctrl::GetPrimaryWorkArea().GetSize();
	return Size(area.cx / max(1, cs.cx), area.cy / max(1, cs.cy));
#endif
}

static bool FillsScreen(const PopupSpec& spec, Size screen)
{
	return spec.fill && screen.cx > 6 && screen.cy > 6;
}

Vector<String> PopupMessageLines(const PopupSpec& spec, Size screen)
{
	Vector<String> lines = spec.message.IsEmpty() ? Vector<String>() : Split(spec.message, '\n', false);
	if(!FillsScreen(spec, screen))
		return lines;
	// Hard wrap, as in noctium's question box ("...from OpenRout" / "er)").
	int width = max(1, screen.cx - 4 - 3);
	Vector<String> wrapped;
	for(const String& line : lines) {
		WString w = ToUnicode(line, CHARSET_UTF8);
		if(w.IsEmpty())
			wrapped.Add();
		for(int i = 0; i < w.GetCount(); i += width)
			wrapped.Add(FromUnicode(w.Mid(i, width), CHARSET_UTF8));
	}
	return wrapped;
}

Vector<int> FilterPopupRows(const Vector<String>& rows, const String& query)
{
	Vector<int> items;
	WString q = ToLower(ToUnicode(query, CHARSET_UTF8));
	for(int i = 0; i < rows.GetCount(); i++)
		if(q.IsEmpty() || ToLower(ToUnicode(rows[i], CHARSET_UTF8)).Find(q) >= 0)
			items.Add(i);
	return items;
}

// Visible row slots: all rows, or as many as fit a tall box.
static int VisibleRows(const PopupSpec& spec, Size screen)
{
	int n = spec.rows.GetCount();
	if(!spec.tall || screen.cy <= 0 || n == 0)
		return n;
	int fixed = PopupMessageLines(spec, screen).GetCount() + 1 + 2; // message, blank row, border
	return minmax(screen.cy - 2 - fixed, 1, n);
}

Size PopupBoxCells(const PopupSpec& spec, Size screen)
{
	if(FillsScreen(spec, screen))
		return Size(screen.cx - 4, screen.cy - 4);
	Vector<String> lines = PopupMessageLines(spec, screen);
	int width = max(1, spec.min_width);
	for(const String& line : lines)
		width = max(width, Cells(line));
	for(const String& row : spec.rows)
		width = max(width, Cells(row));
	int rows = VisibleRows(spec, screen);
	int height = lines.GetCount() + (rows ? 1 + rows : 0) +
	             (spec.input ? 1 + max(0, spec.spare_rows) : 0);
	return Size(width + 2, max(1, height) + 2);
}

void PopupBox::Text::Paint(Draw& w)
{
	const Theme& t = ActiveTheme();
	PaintRoleBackground(w, GetSize(), t.popup_bg);
	Font font = t.popup_text.Apply(Monospace());
	Color ink = t.popup_text.Ink(SColorText());
	Vector<String> lines = Split(GetText(), '\n', false);
	int cy = CellSize().cy;
	for(int i = 0; i < lines.GetCount(); i++)
		w.DrawText(0, i * cy, ToUnicode(lines[i], CHARSET_UTF8), font, ink);
	ApplyRoleInk(w, GetSize(), t.popup_text);
}

void PopupBox::Row::Paint(Draw& w)
{
	const Theme& t = ActiveTheme();
	bool focus = HasFocus();
	const ThemeRole& text = focus ? t.focus_text : t.popup_text;
	PaintRoleBackground(w, GetSize(), focus ? t.focus_bg : t.popup_bg);
	// Padded to the row width, so the whole row carries the text role (as in noctium).
	WString label = ToUnicode(GetLabel(), CHARSET_UTF8);
	int cells = GetSize().cx / CellSize().cx;
	if(label.GetCount() < cells)
		label.Cat(' ', cells - label.GetCount());
	w.DrawText(0, 0, label, text.Apply(Monospace()), text.Ink(SColorText()));
	ApplyRoleInk(w, GetSize(), text);
}

void PopupBox::Input::Paint(Draw& w)
{
	EditString::Paint(w);
	ApplyRoleInk(w, GetSize(), ActiveTheme().input_text);
}

bool PopupBox::Row::Key(dword key, int count)
{
	if(key == K_ENTER || key == K_SPACE) {
		WhenAction();
		return true;
	}
	return Button::Key(key, count);
}

PopupBox::PopupBox(const PopupSpec& spec) : spec_(spec)
{
	const Theme& t = ActiveTheme();
	FrameLess();
	Size screen = spec_.tall || spec_.fill ? PopupScreenCells() : Size(0, 0);
	cells_ = PopupBoxCells(spec_, screen);
	Size cs = CellSize();
	SetRect(0, 0, cells_.cx * cs.cx, cells_.cy * cs.cy);
	int width = cells_.cx - 2;
	Vector<String> lines = PopupMessageLines(spec_, screen);
	String shown = Join(lines, "\n");
	int shown_h = lines.GetCount();
	if(spec_.scroll && lines.GetCount()) {
		// NOT pick(lines): in this build pick() left the SOURCE vector emptied, so the
		// lines.GetCount() guards below skipped the message control entirely (Seppo
		// 2027-01-01: every scroll-mode popup rendered as an empty box). Vector here is
		// move-only (no copy assign), hence the explicit element loop.
		for(int i = 0; i < lines.GetCount(); i++)
			msg_all_.Add(lines[i]);
		int reserved = 0;
		if(spec_.rows.GetCount())
			reserved = spec_.rows.GetCount() + 1; // rows + the blank separator line
		if(spec_.input)
			reserved += 1 + max(0, spec_.spare_rows);
		msg_view_ = max(2, cells_.cy - 2 - reserved);
		msg_scrollable_ = msg_all_.GetCount() > msg_view_;
		msg_page_ = msg_scrollable_ ? msg_view_ - 1 : msg_view_;
		shown = WindowText(shown_h);
	}
	int y = 1;
	if(lines.GetCount()) {
		text_.SetText(shown);
		Add(text_.LeftPos(cs.cx, width * cs.cx).TopPos(y * cs.cy, shown_h * cs.cy));
		y += shown_h;
	}
	if(spec_.input) {
		input_.SetFrame(NullFrame());
		input_.NoBackground();
		input_.SetFont(t.input_text.Apply(Monospace()));
		input_.SetColor(t.input_text.Ink(SColorText()));
		input_.Password(spec_.masked);
		if(!spec_.initial.IsEmpty()) {
			input_ <<= spec_.initial.ToWString();
			input_.SelectAll();
		}
		Add(input_.LeftPos(cs.cx, width * cs.cx).TopPos(y * cs.cy, cs.cy));
		y++;
	}
	if(spec_.rows.GetCount()) {
		if(spec_.search)
			Add(query_line_.LeftPos(cs.cx, width * cs.cx).TopPos(y * cs.cy, cs.cy));
		y++;
	}
	int visible = FillsScreen(spec_, screen) ? spec_.rows.GetCount() : VisibleRows(spec_, screen);
	if(FillsScreen(spec_, screen))
		y = cells_.cy - 1 - visible;
	for(int i = 0; i < visible; i++) {
		Row& row = rows_.Add();
		row.box = this;
		row.SetFrame(NullFrame());
		row.WhenAction = [=] { Pick(i); };
		Add(row.LeftPos(cs.cx, width * cs.cx).TopPos((y + i) * cs.cy, cs.cy));
	}
	items_ = FilterPopupRows(spec_.rows, String());
	cursor_ = minmax(spec_.focus, 0, max(0, items_.GetCount() - 1));
	top_ = max(0, cursor_ - visible + 1);
	if(spec_.search)
		WantFocus();
	if(spec_.input)
		ActiveFocus(input_);
	ShowItems();
}

void PopupBox::ShowItems()
{
	int visible = rows_.GetCount();
	top_ = minmax(top_, 0, max(0, items_.GetCount() - visible));
	for(int i = 0; i < visible; i++) {
		int item = top_ + i;
		bool shown = item < items_.GetCount();
		rows_[i].SetLabel(shown ? spec_.rows[items_[item]] : String());
		rows_[i].Show(shown);
		rows_[i].Refresh();
	}
	if(spec_.search)
		query_line_.SetText(query_.IsEmpty() ? String() : "Search: " + query_);
	if(spec_.input)
		return;
	int slot = cursor_ - top_;
	if(slot >= 0 && slot < visible && cursor_ < items_.GetCount()) {
		if(IsOpen())
			rows_[slot].SetFocus();
		else
			ActiveFocus(rows_[slot]);
	}
	else if(IsOpen())
		SetFocus();
}

void PopupBox::Filter()
{
	items_ = FilterPopupRows(spec_.rows, query_);
	cursor_ = top_ = 0;
	ShowItems();
}

void PopupBox::Pick(int slot)
{
	int item = top_ + slot;
	if(item >= 0 && item < items_.GetCount())
		Break(ROW_CODE + items_[item]);
}

// The reader-mode window: msg_page_ content lines plus, when scrollable, a right-
// aligned position hint on the last viewport line. Returns the shown line count.
String PopupBox::WindowText(int& shown_lines)
{
	int n = msg_all_.GetCount();
	int width = cells_.cx - 2;
	int content = msg_scrollable_ ? max(1, msg_view_ - 1) : msg_view_;
	content = min(content, n);
	String out;
	for(int i = msg_top_; i < msg_top_ + content; i++) {
		if(out.GetCount())
			out << "\n";
		out << msg_all_[i];
	}
	shown_lines = content;
	if(msg_scrollable_) {
		int last = max(0, n - content);
		String hint = Format(" [%d-%d/%d] PgUp/PgDn", msg_top_ + 1, msg_top_ + content, n);
		int pad = width - Cells(hint);
		if(pad > 0)
			hint = String(' ', pad) + hint;
		out << "\n" << hint;
		shown_lines++;
	}
	return out;
}

void PopupBox::UpdateMessage()
{
	int shown;
	text_.SetText(WindowText(shown));
	text_.Refresh();
}

void PopupBox::Move(int delta, bool wrap)
{
	int n = items_.GetCount();
	if(n == 0)
		return;
	cursor_ = wrap ? (cursor_ + delta % n + n) % n : minmax(cursor_ + delta, 0, n - 1);
	int visible = rows_.GetCount();
	if(cursor_ < top_)
		top_ = cursor_;
	else if(cursor_ >= top_ + visible)
		top_ = cursor_ - visible + 1;
	ShowItems();
}

void PopupBox::Paint(Draw& w)
{
	const Theme& t = ActiveTheme();
	Size sz = GetSize(), cs = CellSize();
	PaintRoleBackground(w, sz, t.popup_bg);
	Font font = t.popup_border.Apply(Monospace());
	Color ink = t.popup_border.Ink(SColorText());
	int inner = cells_.cx - 2;
	WString horizontal(0x2500, inner);
	w.DrawText(0, 0, WString(0x250c, 1) + horizontal + WString(0x2510, 1), font, ink);
	for(int y = 1; y < cells_.cy - 1; y++) {
		w.DrawText(0, y * cs.cy, WString(0x2502, 1), font, ink);
		w.DrawText((cells_.cx - 1) * cs.cx, y * cs.cy, WString(0x2502, 1), font, ink);
	}
	w.DrawText(0, (cells_.cy - 1) * cs.cy, WString(0x2514, 1) + horizontal + WString(0x2518, 1), font, ink);
	ApplyRoleInk(w, sz, t.popup_border);
}

bool PopupBox::Key(dword key, int count)
{
	if(key == K_ESCAPE) {
		if(spec_.search && !query_.IsEmpty()) {
			query_.Clear();
			Filter();
		}
		else
			Break(IDCANCEL);
		return true;
	}
	if(msg_scrollable_ && (key == K_UP || key == K_DOWN || key == K_PAGEUP ||
	                       key == K_PAGEDOWN || key == K_HOME || key == K_END)) {
		// Reader mode pages the MESSAGE; row selection stays on Enter/focus.
		int last = max(0, msg_all_.GetCount() - msg_page_);
		switch(key) {
		case K_UP:       msg_top_ = max(0, msg_top_ - 1); break;
		case K_DOWN:     msg_top_ = min(last, msg_top_ + 1); break;
		case K_PAGEUP:   msg_top_ = max(0, msg_top_ - msg_page_); break;
		case K_PAGEDOWN: msg_top_ = min(last, msg_top_ + msg_page_); break;
		case K_HOME:     msg_top_ = 0; break;
		case K_END:      msg_top_ = last; break;
		}
		UpdateMessage();
		return true;
	}
	if(key == K_UP || key == K_DOWN) {
		Move(key == K_UP ? -1 : 1);
		return true;
	}
	// Home and End jump to the first and the last row of every list (menus too, SI-TEST C4);
	// PgUp/PgDn move by pages in a list that scrolls.
	if(!spec_.input && (key == K_HOME || key == K_END)) {
		Move(key == K_HOME ? -items_.GetCount() : items_.GetCount(), false);
		return true;
	}
	if(!spec_.input && rows_.GetCount() < spec_.rows.GetCount()) {
		int page = max(1, rows_.GetCount() - 1);
		switch(key) {
		case K_PAGEUP:   Move(-page, false); return true;
		case K_PAGEDOWN: Move(page, false); return true;
		}
	}
	if(spec_.search && !spec_.input) {
		if(key == K_BACKSPACE) {
			if(!query_.IsEmpty()) {
				WString q = ToUnicode(query_, CHARSET_UTF8);
				query_ = FromUnicode(q.Left(q.GetCount() - 1), CHARSET_UTF8);
				Filter();
			}
			return true;
		}
		if(key > ' ' && key < K_CHAR_LIM && key != 127) {
			query_ << FromUnicode(WString((wchar)key, 1), CHARSET_UTF8);
			Filter();
			return true;
		}
	}
	if(key == K_ENTER && spec_.input) {
		Break(IDOK);
		return true;
	}
	return TopWindow::Key(key, count);
}

int PopupBox::FocusedRow() const
{
	return spec_.input || cursor_ < 0 || cursor_ >= items_.GetCount() ? -1 : items_[cursor_];
}

PopupResult PopupBox::Run()
{
	int code = Execute();
	PopupResult result;
	if(code == IDOK && spec_.input) {
		result.choice = 0;
		result.input = ~input_;
	}
	else if(code >= ROW_CODE && code < ROW_CODE + spec_.rows.GetCount())
		result.choice = code - ROW_CODE;
	return result;
}

PopupBackdrop::PopupBackdrop()
{
	Title("SweAgent");
	SetRect(0, 0, 800, 560);
}

void PopupBackdrop::Paint(Draw& w)
{
	PaintDefaultPaper(w, GetSize());
}

PopupResult RunPopup(const PopupSpec& spec)
{
	PopupBox box(spec);
	return box.Run();
}

}
