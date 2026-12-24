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
// printable chars append to the prompt, Backspace edits it, Enter (or Ctrl-D) accepts a
// non-empty one, Esc cancels. Like the other panels it never tests the theme name -- the
// front_page flag decides whether it exists at all.
class FrontPageBox : public TopWindow {
	String buf_;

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

	String Text() const { return TrimBoth(buf_); }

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
		// walls at 15 and 89 on 104 columns, one seventh of the width per side). Only the front
		// page insets; the thread view's composer stays full-bleed there (kilo-...-153839.186).
		int m = max(2, (cx + 3) / 7);
		int bw = max(20, cx - 2 * m + 1), bx = m, by = ly + logo.GetCount() + 2;
		const ThemeRole& border = IsNull(t.picker_border.color) ? t.popup_border : t.picker_border;
		const ThemeRole& muted = IsNull(t.picker_muted.color) ? t.popup_text : t.picker_muted;
		const ThemeRole& input = IsNull(t.input_text.color) ? t.popup_text : t.input_text;
		Line(w, cs, bx, by, Edge(bw, 0x2501), border);              // top edge
		Line(w, cs, bx, by + 1, One(0x2503), border);               // left wall
		Line(w, cs, bx + bw - 1, by + 1, One(0x2503), border);      // right walls
		Line(w, cs, bx, by + 2, One(0x2503), border);
		Line(w, cs, bx + bw - 1, by + 2, One(0x2503), border);
		WString p = ToUnicode("> " + buf_, CHARSET_UTF8);
		if(p.GetCount() + 1 <= bw - 4)
			p.Cat((wchar)0x258F); // the cursor cell after the text when it fits
		Line(w, cs, bx + 2, by + 1, FromUnicode(p, CHARSET_UTF8), input);
		Line(w, cs, bx + 2, by + 2,
		     "Enter starts a new thread \xc2\xb7 Esc opens the threads", muted);
		Line(w, cs, bx, by + 3, Edge(bw, 0x2501), border);           // bottom edge
		// The working directory along the bottom, as kilo shows the project path there.
		if(cx > 24)
			Line(w, cs, 1, cy - 1, GetCurrentDirectory().Left(cx - 2), muted);
	}

	bool Key(dword key, int count) override
	{
		if(key == K_ENTER || key == K_CTRL_D) {
			if(!TrimBoth(buf_).IsEmpty()) Break(IDOK);
			return true; // an empty prompt stays on the page instead of starting nothing
		}
		if(key == K_ESCAPE) {
			Break(IDCANCEL);
			return true;
		}
		if(key == K_BACKSPACE) {
			if(!buf_.IsEmpty()) buf_ = buf_.Left(buf_.GetCount() - 1);
			Refresh();
			return true;
		}
		if(key >= ' ' && key < K_CHAR_LIM && key != 127) {
			buf_ << FromUnicode(WString((wchar)key, 1), CHARSET_UTF8);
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