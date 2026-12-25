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
//
// Common core: the SWEAGENT_THEME_* macros below are the single source of truth
// for the table. The Theme struct fields and both visitors in Theme.cpp
// (--dump-theme, which the deterministic replays read expected colors from) are
// generated from these lists, so adding a role or a flag touches exactly one
// definition and cannot drift out of the dump. Every theme starts from the
// defaults (Null inheritance, literal Markdown, no panels/toasts/scanner,
// backdrop_alpha 0) and overrides only its own deltas; see the two blocks in
// Theme.cpp: noctium (terminal palette slots, literal transcript) and kilo
// (truecolor values captured from kilo 7.9.0, full presentation flags on).

/* Paper, plain transcript text and the source labels. */
#define SWEAGENT_THEME_ROLE_BASE(X) \
	X(screen_bg) X(text) X(user_label) X(assistant_label) X(assistant_text) X(code_text)

/* The chrome bars: header, the status bar above the composer, the bottom navigation. */
#define SWEAGENT_THEME_ROLE_BARS(X) \
	X(header_bg) X(header_text) X(status_bg) X(status_text) \
	X(nav_bg) X(nav_text) X(nav_key)

/* Popup boxes and their focused row (noctium's look; themes with picker_panels draw the
   slash popup and the pickers with the picker roles instead). popup_bg Null: the default
   paper, screen_bg. */
#define SWEAGENT_THEME_ROLE_POPUPS(X) \
	X(popup_bg) X(popup_border) X(popup_text) X(focus_bg) X(focus_text) X(input_text)

/* The thread table: column header, rows and the selected row (each _bg paints behind its
   _text). composer_text: text typed in the thread view's Input pane (Null: terminal default
   ink). */
#define SWEAGENT_THEME_ROLE_TABLE(X) \
	X(table_header_bg) X(table_header_text) X(table_bg) X(table_text) \
	X(table_cursor_bg) X(table_cursor_text) X(composer_text)

/* Transcript look (used where the flags turn it on): the message panels with their left
   bars, secondary text, and the Markdown styling (headings, emphasis, code, lists, quotes,
   links, tables). */
#define SWEAGENT_THEME_ROLE_TRANSCRIPT(X) \
	X(transcript_bg) X(panel_bg) X(user_bar) X(tool_bar) X(muted) \
	X(md_heading) X(md_bold) X(md_italic) X(md_code) X(md_list_marker) \
	X(md_quote_bar) X(md_quote_text) X(md_link_text) X(md_link_url) \
	X(md_table_border) X(md_table_header)

/* Diff lines (+/- marker, added/removed text and their papers), thought blocks (closed
   label, open label, reasoning text) and the assistant footer (mode glyph, mode name,
   muted " · model · time"). */
#define SWEAGENT_THEME_ROLE_DIFF_THOUGHT_FOOTER(X) \
	X(diff_marker) X(diff_add_text) X(diff_add_bg) X(diff_del_text) X(diff_del_bg) \
	X(thought_label) X(thought_open) X(thought_text) \
	X(footer_mode) X(footer_text) X(footer_muted)

/* The working scanner shown in the input bar while a turn runs (bright head cell, four
   fading tail cells, unlit idle cells) and the exit summary (BZR logo, session name,
   session id and reopen command). */
#define SWEAGENT_THEME_ROLE_SCANNER_EXIT(X) \
	X(scanner_head) X(scanner_tail1) X(scanner_tail2) X(scanner_tail3) X(scanner_tail4) \
	X(scanner_idle) X(exit_logo) X(exit_text) X(exit_muted)

/* Picker panels (themes with picker_panels): the shared panel of the slash popup and the
   provider and model pickers - title, item names, muted hints/shortcuts, section headings,
   the selection bar (its text role also paints the current-item dot), the ready-item
   "✓", the side bars, and the danger bar of an item waiting for a confirming key. */
#define SWEAGENT_THEME_ROLE_PICKERS(X) \
	X(picker_bg) X(picker_title) X(picker_text) X(picker_muted) X(picker_section) \
	X(picker_selected_bg) X(picker_selected_text) X(picker_ok) X(picker_border) X(picker_danger)

/* Composer panel (themes with composer_panel): the bar, its margins/edge and the mode word
   roles - the bar and the mode word share the mode's role; mode_shell is the '!' shell
   mode; divider paints the "──── Compaction ────" line. */
#define SWEAGENT_THEME_ROLE_COMPOSER(X) \
	X(composer_bg) X(composer_screen) X(composer_variant) \
	X(mode_code) X(mode_ask) X(mode_debug) X(mode_orchestrator) X(mode_plan) X(mode_shell) \
	X(divider)

/* Toasts (themes with toasts: info notices in the top-right corner with side bars) and
   the transcript selection (themes with copy_on_select: a mouse selection is copied and
   shown inverted). */
#define SWEAGENT_THEME_ROLE_TOASTS_SELECTION(X) \
	X(toast_bg) X(toast_bar) X(toast_text) \
	X(selection_bg) X(selection_text)

/* Every semantic role, in table order. */
#define SWEAGENT_THEME_ROLES(X) \
	SWEAGENT_THEME_ROLE_BASE(X) \
	SWEAGENT_THEME_ROLE_BARS(X) \
	SWEAGENT_THEME_ROLE_POPUPS(X) \
	SWEAGENT_THEME_ROLE_TABLE(X) \
	SWEAGENT_THEME_ROLE_TRANSCRIPT(X) \
	SWEAGENT_THEME_ROLE_DIFF_THOUGHT_FOOTER(X) \
	SWEAGENT_THEME_ROLE_SCANNER_EXIT(X) \
	SWEAGENT_THEME_ROLE_PICKERS(X) \
	SWEAGENT_THEME_ROLE_COMPOSER(X) \
	SWEAGENT_THEME_ROLE_TOASTS_SELECTION(X)

/* The presentation flags with their defaults: Markdown as typed (Task28) instead of
   styled; Thought and tool output as +/- blocks; user panels with left bars, assistant
   footers and message times; the working scanner; the shared picker panel; the composer
   panel with its mode bar, Tab modes, '!' shell mode and the '/' popup; toasts; copy-on-
   select with inverted selection. */
#define SWEAGENT_THEME_FLAGS(X) \
	X(markdown_literal, true) \
	X(collapsible_blocks, false) \
	X(message_panels, false) \
	X(scanner, false) \
	X(picker_panels, false) \
	X(composer_panel, false) \
	X(toasts, false) \
	X(copy_on_select, false) \
	X(front_page, false)

struct Theme {
#define THEME_ROLE_FIELD(r) ThemeRole r;
	SWEAGENT_THEME_ROLES(THEME_ROLE_FIELD)
#undef THEME_ROLE_FIELD
#define THEME_FLAG_FIELD(f, d) bool f = d;
	SWEAGENT_THEME_FLAGS(THEME_FLAG_FIELD)
#undef THEME_FLAG_FIELD
	// Black over the background behind a picker panel, 0..255 (0 = no dimming); a value of the
	// same table, like the flags. Not a presentation flag: --dump-theme reports it beside them.
	int  backdrop_alpha = 0;
	// The Input pane grows with the prompt's lines up to these cell heights (Seppo, 2026-12-25):
	// the conversation's composer and the front page's centred box each cap their growth here.
	// The default keeps the old fixed two-row pane; the themes with the composer panel widen it.
	int  composer_max_lines = 2;
	int  front_composer_max_lines = 2;
	// The idle input bar's text when a theme owns its own wording (kilo's "Ask anything…" with
	// an example); empty keeps the noctium sentence. Reported by --dump-theme as ask_hint.
	String ask_hint;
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