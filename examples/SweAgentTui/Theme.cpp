#include "Theme.h"
#include <CtrlCore/CtrlCore.h>

namespace Upp {

Color SlotRgb(int slot)
{
	static const byte rgb[16][3] = {
		{   0,   0,   0 }, { 205,   0,   0 }, {   0, 205,   0 }, { 205, 205,   0 },
		{   0,   0, 238 }, { 205,   0, 205 }, {   0, 205, 205 }, { 229, 229, 229 },
		{ 127, 127, 127 }, { 255,   0,   0 }, {   0, 255,   0 }, { 255, 255,   0 },
		{  92,  92, 255 }, { 255,   0, 255 }, {   0, 255, 255 }, { 255, 255, 255 },
	};
	const byte *c = rgb[slot & 15];
	return Color(c[0], c[1], c[2]);
}

Color ThemeColor(Color c)
{
#ifdef PLATFORM_TUI
	return c;
#else
	int slot = IsNull(c) ? -1 : c.GetSpecial();
	return slot >= 0 && slot < 16 ? SlotRgb(slot) : c;
#endif
}

Font ThemeRole::Apply(Font f) const
{
	if(bold) f.Bold();
	if(underline) f.Underline();
	if(italic) f.Italic();
	return f;
}

static ThemeRole R(Color c, bool bold = false, bool underline = false, bool italic = false)
{
	ThemeRole r;
	r.color = c;
	r.bold = bold;
	r.underline = underline;
	r.italic = italic;
	return r;
}

static Color P(int n) { return Color::Special(n); }

struct NamedTheme {
	const char *name;
	Theme       theme;
};

// The full presentation table captured from kilo 7.9.0 (roles, flags, backdrop, ask_hint), with
// its amber accent parameterized: the codex and claude themes are this same structure over each
// brand's accent until their own captures replace it.
static void ApplyKiloTable(Theme& m, Color accent)
{
	Color text(250, 250, 249), muted(166, 160, 155), green(137, 209, 133), panel(28, 25, 23),
	      raised(41, 37, 36), screen(12, 10, 9), dark_yellow(204, 167, 0), blue(55, 148, 255);
	m.screen_bg       = R(screen);
	m.text            = R(text);
	m.user_label      = R(muted, true);
	m.assistant_label = R(accent, true);
	m.assistant_text  = R(text);
	m.code_text       = R(green);
	m.header_bg       = R(panel);
	m.header_text     = R(text);
	// The status bar over the composer paints in the screen colour, not kilo's captured raised
	// paper (Seppo, 2026-12-25): under the composer panel the grey band read as an unnecessary
	// strip; on black it merges into the dark background.
	m.status_bg       = R(screen);
	m.status_text     = R(muted);
	m.nav_bg          = R(screen);
	m.nav_text        = R(muted);
	m.nav_key         = R(text);
	m.popup_bg        = R(panel);
	m.popup_border    = R(Color(68, 64, 59));
	m.popup_text      = R(text);
	m.focus_bg        = R(accent);
	m.focus_text      = R(screen, true);
	m.input_text      = R(text);
	m.table_header_bg   = R(raised);
	m.table_header_text = R(muted, true);
	m.table_bg          = R(Null);
	m.table_text        = R(text);
	m.table_cursor_bg   = R(accent);
	m.table_cursor_text = R(screen, true);
	m.composer_text     = R(text);
	// Transcript look (152353, 152441, 153628, 155243, 155405, 155450).
	m.transcript_bg     = R(screen);
	m.panel_bg          = R(panel);
	m.user_bar          = R(muted);
	m.tool_bar          = R(screen);
	m.muted             = R(muted);
	m.md_heading        = R(accent, true);
	m.md_bold           = R(accent, true);
	m.md_italic         = R(dark_yellow, false, false, true);
	m.md_code           = R(green);
	m.md_list_marker    = R(accent);
	m.md_quote_bar      = R(muted);
	m.md_quote_text     = R(text, false, false, true);
	m.md_link_text      = R(blue, false, true);
	m.md_link_url       = R(accent, false, true);
	m.md_table_border   = R(muted);
	m.md_table_header   = R(accent, true);
	m.diff_marker       = R(blue);
	m.diff_add_text     = R(green);
	m.diff_add_bg       = R(Color(18, 35, 24));
	m.diff_del_text     = R(Color(255, 100, 103));
	m.diff_del_bg       = R(Color(42, 18, 20));
	m.thought_label     = R(dark_yellow);
	m.thought_open      = R(Color(151, 123, 3));
	m.thought_text      = R(Color(184, 183, 182));
	m.footer_mode       = R(muted);
	m.footer_text       = R(text);
	m.footer_muted      = R(muted);
	m.scanner_head      = R(Color(173, 167, 161));
	m.scanner_tail1     = R(Color(112, 108, 104));
	m.scanner_tail2     = R(Color(77, 74, 71));
	m.scanner_tail3     = R(Color(54, 51, 49));
	m.scanner_tail4     = R(Color(40, 37, 35));
	m.scanner_idle      = R(Color(69, 65, 63));
	m.exit_logo         = R(accent, true);
	m.exit_text         = R(text, true);
	m.exit_muted        = R(muted);
	// Pickers, composer, toast and selection (151718, 154117, 153839, 152025, 154533, 155503).
	m.picker_bg            = R(panel);
	m.picker_title         = R(text, true);
	m.picker_text          = R(text);
	m.picker_muted         = R(muted);
	m.picker_section       = R(accent, true);
	m.picker_selected_bg   = R(accent);
	m.picker_selected_text = R(screen, true);
	m.picker_ok            = R(green);
	m.picker_border        = R(Color(68, 64, 59));
	m.picker_danger        = R(Color(255, 100, 103)); // kilo's error color (diff_del_text)
	m.composer_bg          = R(raised);
	m.composer_screen      = R(screen);
	m.composer_variant     = R(dark_yellow, true);
	m.mode_code            = R(muted);
	m.mode_ask             = R(accent);
	m.mode_debug           = R(dark_yellow);
	m.mode_orchestrator    = R(blue);
	m.mode_plan            = R(muted);
	m.mode_shell           = R(accent);
	m.divider              = R(accent);
	m.toast_bg             = R(panel);
	m.toast_bar            = R(blue);
	m.toast_text           = R(text);
	m.selection_bg         = R(text);
	m.selection_text       = R(screen);
	m.markdown_literal   = false;
	m.collapsible_blocks = true;
	m.message_panels     = true;
	m.scanner            = true;
	m.picker_panels      = true;
	m.composer_panel     = true;
	m.toasts             = true;
	m.copy_on_select     = true;
	m.front_page         = true;
	m.backdrop_alpha     = 150;
	// The composer grows with the prompt: three lines in the conversation, five on the front
	// page (Seppo, 2026-12-25).
	m.composer_max_lines      = 3;
	m.front_composer_max_lines = 5;
	// Kilo's composer invites with an example question (kilo-20261219-151109.139).
	m.ask_hint           = "Ask anything... \"Fix a TODO in the codebase\"";
}

static const Array<NamedTheme>& Themes()
{
	// Common core: both frontends live in this one table and every widget reads it through
	// ActiveTheme(); code never asks which theme is active. Each theme starts from the Theme{}
	// defaults (Null inheritance, literal Markdown, flags off, backdrop_alpha 0) and lists
	// only its own deltas, so the difference between the frontends stays visible here and
	// nowhere else.
	static Array<NamedTheme> themes = [] {
		Array<NamedTheme> t;
		{
			// Noctium: ANSI palette slots, so the user's terminal palette applies.
			NamedTheme& n = t.Add();
			n.name = "noctium";
			Theme& m = n.theme;
			m.screen_bg       = R(Null);
			m.text            = R(Null);
			m.user_label      = R(Null, false, true);
			m.assistant_label = R(P(4), false, true);
			m.assistant_text  = R(P(4));
			m.code_text       = R(P(12), false, false, true);
			m.header_bg       = R(P(2));
			m.header_text     = R(P(0));
			m.status_bg       = R(P(6));
			m.status_text     = R(P(0));
			m.nav_bg          = R(P(6));
			m.nav_text        = R(P(0));
			m.nav_key         = R(P(1));
			m.popup_bg        = R(Null);
			m.popup_border    = R(Null);
			m.popup_text      = R(Null);
			m.focus_bg        = R(P(6));
			m.focus_text      = R(P(0));
			m.input_text      = R(Null);
			m.table_header_bg   = R(P(2));
			m.table_header_text = R(P(0));
			m.table_bg          = R(Null);
			m.table_text        = R(Null);
			m.table_cursor_bg   = R(P(6));
			m.table_cursor_text = R(P(0));
			m.composer_text     = R(Null);
			// The noctium transcript stays literal (flags off); only the exit summary
			// logo has a color.
			m.exit_logo         = R(P(6));
		}
		{
			// Kilo: truecolor values from the kilo 7.9.0 captures, amber accent.
			NamedTheme& n = t.Add();
			n.name = "kilo";
			ApplyKiloTable(n.theme, Color(255, 221, 0));
		}
		{
			// Codex and Claude stubs (placeholder looks until their own captures exist): the
			// full presentation over each brand's accent -- codex blue, claude terracotta.
			const char *names[2] = { "codex", "claude" };
			Color accents[2] = { Color(55, 148, 255), Color(217, 119, 87) };
			for(int i = 0; i < 2; i++) {
				NamedTheme& n = t.Add();
				n.name = names[i];
				ApplyKiloTable(n.theme, accents[i]);
			}
		}
		return t;
	}();
	return themes;
}

// The kilo look is the product's default frontend; "--theme noctium" picks the other one.
static const char *s_default_theme = "kilo";

static int& Active()
{
	static int idx = -1;
	if(idx < 0) {
		idx = 0;
		const Array<NamedTheme>& t = Themes();
		for(int i = 0; i < t.GetCount(); i++)
			if(String(t[i].name) == s_default_theme) {
				idx = i;
				break;
			}
	}
	return idx;
}

const Theme& ActiveTheme()
{
	return Themes()[Active()].theme;
}

String ActiveThemeName()
{
	return Themes()[Active()].name;
}

bool SelectTheme(const String& name)
{
	const Array<NamedTheme>& t = Themes();
	for(int i = 0; i < t.GetCount(); i++)
		if(name == t[i].name) {
			Active() = i;
			return true;
		}
	return false;
}

void VisitThemeRoles(const Theme& t, Function<void(const char *, const ThemeRole&)> fn)
{
#define VISIT_ROLE(r) fn(#r, t.r);
	SWEAGENT_THEME_ROLES(VISIT_ROLE)
#undef VISIT_ROLE
}

void VisitThemeFlags(const Theme& t, Function<void(const char *, bool)> fn)
{
	// backdrop_alpha is not a flag; ThemeJson reports it beside the flags.
#define VISIT_FLAG(f, d) fn(#f, t.f);
	SWEAGENT_THEME_FLAGS(VISIT_FLAG)
#undef VISIT_FLAG
}

static int Xterm256(Color c)
{
	auto level = [](int v) { return v < 48 ? 0 : v < 115 ? 1 : (v - 35) / 40; };
	int r = level(c.GetR()), g = level(c.GetG()), b = level(c.GetB());
	return 16 + 36 * r + 6 * g + b;
}

String RoleSgr(const ThemeRole& role, bool truecolor)
{
	Vector<String> p;
	if(role.bold) p.Add("1");
	if(role.italic) p.Add("3");
	if(role.underline) p.Add("4");
	if(!IsNull(role.color)) {
		int slot = role.color.GetSpecial();
		if(slot >= 0)
			p.Add(AsString(slot < 8 ? 30 + slot : 90 + slot - 8));
		else if(truecolor)
			p.Add(Format("38;2;%d;%d;%d", role.color.GetR(), role.color.GetG(), role.color.GetB()));
		else
			p.Add(Format("38;5;%d", Xterm256(role.color)));
	}
	return Join(p, ";");
}

String ThemeJson(const String& name)
{
	for(const NamedTheme& n : Themes()) {
		if(name != n.name)
			continue;
		Json roles;
		VisitThemeRoles(n.theme, [&](const char *role, const ThemeRole& r) {
			Value color;
			if(!IsNull(r.color))
				color = r.color.GetSpecial() >= 0 ? Format("slot:%d", r.color.GetSpecial())
				        : Format("#%02x%02x%02x", r.color.GetR(), r.color.GetG(), r.color.GetB());
			roles(role, Json("color", color)("bold", r.bold)("underline", r.underline)("italic", r.italic));
		});
		Json flags;
		VisitThemeFlags(n.theme, [&](const char *flag, bool value) { flags(flag, value); });
		// backdrop_alpha: how dark a picker panel makes the screen behind it (0: not at all);
		// ask_hint: the theme's own idle input bar text (empty: the noctium sentence);
		// composer_max_lines / front_composer_max_lines: the Input pane's growth caps.
		return Json("theme", n.name)("roles", roles)("flags", flags)("backdrop_alpha", n.theme.backdrop_alpha)
		       ("ask_hint", n.theme.ask_hint)("composer_max_lines", n.theme.composer_max_lines)
		       ("front_composer_max_lines", n.theme.front_composer_max_lines);
	}
	return String();
}

Vector<String> ThemeNames()
{
	Vector<String> names;
	for(const NamedTheme& t : Themes())
		names.Add(t.name);
	return names;
}

}
