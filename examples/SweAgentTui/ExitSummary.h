#ifndef _SweAgentTui_ExitSummary_h_
#define _SweAgentTui_ExitSummary_h_
#include <Core/Core.h>

namespace Upp {

// What SweAgentTui prints to the normal terminal when it quits after a thread was
// open: a small BZR block-letter logo, the thread name, its session id and the
// exact command that reopens it. Colors come from the exit_* theme roles.
Vector<String> BzrLogo();
String ExitSummaryText(const String& name, const String& id, const String& command, bool color, bool truecolor);
// One argument for a POSIX shell: as is when safe, else in single quotes.
String ShellQuote(const String& arg);
// "<exe> [args...] --session <id>", each part quoted for the shell.
String ReopenCommand(const String& exe, const Vector<String>& args, const String& id);
// Printed once when the process exits, after the TUI has left the alternate screen.
void   SetExitSummary(const String& text);
// The terminal gets colors when stdout is a terminal; truecolor when the terminal says so.
bool   ExitSummaryColor();
bool   ExitSummaryTruecolor();

bool   RunExitSummaryTests();

}

#endif
