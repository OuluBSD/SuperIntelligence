#include "ExitSummary.h"
#include "Theme.h"
#include <stdio.h>
#ifdef PLATFORM_POSIX
#include <unistd.h>
#endif

namespace Upp {

Vector<String> BzrLogo()
{
	// B, Z and R drawn with half blocks: 3 rows, 4 cells a letter.
	Vector<String> logo;
	logo << "\xe2\x96\x88\xe2\x96\x80\xe2\x96\x80\xe2\x96\x84 \xe2\x96\x80\xe2\x96\x80\xe2\x96\x80\xe2\x96\x88 \xe2\x96\x88\xe2\x96\x80\xe2\x96\x80\xe2\x96\x84"
	     << "\xe2\x96\x88\xe2\x96\x80\xe2\x96\x80\xe2\x96\x84  \xe2\x96\x84\xe2\x96\x80  \xe2\x96\x88\xe2\x96\x84\xe2\x96\x84\xe2\x96\x80"
	     << "\xe2\x96\x88\xe2\x96\x84\xe2\x96\x84\xe2\x96\x80 \xe2\x96\x88\xe2\x96\x84\xe2\x96\x84\xe2\x96\x84 \xe2\x96\x88 \xe2\x96\x80\xe2\x96\x84";
	return logo;
}

static String Styled(const String& text, const ThemeRole& role, bool color, bool truecolor)
{
	String sgr = color ? RoleSgr(role, truecolor) : String();
	return sgr.IsEmpty() ? text : "\x1b[" + sgr + "m" + text + "\x1b[0m";
}

static String Clean(const String& s)
{
	String out;
	for(int i = 0; i < s.GetCount(); i++) {
		byte c = s[i];
		out.Cat(c < 32 || c == 127 ? '?' : (char)c);
	}
	return out;
}

String ExitSummaryText(const String& name, const String& id, const String& command, bool color, bool truecolor)
{
	const Theme& t = ActiveTheme();
	Vector<String> logo = BzrLogo();
	String right[3] = {
		Styled(Clean(name), t.exit_text, color, truecolor),
		Styled("Session " + Clean(id), t.exit_muted, color, truecolor),
		Styled(Clean(command), t.exit_muted, color, truecolor),
	};
	String out = "\n";
	for(int i = 0; i < 3; i++)
		out << "  " << Styled(logo[i], t.exit_logo, color, truecolor) << "   " << right[i] << "\n";
	return out << "\n";
}

String ShellQuote(const String& arg)
{
	if(arg.IsEmpty()) return "''";
	bool safe = true;
	for(char c : arg)
		if(!(IsAlNum(c) || strchr("-_./=:,+@%", c))) { safe = false; break; }
	if(safe) return arg;
	String out = "'";
	for(char c : arg) {
		if(c == '\'') out << "'\\''";
		else out.Cat(c);
	}
	return out << "'";
}

String ReopenCommand(const String& exe, const Vector<String>& args, const String& id)
{
	String out = ShellQuote(exe);
	for(const String& a : args) out << ' ' << ShellQuote(a);
	return out << " --session " << ShellQuote(id);
}

static String& SummaryText()
{
	static String text;
	return text;
}

static void PrintSummary()
{
	const String& text = SummaryText();
	if(text.GetCount()) {
		fwrite(~text, 1, text.GetCount(), stdout);
		fflush(stdout);
	}
}

void SetExitSummary(const String& text)
{
	static bool registered = false;
	SummaryText() = text;
	if(!registered) {
		registered = true;
		atexit(PrintSummary);
	}
}

bool ExitSummaryColor()
{
#ifdef PLATFORM_POSIX
	return isatty(1) && GetEnv("TERM") != "dumb" && GetEnv("NO_COLOR").IsEmpty();
#else
	return false;
#endif
}

bool ExitSummaryTruecolor()
{
	String ct = ToLower(GetEnv("COLORTERM")), tui = ToLower(GetEnv("UPP_TUI_COLORS"));
	return ct == "truecolor" || ct == "24bit" || tui == "truecolor";
}

bool RunExitSummaryTests()
{
	bool ok = true;
	auto expect = [&](bool c, const char *m) { if(!c) Cerr() << "FAIL: " << m << "\n"; ok &= c; };
	Vector<String> logo = BzrLogo();
	bool widths = logo.GetCount() == 3;
	for(const String& row : logo) widths &= ToUnicode(row, CHARSET_UTF8).GetCount() == 14;
	expect(widths, "the BZR logo is 3 rows of 14 cells");
	String plain = ExitSummaryText("testi", "abc123", "SweAgentTui --session abc123", false, false);
	expect(plain == "\n  " + logo[0] + "   testi\n  " + logo[1] + "   Session abc123\n  " + logo[2] +
	       "   SweAgentTui --session abc123\n\n", "the summary lists name, id and command beside the logo");
	expect(plain.Find('\x1b') < 0, "no escapes without color");
	expect(ShellQuote("a b") == "'a b'" && ShellQuote("it's") == "'it'\\''s'" && ShellQuote("/x/y-1") == "/x/y-1",
	       "shell quoting");
	expect(ReopenCommand("/bin/Swe Agent", Vector<String>() << "--theme" << "kilo", "id1") ==
	       "'/bin/Swe Agent' --theme kilo --session id1", "the reopen command");
	ThemeRole slot;
	slot.color = Color::Special(6);
	ThemeRole rgb;
	rgb.color = Color(255, 221, 0);
	rgb.bold = true;
	expect(RoleSgr(slot, true) == "36" && RoleSgr(rgb, true) == "1;38;2;255;221;0" && RoleSgr(rgb, false) == "1;38;5;220" &&
	       RoleSgr(ThemeRole(), true).IsEmpty(), "role colors as SGR");
	return ok;
}

}
