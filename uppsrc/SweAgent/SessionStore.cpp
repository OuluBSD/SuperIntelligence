#include "SweAgent.h"

NAMESPACE_UPP

bool AgentSession::IsValid() const {
	return !id.IsEmpty();
}

String SessionStore::GetSessionDir(const String& workspace_dir) {
	String base = workspace_dir.IsEmpty() ? String(".") : workspace_dir;
	return AppendFileName(base, AppendFileName(".sweagent", "sessions"));
}

String SessionStore::GenerateId() {
	return Format("%d-%06d", (int)time(nullptr), (int)Random(1000000));
}

bool SessionStore::Save(const String& workspace_dir, const AgentSession& session) {
	if(!session.IsValid())
		return false;
	String path = AppendFileName(GetSessionDir(workspace_dir), session.id + ".json");
	RealizeDirectory(GetFileFolder(path));
	AgentSession copy;
	copy.id = session.id;
	copy.task = session.task;
	copy.created = session.created;
	copy.updated = session.updated;
	copy.conversation = session.conversation;
	copy.usage = session.usage;
	copy.cost = session.cost;
	copy.generation_count = session.generation_count;
	int64 now = (int64)time(nullptr);
	if(copy.created <= 0)
		copy.created = now;
	copy.updated = now;
	String tmp = path + ".tmp";
	if(!SaveFile(tmp, StoreAsJson(copy)))
		return false;
#ifdef PLATFORM_POSIX
	if(!FileMove(tmp, path)) {
		FileDelete(tmp);
		return false;
	}
	return true;
#else
	if(!SaveFile(path, StoreAsJson(copy))) {
		FileDelete(tmp);
		return false;
	}
	FileDelete(tmp);
	return true;
#endif
}

bool SessionStore::Load(const String& workspace_dir, const String& id, AgentSession& session) {
	session = AgentSession();
	if(id.IsEmpty())
		return false;
	String path = AppendFileName(GetSessionDir(workspace_dir), id + ".json");
	if(!FileExists(path))
		return false;
	String content = LoadFile(path);
	if(content.IsVoid())
		return false;
	AgentSession loaded;
	if(!LoadFromJson(loaded, ~content))
		return false;
	if(loaded.id.IsEmpty())
		loaded.id = id;
	session.id = loaded.id;
	session.task = loaded.task;
	session.created = loaded.created;
	session.updated = loaded.updated;
	session.conversation = loaded.conversation;
	session.usage = loaded.usage;
	session.cost = loaded.cost;
	session.generation_count = loaded.generation_count;
	return true;
}

bool SessionStore::Exists(const String& workspace_dir, const String& id) {
	if(id.IsEmpty())
		return false;
	return FileExists(AppendFileName(GetSessionDir(workspace_dir), id + ".json"));
}

Vector<String> SessionStore::List(const String& workspace_dir) {
	Vector<String> ids;
	String dir = GetSessionDir(workspace_dir);
	if(!DirectoryExists(dir))
		return ids;
	FindFile ff(AppendFileName(dir, "*.json"));
	while(ff) {
		String name = ff.GetName();
		if(name.EndsWith(".json"))
			ids.Add(name.Left(name.GetCount() - 5));
		ff++;
	}
	Sort(ids);
	return ids;
}

bool SessionStore::Delete(const String& workspace_dir, const String& id) {
	if(id.IsEmpty())
		return false;
	String path = AppendFileName(GetSessionDir(workspace_dir), id + ".json");
	if(!FileExists(path))
		return true;
	return FileDelete(path);
}

END_UPP_NAMESPACE
