// Chat wire types shared by every OpenAI-compatible client here (SweAgent, the Playground, PersonalIntelligence):
// one message of a /chat/completions request or reply, its tool calls, and the token usage of a generation.

enum class MessageRole : int {
	SYSTEM,
	USER,
	ASSISTANT,
	TOOL
};

const char *MessageRoleName(MessageRole r);           // "system", "user", "assistant", "tool"
MessageRole ParseMessageRole(const String& name);     // unknown = USER

struct ToolCall : Moveable<ToolCall> {
	String id;
	String name;
	String arguments;                  // JSON object text as the model wrote it

	void Jsonize(JsonIO& json) {
		json("id", id)("name", name)("arguments", arguments);
	}
	String ToString() const {
		return "ToolCall(" + name + ", id=" + id + ", args=" + arguments + ")";
	}
};

struct ChatMessage : Moveable<ChatMessage> {
	MessageRole      role = MessageRole::USER;
	String           content;
	String           reasoning;        // assistant: the model's reasoning text, when the server returns it
	String           tool_call_id;     // role TOOL: the call this message answers
	Vector<ToolCall> tool_calls;       // role ASSISTANT: the calls the model made

	ChatMessage() = default;
	ChatMessage(MessageRole role, const String& content) : role(role), content(content) {}
	ChatMessage(const String& role, const String& content) : role(ParseMessageRole(role)), content(content) {}
	ChatMessage(const ChatMessage& m)
		: role(m.role), content(m.content), reasoning(m.reasoning),
		  tool_call_id(m.tool_call_id), tool_calls(clone(m.tool_calls)) {}
	ChatMessage(ChatMessage&& m) = default;
	ChatMessage& operator=(const ChatMessage& m) {
		role = m.role;
		content = m.content;
		reasoning = m.reasoning;
		tool_call_id = m.tool_call_id;
		tool_calls = clone(m.tool_calls);
		return *this;
	}
	ChatMessage& operator=(ChatMessage&& m) = default;

	String GetRoleName() const { return MessageRoleName(role); }

	void Jsonize(JsonIO& json) {
		int r = (int)role;                 // stored as a number (SweAgent session files)
		json("role", r)
			("content", content)
			("reasoning", reasoning)
			("tool_call_id", tool_call_id)
			("tool_calls", tool_calls);
		if(json.IsLoading())
			role = (MessageRole)r;
	}
};

struct GenerationUsage : Moveable<GenerationUsage> {
	int    prompt_tokens = 0;
	int    completion_tokens = 0;
	int    total_tokens = 0;
	double cost = 0.0;                 // OpenRouter usage.cost (or total_cost), when reported

	void Jsonize(JsonIO& json) {
		json("prompt_tokens", prompt_tokens)
			("completion_tokens", completion_tokens)
			("total_tokens", total_tokens)
			("cost", cost);
	}
};
