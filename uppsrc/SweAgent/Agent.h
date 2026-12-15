#ifndef _SweAgent_Agent_h_
#define _SweAgent_Agent_h_

class Agent {
public:
	AgentConfig    config;
	LlmProvider*   provider = nullptr;
	One<OpenAiCompatibleProvider> fallback_provider;
	Array<Tool>    owned_tools;
	Vector<Tool*>  tools;
	Conversation   conversation;   // the transcript: config.system_prompt as system, then one linear branch
	LoopDetector   loop_detector;
	int            max_steps = 10;
	int            step = 0;
	volatile bool  cancel_requested = false;
	String         current_task;
	String         session_error;
	GenerationUsage total_usage;
	double         total_cost = 0.0;
	int            generation_count = 0;

	// Event callbacks for ReAct loop
	Event<const String&>                  WhenReasoning;
	Event<const String&>                  WhenThought;
	Event<const String&, const ValueMap&> WhenAction;
	Event<const String&, const String&>   WhenObservation;
	Event<const String&>                  WhenFinished;
	Event<const String&>                  WhenError;
	Event<const ChatResult&>          WhenGeneration;
	Event<const Conversation&>         WhenConversationChanged;

	Agent(int max_steps_ = 10);
	~Agent() {}

	void AddTool(Tool* tool);
	void SetProvider(LlmProvider* prov);
	void Cancel() { cancel_requested = true; }
	bool ResumeSession(const String& session_id);
	bool RewindSession(int keep_messages);
	bool ForkSession(const String& new_id);
	bool ExportSession(const String& md_path);
	void PersistSession();
	void ResetUsage();
	String UsageReport() const;
	void ExportUsage(const String& md_path) const;

	bool ExecuteTask(const String& instructions);
	// The transcript as wire messages (system prompt first), as sent to the model.
	Vector<ChatMessage> GetMessages() const { return conversation.BuildPrompt(); }
	void ClearMessages() { conversation = Conversation(); NotifyConversationChanged(); }

private:
	Tool* FindTool(const String& name);
	ValueMap ParseArgs(const String& raw_args);
	void NotifyConversationChanged();
};

#endif
