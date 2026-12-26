#ifndef _SweAgent_PromptStore_h_
#define _SweAgent_PromptStore_h_

// System prompt resolution (Seppo, 2026-12-25 plan): the compiled fallback below
// yields to <plans-root>/agent/system-prompt.md (repository default, editable per
// machine) which yields to ~/.sweagent/system-prompt.txt (local override). The
// plans root comes from the manager configuration, never from hardcoded paths.

class PromptStore {
public:
	// The compiled-in fallback prompt, used when neither file exists.
	static String DefaultPrompt();

	// Highest-precedence source that exists; "" inputs mean "use defaults".
	static String Load(const String& workspace_dir = String());

	// File locations, exposed for diagnostics and the future editor flows.
	static String LocalOverridePath();   // ~/.sweagent/system-prompt.txt
	static String RepoPromptPath();      // <plans-root>/agent/system-prompt.md
};

#endif