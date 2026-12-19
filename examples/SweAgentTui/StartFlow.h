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

// "Don't show again" flags for single-use help popups, kept in the SweAgent
// settings folder (next to AuthStore::GetSettingsPath()).
String GetTuiConfigPath();
bool   IsHelpDismissed(const String& id);
bool   DismissHelp(const String& id);

enum StartFlowStep { SF_WELCOME, SF_VENDOR, SF_KEY, SF_REQUIRED, SF_HELP, SF_DONE, SF_QUIT };

// Runs welcome -> vendor -> key -> help through `run`, which shows one popup
// and returns the user's answer. Steps for vendor and key are skipped when a
// key is already configured; the help popup is skipped once dismissed.
// Returns false if the user quit. `trace` receives "popup-id:choice" lines.
bool RunStartFlow(PopupRunner run, Vector<String> *trace = nullptr);

// Shows the flow on an empty full-screen backdrop with real popups.
bool RunStartFlowUi();

bool RunStartFlowTests();

}

#endif
