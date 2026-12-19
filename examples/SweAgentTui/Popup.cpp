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
	w.DrawRect(sz, SColorPaper());
#endif
}

void PaintRoleBackground(Draw& w, Size sz, const ThemeRole& role)
{
	if(IsNull(role.color))
		PaintDefaultPaper(w, sz);
	else
		w.DrawRect(sz, role.color);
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

static int Cells(const String& utf8)
{
	return ToUnicode(utf8, CHARSET_UTF8).GetCount();
}

static Vector<String> MessageLines(const PopupSpec& spec)
{
	return spec.message.IsEmpty() ? Vector<String>() : Split(spec.message, '\n', false);
}

Size PopupBoxCells(const PopupSpec& spec)
{
	Vector<String> lines = MessageLines(spec);
	int width = max(1, spec.min_width);
	for(const String& line : lines)
		width = max(width, Cells(line));
	for(const String& row : spec.rows)
		width = max(width, Cells(row));
	int height = lines.GetCount() + (spec.rows.GetCount() ? 1 + spec.rows.GetCount() : 0) +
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
	cells_ = PopupBoxCells(spec_);
	Size cs = CellSize();
	SetRect(0, 0, cells_.cx * cs.cx, cells_.cy * cs.cy);
	int width = cells_.cx - 2;
	Vector<String> lines = MessageLines(spec_);
	int y = 1;
	if(lines.GetCount()) {
		text_.SetText(spec_.message);
		Add(text_.LeftPos(cs.cx, width * cs.cx).TopPos(y * cs.cy, lines.GetCount() * cs.cy));
		y += lines.GetCount();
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
	if(spec_.rows.GetCount())
		y++;
	for(int i = 0; i < spec_.rows.GetCount(); i++) {
		Row& row = rows_.Add();
		row.box = this;
		row.SetFrame(NullFrame());
		row.SetLabel(spec_.rows[i]);
		row.WhenAction = [=] { Pick(i); };
		Add(row.LeftPos(cs.cx, width * cs.cx).TopPos((y + i) * cs.cy, cs.cy));
	}
	if(spec_.input)
		ActiveFocus(input_);
	else if(rows_.GetCount())
		ActiveFocus(rows_[0]);
}

static const int ROW_CODE = 100; // Break codes for rows: clear of IDOK and IDCANCEL

void PopupBox::Pick(int i)
{
	Break(ROW_CODE + i);
}

void PopupBox::Move(int delta)
{
	int n = rows_.GetCount();
	if(n == 0)
		return;
	int at = 0;
	for(int i = 0; i < n; i++)
		if(rows_[i].HasFocus())
			at = i;
	rows_[(at + delta + n) % n].SetFocus();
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
		Break(IDCANCEL);
		return true;
	}
	if(key == K_UP || key == K_DOWN) {
		Move(key == K_UP ? -1 : 1);
		return true;
	}
	if(key == K_ENTER && spec_.input) {
		Break(IDOK);
		return true;
	}
	return TopWindow::Key(key, count);
}

PopupResult PopupBox::Run()
{
	int code = Execute();
	PopupResult result;
	if(code == IDOK && spec_.input) {
		result.choice = 0;
		result.input = ~input_;
	}
	else if(code >= ROW_CODE && code < ROW_CODE + rows_.GetCount())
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
