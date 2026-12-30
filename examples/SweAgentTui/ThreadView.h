#ifndef _SweAgentTui_ThreadView_h_
#define _SweAgentTui_ThreadView_h_
#include <SweAgent/SweAgent.h>
#include "Popup.h"

namespace Upp {

// The noctium thread view: title bar, the input bar above the composer, the
// footer hints and the first-time popups (104x54 captures 145557 .. 150345).

// "Thread: <name> | workspace: <linked folder or (not configured)>"
String ThreadTitle(const String& name, const String& linked_workspace);

// Noctium's token numbers: below 1000 as is, then "2.23K", "4.60K", "1.25M".
String FormatTokenCount(int64 n);
// "[tokens:{in:2.23K out:12}]"; empty while no usage is known.
String TokenCounterText(int64 in, int64 out);
// Sums the usage of the assistant messages on the selected branch.
void   ConversationTokens(const Conversation& conversation, int64& in, int64& out, bool running = false);

// What the current turn has done since its user message: provider requests
// (assistant messages, plus the one in progress) and tool results.
struct TurnProgress {
	int  requests = 0;
	int  tools = 0;
	int  tool_calls = 0;     // tool calls on the whole branch (for the first-time popup)
	bool answering = false;  // text or a tool call has arrived in this turn
	String reasoning;        // the latest reasoning of this turn's assistant messages
};
TurnProgress ConversationProgress(const Conversation& conversation, bool running);

// The input bar text: idle "What can I help with?"; while a turn runs
// "Thinking(0s)..." or "Processing(2s)..." with "[time:2s req:1 tools:0]" on
// the right, before the O₂ end cap. Themes with the composer panel (kilo) keep the bar
// clear at rest -- its invite lives inside the edit as the ghost hint instead.
String InputBarText(bool running, bool answering, int64 phase_secs);
// The composer's idle hint: the theme's ask_hint, else noctium's sentence. Shown dimmed in
// the empty input pane and written into it by Right (kilo's placeholder).
String ComposerIdleHint();
// The operator-reply suggestion for a finished conversation (Seppo 2026-12-30): the last
// explicit quoted reply directive in the text ('reply "LGTM"', 'type `continue`'), so the
// ghost hint can carry what the human would answer next; Right accepts it into the edit.
// Empty when the text holds no such directive -- an answered thread then shows no hint.
String SuggestedReplyFromText(const String& text);
// `max_steps` (the session's step budget, 0 = unknown/unlimited) renders req as "N/max" so a
// running turn shows its cap approaching before it hits it (T11, Seppo 2026-12-28).
String InputBarRight(bool running, int64 turn_secs, const TurnProgress& progress, int max_steps = 0);
// Preferences "Show reasoning in input pane while running": the bar text followed by
// the first line of the turn's latest reasoning (at most `max_cells` cells of it).
String InputBarWithReasoning(const String& bar, const String& reasoning, int max_cells = 80);

// SI-TEST C6: a send (Ctrl-D, F5), /compact or a '!' command refused while a turn runs
// leaves the draft in the input pane and shows why in the input bar. The note replaces
// the bar's left text (the right part keeps counting) for MS of the UI clock, until the
// turn ends or the thread is left; a later key on the fake replay clock (60 s a key)
// ends it too. The bar keeps its status roles: no colors of its own.
struct BusyNote {
	enum { MS = 5000 };
	String text;
	int64  until = 0; // UI clock in ms
	void   Set(const String& t, int64 now_ms) { text = t; until = now_ms + MS; }
	void   Clear()                            { text.Clear(); until = 0; }
	bool   Active(int64 now_ms, bool running) const { return running && !text.IsEmpty() && now_ms < until; }
	// The bar's left text: the note while it is active, else `bar`.
	String Bar(const String& bar, int64 now_ms, bool running) const { return Active(now_ms, running) ? text : bar; }
};
extern const char *BUSY_SEND_TEXT;    // "Busy: draft preserved; wait or stop with F6 before sending."
extern const char *BUSY_RUN_TEXT;     // ... before running. ('!' shell mode)
extern const char *BUSY_COMPACT_TEXT; // ... before /compact.

// Footer hints as alternating label and key segments. History focus adds
// Workspace:w and Rename:n. A non-empty token counter follows the hints.
// `signals` is the live status strip (Seppo 2026-12-28: carry signal -- broker link state,
// effective workspace -- instead of constant key hints); it precedes the counter and defaults
// empty so existing callers and byte-goldens stay identical.
Vector<String> ThreadViewFooterSegments(bool history_focus, const String& tokens,
                                        const String& signals = String());

// The folder that holds .git, starting at `dir` and going up; empty if none.
String FindGitRoot(const String& dir);

// Help ids for "Don't show again" (sweagenttui.json, as the start-flow help).
extern const char *THREAD_VIEW_HELP;      // tips on the first open
extern const char *THREAD_STARTED_HELP;   // first send
extern const char *RUNNING_COMMANDS_HELP; // first tool call
extern const char *WORKSPACE_INTRO_HELP;  // first 'w'

PopupSpec ThreadViewTipsSpec();
PopupSpec ThreadStartedSpec();
PopupSpec RunningCommandsSpec();
PopupSpec WorkspaceIntroSpec();
// The git repository of the current directory, or (repo empty) none found.
PopupSpec WorkspaceChooserSpec(const String& repo, const String& cwd);
PopupSpec WorkspacePathSpec();
PopupSpec WorkspaceLinkedSpec(const String& linked);
PopupSpec RenameThreadSpec(const String& current);
// The project tag box of a thread: pre-filled with its current tag, empty clears it.
PopupSpec TagThreadSpec(const String& name, const String& current);
// The tty attach box: an input pre-filled with the thread's current endpoint; empty clears it.
PopupSpec TtyAttachSpec(const String& name, const String& current);
// After a successful attach: how to use the same tty by hand from another terminal (Seppo's
// reminder rule) -- socat UNIX-CONNECT for sockets, screen/picocom for serial devices.
PopupSpec TtyReminderSpec(const String& endpoint);
PopupSpec ThreadErrorSpec(const String& text);

bool RunThreadViewTests();

}

#endif
