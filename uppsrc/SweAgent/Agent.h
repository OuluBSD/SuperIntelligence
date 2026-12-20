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
	std::atomic<bool> cancel_requested = false;
	std::atomic<bool> running = false;
	String         current_task;
	String         session_error;
	GenerationUsage total_usage;
	double         total_cost = 0.0;
	int            generation_count = 0;

	// Event callbacks for ReAct loop
	Event<const String&>                  WhenReasoning;
	Event<const String&>                  WhenThought;
	Event<const String&>                  WhenTextDelta;
	// Visible reasoning as it streams (opt-in, like WhenTextDelta).
	Event<const String&>                  WhenReasoningDelta;
	Event<const String&, const ValueMap&> WhenAction;
	Event<const String&, const String&>   WhenObservation;
	Event<const String&>                  WhenFinished;
	Event<const String&>                  WhenError;
	Event<const ChatResult&>          WhenGeneration;
	Event<const Conversation&>         WhenConversationChanged;
	Event<const String&>                WhenInputAccepted;
	// Tool approval gate. When set, it is called on the agent thread before each call of a
	// tool whose NeedsApproval() is true, after WhenAction; the call blocks until it returns.
	// false = the call is not run and the model gets a denial as the tool result. The host
	// applies the approval mode (AgentConfig::mode, see ApprovalRequired). Without a gate,
	// tools run as before.
	Function<bool(const ToolCall&, const ValueMap&)> WhenApproveTool;
	// mini-swe-agent's modes: "confirm" (the default) and "human" ask before commands, "yolo" does not.
	static bool ApprovalRequired(const String& mode) { return mode != "yolo"; }
	static constexpr const char *DENIED_OBSERVATION = "Error: the user denied this tool call; it was not run.";

	Agent(int max_steps_ = 10);
	~Agent() {}

	void AddTool(Tool* tool);
	void SetProvider(LlmProvider* prov);
	void Cancel() { cancel_requested.store(true); }
	bool QueueInput(const String& text);
	bool HasQueuedInput() const;
	bool ResumeSession(const String& session_id);
	bool RewindSession(int keep_messages);
	bool ForkSession(const String& new_id);
	bool ExportSession(const String& md_path);
	void PersistSession();
	void ResetUsage();
	String UsageReport() const;
	void ExportUsage(const String& md_path) const;

	bool ExecuteTask(const String& instructions, bool preserve_cancel = false);
	// The transcript as wire messages (system prompt first), as sent to the model.
	Vector<ChatMessage> GetMessages() const { return conversation.BuildPrompt(); }
	void ClearMessages() { conversation = Conversation(); NotifyConversationChanged(); }

private:
	Tool* FindTool(const String& name);
	ValueMap ParseArgs(const String& raw_args);
	void NotifyConversationChanged();
	bool AppendQueuedInputs();
	Vector<String> TakeQueuedInputs();

	mutable std::mutex pending_mutex_;
	Vector<String> pending_inputs_;
};

#endif
