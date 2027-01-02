#ifndef _SweAgentTui_Commands_h_
#define _SweAgentTui_Commands_h_
#include "Picker.h"

namespace Upp {

// The command table (Task49): every SweAgentTui command once, with its keys, the views and
// focus where each key works, its slash name and the theme flags it needs. The key handling
// (SessionWindow::HandleKey), the slash popup and the command palette (ctrl+p, /help) all read
// it. Test hooks of the fake replays (F9 failure, F11, F12) are not commands and stay out.

// The ids follow the COMMANDS[] table order exactly (GetCommand asserts it). The thread list is
// gone -- its commands moved into the sessions picker (Switch thread) or died with the view:
// what stays of the "Threads" section is the picker itself and the move.
enum CommandId {
	// The thread view
	CMD_SEND, CMD_STOP, CMD_COMPACT, CMD_COPY, CMD_CONFIG, CMD_FRONT, CMD_PALETTE, CMD_RENAME, CMD_WORKSPACE,
	CMD_TAG, CMD_YOLO, CMD_SHELL_APPROVALS, CMD_TTY_ATTACH, CMD_MODE, CMD_SHELL, CMD_MEMORY, CMD_TASKS, CMD_BROWSE, CMD_FOCUS_INPUT, CMD_FOCUS_HISTORY, CMD_BLOCK, CMD_PAGE_UP, CMD_PAGE_DOWN, CMD_END,
	// The composer's prompt history and stash (Task51)
	CMD_HISTORY_PREV, CMD_HISTORY_NEXT, CMD_STASH, CMD_STASH_POP, CMD_STASH_LIST,
	// Threads and app
	CMD_SESSIONS, CMD_MOVE, CMD_MENUBAR, CMD_QUIT, CMD_RESTART,
	// Peek notes (Seppo 2027-01-01): speculative steering threads
	CMD_PEEK_NEW, CMD_PEEKS,
	// The qwen session import (Seppo 2027-01-02): one-way bring-ins from ~/.qwen
	CMD_IMPORT_QWEN,
	CMD_COUNT
};

// Where a key works: the thread view with the Input pane, the History pane or neither focused.
// (The front page reports CW_INPUT while its composer has the focus and CW_OTHER otherwise.)
enum CommandWhere {
	CW_INPUT = 2, CW_HISTORY = 4, CW_OTHER = 8,
	CW_THREAD = CW_INPUT | CW_HISTORY | CW_OTHER,
	CW_ANY = CW_THREAD,
};

// The theme flags a command needs (Theme: picker_panels, composer_panel, collapsible_blocks).
enum CommandNeeds { CN_PICKERS = 1, CN_COMPOSER = 2, CN_BLOCKS = 4 };

struct CommandKey {
	dword       key;   // 0 = unused
	const char *name;  // as the palette shows it ("ctrl+d")
	int         where; // CommandWhere bits
	// Which themes this key belongs to (Seppo, 2026-12-25): 0 every theme, 1 only the themes
	// with the composer panel (kilo -- Enter submits there), 2 only the others (noctium keeps
	// its Ctrl-D). Aggregate literals that leave it out get 0.
	unsigned char panel;
};

struct CommandDef {
	int         id;
	const char *title;       // the palette's name
	const char *section;     // the palette's heading
	const char *description; // the slash popup's text; the palette searches it too
	CommandKey  keys[3];
	const char *slash;       // "/compact", or nullptr
	bool        args;        // the slash popup pre-fills "/name " for an argument
	int         needs;       // CommandNeeds bits
	bool        listed;      // in the palette (the palette does not list itself)
};

int               CommandCount();
const CommandDef& GetCommand(int id);
bool              CommandAvailable(const CommandDef& c, const Theme& theme);
// The command bound to `key` where it was pressed (`where`: one CommandWhere bit), or -1.
int               FindKeyCommand(dword key, int where, const Theme& theme);
// "/compact" -> its command, or -1.
int               FindSlashCommand(const String& name);
// The keys of a command that work in a view (CW_THREAD) and belong to this theme, "enter, f5";
// "" if none.
String            CommandKeyText(const CommandDef& c, int view, const Theme& theme);

// The slash popup above the composer: the commands with a slash name, in table order.
PickerSpec        SlashSpec();
// The palette's section headings, in order -- the menu bar's menus (Seppo, 2026-12-25).
Vector<String>    MenuSections();
// One menu as a picker: the section's commands of this view, as the palette lists them.
PickerSpec        MenuSectionSpec(const String& section, int view, const Theme& theme);
// The command palette (CW_THREAD -- the one view there is): its commands in sections, the keys
// right-aligned, the slash name as the detail; the item value is the command id. With frecency
// data (Task51) the most used commands come first again under "Recent" while nothing is typed.
PickerSpec        CommandPaletteSpec(int view, const Theme& theme, bool recent = false);
// The frecency key of a command ("command:<title>"); NoteCommandUse counts a run from the palette
// or a slash command (Recall()).
String            CommandRecallKey(int id);
void              NoteCommandUse(int id);

bool              RunCommandTests();

}

#endif
