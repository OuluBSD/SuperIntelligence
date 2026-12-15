#include "SweAgent.h"

NAMESPACE_UPP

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

void Agent::SetProvider(LlmProvider* prov)
{
	provider = prov;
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
	s.history = clone(history);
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
	if(keep_messages < 0 || keep_messages > history.GetCount()) {
		session_error = "invalid rewind point";
		return false;
	}
	history.SetCount(keep_messages);
	while(history.GetCount() > 0 && history.Top().role == MessageRole::TOOL)
		history.Pop();
	if(history.GetCount() > 0 && history.Top().role == MessageRole::ASSISTANT &&
	   !history.Top().tool_calls.IsEmpty())
		history.Pop();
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
	s.history = clone(history);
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
	history = clone(s.history);
	current_task = s.task;
	config.session_id = id;
	total_usage = s.usage;
	total_cost = s.cost;
	generation_count = s.generation_count;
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

bool Agent::ExecuteTask(const String& instructions)
{
	if(!provider) {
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

	cancel_requested = false;
	step = 0;
	current_task = instructions;
	if(!config.session_id.IsEmpty()) {
		AgentSession existing;
		if(SessionStore::Load(config.workspace_dir, config.session_id, existing)) {
			Vector<ChatMessage> resumed = clone(existing.history);
			for(int i = resumed.GetCount() - 1; i >= 0; i--)
				if(resumed[i].role == MessageRole::SYSTEM)
					resumed.Remove(i);
			history = pick(resumed);
			if(!existing.task.IsEmpty())
				current_task = existing.task;
			total_usage = existing.usage;
			total_cost = existing.cost;
			generation_count = existing.generation_count;
		}
		else {
			history.Clear();
			ResetUsage();
		}
	}
	else {
		history.Clear();
		ResetUsage();
	}
	loop_detector.Reset();
	loop_detector.SetLimits(config.loop_consecutive_limit, config.loop_global_limit);

	if(!config.system_prompt.IsEmpty()) {
		ChatMessage sys_msg;
		sys_msg.role = MessageRole::SYSTEM;
		sys_msg.content = config.system_prompt;
		history.Add(sys_msg);
	}

	ChatMessage user_msg;
	user_msg.role = MessageRole::USER;
	user_msg.content = instructions;
	history.Add(user_msg);

	String model = config.model_name;
	String env_model = GetEnv("OPENROUTER_MODEL");
	if(!env_model.IsEmpty())
		model = env_model;

	while(step < max_steps) {
		if(cancel_requested) {
			if(WhenError)
				WhenError("Task cancelled by user");
			PersistSession();
			return false;
		}
		step++;
		ChatMessage response;
		OpenAiCompatibleProvider* op = dynamic_cast<OpenAiCompatibleProvider*>(provider);
		if(!provider->ChatCompletion(history, tools, model, response)) {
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

		history.Add(response);

		if(!response.reasoning.IsEmpty()) {
			if(WhenReasoning)
				WhenReasoning(response.reasoning);
		}

		if(!response.content.IsEmpty()) {
			if(WhenThought)
				WhenThought(response.content);
		}

		if(response.tool_calls.IsEmpty()) {
			if(WhenFinished)
				WhenFinished(response.content);
			PersistSession();
			return true;
		}

		for(int i = 0; i < response.tool_calls.GetCount(); i++) {
			const ToolCall& tc = response.tool_calls[i];
			Tool* tool = FindTool(tc.name);
			ValueMap args = ParseArgs(tc.arguments);

			if(config.loop_detection_enabled) {
				String loop_reason = loop_detector.Check(tc.name, tc.arguments);
				if(!loop_reason.IsEmpty()) {
					if(WhenObservation)
						WhenObservation(tc.name, loop_reason);
					ChatMessage loop_msg;
					loop_msg.role = MessageRole::TOOL;
					loop_msg.tool_call_id = tc.id;
					loop_msg.content = loop_reason;
					history.Add(loop_msg);
					if(WhenError)
						WhenError(loop_reason);
					PersistSession();
					return false;
				}
			}

			if(WhenAction)
				WhenAction(tc.name, args);

			String observation;
			if(!tool) {
				observation = "Error: Tool '" + tc.name + "' not found.";
			}
			else {
				Value res = tool->Execute(args, config.workspace_dir);
				observation = AsString(res);
			}

			if(WhenObservation)
				WhenObservation(tc.name, observation);

			ChatMessage tool_msg;
			tool_msg.role = MessageRole::TOOL;
			tool_msg.tool_call_id = tc.id;
			tool_msg.content = observation;
			history.Add(tool_msg);
			if(cancel_requested)
				break;
		}
		if(cancel_requested) {
			if(WhenError)
				WhenError("Task cancelled by user");
			PersistSession();
			return false;
		}
	}

	if(WhenError)
		WhenError("Max steps reached without task completion");
	PersistSession();
	return false;
}

END_UPP_NAMESPACE
