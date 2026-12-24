#include "FrontPage.h"
#include "ThemeEdit.h" // the shared line-boundary helpers the tests pin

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
	WString s("ab\ncd"); // the shared line scans: the composer's cuts are what the naming saw
	expect(WLineStart(s, 3) == 3 && WLineStart(s, 1) == 0 && WLineEnd(s, 1) == 2 && WLineEnd(s, 3) == 5 &&
	           WLineEnd(s, 0) == 2, "the line scans bound each line without its newline");
	return ok;
}

}