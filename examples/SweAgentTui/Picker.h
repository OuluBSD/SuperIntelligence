#ifndef _SweAgentTui_Picker_h_
#define _SweAgentTui_Picker_h_
#include <CtrlLib/CtrlLib.h>
#include "Theme.h"
#include "Popup.h"
#include <TerminalCore/Cell.h>

namespace Upp {

// The shared picker panel (themes with picker_panels; kilo captures 151500 .. 154117): a title
// with "esc", a search row, items in sections, a fuzzy subsequence filter, a height that follows
// the matches, a dot on the current item, a selection bar, a hint row inside the panel and the
// background dimmed behind it. The slash popup is the same component in its dropdown form:
// anchored above the composer, no title or search row, name and description columns.
// Later pickers (command palette, sessions, skills) fill a PickerSpec and call RunPicker.

struct PickerItem : Moveable<PickerItem> {
	String label;      // the name
	String detail;     // after the name in the muted role (a provider, a description)
	String shortcut;   // right-aligned in the muted role ("ctrl+x m")
	String section;    // the heading the item is listed under ("" = none)
	String keywords;   // more text the filter matches (ranked below a name match)
	bool   current = false; // "●" in the left gutter (the current model, session, ...)
	bool   ok = false;      // "✓" in the gutter (a provider whose key is set), unless current
	int    pin_slot = 0;    // a pinned item's quick-switch slot number, shown in the gutter instead
	                        // of the dot or check (kilo numbers the first nine pins); 0 = none
	bool   browse = false;  // listed only while the query is empty (a "Recent" copy of another item)
	bool   search_only = false; // listed only while typing (the sessions picker's archived threads)
	String tag;           // the project tag "#name" filters by (sessions picker); empty = none
	int    value = 0;       // the caller's value

	PickerItem() {}
	PickerItem(const String& label, const String& detail = String(), const String& section = String())
		: label(label), detail(detail), section(section) {}
};

// A key that acts on the selected item and closes the picker with `code` (PickerResult::action),
// as kilo's session list (ctrl+d delete, ctrl+r rename; 154008.419). With a `confirm` text the
// first press only marks the item: its row shows the text on the picker_danger bar; a second
// press of the same key on it acts. Any other key or a cursor move drops the mark.
// An `any` action needs no selected item (kilo's ctrl+a scope toggle): it closes the picker with
// its code also when nothing matches (PickerResult::item is then -1).
struct PickerAction : Moveable<PickerAction> {
	dword  key = 0;
	int    code = 0;
	String confirm; // "Press ctrl+d again to confirm"; empty = act at once
	bool   any = false;
	PickerAction() {}
	PickerAction(dword key, int code, const String& confirm = String(), bool any = false)
		: key(key), code(code), confirm(confirm), any(any) {}
};

struct PickerSpec {
	String             id;                      // stable name for tests and traces
	String             title;                   // "Select model"
	String             placeholder = "Search";  // the empty search row
	Vector<PickerItem> items;
	Vector<String>     hints;          // the hint row: label, key, label, key, ...
	bool               large = false;  // 88 columns (kilo's large dialog); else 60
	bool               search = true;  // typing filters (the search row is shown)
	int                max_rows = 0;   // list rows at most; 0 = screen rows / 2 - 6 (dropdown: 10)
	bool               dropdown = false; // the slash popup form
	int                name_cells = 31;  // dropdown: width of the name column
	int                focus = -1;     // item selected first; -1 = the current item, else the first match
	Vector<PickerAction> actions;      // keys acting on the selected item (the hint row names them)

	PickerSpec() {}
	PickerSpec(const PickerSpec& o) : id(o.id), title(o.title), placeholder(o.placeholder), items(clone(o.items)),
	    hints(clone(o.hints)), large(o.large), search(o.search), max_rows(o.max_rows), dropdown(o.dropdown),
	    name_cells(o.name_cells), focus(o.focus), actions(clone(o.actions)) {}
	PickerSpec& operator=(const PickerSpec& o) { if(this != &o) { this->~PickerSpec(); new(this) PickerSpec(o); } return *this; }
};

// Subsequence match of `query` in `text`, case-insensitive: -1 if the letters are not all there in
// order; otherwise higher is better (consecutive letters, word starts and a prefix score more).
int PickerFuzzyScore(const String& query, const String& text);
// The items that match, best first (an empty query: all, in spec order). A name match ranks above
// a detail or keyword match.
Vector<int> PickerMatches(const PickerSpec& spec, const String& query);

// One list row: an item, a section heading, or a blank row between sections.
struct PickerRow : Moveable<PickerRow> {
	int    item = -1;
	String heading;
	bool   IsItem() const { return item >= 0; }
};
// The list rows: sections in order of their first (best) item, a blank row before each section
// but the first, its heading if it has a name. The dropdown form lists only items.
Vector<PickerRow> PickerRows(const PickerSpec& spec, const String& query);

// Geometry in cells of the window. A panel is centered; its list shows at most max_rows rows (an
// empty list keeps one row for "No matches"); its height is padding, title, blank, search, blank,
// the list, (blank, hints,) padding. A dropdown sits right above `anchor` (the composer area), two
// cells in from its sides, with one row per match (at most max_rows).
struct PickerGeometry {
	Rect box;           // the panel or the dropdown, cells
	int  list_top = 0;  // first list row (cells)
	int  list_rows = 0; // list rows shown
};
PickerGeometry PickerLayout(const PickerSpec& spec, int rows, Size screen, const Rect& anchor = Rect(0, 0, 0, 0));

enum PickerRole {
	PK_BG, PK_TITLE, PK_TEXT, PK_MUTED, PK_SECTION, PK_SELECTED_BG, PK_SELECTED_TEXT,
	PK_SELECTED_PLAIN, // selection text without bold (the dropdown)
	PK_OK, PK_BORDER,
	PK_SLOT,     // a pinned item's slot number in the gutter (kilo renders it in its accent,
	             // our picker_section role), unless on the selection bar (then plain there)
	PK_DANGER, // the selection bar of an item waiting for its confirming key
};
const ThemeRole& PickerThemeRole(int role); // PK_SELECTED_PLAIN gives the role; the painter drops bold

// What the picker shows, as runs of text in cells of the window (shared by Paint and the tests).
struct PickerRun : Moveable<PickerRun> {
	int     x = 0;
	WString text;
	int     role = PK_TEXT;
};
struct PickerLine : Moveable<PickerLine> {
	int               y = 0;
	int               fill_x = 0, fill_cx = 0, fill_role = PK_BG; // paper first
	Vector<PickerRun> runs;
	PickerLine() {}
	PickerLine(const PickerLine& o) : y(o.y), fill_x(o.fill_x), fill_cx(o.fill_cx), fill_role(o.fill_role), runs(clone(o.runs)) {}
};
struct PickerState {
	String query;
	int    cursor = -1; // item index
	int    top = 0;     // first list row shown
	int    confirm = -1; // item marked by an action with a confirm text (PickerAction)
	String confirm_text;
};
Vector<PickerLine> PickerLines(const PickerSpec& spec, const PickerState& state, Size screen,
                               const Rect& anchor = Rect(0, 0, 0, 0));
// The lines as plain text rows of the box (tests): one String per box row.
Vector<String> PickerText(const PickerSpec& spec, const PickerState& state, Size screen,
                          const Rect& anchor = Rect(0, 0, 0, 0));

// Dims a color as black at `alpha` (0..255) over it would; Null and palette slots stay.
Color DimColor(Color c, int alpha);

class PickerPanel : public Ctrl {
	PickerSpec        spec_;
	PickerState       state_;
	Vector<PickerRow> rows_;
	Rect              anchor_ = Rect(0, 0, 0, 0);
	Size              screen_ = Size(80, 24); // the layout area in cells (the terminal, the window)
	Point             origin_ = Point(0, 0);  // the cell of that area at this ctrl's top-left
	Array<VTCell>     backdrop_;              // TUI: the screen behind a modal panel, dimmed once
	Size              backdrop_size_ = Size(0, 0);
	dword             confirm_key_ = 0;

	void  Rebuild(bool keep_cursor);
	void  ClearConfirm();
	void  Reveal();

public:
	Event<int> WhenPick;   // the picked item index
	Event<>    WhenCancel; // ESC, or a click outside the panel
	Event<int, int> WhenAction; // a PickerAction: its code, the item index

	PickerPanel();
	void   Set(const PickerSpec& spec);
	const PickerSpec& GetSpec() const { return spec_; }
	void   SetScreen(Size cells, Point origin = Point(0, 0)) { screen_ = cells; origin_ = origin; }
	void   SetQuery(const String& query);
	String GetQuery() const { return state_.query; }
	// The dropdown's anchor (cells of the screen); the caller places this ctrl at Box().
	void   Anchor(const Rect& cells) { anchor_ = cells; }
	Rect   Box() const;
	int    GetCursorItem() const { return state_.cursor; }
	int    GetMatchCount() const;
	void   Move(int delta, bool wrap = true);
	void   MovePage(int direction); // the page keys: ten items at a time (kilo's dialog step)
	// TUI: copies the screen's cells, dimmed by the theme's backdrop_alpha, to repaint
	// around the panel (the windows below a full-screen picker are not painted while it is open).
	void   CaptureBackdrop();
	bool   Key(dword key, int count) override;
	void   Paint(Draw& w) override;
	void   LeftDown(Point p, dword flags) override;
	void   MouseWheel(Point p, int zdelta, dword keyflags) override;
	const PickerState& GetState() const { return state_; }
};

struct PickerResult {
	int    item = -1;  // -1 = cancelled (or an `any` action with no item selected)
	int    value = 0;  // the item's value
	int    action = 0; // the PickerAction code that closed it; 0 = picked (Enter, click) or cancelled
	String query;
};
// Shows the panel as a modal full-screen window until an item is picked (Enter, click) or ESC.
// TUI: what was on the screen stays visible behind it, dimmed by the theme's backdrop_alpha.
// GUI: the panel is drawn over a plain backdrop of the owner's size.
PickerResult RunPicker(const PickerSpec& spec);

// The provider and model choosers as pickers (themes with picker_panels): PopupSpec ids
// "vendor" and "model". `ready` names the vendors with a key (their ✓). The result is the
// popup's: the chosen row, or -1.
bool PopupAsPicker(const PopupSpec& popup, PickerSpec& picker, const Vector<bool>& ready = Vector<bool>());
PopupResult RunPopupOrPicker(const PopupSpec& spec, Function<PopupResult (const PopupSpec&)> popup,
                             const Vector<bool>& ready = Vector<bool>());

bool RunPickerTests();

}

#endif
