#include "SweAgent.h"
#include "AgentCli.h"

NAMESPACE_UPP

static String CliArgsJson(const ValueMap& args) {
	return args.IsEmpty() ? String() : AsJSON(Value(args));
}

static String CliTruncate(const String& s, int max_chars) {
	if(s.GetCount() <= max_chars)
		return s;
	return s.Left(max_chars) + "...";
}

static bool CliIsNumber(const String& s) {
	if(s.IsEmpty())
		return false;
	int start = (s[0] == '-') ? 1 : 0;
	if(start >= s.GetCount())
		return false;
	for(int i = start; i < s.GetCount(); i++)
		if(s[i] < '0' || s[i] > '9')
			return false;
	return true;
}

void ConsoleToolApproval::Install(Agent& agent) {
	Agent *a = &agent;
	agent.WhenApproveTool = [this, a](const ToolCall& call, const ValueMap& args) {
		return Approve(a->config, call, args);
	};
}

bool ConsoleToolApproval::ParseAnswer(const String& answer, AgentToolDecision& decision) {
	String a = ToLower(TrimBoth(answer));
	if(a == "d" || a == "n" || a == "no" || a == "deny")
		decision = AgentToolDecision::DENY;
	else if(a == "o" || a == "y" || a == "yes" || a == "once")
		decision = AgentToolDecision::APPROVE_ONCE;
	else if(a == "s" || a == "a" || a == "always" || a == "session")
		decision = AgentToolDecision::APPROVE_FOR_SESSION;
	else
		return false;
	return true;
}

String ConsoleToolApproval::PromptText(const ToolCall& call, const ValueMap& args, const String& directory) {
	String summary = ToolApprovalPolicy::Summary(args);
	String what = summary.IsEmpty() ? CliTruncate(call.arguments, 300)
	            : call.name == "shell" ? "$ " + summary : "path: " + summary;
	return "Approval needed: " + call.name + "\n"
	       "  " + what + "\n"
	       "  Directory: " + directory + "\n"
	       "Run it? [d]eny / approve [o]nce / approve for this [s]ession (default: deny): ";
}

bool ConsoleToolApproval::Approve(const AgentConfig& config, const ToolCall& call, const ValueMap& args) {
	if(config.session_id != policy_session) {
		policy.Clear();
		policy_session = config.session_id;
	}
	if(policy.IsPreApproved(config.mode, call.name))
		return true;
	if(!interactive) {
		policy.Decide(call.name, AgentToolDecision::DENY);
		Write("[approval] " + call.name + " denied: no terminal to ask on (mode " + config.mode +
		      "; mode yolo runs tools without asking)\n");
		return false;
	}
	prompts++;
	Write(PromptText(call, args, NormalizePath(Nvl(config.tool_dir, config.workspace_dir))));
	String answer;
	AgentToolDecision decision = AgentToolDecision::DENY;
	String note;
	if(!WhenReadAnswer || !WhenReadAnswer(answer))
		note = "\n[approval] no answer: denied";
	else if(TrimBoth(answer).IsEmpty())
		note = "[approval] denied";
	else if(!ParseAnswer(answer, decision))
		note = "[approval] unknown answer '" + CliTruncate(TrimBoth(answer), 20) + "': denied";
	else
		note = decision == AgentToolDecision::DENY ? String("[approval] denied")
		     : decision == AgentToolDecision::APPROVE_ONCE ? String("[approval] approved once")
		     : "[approval] approved for this session: " + call.name;
	bool run = policy.Decide(call.name, decision);
	Write(note + "\n");
	return run;
}

AgentCli::AgentCli() {
	agent = nullptr;
	should_quit = false;
	auth_stage = 0;
	if(!GetEnv("NO_COLOR").IsEmpty())
		theme = 2;
}

bool AgentCli::SetTheme(const String& name) {
	String n = ToLower(TrimBoth(name));
	if(n == "dark") { theme = 0; return true; }
	if(n == "light") { theme = 1; return true; }
	if(n == "none" || n == "off") { theme = 2; return true; }
	return false;
}

String AgentCli::ThemeWrap(const char* code, const String& s) const {
	if(theme == 2 || s.IsEmpty())
		return s;
	return String("\033[") + code + "m" + s + "\033[0m";
}

String AgentCli::MdInline(const String& text) const {
	StringBuffer out;
	int pos = 0;
	while(pos <= text.GetCount()) {
		int tick = text.Find("`", pos);
		if(tick < 0 || tick >= text.GetCount() - 1) {
			out << text.Mid(pos);
			break;
		}
		int end = text.Find("`", tick + 1);
		if(end < 0) {
			out << text.Mid(pos);
			break;
		}
		out << text.Mid(pos, tick - pos);
		String code = text.Mid(tick + 1, end - tick - 1);
		if(theme != 2)
			out << "\033[36m" << code << "\033[0m";
		else
			out << "'" << code << "'";
		pos = end + 1;
	}
	String styled = String(out);
	StringBuffer res;
	int bpos = 0;
	while(bpos < styled.GetCount()) {
		int b1 = styled.Find("**", bpos);
		if(b1 < 0 || b1 >= styled.GetCount() - 2) {
			res << styled.Mid(bpos);
			break;
		}
		int b2 = styled.Find("**", b1 + 2);
		if(b2 < 0) {
			res << styled.Mid(bpos);
			break;
		}
		res << styled.Mid(bpos, b1 - bpos) << (theme != 2 ? "\033[1m" : "")
			<< styled.Mid(b1 + 2, b2 - b1 - 2) << (theme != 2 ? "\033[22m" : "");
		bpos = b2 + 2;
	}
	return String(res);
}

String AgentCli::RenderMarkdown(const String& md) const {
	Vector<String> lines = Split(md, '\n');
	StringBuffer out;
	bool in_code = false;
	for(int i = 0; i < lines.GetCount(); i++) {
		String raw = lines[i];
		if(raw.EndsWith("\r"))
			raw = raw.Left(raw.GetCount() - 1);
		String t = TrimBoth(raw);
		if(t.StartsWith("```")) {
			in_code = !in_code;
			out << (in_code ? "    " : String()) << (theme != 2 ? "\033[90m" : "")
				<< (in_code ? ". . ." : String()) << (theme != 2 ? "\033[0m" : "") << "\n";
			continue;
		}
		if(in_code) {
			out << "    " << (theme != 2 ? "\033[36m" : "") << raw << (theme != 2 ? "\033[0m" : "") << "\n";
			continue;
		}
		if(t.StartsWith("#")) {
			int h = 0;
			while(h < t.GetCount() && t[h] == '#')
				h++;
			String rest = TrimBoth(t.Mid(h));
			if(rest.IsEmpty()) {
				out << "\n";
				continue;
			}
			String rendered = MdInline(rest);
			String prefix;
			if(h <= 2)
				prefix = theme != 2 ? "\033[1;4m" : "";
			else
				prefix = theme != 2 ? "\033[1m" : "";
			out << (theme != 2 ? "\033[0m" : "") << prefix << rendered
				<< (prefix.IsEmpty() ? String() : String("\033[0m")) << "\n";
			continue;
		}
		if(t.StartsWith(">")) {
			out << "    " << (theme != 2 ? "\033[90m" : "") << "▎ "
				<< MdInline(TrimBoth(t.Mid(1))) << (theme != 2 ? "\033[0m" : "") << "\n";
			continue;
		}
		int indent = 0;
		while(indent < raw.GetCount() && raw[indent] == ' ')
			indent++;
		String body = raw.Mid(indent);
		if(body.StartsWith("- ") || body.StartsWith("* ")) {
			out << String(' ', (indent / 2) * 2 + 1) << "• " << MdInline(TrimBoth(body.Mid(2))) << "\n";
			continue;
		}
		bool numbered = false;
		if(body.GetCount() > 2 && body[0] >= '0' && body[0] <= '9') {
			int d = 0;
			while(d < body.GetCount() && body[d] >= '0' && body[d] <= '9')
				d++;
			if(d < body.GetCount() && body[d] == '.' && body[d + 1] == ' ')
				numbered = true;
		}
		if(numbered) {
			out << String(' ', (indent / 2) * 2 + 1) << MdInline(body) << "\n";
			continue;
		}
		out << MdInline(raw) << "\n";
	}
	return String(out);
}

void AgentCli::FlushThought() {
	if(pending_thought.IsEmpty())
		return;
	pending_thought.Clear();
	if(!show_thinking)
		return;
	String rendered = "  * " + RenderMarkdown(pending_thought);
	task_output << rendered << "\n";
	if(live_output)
		Cout() << rendered << "\n";
}

void AgentCli::SetAgent(Agent* a) {
	agent = a;
	ConnectEvents();
}

void AgentCli::ConnectEvents() {
	if(!agent)
		return;
	agent->WhenThought = [&](const String& content) {
		if(!content.IsEmpty())
			pending_thought = content;
	};
	agent->WhenAction = [&](const String& tool, const ValueMap& args) {
		FlushThought();
		String plain = "-> " + tool + "(" + CliArgsJson(args) + ")";
		task_output << plain << "\n";
		if(live_output)
			Cout() << ThemeWrap(theme == 1 ? "34" : "36", plain) << "\n";
	};
	agent->WhenObservation = [&](const String& tool, const String& observation) {
		String plain = "<- " + tool + ": " + CliTruncate(FormatObservation(observation), 300);
		task_output << plain << "\n";
		if(live_output)
			Cout() << ThemeWrap(theme == 1 ? "32" : "33", plain) << "\n";
	};
	agent->WhenFinished = [&](const String& content) {
		bool dup = !pending_thought.IsEmpty() &&
			(TrimBoth(content) == TrimBoth(pending_thought) || content.StartsWith(pending_thought));
		if(dup)
			pending_thought.Clear();
		else
			FlushThought();
		if(!content.IsEmpty()) {
			String rendered = RenderMarkdown(content);
			task_output << rendered << "\n";
			if(live_output)
				Cout() << rendered << "\n";
		}
	};
	agent->WhenError = [&](const String& error) {
		FlushThought();
		String plain = "ERROR: " + error;
		task_output << plain << "\n";
		if(live_output)
			Cout() << ThemeWrap("31", plain) << "\n";
	};
	agent->WhenRetry = [&](const String& notice) {
		String plain = "RETRYING: " + notice;
		task_output << plain << "\n";
		if(live_output)
			Cout() << ThemeWrap("36", plain) << "\n";
	};
}

String AgentCli::FormatObservation(const String& observation) const {
	String s = observation;
	s.Replace("\n", " ");
	return TrimBoth(s);
}

static bool CliContainsCI(const String& s, const String& term) {
	return ToLower(s).Find(ToLower(term)) >= 0;
}

String AgentCli::ApplyModelFilter(const String& expr) {
	Vector<String> terms;
	String current = expr;
	for(;;) {
		int comma = current.Find(",");
		if(comma < 0)
			break;
		String term = TrimBoth(current.Left(comma));
		if(!term.IsEmpty())
			terms.Add(term);
		current = current.Mid(comma + 1);
	}
	String last = TrimBoth(current);
	if(!last.IsEmpty())
		terms.Add(last);
	Vector<String> view = clone(auth_models);
	for(int t = 0; t < terms.GetCount(); t++) {
		Vector<String> next;
		for(int i = 0; i < view.GetCount(); i++)
			if(CliContainsCI(view[i], terms[t]))
				next.Add(view[i]);
		view = pick(next);
	}
	auth_view = clone(view);
	StringBuffer sb;
	sb << "Matching models: " << view.GetCount() << " of " << auth_models.GetCount() << "\n";
	if(view.IsEmpty()) {
		sb << "No models match this filter. Enter another filter, a model slug, or /cancel to abort.";
		return String(sb);
	}
	int shown = min(20, view.GetCount());
	for(int i = 0; i < shown; i++)
		sb << "  " << (i + 1) << ". " << view[i] << "\n";
	sb << "Enter a number to select, another filter to narrow down, or an exact slug to set it.";
	return String(sb);
}

String AgentCli::AuthWizardStep(const String& line) {
	String input = TrimBoth(line);
	if(auth_stage == 1) {
		if(!input.IsEmpty())
			agent->config.api_key = input;
		auth_pending_key = agent->config.api_key;
		auth_stage = 2;
		Vector<String> models;
		String models_err;
		String json = AuthStore::FetchModelsJson(AuthStore::ModelsUrl(agent->config.provider_endpoint), models_err);
		if(!json.IsEmpty())
			models = clone(AuthStore::ParseModelsList(json, models_err));
		auth_models = clone(models);
		auth_view = clone(models);
		StringBuffer sb;
		sb << "Step 2/2: Select a model.\n";
		if(!models_err.IsEmpty())
			sb << "(model catalog unavailable: " << models_err << " - type a slug manually)\n";
		if(models.GetCount() > 0) {
			sb << "Catalog has " << models.GetCount() << " text-output models. Enter a number from the list, an exact model slug,\n"
				<< "or a search text to filter (comma chains filters, e.g. 'free,google').\n";
			int shown = min(20, auth_view.GetCount());
			for(int i = 0; i < shown; i++)
				sb << "  " << (i + 1) << ". " << auth_view[i] << "\n";
		}
		sb << "Empty = keep current model (" << (agent->config.model_name.IsEmpty() ? String("none set") : agent->config.model_name)
			<< "). /cancel aborts.";
		return last_output = String(sb);
	}
	if(auth_stage == 2) {
		if(!input.IsEmpty()) {
			if(CliIsNumber(input)) {
				int n = ScanInt(input);
				if(n < 1 || n > auth_view.GetCount())
					return last_output = "Number out of range (1-" + Format("%d", auth_view.GetCount())
						+ " in the current list). Try again or /cancel.";
				agent->config.model_name = auth_view[n - 1];
			}
			else {
				bool exact = false;
				for(int i = 0; i < auth_models.GetCount(); i++) {
					if(ToLower(auth_models[i]) == ToLower(input)) {
						agent->config.model_name = auth_models[i];
						exact = true;
						break;
					}
				}
				if(!exact)
					return last_output = ApplyModelFilter(input);
			}
		}
		auth_stage = 0;
		String save_err;
		if(!AuthStore::SaveSettings(agent->config, save_err))
			return last_output = "ERROR: " + save_err;
		return last_output = "Auth setup complete:\n"
			"  endpoint: " + (agent->config.provider_endpoint.IsEmpty() ? String("https://openrouter.ai/api/v1/chat/completions (default)") : agent->config.provider_endpoint) + "\n"
			"  api key:  " + (AuthStore::IsKeySet(agent->config) ? AuthStore::MaskKey(agent->config.api_key) : String("(not set)")) + "\n"
			"  model:    " + (agent->config.model_name.IsEmpty() ? String("(provider default)") : agent->config.model_name) + "\n"
			"Settings saved.";
	}
	return last_output = "No auth setup in progress.";
}

String AgentCli::CmdAuthStatus(const Vector<String>&) {
	StringBuffer sb;
	sb << "Auth status:\n"
		<< "  endpoint: " << (agent->config.provider_endpoint.IsEmpty() ? String("https://openrouter.ai/api/v1/chat/completions (default)") : agent->config.provider_endpoint) << "\n"
		<< "  api key:  " << (AuthStore::IsKeySet(agent->config) ? AuthStore::MaskKey(agent->config.api_key) : String("(not set)")) << "\n"
		<< "  model:    " << (agent->config.model_name.IsEmpty() ? String("(provider default)") : agent->config.model_name) << "\n"
		<< "  thinking: " << agent->config.thinking_effort << "\n"
		<< "  pricing:  in $" << Format("%.4f", agent->config.price_input_per_million)
		<< " / out $" << Format("%.4f", agent->config.price_output_per_million) << " per million tokens\n"
		<< "  settings: " << AuthStore::GetSettingsPath()
		<< (FileExists(AuthStore::GetSettingsPath()) ? " (saved)" : " (not saved yet)");
	return last_output = String(sb);
}

String AgentCli::CmdAuth(const Vector<String>& a) {
	if(a.IsEmpty()) {
		auth_stage = 1;
		StringBuffer sb;
		sb << "Interactive auth setup. Current status:\n"
			<< "  endpoint: " << (agent->config.provider_endpoint.IsEmpty() ? String("https://openrouter.ai/api/v1/chat/completions (default)") : agent->config.provider_endpoint) << "\n"
			<< "  api key:  " << (AuthStore::IsKeySet(agent->config) ? AuthStore::MaskKey(agent->config.api_key) : String("(not set)")) << "\n"
			<< "  model:    " << (agent->config.model_name.IsEmpty() ? String("(provider default)") : agent->config.model_name) << "\n"
			<< "Step 1/2: Enter your API key (empty = keep current, /cancel aborts):";
		return last_output = String(sb);
	}
	if(a[0] == "status")
		return CmdAuthStatus(Vector<String>());
	if(a[0] == "cancel") {
		auth_stage = 0;
		return last_output = "Auth setup cancelled.";
	}
	if(a[0] == "key") {
		if(a.GetCount() < 2)
			return last_output = "Usage: /auth key <api-key>";
		agent->config.api_key = a[1];
		String save_err;
		if(!AuthStore::SaveSettings(agent->config, save_err))
			return last_output = "ERROR: " + save_err;
		return last_output = "API key set: " + AuthStore::MaskKey(agent->config.api_key) + " (saved).";
	}
	if(a[0] == "endpoint") {
		if(a.GetCount() < 2)
			return last_output = "Usage: /auth endpoint <url>";
		agent->config.provider_endpoint = a[1];
		String save_err;
		if(!AuthStore::SaveSettings(agent->config, save_err))
			return last_output = "ERROR: " + save_err;
		return last_output = "Endpoint set: " + a[1] + " (saved).";
	}
	if(a[0] == "model") {
		if(a.GetCount() < 2)
			return last_output = "Usage: /auth model <slug>";
		agent->config.model_name = a[1];
		String save_err;
		if(!AuthStore::SaveSettings(agent->config, save_err))
			return last_output = "ERROR: " + save_err;
		return last_output = "Model set: " + a[1] + " (saved).";
	}
	return last_output = "Usage: /auth | /auth status | /auth key <key> | /auth endpoint <url> | /auth model <slug> | /auth cancel";
}

String AgentCli::ModelMenuStep(const String& line) {
	String input = TrimBoth(line);
	if(input.IsEmpty()) {
		model_menu = false;
		return last_output = "Model menu closed. Current model: "
			+ (agent->config.model_name.IsEmpty() ? String("(none set)") : agent->config.model_name);
	}
	if(CliIsNumber(input)) {
		int n = ScanInt(input);
		if(n < 1 || n > auth_view.GetCount())
			return last_output = "Number out of range (1-" + Format("%d", auth_view.GetCount())
				+ " in the current list). Empty line closes the menu.";
		agent->config.model_name = auth_view[n - 1];
		String save_err;
		if(!AuthStore::SaveSettings(agent->config, save_err))
			return last_output = "ERROR: " + save_err;
		model_menu = false;
		return last_output = "Model set: " + agent->config.model_name + " (saved).";
	}
	for(int i = 0; i < auth_models.GetCount(); i++) {
		if(ToLower(auth_models[i]) == ToLower(input)) {
			agent->config.model_name = auth_models[i];
			String save_err;
			if(!AuthStore::SaveSettings(agent->config, save_err))
				return last_output = "ERROR: " + save_err;
			model_menu = false;
			return last_output = "Model set: " + agent->config.model_name + " (saved).";
		}
	}
	return last_output = ApplyModelFilter(input);
}

String AgentCli::CmdModels(const Vector<String>& a) {
	String query = Join(a, " ");
	String models_err;
	String json = AuthStore::FetchModelsJson(AuthStore::ModelsUrl(agent->config.provider_endpoint), models_err);
	if(!models_err.IsEmpty())
		return last_output = "ERROR: model catalog fetch failed: " + models_err;
	Vector<String> models = AuthStore::ParseModelsList(json, models_err);
	if(!models_err.IsEmpty())
		return last_output = "ERROR: " + models_err;
	auth_models = clone(models);
	if(auth_models.IsEmpty())
		return last_output = "Model catalog is empty. Use /model <slug> to set a model manually.";
	String out = ApplyModelFilter(query);
	model_menu = true;
	out += "\nEmpty line closes this menu; /cancel also works.";
	return last_output = out;
}

String AgentCli::CmdModel(const Vector<String>& a) {
	if(a.IsEmpty())
		return last_output = "Usage: /model <n-from-/models | exact-slug>";
	String sel = Join(a, " ");
	if(CliIsNumber(sel)) {
		int n = ScanInt(sel);
		if(n < 1 || n > auth_view.GetCount())
			return last_output = "Number out of range; run /models first to list models.";
		agent->config.model_name = auth_view[n - 1];
	}
	else {
		bool exact = false;
		for(int i = 0; i < auth_models.GetCount(); i++) {
			if(ToLower(auth_models[i]) == ToLower(sel)) {
				agent->config.model_name = auth_models[i];
				exact = true;
				break;
			}
		}
		if(!exact) {
			String filter_out = ApplyModelFilter(sel);
			return last_output = "No exact match for '" + sel + "'. " + filter_out;
		}
	}
	String save_err;
	if(!AuthStore::SaveSettings(agent->config, save_err))
		return last_output = "ERROR: " + save_err;
	return last_output = "Model set: " + agent->config.model_name + " (saved).";
}

void AgentCli::EnsureSession() {
	if(!agent || !agent->config.session_id.IsEmpty())
		return;
	String id;
	do {
		id = SessionStore::GenerateId();
	} while(SessionStore::Exists(agent->config.workspace_dir, id));
	agent->config.session_id = id;
	task_output << "[new session: " << id << "]\n";
	if(live_output)
		Cout() << ThemeWrap("90", "[new session: " + id + "]") << "\n";
}

void AgentCli::CancelTask() {
	if(agent)
		agent->Cancel();
}

void AgentCli::StartNewChat() {
	if(!agent)
		return;
	agent->config.session_id.Clear();
	agent->ClearMessages();
	agent->ResetUsage();
	agent->loop_detector.Reset();
	pending_thought.Clear();
}

String AgentCli::RunTask(const String& task) {
	task_output.Clear();
	pending_thought.Clear();
	was_task_streamed = false;
	if(!agent) {
		task_output = "ERROR: no agent configured\n";
		return task_output;
	}
	EnsureSession();
	agent->ExecuteTask(task);
	FlushThought();
	was_task_streamed = live_output;
	return TrimBoth(task_output).IsEmpty() ? "(no output)" : TrimBoth(task_output);
}

bool AgentCli::ShouldQuit() const {
	return should_quit;
}

void AgentCli::ResetQuit() {
	should_quit = false;
}

String AgentCli::LastOutput() const {
	return last_output;
}

Vector<String> AgentCli::GetCommandNames() const {
	Vector<String> names;
	names.Add("/help");
	names.Add("/stats");
	names.Add("/todos");
	names.Add("/memory");
	names.Add("/skills");
	names.Add("/skill");
	names.Add("/new");
	names.Add("/session");
	names.Add("/sessions");
	names.Add("/rewind");
	names.Add("/fork");
	names.Add("/export");
	names.Add("/usage");
	names.Add("/cron");
	names.Add("/profile");
	names.Add("/profiles");
	names.Add("/tools");
	names.Add("/auth");
	names.Add("/models");
	names.Add("/model");
	names.Add("/show-thinking");
	names.Add("/hide-thinking");
	names.Add("/theme");
	names.Add("/quit");
	return names;
}

String AgentCli::CmdHelp(const Vector<String>&) {
	StringBuffer sb;
	sb << "Commands:\n"
		<< "  /help                          This help.\n"
		<< "  /stats                         Usage and cost report for the current run.\n"
		<< "  /todos                         Show stored todo list.\n"
		<< "  /memory <query>                Search memory notes (no query: list titles).\n"
		<< "  /skills                        List workspace skills.\n"
		<< "  /skill <name>                  Load a skill and print it.\n"
		<< "  /new                           Clear the session; next message starts a new one.\n"
		<< "  /session                       Show the current session id.\n"
		<< "  /session <id> | new <id>       Resume or set the session id.\n"
		<< "  /sessions                      List stored sessions.\n"
		<< "  /rewind <n>                    Truncate the session history to n messages.\n"
		<< "  /fork <id>                     Fork the current session.\n"
		<< "  /export <path.md>              Export the transcript as markdown.\n"
		<< "  /usage export <path.md>        Export the usage report.\n"
		<< "  /cron list | run | delete <id> Manage persistent cron jobs.\n"
		<< "  /profile <name>                Apply a stored config profile.\n"
		<< "  /profiles                      List stored profiles.\n"
		<< "  /tools                         List registered agent tools.\n"
		<< "  /auth                          Interactive auth setup (API key + model).\n"
		<< "  /auth status | key <k> | endpoint <u> | model <s> | cancel\n"
		<< "  /models [filter]               List text-output models; comma chains filters.\n"
		<< "  /model <n | exact-slug>        Set and save the model.\n"
		<< "  /show-thinking | /hide-thinking  Toggle indented intermediate thinking lines.\n"
		<< "  /theme dark | light | none     Font-color theme (dark default; NO_COLOR honored).\n"
		<< "  /quit                          Exit.\n"
		<< "Anything else is sent to the agent as a task.\n";
	if(agent && agent->WhenApproveTool)
		sb << "shell, file_write and file_edit calls ask first (deny / once / session) unless\n"
		   << "agent.mode in ~/.sweagent/settings.yaml is yolo; without a terminal they are denied.\n";
	return String(sb);
}

String AgentCli::CmdStats(const Vector<String>&) {
	if(!agent)
		return "ERROR: no agent configured";
	return agent->UsageReport();
}

String AgentCli::CmdTodos(const Vector<String>&) {
	if(!agent)
		return "ERROR: no agent configured";
	Vector<TodoItem> todos;
	TodoStore::Load(agent->config.workspace_dir, todos);
	return TodoStore::Format(todos);
}

String AgentCli::CmdMemory(const Vector<String>& a) {
	if(!agent)
		return "ERROR: no agent configured";
	String query = Join(a, " ");
	if(TrimBoth(query).IsEmpty()) {
		Vector<String> notes = SweMemoryStore::ListNotes(agent->config.workspace_dir);
		if(notes.IsEmpty())
			return "No memory notes.";
		return "Memory notes: " + Join(notes, ", ");
	}
	String error;
	MemorySearchTool search_tool;
	ValueMap sargs;
	sargs.Add("query", Value(query));
	sargs.Add("max_results", Value(10));
	String result = search_tool.Execute(sargs, agent->config.workspace_dir);
	return result;
}

String AgentCli::CmdSkills(const Vector<String>&) {
	if(!agent)
		return "ERROR: no agent configured";
	Vector<SkillEntry> skills = SkillStore::List(agent->config.workspace_dir);
	if(skills.IsEmpty())
		return "No skills.";
	StringBuffer sb;
	for(int i = 0; i < skills.GetCount(); i++)
		sb << skills[i].name << (skills[i].description.IsEmpty() ? "" : " - " + skills[i].description) << "\n";
	return String(sb);
}

String AgentCli::CmdSkill(const Vector<String>& a) {
	if(!agent)
		return "ERROR: no agent configured";
	if(a.IsEmpty())
		return "Usage: /skill <name>";
	SkillEntry skill;
	if(!SkillStore::Get(agent->config.workspace_dir, a[0], skill))
		return "ERROR: skill not found: " + a[0];
	return skill.content;
}

String AgentCli::CmdSession(const Vector<String>& a) {
	if(!agent)
		return "ERROR: no agent configured";
	if(a.IsEmpty()) {
		String id = agent->config.session_id;
		return id.IsEmpty() ? "No session set." : "Session: " + id;
	}
	if(a[0] == "new") {
		if(a.GetCount() < 2)
			return "Usage: /session new <id>";
		agent->config.session_id = a[1];
		return "Session set to " + a[1] + " (a new one starts on the next task).";
	}
	if(!agent->ResumeSession(a[0]))
		return "ERROR: " + agent->session_error;
	return Format("Resumed session %s (%d messages).", a[0], agent->GetMessages().GetCount());
}

String AgentCli::CmdSessions(const Vector<String>&) {
	if(!agent)
		return "ERROR: no agent configured";
	Vector<String> ids = SessionStore::List(agent->config.workspace_dir);
	if(ids.IsEmpty())
		return "No stored sessions.";
	return "Sessions: " + Join(ids, ", ");
}

String AgentCli::CmdRewind(const Vector<String>& a) {
	if(!agent)
		return "ERROR: no agent configured";
	if(a.IsEmpty() || !CliIsNumber(a[0]))
		return "Usage: /rewind <n>";
	int n = ScanInt(a[0]);
	if(!agent->RewindSession(n))
		return "ERROR: " + agent->session_error;
	return Format("Rewound to %d messages.", agent->GetMessages().GetCount());
}

String AgentCli::CmdFork(const Vector<String>& a) {
	if(!agent)
		return "ERROR: no agent configured";
	if(a.IsEmpty())
		return "Usage: /fork <new-id>";
	if(!agent->ForkSession(a[0]))
		return "ERROR: " + agent->session_error;
	return "Forked to " + a[0] + ".";
}

String AgentCli::CmdExport(const Vector<String>& a) {
	if(!agent)
		return "ERROR: no agent configured";
	if(a.IsEmpty())
		return "Usage: /export <path.md>";
	if(!agent->ExportSession(a[0]))
		return "ERROR: " + agent->session_error;
	return "Exported to " + a[0] + ".";
}

String AgentCli::CmdUsage(const Vector<String>& a) {
	if(!agent)
		return "ERROR: no agent configured";
	if(a.GetCount() >= 2 && a[0] == "export") {
		agent->ExportUsage(a[1]);
		return "Usage report exported to " + a[1] + ".";
	}
	return agent->UsageReport();
}

String AgentCli::CmdCron(const Vector<String>& a) {
	if(!agent)
		return "ERROR: no agent configured";
	if(a.IsEmpty() || a[0] == "list") {
		CronListTool t;
		return t.Execute(ValueMap(), agent->config.workspace_dir);
	}
	if(a[0] == "run") {
		Vector<CronJob> executed = CronScheduler::RunDue(agent->config.workspace_dir, (int64)time(nullptr));
		return Format("Ran %d due job(s).", executed.GetCount());
	}
	if(a[0] == "delete") {
		if(a.GetCount() < 2)
			return "Usage: /cron delete <id>";
		CronDeleteTool t;
		ValueMap args;
		args.Add("id", a[1]);
		return t.Execute(args, agent->config.workspace_dir);
	}
	return "Usage: /cron list | run | delete <id>";
}

String AgentCli::CmdProfile(const Vector<String>& a) {
	if(!agent)
		return "ERROR: no agent configured";
	if(a.IsEmpty())
		return "Usage: /profile <name>";
	AgentProfile profile;
	if(!ProfileStore::Get(agent->config.workspace_dir, a[0], profile))
		return "ERROR: profile not found: " + a[0];
	ProfileStore::ApplyTo(profile, agent->config);
	return "Profile '" + a[0] + "' applied.";
}

String AgentCli::CmdProfiles(const Vector<String>&) {
	if(!agent)
		return "ERROR: no agent configured";
	Vector<String> names = ProfileStore::List(agent->config.workspace_dir);
	if(names.IsEmpty())
		return "No profiles.";
	return "Profiles: " + Join(names, ", ");
}

String AgentCli::CmdTools(const Vector<String>&) {
	if(!agent)
		return "ERROR: no agent configured";
	Vector<String> names;
	for(int i = 0; i < agent->tools.GetCount(); i++)
		if(agent->tools[i])
			names.Add(agent->tools[i]->GetName());
	return "Tools: " + Join(names, ", ");
}

String AgentCli::HandleLine(const String& line) {
	String trimmed = TrimBoth(line);
	if(model_menu) {
		if(trimmed == "/cancel") {
			model_menu = false;
			return last_output = "Model menu closed.";
		}
		if(trimmed.StartsWith("/"))
			model_menu = false;
		else
			return last_output = ModelMenuStep(trimmed);
	}
	if(trimmed.IsEmpty()) {
		if(auth_stage != 0)
			return last_output = AuthWizardStep(trimmed);
		return String();
	}
	if(auth_stage != 0) {
		if(trimmed == "/cancel") {
			auth_stage = 0;
			return last_output = "Auth setup cancelled.";
		}
		return last_output = AuthWizardStep(trimmed);
	}
	if(!trimmed.StartsWith("/")) {
		last_output = RunTask(trimmed);
		return last_output;
	}
	Vector<String> parts = Split(trimmed.Mid(1), ' ', true);
	String cmd = parts.IsEmpty() ? String() : parts[0];
	Vector<String> args;
	for(int i = 1; i < parts.GetCount(); i++)
		args.Add(parts[i]);
	if(cmd == "quit" || cmd == "exit") {
		should_quit = true;
		return last_output = "Bye.";
	}
	if(cmd == "help")
		return last_output = CmdHelp(args);
	if(cmd == "stats")
		return last_output = CmdStats(args);
	if(cmd == "todos")
		return last_output = CmdTodos(args);
	if(cmd == "memory")
		return last_output = CmdMemory(args);
	if(cmd == "skills")
		return last_output = CmdSkills(args);
	if(cmd == "skill")
		return last_output = CmdSkill(args);
	if(cmd == "new") {
		StartNewChat();
		return last_output = "New chat: a session starts with your next message.";
	}
	if(cmd == "session")
		return last_output = CmdSession(args);
	if(cmd == "sessions")
		return last_output = CmdSessions(args);
	if(cmd == "rewind")
		return last_output = CmdRewind(args);
	if(cmd == "fork")
		return last_output = CmdFork(args);
	if(cmd == "export")
		return last_output = CmdExport(args);
	if(cmd == "usage")
		return last_output = CmdUsage(args);
	if(cmd == "cron")
		return last_output = CmdCron(args);
	if(cmd == "profile")
		return last_output = CmdProfile(args);
	if(cmd == "profiles")
		return last_output = CmdProfiles(args);
	if(cmd == "tools")
		return last_output = CmdTools(args);
	if(cmd == "auth")
		return last_output = CmdAuth(args);
	if(cmd == "models")
		return last_output = CmdModels(args);
	if(cmd == "model")
		return last_output = CmdModel(args);
	if(cmd == "theme") {
		if(args.IsEmpty())
			return last_output = "Usage: /theme dark | light | none";
		if(!SetTheme(args[0]))
			return last_output = "Unknown theme '" + args[0] + "'. Themes: dark, light, none.";
		return last_output = "Theme set: " + ToLower(args[0]) + ".";
	}
	if(cmd == "show-thinking" || cmd == "hide-thinking") {
		show_thinking = (cmd == "show-thinking");
		return last_output = show_thinking ? "Thinking output shown (indented * lines)."
			: "Thinking output hidden.";
	}
	return last_output = "Unknown command: /" + cmd + " (try /help)";
}

END_UPP_NAMESPACE
