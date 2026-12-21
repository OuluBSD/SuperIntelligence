#ifndef _SweAgentTui_Theme_h_
#define _SweAgentTui_Theme_h_
#include <Draw/Draw.h>

namespace Upp {

// The RGB of palette slot 0..15 in xterm's default palette (the TUI's ANSI16 table).
Color SlotRgb(int slot);
// The color a role paints with: Null stays Null. A palette slot (Color::Special(n)) stays a
// slot in TUI builds, where the terminal's palette applies, and is SlotRgb(n) in GUI builds,
// where Draw has no palette. Every role lookup goes through here (ThemeRole::Ink).
Color ThemeColor(Color c);

// One semantic role: a color plus text attributes. A Null color means
// "inherit": the widget's own ink (from the Chameleon skin, or the terminal
// default) and the default paper (Theme::screen_bg in GUI builds, the terminal's
// in TUI builds) are used. A role that is Null and has no attributes leaves the
// widget's default painting untouched.
struct ThemeRole {
	Color color = Null;
	bool  bold = false;
	bool  underline = false;
	bool  italic = false;

	Font  Apply(Font f) const;
	Color Ink(Color fallback) const { return IsNull(color) ? fallback : ThemeColor(color); }
	bool  IsDefault() const { return IsNull(color) && !bold && !underline && !italic; }
};

// The whole theme layer: one table of semantic roles. A theme is only the
// values of this table; code never asks which theme is active. Colors may be
// Color::Special(n) palette slots or RGB, so the same table serves GUI and TUI
// builds (the TUI backend maps RGB to TuiCapabilities.colors; ThemeColor maps the
// slots to RGB in GUI builds).
struct Theme {
	ThemeRole screen_bg;       // the default paper that Null paper roles show: in GUI builds this
	                           // role (Null = the Chameleon paper), in TUI builds the terminal's own
	ThemeRole text;            // plain transcript text (user message body)
	ThemeRole user_label;      // "You:" source label
	ThemeRole assistant_label; // assistant source label
	ThemeRole assistant_text;  // assistant message body
	ThemeRole code_text;       // fenced code in assistant messages
	ThemeRole header_bg;       // top header bar paper
	ThemeRole header_text;     // top header bar text
	ThemeRole status_bg;       // status bar above the composer, paper
	ThemeRole status_text;     // status bar text and end cap
	ThemeRole nav_bg;          // bottom navigation bar paper
	ThemeRole nav_text;        // navigation labels
	ThemeRole nav_key;         // navigation shortcut keys
	ThemeRole popup_bg;        // popup box paper (Null = the default paper, screen_bg)
	ThemeRole popup_border;    // popup box border lines
	ThemeRole popup_text;      // popup message text and unfocused rows
	ThemeRole focus_bg;        // focused popup row, paper
	ThemeRole focus_text;      // focused popup row, text
	ThemeRole input_text;      // popup input field text (masked key)
	ThemeRole table_header_bg;   // thread table column header, paper (behind its text)
	ThemeRole table_header_text; // thread table column header, text
	ThemeRole table_bg;          // thread table rows, paper (Null = the default paper)
	ThemeRole table_text;        // thread table rows, text
	ThemeRole table_cursor_bg;   // selected thread row, paper (behind its text)
	ThemeRole table_cursor_text; // selected thread row, text
	ThemeRole composer_text;     // text typed in the thread view's Input pane (Null = terminal default ink)

	// Transcript look (used where the flags below turn it on).
	ThemeRole transcript_bg;     // transcript paper (Null = the default paper)
	ThemeRole panel_bg;          // user message panel and tool block paper
	ThemeRole user_bar;          // left bar of a user message panel
	ThemeRole tool_bar;          // left bar of a tool block
	ThemeRole muted;             // secondary text: "Click to expand", message times
	ThemeRole md_heading;        // Markdown heading
	ThemeRole md_bold;           // **bold**
	ThemeRole md_italic;         // *italic*
	ThemeRole md_code;           // `inline code`
	ThemeRole md_list_marker;    // "- " and "1. "
	ThemeRole md_quote_bar;      // "│" of a quote
	ThemeRole md_quote_text;     // quoted text
	ThemeRole md_link_text;      // link text
	ThemeRole md_link_url;       // " (url)" after the link text
	ThemeRole md_table_border;   // box-drawing grid of a table
	ThemeRole md_table_header;   // header cells of a table
	ThemeRole diff_marker;       // leading +/- of a diff line
	ThemeRole diff_add_text;     // added diff line
	ThemeRole diff_add_bg;       // added diff line, paper
	ThemeRole diff_del_text;     // removed diff line
	ThemeRole diff_del_bg;       // removed diff line, paper
	ThemeRole thought_label;     // "+ Thought: 1.2s" / "+ Thinking" (closed)
	ThemeRole thought_open;      // "- Thought: 1.2s" / "- Thinking" (open)
	ThemeRole thought_text;      // reasoning text of an open Thought block
	ThemeRole footer_mode;       // "▣" of an assistant footer
	ThemeRole footer_text;       // mode name in the footer
	ThemeRole footer_muted;      // " · model · 1.9s" in the footer
	ThemeRole scanner_head;      // the bright cell of the working scanner
	ThemeRole scanner_tail1;     // the fading tail, brightest first
	ThemeRole scanner_tail2;
	ThemeRole scanner_tail3;
	ThemeRole scanner_tail4;
	ThemeRole scanner_idle;      // unlit scanner cells
	ThemeRole exit_logo;         // BZR logo of the exit summary
	ThemeRole exit_text;         // session name in the exit summary
	ThemeRole exit_muted;        // session id and reopen command in the exit summary

	// Picker panels (themes with picker_panels): the shared panel of the slash popup and the
	// provider and model pickers (Picker.h).
	ThemeRole picker_bg;            // panel paper
	ThemeRole picker_title;         // "Select model"
	ThemeRole picker_text;          // item names
	ThemeRole picker_muted;         // "esc", the "Search" placeholder, details, shortcuts, hint keys
	ThemeRole picker_section;       // section headings
	ThemeRole picker_selected_bg;   // the selection bar, paper
	ThemeRole picker_selected_text; // the selection bar, text (and the current-item dot on it)
	ThemeRole picker_ok;            // "✓" before a ready item (a provider with a key)
	ThemeRole picker_border;        // the side bars of the slash popup
	ThemeRole picker_danger;        // the selection bar of an item waiting for a confirming key
	                                // ("Press ctrl+d again to confirm"), paper

	// Composer panel (themes with composer_panel): the bar and the mode word share the mode's role.
	ThemeRole composer_bg;       // panel paper (and the ink of its bottom edge)
	ThemeRole composer_screen;   // paper of the composer's margins and edge (Null: the window's)
	ThemeRole composer_variant;  // reasoning effort after the model in the mode line
	ThemeRole mode_code;
	ThemeRole mode_ask;
	ThemeRole mode_debug;
	ThemeRole mode_orchestrator;
	ThemeRole mode_plan;
	ThemeRole mode_shell;        // '!' shell mode
	ThemeRole divider;           // "──── Compaction ────" in the transcript

	// Toasts (themes with toasts) and the transcript selection (themes with copy_on_select).
	ThemeRole toast_bg;
	ThemeRole toast_bar;         // the side bars of an info toast
	ThemeRole toast_text;
	ThemeRole selection_bg;      // selected transcript text, paper
	ThemeRole selection_text;    // selected transcript text, ink

	// Presentation flags, values of the same table (code never asks for a theme name).
	bool markdown_literal = true;    // assistant Markdown as typed (Task28) instead of styled
	bool collapsible_blocks = false; // Thought and tool output as +/- blocks
	bool message_panels = false;     // user panels with a left bar, assistant footers, message times option
	bool scanner = false;            // working scanner in the input bar while a turn runs
	bool picker_panels = false;      // the shared Picker panel for the slash popup and the provider/model
	                                 // pickers (off: noctium's popup boxes)
	bool composer_panel = false;     // the composer as a panel with a mode bar: Tab modes, '!' shell
	                                 // mode, the '/' popup (off: noctium's plain Input pane)
	bool toasts = false;             // notices in the top-right corner
	bool copy_on_select = false;     // a mouse selection in the transcript is copied (OSC 52 or the
	                                 // platform clipboard) and shown inverted
	// Black over the background behind a picker panel, 0..255 (0 = no dimming); a value of the
	// same table, like the flags.
	int  backdrop_alpha = 0;
};

const Theme&   ActiveTheme();
bool           SelectTheme(const String& name);
String         ActiveThemeName();
Vector<String> ThemeNames();
// Every role of a theme with its name, in table order (for --dump-theme).
void           VisitThemeRoles(const Theme& theme, Function<void(const char *, const ThemeRole&)> fn);
// The presentation flags of a theme with their names (for --dump-theme).
void           VisitThemeFlags(const Theme& theme, Function<void(const char *, bool)> fn);
// SGR parameters for a role's color and attributes on a terminal ("" for a Null
// role without attributes): palette slots as 30-37/90-97, RGB as 38;2 when
// `truecolor`, else the nearest xterm-256 color.
String         RoleSgr(const ThemeRole& role, bool truecolor);
// The named theme's roles as JSON: {"theme": name, "roles": {role: {"color": null |
// "slot:<n>" | "#rrggbb", "bold", "underline", "italic"}}, "flags": {flag: bool}}; empty
// for an unknown name.
String         ThemeJson(const String& name);

}

#endif
