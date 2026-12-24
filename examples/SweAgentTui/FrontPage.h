#ifndef _SweAgentTui_FrontPage_h_
#define _SweAgentTui_FrontPage_h_
#include <Core/Core.h>

namespace Upp {

// The kilo-style front page a themes-with-front_page app opens on at launch: the BZR block
// letter logo above an "ask anything" line. An accepted prompt (Enter or Ctrl-D, never empty)
// starts a new thread with that text; Esc leaves to the thread list, as kilo's home does not
// need one. The name helper is pure so tests cover it without a terminal.
String  FrontPageThreadName(const String& message); // first line, trimmed, at most 32 cells
bool    RunFrontPageUi(String& start_text);         // true when a non-empty prompt was accepted
bool    RunFrontPageTests();

}

#endif