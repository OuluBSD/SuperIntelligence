#include "SweAgent.h"

NAMESPACE_UPP

#include "AuthStore.h"

String AuthStore::GetSettingsPath()
{
	String override_path = GetEnv("SWEAGENT_SETTINGS");
	if(!override_path.IsEmpty())
		return override_path;
	return GetHomeDirFile(AppendFileName(".sweagent", "settings.yaml"));
}

bool AuthStore::LoadSettings(AgentConfig& config, String& error)
{
	error.Clear();
	String path = GetSettingsPath();
	if(!FileExists(path))
		return true;
	String content = LoadFile(path);
	if(content.IsVoid()) {
		error = "failed to read settings file";
		return false;
	}
	SweAgentConfig sc;
	if(!sc.LoadYAMLFile(path)) {
		error = "failed to parse settings file";
		return false;
	}
	config = sc.agent;
	return true;
}

bool AuthStore::SaveSettings(const AgentConfig& config, String& error)
{
	error.Clear();
	String path = GetSettingsPath();
	SweAgentConfig sc;
	sc.agent = config;
	String yaml = sc.ToYAML();
	RealizeDirectory(GetFileFolder(path));
	if(!SaveFile(path, yaml)) {
		error = "failed to write settings file";
		return false;
	}
	return true;
}

bool AuthStore::IsKeySet(const AgentConfig& config)
{
	return !config.api_key.IsEmpty();
}

String AuthStore::MaskKey(const String& key)
{
	if(key.IsEmpty())
		return String();
	if(key.GetLength() <= 8) {
		String masked;
		for(int i = 0; i < key.GetLength(); i++)
			masked.Cat('*');
		return masked;
	}
	return key.Left(5) + "..." + key.Right(4);
}

String AuthStore::ModelsUrl(const String& provider_endpoint)
{
	if(!provider_endpoint.IsEmpty()) {
		int pos = provider_endpoint.Find("/chat/completions");
		if(pos >= 0)
			return provider_endpoint.Left(pos) + "/models";
		if(provider_endpoint.EndsWith("/models"))
			return provider_endpoint;
	}
	return "https://openrouter.ai/api/v1/models";
}

String AuthStore::FetchModelsJson(const String& models_url, String& error)
{
	error.Clear();
	HttpRequest req(models_url);
	req.RequestTimeout(30000);
	String resp = req.Execute();
	if(req.IsError()) {
		error = "request failed: " + req.GetErrorDesc();
		return String();
	}
	if(!req.IsSuccess()) {
		error = Format("HTTP %d", req.GetStatusCode());
		return String();
	}
	return resp;
}

Vector<String> AuthStore::ParseModelsList(const String& models_json, String& error)
{
	Vector<String> models;
	error.Clear();
	Value root;
	try {
		root = ParseJSON(models_json);
	}
	catch(...) {
		error = "invalid model catalog JSON";
		return models;
	}
	if(!root.Is<ValueMap>()) {
		error = "unexpected model catalog format";
		return models;
	}
	ValueMap m = root;
	Value data = m["data"];
	if(!data.Is<ValueArray>()) {
		error = "unexpected model catalog format";
		return models;
	}
	Vector<ModelInfo> chat_models;
	try {
		chat_models = ParseModelsReply(models_json, false);
	}
	catch(...) {
		error = "invalid model catalog JSON";
		return models;
	}
	for(const ModelInfo& model : chat_models)
		models.Add(model.id);
	return models;
}

Vector<String> AuthStore::FilterModels(const Vector<String>& models, const String& query, int max_results)
{
	Vector<String> result;
	if(max_results <= 0)
		max_results = 20;
	String q = ToLower(query);
	for(int i = 0; i < models.GetCount() && result.GetCount() < max_results; i++) {
		if(q.IsEmpty() || ToLower(models[i]).Find(q) >= 0)
			result.Add(models[i]);
	}
	return result;
}

END_UPP_NAMESPACE
