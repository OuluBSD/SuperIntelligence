#include "SweAgent.h"

NAMESPACE_UPP

// The session context every tool dispatch pushes: the thread's project tag and
// the personal-memory exclusion flag, both from this agent's config.
static ToolSessionContext SessionContextForConfig(const AgentConfig& config)
{
	ToolSessionContext ctx;
	ctx.project_tag = config.project_tag;
	ctx.hide_personal = config.hide_personal_memory;
	ctx.session_id = config.session_id;
	return ctx;
}

Agent::Agent(int max_steps_)
	: max_steps(max_steps_), step(0)
{
	config.max_steps = max_steps_;
}

void Agent::AddTool(Tool* tool)
{
	if(tool) {
		owned_tools.Add(tool);
		tools.Add(tool);
	}
}

bool Agent::QueueInput(const String& text)
{
	if(text.IsEmpty())
		return false;
	std::lock_guard<std::mutex> lock(pending_mutex_);
	pending_inputs_.Add(text);
	return true;
}

bool Agent::HasQueuedInput() const
{
	std::lock_guard<std::mutex> lock(pending_mutex_);
	return !pending_inputs_.IsEmpty();
}

Vector<String> Agent::TakeQueuedInputs()
{
	std::lock_guard<std::mutex> lock(pending_mutex_);
	Vector<String> inputs = pick(pending_inputs_);
	pending_inputs_.Clear();
	return inputs;
}

void Agent::SetNextDenialObservation(const String& text)
{
	std::lock_guard<std::mutex> lock(pending_mutex_);
	pending_denial_observation_ = text;
}

String Agent::TakeDenialObservation()
{
	std::lock_guard<std::mutex> lock(pending_mutex_);
	if(pending_denial_observation_.IsEmpty())
		return String(DENIED_OBSERVATION);
	String text = pick(pending_denial_observation_);
	pending_denial_observation_.Clear();
	return text;
}

bool Agent::AppendQueuedInputs()
{
	Vector<String> inputs = TakeQueuedInputs();
	for(const String& input : inputs) {
		current_task = input;
		conversation.Add(conversation.GetLast(), "user", input);
		NotifyConversationChanged();
		if(WhenInputAccepted)
			WhenInputAccepted(input);
	}
	return !inputs.IsEmpty();
}

void Agent::SetProvider(LlmProvider* prov)
{
	provider = prov;
}

void Agent::NotifyConversationChanged()
{
	if(WhenConversationChanged)
		WhenConversationChanged(conversation);
	PersistSession();
}

static String SessionRoleLabel(MessageRole role) {
	switch(role) {
	case MessageRole::SYSTEM:
		return "SYSTEM";
	case MessageRole::USER:
		return "USER";
	case MessageRole::ASSISTANT:
		return "ASSISTANT";
	case MessageRole::TOOL:
		return "TOOL";
	}
	return "UNKNOWN";
}

bool Agent::ForkSession(const String& new_id)
{
	session_error.Clear();
	if(new_id.IsEmpty()) {
		session_error = "empty fork id";
		return false;
	}
	if(config.session_id.IsEmpty()) {
		session_error = "no active session to fork";
		return false;
	}
	AgentSession s;
	s.id = new_id;
	s.task = current_task;
	s.conversation = conversation;
	s.usage = total_usage;
	s.cost = total_cost;
	s.generation_count = generation_count;
	if(!SessionStore::Save(config.workspace_dir, s)) {
		session_error = "failed to save fork '" + new_id + "'";
		return false;
	}
	return true;
}

bool Agent::ExportSession(const String& md_path)
{
	session_error.Clear();
	StringBuffer sb;
	sb << "# Agent session transcript\n\n";
	if(!current_task.IsEmpty())
		sb << "**Task:** " << current_task << "\n\n";
	Vector<ChatMessage> history = GetMessages();
	for(int i = 0; i < history.GetCount(); i++) {
		const ChatMessage& m = history[i];
		sb << "## " << SessionRoleLabel(m.role) << "\n\n";
		if(!m.reasoning.IsEmpty())
			sb << "_reasoning:_\n\n```\n" << m.reasoning << "\n```\n\n";
		if(!m.content.IsEmpty())
			sb << m.content << "\n\n";
		for(int j = 0; j < m.tool_calls.GetCount(); j++) {
			const ToolCall& tc = m.tool_calls[j];
			sb << "- tool_call " << tc.name << " (" << tc.id << "): `" << tc.arguments << "`\n";
		}
		if(!m.tool_call_id.IsEmpty())
			sb << "_tool_call_id: " << m.tool_call_id << "_\n";
		sb << "\n";
	}
	String dir = GetFileFolder(md_path);
	if(!dir.IsEmpty())
		RealizeDirectory(dir);
	if(!SaveFile(md_path, String(sb))) {
		session_error = "failed to write export file";
		return false;
	}
	return true;
}

bool Agent::RewindSession(int keep_messages)
{
	session_error.Clear();
	// keep_messages counts GetMessages(): the system prompt (when set) and then the shown messages.
	int sys = TrimBoth(conversation.system).GetCount() ? 1 : 0;
	Vector<int> path = conversation.GetPath();
	if(keep_messages < 0 || keep_messages > path.GetCount() + sys) {
		session_error = "invalid rewind point";
		return false;
	}
	int keep = max(keep_messages - sys, 0);
	if(keep_messages == 0)
		conversation.system.Clear();
	auto role = [&](int i) { return conversation.Get(path[i]).role; };
	while(keep > 0 && role(keep - 1) == "tool")            // no tool results without their call
		keep--;
	if(keep > 0 && role(keep - 1) == "assistant" && conversation.Get(path[keep - 1]).tool_calls.GetCount())
		keep--;                                               // no tool calls without their results
	if(keep < path.GetCount())
		conversation.Remove(path[keep]);
	NotifyConversationChanged();
	PersistSession();
	return true;
}

void Agent::ResetUsage()
{
	total_usage = GenerationUsage();
	total_cost = 0.0;
	generation_count = 0;
}

String Agent::UsageReport() const
{
	double in_cost = (double)total_usage.prompt_tokens * config.price_input_per_million / 1000000.0;
	double out_cost = (double)total_usage.completion_tokens * config.price_output_per_million / 1000000.0;
	StringBuffer sb;
	sb << "## Usage report\n\n";
	sb << "| metric | value |\n|---|---|\n";
	sb << "| generations | " << generation_count << " |\n";
	sb << "| prompt tokens | " << total_usage.prompt_tokens << " |\n";
	sb << "| completion tokens | " << total_usage.completion_tokens << " |\n";
	sb << "| total tokens | " << total_usage.total_tokens << " |\n";
	sb << "| input cost | $" << Format("%.6f", in_cost) << " |\n";
	sb << "| output cost | $" << Format("%.6f", out_cost) << " |\n";
	sb << "| total cost | $" << Format("%.6f", in_cost + out_cost) << " |\n";
	return String(sb);
}

void Agent::ExportUsage(const String& md_path) const
{
	String dir = GetFileFolder(md_path);
	if(!dir.IsEmpty())
		RealizeDirectory(dir);
	SaveFile(md_path, UsageReport());
}

void Agent::PersistSession()
{
	session_error.Clear();
	if(config.session_id.IsEmpty())
		return;
	AgentSession s;
	s.id = config.session_id;
	s.task = current_task;
	s.conversation = conversation;
	s.usage = total_usage;
	s.cost = total_cost;
	s.generation_count = generation_count;
	if(!SessionStore::Save(config.workspace_dir, s))
		session_error = "failed to save session '" + config.session_id + "'";
}

bool Agent::ResumeSession(const String& id)
{
	session_error.Clear();
	AgentSession s;
	if(!SessionStore::Load(config.workspace_dir, id, s)) {
		session_error = "failed to load session '" + id + "'";
		return false;
	}
	conversation = s.conversation;
	current_task = s.task;
	config.session_id = id;
	total_usage = s.usage;
	total_cost = s.cost;
	generation_count = s.generation_count;
	NotifyConversationChanged();
	return true;
}

void Agent::EnsureProvider()
{
	if(provider)
		return;
	fallback_provider.Create();
	if(!config.provider_endpoint.IsEmpty())
		fallback_provider->endpoint = config.provider_endpoint;
	if(!config.api_key.IsEmpty())
		fallback_provider->api_key = config.api_key;
	else
		fallback_provider->LoadApiKey();
	fallback_provider->thinking_effort = config.thinking_effort;
	provider = ~fallback_provider;
}

void Agent::LoadStoredSession()
{
	if(!config.session_id.IsEmpty()) {
		AgentSession existing;
		if(SessionStore::Load(config.workspace_dir, config.session_id, existing)) {
			conversation = existing.conversation;
			if(current_task.IsEmpty() && !existing.task.IsEmpty())
				current_task = existing.task;
			total_usage = existing.usage;
			total_cost = existing.cost;
			generation_count = existing.generation_count;
			return;
		}
	}
	ClearMessages();
	ResetUsage();
}

bool Agent::ToolAllowed(const String& mode, const Tool& tool)
{
	if(mode == "ask")
		return false;
	if(mode == "plan")
		return !tool.NeedsApproval();
	return true;
}

Vector<Tool*> Agent::ActiveTools() const
{
	Vector<Tool*> active;
	for(Tool *tool : tools)
		if(tool && ToolAllowed(tool_mode, *tool))
			active.Add(tool);
	return active;
}

Vector<ChatMessage> Agent::GetMessages() const
{
	Vector<ChatMessage> v = conversation.BuildPrompt();
	if(conversation.context_start >= 0) {
		int i = v.GetCount() && v[0].role == MessageRole::SYSTEM ? 1 : 0;
		if(i < v.GetCount() && v[i].role == MessageRole::ASSISTANT) {
			// Providers expect the context to start with a user turn.
			v[i].role = MessageRole::USER;
			v[i].content = "Summary of the conversation so far:\n\n" + v[i].content;
			v[i].reasoning.Clear();
			v[i].tool_calls.Clear();
		}
	}
	return v;
}

String Agent::CompactionPrompt()
{
	return "Summarize this conversation so that the work can continue from the summary alone: "
	       "the user's goal, important details and decisions, what was done, what is in progress, "
	       "what is blocked, the next step and the relevant files. Use short Markdown sections. "
	       "Do not call tools.";
}

bool Agent::Compact(const String& instructions, bool preserve_cancel)
{
	bool expected = false;
	if(!running.compare_exchange_strong(expected, true)) {
		session_error = "agent is already running";
		return false;
	}
	struct RunningGuard {
		std::atomic<bool>& running;
		~RunningGuard() { running.store(false); }
	} running_guard{running};
	if(!preserve_cancel)
		cancel_requested.store(false);
	EnsureProvider();
	LoadStoredSession();
	conversation.system = config.system_prompt;
	if(conversation.GetPath().IsEmpty()) {
		session_error = "there is nothing to compact";
		if(WhenError)
			WhenError(session_error);
		return false;
	}
	Vector<ChatMessage> messages = GetMessages();
	messages.Add(ChatMessage(MessageRole::USER, Nvl(TrimBoth(instructions), CompactionPrompt())));
	String model = config.model_name;
	String env_model = GetEnv("OPENROUTER_MODEL");
	if(config.use_environment_model && !env_model.IsEmpty())
		model = env_model;
	Vector<Tool*> none;
	ChatMessage response;
	if(WhenResponseStart)
		WhenResponseStart();
	OpenAiCompatibleProvider* pre_op = dynamic_cast<OpenAiCompatibleProvider*>(provider);
	if(pre_op && WhenRetry)
		pre_op->on_retry_message = [this](const String& m) { LOG("Agent: " << m); WhenRetry(m); };
	provider->SetCancelToken(&cancel_requested);
	bool generated;
	if(WhenTextDelta)
		generated = provider->ChatCompletionStream(messages, none, model, response,
			[&](const String& delta) { if(WhenTextDelta && !delta.IsEmpty()) WhenTextDelta(delta); });
	else
		generated = provider->ChatCompletion(messages, none, model, response);
	provider->SetCancelToken(nullptr);
	OpenAiCompatibleProvider* op = dynamic_cast<OpenAiCompatibleProvider*>(provider);
	String summary = TrimBoth(response.content);
	if(!generated || cancel_requested.load() || summary.IsEmpty()) {
		if(WhenError)
			WhenError(cancel_requested.load() ? String("Task cancelled by user")
			          : !generated && op && op->last_result.error.GetCount() ? "Compaction failed: " + op->last_result.error
			          : generated ? String("Compaction failed: the model returned no summary")
			          : String("Compaction failed: LLM request failed"));
		return false;
	}
	GenerationUsage used = provider->GetLastUsage();
	total_usage.prompt_tokens += used.prompt_tokens;
	total_usage.completion_tokens += used.completion_tokens;
	total_usage.total_tokens += used.total_tokens;
	total_cost += (double)used.prompt_tokens * config.price_input_per_million / 1000000.0
	            + (double)used.completion_tokens * config.price_output_per_million / 1000000.0;
	generation_count++;
	ChatMessage reply(MessageRole::ASSISTANT, summary);
	ConversationMessage& m = conversation.Append(reply);
	m.model = op ? op->last_result.model : String();
	if(m.model.IsEmpty())
		m.model = model;
	m.finish = COMPACTION_FINISH;
	m.usage = used;
	conversation.context_start = m.id;
	NotifyConversationChanged();
	PersistSession();
	return true;
}

bool Agent::RunLocalCommand(const String& command, bool preserve_cancel)
{
	String cmd = TrimBoth(command);
	if(cmd.IsEmpty()) {
		session_error = "the command is empty";
		return false;
	}
	Tool *tool = FindTool("shell");
	if(!tool) {
		session_error = "this agent has no shell tool";
		if(WhenError)
			WhenError(session_error);
		return false;
	}
	bool expected = false;
	if(!running.compare_exchange_strong(expected, true)) {
		session_error = "agent is already running";
		return false;
	}
	struct RunningGuard {
		std::atomic<bool>& running;
		~RunningGuard() { running.store(false); }
	} running_guard{running};
	if(!preserve_cancel)
		cancel_requested.store(false);
	LoadStoredSession();
	conversation.system = config.system_prompt;
	if(IsNull(conversation.created))
		conversation.created = GetSysTime();
	ValueMap args;
	args.Add("command", cmd);
	ToolCall call;
	call.id = "local-" + AsString(conversation.next_id);
	call.name = "shell";
	call.arguments = AsJSON(args);
	ChatMessage request(MessageRole::ASSISTANT, String());
	request.tool_calls.Add(call);
	ConversationMessage& asked = conversation.Append(request);
	asked.local = true;
	NotifyConversationChanged();
	if(WhenAction)
		WhenAction(call.name, args);
	String observation;
	if(cancel_requested.load())
		observation = "Error: tool call cancelled before execution.";
	else if(tool->NeedsApproval() && WhenApproveTool && !WhenApproveTool(call, args))
		observation = cancel_requested.load() ? String("Error: tool call cancelled before execution.")
		                                      : TakeDenialObservation();
	else {
		if(ShellTool* shell = dynamic_cast<ShellTool*>(tool))
			// Same 45s fallback the runtime and TeamRunner apply: a raw 0 here means
			// "no timeout", and one-shot agents then wedge forever on e.g. an animating demo.
			shell->timeout_seconds = config.tool_timeout_secs > 0 ? config.tool_timeout_secs : 45;
		tool->SetSessionContext(SessionContextForConfig(config));
		observation = AsString(tool->ExecuteCancellable(args, config.tool_dir.IsEmpty() ? config.workspace_dir
		                                                                                : config.tool_dir,
		                                                &cancel_requested));
	}
	if(WhenObservation)
		WhenObservation(call.name, observation);
	ChatMessage result(MessageRole::TOOL, observation);
	result.tool_call_id = call.id;
	conversation.Append(result).local = true;
	NotifyConversationChanged();
	PersistSession();
	return true;
}

Tool* Agent::FindTool(const String& name)
{
	for(int i = 0; i < tools.GetCount(); i++) {
		if(tools[i]) {
			if(tools[i]->GetName() == name)
				return tools[i];
			Vector<String> aliases = tools[i]->GetAliases();
			for(int j = 0; j < aliases.GetCount(); j++) {
				if(aliases[j] == name)
					return tools[i];
			}
		}
	}
	return nullptr;
}

ValueMap Agent::ParseArgs(const String& raw_args)
{
	ValueMap map;
	if(raw_args.IsEmpty())
		return map;

	Value v = ParseJSON(raw_args);
	if(IsValueMap(v))
		return ValueMap(v);

	int eq = raw_args.Find('=');
	if(eq > 0) {
		String key = TrimBoth(raw_args.Left(eq));
		String val = TrimBoth(raw_args.Mid(eq + 1));
		map.Add(key, val);
	}
	else {
		map.Add("command", raw_args);
	}
	return map;
}

bool Agent::ExecuteTask(const String& instructions, bool preserve_cancel)
{
	bool expected = false;
	if(!running.compare_exchange_strong(expected, true)) {
		session_error = "agent is already running";
		return false;
	}
	struct RunningGuard {
		std::atomic<bool>& running;
		~RunningGuard() { running.store(false); }
	} running_guard{running};
	if(!preserve_cancel)
		cancel_requested.store(false);

	EnsureProvider();

	step = 0;
	current_task = instructions;
	LoadStoredSession();
	loop_detector.Reset();
	loop_detector.SetLimits(config.loop_consecutive_limit, config.loop_global_limit);

	conversation.system = config.system_prompt;               // one system prompt, also when resumed
	if(IsNull(conversation.created))
		conversation.created = GetSysTime();
	if(!instructions.IsEmpty()) {
		conversation.Add(conversation.GetLast(), "user", instructions);
		NotifyConversationChanged();
	}
	AppendQueuedInputs();
	if(conversation.messages.IsEmpty() || conversation.GetPath().IsEmpty()) {
		session_error = "no input queued for this agent turn";
		return false;
	}

	String model = config.model_name;
	String env_model = GetEnv("OPENROUTER_MODEL");
	if(config.use_environment_model && !env_model.IsEmpty())
		model = env_model;

	Vector<Tool*> turn_tools = ActiveTools();
	// Cap precedence: an explicit positive step_limit wins, else a positive max_steps caps the
	// turn (swarm/team budgets); otherwise the ctor member is the last resort (config can be
	// replaced wholesale after construction, e.g. AuthStore::LoadSettings assigning
	// config = sc.agent) -- and when everything is <= 0 the turn is unlimited (qwen-code
	// parity): it runs until the model stops calling tools or the user cancels.
	int step_limit = config.step_limit > 0 ? config.step_limit
	               : config.max_steps > 0 ? config.max_steps
	               : max_steps > 0 ? max_steps : 0;
	bool unlimited = step_limit <= 0;
	int empty_nudges = 0;
	while(unlimited || step < step_limit) {
		if(cancel_requested) {
			if(WhenError)
				WhenError("Task cancelled by user");
			PersistSession();
			return false;
		}
		step++;
		ChatMessage response;
		if(WhenResponseStart)
			WhenResponseStart();
		provider->SetCancelToken(&cancel_requested);
		OpenAiCompatibleProvider* op = dynamic_cast<OpenAiCompatibleProvider*>(provider);
		if(op && WhenRetry)
			op->on_retry_message = [this](const String& m) { LOG("Agent: " << m); WhenRetry(m); };
		bool generated;
		if(WhenReasoningDelta) {
			generated = provider->ChatCompletionStreamWithReasoning(GetMessages(), turn_tools, model, response,
				[&](const String& delta) {
					if(WhenTextDelta && !delta.IsEmpty())
						WhenTextDelta(delta);
				},
				[&](const String& delta) {
					if(WhenReasoningDelta && !delta.IsEmpty())
						WhenReasoningDelta(delta);
				});
		}
		else if(WhenTextDelta) {
			generated = provider->ChatCompletionStream(GetMessages(), turn_tools, model, response,
				[&](const String& delta) {
					if(WhenTextDelta && !delta.IsEmpty())
						WhenTextDelta(delta);
				});
		}
		else
			generated = provider->ChatCompletion(GetMessages(), turn_tools, model, response);
		provider->SetCancelToken(nullptr);
		if(!generated) {
			if(cancel_requested.load()) {
				if(WhenError)
					WhenError("Task cancelled by user");
				PersistSession();
				return false;
			}
			LOG("Agent: provider->ChatCompletion failed at step " << step);
			if(WhenError)
				WhenError(op && op->last_result.error.GetCount() ? "LLM request failed: " + op->last_result.error
				                                                : String("LLM ChatCompletion request failed"));
			PersistSession();
			return false;
		}

		GenerationUsage used = provider->GetLastUsage();
		total_usage.prompt_tokens += used.prompt_tokens;
		total_usage.completion_tokens += used.completion_tokens;
		total_usage.total_tokens += used.total_tokens;
		total_cost += (double)used.prompt_tokens * config.price_input_per_million / 1000000.0
				+ (double)used.completion_tokens * config.price_output_per_million / 1000000.0;
		generation_count++;

		if(op && WhenGeneration)
			WhenGeneration(op->last_result);

		ConversationMessage& rm = conversation.Append(response);
		if(op) {
			rm.model = op->last_result.model;
			rm.finish = op->last_result.finish_reason;
		}
		rm.usage = used;
		NotifyConversationChanged();

		if(!response.reasoning.IsEmpty()) {
			if(WhenReasoning)
				WhenReasoning(response.reasoning);
		}

		if(!response.content.IsEmpty()) {
			if(WhenThought)
				WhenThought(response.content);
		}

		if(response.tool_calls.IsEmpty()) {
			// finish:"stop" with empty content is a real provider shape for reasoning models:
			// qwen4-35b once spent the whole completion on the reasoning channel and stopped
			// without emitting visible text -- the turn would end "successfully" holding an
			// empty assistant message nobody notices. Nudge up to twice; still empty -> fail
			// visibly instead of persisting a silent blank.
			if(response.content.IsEmpty() && empty_nudges < 2) {
				empty_nudges++;
				LOG("Agent: empty completion at step " << step << "; nudging (" << empty_nudges << "/2)");
				conversation.Add(conversation.GetLast(), "user",
				                 "Your previous reply contained no visible text. Answer the user now.");
				continue;
			}
			if(response.content.IsEmpty()) {
				session_error = "provider returned an empty reply twice";
				if(WhenError)
					WhenError(session_error);
				PersistSession();
				return false;
			}
			if(WhenFinished)
				WhenFinished(response.content);
			if(AppendQueuedInputs())
				continue;
			PersistSession();
			return true;
		}

		for(int i = 0; i < response.tool_calls.GetCount(); i++) {
			const ToolCall& tc = response.tool_calls[i];
			Tool* tool = FindTool(tc.name);
			bool unavailable = tool && !ToolAllowed(tool_mode, *tool);
			if(unavailable)
				tool = nullptr;
			ValueMap args = ParseArgs(tc.arguments);
			String observation;
			if(cancel_requested.load()) {
				observation = "Error: tool call cancelled before execution.";
			}
			else {

			if(config.loop_detection_enabled) {
				String loop_reason = loop_detector.Check(tc.name, tc.arguments);
				if(!loop_reason.IsEmpty()) {
					if(WhenObservation)
						WhenObservation(tc.name, loop_reason);
					ChatMessage loop_msg;
					loop_msg.role = MessageRole::TOOL;
					loop_msg.tool_call_id = tc.id;
					loop_msg.content = loop_reason;
					conversation.Append(loop_msg);
					NotifyConversationChanged();
					if(WhenError)
						WhenError(loop_reason);
					for(int j = i + 1; j < response.tool_calls.GetCount(); j++) {
						ChatMessage skipped;
						skipped.role = MessageRole::TOOL;
						skipped.tool_call_id = response.tool_calls[j].id;
						skipped.content = "Error: tool call skipped after loop detection.";
						conversation.Append(skipped);
					}
					NotifyConversationChanged();
					PersistSession();
					return false;
				}
			}

			if(WhenAction)
				WhenAction(tc.name, args);
			if(cancel_requested.load()) {
				observation = "Error: tool call cancelled before execution.";
			}
			else if(!tool) {
				observation = unavailable ? "Error: Tool '" + tc.name + "' is not available in " + tool_mode + " mode."
				                          : "Error: Tool '" + tc.name + "' not found.";
			}
			else if(tool->NeedsApproval() && WhenApproveTool && !WhenApproveTool(tc, args)) {
				observation = cancel_requested.load() ? String("Error: tool call cancelled before execution.")
				                                      : TakeDenialObservation();
			}
			else {
				if(ShellTool* shell = dynamic_cast<ShellTool*>(tool))
					shell->timeout_seconds = config.tool_timeout_secs > 0 ? config.tool_timeout_secs : 45;
				tool->SetSessionContext(SessionContextForConfig(config));
				Value res = tool->ExecuteCancellable(args, config.tool_dir.IsEmpty() ? config.workspace_dir : config.tool_dir,
				                                     &cancel_requested);
				observation = AsString(res);
			}
			}

			if(WhenObservation)
				WhenObservation(tc.name, observation);

			ChatMessage tool_msg;
			tool_msg.role = MessageRole::TOOL;
			tool_msg.tool_call_id = tc.id;
			tool_msg.content = observation;
			conversation.Append(tool_msg);
			NotifyConversationChanged();
		}
		if(cancel_requested.load()) {
			if(WhenError)
				WhenError("Task cancelled by user");
			PersistSession();
			return false;
		}
		AppendQueuedInputs();
	}

	if(WhenError)
		WhenError(String("Step limit (") << step_limit << ") reached mid-task -- the conversation is "
		         "saved; send any message to continue where it stopped.");
	PersistSession();
	return false;
}

END_UPP_NAMESPACE
