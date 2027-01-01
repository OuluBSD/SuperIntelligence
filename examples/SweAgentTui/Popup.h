#ifndef _SweAgentTui_Popup_h_
#define _SweAgentTui_Popup_h_
#include <CtrlLib/CtrlLib.h>
#include "Theme.h"

namespace Upp {

// One character cell: the TUI backend's logical cell, or in a GUI build the
// monospace font's advance and height, so the same layout code serves both.
Size CellSize();

// Paper for a Null background role: in TUI, the terminal's own default paper
// (cells are cleared in the TUI cell buffer, since DrawRect(Null) is
// transparent); in GUI, the theme's screen_bg (Null: the skin's paper color).
void PaintDefaultPaper(Draw& w, Size sz);
void PaintRoleBackground(Draw& w, Size sz, const ThemeRole& role);

// Ink for a Null text role, applied after drawing with SColorText(): in TUI
// the cells of the area get the terminal's own default ink (Draw::DrawText
// cannot draw with a Null ink); in GUI the skin's SColorText() stays.
void ApplyRoleInk(Draw& w, Size sz, const ThemeRole& role);
void ApplyRoleInk(Draw& w, const Rect& r, const ThemeRole& role);

// Text on the cell grid. In GUI builds the bar and block glyphs (┃ ╹ ▀ ▄ █) are filled
// rectangles of their cells, so they join across cells and rows as in a terminal; TUI builds
// draw them as characters. `cell` is the top-left of the first character's cell (Null: x, y),
// `dx` the advances (nullptr: CellSize().cx).
void DrawCellText(Draw& w, int x, int y, const wchar *text, int n, Font font, Color ink,
                  const int *dx = nullptr, Point cell = Null);
void DrawCellText(Draw& w, int x, int y, const WString& text, Font font, Color ink);

// What one popup shows: message lines, then either a list of rows (a blank
// line separates them from the message) or one input row.
struct PopupSpec {
	String         id;            // stable name, used in test traces
	String         message;       // '\n' separates lines; empty lines are kept
	Vector<String> rows;          // choices; the first one starts focused
	bool           input = false; // one input row right below the message
	bool           masked = true; // the input row shows '*' for each character
	int            min_width = 0; // minimum content width in cells
	int            spare_rows = 0; // empty rows below the input row (noctium's name/search boxes have one)
	String         initial;        // starting text of the input row, selected so typing replaces it
	int            focus = 0;      // row focused first (noctium focuses the current value of a yes/no question)
	// A long list scrolls: the box is at most the screen height - 2 (noctium's model chooser).
	// Up on the first row wraps to the last; PgUp/PgDn move by pages (Home/End: first/last row, in every list).
	bool           tall = false;
	// Typing filters the rows (case-insensitive substring); the query is shown in the
	// blank row below the message, Backspace edits it and ESC clears it before cancelling.
	bool           search = false;
	// Noctium's question box: 4 cells smaller than the screen in each direction, the
	// message hard-wrapped one cell before the right border, the rows at the bottom.
	bool           fill = false;
	// Reader mode (the peek viewer): pairs with fill; the message pages through the
	// box with Up/Down (one line), PgUp/PgDn (a page) and Home/End (first/last) while
	// Enter still picks the focused row. A trailing hint line shows the position.
	bool           scroll = false;

	PopupSpec() = default;
	PopupSpec(const PopupSpec& o) : id(o.id), message(o.message), rows(clone(o.rows)),
	                                input(o.input), masked(o.masked), min_width(o.min_width),
	                                spare_rows(o.spare_rows), initial(o.initial), focus(o.focus),
	                                tall(o.tall), search(o.search), fill(o.fill), scroll(o.scroll) {}
};

struct PopupResult : Moveable<PopupResult> {
	int    choice = -1;   // row index; -1 = ESC (cancel); 0 for an accepted input row
	String input;
};

using PopupRunner = Function<PopupResult (const PopupSpec&)>;

// The screen (TUI) or the active window (GUI) in cells; tall and fill boxes follow it.
Size PopupScreenCells();

// The box size in cells, border included. `screen` limits tall boxes and sizes fill
// boxes; Size(0, 0) means no screen (tall boxes keep their natural height).
Size PopupBoxCells(const PopupSpec& spec, Size screen = Size(0, 0));
// The message lines as shown (fill boxes wrap them).
Vector<String> PopupMessageLines(const PopupSpec& spec, Size screen = Size(0, 0));
// Row indexes whose text contains `query`, case-insensitive (all for an empty query).
Vector<int> FilterPopupRows(const Vector<String>& rows, const String& query);

// A modal, frameless TopWindow with a bordered box. ESC cancels, Up/Down move
// between rows, Home/End jump to the first/last row, Enter (or Space) picks the
// focused row or accepts the input.
// Colors come only from the theme's popup and focus roles.
class PopupBox : public TopWindow {
	struct Text : Label {
		void Paint(Draw& w) override;
	};
	struct Row : Button {
		PopupBox *box = nullptr;
		void Paint(Draw& w) override;
		bool Key(dword key, int count) override;
		void GotFocus() override  { Refresh(); }
		void LostFocus() override { Refresh(); }
	};
	struct Input : EditString {
		void Paint(Draw& w) override;
	};
	PopupSpec   spec_;
	Text        text_;
	Text        query_line_;
	Array<Row>  rows_;      // visible row slots; a tall list scrolls through them
	Input       input_;
	Size        cells_;
	Vector<int> items_;     // spec rows shown (all, or those matching the query)
	int         top_ = 0;   // first item in the first slot
	int         cursor_ = 0; // focused item
	String      query_;
	// Reader-mode message paging (spec.scroll): all wrapped lines, the viewport
	// height (last line reserved for the position hint), and the current top.
	Vector<String> msg_all_;
	int            msg_view_ = 0;
	int            msg_page_ = 0;
	int            msg_top_ = 0;
	bool           msg_scrollable_ = false;

	void UpdateMessage();
	String WindowText(int& shown_lines);

	void Pick(int slot);
	void Move(int delta, bool wrap = true);
	void ShowItems();
	void Filter();

public:
	explicit PopupBox(const PopupSpec& spec);
	void Paint(Draw& w) override;
	bool Key(dword key, int count) override;
	PopupResult Run();
	int  FocusedRow() const; // spec row of the focused item; -1 when none (an input box, no match)
};

// A full-screen backdrop for popups shown before the main window exists. In
// TUI the first owner-less TopWindow fills the terminal, so popups opened
// over this one are centered on an empty screen.
class PopupBackdrop : public TopWindow {
public:
	PopupBackdrop();
	void Paint(Draw& w) override;
};

PopupResult RunPopup(const PopupSpec& spec);

}

#endif
