#include "FrontPage.h"
#include "Popup.h"       // PaintDefaultPaper, PopupBackdrop, PopupScreenCells
#include "Theme.h"
#include "ThemeEdit.h"   // the shared line-boundary helpers of the prompt editors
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

namespace {

// The geometry of the open composer box below the logo: one seventh of the width per side
// (kilo-20261219-151109.139: walls at 15 and 89 on 104 columns), text rows for the typed lines
// (growing downward, scrolled once they pass the screen), then a gap row, the hint and the ╹▀
// bottom edge. The single-line case reproduces kilo's capture exactly (hint at by+3, edge at
// by+4).
struct FrontGeom {
	int m, wr, by, vis, shown, hint_y, close_y;
};

FrontGeom FrontGeometry(int cx, int cy, int nlines)
{
	FrontGeom g;
	g.m = max(2, (cx + 3) / 7);
	g.wr = cx - g.m;
	int ly = max(1, cy / 3 - 3);
	g.by = ly + BzrLogo().GetCount() + 2;
	g.vis = max(1, cy - 5 - g.by); // the most text rows before hint, edge and cwd would collide
	g.shown = min(max(1, nlines), g.vis);
	g.hint_y = g.by + g.shown + (nlines <= g.vis ? 2 : 1);
	g.close_y = g.hint_y + 1;
	return g;
}

}

// A full-screen frameless window that paints itself from theme roles. Its prompt is a real
// multiline edit -- the same one the conversation input offers: Enter adds a line, the arrows,
// Home and End move, Backspace/Delete cut around the caret (joining lines across them), Ctrl-U
// and Ctrl-K cut the line like the composer's, Tab inserts -- with Ctrl-D accepting a non-empty
// prompt and Esc cancelling. An embedded DocEdit cannot render in this modal host (a TUI
// backend quirk: the child paints into cells the host immediately overdraws), so the editing
// lives here; the line-cut scans are the composer's own, shared through ThemeEdit.h. Like the
// other panels it never tests the theme name -- the front_page flag decides whether it exists.
class FrontPageBox : public TopWindow {
	WString buf_;
	int cur_ = 0; // the caret into buf_, in wide chars
	int top_ = 0; // the start of the caret's line
	int bot_ = 0; // the end of the caret's line (its '\n' excluded)
	int col_ = 0; // the column kept when moving between lines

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
	// The lines of typed text: Enter added them, the box grew to hold them.
	int TextLines() const {
		int n = 1;
		for(int i = 0; i < buf_.GetCount(); i++)
			if(buf_[i] == '\n') n++;
		return n;
	}

private:
	int LineStart(int pos) const { return WLineStart(buf_, pos); }
	int LineEnd(int pos) const { return WLineEnd(buf_, pos); }
	void Reline() { top_ = LineStart(cur_); bot_ = LineEnd(cur_); }
	void Goto(int pos) { cur_ = max(0, min(pos, buf_.GetCount())); Reline(); col_ = cur_ - top_; }
	// Move between lines keeping the column; stop at the ends.
	void MoveVert(int dir) {
		if(dir < 0) {
			if(top_ == 0) return;
			int pt = LineStart(top_ - 1);
			Goto(pt + min(col_, top_ - 1 - pt));
		}
		else {
			if(bot_ >= buf_.GetCount()) return;
			int nt = bot_ + 1;
			Goto(nt + min(col_, LineEnd(nt) - nt));
		}
	}
	// The caret's line and column, and the line the caret sits on counted from the first.
	int CaretColumn() const { return cur_ - top_; }
	int CaretLine() const {
		int n = 0;
		for(int i = 0; i < cur_; i++)
			if(buf_[i] == '\n') n++;
		return n;
	}

public:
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
		// Kilo draws this box -- walls, ╹ corner and hint alike -- in its muted tone (the ┃ of
		// 151109.139 is #a6a09b), not the dark picker border the panels use.
		const FrontGeom& g = FrontGeometry(cx, cy, TextLines());
		const ThemeRole& muted = IsNull(t.picker_muted.color) ? t.popup_text : t.picker_muted;
		const ThemeRole& input = IsNull(t.input_text.color) ? t.popup_text : t.input_text;
		Color paper = t.composer_bg.Ink(SColorFace());
		for(int dy = 0; dy <= g.hint_y - g.by; dy++) { // the rows above the edge carry the paper
			w.DrawRect((g.m + 1) * cs.cx, (g.by + dy) * cs.cy, (g.wr - g.m) * cs.cx, cs.cy, paper);
			Line(w, cs, g.m, g.by + dy, One(0x2503), muted);        // the single left wall
		}
		// The typed lines, the box grown to hold them (scrolled so the caret's stay visible).
		int width = max(1, g.wr - g.m - 4);           // text columns right of the "> " marker
		int kc = CaretLine();
		int view0 = min(max(0, kc - g.shown + 1), max(0, TextLines() - g.shown));
		int p = 0;
		for(int ln = 0; ln < kc; ln++)              // walk to the caret's line start
			p = LineEnd(p) + 1;
		int le = bot_;                              // the caret's line ends here
		int hs = 0;                                 // the column the view is scrolled by
		if(CaretColumn() >= width) hs = CaretColumn() - width + 1;
		for(int i = 0; i < g.shown; i++) {
			int ln = view0 + i;
			if(ln >= TextLines()) break;
			// Find this line's bounds by walking from the start (lines are few here).
			int q = 0;
			for(int j = 0; j < ln; j++)
				q = LineEnd(q) + 1;
			int e = LineEnd(q);
			WString seg;
			for(int c = q + hs; c < e && c - q - hs < width; c++) // this line's own cells, scrolled
				seg.Cat(buf_[c]);
			int y = g.by + 1 + i;
			if(ln == 0)
				Line(w, cs, g.m + 3, y, ">", input);   // the prompt marker on the first line ...
			else
				w.DrawText((g.m + 3) * cs.cx, y * cs.cy, WString(' ', 2), Monospace(), paper);
			Line(w, cs, g.m + 5, y, FromUnicode(seg, CHARSET_UTF8), input);
			// The caret: a ▏ bar in the text's tone at the line end (kilo's capture), or the
			// character under it highlighted while moving through the line.
			if(ln == kc) {
				int cc = CaretColumn() - hs;
				if(cc >= 0 && cc < width) {
					int x = g.m + 5 + cc;
					if(cur_ < le) {
						const ThemeRole& sel_bg = t.picker_selected_bg;
						const ThemeRole& sel_tx = IsNull(t.picker_selected_text.color) ? input : t.picker_selected_text;
						w.DrawRect(x * cs.cx, y * cs.cy, cs.cx, cs.cy, sel_bg.Ink(SColorFace()));
						w.DrawText(x * cs.cx, y * cs.cy, WString(buf_[cur_], 1),
						           sel_tx.Apply(Monospace()), sel_tx.Ink(SColorText()));
					}
					else
						w.DrawText(x * cs.cx, y * cs.cy, WString((wchar)0x258F, 1),
						           input.Apply(Monospace()), input.Ink(SColorText()));
				}
			}
		}
		String hint = "Ctrl-D starts a new thread \xc2\xb7 Enter adds a line \xc2\xb7 Esc opens the threads";
		WString h = ToUnicode(hint, CHARSET_UTF8);
		if(h.GetCount() > g.wr - g.m - 2) hint = FromUnicode(h.Left(g.wr - g.m - 2), CHARSET_UTF8);
		Line(w, cs, g.m + 3, g.hint_y, hint, muted);
		Line(w, cs, g.m, g.close_y, One(0x2579), muted);                   // the ╹ corner ...
		w.DrawText((g.m + 1) * cs.cx, (g.close_y) * cs.cy, WString(0x2580, g.wr - g.m), Monospace(), paper); // ... and the ▀ span
		// The working directory along the bottom, as kilo shows the project path there.
		if(cx > 24)
			Line(w, cs, 1, cy - 1, GetCurrentDirectory().Left(cx - 2), muted);
	}

	bool Key(dword key, int count) override
	{
		if(key == K_CTRL_D) {
			if(!TrimBoth(Text()).IsEmpty()) Break(IDOK);
			return true; // an empty prompt stays on the page instead of starting nothing
		}
		if(key == K_ESCAPE) {
			Break(IDCANCEL);
			return true;
		}
		if(key == K_ENTER) { // a newline, as the conversation input types them
			buf_.Insert(cur_, WString('\n', 1));
			cur_++;
			Reline();
			Refresh();
			return true;
		}
		if(key == K_BACKSPACE) {
			if(cur_ > 0) {
				buf_.Remove(cur_ - 1, 1); // across a line start this joins the lines
				cur_--;
				Reline();
			}
			Refresh();
			return true;
		}
		if(key == K_DELETE) {
			if(cur_ < buf_.GetCount()) {
				buf_.Remove(cur_, 1); // at a line end this joins the next line up
				Reline();
			}
			Refresh();
			return true;
		}
		if(key == K_LEFT) {
			if(cur_ > 0) Goto(cur_ - 1);
			Refresh();
			return true;
		}
		if(key == K_RIGHT) {
			if(cur_ < buf_.GetCount()) Goto(cur_ + 1);
			Refresh();
			return true;
		}
		if(key == K_HOME || key == K_PAGEUP) {
			Goto(top_);
			Refresh();
			return true;
		}
		if(key == K_END || key == K_PAGEDOWN) {
			Goto(bot_);
			Refresh();
			return true;
		}
		if(key == K_UP) {
			MoveVert(-1);
			Refresh();
			return true;
		}
		if(key == K_DOWN) {
			MoveVert(+1);
			Refresh();
			return true;
		}
		if(key == K_TAB) {
			buf_.Insert(cur_, WString('\t', 1));
			cur_++;
			Reline();
			Refresh();
			return true;
		}
		if(key == K_CTRL_U || key == K_CTRL_K) { // the composer's line cuts, same scans
			if(key == K_CTRL_U) {
				int s = WLineStart(buf_, cur_);
				if(s != cur_) {
					buf_.Remove(s, cur_ - s);
					cur_ = s;
				}
			}
			else {
				int e = WLineEnd(buf_, cur_);
				if(e != cur_)
					buf_.Remove(cur_, e - cur_);
			}
			Reline();
			Refresh();
			return true;
		}
		if(key >= ' ' && key < K_CHAR_LIM && key != 127) {
			buf_.Insert(cur_, WString((wchar)key, 1));
			cur_++;
			Reline();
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
	WString s("ab\ncd"); // the shared line scans: the front page cuts exactly like the composer
	expect(WLineStart(s, 3) == 3 && WLineStart(s, 1) == 0 && WLineEnd(s, 1) == 2 && WLineEnd(s, 3) == 5 &&
	           WLineEnd(s, 0) == 2, "the line scans bound each line without its newline");
	return ok;
}

}