#ifndef _SweAgentTui_ToolApproval_h_
#define _SweAgentTui_ToolApproval_h_
#include <SweAgent/SweAgent.h>
#include "Popup.h"

namespace Upp {

// Tool approvals of the live UI (SI Task 45). The sessions run with
// AgentSessionToolPolicy::APPROVED_TOOLS: in a session whose approval mode asks
// (Security "Require approvals for running shell commands" [on] = AgentConfig::mode
// "confirm"), each shell, file_write or file_edit call waits in the runtime until
// the UI decides it. Noctium has no captured approval box; this one uses the
// start-flow popup box.

// "Run this shell command?" with the command, the thread and the folder, and
// Yes, run it / Yes, and don't ask again for <tool> in this thread / No, don't run it.
PopupSpec ToolApprovalSpec(const AgentToolApproval& approval, const String& thread);
// Row index (or -1 for ESC) to the decision; ESC and anything unknown deny.
AgentToolDecision ToolApprovalDecision(int choice);
// Shows the popup for the session's waiting call, if any, and decides it.
// Returns false if nothing was waiting.
bool AskToolApproval(AgentSessionRuntime& runtime, const String& session_id, const String& thread,
                     PopupRunner run);

// The operator questionnaire (Seppo 2026-12-30): the question a running session raised through
// its ask_question tool, with its options as rows; the last row opens an editable custom
// answer under the same question. Free-form questions go straight to the input phase.
PopupSpec QuestionnaireSpec(const AgentQuestion& question, const String& thread);
// Shows the questionnaire for the session's waiting question and delivers the picked or typed
// value as the answer. Returns false when nothing was waiting, or when the user deferred with
// ESC (or submitted nothing) -- the question then keeps waiting for a later attempt.
bool AskQuestionnaire(AgentSessionRuntime& runtime, const String& session_id, const String& thread,
                      PopupRunner run);

// The tool result as shown in the history: at most `max_lines` lines, then
// "... (N more lines)".
String ClipToolResult(const String& text, int max_lines = 30);

// Empty if the thread's key reference (or, without one, the provider's default
// key file) gives a key; else a message that points to the configuration menu.
String MissingKeyText(const AgentSessionInfo& info);
// A failed turn's error with a hint where to fix it (key, model).
String ReadableTurnError(const String& error);

bool RunToolTests();

}

#endif
