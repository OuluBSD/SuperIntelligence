#ifndef _SweAgent_Types_h_
#define _SweAgent_Types_h_

// MessageRole, ToolCall, ChatMessage and GenerationUsage: SuperIntelligence/Provider/Messages.h

struct AgentConfig : Moveable<AgentConfig> {
	String provider_endpoint = "https://openrouter.ai/api/v1/chat/completions";
	String api_key;
	String model_name;
	Vector<String> fallback_models;
	// Per-turn cap in model/tool rounds. <= 0 means unlimited (qwen-code parity): a turn runs
	// until the model stops calling tools or the user cancels. Swarm/team runners keep finite
	// budgets by setting an explicit positive value.
	int max_steps = 0;
	int timeout_secs = 120;
	int tool_timeout_secs = 0;
	bool use_environment_model = true;
	int thinking_effort = 0;
	String workspace_dir = ".";
	String tool_dir; // where tools run when set (a linked workspace); else workspace_dir
	String system_prompt;
	String system_template;
	String instance_template;
	String mode = "confirm";
	// The serial console this session's "tty" tool bridges to: a unix socket path or a char
	// device (/dev/ttyUSB0). Empty = no tty attached. Per-thread state, copied from
	// AgentSessionInfo::tty_endpoint at dispatch time like project_tag.
	String tty_endpoint;
	int step_limit = 0;
	double cost_limit = 3.0;
	bool confirm_exit = true;
	String output_path;
	bool loop_detection_enabled = true;
	int loop_consecutive_limit = 3;
	int loop_global_limit = 10;
	String session_id;
	double price_input_per_million = 0.0;
	double price_output_per_million = 0.0;
	// Hide the personal memory scope from the UI's memory views (/memory picker, lists).
	// The agent-side tools consult SWEAGENT_MEMORY_NO_PERSONAL instead.
	bool hide_personal_memory = false;
	// The thread's #project tag (raw text; "" when untagged). Pushed into the
	// scope-aware tools at dispatch time so memory/plans calls honour the
	// session's focus instead of guessing from the workspace alone. Runtime
	// state: deliberately not serialized or visited.
	String project_tag;

	AgentConfig() = default;
	AgentConfig(const AgentConfig& o)
		: provider_endpoint(o.provider_endpoint),
		  api_key(o.api_key),
		  model_name(o.model_name),
		  fallback_models(clone(o.fallback_models)),
		  max_steps(o.max_steps),
		  timeout_secs(o.timeout_secs),
		  tool_timeout_secs(o.tool_timeout_secs),
		  use_environment_model(o.use_environment_model),
		  thinking_effort(o.thinking_effort),
		  workspace_dir(o.workspace_dir),
		  tool_dir(o.tool_dir),
		  system_prompt(o.system_prompt),
		  system_template(o.system_template),
		  instance_template(o.instance_template),
		  mode(o.mode),
		  tty_endpoint(o.tty_endpoint),
		  step_limit(o.step_limit),
		  cost_limit(o.cost_limit),
		  confirm_exit(o.confirm_exit),
		  output_path(o.output_path),
		  loop_detection_enabled(o.loop_detection_enabled),
		  loop_consecutive_limit(o.loop_consecutive_limit),
		  loop_global_limit(o.loop_global_limit),
		  session_id(o.session_id),
		  price_input_per_million(o.price_input_per_million),
		  price_output_per_million(o.price_output_per_million),
		  hide_personal_memory(o.hide_personal_memory),
		  project_tag(o.project_tag) {}
	AgentConfig(AgentConfig&&) = default;
	AgentConfig& operator=(const AgentConfig& o) {
		provider_endpoint = o.provider_endpoint;
		api_key = o.api_key;
		model_name = o.model_name;
		fallback_models = clone(o.fallback_models);
		max_steps = o.max_steps;
		timeout_secs = o.timeout_secs;
		tool_timeout_secs = o.tool_timeout_secs;
		use_environment_model = o.use_environment_model;
		thinking_effort = o.thinking_effort;
		workspace_dir = o.workspace_dir;
		tool_dir = o.tool_dir;
		system_prompt = o.system_prompt;
		system_template = o.system_template;
		instance_template = o.instance_template;
		mode = o.mode;
		tty_endpoint = o.tty_endpoint;
		step_limit = o.step_limit;
		cost_limit = o.cost_limit;
		confirm_exit = o.confirm_exit;
		output_path = o.output_path;
		loop_detection_enabled = o.loop_detection_enabled;
		loop_consecutive_limit = o.loop_consecutive_limit;
		loop_global_limit = o.loop_global_limit;
		session_id = o.session_id;
		price_input_per_million = o.price_input_per_million;
		price_output_per_million = o.price_output_per_million;
		hide_personal_memory = o.hide_personal_memory;
		project_tag = o.project_tag;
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
			("tool_timeout_secs", tool_timeout_secs)
			("use_environment_model", use_environment_model)
			("thinking_effort", thinking_effort)
			("workspace_dir", workspace_dir)
			("system_prompt", system_prompt)
			("system_template", system_template)
			("instance_template", instance_template)
			("mode", mode)
			("tty_endpoint", tty_endpoint)
			("step_limit", step_limit)
			("cost_limit", cost_limit)
			("confirm_exit", confirm_exit)
			("output_path", output_path)
			("loop_detection_enabled", loop_detection_enabled)
			("loop_consecutive_limit", loop_consecutive_limit)
			("loop_global_limit", loop_global_limit)
			("session_id", session_id)
			("price_input_per_million", price_input_per_million)
			("price_output_per_million", price_output_per_million)
			("hide_personal_memory", hide_personal_memory);
	}

	void Visit(Vis& vis) {
		vis("provider_endpoint", provider_endpoint)
		   ("api_key", api_key)
		   ("model_name", model_name)
		   ("fallback_models", fallback_models)
		   ("max_steps", max_steps)
		   ("timeout_secs", timeout_secs)
		   ("tool_timeout_secs", tool_timeout_secs)
		   ("use_environment_model", use_environment_model)
		   ("thinking_effort", thinking_effort)
		   ("workspace_dir", workspace_dir)
		   ("system_prompt", system_prompt)
		   ("system_template", system_template)
		   ("instance_template", instance_template)
		   ("mode", mode)
		   ("tty_endpoint", tty_endpoint)
		   ("step_limit", step_limit)
		   ("cost_limit", cost_limit)
		   ("confirm_exit", confirm_exit)
		   ("output_path", output_path)
		   ("loop_detection_enabled", loop_detection_enabled)
		   ("loop_consecutive_limit", loop_consecutive_limit)
		   ("loop_global_limit", loop_global_limit)
		   ("session_id", session_id)
		   ("price_input_per_million", price_input_per_million)
		   ("price_output_per_million", price_output_per_million)
		   ("hide_personal_memory", hide_personal_memory);
	}
};

#endif
