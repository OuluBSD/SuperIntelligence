#include "SweAgent.h"

NAMESPACE_UPP

OpenAiCompatibleProvider::OpenAiCompatibleProvider()
	: endpoint("https://openrouter.ai/api/v1/chat/completions"),
	  api_key_path(GetHomeDirFile("openrouter-apikey.txt")),
	  models_path(GetHomeDirFile("openrouter-models.txt")),
	  timeout_secs(120),
	  thinking_effort(0),
	  drop_params(true),
	  temperature(-1.0)
{
}

String OpenAiCompatibleProvider::NormalizeModelSlug(const String& model)
{
	String m = TrimBoth(model);
	if(m.StartsWith("openrouter/"))
		return m.Mid(11);
	return m;
}

bool OpenAiCompatibleProvider::IsReasoningModel(const String& model)
{
	String m = ToLower(NormalizeModelSlug(model));
	if(m.Find("o1") >= 0 || m.Find("o3") >= 0 || m.Find("gpt-5") >= 0 ||
	   m.Find("r1") >= 0 || m.Find("thinking") >= 0 || m.Find("reasoner") >= 0)
		return true;
	return false;
}

Vector<String> OpenAiCompatibleProvider::ExtractTextActions(const String& content)
{
	Vector<String> actions;
	const char* tags[] = { "```mswea_bash_command", "```bash", "```sh", NULL };

	int pos = 0;
	while(pos < content.GetCount()) {
		int best_start = -1;
		int tag_len = 0;
		for(int t = 0; tags[t]; t++) {
			int f = content.Find(tags[t], pos);
			if(f >= 0 && (best_start < 0 || f < best_start)) {
				best_start = f;
				tag_len = (int)strlen(tags[t]);
			}
		}
		if(best_start < 0)
			break;

		int body_start = best_start + tag_len;
		if(body_start < content.GetCount() && content[body_start] == '\r') body_start++;
		if(body_start < content.GetCount() && content[body_start] == '\n') body_start++;

		int end_fence = content.Find("```", body_start);
		if(end_fence < 0)
			break;

		String cmd = TrimBoth(content.Mid(body_start, end_fence - body_start));
		if(!cmd.IsEmpty())
			actions.Add(cmd);
		pos = end_fence + 3;
	}
	return actions;
}

bool OpenAiCompatibleProvider::LoadApiKey()
{
	if(!api_key.IsEmpty())
		return true;
	if(ExpandValueRefs("${file:" + api_key_path + "}").IsEmpty()) {
		LOG("OpenAiCompatibleProvider: Failed to read API key from " << api_key_path);
		return false;
	}
	api_key = "${file:" + api_key_path + "}";   // read when used; the key itself is not kept here
	return true;
}

Vector<String> OpenAiCompatibleProvider::GetAllowedModels()
{
	if(allowed_models.IsEmpty())
		allowed_models = ParseModelList(LoadFile(ExpandHomePath(models_path)));
	return clone(allowed_models);
}

void OpenAiCompatibleProvider::ApplyTextActionFallback(ChatMessage& msg)
{
	if(!msg.tool_calls.IsEmpty() || msg.content.IsEmpty())
		return;
	Vector<String> text_actions = ExtractTextActions(msg.content);
	for(int i = 0; i < text_actions.GetCount(); i++) {
		ToolCall& call = msg.tool_calls.Add();
		call.id = "call_text_" + AsString(i + 1);
		call.name = "shell";
		ValueMap args;
		args.Add("command", text_actions[i]);
		call.arguments = AsJSON(Value(args));
	}
}

String OpenAiCompatibleProvider::ToolsJson(const Vector<Tool*>& tools)
{
	if(tools.IsEmpty())
		return String();
	ValueArray tool_arr;
	for(const Tool* t : tools) {
		ValueMap fn;
		fn.Add("name", t->GetName());
		fn.Add("description", t->GetDescription());
		fn.Add("parameters", t->GetParametersSchema());
		ValueMap to;
		to.Add("type", "function");
		to.Add("function", fn);
		tool_arr.Add(to);
	}
	return AsJSON(Value(tool_arr));
}

AiProvider OpenAiCompatibleProvider::GetAiProvider() const
{
	AiProvider p;
	p.id = "sweagent";
	p.type = AiProvider::GENERIC_OPENAI;
	p.base_url = endpoint;             // NormalizeBaseUrl strips a /chat/completions endpoint
	p.api_key = api_key;
	p.models_file = models_path;
	p.timeout_secs = timeout_secs;
	return p;
}

ChatOptions OpenAiCompatibleProvider::GetOptions(const String& model, const Vector<Tool*>& tools) const
{
	ChatOptions o;
	o.model = NormalizeModelSlug(model);
	if(allowed_models.GetCount())
		o.models = Join(allowed_models, ",");
	o.stream = false;
	o.timeout_s = timeout_secs;
	o.tools_json = ToolsJson(tools);
	if(temperature >= 0 && !(drop_params && IsReasoningModel(o.model)))
		o.temperature = temperature;
	if(thinking_effort > 0) {
		o.reasoning = thinking_effort == 1 ? "low" : thinking_effort == 2 ? "medium" : "high";
		o.include_reasoning = true;
	}
	return o;
}

bool OpenAiCompatibleProvider::ChatCompletion(const Vector<ChatMessage>& messages,
                                              const Vector<Tool*>& tools,
                                              const String& model,
                                              ChatMessage& response_msg)
{
	return ChatCompletionInternal(messages, tools, model, response_msg, Function<void(const String&)>(), false);
}

bool OpenAiCompatibleProvider::ChatCompletionStream(const Vector<ChatMessage>& messages,
	                                                  const Vector<Tool*>& tools,
	                                                  const String& model,
	                                                  ChatMessage& response_msg,
	                                                  Function<void(const String&)> on_text_delta)
{
	return ChatCompletionInternal(messages, tools, model, response_msg, on_text_delta, true);
}

bool OpenAiCompatibleProvider::ChatCompletionStreamWithReasoning(const Vector<ChatMessage>& messages,
	                                                               const Vector<Tool*>& tools,
	                                                               const String& model,
	                                                               ChatMessage& response_msg,
	                                                               Function<void(const String&)> on_text_delta,
	                                                               Function<void(const String&)> on_reasoning_delta)
{
	return ChatCompletionInternal(messages, tools, model, response_msg, on_text_delta, true, on_reasoning_delta);
}

bool OpenAiCompatibleProvider::ChatCompletionInternal(const Vector<ChatMessage>& messages,
	                                                   const Vector<Tool*>& tools,
	                                                   const String& model,
	                                                   ChatMessage& response_msg,
	                                                   Function<void(const String&)> on_text_delta,
	                                                   bool stream,
	                                                   Function<void(const String&)> on_reasoning_delta)
{
	if(api_key.IsEmpty() && !LoadApiKey())
		return false;
	ChatOptions options = GetOptions(model, tools);
	options.stream = stream;
	last_result = Upp::ChatCompletion(GetAiProvider(), SecretLookup(), messages, options,
	                                 on_text_delta, cancel_token, on_reasoning_delta,
	                                 [this](int wait_no, int delay_s, const String& reason) {
			if(on_retry_message)
				on_retry_message(Format("retrying in %ds (network wait %d): %s", delay_s, wait_no, reason));
		});
	for(const ChatAttempt& a : last_result.attempts)
		if(a.error.GetCount())
			LOG("OpenAiCompatibleProvider: " << a.model << ": " << a.error);
	if(!last_result.ok)
		return false;
	response_msg = last_result.GetMessage();
	if(allow_text_action_fallback)
		ApplyTextActionFallback(response_msg);
	return true;
}

bool OpenAiCompatibleProvider::ChatCompletion(const Vector<ChatMessage>& messages,
                                              const String& model,
                                              String& content_result)
{
	Vector<Tool*> empty_tools;
	ChatMessage resp;
	if(!ChatCompletion(messages, empty_tools, model, resp))
		return false;
	content_result = resp.content;
	return true;
}

END_UPP_NAMESPACE
