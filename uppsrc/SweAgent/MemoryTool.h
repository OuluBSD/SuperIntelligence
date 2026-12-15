#ifndef _SweAgent_MemoryTool_h_
#define _SweAgent_MemoryTool_h_

class SweMemoryStore {
public:
	static String GetMemoryDir(const String& workspace_dir);
	static String SanitizeTitle(const String& title);
	static bool SaveNote(const String& workspace_dir, const String& title, const String& content);
	static bool LoadNote(const String& workspace_dir, const String& title, String& content);
	static bool DeleteNote(const String& workspace_dir, const String& title);
	static Vector<String> ListNotes(const String& workspace_dir);
	struct NoteHit : Moveable<NoteHit> {
		String title;
		int score = 0;
		Vector<String> snippets;
	};
	static Vector<NoteHit> SearchNotes(const String& workspace_dir, const String& query, int max_hits);
};

class MemorySaveTool : public Tool {
public:
	virtual String GetName() const override { return "memory_save"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};

class MemorySearchTool : public Tool {
public:
	virtual String GetName() const override { return "memory_search"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};

#endif
