#ifndef _SweAgent_Types_h_
#define _SweAgent_Types_h_

// MessageRole, ToolCall, ChatMessage and GenerationUsage: SuperIntelligence/Provider/Messages.h

struct AgentConfig : Moveable<AgentConfig> {
	String provider_endpoint = "https://openrouter.ai/api/v1/chat/completions";
	String api_key;
	String model_name;
	Vector<String> fallback_models;
	int max_steps = 20;
	int timeout_secs = 120;
	int thinking_effort = 0;
	String workspace_dir = ".";
	String system_prompt;
	String system_template;
	String instance_template;
	String mode = "confirm";
	int step_limit = 0;
	double cost_limit = 3.0;
	bool confirm_exit = true;
	String output_path;

	AgentConfig() = default;
	AgentConfig(const AgentConfig& o)
		: provider_endpoint(o.provider_endpoint),
		  api_key(o.api_key),
		  model_name(o.model_name),
		  fallback_models(clone(o.fallback_models)),
		  max_steps(o.max_steps),
		  timeout_secs(o.timeout_secs),
		  thinking_effort(o.thinking_effort),
		  workspace_dir(o.workspace_dir),
		  system_prompt(o.system_prompt),
		  system_template(o.system_template),
		  instance_template(o.instance_template),
		  mode(o.mode),
		  step_limit(o.step_limit),
		  cost_limit(o.cost_limit),
		  confirm_exit(o.confirm_exit),
		  output_path(o.output_path) {}
	AgentConfig(AgentConfig&&) = default;
	AgentConfig& operator=(const AgentConfig& o) {
		provider_endpoint = o.provider_endpoint;
		api_key = o.api_key;
		model_name = o.model_name;
		fallback_models = clone(o.fallback_models);
		max_steps = o.max_steps;
		timeout_secs = o.timeout_secs;
		thinking_effort = o.thinking_effort;
		workspace_dir = o.workspace_dir;
		system_prompt = o.system_prompt;
		system_template = o.system_template;
		instance_template = o.instance_template;
		mode = o.mode;
		step_limit = o.step_limit;
		cost_limit = o.cost_limit;
		confirm_exit = o.confirm_exit;
		output_path = o.output_path;
		return *this;
	}
	AgentConfig& operator=(AgentConfig&&) = default;

	void Jsonize(JsonIO& json) {
		json("provider_endpoint", provider_endpoint)
			("api_key", api_key)
			("model_name", model_name)
			("fallback_models", fallback_models)
			("max_steps", max_steps)
			("timeout_secs", timeout_secs)
			("thinking_effort", thinking_effort)
			("workspace_dir", workspace_dir)
			("system_prompt", system_prompt)
			("system_template", system_template)
			("instance_template", instance_template)
			("mode", mode)
			("step_limit", step_limit)
			("cost_limit", cost_limit)
			("confirm_exit", confirm_exit)
			("output_path", output_path);
	}

	void Visit(Vis& vis) {
		vis("provider_endpoint", provider_endpoint)
		   ("api_key", api_key)
		   ("model_name", model_name)
		   ("fallback_models", fallback_models)
		   ("max_steps", max_steps)
		   ("timeout_secs", timeout_secs)
		   ("thinking_effort", thinking_effort)
		   ("workspace_dir", workspace_dir)
		   ("system_prompt", system_prompt)
		   ("system_template", system_template)
		   ("instance_template", instance_template)
		   ("mode", mode)
		   ("step_limit", step_limit)
		   ("cost_limit", cost_limit)
		   ("confirm_exit", confirm_exit)
		   ("output_path", output_path);
	}
};

#endif
