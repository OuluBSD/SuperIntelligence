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
	// The agent mode of the next requests (SweAgentTui's composer modes). "ask" sends no tools,
	// "plan" only the tools that change nothing (NeedsApproval() false: file_read, list_dir);
	// any other mode ("code", "debug", "orchestrator", empty) sends every tool.
	String         tool_mode;

	// Event callbacks for ReAct loop
	Event<const String&>                  WhenReasoning;
	Event<const String&>                  WhenThought;
	Event<const String&>                  WhenTextDelta;
	// Visible reasoning as it streams (opt-in, like WhenTextDelta).
	Event<const String&>                  WhenReasoningDelta;
	// Fires on the agent thread right before EVERY provider request of a turn. A turn is one
	// ExecuteTask that can span several requests (tool rounds in between); stream consumers that
	// accumulate deltas into one buffer need this boundary to keep responses from fusing into
	// run-on text ("...them." + "Alright..." with no separator at the message boundary).
	Function<void()>                      WhenResponseStart;
	Event<const String&, const ValueMap&> WhenAction;
	Event<const String&, const String&>   WhenObservation;
	Event<const String&>                  WhenFinished;
	Event<const String&>                  WhenError;
	// Live progress while a transport-level failure is retried with backoff (network-outage resilience):
	// "retrying in 30s (network wait 3): connect failed". Non-terminal — the turn keeps going.
	Event<const String&>                  WhenRetry;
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
	// Task 11 B2: a gate that denies WITHOUT a popup (context-board verdicts) hands its
	// explanation here right before WhenApproveTool returns false; the next denial consumes
	// it as the tool result instead of DENIED_OBSERVATION. Board texts start with the
	// DENIED_OBSERVATION prefix so parity checks keep reading true. Set and consumed on the
	// worker thread, synchronously around the approval callback.
	void SetNextDenialObservation(const String& text);
	static bool ToolAllowed(const String& mode, const Tool& tool);
	// The tools of this agent that tool_mode allows.
	Vector<Tool*> ActiveTools() const;
	// The finish reason that marks a compaction summary (ConversationMessage::finish).
	static constexpr const char *COMPACTION_FINISH = "compaction";
	static String CompactionPrompt();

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
	// Compaction: one request without tools that asks the model to summarize the conversation
	// (the context sent so far plus `instructions`, CompactionPrompt() if empty). The answer is
	// appended as an assistant message (finish COMPACTION_FINISH) and becomes the start of the
	// model's context (Conversation::context_start); the earlier messages stay shown. Text deltas
	// stream as in a turn. Returns false (and the conversation is unchanged) if the request fails.
	bool Compact(const String& instructions = String(), bool preserve_cancel = false);
	// Runs a shell command the user typed (not the model): through WhenApproveTool like a model's
	// shell call, in tool_dir (else workspace_dir). The call and its output are appended as local
	// messages (shown, never sent to the model); no provider request is made. A denied command is
	// not run and its result is DENIED_OBSERVATION. Returns false without a shell tool.
	bool RunLocalCommand(const String& command, bool preserve_cancel = false);
	// The transcript as wire messages (system prompt first), as sent to the model. After a
	// compaction the summary leads the context as a user message.
	Vector<ChatMessage> GetMessages() const;
	void ClearMessages() { conversation = Conversation(); NotifyConversationChanged(); }

private:
	Tool* FindTool(const String& name);
	ValueMap ParseArgs(const String& raw_args);
	void NotifyConversationChanged();
	bool AppendQueuedInputs();
	void EnsureProvider();
	// Reloads the stored session (conversation, usage) before a turn, as ExecuteTask does.
	void LoadStoredSession();
	Vector<String> TakeQueuedInputs();

	mutable std::mutex pending_mutex_;
	Vector<String> pending_inputs_;
	String pending_denial_observation_;
	// Consumed by the next denial: the override text when set, DENIED_OBSERVATION otherwise.
	String TakeDenialObservation();
};

#endif
