#ifndef _SweAgent_Provider_h_
#define _SweAgent_Provider_h_

// The agent's view of a model: one request with tools, one reply message. Tests and the Playground plug in
// mocks; OpenAiCompatibleProvider sends the requests through ChatCompletion() (SuperIntelligence/Provider).

class LlmProvider {
public:
	virtual ~LlmProvider() {}

	virtual bool ChatCompletion(const Vector<ChatMessage>& messages,
	                            const Vector<Tool*>& tools,
	                            const String& model,
	                            ChatMessage& response_msg) = 0;

	virtual bool ChatCompletion(const Vector<ChatMessage>& messages,
	                            const String& model,
	                            String& content_result) = 0;

	// Opt-in streaming API. Existing providers remain compatible and emit one full-text delta after completion.
	virtual bool ChatCompletionStream(const Vector<ChatMessage>& messages,
	                                  const Vector<Tool*>& tools,
	                                  const String& model,
	                                  ChatMessage& response_msg,
	                                  Function<void(const String&)> on_text_delta)
	{
		if(!ChatCompletion(messages, tools, model, response_msg))
			return false;
		if(on_text_delta && !response_msg.content.IsEmpty())
			on_text_delta(response_msg.content);
		return true;
	}

	// Opt-in streaming of the visible reasoning as well. Providers that do not stream it give the whole
	// reasoning once, after the text deltas of the request.
	virtual bool ChatCompletionStreamWithReasoning(const Vector<ChatMessage>& messages,
	                                               const Vector<Tool*>& tools,
	                                               const String& model,
	                                               ChatMessage& response_msg,
	                                               Function<void(const String&)> on_text_delta,
	                                               Function<void(const String&)> on_reasoning_delta)
	{
		if(!ChatCompletionStream(messages, tools, model, response_msg, on_text_delta))
			return false;
		if(on_reasoning_delta && !response_msg.reasoning.IsEmpty())
			on_reasoning_delta(response_msg.reasoning);
		return true;
	}

	virtual bool LoadApiKey() = 0;
	virtual Vector<String> GetAllowedModels() = 0;
	virtual void SetCancelToken(std::atomic<bool>*) {}

	virtual GenerationUsage GetLastUsage() const { return GenerationUsage(); }
};

// Agent policy on top of ChatCompletion(): the key and model list files, "openrouter/" slugs, no temperature
// for reasoning models (drop_params), thinking effort, and the text-action fallback (```bash blocks become a
// "shell" tool call when the model does not call tools).
class OpenAiCompatibleProvider : public LlmProvider {
public:
	String endpoint;                   // base URL or full /chat/completions URL
	String api_key;                    // a key or an ExpandValueRefs reference; empty = read api_key_path
	String api_key_path;
	String models_path;                // fallback candidates (comma or newline separated)
	Vector<String> allowed_models;     // overrides models_path when set
	int timeout_secs;
	int thinking_effort;               // 0 = model default, 1 low, 2 medium, 3 high (reasoning text returned)
	bool drop_params;
	bool allow_text_action_fallback = true;
	std::atomic<bool>* cancel_token = nullptr;
	double temperature;                // < 0 = server default
	ChatResult last_result;            // the last request: generation id, served model, usage, attempts
	Function<void(const String&)> on_retry_message;  // live network-retry reports ("retrying in 30s ..."), if set

	OpenAiCompatibleProvider();
	virtual ~OpenAiCompatibleProvider() {}

	virtual bool ChatCompletion(const Vector<ChatMessage>& messages,
	                            const Vector<Tool*>& tools,
	                            const String& model,
	                            ChatMessage& response_msg) override;

	virtual bool ChatCompletion(const Vector<ChatMessage>& messages,
	                            const String& model,
	                            String& content_result) override;
	virtual bool ChatCompletionStream(const Vector<ChatMessage>& messages,
	                                  const Vector<Tool*>& tools,
	                                  const String& model,
	                                  ChatMessage& response_msg,
	                                  Function<void(const String&)> on_text_delta) override;
	virtual bool ChatCompletionStreamWithReasoning(const Vector<ChatMessage>& messages,
	                                               const Vector<Tool*>& tools,
	                                               const String& model,
	                                               ChatMessage& response_msg,
	                                               Function<void(const String&)> on_text_delta,
	                                               Function<void(const String&)> on_reasoning_delta) override;

	virtual bool LoadApiKey() override;
	virtual Vector<String> GetAllowedModels() override;
	virtual void SetCancelToken(std::atomic<bool>* token) override { cancel_token = token; }

	static String NormalizeModelSlug(const String& model);
	static Vector<String> ExtractTextActions(const String& content);
	static bool IsReasoningModel(const String& model);
	// Adds "shell" tool calls for the ```bash / ```sh / ```mswea_bash_command blocks of a reply without tool calls.
	static void ApplyTextActionFallback(ChatMessage& msg);
	static String ToolsJson(const Vector<Tool*>& tools);   // the OpenAI "tools" array

	virtual GenerationUsage GetLastUsage() const override { return last_result.usage; }

	AiProvider GetAiProvider() const;  // endpoint, key and models as an AiProvider
	ChatOptions GetOptions(const String& model, const Vector<Tool*>& tools) const;

private:
	bool ChatCompletionInternal(const Vector<ChatMessage>& messages, const Vector<Tool*>& tools,
	                            const String& model, ChatMessage& response_msg,
	                            Function<void(const String&)> on_text_delta, bool stream,
	                            Function<void(const String&)> on_reasoning_delta = {});
};

#endif
