#ifndef _SuperIntelligence_Conversation_Conversation_h_
#define _SuperIntelligence_Conversation_Conversation_h_

#include <SuperIntelligence/Provider/Provider.h>

NAMESPACE_UPP

// AI conversations with two version layers:
//   branch-version  editing or regenerating a message adds a sibling message (same parent); the rest
//                   of the conversation belongs to that branch. Every message keeps which child is
//                   selected, so the shown path is root -> selected child -> ... (GetPath).
//   visual-version  an alternative shown text of one message (a humanized rewrite of the message, a
//                   code section or a selection; a manual edit; a duplicate). It does not change the
//                   conversation after it and belongs to exactly one message, i.e. one branch-version.
// What the model is sent later is a per-conversation policy (model_sees: original or visual).
//
// Storage: a store directory holds projects and folders as directories and conversations as *.chat.json
// files, as in web AI dashboards. Top-level directories are projects. The JSON format is the one
// PersonalIntelligence has written since 2026-12; keep it loadable.

struct VisualVersion : Moveable<VisualVersion> {
	String kind;                       // "humanized", "edit", "duplicate"
	String scope;                      // humanized: "message", "code", "selection"
	String text;                       // the whole shown text of the message
	String humanized;                  // humanized: the humanizer's rewrite of the scope, before fixing
	String fixed_display;              // humanized and fixed: the post-edit with marks (PostEdit.h)
	String note;                       // models and timings, for people
	int    source = -1;                // the visual-version it was made from, -1 = the original
	Time   created;

	void Jsonize(JsonIO& jio) {
		jio("kind", kind)("scope", scope)("text", text)("humanized", humanized)("fixed_display", fixed_display)
		   ("note", note)("source", source)("created", created);
	}
};

struct ConversationMessage : Moveable<ConversationMessage> {
	int    id = 0;
	int    parent = -1;                // message id, -1 = first message of the conversation
	String role;                       // "user", "assistant", "tool" (a tool result), "system"
	String content;                    // the original text
	String model;                      // assistant: the model that answered
	String error;                      // assistant: the request failed (content may hold partial text)
	String finish;                     // assistant: finish reason
	String tool_log;                   // assistant: the tools it called, for people (not sent again)
	String reasoning;                  // assistant: the model's visible reasoning (not sent again)
	Vector<ToolCall> tool_calls;       // assistant: tool calls sent with the message (agents keep each step)
	String tool_call_id;               // tool: the call this result answers
	GenerationUsage usage;             // assistant: tokens and cost of the request
	Time   created;
	int    selected_child = -1;        // the branch shown after this message (id), -1 = the newest
	Vector<VisualVersion> visuals;
	int    visual = -1;                // the shown visual-version, -1 = the original
	bool   local = false;              // shown only, never sent to the model (a command the user ran
	                                   // in the UI and its result); missing in older files = false

	void Jsonize(JsonIO& jio) {
		jio("id", id)("parent", parent)("role", role)("content", content)("model", model)("error", error)
		   ("finish", finish)("tool_log", tool_log)("created", created)("selected_child", selected_child)("visuals", visuals)
		   ("visual", visual)("reasoning", reasoning)("tool_calls", tool_calls)("tool_call_id", tool_call_id)
		   ("usage", usage)("local", local);
	}
	void CopyFrom(const ConversationMessage& m);   // deep copy
	// Fills an assistant message from a finished request: text (unless already streamed into content),
	// reasoning, tool calls, model, finish reason, error, usage.
	void SetResult(const ChatResult& r);
};

struct Conversation {
	String title;
	Time   created, updated;
	String provider;                   // AiProvider id, empty = the default provider
	String model;                      // empty = the provider's model
	String system;                     // system prompt
	String model_sees = "original";    // "original" or "visual": which text of earlier messages is sent
	String parent;                     // parent conversation (file path relative to the store)
	String timer;                      // the owner key of the application, may be empty (PersonalIntelligence: the
	                                   // timer node "Project:Root/Child")
	bool   allow_related = true;       // the application may offer tools that read related conversations
	int    next_id = 1;
	int    selected_root = -1;         // the shown first message (a branch of the first message)
	// Compaction: the model is sent the shown path from this message on (a summary of what came
	// before); the earlier messages stay shown. -1 = the whole path (also in older files).
	int    context_start = -1;
	Vector<ConversationMessage> messages;

	Conversation() {}
	Conversation(const Conversation& c) { *this = c; }
	Conversation& operator=(const Conversation& c);

	int  Find(int id) const;
	ConversationMessage&       Get(int id)                    { return messages[Find(id)]; }
	const ConversationMessage& Get(int id) const              { return messages[Find(id)]; }

	// Adds a message after `parent` (-1 = first) and selects its branch. Returns the new message.
	ConversationMessage& Add(int parent, const String& role, const String& content);
	// Adds the assistant reply of a finished request after `parent` (SetResult). Returns the new message.
	ConversationMessage& AddResult(int parent, const ChatResult& r);
	// Adds a tool result answering call_id after `parent`.
	ConversationMessage& AddToolResult(int parent, const String& call_id, const String& content);
	// Appends a wire message after the last shown one (role, content, reasoning, tool calls, tool call id).
	ConversationMessage& Append(const ChatMessage& m);
	// A linear conversation from a message list; leading system messages become `system`.
	static Conversation FromMessages(const Vector<ChatMessage>& messages);
	// The shown messages, first to last (ids).
	Vector<int> GetPath() const;
	int         GetLast() const;           // the last shown message id, -1 = empty
	// Messages with the same parent as id, oldest first, including id.
	Vector<int> GetSiblings(int id) const;
	// Shows the branch of message id (selects it in its parent).
	void        SelectBranch(int id);
	// Edit/regenerate: a new sibling of id with content, selected. Returns the new message.
	ConversationMessage& Branch(int id, const String& content);
	// Removes message id and everything after it on every branch.
	void        Remove(int id);

	// The shown text of a message: its visual-version or the original.
	String ShownText(int id) const;
	// Adds a visual-version (source = the shown one) and shows it. Returns its index.
	int    AddVisual(int id, VisualVersion v);
	void   RemoveVisual(int id, int visual);
	// The chat request: the system prompt and the shown path up to and including `upto` (-1 = all);
	// earlier messages use the original or the visual text by model_sees. Failed empty answers and
	// local messages are left out; with a context_start on the path the request starts there.
	// Tool calls, tool results and reasoning are kept on the messages (ChatRequestJson does not send reasoning).
	Vector<ChatMessage> BuildPrompt(int upto = -1) const;
	// First words of the first user message, for an untitled conversation.
	String AutoTitle() const;

	void Jsonize(JsonIO& jio);
};

bool LoadConversation(const String& path, Conversation& c, String *error = nullptr);
bool SaveConversation(const String& path, Conversation& c);   // sets updated; atomic replace

// The store ---------------------------------------------------------------------------------------

struct ConversationEntry : Moveable<ConversationEntry> {
	String path;                       // relative to the store root, "/" separated
	String name;                       // folder name or conversation title
	bool   folder = false;
	int    depth = 0;                  // 0 = top level (projects)
	Time   updated;
};
// Depth first: folders (by name) before conversations (newest first) on each level.
Vector<ConversationEntry> ListConversationTree(const String& root);

String SafeConversationName(const String& name);             // a file or folder name: no "/", no leading ".", not empty
// A new empty conversation file in dir (relative, "" = top level). Returns its relative path.
String NewConversation(const String& root, const String& dir, const String& title, String *error = nullptr);
bool   CreateConversationFolder(const String& root, const String& dir, const String& name, String *error = nullptr);
bool   RenameConversationFolder(const String& root, const String& path, const String& name, String *error = nullptr);
// Conversations: deleted. Folders: only when empty.
bool   DeleteConversationEntry(const String& root, const String& path, String *error = nullptr);
bool   MoveConversation(const String& root, const String& path, const String& to_dir, String *error = nullptr);

END_UPP_NAMESPACE

#endif
