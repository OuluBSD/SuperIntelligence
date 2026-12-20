#ifndef _SweAgentTui_Theme_h_
#define _SweAgentTui_Theme_h_
#include <Draw/Draw.h>

namespace Upp {

// One semantic role: a color plus text attributes. A Null color means
// "inherit": the widget's own ink or paper (from the Chameleon skin, or the
// terminal default) is used. A role that is Null and has no attributes leaves
// the widget's default painting untouched.
struct ThemeRole {
	Color color = Null;
	bool  bold = false;
	bool  underline = false;
	bool  italic = false;

	Font  Apply(Font f) const;
	Color Ink(Color fallback) const { return IsNull(color) ? fallback : color; }
	bool  IsDefault() const { return IsNull(color) && !bold && !underline && !italic; }
};

// The whole theme layer: one table of semantic roles. A theme is only the
// values of this table; code never asks which theme is active. Colors may be
// Color::Special(n) palette slots or RGB, so the same table serves GUI and TUI
// builds (the TUI backend maps RGB to TuiCapabilities.colors).
struct Theme {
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
	ThemeRole popup_bg;        // popup box paper (Null = terminal default paper)
	ThemeRole popup_border;    // popup box border lines
	ThemeRole popup_text;      // popup message text and unfocused rows
	ThemeRole focus_bg;        // focused popup row, paper
	ThemeRole focus_text;      // focused popup row, text
	ThemeRole input_text;      // popup input field text (masked key)
	ThemeRole table_header_bg;   // thread table column header, paper (behind its text)
	ThemeRole table_header_text; // thread table column header, text
	ThemeRole table_bg;          // thread table rows, paper (Null = terminal default)
	ThemeRole table_text;        // thread table rows, text
	ThemeRole table_cursor_bg;   // selected thread row, paper (behind its text)
	ThemeRole table_cursor_text; // selected thread row, text
	ThemeRole composer_text;     // text typed in the thread view's Input pane (Null = terminal default ink)
};

const Theme&   ActiveTheme();
bool           SelectTheme(const String& name);
Vector<String> ThemeNames();
// Every role of a theme with its name, in table order (for --dump-theme).
void           VisitThemeRoles(const Theme& theme, Function<void(const char *, const ThemeRole&)> fn);
// The named theme's roles as JSON: {"theme": name, "roles": {role: {"color": null |
// "slot:<n>" | "#rrggbb", "bold", "underline", "italic"}}}; empty for an unknown name.
String         ThemeJson(const String& name);

}

#endif
