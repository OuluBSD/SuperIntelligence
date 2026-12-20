#include "Theme.h"

namespace Upp {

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

static const Array<NamedTheme>& Themes()
{
	static Array<NamedTheme> themes = [] {
		Array<NamedTheme> t;
		{
			// Noctium: ANSI palette slots, so the user's terminal palette applies.
			NamedTheme& n = t.Add();
			n.name = "noctium";
			Theme& m = n.theme;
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
		}
		{
			// Kilo: truecolor values from the kilo 7.9.0 captures.
			Color text(250, 250, 249), muted(166, 160, 155), amber(255, 221, 0),
			      green(137, 209, 133), panel(28, 25, 23), raised(41, 37, 36),
			      screen(12, 10, 9);
			NamedTheme& n = t.Add();
			n.name = "kilo";
			Theme& m = n.theme;
			m.text            = R(text);
			m.user_label      = R(muted, true);
			m.assistant_label = R(amber, true);
			m.assistant_text  = R(text);
			m.code_text       = R(green);
			m.header_bg       = R(panel);
			m.header_text     = R(text);
			m.status_bg       = R(raised);
			m.status_text     = R(muted);
			m.nav_bg          = R(screen);
			m.nav_text        = R(muted);
			m.nav_key         = R(text);
			m.popup_bg        = R(panel);
			m.popup_border    = R(Color(68, 64, 59));
			m.popup_text      = R(text);
			m.focus_bg        = R(amber);
			m.focus_text      = R(screen, true);
			m.input_text      = R(text);
			m.table_header_bg   = R(raised);
			m.table_header_text = R(muted, true);
			m.table_bg          = R(Null);
			m.table_text        = R(text);
			m.table_cursor_bg   = R(amber);
			m.table_cursor_text = R(screen, true);
			m.composer_text     = R(text);
		}
		return t;
	}();
	return themes;
}

static int s_active = 0;

const Theme& ActiveTheme()
{
	return Themes()[s_active].theme;
}

bool SelectTheme(const String& name)
{
	const Array<NamedTheme>& t = Themes();
	for(int i = 0; i < t.GetCount(); i++)
		if(name == t[i].name) {
			s_active = i;
			return true;
		}
	return false;
}

void VisitThemeRoles(const Theme& t, Function<void(const char *, const ThemeRole&)> fn)
{
#define ROLE(r) fn(#r, t.r)
	ROLE(text); ROLE(user_label); ROLE(assistant_label); ROLE(assistant_text); ROLE(code_text);
	ROLE(header_bg); ROLE(header_text); ROLE(status_bg); ROLE(status_text);
	ROLE(nav_bg); ROLE(nav_text); ROLE(nav_key);
	ROLE(popup_bg); ROLE(popup_border); ROLE(popup_text); ROLE(focus_bg); ROLE(focus_text); ROLE(input_text);
	ROLE(table_header_bg); ROLE(table_header_text); ROLE(table_bg); ROLE(table_text);
	ROLE(table_cursor_bg); ROLE(table_cursor_text); ROLE(composer_text);
#undef ROLE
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
		return Json("theme", n.name)("roles", roles);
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
