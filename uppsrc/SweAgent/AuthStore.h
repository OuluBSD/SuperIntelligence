#ifndef _SweAgent_AuthStore_h_
#define _SweAgent_AuthStore_h_

class AuthStore {
public:
	static String GetSettingsPath();
	static bool LoadSettings(AgentConfig& config, String& error);
	static bool SaveSettings(const AgentConfig& config, String& error);
	static bool IsKeySet(const AgentConfig& config);
	static String MaskKey(const String& key);

	static String ModelsUrl(const String& provider_endpoint);
	static String FetchModelsJson(const String& models_url, String& error);
	static Vector<String> ParseModelsList(const String& models_json, String& error);
	static Vector<String> FilterModels(const Vector<String>& models, const String& query, int max_results);
};

#endif
