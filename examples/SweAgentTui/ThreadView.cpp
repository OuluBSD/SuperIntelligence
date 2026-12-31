#include "ThreadView.h"
#include "ThreadList.h"
#include "StartFlow.h"

#ifdef PLATFORM_POSIX
#include <sys/stat.h>
#endif

namespace Upp {

const char *THREAD_VIEW_HELP = "thread-view";
const char *THREAD_STARTED_HELP = "thread-started";
const char *RUNNING_COMMANDS_HELP = "running-commands";
const char *WORKSPACE_INTRO_HELP = "workspace-intro";

String ThreadTitle(const String& name, const String& linked_workspace)
{
	return "Thread: " + name + " | workspace: " +
	       (linked_workspace.IsEmpty() ? String("(not configured)") : linked_workspace);
}

String FormatTokenCount(int64 n)
{
	if(n < 1000)
		return AsString(n);
	// Two decimals, rounded: 2234 -> 2.23K, 4600 -> 4.60K.
	int64 unit = n < 1000000 ? 1000 : 1000000;
	int64 hundredths = (n * 100 + unit / 2) / unit;
	String decimals = AsString(hundredths % 100);
	return AsString(hundredths / 100) + "." + (decimals.GetCount() < 2 ? "0" + decimals : decimals) +
	       (unit == 1000 ? "K" : "M");
}

String TokenCounterText(int64 in, int64 out)
{
	if(in <= 0 && out <= 0)
		return String();
	return "[tokens:{in:" + FormatTokenCount(in) + " out:" + FormatTokenCount(out) + "}]";
}

void ConversationTokens(const Conversation& conversation, int64& in, int64& out, bool running)
{
	in = out = 0;
	Vector<int> path = conversation.GetPath();
	int end = path.GetCount();
	if(running) // noctium counts a turn when it ends (145803.858: the tool call's usage is not in yet)
		while(end > 0 && conversation.Get(path[end - 1]).role != "user")
			end--;
	// After a compaction (Conversation::context_start) the context starts with the summary:
	// its text is the next request's input; the requests before it no longer count.
	int from = 0;
	if(conversation.context_start >= 0) {
		int at = FindIndex(path, conversation.context_start);
		if(at >= 0) {
			in += conversation.Get(path[at]).usage.completion_tokens;
			from = at + 1;
		}
	}
	for(int i = from; i < end; i++) {
		const ConversationMessage& m = conversation.Get(path[i]);
		if(m.role == "assistant") {
			in += m.usage.prompt_tokens;
			out += m.usage.completion_tokens;
		}
	}
}

TurnProgress ConversationProgress(const Conversation& conversation, bool running)
{
	TurnProgress p;
	Vector<int> path = conversation.GetPath();
	int last_user = -1;
	for(int i = 0; i < path.GetCount(); i++) {
		const ConversationMessage& m = conversation.Get(path[i]);
		p.tool_calls += m.tool_calls.GetCount();
		if(m.role == "user")
			last_user = i;
	}
	for(int i = last_user + 1; i < path.GetCount(); i++) {
		const ConversationMessage& m = conversation.Get(path[i]);
		if(m.role == "assistant") {
			p.requests++;
			p.answering = true;
			if(!m.reasoning.IsEmpty())
				p.reasoning = m.reasoning;
		}
		else if(m.role == "tool")
			p.tools++;
	}
	// The request in progress; none while the last request's tool calls wait or run
	// (noctium 145803.858: "req:1" under the Running commands popup).
	bool tools_waiting = path.GetCount() > last_user + 1 &&
	                     conversation.Get(path.Top()).role == "assistant" &&
	                     conversation.Get(path.Top()).tool_calls.GetCount();
	if(running && !tools_waiting)
		p.requests++;
	return p;
}

const char *BUSY_SEND_TEXT = "Busy: draft preserved; wait or stop with F6 before sending.";
const char *BUSY_RUN_TEXT = "Busy: draft preserved; wait or stop with F6 before running.";
const char *BUSY_COMPACT_TEXT = "Busy: wait or stop with F6 before /compact.";

String InputBarText(bool running, bool answering, int64 phase_secs)
{
	if(!running) {
		// The kilo composer carries its invite inside the edit (the ghost hint), so the bar
		// stays clear at rest; noctium keeps its sentence in the bar.
		if(ActiveTheme().composer_panel) return String();
		const String& hint = ActiveTheme().ask_hint; // kilo owns its own wording; empty keeps noctium's
		return hint.IsEmpty() ? String("What can I help with?") : hint;
	}
	return String(answering ? "Processing" : "Thinking") + "(" + AsString(max<int64>(0, phase_secs)) + "s)...";
}

String ComposerIdleHint()
{
	const String& hint = ActiveTheme().ask_hint;
	return hint.IsEmpty() ? String("What can I help with?") : hint;
}

String SuggestedReplyFromText(const String& text)
{
	// Only the tail carries the closing directive; scanning it keeps long answers cheap.
	const String tail = text.GetCount() > 1200 ? text.Right(1200) : text;
	String lower = ToLower(tail);
	static const char *const VERBS[] = { "reply", "respond", "answer", "say", "type", "send", "write" };
	String best;
	int best_at = -1; // the newest parsable directive wins
	for(const char *verb : VERBS) {
		int at = 0;
		while((at = lower.Find(verb, at)) >= 0) {
			at += strlen(verb);
			// Padding between verb and quote: spaces, punctuation and markdown noise only --
			// but never the quote itself, which is where the suggestion starts.
			int i = at;
			auto skip_pad = [&]() {
				while(i < lower.GetCount()) {
					char c = lower[i];
					if(IsAlNum(c) || c == '_' || c == '"' || c == '\'' || c == '`')
						break;
					i++;
				}
			};
			skip_pad();
			// One connective ("with", "back") may sit in between; anything else voids the hit.
			if(i < lower.GetCount() && (IsAlNum(lower[i]) || lower[i] == '_')) {
				int w0 = i;
				while(i < lower.GetCount() && (IsAlNum(lower[i]) || lower[i] == '_'))
					i++;
				String word = lower.Mid(w0, i - w0);
				if(word != "with" && word != "back")
					continue;
				skip_pad();
			}
			if(i >= lower.GetCount())
				continue;
			char q = lower[i];
			if(q != '"' && q != '\'' && q != '`')
				continue;
			int close = tail.Find(q, i + 1);
			if(close < 0)
				continue;
			String inner = TrimBoth(tail.Mid(i + 1, close - i - 1));
			bool multiline = false;
			for(int k = 0; k < inner.GetCount(); k++)
				if(inner[k] == '\n') { multiline = true; break; }
			if(inner.IsEmpty() || multiline || inner.GetCount() > 80)
				continue;
			if(at > best_at) {
				best_at = at;
				best = inner;
			}
		}
	}
	return best;
}

String InputBarRight(bool running, int64 turn_secs, const TurnProgress& progress, int max_steps)
{
	if(!running)
		return String();
	String req = AsString(progress.requests);
	if(max_steps > 0) // T11: each provider request is one step; the "/max" shows the approaching cap
		req += "/" + AsString(max_steps);
	return "[time:" + AsString(max<int64>(0, turn_secs)) + "s req:" + req +
	       " tools:" + AsString(progress.tools) + "]";
}

String InputBarWithReasoning(const String& bar, const String& reasoning, int max_cells)
{
	String line;
	for(const String& l : Split(reasoning, '\n'))
		if(!TrimBoth(l).IsEmpty()) {
			line = TrimBoth(l);
			break;
		}
	if(line.IsEmpty())
		return bar;
	WString w = ToUnicode(line, CHARSET_UTF8);
	for(int i = 0; i < w.GetCount(); i++)
		if(w[i] < ' ')
			w.Set(i, ' ');
	if(w.GetCount() > max_cells)
		w = w.Left(max(0, max_cells - 3)) + WString("...");
	return bar + " " + FromUnicode(w, CHARSET_UTF8);
}

Vector<String> ThreadViewFooterSegments(bool history_focus, const String& tokens,
                                        const String& signals)
{
	Vector<String> s;
	if(ActiveTheme().composer_panel) {
		// Kilo's bottom line carries no nav-key hints -- the mode word lives in the composer
		// frame and the edit explains its own keys; only the turn counters ride along.
		// The signal strip (ws/broker) is live state, not a hint, so it rides here too.
		if(!signals.IsEmpty())
			s << " " + signals;
		if(!tokens.IsEmpty())
			s << " " + tokens;
		return s;
	}
	s << "Nav:" << "↑" << "/" << "↓" << "/" << "→" << "/" << "←" << "/" << "PgUp" << "/" << "PgDn"
	  << "/" << "Home" << "/" << "End" << " Send:" << "Ctrl-d";
	if(history_focus)
		s << " FocusInput:" << "i" << " Workspace:" << "w" << " Rename:" << "n" << " Back:" << "ESC";
	else
		s << " FocusHistory:" << "ESC";
	if(!signals.IsEmpty())
		s << " " << signals;
	if(!tokens.IsEmpty())
		s << " " + tokens;
	return s;
}

String FindGitRoot(const String& dir)
{
	String at = NormalizePath(dir);
	while(!at.IsEmpty()) {
		String git = AppendFileName(at, ".git");
		if(DirectoryExists(git) || FileExists(git))
			return at;
		String up = GetFileFolder(at);
		if(up == at || up.IsEmpty())
			break;
		at = up;
	}
	return String();
}

PopupSpec ThreadViewTipsSpec()
{
	// The composer-panel themes keep the focus in the prompt (Seppo, 2026-12-25), so their tips
	// teach the scroll keys instead of the old focus walk; noctium keeps its captured text.
	if(ActiveTheme().composer_panel) {
		PopupSpec s;
		s.id = "thread-view";
		s.message = "This is the thread view:\n"
		            "\n"
		            "Tips:\n"
		            "- Two panes: History (top) and Input (bottom); the prompt starts focused\n"
		            "\n"
		            "- Moving around:\n"
		            "-   Alt-H focuses the conversation, ESC brings the focus back\n"
		            "-   PgUp / PgDn scroll the history, Ctrl+End follows the newest message\n"
		            "-\n"
		            "- Typing:\n"
		            "-   Enter sends your prompt, Ctrl-J or Ctrl-Enter adds a line\n"
		            "-   'w' links a git repository (optional), 'n' renames the thread\n"
		            "-   f4 returns to the front page";
		s.rows << "OK" << "Don't show again";
		return s;
	}
	PopupSpec s;
	s.id = "thread-view";
	s.message = "This is the thread view:\n"
	            "\n"
	            "Tips:\n"
	            "- There are two panes: History (top) and Input (bottom)\n"
	            "\n"
	            "- When either is focused:\n"
	            "-   Press Ctrl-D to send your prompt\n"
	            "-\n"
	            "- When History is focused:\n"
	            "-   Press 'ESC' to go back to the main menu\n"
	            "-   Press 'i' to switch focus to Input\n"
	            "-   Press 'w' to link/manage a git repository with this thread (optional)\n"
	            "-   Press 'n' to rename the thread\n"
	            "\n"
	            "- When Input is focused:\n"
	            "-   Type the prompt you want to send\n"
	            "-   Press 'ESC' to switch focus back to History";
	s.rows << "OK" << "Don't show again";
	return s;
}

PopupSpec ThreadStartedSpec()
{
	// As captured (145706.421).
	PopupSpec s;
	s.id = "thread-started";
	s.message = "Thread started.\n"
	            "\n"
	            "You can return to the main menu at any time while this thread is working.\n"
	            "\n"
	            "- Press 'ESC' from the history pane to leave the thread view\n"
	            "- The thread will keep running in the background\n"
	            "- You can open the thread again later without losing your place";
	s.rows << "OK" << "Don't show again";
	return s;
}

PopupSpec RunningCommandsSpec()
{
	// Noctium's text (145803.858) names its sandbox; SweAgent has none, so the
	// lines say where commands really run.
	PopupSpec s;
	s.id = "running-commands";
	s.message = "Running commands:\n"
	            "\n"
	            "When the agent runs commands, they execute directly on this computer.\n"
	            "\n"
	            "- Commands run as your user, without a sandbox\n"
	            "- The working directory is the thread's linked workspace, if any ('w')\n"
	            "- Network access is not restricted";
	s.rows << "OK" << "Don't show again";
	s.min_width = 79; // the captured box, so that only the reworded lines differ
	return s;
}

PopupSpec WorkspaceIntroSpec()
{
	// Noctium (150241.036) clones the repository into a sandbox; SweAgent links
	// the repository folder itself.
	PopupSpec s;
	s.id = "workspace-intro";
	s.message = "Workspace intro:\n"
	            "\n"
	            "A workspace links this thread to one of your git repositories.\n"
	            "\n"
	            "- SweAgent works in the repository itself: no clone, no sandbox\n"
	            "- Commands and file edits change your repo's working tree directly\n"
	            "- Review, commit or undo the changes with git when ready";
	s.rows << "OK" << "Don't show again";
	s.min_width = 83; // the captured box
	return s;
}

PopupSpec WorkspaceChooserSpec(const String& repo, const String& cwd)
{
	PopupSpec s;
	s.id = "workspace-chooser";
	if(repo.IsEmpty()) {
		s.message = "No git repository was detected in your current working directory:\n" + cwd + "\n"
		            "\n"
		            "Link this thread's workspace to another repository?";
		s.rows << "Yes, choose one" << "No, I will configure the workspace later if needed";
	}
	else {
		// As captured (150329.890).
		s.message = "A git repository was detected in your current working directory:\n" + repo + "\n"
		            "\n"
		            "Link this thread's workspace to this repository?";
		s.rows << "Yes, use it" << "No, choose another" << "No, I will configure the workspace later if needed";
	}
	return s;
}

PopupSpec WorkspacePathSpec()
{
	PopupSpec s;
	s.id = "workspace-path";
	s.message = "Enter the path of a git repository (ESC to cancel):";
	s.input = true;
	s.masked = false;
	s.spare_rows = 1;
	s.min_width = 60;
	return s;
}

PopupSpec WorkspaceLinkedSpec(const String& linked)
{
	PopupSpec s;
	s.id = "workspace-linked";
	s.message = "This thread's workspace is linked to:\n" + linked;
	s.rows << "OK" << "Unlink";
	return s;
}

PopupSpec RenameThreadSpec(const String& current)
{
	// The same box as 'n' in the thread list, with the current name to edit.
	PopupSpec s = NewThreadSpec();
	s.id = "rename-thread";
	s.initial = current;
	return s;
}

PopupSpec TagThreadSpec(const String& name, const String& current)
{
	// The project tag of a thread: an input box pre-filled with its tag; an empty one clears it.
	PopupSpec s = MoveFolderSpec();
	s.id = "tag-thread";
	s.message = "Project tag for \"" + name + "\" (empty clears it, ESC cancels):";
	s.initial = current;
	return s;
}

PopupSpec TtyAttachSpec(const String& name, const String& current)
{
	// The serial console of a thread (Seppo, 2026-12-30): an input box pre-filled with its
	// endpoint; an empty one detaches, as the project tag's does.
	PopupSpec s = MoveFolderSpec();
	s.id = "tty-attach";
	s.message = "Serial tty for \"" + name + "\" -- unix socket or device path (empty clears it, ESC cancels):";
	s.initial = current;
	return s;
}

PopupSpec TtyReminderSpec(const String& endpoint)
{
	// Seppo's rule for the feature: after attaching, remind the exact command that reaches the
	// same tty by hand from another terminal -- socat for sockets, screen/picocom for devices.
	String howto;
#ifdef PLATFORM_POSIX
	struct stat st;
	if(::stat(~endpoint, &st) == 0 && S_ISSOCK(st.st_mode))
		howto = Format("    socat UNIX-CONNECT:%s STDIO", ~endpoint);
	else
		howto = Format("    screen %s 115200   (or picocom / minicom)", ~endpoint);
#else
	howto = "    socat UNIX-CONNECT:" + endpoint + " STDIO";
#endif
	PopupSpec s;
	s.id = "tty-reminder";
	s.message = "The agent can now read and write this tty (its \"tty\" tool).\n"
	            "To use the same tty yourself from another terminal:\n\n" + howto + "\n\n"
	            "Disconnect it any time with ctrl+p -> TTY attach (clear the path).";
	s.rows << "OK";
	return s;
}

PopupSpec ThreadErrorSpec(const String& text)
{
	// Long messages wrap at 96 cells, as noctium's error box (150345.841).
	PopupSpec s;
	s.id = "error";
	String out;
	for(const String& paragraph : Split(text, '\n', false)) {
		WString line, rest = ToUnicode(paragraph, CHARSET_UTF8);
		while(rest.GetCount() > 96) {
			int cut = 96;
			while(cut > 0 && rest[cut] != ' ')
				cut--;
			if(cut == 0)
				cut = 96;
			out << FromUnicode(rest.Left(cut), CHARSET_UTF8) << "\n";
			rest = TrimLeft(rest.Mid(cut));
		}
		out << FromUnicode(rest, CHARSET_UTF8) << "\n";
	}
	out.Trim(max(0, out.GetCount() - 1));
	s.message = out;
	s.rows << "OK";
	return s;
}

static bool ViewExpect(bool condition, const char *what)
{
	if(!condition)
		Cerr() << "FAIL: " << what << "\n";
	return condition;
}

bool RunThreadViewTests()
{
	// The bar texts and popup boxes pin noctium's wording and geometry; themes with their own
	// ask_hint (kilo) replace the idle text, checked separately below.
	SelectTheme("noctium");
	bool ok = true;
	ok &= ViewExpect(ThreadTitle("testi", String()) == "Thread: testi | workspace: (not configured)",
	             "title without a workspace matches the capture");
	ok &= ViewExpect(ThreadTitle("testi", "/home/u/repo") == "Thread: testi | workspace: /home/u/repo",
	             "title shows the linked folder");
	ok &= ViewExpect(FormatTokenCount(12) == "12" && FormatTokenCount(999) == "999" &&
	             FormatTokenCount(2234) == "2.23K" && FormatTokenCount(4600) == "4.60K" &&
	             FormatTokenCount(7080) == "7.08K" && FormatTokenCount(1250000) == "1.25M",
	             "token counts use noctium's K form");
	ok &= ViewExpect(TokenCounterText(2234, 12) == "[tokens:{in:2.23K out:12}]" && TokenCounterText(0, 0).IsEmpty(),
	             "token counter text matches the capture");
	ok &= ViewExpect(JoinSegments(ThreadViewFooterSegments(false, String())) ==
	             "Nav:↑/↓/→/←/PgUp/PgDn/Home/End Send:Ctrl-d FocusHistory:ESC",
	             "input focus footer matches the capture");
	ok &= ViewExpect(JoinSegments(ThreadViewFooterSegments(true, "[tokens:{in:7.08K out:94}]")) ==
	             "Nav:↑/↓/→/←/PgUp/PgDn/Home/End Send:Ctrl-d FocusInput:i Workspace:w Rename:n Back:ESC [tokens:{in:7.08K out:94}]",
	             "history focus footer matches the capture");
	Conversation c;
	int u = c.Add(-1, "user", "hello").id;
	int a = c.Add(u, "assistant", "hi").id;
	c.Get(a).usage.prompt_tokens = 2234;
	c.Get(a).usage.completion_tokens = 12;
	int u2 = c.Add(a, "user", "run ls").id;
	int a2 = c.Add(u2, "assistant", "").id;
	c.Get(a2).usage.prompt_tokens = 2366;
	c.Get(a2).usage.completion_tokens = 70;
	ToolCall& call = c.Get(a2).tool_calls.Add();
	call.id = "t1"; call.name = "shell"; call.arguments = "{}";
	c.AddToolResult(a2, "t1", "listing");
	int64 in, out;
	ConversationTokens(c, in, out);
	ok &= ViewExpect(in == 4600 && out == 82 && TokenCounterText(in, out) == "[tokens:{in:4.60K out:82}]",
	             "the counter sums the usage of the branch");
	TurnProgress p = ConversationProgress(c, true);
	ok &= ViewExpect(p.requests == 2 && p.tools == 1 && p.tool_calls == 1 && p.answering,
	             "turn progress counts requests and tools since the last user message");
	ConversationTokens(c, in, out, true);
	ok &= ViewExpect(in == 2234 && out == 12, "a running turn's usage counts when the turn ends");
	{
		// /compact: the summary (21.4K in, 2.0K out) starts the context; it counts as input.
		Conversation k;
		int ku = k.Add(-1, "user", "hello").id;
		int ka = k.Add(ku, "assistant", "hi").id;
		k.Get(ka).usage.prompt_tokens = 21400;
		k.Get(ka).usage.completion_tokens = 120;
		int ks = k.Add(ka, "assistant", "## Summary").id;
		k.Get(ks).usage.prompt_tokens = 21500;
		k.Get(ks).usage.completion_tokens = 2000;
		k.Get(ks).finish = "compaction";
		int64 kin, kout;
		ConversationTokens(k, kin, kout);
		bool before = kin == 42900 && kout == 2120;
		k.context_start = ks;
		ConversationTokens(k, kin, kout);
		bool after = kin == 2000 && kout == 0 && TokenCounterText(kin, kout) == "[tokens:{in:2.00K out:0}]";
		int kv = k.Add(ks, "user", "next").id;
		int kw = k.Add(kv, "assistant", "ok").id;
		k.Get(kw).usage.prompt_tokens = 2100;
		k.Get(kw).usage.completion_tokens = 30;
		ConversationTokens(k, kin, kout);
		ok &= ViewExpect(before && after && kin == 4100 && kout == 30,
		                 "after a compaction the counter starts from the summary");
	}
	{
		Conversation w;
		int wu = w.Add(-1, "user", "run ls").id;
		int wa = w.Add(wu, "assistant", "").id;
		ToolCall& wc = w.Get(wa).tool_calls.Add();
		wc.id = "t1"; wc.name = "shell"; wc.arguments = "{}";
		ok &= ViewExpect(ConversationProgress(w, true).requests == 1,
		                 "no request in progress while a tool call waits for approval or runs");
	}
	ok &= ViewExpect(InputBarText(false, false, 0) == "What can I help with?" &&
	             InputBarText(true, false, 0) == "Thinking(0s)..." && InputBarText(true, true, 2) == "Processing(2s)..." &&
	             InputBarRight(true, 2, ConversationProgress(c, false)) == "[time:2s req:1 tools:1]" &&
	             InputBarRight(true, 2, ConversationProgress(c, false), 20) == "[time:2s req:1/20 tools:1]" &&
	             InputBarRight(false, 2, p).IsEmpty() && InputBarRight(false, 2, p, 20).IsEmpty(),
	             "input bar texts follow the captures; T11: a step budget renders req as N/max");
	{
		SelectTheme("kilo"); // kilo's composer invites inside the edit, keeping the bar clear
		bool hint = InputBarText(false, false, 0).IsEmpty() &&
		            ComposerIdleHint() == "Ask anything... \"Fix a TODO in the codebase\"";
		ok &= ViewExpect(JoinSegments(ThreadViewFooterSegments(false, String())).IsEmpty() &&
		                 JoinSegments(ThreadViewFooterSegments(true, "[tokens:{in:7.08K out:94}]")) ==
		                 " [tokens:{in:7.08K out:94}]",
		                 "kilo's bottom line carries no nav-key hints, only the counters");
		SelectTheme("noctium");
		ok &= ViewExpect(hint && ComposerIdleHint() == "What can I help with?",
		                 "the theme's ask_hint is the composer's idle hint; kilo's bar stays empty");
	}
	{
		// The ghost-hint suggestion (Seppo 2026-12-30): the newest quoted reply directive in
		// the answer tail becomes the invite an answered thread shows; anything else stays empty.
		bool s1 = SuggestedReplyFromText("Everything is committed. Please reply \"LGTM\" so I can push.") == "LGTM";
		bool s2 = SuggestedReplyFromText("When you are ready, type `continue` to resume the mission.") == "continue";
		bool s3 = SuggestedReplyFromText("First say \"A\" now; later, reply 'B' when done.") == "B"; // newest wins
		bool s4 = SuggestedReplyFromText("I fixed the scanner; nothing needed from you.") == "";
		bool s5 = SuggestedReplyFromText("Answer with:\n- yes\n- no") == ""; // lists are not directives
		ok &= ViewExpect(s1 && s2 && s3 && s4 && s5,
		                 "the reply suggestion pulls the newest quoted directive out of the answer tail");
	}
	c.Get(a2).reasoning = "\n  First step: list files.\nSecond line";
	p = ConversationProgress(c, true);
	ok &= ViewExpect(InputBarWithReasoning("Processing(2s)...", p.reasoning) == "Processing(2s)... First step: list files." &&
	             InputBarWithReasoning("Thinking(0s)...", String()) == "Thinking(0s)..." &&
	             InputBarWithReasoning("x", String('r', 100), 10) == "x rrrrrrr...",
	             "show-reasoning appends the first reasoning line of the turn, clipped");
	{
		// SI-TEST C6: the busy note shows while the turn runs, for BusyNote::MS, then the bar again.
		BusyNote note;
		String bar = InputBarText(true, false, 420);
		bool none = note.Bar(bar, 1000, true) == bar;
		note.Set(BUSY_SEND_TEXT, 1000);
		bool shown = note.Bar(bar, 1000, true) == BUSY_SEND_TEXT && note.Bar(bar, 1000 + BusyNote::MS - 1, true) == BUSY_SEND_TEXT;
		bool expired = note.Bar(bar, 1000 + BusyNote::MS, true) == bar;
		bool idle = note.Bar("What can I help with?", 1001, false) == "What can I help with?";
		bool fake_key = note.Bar(bar, 1000 + 60 * 1000, true) == bar; // the next key on the fake replay clock
		note.Clear();
		ok &= ViewExpect(none && shown && expired && idle && fake_key && note.Bar(bar, 1000, true) == bar &&
		                 String(BUSY_SEND_TEXT).GetCount() + InputBarRight(true, 420, p).GetCount() + 3 < 104 &&
		                 String(BUSY_SEND_TEXT).GetCount() + InputBarRight(true, 420, p, 100).GetCount() + 3 < 104,
		                 "a refused send shows the busy note in the input bar while the turn runs, for 5 s; "
		                 "the capped req:N/max still fits the 104-column bar");
	}
	Size pane(104, 54);
	auto at = [&](const PopupSpec& s) { Size b = PopupBoxCells(s); return Rect(Point((pane.cx - b.cx) / 2, (pane.cy - b.cy) / 2), b); };
	ok &= ViewExpect(at(ThreadViewTipsSpec()) == RectC(14, 16, 75, 22), "thread view tips box is 75x22 at (14,16)");
	ok &= ViewExpect(at(ThreadStartedSpec()) == RectC(14, 21, 75, 12), "thread started box is 75x12 at (14,21)");
	ok &= ViewExpect(at(RunningCommandsSpec()) == RectC(11, 21, 81, 12), "running commands box is 81x12 at (11,21)");
	ok &= ViewExpect(at(WorkspaceIntroSpec()) == RectC(9, 21, 85, 12), "workspace intro box is 85x12 at (9,21)");
	ok &= ViewExpect(at(WorkspaceChooserSpec("/home/sblo/Ohjelmat/octium", "/x")) == RectC(19, 22, 66, 10),
	             "workspace chooser box is 66x10 at (19,22)");
	ok &= ViewExpect(RenameThreadSpec("testi").initial == "testi" && PopupBoxCells(RenameThreadSpec("t")) == PopupBoxCells(NewThreadSpec()),
	             "rename uses the name box of the thread list");
	String root = AppendFileName(GetTempPath(), "sweagent_tui_git_" + SessionStore::GenerateId());
	String sub = AppendFileName(AppendFileName(root, "a"), "b");
	RealizeDirectory(sub);
	bool none = FindGitRoot(sub).IsEmpty() || FindGitRoot(sub) != root; // a parent may be a repository
	RealizeDirectory(AppendFileName(root, ".git"));
	ok &= ViewExpect(none && FindGitRoot(sub) == root && FindGitRoot(root) == root, "FindGitRoot walks up to .git");
	DeleteFolderDeep(root);
	PopupSpec err = ThreadErrorSpec(String('x', 10) + " " + String('y', 100));
	ok &= ViewExpect(Split(err.message, '\n', false).GetCount() == 3, "long error text wraps at 96 cells");
	if(ok)
		Cout() << "THREAD_VIEW_TEST_PASS\n";
	return ok;
}

}
