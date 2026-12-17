// Layouts and styles of conversation views, and the QTF of one message.

enum ChatLayout {
	CHAT_PAGES,                        // a page per message under a header line (PersonalIntelligence's view)
	CHAT_BUBBLES,                      // user right, others left, rounded boxes
	CHAT_LOG,                          // one compact row per message; click the arrow to expand
	CHAT_TRACE,                        // agent steps: reasoning, tool calls and results as collapsible blocks
	CHAT_TERMINAL,                     // monospace terminal-style transcript
	CHAT_LAYOUT_COUNT
};

String ChatLayoutId(int layout);       // "pages", "bubbles", "log", "trace"
String ChatLayoutLabel(int layout);
int    FindChatLayout(const String& id);       // CHAT_PAGES when unknown

struct ChatStyle : ChStyle<ChatStyle> {
	String id, label;
	Color  background;                 // behind the messages (bubbles, log, trace)
	Color  paper_user, paper_assistant, paper_tool, paper_system;
	Color  accent_user, accent_assistant, accent_tool;   // trace bars, log role names
	Color  text, header, dim, error, warn, code, link, border;
	Font   header_font;
	int    margin, gap, radius;        // pixels before zooming

	Color  Paper(const String& role) const;
	Color  Accent(const String& role) const;
};

int              GetChatStyleCount();
const ChatStyle& GetChatStyle(int i);
const ChatStyle& FindChatStyle(const String& id);     // Classic when unknown

String QtfColor(Color c);              // "(r.g.b)"

// The QTF of a message: code fences, headings, tool log, notes (error, cut off, stopped). With trace, also its
// reasoning and tool calls (a tool result is cut to a few lines), collapsed to a link "toggle:<id>" unless
// expanded. With summary, only its first line (the Log layout's collapsed row).
String ChatMessageQtf(const ConversationMessage& m, const String& text, bool pending, const ChatStyle& s,
                      bool trace = false, bool expanded = false, bool summary = false,
                      bool terminal = false);
// "You", "Assistant (model)", branch k/n, visual k/n.
String ChatMessageHeader(const Conversation& c, int id);
// Asks for multi-line text; false = cancelled.
bool   EditTextDlg(const String& title, String& text);
