#include "FrontPage.h"
#include "Popup.h"       // PaintDefaultPaper, PopupBackdrop, PopupScreenCells
#include "Theme.h"
#include "ExitSummary.h" // BzrLogo

namespace Upp {

String FrontPageThreadName(const String& message)
{
	String name;
	for(const String& line : Split(message, '\n', false)) {
		name = TrimBoth(line);
		if(!name.IsEmpty()) break;
	}
	if(name.GetCount() > 32) {
		WString u = ToUnicode(name, CHARSET_UTF8);
		u = u.Left(31);
		u.Cat((wchar)0x2026); // the truncation ellipsis, appended as a character
		name = FromUnicode(u, CHARSET_UTF8);
	}
	return name.IsEmpty() ? String("New thread") : name;
}

// A full-screen frameless window that paints itself from theme roles and takes every key:
// the prompt is a real single-line edit -- printable chars insert at the caret, arrows/Home/
// End move it, Backspace/Delete cut around it, Ctrl-U/Ctrl-K cut the line like the composer's,
// and Enter (or Ctrl-D) accepts a non-empty prompt while Esc cancels. Like the other panels it
// never tests the theme name -- the front_page flag decides whether it exists at all.
class FrontPageBox : public TopWindow {
	WString buf_;
	int cur_ = 0; // the caret into buf_, in wide chars

	void Line(Draw& w, const Size& cs, int x, int y, const String& s, const ThemeRole& role) const
	{
		w.DrawText(x * cs.cx, y * cs.cy, ToUnicode(s, CHARSET_UTF8), role.Apply(Monospace()), role.Ink(SColorText()));
	}

	static String Edge(int cells, wchar ch)
	{
		WString u;
		for(int i = 0; i < cells; i++) u.Cat(ch);
		return FromUnicode(u, CHARSET_UTF8);
	}

	static String One(wchar ch) { return Edge(1, ch); }

public:
	FrontPageBox()
	{
		Title("SweAgent");
		FrameLess();
		Size cs = CellSize(), sc = PopupScreenCells();
		SetRect(0, 0, sc.cx * cs.cx, sc.cy * cs.cy);
	}

	String Text() const { return TrimBoth(FromUnicode(buf_, CHARSET_UTF8)); }

	void Paint(Draw& w) override
	{
		const Theme& t = ActiveTheme();
		PaintDefaultPaper(w, GetSize());
		Size cs = CellSize();
		int cx = GetSize().cx / cs.cx, cy = GetSize().cy / cs.cy;
		// The logo sits a third down the screen, centered as kilo centers its own.
		const ThemeRole& logo_role = IsNull(t.exit_logo.color) ? t.popup_text : t.exit_logo;
		Vector<String> logo = BzrLogo();
		int lx = max(0, (cx - 14) / 2), ly = max(1, cy / 3 - 3);
		for(int i = 0; i < logo.GetCount(); i++)
			Line(w, cs, lx, ly + i, logo[i], logo_role);
		// The composer panel below it insets as kilo's front page does (kilo-20261219-151109.139:
		// one seventh of the width per side, walls at 15 and 89 on 104 columns) -- and, like
		// kilo's, is an open box: no top edge, no right wall, just the left ┃ column over a paper
		// strip and the ╹▀ bottom edge, the text two cells inside the wall. Only the front page
		// has this shape; the thread view's composer stays full-bleed there (kilo-...-153839.186).
		int m = max(2, (cx + 3) / 7), wr = cx - m;
		int by = ly + logo.GetCount() + 2;
		// Kilo draws this box -- walls, ╹ corner and hint alike -- in its muted tone (the ┃ of
		// 151109.139 is #a6a09b), not the dark picker border the panels use.
		const ThemeRole& muted = IsNull(t.picker_muted.color) ? t.popup_text : t.picker_muted;
		const ThemeRole& input = IsNull(t.input_text.color) ? t.popup_text : t.input_text;
		Color paper = t.composer_bg.Ink(SColorFace());
		for(int dy = 0; dy < 4; dy++) // the four rows above the edge carry the paper strip
			w.DrawRect((m + 1) * cs.cx, (by + dy) * cs.cy, (wr - m) * cs.cx, cs.cy, paper);
		for(int dy = 0; dy < 4; dy++)
			Line(w, cs, m, by + dy, One(0x2503), muted);             // the single left wall
		int avail = max(0, wr - m - 2);
		int take = min(buf_.GetCount(), max(0, avail - 2));
		WString p;
		p.Cat((wchar)'>');
		p.Cat(' ');
		for(int i = 0; i < take; i++)
			p.Cat(buf_[i]);
		Line(w, cs, m + 3, by + 1, FromUnicode(p, CHARSET_UTF8), input);
		// The caret: a ▏ bar in the text's tone after the text when it sits at the end (as in
		// kilo's capture), or the character under it highlighted when moving through the line.
		if(cur_ <= take && cur_ < avail) {
			int x = m + 5 + cur_;
			if(cur_ < take) {
				const ThemeRole& sel_bg = t.picker_selected_bg;
				const ThemeRole& sel_tx = IsNull(t.picker_selected_text.color) ? input : t.picker_selected_text;
				w.DrawRect(x * cs.cx, (by + 1) * cs.cy, cs.cx, cs.cy, sel_bg.Ink(SColorFace()));
				w.DrawText(x * cs.cx, (by + 1) * cs.cy, WString(buf_[cur_], 1),
				           sel_tx.Apply(Monospace()), sel_tx.Ink(SColorText()));
			}
			else
				w.DrawText(x * cs.cx, (by + 1) * cs.cy, WString((wchar)0x258F, 1),
				           input.Apply(Monospace()), input.Ink(SColorText()));
		}
		String hint = "Enter starts a new thread \xc2\xb7 Esc opens the threads";
		WString h = ToUnicode(hint, CHARSET_UTF8);
		if(h.GetCount() > wr - m - 2) hint = FromUnicode(h.Left(wr - m - 2), CHARSET_UTF8);
		Line(w, cs, m + 3, by + 3, hint, muted);
		Line(w, cs, m, by + 4, One(0x2579), muted);                   // the ╹ corner ...
		w.DrawText((m + 1) * cs.cx, (by + 4) * cs.cy, WString(0x2580, wr - m), Monospace(), paper); // ... and the ▀ span
		// The working directory along the bottom, as kilo shows the project path there.
		if(cx > 24)
			Line(w, cs, 1, cy - 1, GetCurrentDirectory().Left(cx - 2), muted);
	}

	bool Key(dword key, int count) override
	{
		if(key == K_ENTER || key == K_CTRL_D) {
			if(!TrimBoth(Text()).IsEmpty()) Break(IDOK);
			return true; // an empty prompt stays on the page instead of starting nothing
		}
		if(key == K_ESCAPE) {
			Break(IDCANCEL);
			return true;
		}
		if(key == K_BACKSPACE) {
			if(cur_ > 0)
				buf_.Remove(cur_ - 1, 1), cur_--;
			Refresh();
			return true;
		}
		if(key == K_DELETE) {
			if(cur_ < buf_.GetCount())
				buf_.Remove(cur_, 1);
			Refresh();
			return true;
		}
		if(key == K_LEFT) {
			if(cur_ > 0) cur_--;
			Refresh();
			return true;
		}
		if(key == K_RIGHT) {
			if(cur_ < buf_.GetCount()) cur_++;
			Refresh();
			return true;
		}
		if(key == K_HOME || key == K_PAGEUP) {
			cur_ = 0;
			Refresh();
			return true;
		}
		if(key == K_END || key == K_PAGEDOWN) {
			cur_ = buf_.GetCount();
			Refresh();
			return true;
		}
		if(key == K_UP || key == K_DOWN)
			return true; // a single-line prompt has nowhere to go
		if(key == K_TAB) {
			buf_.Insert(cur_, WString('\t', 1));
			cur_++;
			Refresh();
			return true;
		}
		if(key == K_CTRL_U) { // cut before the caret, as the composer's Ctrl-U does
			buf_.Remove(0, cur_);
			cur_ = 0;
			Refresh();
			return true;
		}
		if(key == K_CTRL_K) { // cut after the caret, as the composer's Ctrl-K does
			buf_.Remove(cur_, buf_.GetCount() - cur_);
			Refresh();
			return true;
		}
		if(key >= ' ' && key < K_CHAR_LIM && key != 127) {
			buf_.Insert(cur_, WString((wchar)key, 1));
			cur_++;
			Refresh();
			return true;
		}
		return TopWindow::Key(key, count);
	}
};

bool RunFrontPageUi(String& start_text)
{
	PopupBackdrop backdrop;
	backdrop.Open();
	FrontPageBox page;
	int code = page.Execute();
	backdrop.Close();
	if(code != IDOK) return false;
	start_text = page.Text();
	return !start_text.IsEmpty();
}

bool RunFrontPageTests()
{
	bool ok = true;
	auto expect = [&](bool c, const char *m) { if(!c) Cerr() << "FAIL: " << m << "\n"; ok &= c; };
	expect(FrontPageThreadName("hello world") == "hello world", "the name is the prompt");
	expect(FrontPageThreadName("  spaced \nsecond line") == "spaced", "the first non-empty line wins, trimmed");
	expect(FrontPageThreadName(String()) == "New thread", "an empty prompt still names a thread");
	String many_x;
	for(int i = 0; i < 40; i++) many_x.Cat('x');
	String want;
	for(int i = 0; i < 31; i++) want.Cat('x');
	want += "\xe2\x80\xa6";
	expect(FrontPageThreadName(many_x) == want, "long prompts truncate to 32 cells with an ellipsis");
	return ok;
}

}