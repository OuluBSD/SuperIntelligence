#ifndef _SweAgentTui_QwenImport_h_
#define _SweAgentTui_QwenImport_h_
#include <CtrlLib/CtrlLib.h>
#include <SuperIntelligence/Conversation/Conversation.h>

namespace Upp {

// One qwen-code session found under ~/.qwen/projects/<slug>/chats/<uuid>.jsonl -- what the
// import picker lists. The record file is read again at conversion time; only the listing here
// reads enough of it to name the thread and order the list.
struct QwenSessionInfo : Moveable<QwenSessionInfo> {
	String path;       // the .jsonl file itself
	String session_id; // the uuid every record carries (also the imported thread's id)
	String project;    // the slug directory under projects/
	String cwd;        // the working directory of its first record
	String title;      // its first real user message, one line
	int    messages = 0; // user + assistant records (the human-visible turns)
	int64  updated  = 0; // the last record's timestamp, epoch seconds (0 when unparseable)
};

// Every qwen session under the projects root, newest activity first. The root is
// $QWEN_PROJECTS_DIR when set (the test hook), else ~/.qwen/projects. A file that cannot be
// read or holds no user turn is skipped silently; the error stays empty unless the root itself
// is missing.
Vector<QwenSessionInfo> ListQwenSessions(String& error);

// One session file into a linear Conversation: the real-user prompts and the assistant answers
// with their visible text, reasoning, tool calls and tool results -- qwen's system records
// (snapshots, notifications, permission context) are dropped. Tool activity lands as
// ConversationMessage.tool_calls / role "tool" so the transcript renders it like any live
// session's blocks. The caller stages the result with SessionStore::Save and imports it.
bool ConvertQwenSession(const String& path, Conversation& conv, String& error);

}

#endif