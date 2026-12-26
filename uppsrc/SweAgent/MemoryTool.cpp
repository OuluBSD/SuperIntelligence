#include "SweAgent.h"
#include "MemoryTool.h"

#include <Manager/Manager.h>

NAMESPACE_UPP

static ValueMap MemStringParam(const String& description) {
	ValueMap p;
	p.Add("type", "string");
	p.Add("description", description);
	return p;
}

static ValueMap MemNumberParam(const String& description) {
	ValueMap p;
	p.Add("type", "number");
	p.Add("description", description);
	return p;
}

static ValueMap MemToolJsonSchema(const ValueMap& properties, const ValueArray& required) {
	ValueMap schema;
	schema.Add("type", "object");
	schema.Add("properties", properties);
	schema.Add("required", required);
	return schema;
}

static String ExpandHome(String path) {
	if(path == "~")
		return GetHomeDirectory();
	if(path.StartsWith("~/"))
		return AppendFileName(GetHomeDirectory(), path.Mid(2));
	return NormalizePath(path);
}

// Comma-separated list -> trimmed non-empty entries ("a, b ,,c" -> a,b,c).
static Vector<String> SplitTopicList(const String& text) {
	Vector<String> topics;
	int start = 0;
	for(int i = 0; i <= text.GetCount(); i++) {
		if(i < text.GetCount() && text[i] != ',')
			continue;
		String t = TrimBoth(text.Mid(start, i - start));
		if(!t.IsEmpty())
			topics.Add(t);
		start = i + 1;
	}
	return topics;
}

// Test-only guard bypass (-1 undecided; 0/1 explicit in-process override).
// The observer dual-run mode sets this (or SWEAGENT_MEMORY_BYPASS) to run the
// same scenarios with guards off; production builds never enable it.
static int g_guards_bypass = -1;

void SweMemoryStore::SetGuardsBypass(bool on) {
	g_guards_bypass = on ? 1 : 0;
}

bool SweMemoryStore::GuardsBypass() {
	if(g_guards_bypass >= 0)
		return g_guards_bypass != 0;
	String v = ToLower(TrimBoth(GetEnv("SWEAGENT_MEMORY_BYPASS")));
	return v == "1" || v == "true" || v == "yes" || v == "on";
}

// Observer-only write path: the record semantics of MemorySet minus
// EvaluateMemoryEdit, so refusals cannot happen. The duplication is deliberate
// and test-only -- the guarded MemorySet stays the single production writer.
static MemoryWriteResult MemorySetGuardless(const String& dir, const String& name,
                                            const String& text, const String& author, int now,
                                            const Vector<String>* topics) {
	MemoryWriteResult r;
	if(name.IsEmpty()) {
		r.error = "empty record name";
		return r;
	}
	String path = AppendFileName(dir, MemoryFileName(name));
	bool exists = FileExists(path);
	MemoryRecord rec;
	if(exists && !MemoryLoadRecord(rec, path)) {
		r.error = Format("cannot read existing record: %s", path);
		return r;
	}
	if(!DirectoryExists(dir) && !RealizeDirectory(dir)) {
		r.error = Format("cannot create %s", dir);
		return r;
	}
	if(!exists) {
		rec.name = name;
		rec.created = now;
		r.created = true;
	}
	rec.text = text;
	rec.modified = now;
	rec.author = author;
	if(topics) {
		Vector<String> clean;
		for(int i = 0; i < topics->GetCount(); i++) {
			String t = TrimBoth((*topics)[i]);
			if(!t.IsEmpty())
				clean.Add(t);
		}
		rec.topics.Clear();
		for(int i = 0; i < clean.GetCount(); i++)
			rec.topics.Add(clean[i]);
	}
	if(!MemorySaveRecord(rec, path)) {
		r.error = Format("cannot write %s", path);
		return r;
	}
	r.ok = true;
	return r;
}

static String g_root_override;

String SweMemoryStore::PlansRoot() {
	if(!g_root_override.IsEmpty())
		return g_root_override;
	String env = TrimBoth(GetEnv("SWEAGENT_PLANS_ROOT"));
	if(!env.IsEmpty())
		return ExpandHome(env);
	String root;
	bool has_configured_root;
	if(!ManagerLoadRoot(root, has_configured_root))
		return String();
	return root;
}

void SweMemoryStore::SetRootOverride(const String& dir) {
	g_root_override = dir;
}

// Store handle per resolved root; LoadAll once per root so repeated tool calls
// do not rescan the repository tree. Bindings ride along with the config read
// on every root switch (sandbox configs carry none -> zero-behavior change).
static ManagerStore* StoreFor(const String& root) {
	static ManagerStore store;
	static String loaded_for;
	if(loaded_for != root) {
		store.SetRootDir(root);
		store.ApplyConfigBindings();
		store.LoadAll();
		loaded_for = root;
	}
	return &store;
}

String SweMemoryStore::PersonalDir() {
	String root = PlansRoot();
	if(root.IsEmpty())
		return String();
	return AppendFileName(root, "user-memory");
}

String SweMemoryStore::ProjectSlugForWorkspace(const String& workspace_dir) {
	if(workspace_dir.IsEmpty())
		return String();
	String root = PlansRoot();
	if(root.IsEmpty())
		return String();
	ManagerStore* store = StoreFor(root);
	String full = ExpandHome(workspace_dir);

	// Preferred: the workspace sits under a configured scan root, so the org and
	// the first path component give the candidate slug.
	Vector<ManagerScanRoot> roots;
	if(ManagerLoadScanRoots(roots)) {
		for(const ManagerScanRoot& r : roots) {
			String base = r.dir;
			while(base.GetCount() > 1 && base.EndsWith("/"))
				base.Left(base.GetCount() - 1);
			if(!full.StartsWith(base + "/"))
				continue;
			String rel = full.Mid(base.GetCount() + 1);
			int slash = rel.Find('/');
			String repo = slash < 0 ? rel : rel.Left(slash);
			if(repo.IsEmpty())
				continue;
			String slug = r.org + "/" + repo;
			if(store->FindProject(slug))
				return slug;
		}
	}

	// Fallback: exactly one registered project whose repository name matches the
	// workspace directory name.
	String base_name = full;
	while(base_name.GetCount() > 1 && base_name.EndsWith("/"))
		base_name.Left(base_name.GetCount() - 1);
	int cut = -1;
	for(int i = 0; i < base_name.GetCount(); i++)
		if(base_name[i] == '/')
			cut = i;
	String leaf = cut < 0 ? base_name : base_name.Mid(cut + 1);
	if(!leaf.IsEmpty()) {
		String match;
		int matches = 0;
		for(const Project& p : store->Projects()) {
			String repo = p.slug;
			int s = repo.Find('/');
			if(s >= 0)
				repo = repo.Mid(s + 1);
			if(repo == leaf) {
				match = p.slug;
				matches++;
			}
		}
		if(matches == 1)
			return match;
	}
	return String();
}

String SweMemoryStore::ProjectDirForWorkspace(const String& workspace_dir) {
	String slug = ProjectSlugForWorkspace(workspace_dir);
	if(slug.IsEmpty())
		return String();
	return MemoryScopeDir(*StoreFor(PlansRoot()), slug);
}

String SweMemoryStore::ProjectSlugForTag(const String& tag) {
	String name = TrimBoth(tag);
	if(name.StartsWith("#"))
		name = TrimBoth(name.Mid(1));
	if(name.IsEmpty())
		return String();
	String root = PlansRoot();
	if(root.IsEmpty())
		return String();
	return StoreFor(root)->ResolveProjectSlug(name);
}

String SweMemoryStore::ProjectDirForSlug(const String& slug) {
	if(slug.IsEmpty())
		return String();
	String root = PlansRoot();
	if(root.IsEmpty())
		return String();
	ManagerStore* store = StoreFor(root);
	if(!store->FindProject(store->ResolveProjectSlug(slug)))
		return String();
	return MemoryScopeDir(*store, slug);
}

bool SweMemoryStore::PersonalExcluded() {
	String v = ToLower(TrimBoth(GetEnv("SWEAGENT_MEMORY_NO_PERSONAL")));
	return v == "1" || v == "true" || v == "yes" || v == "on";
}

static Vector<String> g_imported_ws;

int SweMemoryStore::ImportLegacyNotes(const String& workspace_dir) {
	if(workspace_dir.IsEmpty())
		return 0;
	String key = ExpandHome(workspace_dir);
	for(const String& done : g_imported_ws)
		if(done == key)
			return 0;
	g_imported_ws.Add(key);
	String src = AppendFileName(AppendFileName(key, ".sweagent"), "memory");
	if(!DirectoryExists(src))
		return 0;
	String dir = ProjectDirForWorkspace(key);
	if(dir.IsEmpty())
		dir = PersonalDir();
	if(dir.IsEmpty())
		return 0;
	int imported = MemoryImportNotes(key, dir, "mgr-import", MemoryNowEpoch());
	// Retire the legacy directory afterwards so notes written there later cannot
	// drift back into scope; failures just leave the originals in place.
	String retired = AppendFileName(GetFileFolder(src), "memory.imported");
	RealizeDirectory(retired);
	FindFile ff(AppendFileName(src, "*.md"));
	while(ff) {
		if(ff.IsFile()) {
			String full = ff.GetPath();
			int cut = -1;
			for(int i = 0; i < full.GetCount(); i++)
				if(full[i] == '/')
					cut = i;
			FileMove(full, AppendFileName(retired, full.Mid(cut + 1)));
		}
		ff.Next();
	}
	bool left_any = false;
	FindFile rest(src);
	while(rest) {
		if(rest.IsFile())
			left_any = true;
		rest.Next();
	}
	if(!left_any)
		DirectoryDelete(src);
	return imported;
}

Vector<String> SweMemoryStore::ListNotes(const String& workspace_dir, const String& project_tag) {
	ImportLegacyNotes(workspace_dir);
	Vector<String> names;
	String pdir = PersonalDir();
	if(!pdir.IsEmpty() && !PersonalExcluded()) {
		for(const MemoryRecord& rec : MemoryListScope(pdir))
			names.Add(rec.name);
	}
	String slug = ProjectSlugForTag(project_tag);
	if(slug.IsEmpty())
		slug = ProjectSlugForWorkspace(workspace_dir);
	String prj = slug.IsEmpty() ? String() : ProjectDirForSlug(slug);
	if(!prj.IsEmpty()) {
		for(const MemoryRecord& rec : MemoryListScope(prj)) {
			bool seen = false;
			for(const String& n : names)
				if(n == rec.name) seen = true;
			if(!seen)
				names.Add(rec.name);
		}
	}
	Sort(names);
	return names;
}

String SweMemoryStore::SanitizeTitle(const String& title) {
	String s = TrimBoth(title);
	const char* bad = " \t\n\r/\\:*?\"<>|";
	for(const char* p = bad; *p; p++)
		s.Replace(String(*p, 1), "_");
	if(s.IsEmpty() || s == "." || s == "..")
		return "untitled";
	return s;
}

// Scope directories visible to one operation, paired with display labels.
struct MemScopePair : Moveable<MemScopePair> {
	String dir;
	String label;   // "personal" or the project slug
};

// The focused project's scope. project_tag (a thread's #project tag) wins when
// it names a registered project; otherwise the workspace heuristic decides. The
// label is the resolved slug ("<org>/<repo>") itself -- never PlansRoot() string
// surgery on the dir: orgs bound to their own roots make any path slicing
// produce garbage.
static bool ActiveProjectScope(const String& workspace_dir, const String& project_tag,
                               String& dir, String& label) {
	String slug = SweMemoryStore::ProjectSlugForTag(project_tag);
	if(slug.IsEmpty())
		slug = SweMemoryStore::ProjectSlugForWorkspace(workspace_dir);
	if(slug.IsEmpty())
		return false;
	dir = SweMemoryStore::ProjectDirForSlug(slug);
	if(dir.IsEmpty())
		return false;
	label = slug;
	return true;
}

static Vector<MemScopePair> ActiveScopes(const String& workspace_dir, bool include_personal,
                                         const String& project_tag) {
	Vector<MemScopePair> scopes;
	String pdir = SweMemoryStore::PersonalDir();
	if(!pdir.IsEmpty() && include_personal && !SweMemoryStore::PersonalExcluded()) {
		MemScopePair p;
		p.dir = pdir;
		p.label = "personal";
		scopes.Add(pick(p));
	}
	String dir, label;
	if(ActiveProjectScope(workspace_dir, project_tag, dir, label)) {
		MemScopePair j;
		j.dir = dir;
		j.label = label;
		scopes.Add(pick(j));
	}
	return scopes;
}

Vector<SweMemoryStore::NoteHit> SweMemoryStore::SearchScopes(const String& workspace_dir,
                                                             const String& query,
                                                             const String& topic, int max_hits,
                                                             bool include_personal,
                                                             const String& project_tag) {
	ImportLegacyNotes(workspace_dir);
	Vector<NoteHit> hits;
	for(const MemScopePair& scope : ActiveScopes(workspace_dir, include_personal, project_tag)) {
		Vector<MemoryHit> found = MemorySearch(scope.dir, query, topic, max_hits <= 0 ? 50 : max_hits * 2);
		for(const MemoryHit& h : found) {
			NoteHit& hit = hits.Add();
			hit.title = h.name;
			hit.scope = scope.label;
			hit.score = h.score;
			for(const String& s : h.snippets)
				hit.snippets.Add(s);   // element-wise: the staged Vector is move-only
		}
	}
	Sort(hits, [](const NoteHit& a, const NoteHit& b){ return a.score > b.score; });
	if(max_hits <= 0)
		max_hits = 10;
	if(hits.GetCount() > max_hits)
		hits.SetCount(max_hits);
	return hits;
}

Vector<String> MemorySaveTool::GetAliases() const {
	Vector<String> a;
	a.Add("remember");
	return a;
}

String MemorySaveTool::GetDescription() const {
	return "Persist a durable memory record in the shared Plans store (personal and focused-project scopes). "
	       "Parameters: title (string, required), content (string, required), scope (string, optional: "
	       "'personal' or 'project', default project when resolvable else personal), topics (string, optional: "
	       "comma-separated list placing the record on the topic map; replaces the stored list), answers (array "
	       "of strings, optional: replies to a protected record's questionnaire). Writes go through the guarded "
	       "path; a refusal explains the wait or asks the user the protection questions.";
}

ValueMap MemorySaveTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("title", MemStringParam("Short record name; stable identity across sessions."));
	properties.Add("content", MemStringParam("Full record text (markdown allowed)."));
	properties.Add("scope", MemStringParam("Target scope: 'personal' or 'project'; omitted means project first, then personal."));
	properties.Add("topics", MemStringParam("Comma-separated topics placing the record on the topic map; "
	                                        "replaces the previous list (an empty string clears it). "
	                                        "Omit to keep what is stored. When unsure where a fact belongs, "
	                                        "ask the user which topic it should occupy."));
	properties.Add("answers", MemStringParam("Answers to the protected record's questions, in order, when editing one."));
	ValueArray required;
	required.Add("title");
	required.Add("content");
	return MemToolJsonSchema(properties, required);
}

Value MemorySaveTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String title = TrimBoth(AsString(args["title"]));
	String content = AsString(args["content"]);
	if(title.IsEmpty())
		return "Error: missing required parameter 'title'.";
	if(content.IsEmpty())
		return "Error: missing required parameter 'content'.";

	SweMemoryStore::ImportLegacyNotes(workspace_dir);

	bool personal_allowed = include_personal && !session_ctx.hide_personal &&
	                        !SweMemoryStore::PersonalExcluded();
	String scope = ToLower(TrimBoth(AsString(args["scope"])));
	String dir, label;
	String problem;

	auto choose_project = [&]() {
		String prj, slug_label;
		if(!ActiveProjectScope(workspace_dir, session_ctx.project_tag, prj, slug_label)) {
			problem = session_ctx.project_tag.IsEmpty()
			        ? (workspace_dir.IsEmpty() ? "no workspace directory is set"
			                                   : "the workspace does not resolve to a registered project")
			        : "the session's project tag does not name a registered project";
			return false;
		}
		dir = prj;
		label = slug_label;
		return true;
	};

	auto choose_personal = [&]() {
		String pdir = SweMemoryStore::PersonalDir();
		if(!personal_allowed) {
			problem = "personal scope is excluded for this session";
			return false;
		}
		if(pdir.IsEmpty()) {
			problem = "no Plans root is configured";
			return false;
		}
		dir = pdir;
		label = "personal";
		return true;
	};

	bool chosen;
	if(scope == "personal")
		chosen = choose_personal();
	else if(scope == "project")
		chosen = choose_project();
	else {
		// Auto: project first, personal as fallback (mirrors the read scope).
		chosen = choose_project();
		if(!chosen)
			chosen = choose_personal();
	}
	if(!chosen) {
		String root = SweMemoryStore::PlansRoot();
		if(root.IsEmpty())
			return "Error: no Plans root is configured; ask the user to set one with "
			       "'mgr config set root <path>' (or ManagerApp) before saving memory.";
		return Format("Error: cannot save '%s': %s. Choose another scope or register the project.",
		              title, problem);
	}

	Vector<String> answers;
	Value av = args["answers"];
	if(IsValueArray(av)) {
		for(int i = 0; i < av.GetCount(); i++)
			answers.Add(AsString(av[i]));
	}

	// Topics are optional metadata: key present (even empty) -> replace the stored
	// list; key absent -> leave stored topics alone. Presence matters because
	// Value::IsNull() also reports true for an empty string.
	const Vector<String>* topics_ptr = nullptr;
	Vector<String> topics_store;
	if(args.Find("topics") >= 0) {
		topics_store = SplitTopicList(AsString(args["topics"]));
		topics_ptr = &topics_store;
	}

	MemoryWriteResult r = SweMemoryStore::GuardsBypass()
		? MemorySetGuardless(dir, title, content, "SweAgent", MemoryNowEpoch(), topics_ptr)
		: MemorySet(dir, title, content, "SweAgent", answers, MemoryNowEpoch(), topics_ptr);
	if(!r.ok) {
		StringBuffer sb;
		sb << "Error: refused to write '" << title << "': " << r.error << "\n";
		if(r.guard.wait_secs > 0) {
			sb << Format("Guard: try again in %d second(s)%s.\n", r.guard.wait_secs,
			             r.guard.penalty ? " (wrong-answer penalty)" : String());
		}
		MemoryRecord rec;
		if(MemoryGet(dir, title, rec) && !rec.policy.questions.IsEmpty()) {
			sb << "This record is protected; relay these questions to the user verbatim and retry "
			      "with their answers in 'answers':\n";
			for(int i = 0; i < rec.policy.questions.GetCount(); i++)
				sb << Format("  %d. %s\n", i + 1, rec.policy.questions[i].question);
		}
		return String(sb);
	}
	return Format("Memory saved: '%s' in %s memory (%s).", title, label,
	              r.created ? "created" : "updated");
}

Vector<String> MemorySearchTool::GetAliases() const {
	Vector<String> a;
	a.Add("search_memory");
	return a;
}

String MemorySearchTool::GetDescription() const {
	return "Search memory records in the shared Plans store by keywords (case-insensitive, ranked across the "
	       "personal and focused-project scopes). Parameters: query (string, required), topic (string, optional "
	       "filter), max_results (number, optional, default 10). Returns ranked records with matching line "
	       "snippets and their scope.";
}

ValueMap MemorySearchTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("query", MemStringParam("Space-separated search keywords."));
	properties.Add("topic", MemStringParam("Restrict to records carrying this topic (exact, case-insensitive)."));
	properties.Add("max_results", MemNumberParam("Maximum number of records to return (default 10)."));
	ValueArray required;
	required.Add("query");
	return MemToolJsonSchema(properties, required);
}

Value MemorySearchTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String query = AsString(args["query"]);
	if(query.IsEmpty())
		return "Error: missing required parameter 'query'.";
	int max_hits = 10;
	if(!IsNull(args["max_results"]))
		max_hits = max(1, (int)args["max_results"]);
	String topic = AsString(args["topic"]);
	Vector<SweMemoryStore::NoteHit> hits =
		SweMemoryStore::SearchScopes(workspace_dir, query, topic, max_hits,
		                             include_personal && !session_ctx.hide_personal,
		                             session_ctx.project_tag);
	if(hits.IsEmpty())
		return "No memory notes match the query.";
	StringBuffer sb;
	for(int i = 0; i < hits.GetCount(); i++) {
		sb << Format("%d. %s [%s] (score %d)\n", i + 1, hits[i].title, hits[i].scope, hits[i].score);
		for(int j = 0; j < hits[i].snippets.GetCount(); j++)
			sb << "    | " << hits[i].snippets[j] << "\n";
	}
	return String(sb);
}

END_UPP_NAMESPACE