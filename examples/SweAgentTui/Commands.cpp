#include "Commands.h"
#include "Recall.h"

namespace Upp {

// The table order is the slash popup's order; the palette lists by SECTIONS, then table order.
static const CommandDef COMMANDS[] = {
	// Exact kilo bindings (Seppo, 2026-12-25): Enter submits in the composer-panel themes;
	// noctium keeps Ctrl-D; F5 sends in both. The newlines Enter no longer types come as
	// Ctrl-J / Ctrl-Enter -- those are composer keys, not commands (main.cpp inserts them).
	{ CMD_SEND, "Send", "Thread", "Send the message",
	  { { K_ENTER, "enter", CW_THREAD, 1 }, { K_F5, "f5", CW_THREAD }, { K_CTRL_D, "ctrl+d", CW_THREAD, 2 } },
	  nullptr, false, 0, true },
	{ CMD_STOP, "Interrupt", "Thread", "Stop the running request",
	  { { K_F6, "f6", CW_THREAD }, {} }, nullptr, false, 0, true },
	{ CMD_COMPACT, "Compact the conversation", "Thread", "Summarize the conversation; the summary starts a new context",
	  { {}, {} }, "/compact", false, 0, true },
	{ CMD_COPY, "Copy the last answer", "Thread", "Copy the last answer to the clipboard",
	  { {}, {} }, "/copy", false, 0, true },
	{ CMD_CONFIG, "Configuration", "App", "Vendor, model, preferences and security",
	  { { 'c', "c", CW_HISTORY | CW_OTHER }, {} }, "/config", false, 0, true },
	{ CMD_FRONT, "Front page", "Thread", "A new conversation (the front page)",
	  { { K_F4, "f4", CW_THREAD }, {} }, "/new", false, 0, true },
	{ CMD_PALETTE, "Commands", "App", "Commands and keys",
	  { { K_CTRL_P, "ctrl+p", CW_ANY }, {} }, "/help", false, CN_PICKERS, false },
	{ CMD_RENAME, "Rename the thread", "Thread", "Rename this thread",
	  { { 'n', "n", CW_HISTORY }, {} }, "/rename", true, 0, true },
	{ CMD_WORKSPACE, "Workspace", "Thread", "Link this thread to a git repository",
	  { { 'w', "w", CW_HISTORY }, {} }, "/workspace", false, 0, true },
	{ CMD_TAG, "Tag the project", "Thread", "Set or clear the thread's project tag; \"#name\" in the session picker filters by it",
	  { {}, {} }, "/tag", true, 0, true },
	{ CMD_YOLO, "Toggle YOLO mode", "Agent", "Run tools without asking for permission (the mode line turns red)",
	  { {}, {} }, "/yolo", false, 0, true },
	{ CMD_SHELL_APPROVALS, "Shell approvals", "Agent", "Ask before shell/file commands run -- saved as the default for new threads (on = confirm mode)",
	  { {}, {} }, "/approvals", false, 0, true },
	// Seppo, 2026-12-30: bridge a serial console into the thread as its "tty" tool -- a unix
	// socket ("/home/sblo/freebsd-serial.sock") or a char device; empty detaches. The enable
	// popup reminds the socat/screen command for using it by hand from another terminal.
	{ CMD_TTY_ATTACH, "TTY attach", "Agent", "Bridge a serial console (unix socket or /dev/tty* device) into this thread as its tty tool; empty clears it",
	  { {}, {} }, "/tty", true, 0, true },
	{ CMD_MODE, "Cycle the agent mode", "Agent", "Code, Ask, Debug, Orchestrator, Plan",
	  { { K_TAB, "tab", CW_THREAD }, {} }, nullptr, false, CN_COMPOSER, true },
	{ CMD_SHELL, "Shell mode", "Agent", "Run a command in the workspace (empty input)",
	  { { '!', "!", CW_INPUT }, {} }, nullptr, false, CN_COMPOSER, true },
	// Native Plans integration (Seppo, SuperIntelligence task 5): the memory records and the
	// project's tasks live in the Plans repositories, not in the workspace.
	{ CMD_MEMORY, "Browse memory", "Agent", "Personal and project memory records: search, view, guarded edit, erase",
	  { {}, {} }, "/memory", false, CN_PICKERS, true },
	{ CMD_TASKS, "Open tasks", "Agent", "The focused project's tasks from the Plans store",
	  { {}, {} }, "/tasks", false, CN_PICKERS, true },
	// The runtime-tree file browser (Seppo batch 2026-12-28, survey U1/E6/U12): browse folders
	// from the thread's workspace out to any absolute path, view a file, ctrl+y copies it. It
	// ends the shell escapes that reading shared docs and plans used to force. --dry / --dry-run
	// (Seppo, 2026-12-28 night) prints the listing or dumps the file into the thread instead of
	// opening popups -- the channel scripted sessions use where picker keys do not land.
	{ CMD_BROWSE, "Browse files", "Agent", "Browse folders on disk (--dry prints a listing, no popups); enter opens, ctrl+y copies",
	  { {}, {} }, "/browse", false, CN_PICKERS, true },
	// History is focusable in every theme (Seppo, 2026-12-25); the keys differ. Noctium walks
	// with 'i'/shift+tab/esc-in-input; kilo reaches it with alt+h and ESC brings the focus back
	// to the prompt -- the way out matters more than the way in.
	{ CMD_FOCUS_INPUT, "Focus the input", "View", "Input pane",
	  { { 'i', "i", CW_HISTORY, 2 }, { K_SHIFT_TAB, "shift+tab", CW_THREAD, 2 }, { K_ESCAPE, "esc", CW_HISTORY, 1 } },
	  nullptr, false, 0, true },
	{ CMD_FOCUS_HISTORY, "Focus the history", "View", "History pane",
	  { { K_ESCAPE, "esc", CW_INPUT, 2 }, { K_ALT_H, "alt+h", CW_THREAD, 1 }, {} }, nullptr, false, 0, true },
	// U11 (all three survey agents): "Click to expand" read as mouse-only because the one
	// keyboard path ('e') needed History focus nobody had. ctrl+e toggles the same block from
	// anywhere in the thread -- the prompt included -- without touching kilo's visible copy.
	{ CMD_BLOCK, "Open or close a block", "View", "The block at the History cursor",
	  { { 'e', "e", CW_HISTORY }, { K_CTRL_E, "ctrl+e", CW_THREAD }, {} }, nullptr, false, CN_BLOCKS, true },
	// The prompt keeps the focus in the composer-panel themes, so the history scrolls under it:
	// pgup/pgdn step a page while the Input is focused, ctrl+end follows the newest message.
	{ CMD_PAGE_UP, "Page up", "View", "Scroll the history up",
	  { { K_F7, "f7", CW_THREAD }, { K_PAGEUP, "pgup", CW_INPUT } }, nullptr, false, 0, true },
	{ CMD_PAGE_DOWN, "Page down", "View", "Scroll the history down",
	  { { K_PAGEDOWN, "pgdn", CW_INPUT }, {} }, nullptr, false, 0, true },
	{ CMD_END, "Jump to the end", "View", "Follow the newest message",
	  { { K_F8, "f8", CW_THREAD }, { K_CTRL_END, "ctrl+end", CW_INPUT } }, nullptr, false, 0, true },
	{ CMD_HISTORY_PREV, "Previous prompt", "Prompt", "An earlier prompt of this thread (from an empty input)",
	  { { K_UP, "up", CW_INPUT }, {} }, nullptr, false, 0, true },
	{ CMD_HISTORY_NEXT, "Next prompt", "Prompt", "Back towards the newest prompt and the empty input",
	  { { K_DOWN, "down", CW_INPUT }, {} }, nullptr, false, 0, true },
	{ CMD_STASH, "Stash the draft", "Prompt", "Put the input aside and clear it",
	  { { K_CTRL_S, "ctrl+s", CW_INPUT }, {} }, nullptr, false, 0, true },
	{ CMD_STASH_POP, "Restore the last stash", "Prompt", "The newest stashed draft back into the input",
	  { {}, {} }, "/unstash", false, 0, true },
	{ CMD_STASH_LIST, "Stashed drafts", "Prompt", "Restore or delete a stashed draft",
	  { { K_CTRL_O, "ctrl+o", CW_THREAD }, {} }, "/stashes", false, 0, true },
	// The list is gone: opening, naming and walking threads lives in the sessions picker (its
	// own ctrl+d/r/f/a/e/t keys), search filters the picker ("#name" by project tag), and a new
	// conversation is the front page. What remains of the section is the picker itself and the move.
	{ CMD_SESSIONS, "Switch thread", "Threads", "The threads as a picker: open, delete, rename, archive, tag",
	  { { 'l', "l", CW_HISTORY | CW_OTHER }, {} }, nullptr, false, CN_PICKERS, true },
	{ CMD_MOVE, "Move the thread", "Threads", "Move it to another workspace folder",
	  { { 'm', "m", CW_HISTORY | CW_OTHER }, {} }, nullptr, false, 0, true },
	// The menu bar itself (Seppo, 2026-12-25): hidden by default like kilo, toggled here, with
	// /menubar or in the preferences; while it shows, alt+1..6 opens its sections.
	{ CMD_MENUBAR, "Toggle the menu bar", "App", "Show or hide the menu bar under the title",
	  { { K_ALT_M, "alt+m", CW_THREAD }, {} }, "/menubar", false, 0, true },
	{ CMD_QUIT, "Quit", "App", "Leave SweAgentTui",
	  { { K_F10, "f10", CW_ANY }, {} }, "/quit", false, 0, true },
	// Restart onto the (possibly rebuilt) executable at the launcher path (Seppo, 2027-01-01):
	// zone rebuilds used to demand an operator-side kill+relaunch cycle per seat.
	{ CMD_RESTART, "Restart", "App", "Restart this frontend on its launcher path -- picks up a rebuilt executable; sessions stay on the broker",
	  { {}, {} }, "/restart", false, 0, true },
	// Peek notes (Seppo, 2027-01-01): speculative steering threads. A peek drops while a turn
	// runs; agents may answer it through their tools, and at turn end the operator can promote
	// an answered one into a real conversation. ctrl+x p opens the same list as /peeks.
	{ CMD_PEEK_NEW, "New peek note", "Agent", "Drop a peek -- a speculative steering note the running agent may answer; an answered one can become a new thread at turn end",
	  { {}, {} }, "/peek-new", true, 0, true },
	{ CMD_PEEKS, "Peek notes", "Agent", "The peek notes with their status (pending, answered, promoted); Enter reads one",
	  { {}, {} }, "/peeks", false, CN_PICKERS, true },
	// The qwen session import (Seppo 2027-01-02): one-way -- a picked qwen conversation is
	// converted and staged as this user's own thread; nothing ever writes back to ~/.qwen.
	{ CMD_IMPORT_QWEN, "Import a session", "Threads", "Bring a qwen-code session in from ~/.qwen as a thread (one-way)",
	  { {}, {} }, "/import-qwen", false, CN_PICKERS, true },
};

static const char *SECTIONS[] = { "Thread", "Prompt", "Agent", "View", "Threads", "App" };

int CommandCount()
{
	return __countof(COMMANDS);
}

const CommandDef& GetCommand(int id)
{
	ASSERT(id >= 0 && id < CommandCount() && COMMANDS[id].id == id);
	return COMMANDS[id];
}

bool CommandAvailable(const CommandDef& c, const Theme& theme)
{
	return (!(c.needs & CN_PICKERS) || theme.picker_panels) && (!(c.needs & CN_COMPOSER) || theme.composer_panel) &&
	       (!(c.needs & CN_BLOCKS) || theme.collapsible_blocks);
}

// A key belongs to the pressed theme when its panel slot is 0 (any), 1 (composer-panel themes
// only) or 2 (the others only).
static bool KeyInTheme(const CommandKey& k, const Theme& theme)
{
	return !k.panel || (k.panel == 1) == theme.composer_panel;
}

int FindKeyCommand(dword key, int where, const Theme& theme)
{
	if(!key) return -1;
	for(const CommandDef& c : COMMANDS)
		for(const CommandKey& k : c.keys)
			if(k.key == key && (k.where & where) && CommandAvailable(c, theme) && KeyInTheme(k, theme))
				return c.id;
	return -1;
}

int FindSlashCommand(const String& name)
{
	// Special aliases first
	if(name == "/exit") return CMD_QUIT;
	
	for(const CommandDef& c : COMMANDS)
		if(c.slash && name == c.slash) return c.id;
	return -1;
}

String CommandKeyText(const CommandDef& c, int view, const Theme& theme)
{
	String out;
	for(const CommandKey& k : c.keys)
		if(k.key && (k.where & view) && KeyInTheme(k, theme)) {
			if(out.GetCount()) out << ", ";
			out << k.name;
		}
	return out;
}

PickerSpec SlashSpec()
{
	PickerSpec s;
	s.id = "slash";
	s.dropdown = true;
	s.search = false;
	for(const CommandDef& c : COMMANDS)
		if(c.slash) s.items.Add(PickerItem(c.slash, c.description)).value = c.id;
	// Add aliases (not in the command table's slash field)
	s.items.Add(PickerItem("/exit", "Leave SweAgentTui")).value = CMD_QUIT;
	return s;
}

Vector<String> MenuSections()
{
	Vector<String> out;
	for(const char *s : SECTIONS) out.Add(s);
	return out;
}

PickerSpec MenuSectionSpec(const String& section, int view, const Theme& theme)
{
	PickerSpec s;
	s.id = "menu-" + ToLower(section);
	s.title = section;
	for(const CommandDef& c : COMMANDS) {
		if(!c.listed || !CommandAvailable(c, theme) || strcmp(c.section, ~section)) continue;
		String keys = CommandKeyText(c, view, theme);
		bool slash = c.slash && (view & CW_THREAD); // slash names are typed in the composer
		if(keys.IsEmpty() && !slash) continue;      // nothing of it works in this view
		PickerItem& it = s.items.Add(PickerItem(c.title, slash ? String(c.slash) : String()));
		it.shortcut = keys;
		it.keywords = c.description;
		it.value = c.id;
	}
	return s;
}

String CommandRecallKey(int id)
{
	return id >= 0 && id < CommandCount() ? String("command:") + COMMANDS[id].title : String();
}

void NoteCommandUse(int id)
{
	if(id >= 0 && id < CommandCount() && COMMANDS[id].listed) Recall().Touch(CommandRecallKey(id));
}

PickerSpec CommandPaletteSpec(int view, const Theme& theme, bool recent)
{
	PickerSpec s;
	s.id = "commands";
	s.title = "Commands";
	for(const char *section : SECTIONS)
		for(const CommandDef& c : COMMANDS) {
			if(!c.listed || !CommandAvailable(c, theme) || strcmp(c.section, section)) continue;
			String keys = CommandKeyText(c, view, theme);
			bool slash = c.slash && (view & CW_THREAD); // slash names are typed in the composer
			if(keys.IsEmpty() && !slash) continue;      // nothing of it works in this view
			PickerItem& it = s.items.Add(PickerItem(c.title, slash ? String(c.slash) : String(), c.section));
			it.shortcut = keys;
			it.keywords = c.description;
			it.value = c.id;
		}
	if(recent)
		AddRecentSection(s, [](const PickerItem& it) { return CommandRecallKey(it.value); });
	return s;
}

// ---- --test-commands ----

static bool CommandExpect(bool condition, const String& message)
{
	if(!condition)
		Cerr() << "FAIL: " << message << "\n";
	return condition;
}

static String PaletteShape(const PickerSpec& spec, const String& query)
{
	String out;
	for(const PickerRow& r : PickerRows(spec, query)) {
		if(r.IsItem()) {
			const PickerItem& it = spec.items[r.item];
			out << it.label;
			if(it.shortcut.GetCount()) out << " [" << it.shortcut << "]";
		}
		else
			out << (r.heading.GetCount() ? "#" + r.heading : String("-"));
		out << "|";
	}
	return out;
}

bool RunCommandTests()
{
	bool ok = true;
	String old = ActiveThemeName();
	SelectTheme("noctium");
	Theme noctium = ActiveTheme();
	SelectTheme("kilo");
	Theme kilo = ActiveTheme();
	// 1. The table: ids in order, a title, a known section, a key or a slash name; no key twice
	// where it works in any theme.
	bool shape = true;
	for(int i = 0; i < CommandCount(); i++) {
		const CommandDef& c = COMMANDS[i];
		bool section = false;
		for(const char *s : SECTIONS) section |= !strcmp(s, c.section);
		shape &= c.id == i && *c.title && section && (c.keys[0].key || c.slash);
	}
	ok &= CommandExpect(shape && CommandCount() == CMD_COUNT, "every command: its id, a title, a section, a key or a slash name");
	bool unique = true;
	for(const Theme *t : { &noctium, &kilo })
		for(int a = 0; a < CommandCount(); a++)
			for(int b = a; b < CommandCount(); b++)
				for(int ka = 0; ka < 3; ka++)
					for(int kb = 0; kb < 3; kb++) {
						const CommandKey& x = COMMANDS[a].keys[ka];
						const CommandKey& y = COMMANDS[b].keys[kb];
						if((a != b || ka != kb) && x.key && x.key == y.key && (x.where & y.where) &&
						   CommandAvailable(COMMANDS[a], *t) && CommandAvailable(COMMANDS[b], *t)) {
							Cerr() << "key " << x.name << " twice: " << COMMANDS[a].title << ", " << COMMANDS[b].title << "\n";
							unique = false;
						}
					}
	ok &= CommandExpect(unique, "no key is bound twice in one place");
	// 2. The key handling: the keys SessionWindow::HandleKey had hard-coded before the table.
	struct { dword key; int where; const Theme *theme; int id; const char *what; } keys[] = {
		{ 'c', CW_HISTORY, &noctium, CMD_CONFIG, "c in the History pane" }, { 'c', CW_OTHER, &kilo, CMD_CONFIG, "c outside the panes" },
		{ K_F10, CW_OTHER, &noctium, CMD_QUIT, "f10 outside the panes" }, { K_F10, CW_INPUT, &kilo, CMD_QUIT, "f10 in a thread" },
		{ K_ESCAPE, CW_INPUT, &noctium, CMD_FOCUS_HISTORY, "esc in the Input pane" },
		{ 'i', CW_HISTORY, &noctium, CMD_FOCUS_INPUT, "i" }, { 'n', CW_HISTORY, &noctium, CMD_RENAME, "n in the History pane" },
		{ 'w', CW_HISTORY, &noctium, CMD_WORKSPACE, "w" }, { 'e', CW_HISTORY, &kilo, CMD_BLOCK, "e with collapsible blocks" },
		{ K_CTRL_D, CW_INPUT, &noctium, CMD_SEND, "noctium: ctrl+d sends" }, { K_F5, CW_HISTORY, &noctium, CMD_SEND, "f5" },
		// The exact kilo bindings (Seppo, 2026-12-25): Enter submits in the composer-panel
		// themes, where Ctrl-D stopped being send; noctium's Enter stays text.
		{ K_ENTER, CW_INPUT, &kilo, CMD_SEND, "kilo: enter sends" },
		{ K_ENTER, CW_INPUT, &noctium, -1, "noctium: enter types a line" },
		{ K_CTRL_D, CW_INPUT, &kilo, -1, "kilo: ctrl+d is not send anymore" },
		{ K_F6, CW_INPUT, &noctium, CMD_STOP, "f6" }, { K_SHIFT_TAB, CW_HISTORY, &noctium, CMD_FOCUS_INPUT, "shift+tab" },
		{ K_F4, CW_INPUT, &noctium, CMD_FRONT, "f4: the front page" }, { K_F7, CW_INPUT, &noctium, CMD_PAGE_UP, "f7 in a thread" },
		{ K_F8, CW_HISTORY, &noctium, CMD_END, "f8 in a thread" }, { K_TAB, CW_HISTORY, &kilo, CMD_MODE, "kilo: tab cycles the mode" },
		{ '!', CW_INPUT, &kilo, CMD_SHELL, "kilo: ! shell mode" }, { K_CTRL_P, CW_OTHER, &kilo, CMD_PALETTE, "kilo: ctrl+p" },
		{ K_CTRL_P, CW_INPUT, &kilo, CMD_PALETTE, "kilo: ctrl+p in a thread" },
		// Not commands there: typed text, keys that stay put now that the list is gone, or the
		// keys of other themes. The sessions picker and the move work only where they belong.
		{ 'n', CW_INPUT, &kilo, -1, "n in the Input pane is text" }, { 'i', CW_INPUT, &noctium, -1, "i in the Input pane" },
		{ K_ENTER, CW_INPUT, &noctium, -1, "enter in the Input pane" }, { K_TAB, CW_INPUT, &noctium, -1, "noctium: tab is text" },
		{ '!', CW_INPUT, &noctium, -1, "noctium: ! is text" }, { 'e', CW_HISTORY, &noctium, -1, "noctium: no blocks" },
		{ K_CTRL_P, CW_OTHER, &noctium, -1, "noctium: no palette" },
		{ K_ESCAPE, CW_HISTORY, &noctium, -1, "esc stays with the History focused" },
		{ K_ESCAPE, CW_OTHER, &noctium, -1, "esc stays in a conversation" },
		{ K_F6, CW_OTHER, &noctium, CMD_STOP, "f6 maps in a thread (Send/Stop gate it at run time)" },
		{ 'w', CW_OTHER, &noctium, -1, "w needs the History pane" },
		{ 'r', CW_OTHER, &kilo, -1, "r belongs to nobody now" },
		{ 'm', CW_HISTORY, &kilo, CMD_MOVE, "m in the History pane" }, { 'm', CW_INPUT, &kilo, -1, "m in the Input pane is text" },
		{ 'l', CW_HISTORY, &kilo, CMD_SESSIONS, "kilo: l in the History pane" },
		// The history scrolls under the prompt (pgup/pgdn, ctrl+end); focus itself walks with
		// alt+h into the conversation and ESC back to the prompt (Seppo, 2026-12-25). Noctium
		// keeps its own keys -- i, shift+tab and esc-in-input -- and knows no alt chord.
		{ K_PAGEUP, CW_INPUT, &kilo, CMD_PAGE_UP, "kilo: pgup scrolls the history from the prompt" },
		{ K_PAGEDOWN, CW_INPUT, &kilo, CMD_PAGE_DOWN, "kilo: pgdn scrolls back down from the prompt" },
		{ K_CTRL_END, CW_INPUT, &kilo, CMD_END, "kilo: ctrl+end follows the newest message" },
		{ K_ESCAPE, CW_HISTORY, &kilo, CMD_FOCUS_INPUT, "kilo: esc returns from the history to the prompt" },
		{ K_ALT_H, CW_OTHER, &kilo, CMD_FOCUS_HISTORY, "kilo: alt+h focuses the conversation" },
		{ K_ALT_H, CW_INPUT, &kilo, CMD_FOCUS_HISTORY, "kilo: alt+h works from the prompt too" },
		{ K_CTRL_E, CW_INPUT, &kilo, CMD_BLOCK, "kilo: ctrl+e toggles the block from the prompt (U11)" },
		{ K_CTRL_E, CW_OTHER, &kilo, CMD_BLOCK, "kilo: ctrl+e toggles with neither pane focused" },
		{ K_ALT_H, CW_OTHER, &noctium, -1, "noctium: alt+h belongs to nobody" },
		{ K_CTRL_E, CW_INPUT, &noctium, -1, "noctium: no collapsible blocks, so no toggle key" },
		{ 'e', CW_INPUT, &kilo, -1, "kilo: plain e typed at the prompt stays text" },
		{ K_ESCAPE, CW_INPUT, &kilo, -1, "kilo: esc in the Input pane stays put" },
		{ K_SHIFT_TAB, CW_HISTORY, &kilo, -1, "kilo: shift+tab is noctium's" },
		{ 'i', CW_HISTORY, &kilo, -1, "kilo: i is noctium's focus key" },
		{ 'l', CW_OTHER, &noctium, -1, "noctium: no l" }, { 'd', CW_HISTORY, &noctium, -1, "d in the History pane" },
	};
	for(auto& k : keys) {
		int id = FindKeyCommand(k.key, k.where, *k.theme);
		ok &= CommandExpect(id == k.id, Format("%s: %s", k.what, id >= 0 ? COMMANDS[id].title : "none"));
	}
	// 3. The slash popup: the commands with a slash name, in the order it always had.
	PickerSpec slash = SlashSpec();
	String names;
	for(const PickerItem& it : slash.items) names << it.label << " ";
	ok &= CommandExpect(names == "/compact /copy /config /new /help /rename /workspace /tag /yolo /approvals /tty /memory /tasks /browse /unstash /stashes /menubar /quit /restart /peek-new /peeks /import-qwen /exit ",
	                    "slash popup: " + names);
	ok &= CommandExpect(FindSlashCommand("/help") == CMD_PALETTE && FindSlashCommand("/new") == CMD_FRONT &&
	                    FindSlashCommand("/tag") == CMD_TAG &&
	                    FindSlashCommand("/memory") == CMD_MEMORY && FindSlashCommand("/tasks") == CMD_TASKS &&
	                    FindSlashCommand("/browse") == CMD_BROWSE &&
	                    FindSlashCommand("/quit") == CMD_QUIT && FindSlashCommand("/exit") == CMD_QUIT &&
	                    FindSlashCommand("/nope") < 0 && GetCommand(FindSlashCommand("/rename")).args &&
	                    GetCommand(FindSlashCommand("/tag")).args,
	                    "/help opens the palette, /new opens the front page, /quit and /exit quit, /rename and /tag take an argument");
	// 4. The palette: the commands of the view in sections, their keys, no palette entry itself.
	// There is one view now -- the thread view (the front page reports its panes too) -- and the
	// Threads section holds the sessions picker and the move alone.
	PickerSpec thread = CommandPaletteSpec(CW_THREAD, kilo);
	String want_thread =
		"#Thread|Send [enter, f5]|Interrupt [f6]|Compact the conversation|Copy the last answer|"
		"Front page [f4]|Rename the thread [n]|Workspace [w]|Tag the project|-|"
		"#Prompt|Previous prompt [up]|Next prompt [down]|Stash the draft [ctrl+s]|Restore the last stash|"
		"Stashed drafts [ctrl+o]|-|"
		"#Agent|Toggle YOLO mode|Shell approvals|TTY attach|Cycle the agent mode [tab]|Shell mode [!]|Browse memory|Open tasks|Browse files|New peek note|Peek notes|-|"
		"#View|Focus the input [esc]|Focus the history [alt+h]|Open or close a block [e, ctrl+e]|Page up [f7, pgup]|"
		"Page down [pgdn]|Jump to the end [f8, ctrl+end]|-|"
		"#Threads|Switch thread [l]|Move the thread [m]|Import a session|-|"
		"#App|Configuration [c]|Toggle the menu bar [alt+m]|Quit [f10]|Restart|";
	ok &= CommandExpect(PaletteShape(thread, String()) == want_thread, "thread palette: " + PaletteShape(thread, String()));
	ok &= CommandExpect(thread.items[2].detail == "/compact" && thread.items[0].detail.IsEmpty() &&
	                    thread.items[11].detail == "/unstash",
	                    "the slash name is the detail of a slash command");
	// The sections differ per theme: noctium has no mode, shell, block, sessions-picker or
	// memory/tasks/browse picker commands (kilo's seven); both themes list the focus commands,
	// with their own keys.
	// Peeks split like the pickers: the note list needs picker panels (kilo only), dropping one
	// is a plain popup anywhere -- so noctium gains exactly one of the two new entries. The
	// qwen import picker likewise stays kilo-only.
	ok &= CommandExpect(CommandPaletteSpec(CW_THREAD, noctium).items.GetCount() == thread.items.GetCount() - 9,
	                    "noctium: no mode, shell, block, sessions picker, memory/tasks, browse, peek-list or qwen-import commands");
	// 5. Fuzzy filtering keeps the sections; a name match ranks first; the description counts too.
	// ("mode" reaches "Browse memory" through the subsequence rule -- m..o..d..e in its text.)
	ok &= CommandExpect(PaletteShape(thread, "mode").StartsWith("#Agent|Toggle YOLO mode|Shell approvals|Cycle the agent mode [tab]|Shell mode [!]|Browse memory"),
	                    "\"mode\": " + PaletteShape(thread, "mode"));
	ok &= CommandExpect(PickerMatches(thread, "rnm").GetCount() > 1 && thread.items[PickerMatches(thread, "rnm")[0]].value == CMD_RENAME,
	                    "\"rnm\" (letters in order, not adjacent): Rename first");
	ok &= CommandExpect(PaletteShape(thread, "clipboard") == "#Thread|Copy the last answer|",
	                    "\"clipboard\" (a description): " + PaletteShape(thread, "clipboard"));
	ok &= CommandExpect(PaletteShape(thread, "zzz").IsEmpty(), "no match: no rows");
	// 6. What the panel shows at 104x54: title and esc, the search row, the first section with
	// its keys right-aligned and the first command selected.
	PickerState st;
	st.cursor = 0;
	Vector<String> text = PickerText(thread, st, Size(104, 54));
	String row6 = "    Send" + String(' ', 39) + "enter, f5"; // right-aligned with "esc"
	ok &= CommandExpect(text.GetCount() >= 8 && text[1] == "    Commands" + String(' ', 41) + "esc" &&
	                    text[3] == "    Search" && text[5] == "    Thread" && text[6] == row6,
	                    "palette rows: " + (text.GetCount() >= 8 ? text[1] + "|" + text[3] + "|" + text[5] + "|" + text[6] : String()));
	SelectTheme(old);
	if(ok) Cout() << "COMMANDS_PASS\n";
	return ok;
}

}
