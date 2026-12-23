#ifndef _SweAgentTui_ConfigMenu_h_
#define _SweAgentTui_ConfigMenu_h_
#include <SweAgent/SweAgent.h>
#include "Popup.h"
#include "StartFlow.h"

namespace Upp {

// Noctium's configuration menus ('c' in the thread list; captures 150456 .. 150843).
// SweAgent settings are read and written through AuthStore (AgentConfig:
// endpoint, key reference, model_name, thinking_effort, mode); the settings
// SweAgent has no field for are in sweagenttui.json (TuiConfig).

// Values shown in [brackets].
String ReasoningEffortText(int thinking_effort); // "default", "low", "medium", "high"
bool   RequiresShellApproval(const AgentConfig& config); // AgentConfig::mode != "yolo"
String VendorText(const AgentConfig& config);    // "openrouter", ... or "custom"

PopupSpec LlmConfigSpec(const AgentConfig& config);
PopupSpec PreferencesSpec(const AgentConfig& config, const TuiConfig& tui);
PopupSpec SecuritySpec(const AgentConfig& config, const TuiConfig& tui);
PopupSpec ReasoningEffortSpec();
PopupSpec DefaultFocusSpec();
PopupSpec TextWrappingSpec();
// Noctium's yes/no question box (fill), focused on the current value.
PopupSpec QuestionSpec(const String& id, const String& question, bool current);
PopupSpec SummarizeQuestionSpec(const AgentConfig& config, bool current);

// Runs Configuration -> LLM config / Preferences / Security until Back or ESC.
// Every change is saved at once. `trace` receives "popup-id:choice" lines (never
// typed text). Returns true if any setting changed.
bool RunConfigMenu(PopupRunner run, Vector<String> *trace = nullptr);

// Applies a changed model or reasoning effort to the runtime's idle sessions that
// still follow the previous settings (same endpoint and the previous model, or the
// previous effort). Running sessions and those of another vendor keep theirs.
// Returns the number of sessions changed.
int ApplyConfigToSessions(AgentSessionRuntime& runtime, const AgentConfig& before, const AgentConfig& after);

bool RunConfigTests();

}

#endif
