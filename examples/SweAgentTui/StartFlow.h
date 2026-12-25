#ifndef _SweAgentTui_StartFlow_h_
#define _SweAgentTui_StartFlow_h_
#include <SweAgent/SweAgent.h>
#include "Popup.h"

namespace Upp {

// An LLM vendor the start flow offers. All four are reached through SweAgent's
// OpenAI-compatible provider, so a vendor is an endpoint plus a key file.
struct StartVendor {
	const char *name;
	const char *endpoint;  // OpenAI-compatible chat/completions URL
	const char *host;      // recognizes the vendor in a configured endpoint
	const char *key_url;   // where the user obtains a key
	const char *key_file;  // ~/... file holding the key (the provider's key-file convention)
	const char *models_file; // ~/... model list (OpenAiCompatibleProvider::models_path convention)
};

int                StartVendorCount();
const StartVendor& GetStartVendor(int i);
int                FindStartVendor(const String& endpoint); // -1 if none matches

// Whether the runtime would find a key: the settings' api_key reference
// expands to a non-empty value, or (no reference) the provider's default key
// file is non-empty. The key itself is not kept.
bool IsApiKeyConfigured(const AgentConfig& config);

// Writes the key to the vendor's key file (mode 0600) and stores only the
// ${file:...} reference and the endpoint through AuthStore::SaveSettings.
bool StoreVendorKey(AgentConfig& config, int vendor, const String& key, String& error);
// Whether the vendor's key file holds a key (the key itself is not kept).
bool HasVendorKey(int vendor);
// HasVendorKey of every vendor (the ✓ of the provider picker).
Vector<bool> VendorKeys();
// Points the settings at a vendor whose key file already holds a key.
bool UseVendorKey(AgentConfig& config, int vendor, String& error);

// The vendor's model ids: its models file (OpenAiCompatibleProvider::GetAllowedModels;
// ~/openrouter-models.txt for OpenRouter), else, when network access is allowed,
// the vendor's /models list (AuthStore::FetchModelsJson). Tests and fake-provider
// replays turn the network off, so they read only the file.
Vector<String> LoadVendorModels(int vendor, String& error);
void           SetModelCatalogNetwork(bool allow);

// SweAgentTui's own settings, in sweagenttui.json next to the SweAgent settings
// (AuthStore::GetSettingsPath()). SweAgent settings (model, reasoning effort,
// approvals) stay in AuthStore; these are the ones SweAgent has no field for.
struct TuiConfig {
	Vector<String> dismissed_help;      // "Don't show again" help popups
	bool   summarize_on_continue = false; // stored only: the runtime has no summarizing yet
	bool   show_reasoning = false;        // input bar shows the turn's reasoning while running
	bool   auto_workspace_prompt = false; // opening an unlinked thread starts the 'w' flow
	String default_focus = "input";       // thread view focus on open: "input" or "history"
	String text_wrapping = "word";        // stored only: DocEdit always wraps at words
	bool   audit_logging = true;          // stored only: SweAgent has no audit log yet
	bool   show_message_times = false;    // the time under each user message (themes with message_panels)
	bool   menu_bar = false;              // the menu bar under the title (hidden by default, like kilo)

	void Jsonize(JsonIO& io) {
		io("dismissed_help", dismissed_help)("summarize_on_continue", summarize_on_continue)
		  ("show_reasoning", show_reasoning)("auto_workspace_prompt", auto_workspace_prompt)
		  ("default_focus", default_focus)("text_wrapping", text_wrapping)("audit_logging", audit_logging)
		  ("show_message_times", show_message_times)("menu_bar", menu_bar);
	}
};
String    GetTuiConfigPath();
TuiConfig LoadTuiConfig();
bool      SaveTuiConfig(const TuiConfig& config);
bool      IsHelpDismissed(const String& id);
bool      DismissHelp(const String& id);

// Popups shared by the start flow and the configuration menu.
PopupSpec VendorSpec(int current);
PopupSpec KeySpec(int vendor);
PopupSpec ModelChooserSpec(int vendor, const Vector<String>& models, const String& current);
PopupSpec ModelInputSpec(int vendor, const String& current);
PopupSpec ErrorSpec(const String& error);

// Asks for a model of `vendor`: the chooser over its model list, or an input box
// when there is no list. Returns false on ESC (or an empty input).
bool AskModel(PopupRunner ask, int vendor, const String& current, String& model);

enum StartFlowStep { SF_WELCOME, SF_VENDOR, SF_KEY, SF_REQUIRED, SF_MODEL, SF_HELP, SF_DONE, SF_QUIT };

// Runs welcome -> vendor -> key -> model -> help through `run`, which shows one
// popup and returns the user's answer. Steps for vendor and key are skipped when a
// key is already configured, the model step when a model is configured (ESC skips
// it; 'c' in the thread list sets it later), and the help popup once dismissed.
// Returns false if the user quit. `trace` receives "popup-id:choice" lines.
bool RunStartFlow(PopupRunner run, Vector<String> *trace = nullptr);

// Shows the flow on an empty full-screen backdrop with real popups.
bool RunStartFlowUi();

bool RunStartFlowTests();

}

#endif
