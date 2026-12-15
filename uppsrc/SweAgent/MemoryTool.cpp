#include "SweAgent.h"
#include "MemoryTool.h"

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

static int MemCountTerm(const String& text, const String& term) {
	if(term.IsEmpty())
		return 0;
	int count = 0;
	int pos = 0;
	while(true) {
		int found = text.Find(term, pos);
		if(found < 0)
			break;
		count++;
		pos = found + term.GetCount();
	}
	return count;
}

String SweMemoryStore::GetMemoryDir(const String& workspace_dir) {
	String base = workspace_dir.IsEmpty() ? String(".") : workspace_dir;
	return AppendFileName(base, AppendFileName(".sweagent", "memory"));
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

bool SweMemoryStore::SaveNote(const String& workspace_dir, const String& title, const String& content) {
	if(title.IsEmpty())
		return false;
	String path = AppendFileName(GetMemoryDir(workspace_dir), SanitizeTitle(title) + ".md");
	RealizeDirectory(GetFileFolder(path));
	return SaveFile(path, content);
}

bool SweMemoryStore::LoadNote(const String& workspace_dir, const String& title, String& content) {
	content.Clear();
	if(title.IsEmpty())
		return false;
	String path = AppendFileName(GetMemoryDir(workspace_dir), SanitizeTitle(title) + ".md");
	if(!FileExists(path))
		return false;
	content = LoadFile(path);
	return !content.IsVoid();
}

bool SweMemoryStore::DeleteNote(const String& workspace_dir, const String& title) {
	if(title.IsEmpty())
		return false;
	String path = AppendFileName(GetMemoryDir(workspace_dir), SanitizeTitle(title) + ".md");
	if(!FileExists(path))
		return true;
	return FileDelete(path);
}

Vector<String> SweMemoryStore::ListNotes(const String& workspace_dir) {
	Vector<String> notes;
	String dir = GetMemoryDir(workspace_dir);
	if(!DirectoryExists(dir))
		return notes;
	FindFile ff(AppendFileName(dir, "*.md"));
	while(ff) {
		String name = ff.GetName();
		if(name.EndsWith(".md"))
			notes.Add(name.Left(name.GetCount() - 3));
		ff++;
	}
	Sort(notes);
	return notes;
}

Vector<SweMemoryStore::NoteHit> SweMemoryStore::SearchNotes(const String& workspace_dir, const String& query, int max_hits) {
	Vector<NoteHit> hits;
	String q = TrimBoth(query);
	if(q.IsEmpty())
		return hits;
	Vector<String> terms;
	Vector<String> raw = Split(q, ' ', true);
	for(int i = 0; i < raw.GetCount(); i++) {
		String t = ToLower(TrimBoth(raw[i]));
		if(!t.IsEmpty())
			terms.Add(t);
	}
	if(terms.IsEmpty())
		return hits;
	Vector<String> notes = ListNotes(workspace_dir);
	String dir = GetMemoryDir(workspace_dir);
	for(int n = 0; n < notes.GetCount(); n++) {
		String content = LoadFile(AppendFileName(dir, notes[n] + ".md"));
		if(content.IsVoid())
			continue;
		String low = ToLower(content);
		int score = 0;
		for(int i = 0; i < terms.GetCount(); i++)
			score += MemCountTerm(low, terms[i]);
		if(score <= 0)
			continue;
		NoteHit& hit = hits.Add();
		hit.title = notes[n];
		hit.score = score;
		Vector<String> lines = Split(content, '\n');
		for(int i = 0; i < lines.GetCount() && hit.snippets.GetCount() < 5; i++) {
			String low_line = ToLower(lines[i]);
			bool matches = false;
			for(int t = 0; t < terms.GetCount(); t++) {
				if(low_line.Find(terms[t]) >= 0) {
					matches = true;
					break;
				}
			}
			if(matches) {
				String snippet = TrimBoth(lines[i]);
				if(snippet.GetCount() > 200)
					snippet = snippet.Mid(0, 200) + "...";
				hit.snippets.Add(snippet);
			}
		}
	}
	for(int i = 0; i < hits.GetCount() - 1; i++)
		for(int j = 0; j < hits.GetCount() - 1 - i; j++)
			if(hits[j].score < hits[j + 1].score)
				Swap(hits[j], hits[j + 1]);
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
	return "Persist a durable memory note in the workspace (.sweagent/memory). Parameters: title (string, required) and content (string, required). Use to record reusable facts, decisions and outcomes.";
}

ValueMap MemorySaveTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("title", MemStringParam("Short note title; becomes the file name."));
	properties.Add("content", MemStringParam("Full note content (markdown text)."));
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
	if(!SweMemoryStore::SaveNote(workspace_dir, title, content))
		return "Error: failed to save memory note.";
	return "Memory note saved as '" + SweMemoryStore::SanitizeTitle(title) + "'.";
}

Vector<String> MemorySearchTool::GetAliases() const {
	Vector<String> a;
	a.Add("search_memory");
	return a;
}

String MemorySearchTool::GetDescription() const {
	return "Search previously saved memory notes by keywords (case-insensitive, ranked). Parameters: query (string, required), max_results (number, optional, default 10). Returns ranked notes with matching line snippets.";
}

ValueMap MemorySearchTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("query", MemStringParam("Space-separated search keywords."));
	properties.Add("max_results", MemNumberParam("Maximum number of notes to return (default 10)."));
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
	Vector<SweMemoryStore::NoteHit> hits = SweMemoryStore::SearchNotes(workspace_dir, query, max_hits);
	if(hits.IsEmpty())
		return "No memory notes match the query.";
	StringBuffer sb;
	for(int i = 0; i < hits.GetCount(); i++) {
		sb << Format("%d. ", i + 1) << hits[i].title << " (score " << Format("%d", hits[i].score) << ")\n";
		for(int j = 0; j < hits[i].snippets.GetCount(); j++)
			sb << "    | " << hits[i].snippets[j] << "\n";
	}
	return String(sb);
}

END_UPP_NAMESPACE
