#ifndef _SweAgentTui_Markdown_h_
#define _SweAgentTui_Markdown_h_
#include <Core/Core.h>
namespace Upp {
// Textual terminal presentation; never opens links or executes code.
String RenderTuiMarkdown(const String& source, int columns);
}
#endif
