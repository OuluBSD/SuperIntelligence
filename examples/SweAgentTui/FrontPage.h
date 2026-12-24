#ifndef _SweAgentTui_FrontPage_h_
#define _SweAgentTui_FrontPage_h_
#include <Core/Core.h>

namespace Upp {

// The front page is a state of the session window ("a conversation without a session yet",
// main.cpp): its decoration and keys live there, over the real composer. What stays here is
// the thread naming rule -- the first non-empty line of the prompt, trimmed, at most 32 cells.
String  FrontPageThreadName(const String& message);
bool    RunFrontPageTests();

}

#endif