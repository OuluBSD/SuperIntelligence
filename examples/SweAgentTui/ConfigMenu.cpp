#include "ConfigMenu.h"
#include "ThreadList.h"
#ifdef PLATFORM_POSIX
#include <sys/stat.h>
#endif

namespace Upp {

String ReasoningEffortText(int thinking_effort)
{
	// AgentConfig::thinking_effort; 0 sends no reasoning field (the model's default).
	switch(thinking_effort) {
	case 1:  return "low";
	case 2:  return "medium";
	case 3:  return "high";
	default: return "default";
	}
}

bool RequiresShellApproval(const AgentConfig& config)
{
	// mini-swe-agent's modes: "confirm" (and "human") ask before each command, "yolo" does not.
	return config.mode != "yolo";
}

static int ConfigVendor(const AgentConfig& config)
{
	return FindStartVendor(config.provider_endpoint);
}

// The vendor whose key file and model list the menus use; an unknown endpoint
// falls back to OpenRouter, the provider's default.
static int MenuVendor(const AgentConfig& config)
{
	int v = ConfigVendor(config);
	return v < 0 ? StartVendorCount() - 1 : v;
}

String VendorText(const AgentConfig& config)
{
	int v = ConfigVendor(config);
	return v < 0 ? String("custom") : ToLower(String(GetStartVendor(v).name));
}

static String OnOff(bool on) { return on ? "on" : "off"; }

static String Bracket(const String& label, const String& value)
{
	return label + " [" + value + "]";
}

PopupSpec LlmConfigSpec(const AgentConfig& config)
{
	// 150514.968: the key is never shown, only whether one is set.
	PopupSpec s;
	s.id = "llm-config";
	s.message = "LLM config:";
	s.rows << Bracket("Vendor", VendorText(config))
	       << Bracket("Model", config.model_name.IsEmpty() ? String("not set") : config.model_name)
	       << Bracket("API key", IsApiKeyConfigured(config) ? "set" : "not set")
	       << "Back";
	s.min_width = 28; // the captured box is 28 cells wide inside
	return s;
}

PopupSpec PreferencesSpec(const AgentConfig& config, const TuiConfig& tui)
{
	// 150656.116
	PopupSpec s;
	s.id = "preferences";
	s.message = "Preferences:";
	s.rows << Bracket("Summarize dialogue when continuing threads", OnOff(tui.summarize_on_continue))
	       << Bracket("Reasoning effort (low/medium/high)", ReasoningEffortText(config.thinking_effort))
	       << Bracket("Show reasoning in input pane while running", OnOff(tui.show_reasoning))
	       << Bracket("Auto-prompt workspace setup when entering a thread", OnOff(tui.auto_workspace_prompt))
	       << Bracket("Thread view default focus (input/history)", tui.default_focus == "history" ? "history" : "input")
	       << Bracket("Text wrapping in frames", tui.text_wrapping)
	       << Bracket("Show menu bar", OnOff(tui.menu_bar));
	// Themes with message panels can show the time under each user message.
	if(ActiveTheme().message_panels)
		s.rows << Bracket("Show message times", OnOff(tui.show_message_times));
	s.rows << "New user experience (help modals)"
	       << "Back";
	return s;
}

PopupSpec SecuritySpec(const AgentConfig& config, const TuiConfig& tui)
{
	// 150843.549
	PopupSpec s;
	s.id = "security";
	s.message = "Security:";
	s.rows << Bracket("Require approvals for running shell commands", OnOff(RequiresShellApproval(config)))
	       << Bracket("Enable audit logging (logs prompts/tool use)", OnOff(tui.audit_logging))
	       << "Back";
	s.min_width = 50; // the captured box is 50 cells wide inside, with [off] or [on]
	return s;
}

PopupSpec ReasoningEffortSpec()
{
	// 150807.093: the first row is focused, not the current value.
	PopupSpec s;
	s.id = "effort";
	s.message = "Reasoning effort:";
	s.rows << "Low" << "Medium (default)" << "High";
	s.min_width = 28;
	return s;
}

PopupSpec DefaultFocusSpec()
{
	PopupSpec s;
	s.id = "default-focus";
	s.message = "Thread view default focus:";
	s.rows << "Input" << "History";
	s.min_width = 28;
	return s;
}

PopupSpec TextWrappingSpec()
{
	PopupSpec s;
	s.id = "text-wrapping";
	s.message = "Text wrapping in frames:";
	s.rows << "Word" << "Character";
	s.min_width = 28;
	return s;
}

PopupSpec QuestionSpec(const String& id, const String& question, bool current)
{
	// 150741.436: the whole screen less two cells on each side, Yes/No at the
	// bottom, the current value focused.
	PopupSpec s;
	s.id = id;
	s.message = question;
	s.rows << "Yes" << "No";
	s.fill = true;
	s.focus = current ? 0 : 1;
	return s;
}

PopupSpec SummarizeQuestionSpec(const AgentConfig& config, bool current)
{
	return QuestionSpec("summarize", String("Summarize dialogue when continuing threads? (reduces costs for less "
	                    "precise replies from ") + GetStartVendor(MenuVendor(config)).name + ")", current);
}

struct ConfigMenuRun {
	PopupRunner     run;
	Vector<String> *trace = nullptr;
	AgentConfig     config;
	TuiConfig       tui;
	bool            changed = false;

	PopupResult Ask(const PopupSpec& spec) {
		PopupResult r = run(spec);
		if(trace) // never the input text
			trace->Add(spec.id + ":" + (r.choice < 0 ? String("esc") : AsString(r.choice)));
		return r;
	}
	PopupRunner Asker() { return [this](const PopupSpec& spec) { return Ask(spec); }; }
	void SaveConfig() {
		String error;
		if(AuthStore::SaveSettings(config, error)) changed = true;
		else Ask(ErrorSpec(error));
	}
	void SaveTui() {
		if(SaveTuiConfig(tui)) changed = true;
		else Ask(ErrorSpec("failed to write " + GetTuiConfigPath()));
	}
	void ChooseModel(int vendor) {
		String model;
		if(AskModel(Asker(), vendor, config.model_name, model) && model != config.model_name) {
			config.model_name = model;
			SaveConfig();
		}
	}
	void ChangeVendor() {
		int old = ConfigVendor(config);
		PopupResult r = Ask(VendorSpec(old));
		if(r.choice < 0 || r.choice == old)
			return;
		String error;
		if(HasVendorKey(r.choice)) {
			if(!UseVendorKey(config, r.choice, error)) { Ask(ErrorSpec(error)); return; }
		}
		else {
			String key = TrimBoth(Ask(KeySpec(r.choice)).input);
			if(key.IsEmpty())
				return; // no key, no change: a vendor without a key cannot answer
			if(!StoreVendorKey(config, r.choice, key, error)) { Ask(ErrorSpec(error)); return; }
		}
		changed = true;
		// The old vendor's model id rarely names a model of the new one.
		ChooseModel(r.choice);
	}
	void EnterKey() {
		int vendor = MenuVendor(config);
		String key = TrimBoth(Ask(KeySpec(vendor)).input);
		String error;
		if(key.IsEmpty())
			return;
		if(StoreVendorKey(config, vendor, key, error)) changed = true;
		else Ask(ErrorSpec(error));
	}
	void LlmConfig() {
		for(;;) {
			switch(Ask(LlmConfigSpec(config)).choice) {
			case 0: ChangeVendor(); break;
			case 1: ChooseModel(MenuVendor(config)); break;
			case 2: EnterKey(); break;
			default: return;
			}
		}
	}
	void Question(bool& value, const PopupSpec& spec) {
		PopupResult r = Ask(spec);
		if(r.choice < 0 || (r.choice == 0) == value)
			return;
		value = r.choice == 0;
		SaveTui();
	}
	void Preferences() {
		for(;;) {
			PopupResult r = Ask(PreferencesSpec(config, tui));
			// Row 6 is the menu bar everywhere; the message-panel themes carry one more row
			// behind it ("Show message times"), which shifts help-reset and Back by one.
			bool panels = ActiveTheme().message_panels;
			if(panels && r.choice == 7) {
				Question(tui.show_message_times, QuestionSpec("message-times", "Show the time under each message?",
				                                              tui.show_message_times));
				continue;
			}
			if(panels && r.choice > 7)
				r.choice--;
			if(r.choice == 6) {
				Question(tui.menu_bar, QuestionSpec("menu-bar", "Show the menu bar under the title?", tui.menu_bar));
				continue;
			}
			switch(r.choice) {
			case 0:
				Question(tui.summarize_on_continue, SummarizeQuestionSpec(config, tui.summarize_on_continue));
				break;
			case 1: {
				int choice = Ask(ReasoningEffortSpec()).choice;
				if(choice >= 0 && choice + 1 != config.thinking_effort) {
					config.thinking_effort = choice + 1;
					SaveConfig();
				}
				break;
			}
			case 2:
				Question(tui.show_reasoning, QuestionSpec("show-reasoning",
				         "Show reasoning in input pane while running?", tui.show_reasoning));
				break;
			case 3:
				Question(tui.auto_workspace_prompt, QuestionSpec("auto-workspace",
				         "Auto-prompt workspace setup when entering a thread?", tui.auto_workspace_prompt));
				break;
			case 4: {
				int choice = Ask(DefaultFocusSpec()).choice;
				String focus = choice == 1 ? "history" : "input";
				if(choice >= 0 && focus != tui.default_focus) {
					tui.default_focus = focus;
					SaveTui();
				}
				break;
			}
			case 5: {
				int choice = Ask(TextWrappingSpec()).choice;
				String wrapping = choice == 1 ? "character" : "word";
				if(choice >= 0 && wrapping != tui.text_wrapping) {
					tui.text_wrapping = wrapping;
					SaveTui();
				}
				break;
			}
			case 7:
				if(Ask(QuestionSpec("help-reset", "Show the help popups (new user experience) again?", false)).choice == 0 &&
				   tui.dismissed_help.GetCount()) {
					tui.dismissed_help.Clear();
					SaveTui();
				}
				break;
			default:
				return;
			}
		}
	}
	void Security() {
		for(;;) {
			switch(Ask(SecuritySpec(config, tui)).choice) {
			case 0:
				config.mode = RequiresShellApproval(config) ? "yolo" : "confirm";
				SaveConfig();
				break;
			case 1:
				tui.audit_logging = !tui.audit_logging;
				SaveTui();
				break;
			default:
				return;
			}
		}
	}
};

bool RunConfigMenu(PopupRunner run, Vector<String> *trace)
{
	ConfigMenuRun m;
	m.run = pick(run);
	m.trace = trace;
	String error;
	AuthStore::LoadSettings(m.config, error);
	m.tui = LoadTuiConfig();
	for(;;) {
		switch(m.Ask(ConfigurationSpec()).choice) {
		case 0: m.LlmConfig(); break;
		case 1: m.tui = LoadTuiConfig(); m.Preferences(); break;
		case 2: m.Security(); break;
		default: return m.changed;
		}
	}
}

int ApplyConfigToSessions(AgentSessionRuntime& runtime, const AgentConfig& before, const AgentConfig& after)
{
	int changed = 0;
	for(const AgentSessionInfo& info : runtime.List()) {
		if(info.status == "running" || info.status == "queued")
			continue;
		bool hit = false;
		String error;
		if(!after.model_name.IsEmpty() && after.model_name != before.model_name &&
		   info.provider_endpoint == after.provider_endpoint && info.model_name == before.model_name)
			hit |= runtime.SetModel(info.id, after.model_name, error);
		if(after.thinking_effort != before.thinking_effort && info.thinking_effort == before.thinking_effort)
			hit |= runtime.SetThinkingEffort(info.id, after.thinking_effort, error);
		changed += hit;
	}
	return changed;
}

// ---- --test-config ----

static bool ConfigExpect(bool condition, const char *message)
{
	if(!condition)
		Cerr() << "FAIL: " << message << "\n";
	return condition;
}

struct ScriptedAnswers {
	Vector<PopupResult> answers;
	Array<PopupSpec>    shown;
	int                 next = 0;
	ScriptedAnswers& Pick(int choice) { answers.Add().choice = choice; return *this; }
	ScriptedAnswers& Type(const String& text) { PopupResult& r = answers.Add(); r.choice = 0; r.input = text; return *this; }
	PopupRunner Runner() {
		return [this](const PopupSpec& spec) {
			shown.Add(spec);
			return next < answers.GetCount() ? answers[next++] : PopupResult();
		};
	}
	bool Done() const { return next == answers.GetCount(); }
};

static void ConfigSetTestEnv(const char *name, const String& value)
{
#ifdef PLATFORM_POSIX
	setenv(name, ~value, 1);
#else
	_putenv_s(name, ~value);
#endif
}

// The model ids of noctium's OpenRouter chooser (150536.201, 150620.467): the
// replay and this test use them as the fake ~/openrouter-models.txt.
static const char *CAPTURED_MODELS =
	"anthropic/claude-haiku-4.5\nanthropic/claude-sonnet-4.5\nanthropic/claude-sonnet-4.6\n"
	"anthropic/claude-opus-4.6\nanthropic/claude-opus-4.7\nanthropic/claude-fable-5\nanthropic/claude-fable-5.1\n"
	"anthropic/claude-opus-5\nanthropic/claude-sonnet-5\nanthropic/claude-opus-5.5\nanthropic/claude-sonnet-5.5\n"
	"anthropic/claude-haiku-5.5\nanthropic/claude-fable-5.2\ndeepseek/deepseek-r1\ndeepseek/deepseek-v3.2\n"
	"google/gemini-2.5-flash\ngoogle/gemini-2.5-flash-lite\ngoogle/gemini-2.5-pro\n"
	"google/gemini-3-flash-preview\ngoogle/gemini-3-pro-preview\ngoogle/gemini-3.1-flash-lite-preview\n"
	"google/gemini-3.1-pro-preview\ngoogle/gemini-3.1-pro-preview-customtools\ngoogle/gemini-3.5-flash\n"
	"google/gemini-3.5-flash-lite\ngoogle/gemini-3.6-flash\ngoogle/gemini-3.7-flash\ngoogle/gemini-3.8-flash\n"
	"google/gemini-4-argon\ngoogle/gemini-4-carbon\ngoogle/gemini-4-hydrogen\ngoogle/gemini-4-neon\n"
	"meta-llama/llama-3.3-70b-instruct\nmistralai/codestral-2508\nmistralai/mistral-large\n"
	"mistralai/mistral-medium-3.1\nmistralai/mistral-small-3.2-24b-instruct\nmoonshotai/kimi-k2-thinking\n"
	"moonshotai/kimi-k2.5\nopenai/gpt-5\nopenai/gpt-5-mini\nopenai/gpt-5-nano\nopenai/gpt-5.1\nopenai/gpt-5.2\n"
	"openai/gpt-5.2-pro\nopenai/gpt-oss-120b\nopenai/gpt-5.3-codex\nopenai/gpt-5.3-chat\nopenai/gpt-5.4\n"
	"openai/gpt-5.4-mini\nopenai/gpt-5.4-nano\nopenai/gpt-5.4-pro\nopenai/gpt-5.5\nopenai/gpt-5.5-pro\n"
	"openai/gpt-5.6-sol\nopenai/gpt-5.6-terra\nopenai/gpt-5.6-luna\nopenai/gpt-6-astra\nopenai/gpt-6.1-sol\n"
	"openai/gpt-6.1-terra\nopenai/gpt-6-luna\nopenai/gpt-6.2-astra\nopenai/gpt-6.2-sol\nperplexity/sonar\n"
	"perplexity/sonar-pro\nqwen/qwen3-235b-a22b\nx-ai/grok-3\nx-ai/grok-3-mini\nx-ai/grok-4\n";

static Rect At(const PopupSpec& spec, Size screen)
{
	Size box = PopupBoxCells(spec, screen);
	return RectC((screen.cx - box.cx) / 2, (screen.cy - box.cy) / 2, box.cx, box.cy);
}

bool RunConfigTests()
{
	// The geometry here pins noctium's captures (150514..150843); message-panel themes such as
	// kilo add a "Show message times" row to Preferences, checked separately below.
	SelectTheme("noctium");
	String home = AppendFileName(GetTempPath(), "sweagent_tui_config_" + SessionStore::GenerateId());
	RealizeDirectory(home);
	SetHomeDirectory(home);
	ConfigSetTestEnv("SWEAGENT_SETTINGS", AppendFileName(home, ".sweagent/settings.yaml"));
	bool ok = ConfigExpect(AuthStore::GetSettingsPath().StartsWith(home) && GetHomeDirectory() == home,
	                 "config test runs in a temporary HOME");
	if(!ok)
		return false;
	SetModelCatalogNetwork(false);
	const String fake_key = "sk-or-v1-FAKE-config-0123456789", fake_key2 = "sk-FAKE-openai-config-9876543210";
	SaveFile(AppendFileName(home, "openrouter-models.txt"), CAPTURED_MODELS);
	Vector<String> models = Split(CAPTURED_MODELS, '\n');
	const int OPENROUTER = 3, OPENAI = 2;

	// Defaults in an empty HOME: SweAgent's AgentConfig and TuiConfig values.
	{
		AgentConfig c;
		TuiConfig t = LoadTuiConfig();
		ok &= ConfigExpect(RequiresShellApproval(c) && t.audit_logging && !t.summarize_on_continue &&
		             t.default_focus == "input" && t.text_wrapping == "word" && !t.menu_bar && ReasoningEffortText(c.thinking_effort) == "default",
		             "defaults: approvals on (mode confirm), audit on, effort default, focus input, word wrap");
		RealizeDirectory(GetFileFolder(GetTuiConfigPath()));
		SaveFile(GetTuiConfigPath(), "{\"dismissed_help\":[\"threads\"]}");
		t = LoadTuiConfig();
		ok &= ConfigExpect(t.dismissed_help.GetCount() == 1 && t.audit_logging && t.default_focus == "input",
		             "a sweagenttui.json from before Task 44 keeps the defaults");
		SaveFile(AuthStore::GetSettingsPath(), "agent:\n  model_name: \"m/partial\"\n");
		String error;
		ok &= ConfigExpect(AuthStore::LoadSettings(c, error) && c.model_name == "m/partial" && c.mode == "confirm" &&
		             c.provider_endpoint == GetStartVendor(OPENROUTER).endpoint,
		             "a partial settings.yaml keeps the other defaults");
	}

	// The captured state: OpenRouter, openai/gpt-6.1-terra, a key, medium effort, approvals off.
	AgentConfig config;
	String error;
	AuthStore::LoadSettings(config, error);
	config.model_name = "openai/gpt-6.1-terra";
	config.thinking_effort = 2;
	config.mode = "yolo";
	ok &= ConfigExpect(StoreVendorKey(config, OPENROUTER, fake_key, error), "the fake key is stored");
	TuiConfig tui = LoadTuiConfig();

	// Rows and geometry at the captured 104x54 pane.
	Size pane(104, 54);
	ok &= ConfigExpect(At(ConfigurationSpec(), pane) == RectC(37, 23, 30, 8), "Configuration box at (37,23) 30x8");
	PopupSpec llm = LlmConfigSpec(config);
	ok &= ConfigExpect(Join(llm.rows, "|") == "Vendor [openrouter]|Model [openai/gpt-6.1-terra]|API key [set]|Back" &&
	             At(llm, pane) == RectC(37, 23, 30, 8), "LLM config rows and box as captured (150514)");
	PopupSpec chooser = ModelChooserSpec(OPENROUTER, models, config.model_name);
	ok &= ConfigExpect(chooser.message == "Choose a OpenRouter model:" && chooser.rows.GetCount() == 69 &&
	             chooser.rows[59] == "openai/gpt-6.1-terra*" && chooser.rows[0] == "anthropic/claude-haiku-4.5",
	             "model chooser rows: the captured list with the current model starred");
	ok &= ConfigExpect(At(chooser, pane) == RectC(30, 1, 43, 52), "model chooser box at (30,1) 43x52 (150536)");
	ok &= ConfigExpect(PopupBoxCells(chooser).cy == 69 + 4, "without a screen the chooser keeps its natural height");
	Vector<int> luna = FilterPopupRows(chooser.rows, "LUNA");
	ok &= ConfigExpect(luna.GetCount() == 2 && chooser.rows[luna[0]] == "openai/gpt-5.6-luna" &&
	             chooser.rows[luna[1]] == "openai/gpt-6-luna", "search filters case-insensitively");
	PopupSpec prefs = PreferencesSpec(config, tui);
	ok &= ConfigExpect(Join(prefs.rows, "|") ==
	             "Summarize dialogue when continuing threads [off]|Reasoning effort (low/medium/high) [medium]|"
	             "Show reasoning in input pane while running [off]|Auto-prompt workspace setup when entering a thread [off]|"
	             "Thread view default focus (input/history) [input]|Text wrapping in frames [word]|"
	             "Show menu bar [off]|New user experience (help modals)|Back" && At(prefs, pane) == RectC(23, 20, 58, 13),
	             "Preferences rows and box (the menu bar row since Seppo's batch, 150656 otherwise)");
	{
		// SI-TEST C4: Home and End jump to the first and the last row of a menu that does not scroll.
		PopupBox box(prefs);
		int start = box.FocusedRow();
		box.Key(K_END, 1);
		int end = box.FocusedRow();
		box.Key(K_HOME, 1);
		int home = box.FocusedRow();
		box.Key(K_DOWN, 1); box.Key(K_DOWN, 1); box.Key(K_END, 1); box.Key(K_DOWN, 1);
		int wrapped = box.FocusedRow();
		ok &= ConfigExpect(start == 0 && end == prefs.rows.GetCount() - 1 && home == 0 && wrapped == 0,
		             "Preferences: End focuses Back, Home the first row, Down from Back wraps to the first row");
		PopupBox chooser_box(chooser);
		chooser_box.Key(K_END, 1);
		int last = chooser_box.FocusedRow();
		chooser_box.Key(K_HOME, 1);
		ok &= ConfigExpect(last == chooser.rows.GetCount() - 1 && chooser_box.FocusedRow() == 0,
		             "the tall model chooser: End and Home still reach the last and the first model");
	}
	PopupSpec question = SummarizeQuestionSpec(config, false);
	Vector<String> qlines = PopupMessageLines(question, pane);
	ok &= ConfigExpect(At(question, pane) == RectC(2, 2, 100, 50) && question.focus == 1 && qlines.GetCount() == 2 &&
	             qlines[0].EndsWith("replies from OpenRout") && qlines[1] == "er)",
	             "summarize question fills the pane, wraps as captured and focuses the current No (150741)");
	ok &= ConfigExpect(At(ReasoningEffortSpec(), pane) == RectC(37, 23, 30, 7), "effort box at (37,23) 30x7 (150807)");
	PopupSpec security = SecuritySpec(config, tui);
	ok &= ConfigExpect(Join(security.rows, "|") == "Require approvals for running shell commands [off]|"
	             "Enable audit logging (logs prompts/tool use) [on]|Back" && At(security, pane) == RectC(26, 23, 52, 7),
	             "Security rows and box as captured (150843)");

	// The whole walk of the replay and more: every row changes its setting.
	ScriptedAnswers walk;
	walk.Pick(0)               // configuration: LLM config
	    .Pick(1).Pick(60)      // model: openai/gpt-6-luna
	    .Pick(3)               // back
	    .Pick(1)               // configuration: Preferences
	    .Pick(0).Pick(0)       // summarize: Yes
	    .Pick(1).Pick(2)       // effort: High
	    .Pick(2).Pick(0)       // show reasoning: Yes
	    .Pick(3).Pick(0)       // auto workspace: Yes
	    .Pick(4).Pick(1)       // default focus: History
	    .Pick(5).Pick(1)       // wrapping: Character
	    .Pick(6).Pick(0)       // menu bar: Yes
	    .Pick(7).Pick(0)       // help modals: Yes (show again)
	    .Pick(8)               // back
	    .Pick(2)               // configuration: Security
	    .Pick(0).Pick(1)       // toggle both
	    .Pick(2)               // back
	    .Pick(3);              // configuration: Back
	Vector<String> trace;
	bool changed = RunConfigMenu(walk.Runner(), &trace);
	ok &= ConfigExpect(changed && walk.Done() && Join(trace, " ") ==
	             "configuration:0 llm-config:1 model:60 llm-config:3 configuration:1 preferences:0 summarize:0 "
	             "preferences:1 effort:2 preferences:2 show-reasoning:0 preferences:3 auto-workspace:0 preferences:4 "
	             "default-focus:1 preferences:5 text-wrapping:1 preferences:6 menu-bar:0 preferences:7 "
	             "help-reset:0 preferences:8 "
	             "configuration:2 security:0 security:1 security:2 configuration:3",
	             "the walk visits every menu and row");
	if(walk.shown.GetCount() > 6) {
		ok &= ConfigExpect(walk.shown[3].rows[1] == "Model [openai/gpt-6-luna]" && walk.shown[3].focus == 0,
		             "LLM config shows the picked model, focus on the first row (150622)");
		ok &= ConfigExpect(walk.shown[6].fill && walk.shown[6].focus == 1, "summarize question starts on No");
	}
	AgentConfig stored;
	ok &= ConfigExpect(AuthStore::LoadSettings(stored, error) && stored.model_name == "openai/gpt-6-luna" &&
	             stored.thinking_effort == 3 && stored.mode == "confirm" &&
	             stored.api_key == "${file:~/openrouter-apikey.txt}",
	             "model, effort and approval mode are saved through AuthStore");
	tui = LoadTuiConfig();
	ok &= ConfigExpect(tui.summarize_on_continue && tui.show_reasoning && tui.auto_workspace_prompt &&
	             tui.default_focus == "history" && tui.text_wrapping == "character" && tui.menu_bar &&
	             !tui.audit_logging && tui.dismissed_help.IsEmpty(),
	             "preferences and audit logging are saved in sweagenttui.json");
	ok &= ConfigExpect(walk.shown.Top().id == "configuration", "Back from Security returns to Configuration");

	// Vendor change without a key: the key prompt, then the model step (no list: an input box).
	ScriptedAnswers vendor;
	vendor.Pick(0).Pick(0)      // configuration: LLM config; Vendor
	      .Pick(OPENAI)         // OpenAI (no key yet)
	      .Type(fake_key2)      // key
	      .Type("gpt-test-x")   // model id
	      .Pick(3).Pick(-1);    // back; ESC
	trace.Clear();
	RunConfigMenu(vendor.Runner(), &trace);
	ok &= ConfigExpect(Join(trace, " ") == "configuration:0 llm-config:0 vendor:2 key:0 model-input:0 llm-config:3 configuration:esc",
	             "a vendor without a key asks for one, then for a model");
	if(vendor.shown.GetCount() > 5)
		ok &= ConfigExpect(vendor.shown[3].masked && vendor.shown[3].message.Find("OpenAI API key") >= 0 &&
		             vendor.shown[5].rows[0] == "Vendor [openai]" && vendor.shown[5].rows[1] == "Model [gpt-test-x]",
		             "the key prompt is masked and LLM config shows the new vendor and model");
	ok &= ConfigExpect(AuthStore::LoadSettings(stored, error) && stored.provider_endpoint == GetStartVendor(OPENAI).endpoint &&
	             stored.api_key == "${file:~/openai-apikey.txt}" && stored.model_name == "gpt-test-x" &&
	             LoadFile(AppendFileName(home, "openai-apikey.txt")) == fake_key2 &&
	             LoadFile(AuthStore::GetSettingsPath()).Find(fake_key2) < 0,
	             "the new vendor's key file, reference, endpoint and model are saved; no key text in settings");
#ifdef PLATFORM_POSIX
	struct stat st;
	ok &= ConfigExpect(stat(AppendFileName(home, "openai-apikey.txt"), &st) == 0 && (st.st_mode & 0777) == 0600,
	             "the new key file is 0600");
#endif
	// Back to OpenRouter: its key exists, so no key prompt; ESC in the chooser keeps the model.
	ScriptedAnswers back;
	back.Pick(0).Pick(0).Pick(OPENROUTER).Pick(-1).Pick(-1).Pick(-1);
	trace.Clear();
	RunConfigMenu(back.Runner(), &trace);
	ok &= ConfigExpect(Join(trace, " ") == "configuration:0 llm-config:0 vendor:3 model:esc llm-config:esc configuration:esc" &&
	             AuthStore::LoadSettings(stored, error) && stored.provider_endpoint == GetStartVendor(OPENROUTER).endpoint &&
	             stored.api_key == "${file:~/openrouter-apikey.txt}" && stored.model_name == "gpt-test-x",
	             "a vendor with a stored key switches without a prompt; ESC keeps the model");
	// A vendor change cancelled at the key prompt changes nothing.
	DeleteFile(AppendFileName(home, "google-apikey.txt"));
	ScriptedAnswers cancel;
	cancel.Pick(0).Pick(0).Pick(1).Pick(-1).Pick(-1).Pick(-1);
	trace.Clear();
	RunConfigMenu(cancel.Runner(), &trace);
	ok &= ConfigExpect(Join(trace, " ") == "configuration:0 llm-config:0 vendor:1 key:esc llm-config:esc configuration:esc" &&
	             AuthStore::LoadSettings(stored, error) && stored.provider_endpoint == GetStartVendor(OPENROUTER).endpoint,
	             "ESC at the new vendor's key prompt keeps the old vendor");
	// API key row: re-enter the key, masked.
	ScriptedAnswers key;
	key.Pick(0).Pick(2).Type(fake_key + "-new").Pick(-1).Pick(-1);
	trace.Clear();
	RunConfigMenu(key.Runner(), &trace);
	ok &= ConfigExpect(Join(trace, " ") == "configuration:0 llm-config:2 key:0 llm-config:esc configuration:esc" &&
	             key.shown.GetCount() > 2 && key.shown[2].masked &&
	             LoadFile(AppendFileName(home, "openrouter-apikey.txt")) == fake_key + "-new",
	             "the API key row stores a new key through the key file");
	for(const String& line : trace)
		ok &= ConfigExpect(line.Find("FAKE") < 0, "traces never contain a key");
	ok &= ConfigExpect(LoadFile(AuthStore::GetSettingsPath()).Find("FAKE") < 0 && LoadFile(GetTuiConfigPath()).Find("FAKE") < 0,
	             "no key text in settings.yaml or sweagenttui.json");

	// Message-panel themes add the "Show message times" row behind the menu bar one; Back
	// slides down with it.
	{
		SelectTheme("kilo");
		AgentConfig kc;
		TuiConfig kt; // pristine values: the walk above left its marks in tui
		PopupSpec kprefs = PreferencesSpec(kc, kt);
		ok &= ConfigExpect(kprefs.rows.GetCount() == prefs.rows.GetCount() + 1 &&
		             kprefs.rows[6] == "Show menu bar [off]" && kprefs.rows[7] == "Show message times [off]" &&
		             At(kprefs, pane) == RectC(23, 20, 58, 14),
		             "message-panel themes insert Show message times behind the menu bar row");
		ScriptedAnswers kwalk;
		kwalk.Pick(1)         // configuration: Preferences
		     .Pick(7).Pick(0) // message times' yes/no question: Yes
		     .Pick(9)         // back (now row 9)
		     .Pick(3);        // configuration: Back
		trace.Clear();
		RunConfigMenu(kwalk.Runner(), &trace);
		ok &= ConfigExpect(Join(trace, " ") == "configuration:1 preferences:7 message-times:0 preferences:9 configuration:3" &&
		             LoadTuiConfig().show_message_times,
		             "the kilo row asks its question, saves the answer and leaves through the moved Back");
		SelectTheme("noctium");
	}

	// Applying a new model and effort to idle sessions that follow the old settings.
	{
		String work = AppendFileName(home, "work");
		RealizeDirectory(work);
		struct NoProvider : LlmProvider {
			bool ChatCompletion(const Vector<ChatMessage>&, const Vector<Tool*>&, const String&, ChatMessage&) override { return false; }
			bool ChatCompletion(const Vector<ChatMessage>&, const String&, String&) override { return false; }
			bool LoadApiKey() override { return true; }
			Vector<String> GetAllowedModels() override { return Vector<String>(); }
			void SetCancelToken(std::atomic<bool>*) override {}
		} provider;
		AgentSessionRuntime runtime(AppendFileName(work, "catalog.json"),
		                            [&](const AgentSessionInfo&) -> LlmProvider* { return &provider; },
		                            AgentSessionToolPolicy::NO_TOOLS);
		AgentConfig before;
		before.workspace_dir = work;
		before.provider_endpoint = GetStartVendor(OPENROUTER).endpoint;
		before.model_name = "old/model";
		before.thinking_effort = 0;
		AgentConfig other = before;
		other.provider_endpoint = GetStartVendor(OPENAI).endpoint;
		other.model_name = "openai-only";
		String follow, custom, foreign;
		AgentConfig custom_config = before;
		custom_config.model_name = "picked/by-hand";
		bool made = runtime.Create("follow", before, follow, error) && runtime.Create("custom", custom_config, custom, error) &&
		            runtime.Create("foreign", other, foreign, error);
		AgentConfig after = before;
		after.model_name = "new/model";
		after.thinking_effort = 3;
		int n = ApplyConfigToSessions(runtime, before, after);
		AgentSessionInfo a, b, c;
		runtime.GetInfo(follow, a); runtime.GetInfo(custom, b); runtime.GetInfo(foreign, c);
		ok &= ConfigExpect(made && n == 3 && a.model_name == "new/model" && a.thinking_effort == 3 &&
		             b.model_name == "picked/by-hand" && b.thinking_effort == 3 &&
		             c.model_name == "openai-only" && c.thinking_effort == 3,
		             "idle sessions following the old model get the new one; other vendors and hand-picked models keep theirs");
		runtime.Shutdown();
	}

	DeleteFolderDeep(home);
	if(ok)
		Cout() << "CONFIG_TEST_PASS\n";
	return ok;
}

}
