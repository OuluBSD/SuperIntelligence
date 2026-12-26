#ifndef _SweAgent_MemoryTool_h_
#define _SweAgent_MemoryTool_h_

// Native wiring to the Plans memory store (BazaarCore Manager package, Seppo's
// 2026-12-25 plan). A session sees two scopes: personal memory (<root>/user-memory)
// and the focused project's memory (<root>/<org>/<repo>/memory); the personal scope
// can be excluded with SWEAGENT_MEMORY_NO_PERSONAL=1, AgentConfig.hide_personal_memory
// (pushed via SetSessionContext), or per-tool SetIncludePersonal.
// Every write funnels through the guarded MemorySet path -- interval + questionnaire
// guards apply identically to agents and humans; erasure stays unguarded upstream.

class SweMemoryStore {
public:
	// Root of the Plans repositories ("", never hardcoded when manager config
	// is absent). Honors SWEAGENT_PLANS_ROOT and SetRootOverride so tests run
	// against an isolated root instead of the live one.
	static String PlansRoot();
	static void   SetRootOverride(const String& dir);

	static String PersonalDir();                            // <root>/user-memory or ""
	static String ProjectSlugForWorkspace(const String& ws); // registered slug or ""
	static String ProjectDirForWorkspace(const String& ws); // resolved slug dir or ""
	// A thread's project tag ("#name" or bare name): the registered slug it names, or "".
	static String ProjectSlugForTag(const String& tag);
	// The memory directory of a registered slug, or "".
	static String ProjectDirForSlug(const String& slug);
	static bool   PersonalExcluded();                       // env toggle

	// Idempotent one-time import of legacy <ws>/.sweagent/memory/*.md notes into
	// the best-resolved scope; at most once per workspace per process.
	static int ImportLegacyNotes(const String& workspace_dir);

	// Record names visible to the session (personal unless excluded, plus the
	// focused project -- project_tag wins over the workspace heuristic), sorted.
	static Vector<String> ListNotes(const String& workspace_dir, const String& project_tag = String());

	static String SanitizeTitle(const String& title);

	// Test-only guard bypass for the sandbox observer's dual-run mode. When on,
	// memory_save writes through a raw load/mutate/save path that skips
	// EvaluateMemoryEdit, so guards never refuse. Honored from SWEAGENT_MEMORY_BYPASS
	// (1/true/yes/on) and overridable in-process with SetGuardsBypass; never set
	// from normal builds -- there is no UI or config surface for it.
	static void SetGuardsBypass(bool on);
	static bool GuardsBypass();

	struct NoteHit : Moveable<NoteHit> {
		String title;
		String scope;   // "personal" or the project slug
		int    score = 0;
		Vector<String> snippets;
	};
	// project_tag (when it names a registered project) takes precedence over
	// the workspace heuristic for the project scope; pass "" for workspace-only.
	static Vector<NoteHit> SearchScopes(const String& workspace_dir, const String& query,
	                                    const String& topic, int max_hits, bool include_personal,
	                                    const String& project_tag = String());
};

class MemorySaveTool : public Tool {
public:
	virtual String GetName() const override { return "memory_save"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
	// Per-session personal-scope toggle; defaults to the environment setting.
	void SetIncludePersonal(bool v) { include_personal = v; }
	bool include_personal = true;
	// Dispatch-time session context: the thread's project tag wins over the
	// workspace heuristic when it names a registered project, and hide_personal
	// excludes the personal scope like SWEAGENT_MEMORY_NO_PERSONAL does.
	void SetSessionContext(const ToolSessionContext& ctx) override { session_ctx = ctx; }
	ToolSessionContext session_ctx;
};

class MemorySearchTool : public Tool {
public:
	virtual String GetName() const override { return "memory_search"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
	void SetIncludePersonal(bool v) { include_personal = v; }
	bool include_personal = true;
	void SetSessionContext(const ToolSessionContext& ctx) override { session_ctx = ctx; }
	ToolSessionContext session_ctx;
};

#endif