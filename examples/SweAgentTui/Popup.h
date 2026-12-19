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
// transparent); in GUI, the skin's paper color.
void PaintDefaultPaper(Draw& w, Size sz);
void PaintRoleBackground(Draw& w, Size sz, const ThemeRole& role);

// Ink for a Null text role, applied after drawing with SColorText(): in TUI
// the cells of the area get the terminal's own default ink (Draw::DrawText
// cannot draw with a Null ink); in GUI the skin's SColorText() stays.
void ApplyRoleInk(Draw& w, Size sz, const ThemeRole& role);
void ApplyRoleInk(Draw& w, const Rect& r, const ThemeRole& role);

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

	PopupSpec() = default;
	PopupSpec(const PopupSpec& o) : id(o.id), message(o.message), rows(clone(o.rows)),
	                                input(o.input), masked(o.masked), min_width(o.min_width),
	                                spare_rows(o.spare_rows), initial(o.initial) {}
};

struct PopupResult : Moveable<PopupResult> {
	int    choice = -1;   // row index; -1 = ESC (cancel); 0 for an accepted input row
	String input;
};

using PopupRunner = Function<PopupResult (const PopupSpec&)>;

// The box size in cells, border included.
Size PopupBoxCells(const PopupSpec& spec);

// A modal, frameless TopWindow with a bordered box. ESC cancels, Up/Down move
// between rows, Enter (or Space) picks the focused row or accepts the input.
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
	PopupSpec  spec_;
	Text       text_;
	Array<Row> rows_;
	Input      input_;
	Size       cells_;

	void Pick(int i);
	void Move(int delta);

public:
	explicit PopupBox(const PopupSpec& spec);
	void Paint(Draw& w) override;
	bool Key(dword key, int count) override;
	PopupResult Run();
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
