#include "SweAgent.h"
#include "Skills.h"

NAMESPACE_UPP

static ValueMap SkillStringParam(const String& description) {
	ValueMap p;
	p.Add("type", "string");
	p.Add("description", description);
	return p;
}

static ValueMap SkillToolJsonSchema(const ValueMap& properties, const ValueArray& required) {
	ValueMap schema;
	schema.Add("type", "object");
	schema.Add("properties", properties);
	schema.Add("required", required);
	return schema;
}

static bool ParseSkillMarkdown(const String& path, const String& fallback_name, SkillEntry& skill) {
	String content = LoadFile(path);
	if(content.IsVoid())
		return false;
	skill = SkillEntry();
	skill.name = fallback_name;
	skill.content = content;
	String text = content;
	if(text.StartsWith("---")) {
		int end = text.Find("\n---", 3);
		if(end >= 0) {
			String front = text.Mid(3, end - 3);
			front.Replace("\r", "");
			Vector<String> lines = Split(front, '\n', true);
			for(int i = 0; i < lines.GetCount(); i++) {
				String line = TrimBoth(lines[i]);
				int colon = line.Find(":");
				if(colon <= 0)
					continue;
				String key = TrimBoth(line.Left(colon));
				String val = TrimBoth(line.Mid(colon + 1));
				if((val.GetLength() >= 2) && val[0] == '"' && val.EndsWith("\""))
					val = val.Mid(1, val.GetLength() - 2);
				if(key == "name" && !val.IsEmpty())
					skill.name = val;
				else if(key == "description" && !val.IsEmpty())
					skill.description = val;
			}
			skill.content = TrimBoth(text.Mid(end + 4));
		}
	}
	return true;
}

bool SkillEntry::IsValid() const {
	return !name.IsEmpty();
}

String SkillStore::GetSkillsDir(const String& workspace_dir) {
	String base = workspace_dir.IsEmpty() ? String(".") : workspace_dir;
	return AppendFileName(base, AppendFileName(".sweagent", "skills"));
}

bool SkillStore::Scan(const String& skills_dir, Vector<SkillEntry>& skills) {
	skills.Clear();
	if(!DirectoryExists(skills_dir))
		return true;
	Index<String> seen;
	FindFile ff(AppendFileName(skills_dir, "*"));
	while(ff) {
		String base_name = ff.GetName();
		if(base_name == "." || base_name == "..") {
			ff++;
			continue;
		}
		String full = AppendFileName(skills_dir, base_name);
		if(ff.IsDirectory()) {
			String md = AppendFileName(full, "SKILL.md");
			if(FileExists(md)) {
				SkillEntry entry;
				if(ParseSkillMarkdown(md, base_name, entry) && entry.IsValid() &&
				   seen.Find(entry.name) < 0) {
					skills.Add(entry);
					seen.Add(entry.name);
				}
			}
		}
		else if(ToLower(GetFileExt(base_name)) == ".md") {
			SkillEntry entry;
			if(ParseSkillMarkdown(full, base_name.Left(base_name.GetCount() - 3), entry) &&
			   entry.IsValid() && seen.Find(entry.name) < 0) {
				skills.Add(entry);
				seen.Add(entry.name);
			}
		}
		ff++;
	}
	for(int i = 0; i < skills.GetCount() - 1; i++)
		for(int j = 0; j < skills.GetCount() - 1 - i; j++)
			if(skills[j].name > skills[j + 1].name)
				Swap(skills[j], skills[j + 1]);
	return true;
}

Vector<SkillEntry> SkillStore::List(const String& workspace_dir) {
	Vector<SkillEntry> skills;
	Scan(GetSkillsDir(workspace_dir), skills);
	return skills;
}

bool SkillStore::Get(const String& workspace_dir, const String& name, SkillEntry& skill) {
	skill = SkillEntry();
	Vector<SkillEntry> skills;
	Scan(GetSkillsDir(workspace_dir), skills);
	for(int i = 0; i < skills.GetCount(); i++) {
		if(skills[i].name == name) {
			skill = skills[i];
			return true;
		}
	}
	return false;
}

Vector<String> SkillTool::GetAliases() const {
	Vector<String> a;
	a.Add("load_skill");
	return a;
}

String SkillTool::GetDescription() const {
	return "Load a workspace skill (.sweagent/skills, directory SKILL.md or flat .md) and return its content with instructions to follow it.";
}

ValueMap SkillTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("name", SkillStringParam("Skill name to load."));
	ValueArray required;
	required.Add("name");
	return SkillToolJsonSchema(properties, required);
}

Value SkillTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String name = AsString(args["name"]);
	if(name.IsEmpty())
		return "Error: missing required parameter 'name'.";
	SkillEntry skill;
	if(!SkillStore::Get(workspace_dir, name, skill))
		return "Error: skill not found: " + name + ".";
	StringBuffer sb;
	sb << "Skill '" << skill.name << "' loaded.\n\n";
	if(!skill.description.IsEmpty())
		sb << "Description: " << skill.description << "\n\n";
	sb << "Follow these instructions:\n\n" << skill.content << "\n";
	return String(sb);
}

END_UPP_NAMESPACE
