#ifndef _SweAgent_Skills_h_
#define _SweAgent_Skills_h_

struct SkillEntry : Moveable<SkillEntry> {
	String name;
	String description;
	String content;

	void Jsonize(JsonIO& json) {
		json("name", name)
			("description", description)
			("content", content);
	}
	bool IsValid() const;
};

class SkillStore {
public:
	static String GetSkillsDir(const String& workspace_dir);
	static bool Scan(const String& skills_dir, Vector<SkillEntry>& skills);
	static Vector<SkillEntry> List(const String& workspace_dir);
	static bool Get(const String& workspace_dir, const String& name, SkillEntry& skill);
};

class SkillTool : public Tool {
public:
	virtual String GetName() const override { return "skill"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};

#endif
