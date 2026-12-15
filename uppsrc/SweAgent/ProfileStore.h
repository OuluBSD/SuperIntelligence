#ifndef _SweAgent_ProfileStore_h_
#define _SweAgent_ProfileStore_h_

struct AgentProfile : Moveable<AgentProfile> {
	String name;
	String model_name;
	String provider_endpoint;
	String thinking_effort;
	double price_input_per_million = 0.0;
	double price_output_per_million = 0.0;

	void Jsonize(JsonIO& json) {
		json("name", name)
			("model_name", model_name)
			("provider_endpoint", provider_endpoint)
			("thinking_effort", thinking_effort)
			("price_input_per_million", price_input_per_million)
			("price_output_per_million", price_output_per_million);
	}
	bool IsValid(String& error) const;
};

class ProfileStore {
public:
	static String GetStorePath(const String& workspace_dir);
	static bool Load(const String& workspace_dir, Vector<AgentProfile>& profiles);
	static bool Save(const String& workspace_dir, const Vector<AgentProfile>& profiles);
	static bool Upsert(const String& workspace_dir, const AgentProfile& profile, String& error);
	static bool Get(const String& workspace_dir, const String& name, AgentProfile& profile);
	static Vector<String> List(const String& workspace_dir);
	static bool Delete(const String& workspace_dir, const String& name);
	static void ApplyTo(const AgentProfile& profile, AgentConfig& config);
};

#endif
