#include "Conversation.h"

NAMESPACE_UPP

Conversation& Conversation::operator=(const Conversation& c)
{
	title = c.title; created = c.created; updated = c.updated; provider = c.provider; model = c.model;
	system = c.system; model_sees = c.model_sees; parent = c.parent; timer = c.timer; next_id = c.next_id;
	allow_related = c.allow_related;
	selected_root = c.selected_root;
	context_start = c.context_start;
	messages.Clear();
	for(const ConversationMessage& m : c.messages)
		messages.Add().CopyFrom(m);
	return *this;
}

void ConversationMessage::CopyFrom(const ConversationMessage& m)
{
	id = m.id; parent = m.parent; role = m.role; content = m.content; model = m.model;
	error = m.error; finish = m.finish; tool_log = m.tool_log; created = m.created; selected_child = m.selected_child;
	visuals = clone(m.visuals);
	visual = m.visual;
	reasoning = m.reasoning;
	tool_calls = clone(m.tool_calls);
	tool_call_id = m.tool_call_id;
	usage = m.usage;
	local = m.local;
}

void ConversationMessage::SetResult(const ChatResult& r)
{
	content = TrimBoth(content.GetCount() ? content : r.text);
	if(r.reasoning.GetCount())
		reasoning = r.reasoning;
	tool_calls = clone(r.tool_calls);
	model = r.model;
	finish = r.cancelled ? String("stopped") : r.finish_reason;
	error = r.ok || r.cancelled ? String() : r.error;
	usage = r.usage;
}

ConversationMessage& Conversation::AddResult(int parent, const ChatResult& r)
{
	ConversationMessage& m = Add(parent, "assistant", String());
	m.SetResult(r);
	return m;
}

ConversationMessage& Conversation::Append(const ChatMessage& m)
{
	ConversationMessage& n = Add(GetLast(), m.GetRoleName(), m.content);
	n.reasoning = m.reasoning;
	n.tool_calls = clone(m.tool_calls);
	n.tool_call_id = m.tool_call_id;
	return n;
}

Conversation Conversation::FromMessages(const Vector<ChatMessage>& messages)
{
	Conversation c;
	c.created = c.updated = GetSysTime();
	int i = 0;
	for(; i < messages.GetCount() && messages[i].role == MessageRole::SYSTEM; i++)
		c.system << (c.system.GetCount() ? "\n\n" : "") << messages[i].content;
	for(; i < messages.GetCount(); i++)
		c.Append(messages[i]);
	return c;
}

ConversationMessage& Conversation::AddToolResult(int parent, const String& call_id, const String& content)
{
	ConversationMessage& m = Add(parent, "tool", content);
	m.tool_call_id = call_id;
	return m;
}

int Conversation::Find(int id) const
{
	for(int i = 0; i < messages.GetCount(); i++)
		if(messages[i].id == id)
			return i;
	return -1;
}

ConversationMessage& Conversation::Add(int parent, const String& role, const String& content)
{
	ConversationMessage& m = messages.Add();
	m.id = next_id++;
	m.parent = parent >= 0 && Find(parent) >= 0 ? parent : -1;
	m.role = role;
	m.content = content;
	m.created = GetSysTime();
	int id = m.id;
	SelectBranch(id);
	return Get(id);
}

Vector<int> Conversation::GetSiblings(int id) const
{
	Vector<int> v;
	int i = Find(id);
	if(i < 0)
		return v;
	int parent = messages[i].parent;
	for(const ConversationMessage& m : messages)
		if(m.parent == parent)
			v.Add(m.id);
	return v;
}

static int sSelectedChild(const Conversation& c, int parent, int selected)
{
	int last = -1;
	for(const ConversationMessage& m : c.messages)
		if(m.parent == parent) {
			if(m.id == selected)
				return m.id;
			last = m.id;
		}
	return last;
}

Vector<int> Conversation::GetPath() const
{
	Vector<int> path;
	int id = sSelectedChild(*this, -1, selected_root);
	while(id >= 0 && path.GetCount() <= messages.GetCount()) {
		path.Add(id);
		id = sSelectedChild(*this, id, Get(id).selected_child);
	}
	return path;
}

int Conversation::GetLast() const
{
	Vector<int> p = GetPath();
	return p.GetCount() ? p.Top() : -1;
}

void Conversation::SelectBranch(int id)
{
	int i = Find(id);
	if(i < 0)
		return;
	int parent = messages[i].parent;
	if(parent < 0)
		selected_root = id;
	else
		Get(parent).selected_child = id;
}

ConversationMessage& Conversation::Branch(int id, const String& content)
{
	const ConversationMessage& m = Get(id);
	String role = m.role;
	return Add(m.parent, role, content);
}

void Conversation::Remove(int id)
{
	Index<int> gone;
	gone.Add(id);
	for(bool more = true; more;) {
		more = false;
		for(const ConversationMessage& m : messages)
			if(gone.Find(m.id) < 0 && gone.Find(m.parent) >= 0) {
				gone.Add(m.id);
				more = true;
			}
	}
	Vector<int> rm;
	for(int i = 0; i < messages.GetCount(); i++)
		if(gone.Find(messages[i].id) >= 0)
			rm.Add(i);
	messages.Remove(rm);
}

String Conversation::ShownText(int id) const
{
	int i = Find(id);
	if(i < 0)
		return String();
	const ConversationMessage& m = messages[i];
	return m.visual >= 0 && m.visual < m.visuals.GetCount() ? m.visuals[m.visual].text : m.content;
}

int Conversation::AddVisual(int id, VisualVersion v)
{
	ConversationMessage& m = Get(id);
	v.source = m.visual >= 0 && m.visual < m.visuals.GetCount() ? m.visual : -1;
	if(IsNull(v.created))
		v.created = GetSysTime();
	m.visuals.Add(pick(v));
	m.visual = m.visuals.GetCount() - 1;
	return m.visual;
}

void Conversation::RemoveVisual(int id, int visual)
{
	ConversationMessage& m = Get(id);
	if(visual < 0 || visual >= m.visuals.GetCount())
		return;
	int src = m.visuals[visual].source;
	m.visuals.Remove(visual);
	for(VisualVersion& v : m.visuals)
		if(v.source == visual)
			v.source = src;
		else if(v.source > visual)
			v.source--;
	if(m.visual == visual)
		m.visual = src;
	else if(m.visual > visual)
		m.visual--;
}

Vector<ChatMessage> Conversation::BuildPrompt(int upto) const
{
	Vector<ChatMessage> v;
	if(TrimBoth(system).GetCount())
		v.Add(ChatMessage("system", system));
	bool visual = model_sees == "visual";
	Vector<int> path = GetPath();
	int from = context_start >= 0 ? max(0, FindIndex(path, context_start)) : 0;
	for(int i = from; i < path.GetCount(); i++) {
		int id = path[i];
		const ConversationMessage& m = Get(id);
		String text = visual ? ShownText(id) : m.content;
		if(!m.local && !(m.role == "assistant" && m.error.GetCount() && text.IsEmpty() && m.tool_calls.IsEmpty())) {
			ChatMessage& c = v.Add(ChatMessage(m.role, text));
			c.reasoning = m.reasoning;
			c.tool_calls = clone(m.tool_calls);
			c.tool_call_id = m.tool_call_id;
		}
		if(id == upto)
			break;
	}
	return v;
}

String Conversation::AutoTitle() const
{
	for(int id : GetPath()) {
		const ConversationMessage& m = Get(id);
		if(m.role != "user")
			continue;
		String flat = m.content;
		flat.Replace("\r", " ");
		flat.Replace("\n", " ");
		flat.Replace("\t", " ");
		Vector<String> w = Split(flat, ' ');
		String t;
		for(int i = 0; i < w.GetCount() && i < 8 && t.GetCount() < 50; i++)
			t << (i ? " " : "") << w[i];
		return t;
	}
	return String();
}

void Conversation::Jsonize(JsonIO& jio)
{
	jio("title", title)("created", created)("updated", updated)("provider", provider)("model", model)
	   ("system", system)("model_sees", model_sees)("parent", parent)("timer", timer)("next_id", next_id)
	   ("selected_root", selected_root)("allow_related", allow_related)("context_start", context_start)
	   ("messages", messages);
	if(jio.IsLoading()) {
		for(const ConversationMessage& m : messages)
			next_id = max(next_id, m.id + 1);
		if(model_sees != "visual")
			model_sees = "original";
	}
}

bool LoadConversation(const String& path, Conversation& c, String *error)
{
	String s = LoadFile(path);
	if(s.IsVoid()) {
		if(error)
			*error = "cannot read " + path;
		return false;
	}
	Conversation n;
	if(!LoadFromJson(n, s)) {
		if(error)
			*error = "not a conversation file: " + path;
		return false;
	}
	c = n;
	return true;
}

bool SaveConversation(const String& path, Conversation& c)
{
	c.updated = GetSysTime();
	if(IsNull(c.created))
		c.created = c.updated;
	RealizePath(path);
	String tmp = path + ".tmp";
	if(!SaveFile(tmp, StoreAsJson(c, true)))
		return false;
	return FileMove(tmp, path) || (DeleteFile(path) && FileMove(tmp, path));
}

// The store -----------------------------------------------------------------------------------------

static const char *sExt = ".chat.json";

static bool sIsConversationFile(const String& name)
{
	return name.EndsWith(sExt);
}

static String sAbs(const String& root, const String& rel)
{
	return rel.IsEmpty() ? root : AppendFileName(root, rel);
}

static String sJoin(const String& dir, const String& name)
{
	return dir.IsEmpty() ? name : dir + "/" + name;
}

static void sList(const String& root, const String& dir, int depth, Vector<ConversationEntry>& out)
{
	if(depth > 16)
		return;
	Vector<ConversationEntry> folders, convs;
	for(FindFile ff(AppendFileName(sAbs(root, dir), "*")); ff; ff.Next()) {
		String name = ff.GetName();
		if(name.StartsWith("."))
			continue;
		if(ff.IsFolder()) {
			ConversationEntry& e = folders.Add();
			e.path = sJoin(dir, name);
			e.name = name;
			e.folder = true;
			e.depth = depth;
		}
		else if(sIsConversationFile(name)) {
			ConversationEntry& e = convs.Add();
			e.path = sJoin(dir, name);
			e.depth = depth;
			Conversation c;
			if(LoadConversation(ff.GetPath(), c)) {
				e.name = Nvl(c.title, c.AutoTitle());
				e.updated = Nvl(c.updated, c.created);
			}
			if(e.name.IsEmpty())
				e.name = name.Left(name.GetCount() - (int)strlen(sExt));
			if(IsNull(e.updated))
				e.updated = Time(ff.GetLastWriteTime());
		}
	}
	Sort(folders, [](const ConversationEntry& a, const ConversationEntry& b) { return ToLower(a.name) < ToLower(b.name); });
	Sort(convs, [](const ConversationEntry& a, const ConversationEntry& b) { return a.updated > b.updated; });
	for(ConversationEntry& f : folders) {
		String path = f.path;
		out.Add(pick(f));
		sList(root, path, depth + 1, out);
	}
	for(ConversationEntry& c : convs)
		out.Add(pick(c));
}

Vector<ConversationEntry> ListConversationTree(const String& root)
{
	Vector<ConversationEntry> v;
	sList(root, "", 0, v);
	return v;
}

String SafeConversationName(const String& name)
{
	String s;
	for(int c : TrimBoth(name)) {
		if(c == '/' || c == '\\' || c < 32 || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
		   c == '>' || c == '|')
			c = '_';
		s.Cat(c);
	}
	while(s.StartsWith("."))
		s.Remove(0);
	s = TrimBoth(s);
	if(s.GetCount() > 80)
		s.Trim(80);
	return s.IsEmpty() ? String("untitled") : s;
}

static bool sValidRel(const String& rel)
{
	for(const String& p : Split(rel, '/'))
		if(p == ".." || p == ".")
			return false;
	return !rel.StartsWith("/");
}

static bool sFail(String *error, const String& msg)
{
	if(error)
		*error = msg;
	return false;
}

String NewConversation(const String& root, const String& dir, const String& title, String *error)
{
	if(!sValidRel(dir)) {
		sFail(error, "invalid folder " + dir);
		return String();
	}
	String base = SafeConversationName(Nvl(title, String("chat ") + Format("%04d-%02d-%02d", GetSysDate().year,
	                                                               GetSysDate().month, GetSysDate().day)));
	String rel;
	for(int i = 1; i < 10000; i++) {
		rel = sJoin(dir, base + (i > 1 ? Format(" %d", i) : String()) + sExt);
		if(!FileExists(sAbs(root, rel)))
			break;
	}
	Conversation c;
	c.title = title;
	if(!SaveConversation(sAbs(root, rel), c)) {
		sFail(error, "cannot write " + sAbs(root, rel));
		return String();
	}
	return rel;
}

bool CreateConversationFolder(const String& root, const String& dir, const String& name, String *error)
{
	if(!sValidRel(dir))
		return sFail(error, "invalid folder " + dir);
	String path = sAbs(root, sJoin(dir, SafeConversationName(name)));
	if(DirectoryExists(path))
		return sFail(error, "already exists: " + SafeConversationName(name));
	if(!RealizeDirectory(path))
		return sFail(error, "cannot create " + path);
	return true;
}

bool RenameConversationFolder(const String& root, const String& path, const String& name, String *error)
{
	if(!sValidRel(path) || path.IsEmpty())
		return sFail(error, "invalid folder " + path);
	String from = sAbs(root, path);
	String to = AppendFileName(GetFileFolder(from), SafeConversationName(name));
	if(from == to)
		return true;
	if(FileExists(to) || DirectoryExists(to))
		return sFail(error, "already exists: " + SafeConversationName(name));
	if(!FileMove(from, to))
		return sFail(error, "cannot rename " + from);
	return true;
}

bool DeleteConversationEntry(const String& root, const String& path, String *error)
{
	if(!sValidRel(path) || path.IsEmpty())
		return sFail(error, "invalid path " + path);
	String abs = sAbs(root, path);
	if(DirectoryExists(abs)) {
		FindFile ff(AppendFileName(abs, "*"));
		for(; ff; ff.Next())
			if(ff.GetName() != "." && ff.GetName() != "..")
				return sFail(error, "the folder is not empty");
		if(!DirectoryDelete(abs))
			return sFail(error, "cannot delete " + abs);
		return true;
	}
	if(!sIsConversationFile(path))
		return sFail(error, "not a conversation: " + path);
	if(!DeleteFile(abs))
		return sFail(error, "cannot delete " + abs);
	return true;
}

bool MoveConversation(const String& root, const String& path, const String& to_dir, String *error)
{
	if(!sValidRel(path) || !sValidRel(to_dir) || !sIsConversationFile(path))
		return sFail(error, "invalid path");
	String from = sAbs(root, path);
	String dir = sAbs(root, to_dir);
	if(!DirectoryExists(dir))
		return sFail(error, "no folder " + to_dir);
	String to = AppendFileName(dir, GetFileName(from));
	if(from == to)
		return true;
	if(FileExists(to))
		return sFail(error, "a conversation with that name is already there");
	if(!FileMove(from, to))
		return sFail(error, "cannot move " + from);
	return true;
}


END_UPP_NAMESPACE
