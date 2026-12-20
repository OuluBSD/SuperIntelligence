#include "StartFlow.h"
#include "Picker.h"
#ifdef PLATFORM_POSIX
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace Upp {

// Endpoints are the vendors' OpenAI-compatible chat/completions URLs, which is
// what SweAgent's OpenAiCompatibleProvider speaks. The OpenRouter key file is
// the provider's own default (OpenAiCompatibleProvider::api_key_path); the
// others follow the same ~/<vendor>-apikey.txt convention.
static const StartVendor s_vendors[] = {
	{ "Anthropic",  "https://api.anthropic.com/v1/chat/completions", "anthropic.com",
	  "https://console.anthropic.com/settings/keys", "~/anthropic-apikey.txt",
	  "~/anthropic-models.txt" },
	{ "Google",     "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions", "googleapis.com",
	  "https://aistudio.google.com/apikey", "~/google-apikey.txt",
	  "~/google-models.txt" },
	{ "OpenAI",     "https://api.openai.com/v1/chat/completions", "api.openai.com",
	  "https://platform.openai.com/api-keys", "~/openai-apikey.txt",
	  "~/openai-models.txt" },
	{ "OpenRouter", "https://openrouter.ai/api/v1/chat/completions", "openrouter.ai",
	  "https://openrouter.ai/keys", "~/openrouter-apikey.txt",
	  "~/openrouter-models.txt" },
};

int StartVendorCount() { return __countof(s_vendors); }

const StartVendor& GetStartVendor(int i) { return s_vendors[minmax(i, 0, StartVendorCount() - 1)]; }

int FindStartVendor(const String& endpoint)
{
	for(int i = 0; i < StartVendorCount(); i++)
		if(endpoint.Find(s_vendors[i].host) >= 0)
			return i;
	return -1;
}

bool IsApiKeyConfigured(const AgentConfig& config)
{
	if(!config.api_key.IsEmpty())
		return !ExpandValueRefs(config.api_key).IsEmpty();
	// No reference: the runtime's provider falls back to its default key file.
	OpenAiCompatibleProvider provider;
	return !ExpandValueRefs("${file:" + provider.api_key_path + "}").IsEmpty();
}

static bool WriteSecretFile(const String& path, const String& data)
{
	RealizeDirectory(GetFileFolder(path));
#ifdef PLATFORM_POSIX
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if(fd < 0)
		return false;
	bool ok = fchmod(fd, 0600) == 0 && write(fd, ~data, data.GetCount()) == data.GetCount();
	return close(fd) == 0 && ok;
#else
	return SaveFile(path, data);
#endif
}

bool StoreVendorKey(AgentConfig& config, int vendor, const String& key, String& error)
{
	error.Clear();
	if(vendor < 0 || vendor >= StartVendorCount() || key.IsEmpty()) {
		error = "no vendor or key";
		return false;
	}
	const StartVendor& v = s_vendors[vendor];
	if(!WriteSecretFile(ExpandHomePath(v.key_file), key)) {
		error = String("failed to write ") + v.key_file;
		return false;
	}
	config.api_key = String("${file:") + v.key_file + "}";
	config.provider_endpoint = v.endpoint;
	return AuthStore::SaveSettings(config, error);
}

Vector<bool> VendorKeys()
{
	Vector<bool> keys;
	for(int i = 0; i < StartVendorCount(); i++)
		keys.Add(HasVendorKey(i));
	return keys;
}

bool HasVendorKey(int vendor)
{
	if(vendor < 0 || vendor >= StartVendorCount())
		return false;
	return !ExpandValueRefs(String("${file:") + s_vendors[vendor].key_file + "}").IsEmpty();
}

bool UseVendorKey(AgentConfig& config, int vendor, String& error)
{
	if(!HasVendorKey(vendor)) {
		error = "no key stored for this vendor";
		return false;
	}
	config.api_key = String("${file:") + s_vendors[vendor].key_file + "}";
	config.provider_endpoint = s_vendors[vendor].endpoint;
	return AuthStore::SaveSettings(config, error);
}

static bool s_model_network = true;

void SetModelCatalogNetwork(bool allow) { s_model_network = allow; }

Vector<String> LoadVendorModels(int vendor, String& error)
{
	error.Clear();
	const StartVendor& v = GetStartVendor(vendor);
	OpenAiCompatibleProvider provider;
	provider.models_path = v.models_file;
	Vector<String> models = provider.GetAllowedModels();
	if(models.IsEmpty() && s_model_network) {
		String json = AuthStore::FetchModelsJson(AuthStore::ModelsUrl(v.endpoint), error);
		if(error.IsEmpty())
			models = AuthStore::ParseModelsList(json, error);
	}
	return models;
}

String GetTuiConfigPath()
{
	return AppendFileName(GetFileFolder(AuthStore::GetSettingsPath()), "sweagenttui.json");
}

TuiConfig LoadTuiConfig()
{
	TuiConfig config;
	if(FileExists(GetTuiConfigPath()))
		LoadFromJsonFile(config, GetTuiConfigPath());
	return config;
}

bool SaveTuiConfig(const TuiConfig& config)
{
	RealizeDirectory(GetFileFolder(GetTuiConfigPath()));
	return StoreAsJsonFile(const_cast<TuiConfig&>(config), GetTuiConfigPath(), true);
}

bool IsHelpDismissed(const String& id)
{
	return FindIndex(LoadTuiConfig().dismissed_help, id) >= 0;
}

bool DismissHelp(const String& id)
{
	TuiConfig config = LoadTuiConfig();
	if(FindIndex(config.dismissed_help, id) < 0)
		config.dismissed_help.Add(id);
	return SaveTuiConfig(config);
}

static PopupSpec WelcomeSpec()
{
	PopupSpec s;
	s.id = "welcome";
	s.message = "Welcome to SweAgent.\n\n"
	            "Before you can use SweAgent, you need to configure an LLM vendor/model and API key.";
	s.rows << "Continue" << "Quit";
	return s;
}

PopupSpec VendorSpec(int current)
{
	PopupSpec s;
	s.id = "vendor";
	s.message = "Choose an LLM vendor:";
	for(int i = 0; i < StartVendorCount(); i++)
		s.rows.Add(String(s_vendors[i].name) + (i == current ? "*" : ""));
	s.min_width = 28; // the captured vendor box is 28 cells wide inside
	return s;
}

PopupSpec KeySpec(int vendor)
{
	const StartVendor& v = GetStartVendor(vendor);
	PopupSpec s;
	s.id = "key";
	s.message = String("Please visit ") + v.key_url + " to obtain an API key.\n" +
	            "Enter your " + v.name + " API key (ESC to cancel):";
	s.input = true;
	s.masked = true;
	return s;
}

static PopupSpec RequiredSpec()
{
	PopupSpec s;
	s.id = "required";
	s.message = "An API key is required to continue.";
	s.rows << "Enter API key" << "Change vendor" << "Quit";
	return s;
}

PopupSpec ErrorSpec(const String& error)
{
	PopupSpec s;
	s.id = "error";
	s.message = "Could not save the settings:\n" + error;
	s.rows << "OK";
	return s;
}

PopupSpec ModelChooserSpec(int vendor, const Vector<String>& models, const String& current)
{
	// Noctium's tall chooser (150536.201): "a OpenRouter" as captured, a * on the
	// current model, the first row focused. Typing filters the list.
	PopupSpec s;
	s.id = "model";
	s.message = String("Choose a ") + GetStartVendor(vendor).name + " model:";
	for(const String& m : models)
		s.rows.Add(m == current ? m + "*" : m);
	s.tall = true;
	s.search = true;
	return s;
}

PopupSpec ModelInputSpec(int vendor, const String& current)
{
	PopupSpec s;
	s.id = "model-input";
	s.message = String("No ") + GetStartVendor(vendor).name + " model list was found.\n"
	            "Enter a model id (ESC to cancel):";
	s.input = true;
	s.masked = false;
	s.initial = current;
	return s;
}

bool AskModel(PopupRunner ask, int vendor, const String& current, String& model)
{
	String error;
	Vector<String> models = LoadVendorModels(vendor, error);
	if(models.IsEmpty()) {
		PopupResult r = ask(ModelInputSpec(vendor, current));
		model = TrimBoth(r.input);
		return r.choice >= 0 && !model.IsEmpty();
	}
	PopupResult r = ask(ModelChooserSpec(vendor, models, current));
	if(r.choice < 0 || r.choice >= models.GetCount())
		return false;
	model = models[r.choice];
	return true;
}

static const char *THREADS_HELP = "threads";

static PopupSpec HelpSpec()
{
	// The thread list's keys, as in the noctium capture (144951.240).
	PopupSpec s;
	s.id = "help";
	s.message = "Threads are saved conversations.\n"
	            "\n"
	            "To get started:\n"
	            "- Press 'n' to create your first thread\n"
	            "- Press Enter to open it\n"
	            "\n"
	            "Other:\n"
	            "- Press 'c' for configuration\n"
	            "- Press ESC to quit";
	s.rows << "OK" << "Don't show again";
	return s;
}

bool RunStartFlow(PopupRunner run, Vector<String> *trace)
{
	AgentConfig config;
	String error;
	AuthStore::LoadSettings(config, error);
	auto ask = [&](const PopupSpec& spec) {
		PopupResult r = run(spec);
		if(trace) // never the input text
			trace->Add(spec.id + ":" + (r.choice < 0 ? String("esc") : AsString(r.choice)));
		return r;
	};
	int step = IsApiKeyConfigured(config) ? SF_MODEL : SF_WELCOME;
	int vendor = -1;
	for(;;) {
		PopupResult r;
		switch(step) {
		case SF_WELCOME:
			r = ask(WelcomeSpec());
			step = r.choice == 0 ? SF_VENDOR : SF_QUIT;
			break;
		case SF_VENDOR:
			r = ask(VendorSpec(FindStartVendor(config.provider_endpoint)));
			if(r.choice < 0)
				step = SF_WELCOME;
			else {
				vendor = r.choice;
				step = SF_KEY;
			}
			break;
		case SF_KEY: {
			r = ask(KeySpec(vendor));
			String key = TrimBoth(r.input);
			if(r.choice < 0 || key.IsEmpty())
				step = SF_REQUIRED;
			else if(StoreVendorKey(config, vendor, key, error))
				step = SF_MODEL;
			else {
				ask(ErrorSpec(error));
				step = SF_REQUIRED;
			}
			break;
		}
		case SF_REQUIRED:
			r = ask(RequiredSpec());
			step = r.choice == 1 ? SF_VENDOR : r.choice == 2 ? SF_QUIT : SF_KEY;
			break;
		case SF_MODEL: {
			step = SF_HELP;
			if(!config.model_name.IsEmpty())
				break;
			int v = FindStartVendor(config.provider_endpoint);
			String model;
			if(AskModel(ask, v < 0 ? StartVendorCount() - 1 : v, config.model_name, model)) {
				config.model_name = model;
				if(!AuthStore::SaveSettings(config, error))
					ask(ErrorSpec(error));
			}
			break;
		}
		case SF_HELP:
			if(!IsHelpDismissed(THREADS_HELP)) {
				r = ask(HelpSpec());
				if(r.choice == 1)
					DismissHelp(THREADS_HELP);
			}
			return true;
		default:
			return false;
		}
	}
}

bool RunStartFlowUi()
{
	PopupBackdrop backdrop;
	backdrop.Open();
	// Themes with picker_panels show the vendor and model choosers as pickers.
	bool ok = RunStartFlow([](const PopupSpec& spec) {
		return RunPopupOrPicker(spec, [](const PopupSpec& s) { return RunPopup(s); }, VendorKeys());
	});
	backdrop.Close();
	return ok;
}

// ---- --test-start-flow ----

static bool StartExpect(bool condition, const char *message)
{
	if(!condition)
		Cerr() << "FAIL: " << message << "\n";
	return condition;
}

struct ScriptedPopups {
	Vector<PopupResult> answers;
	Array<PopupSpec>    shown;
	int                 next = 0;

	ScriptedPopups& Pick(int choice) { answers.Add().choice = choice; return *this; }
	ScriptedPopups& Type(const String& text) { PopupResult& r = answers.Add(); r.choice = 0; r.input = text; return *this; }
	PopupRunner Runner() {
		return [this](const PopupSpec& spec) {
			shown.Add(spec);
			return next < answers.GetCount() ? answers[next++] : PopupResult();
		};
	}
};

static Point CenteredCell(const PopupSpec& spec, Size screen)
{
	Size box = PopupBoxCells(spec);
	return Point((screen.cx - box.cx) / 2, (screen.cy - box.cy) / 2);
}

static void StartSetTestEnv(const char *name, const String& value)
{
#ifdef PLATFORM_POSIX
	setenv(name, ~value, 1);
#else
	_putenv_s(name, ~value);
#endif
}

bool RunStartFlowTests()
{
	String home = AppendFileName(GetTempPath(), "sweagent_tui_start_" + SessionStore::GenerateId());
	RealizeDirectory(home);
	SetHomeDirectory(home);
	StartSetTestEnv("SWEAGENT_SETTINGS", AppendFileName(home, ".sweagent/settings.yaml"));
	bool ok = StartExpect(AuthStore::GetSettingsPath().StartsWith(home) && GetHomeDirectory() == home,
	                 "start-flow test runs in a temporary HOME");
	if(!ok)
		return false;
	const String fake_key = "sk-test-FAKE-0123456789abcdef";
	SetModelCatalogNetwork(false); // model lists come only from the fake models file
	SaveFile(AppendFileName(home, "openai-models.txt"), "gpt-test-a\ngpt-test-b\n");

	// Geometry at the captured 104x54 pane: these boxes match the captures cell for cell.
	Size pane(104, 54);
	ok &= StartExpect(PopupBoxCells(KeySpec(3)) == Size(63, 5) && CenteredCell(KeySpec(3), pane) == Point(20, 24),
	             "OpenRouter key box is 63x5 at (20,24)");
	ok &= StartExpect(PopupBoxCells(KeySpec(2)) == Size(73, 5) && CenteredCell(KeySpec(2), pane) == Point(15, 24),
	             "OpenAI key box is 73x5 at (15,24)");
	ok &= StartExpect(PopupBoxCells(VendorSpec(3)) == Size(30, 8) && CenteredCell(VendorSpec(3), pane) == Point(37, 23),
	             "vendor box is 30x8 at (37,23)");
	ok &= StartExpect(PopupBoxCells(RequiredSpec()) == Size(37, 7) && CenteredCell(RequiredSpec(), pane) == Point(33, 23),
	             "key-required box is 37x7 at (33,23)");
	ok &= StartExpect(PopupBoxCells(WelcomeSpec()).cy == 8 && PopupBoxCells(HelpSpec()).cy == 14,
	             "welcome and help boxes have the captured heights");

	AgentConfig config;
	ok &= StartExpect(!IsApiKeyConfigured(config), "an empty HOME has no key");

	// First start: detours through ESC, an empty key, the key-required dialog and a vendor change.
	ScriptedPopups first;
	first.Pick(0)            // welcome: Continue
	     .Pick(3)            // vendor: OpenRouter
	     .Pick(-1)           // key: ESC
	     .Pick(1)            // required: Change vendor
	     .Pick(2)            // vendor: OpenAI
	     .Type("   ")        // key: empty after trimming
	     .Pick(0)            // required: Enter API key
	     .Type(fake_key)     // key
	     .Pick(1)            // model: gpt-test-b
	     .Pick(0);           // help: OK
	Vector<String> trace;
	bool started = RunStartFlow(first.Runner(), &trace);
	ok &= StartExpect(started && Join(trace, " ") ==
	             "welcome:0 vendor:3 key:esc required:1 vendor:2 key:0 required:0 key:0 model:1 help:0",
	             "first start walks welcome, vendor, key, key-required, model and help");
	if(first.shown.GetCount() >= 9) {
		ok &= StartExpect(first.shown[8].message == "Choose a OpenAI model:" && first.shown[8].tall &&
		             first.shown[8].search && first.shown[8].rows.GetCount() == 2 &&
		             first.shown[8].rows[0] == "gpt-test-a", "the model step lists the vendor's models file");
		ok &= StartExpect(first.shown[1].rows[3] == "OpenRouter*" && first.shown[1].rows[2] == "OpenAI",
		             "the configured vendor carries the * marker");
		ok &= StartExpect(first.shown[2].message.Find("https://openrouter.ai/keys") >= 0 &&
		             first.shown[2].message.Find("Enter your OpenRouter API key (ESC to cancel):") >= 0,
		             "OpenRouter key prompt shows its key link");
		ok &= StartExpect(first.shown[7].message.Find("https://platform.openai.com/api-keys") >= 0 &&
		             first.shown[7].input && first.shown[7].masked,
		             "OpenAI key prompt shows its link and masks the input");
	}
	for(const String& line : trace)
		ok &= StartExpect(line.Find(fake_key) < 0, "the trace never contains the key");

	String settings = LoadFile(AuthStore::GetSettingsPath());
	String key_path = AppendFileName(home, "openai-apikey.txt");
	ok &= StartExpect(LoadFile(key_path) == fake_key, "key is written to the vendor key file");
	ok &= StartExpect(settings.Find(fake_key) < 0, "settings file holds no key text");
#ifdef PLATFORM_POSIX
	struct stat st;
	ok &= StartExpect(stat(key_path, &st) == 0 && (st.st_mode & 0777) == 0600, "key file mode is 0600");
#endif
	AgentConfig stored;
	String error;
	ok &= StartExpect(AuthStore::LoadSettings(stored, error) &&
	             stored.api_key == "${file:~/openai-apikey.txt}" &&
	             stored.provider_endpoint == GetStartVendor(2).endpoint &&
	             stored.model_name == "gpt-test-b" &&
	             IsApiKeyConfigured(stored),
	             "AuthStore settings carry the key reference, the vendor endpoint and the model");

	// Second start: a key exists, so only the help popup shows; dismiss it for good.
	ScriptedPopups second;
	second.Pick(1);
	trace.Clear();
	ok &= StartExpect(RunStartFlow(second.Runner(), &trace) && Join(trace, " ") == "help:1" &&
	             IsHelpDismissed("threads") && FileExists(GetTuiConfigPath()),
	             "configured start shows only help; Don't show again is saved");

	// Third start: nothing to show.
	ScriptedPopups third;
	trace.Clear();
	ok &= StartExpect(RunStartFlow(third.Runner(), &trace) && trace.IsEmpty(), "dismissed help is not shown again");

	// A key but no model and no model list: the model step asks for an id; ESC skips it.
	stored.model_name.Clear();
	AuthStore::SaveSettings(stored, error);
	DeleteFile(AppendFileName(home, "openai-models.txt"));
	ScriptedPopups no_model;
	no_model.Pick(-1);
	trace.Clear();
	ok &= StartExpect(RunStartFlow(no_model.Runner(), &trace) && Join(trace, " ") == "model-input:esc",
	             "without a model list the model step is an input box, and ESC skips it");
	ScriptedPopups typed_model;
	typed_model.Type("  vendor/typed-model ");
	trace.Clear();
	ok &= StartExpect(RunStartFlow(typed_model.Runner(), &trace) && Join(trace, " ") == "model-input:0" &&
	             AuthStore::LoadSettings(stored, error) && stored.model_name == "vendor/typed-model",
	             "a typed model id is trimmed and saved");

	// Without a key: Quit and ESC on the welcome popup both end the flow.
	DeleteFile(AuthStore::GetSettingsPath());
	DeleteFile(key_path);
	ScriptedPopups quit;
	quit.Pick(1);
	trace.Clear();
	ok &= StartExpect(!RunStartFlow(quit.Runner(), &trace) && Join(trace, " ") == "welcome:1", "Quit ends the flow");
	ScriptedPopups esc;
	esc.Pick(-1);
	trace.Clear();
	ok &= StartExpect(!RunStartFlow(esc.Runner(), &trace) && Join(trace, " ") == "welcome:esc", "ESC on welcome ends the flow");
	ScriptedPopups required_quit;
	required_quit.Pick(0).Pick(0).Pick(-1).Pick(2);
	trace.Clear();
	ok &= StartExpect(!RunStartFlow(required_quit.Runner(), &trace) &&
	             Join(trace, " ") == "welcome:0 vendor:0 key:esc required:2" &&
	             !FileExists(AuthStore::GetSettingsPath()),
	             "Quit in the key-required dialog stores nothing");

	DeleteFolderDeep(home);
	if(ok)
		Cout() << "START_FLOW_TEST_PASS\n";
	return ok;
}

}
