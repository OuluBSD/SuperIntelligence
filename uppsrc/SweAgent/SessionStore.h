#ifndef _SweAgent_SessionStore_h_
#define _SweAgent_SessionStore_h_

struct AgentSession : Moveable<AgentSession> {
	String id;
	String task;
	int64 created;
	int64 updated;
	Conversation conversation;         // the transcript: system prompt and the messages (one branch)
	GenerationUsage usage;
	double cost = 0.0;
	int generation_count = 0;

	void Jsonize(JsonIO& json) {
		json("id", id)
			("task", task)
			("created", created)
			("updated", updated)
			("conversation", conversation)
			("usage", usage)
			("cost", cost)
			("generation_count", generation_count);
		if(json.IsLoading() && conversation.messages.IsEmpty() && IsValueArray(json.Get("history"))) {
			Vector<ChatMessage> history;         // sessions saved before the transcript was a Conversation
			LoadFromJsonValue(history, json.Get("history"));
			conversation = Conversation::FromMessages(history);
		}
	}
	Vector<ChatMessage> GetMessages() const { return conversation.BuildPrompt(); }
	bool IsValid() const;
};

class SessionStore {
public:
	static String GetSessionDir(const String& workspace_dir);
	static String GenerateId();
	static bool Save(const String& workspace_dir, const AgentSession& session);
	static bool Load(const String& workspace_dir, const String& id, AgentSession& session);
	static bool Exists(const String& workspace_dir, const String& id);
	static Vector<String> List(const String& workspace_dir);
	static bool Delete(const String& workspace_dir, const String& id);
};

#endif
