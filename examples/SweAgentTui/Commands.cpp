#include "Commands.h"
#include "Recall.h"

namespace Upp {

// The table order is the slash popup's order; the palette lists by SECTIONS, then table order.
static const CommandDef COMMANDS[] = {
	{ CMD_SEND, "Send", "Thread", "Send the message",
	  { { K_CTRL_D, "ctrl+d", CW_THREAD }, { K_F5, "f5", CW_THREAD } }, nullptr, false, 0, true },
	{ CMD_STOP, "Interrupt", "Thread", "Stop the running request",
	  { { K_F6, "f6", CW_THREAD }, {} }, nullptr, false, 0, true },
	{ CMD_COMPACT, "Compact the conversation", "Thread", "Summarize the conversation; the summary starts a new context",
	  { {}, {} }, "/compact", false, 0, true },
	{ CMD_COPY, "Copy the last answer", "Thread", "Copy the last answer to the clipboard",
	  { {}, {} }, "/copy", false, 0, true },
	{ CMD_CONFIG, "Configuration", "App", "Vendor, model, preferences and security",
	  { { 'c', "c", CW_LIST }, {} }, "/config", false, 0, true },
	{ CMD_BACK, "Back to the thread list", "Thread", "Back to the thread list",
	  { { K_ESCAPE, "esc", CW_HISTORY | CW_OTHER }, { K_F4, "f4", CW_THREAD } }, "/exit", false, 0, true },
	{ CMD_PALETTE, "Commands", "App", "Commands and keys",
	  { { K_CTRL_P, "ctrl+p", CW_ANY }, {} }, "/help", false, CN_PICKERS, false },
	{ CMD_RENAME, "Rename the thread", "Thread", "Rename this thread",
	  { { 'n', "n", CW_HISTORY }, { 'r', "r", CW_LIST } }, "/rename", true, 0, true },
	{ CMD_WORKSPACE, "Workspace", "Thread", "Link this thread to a git repository",
	  { { 'w', "w", CW_HISTORY }, {} }, "/workspace", false, 0, true },
	{ CMD_MODE, "Cycle the agent mode", "Agent", "Code, Ask, Debug, Orchestrator, Plan",
	  { { K_TAB, "tab", CW_THREAD }, {} }, nullptr, false, CN_COMPOSER, true },
	{ CMD_SHELL, "Shell mode", "Agent", "Run a command in the workspace (empty input)",
	  { { '!', "!", CW_INPUT }, {} }, nullptr, false, CN_COMPOSER, true },
	{ CMD_FOCUS_INPUT, "Focus the input", "View", "Input pane",
	  { { 'i', "i", CW_HISTORY }, { K_SHIFT_TAB, "shift+tab", CW_THREAD } }, nullptr, false, 0, true },
	{ CMD_FOCUS_HISTORY, "Focus the history", "View", "History pane",
	  { { K_ESCAPE, "esc", CW_INPUT }, {} }, nullptr, false, 0, true },
	{ CMD_BLOCK, "Open or close a block", "View", "The block at the History cursor",
	  { { 'e', "e", CW_HISTORY }, {} }, nullptr, false, CN_BLOCKS, true },
	{ CMD_PAGE_UP, "Page up", "View", "Scroll the history up",
	  { { K_F7, "f7", CW_THREAD }, {} }, nullptr, false, 0, true },
	{ CMD_END, "Jump to the end", "View", "Follow the newest message",
	  { { K_F8, "f8", CW_THREAD }, {} }, nullptr, false, 0, true },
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
	{ CMD_NEW_THREAD, "New thread", "Threads", "Name a new thread",
	  { { 'n', "n", CW_LIST }, {} }, nullptr, false, 0, true },
	{ CMD_QUICK_THREAD, "New thread, default name", "Threads", "Session N",
	  { { K_F2, "f2", CW_LIST }, {} }, nullptr, false, 0, true },
	{ CMD_OPEN, "Open the thread", "Threads", "The selected thread",
	  { { K_ENTER, "enter", CW_LIST }, { K_F3, "f3", CW_LIST } }, nullptr, false, 0, true },
	{ CMD_SESSIONS, "Switch thread", "Threads", "The thread list as a picker: open, delete, rename",
	  { { 'l', "l", CW_LIST | CW_HISTORY }, {} }, nullptr, false, CN_PICKERS, true },
	{ CMD_SEARCH, "Search threads", "Threads", "Filter the list by name",
	  { { '/', "/", CW_LIST }, {} }, nullptr, false, 0, true },
	{ CMD_ARCHIVE, "Archive", "Threads", "Archive the selected thread",
	  { { 'a', "a", CW_LIST }, {} }, nullptr, false, 0, true },
	{ CMD_UNARCHIVE, "Unarchive", "Threads", "Restore the selected thread",
	  { { 'u', "u", CW_LIST }, {} }, nullptr, false, 0, true },
	{ CMD_DELETE, "Delete", "Threads", "Delete the selected thread and its conversation",
	  { { 'd', "d", CW_LIST }, {} }, nullptr, false, 0, true },
	{ CMD_MOVE, "Move the thread", "Threads", "Move it to another workspace folder",
	  { { 'm', "m", CW_LIST | CW_HISTORY }, {} }, nullptr, false, 0, true },
	{ CMD_PREV, "Previous thread", "Threads", "Move the selection up",
	  { { K_F7, "f7", CW_LIST }, {} }, nullptr, false, 0, true },
	{ CMD_NEXT, "Next thread", "Threads", "Move the selection down",
	  { { K_F8, "f8", CW_LIST }, {} }, nullptr, false, 0, true },
	{ CMD_IMPORT, "Import a session", "Threads", "The session id in SWEAGENT_SESSION",
	  { { K_F9, "f9", CW_LIST }, {} }, nullptr, false, 0, true },
	{ CMD_QUIT, "Quit", "App", "Leave SweAgentTui (esc in a search: clear it)",
	  { { K_ESCAPE, "esc", CW_LIST }, { K_F10, "f10", CW_ANY } }, nullptr, false, 0, true },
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

int FindKeyCommand(dword key, int where, const Theme& theme)
{
	if(!key) return -1;
	for(const CommandDef& c : COMMANDS)
		for(const CommandKey& k : c.keys)
			if(k.key == key && (k.where & where) && CommandAvailable(c, theme))
				return c.id;
	return -1;
}

int FindSlashCommand(const String& name)
{
	for(const CommandDef& c : COMMANDS)
		if(c.slash && name == c.slash) return c.id;
	return -1;
}

String CommandKeyText(const CommandDef& c, int view)
{
	String out;
	for(const CommandKey& k : c.keys)
		if(k.key && (k.where & view)) {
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
			String keys = CommandKeyText(c, view);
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
				for(int ka = 0; ka < 2; ka++)
					for(int kb = 0; kb < 2; kb++) {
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
		{ 'n', CW_LIST, &noctium, CMD_NEW_THREAD, "n: new thread" }, { '/', CW_LIST, &noctium, CMD_SEARCH, "/: search" },
		{ 'a', CW_LIST, &noctium, CMD_ARCHIVE, "a" }, { 'u', CW_LIST, &noctium, CMD_UNARCHIVE, "u" },
		{ 'c', CW_LIST, &noctium, CMD_CONFIG, "c" }, { K_ENTER, CW_LIST, &noctium, CMD_OPEN, "enter" },
		{ K_ESCAPE, CW_LIST, &noctium, CMD_QUIT, "esc in the list" }, { K_F2, CW_LIST, &noctium, CMD_QUICK_THREAD, "f2" },
		{ K_F3, CW_LIST, &noctium, CMD_OPEN, "f3" }, { K_F7, CW_LIST, &noctium, CMD_PREV, "f7 in the list" },
		{ K_F8, CW_LIST, &noctium, CMD_NEXT, "f8 in the list" }, { K_F9, CW_LIST, &noctium, CMD_IMPORT, "f9 in the list" },
		{ K_F10, CW_LIST, &noctium, CMD_QUIT, "f10 in the list" }, { K_F10, CW_INPUT, &kilo, CMD_QUIT, "f10 in a thread" },
		{ K_ESCAPE, CW_INPUT, &noctium, CMD_FOCUS_HISTORY, "esc in the Input pane" },
		{ K_ESCAPE, CW_HISTORY, &noctium, CMD_BACK, "esc in the History pane" },
		{ K_ESCAPE, CW_OTHER, &noctium, CMD_BACK, "esc elsewhere in a thread" },
		{ 'i', CW_HISTORY, &noctium, CMD_FOCUS_INPUT, "i" }, { 'n', CW_HISTORY, &noctium, CMD_RENAME, "n in the History pane" },
		{ 'w', CW_HISTORY, &noctium, CMD_WORKSPACE, "w" }, { 'e', CW_HISTORY, &kilo, CMD_BLOCK, "e with collapsible blocks" },
		{ K_CTRL_D, CW_INPUT, &noctium, CMD_SEND, "ctrl+d" }, { K_F5, CW_HISTORY, &noctium, CMD_SEND, "f5" },
		{ K_F6, CW_INPUT, &noctium, CMD_STOP, "f6" }, { K_SHIFT_TAB, CW_HISTORY, &noctium, CMD_FOCUS_INPUT, "shift+tab" },
		{ K_F4, CW_INPUT, &noctium, CMD_BACK, "f4" }, { K_F7, CW_INPUT, &noctium, CMD_PAGE_UP, "f7 in a thread" },
		{ K_F8, CW_HISTORY, &noctium, CMD_END, "f8 in a thread" }, { K_TAB, CW_HISTORY, &kilo, CMD_MODE, "kilo: tab cycles the mode" },
		{ '!', CW_INPUT, &kilo, CMD_SHELL, "kilo: ! shell mode" }, { K_CTRL_P, CW_LIST, &kilo, CMD_PALETTE, "kilo: ctrl+p in the list" },
		{ K_CTRL_P, CW_INPUT, &kilo, CMD_PALETTE, "kilo: ctrl+p in a thread" },
		{ 'r', CW_LIST, &noctium, CMD_RENAME, "r in the list renames" },
		// Not commands there: typed text, or keys of other places and themes.
		{ 'n', CW_INPUT, &kilo, -1, "n in the Input pane is text" }, { 'i', CW_INPUT, &noctium, -1, "i in the Input pane" },
		{ K_ENTER, CW_INPUT, &noctium, -1, "enter in the Input pane" }, { K_TAB, CW_INPUT, &noctium, -1, "noctium: tab is text" },
		{ '!', CW_INPUT, &noctium, -1, "noctium: ! is text" }, { 'e', CW_HISTORY, &noctium, -1, "noctium: no blocks" },
		{ K_CTRL_P, CW_LIST, &noctium, -1, "noctium: no palette" }, { K_F6, CW_LIST, &noctium, -1, "f6 in the list" },
		{ K_F4, CW_LIST, &noctium, -1, "f4 in the list" }, { 'w', CW_LIST, &noctium, -1, "w in the list" },
		// Task50: delete and move in the list (both themes), move in the History pane, the
		// sessions picker only with picker panels.
		{ 'd', CW_LIST, &noctium, CMD_DELETE, "d: delete" }, { 'm', CW_LIST, &noctium, CMD_MOVE, "m in the list" },
		{ 'm', CW_HISTORY, &kilo, CMD_MOVE, "m in the History pane" }, { 'l', CW_LIST, &kilo, CMD_SESSIONS, "kilo: l" },
		{ 'l', CW_HISTORY, &kilo, CMD_SESSIONS, "kilo: l in the History pane" }, { 'l', CW_LIST, &noctium, -1, "noctium: no l" },
		{ 'd', CW_HISTORY, &noctium, -1, "d in the History pane" }, { 'm', CW_INPUT, &kilo, -1, "m in the Input pane is text" },
	};
	for(auto& k : keys) {
		int id = FindKeyCommand(k.key, k.where, *k.theme);
		ok &= CommandExpect(id == k.id, Format("%s: %s", k.what, id >= 0 ? COMMANDS[id].title : "none"));
	}
	// 3. The slash popup: the commands with a slash name, in the order it always had.
	PickerSpec slash = SlashSpec();
	String names;
	for(const PickerItem& it : slash.items) names << it.label << " ";
	ok &= CommandExpect(names == "/compact /copy /config /exit /help /rename /workspace /unstash /stashes ", "slash popup: " + names);
	ok &= CommandExpect(FindSlashCommand("/help") == CMD_PALETTE && FindSlashCommand("/exit") == CMD_BACK &&
	                    FindSlashCommand("/nope") < 0 && GetCommand(FindSlashCommand("/rename")).args,
	                    "/help opens the palette, /exit goes back, /rename takes an argument");
	// 4. The palette: the commands of the view in sections, their keys, no palette entry itself.
	PickerSpec thread = CommandPaletteSpec(CW_THREAD, kilo);
	String want_thread =
		"#Thread|Send [ctrl+d, f5]|Interrupt [f6]|Compact the conversation|Copy the last answer|"
		"Back to the thread list [esc, f4]|Rename the thread [n]|Workspace [w]|-|"
		"#Prompt|Previous prompt [up]|Next prompt [down]|Stash the draft [ctrl+s]|Restore the last stash|"
		"Stashed drafts [ctrl+o]|-|"
		"#Agent|Cycle the agent mode [tab]|Shell mode [!]|-|"
		"#View|Focus the input [i, shift+tab]|Focus the history [esc]|Open or close a block [e]|Page up [f7]|"
		"Jump to the end [f8]|-|"
		"#Threads|Switch thread [l]|Move the thread [m]|-|"
		"#App|Configuration|Quit [f10]|";
	ok &= CommandExpect(PaletteShape(thread, String()) == want_thread, "thread palette: " + PaletteShape(thread, String()));
	ok &= CommandExpect(thread.items[2].detail == "/compact" && thread.items[0].detail.IsEmpty() &&
	                    thread.items[10].detail == "/unstash",
	                    "the slash name is the detail of a slash command");
	PickerSpec list = CommandPaletteSpec(CW_LIST, kilo);
	String want_list =
		"#Thread|Rename the thread [r]|-|"
		"#Threads|New thread [n]|New thread, default name [f2]|Open the thread [enter, f3]|Switch thread [l]|"
		"Search threads [/]|Archive [a]|Unarchive [u]|Delete [d]|Move the thread [m]|Previous thread [f7]|"
		"Next thread [f8]|Import a session [f9]|-|"
		"#App|Configuration [c]|Quit [esc, f10]|";
	ok &= CommandExpect(PaletteShape(list, String()) == want_list, "list palette: " + PaletteShape(list, String()));
	ok &= CommandExpect(CommandPaletteSpec(CW_THREAD, noctium).items.GetCount() == thread.items.GetCount() - 4,
	                    "noctium: no mode, shell, block or sessions picker commands");
	// 5. Fuzzy filtering keeps the sections; a name match ranks first; the description counts too.
	ok &= CommandExpect(PaletteShape(thread, "mode").StartsWith("#Agent|Cycle the agent mode [tab]|Shell mode [!]|-|"),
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
	String row6 = "    Send" + String(' ', 38) + "ctrl+d, f5"; // right-aligned with "esc"
	ok &= CommandExpect(text.GetCount() >= 8 && text[1] == "    Commands" + String(' ', 41) + "esc" &&
	                    text[3] == "    Search" && text[5] == "    Thread" && text[6] == row6,
	                    "palette rows: " + (text.GetCount() >= 8 ? text[1] + "|" + text[3] + "|" + text[5] + "|" + text[6] : String()));
	SelectTheme(old);
	if(ok) Cout() << "COMMANDS_PASS\n";
	return ok;
}

}
