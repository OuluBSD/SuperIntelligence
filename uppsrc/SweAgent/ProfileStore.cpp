#include "SweAgent.h"

NAMESPACE_UPP

#include "ProfileStore.h"

struct ProfileFile {
	Vector<AgentProfile> profiles;

	void Jsonize(JsonIO& json) {
		json("profiles", profiles);
	}
};

bool AgentProfile::IsValid(String& error) const {
	if(name.IsEmpty()) {
		error = "Profile has empty name";
		return false;
	}
	if(!thinking_effort.IsEmpty() && thinking_effort != "off" && thinking_effort != "low"
		&& thinking_effort != "medium" && thinking_effort != "high") {
		error = "Profile has invalid thinking effort: " + thinking_effort;
		return false;
	}
	return true;
}

static int ProfileEffortLevel(const String& effort) {
	if(effort == "low")
		return 1;
	if(effort == "medium")
		return 2;
	if(effort == "high")
		return 3;
	return 0;
}

String ProfileStore::GetStorePath(const String& workspace_dir) {
	String base = workspace_dir.IsEmpty() ? String(".") : workspace_dir;
	return AppendFileName(base, AppendFileName(".sweagent", "profiles.json"));
}

bool ProfileStore::Load(const String& workspace_dir, Vector<AgentProfile>& profiles) {
	profiles.Clear();
	String path = GetStorePath(workspace_dir);
	if(!FileExists(path))
		return true;
	String content = LoadFile(path);
	if(content.IsVoid())
		return false;
	ProfileFile f;
	if(!LoadFromJson(f, ~content))
		return false;
	profiles = clone(f.profiles);
	return true;
}

bool ProfileStore::Save(const String& workspace_dir, const Vector<AgentProfile>& profiles) {
	String path = GetStorePath(workspace_dir);
	RealizeDirectory(GetFileFolder(path));
	ProfileFile f;
	f.profiles = clone(profiles);
	return SaveFile(path, StoreAsJson(f));
}

bool ProfileStore::Upsert(const String& workspace_dir, const AgentProfile& profile, String& error) {
	error.Clear();
	if(!profile.IsValid(error))
		return false;
	Vector<AgentProfile> profiles;
	Load(workspace_dir, profiles);
	int found = -1;
	for(int i = 0; i < profiles.GetCount(); i++) {
		if(profiles[i].name == profile.name) {
			found = i;
			break;
		}
	}
	AgentProfile copy = profile;
	if(found >= 0)
		profiles[found] = copy;
	else
		profiles.Add(copy);
	if(!Save(workspace_dir, profiles)) {
		error = "Failed to save profile store";
		return false;
	}
	return true;
}

bool ProfileStore::Get(const String& workspace_dir, const String& name, AgentProfile& profile) {
	profile = AgentProfile();
	if(name.IsEmpty())
		return false;
	Vector<AgentProfile> profiles;
	if(!Load(workspace_dir, profiles))
		return false;
	for(int i = 0; i < profiles.GetCount(); i++) {
		if(profiles[i].name == name) {
			profile.name = profiles[i].name;
			profile.model_name = profiles[i].model_name;
			profile.provider_endpoint = profiles[i].provider_endpoint;
			profile.thinking_effort = profiles[i].thinking_effort;
			profile.price_input_per_million = profiles[i].price_input_per_million;
			profile.price_output_per_million = profiles[i].price_output_per_million;
			return true;
		}
	}
	return false;
}

Vector<String> ProfileStore::List(const String& workspace_dir) {
	Vector<String> names;
	Vector<AgentProfile> profiles;
	if(!Load(workspace_dir, profiles))
		return names;
	for(int i = 0; i < profiles.GetCount(); i++)
		names.Add(profiles[i].name);
	Sort(names);
	return names;
}

bool ProfileStore::Delete(const String& workspace_dir, const String& name) {
	if(name.IsEmpty())
		return false;
	Vector<AgentProfile> profiles;
	if(!Load(workspace_dir, profiles))
		return false;
	int found = -1;
	for(int i = 0; i < profiles.GetCount(); i++) {
		if(profiles[i].name == name) {
			found = i;
			break;
		}
	}
	if(found < 0)
		return true;
	profiles.Remove(found);
	return Save(workspace_dir, profiles);
}

void ProfileStore::ApplyTo(const AgentProfile& profile, AgentConfig& config) {
	if(!profile.model_name.IsEmpty())
		config.model_name = profile.model_name;
	if(!profile.provider_endpoint.IsEmpty())
		config.provider_endpoint = profile.provider_endpoint;
	if(!profile.thinking_effort.IsEmpty())
		config.thinking_effort = ProfileEffortLevel(profile.thinking_effort);
	if(profile.price_input_per_million > 0.0)
		config.price_input_per_million = profile.price_input_per_million;
	if(profile.price_output_per_million > 0.0)
		config.price_output_per_million = profile.price_output_per_million;
}

END_UPP_NAMESPACE
