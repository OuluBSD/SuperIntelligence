#ifndef _SuperIntelligence_Provider_Chat_h_
#define _SuperIntelligence_Provider_Chat_h_

// Chat completions against OpenAI-compatible servers (AiProvider): OpenAI, OpenRouter, llama.cpp, vLLM, Ollama...
// Streaming (server-sent events) or not, cancellable, with model fallback. Blocking: run it on a worker thread
// in a GUI.
//
// OpenRouter (base URL https://openrouter.ai/api/v1, see OpenRouterPreset):
//   - the key is usually ${file:~/openrouter-apikey.txt} (ExpandValueRefs), so it never enters a settings file;
//   - models_file lists candidate models (comma or newline separated, e.g. ~/openrouter-models.txt);
//     when a model is rate limited, overloaded or unavailable (HTTP 404, 408, 429, 5xx, or an
//     error before any text) the next candidate is tried, and each request also carries OpenRouter's
//     "models" routing array (the current model plus up to two following candidates);
//   - candidates are used exactly as listed: a ":free" model never falls back to its paid variant;
//   - a model that a 400 names as unusable (not a chat model, invalid id) is dropped and the request retried;
//   - no identifying headers (HTTP-Referer, X-Title) are sent.

NAMESPACE_UPP

// ${secret:NAME} lookup for ExpandValueRefs; empty = no secret store (the reference expands to nothing).
typedef Function<String (const String& name)> SecretLookup;

String ExpandHomePath(const String& path);           // "~" and "~/..." -> the home directory
// Expands ${secret:NAME} (through secrets), ${file:PATH} (the trimmed file contents) and ${ENV_VAR} in s,
// then "~/" at its start. Used for API keys, so that keys stay out of settings files.
String ExpandValueRefs(const String& s, const SecretLookup& secrets = SecretLookup());

// Server-sent events: appends data to buffer and calls on_event for every complete "data:" line that holds a
// JSON object. A partial line stays in buffer for the next call. "[DONE]" sets *done. False if some line was
// not valid JSON.
bool ParseSseEvents(String& buffer, const String& data, Function<void (const Value&)> on_event, bool *done = nullptr);

struct ChatOptions {
	String model;                      // empty = provider.model, else the first candidate
	String models;                     // candidates (comma or newline separated); empty = provider.models_file
	double temperature = -1;           // < 0 = server default (not sent)
	int    max_tokens = 0;             // 0 = server default
	int    timeout_s = 120;            // per attempt
	bool   stream = true;
	bool   fallback = true;            // try the next candidates
	int    max_attempts = 6;           // models that answer or fail slowly; 404, 429 and non-chat 400 are not counted
	int    net_retry_waits = 20;       // extra waits when a request fails at TRANSPORT level (no HTTP reply at all:
	                                   // connect/DNS/reset/timeout). Each wait retries the SAME candidate after an
	                                   // escalating delay and consumes no model budget; 0 disables the waiting.
	int    net_retry_base_s = 5;       // first wait in seconds; doubles per consecutive wait ...
	int    net_retry_cap_s = 60;       // ... up to this ceiling per wait
	String tools_json;                 // OpenAI "tools" array (JSON), empty = no tools
	String reasoning;                  // "" = the model's default; "off", "minimal", "low", "medium", "high":
	                                   // sent as {"reasoning": ...} (OpenRouter; other servers ignore it).
	                                   // Reasoning models may spend all max_tokens thinking and return no text.
	bool   include_reasoning = false;  // return the reasoning text (ChatResult::reasoning) instead of hiding it
};

struct ChatAttempt : Moveable<ChatAttempt> {
	String model;
	int    status = 0;                 // HTTP status, 0 = transport error
	String error;
};

struct ChatResult {
	bool   ok = false;
	bool   cancelled = false;
	String text;
	String reasoning;                  // with ChatOptions::include_reasoning
	String id;                         // the generation id (OpenRouter "gen-...")
	String model;                      // the model that answered (from the reply when it says)
	String provider;                   // the upstream provider, when the server says (OpenRouter)
	String finish_reason;              // "stop", "length", "tool_calls", ...
	GenerationUsage usage;
	int64  elapsed_ms = 0;
	int    status = 0;                 // HTTP status of the last attempt
	String error;
	Vector<ChatAttempt> attempts;      // every request made, in order
	Vector<ToolCall>    tool_calls;    // the model asks for these (finish_reason "tool_calls")

	ChatResult() = default;
	ChatResult(const ChatResult& r) { *this = r; }
	ChatResult(ChatResult&&) = default;
	ChatResult& operator=(const ChatResult& r);
	ChatResult& operator=(ChatResult&&) = default;

	ChatMessage GetMessage() const;    // the assistant message: text, reasoning, tool calls
};

// Accumulates streamed tool call deltas (choices[0].delta.tool_calls) or whole calls (message.tool_calls).
void AddToolCallDeltas(Vector<ToolCall>& calls, const Value& deltas);

// OpenRouter defaults: key and model list from the given files ("~/" allowed).
AiProvider OpenRouterPreset(const String& key_file = "~/openrouter-apikey.txt",
                            const String& models_file = "~/openrouter-models.txt");
// A model list: comma or newline separated, "#" lines skipped, "openrouter/" prefixes dropped, no duplicates.
Vector<String> ParseModelList(const String& text);
// The models to try in order: model or p.model first, then models (if given) or p.models_file. No duplicates.
Vector<String> ChatCandidates(const AiProvider& p, const String& model, const String& models = String());
// The JSON body of one /chat/completions request; routing = OpenRouter "models" array (may be empty).
String ChatRequestJson(const Vector<ChatMessage>& messages, const String& model, const Vector<String>& routing,
                       const ChatOptions& opt);
// A whole (non-streamed) reply into r: text, reasoning, tool calls, model, id, usage. False with r.error for an
// error object (OpenRouter reports provider failures with HTTP 200) or a reply without choices.
bool   ParseChatReply(const String& json, ChatResult& r);
// True when a failed attempt should move on to the next model.
bool   ChatShouldFallBack(int http_status);
// A 400 about the model, not the request (speech/embedding model, reasoning mandatory, tools only):
// skipped like a gone model, not counted in max_attempts.
bool   ChatWrongModel(int http_status, const String& error);
// The model a 400 names as unusable: "<id> is not a valid model ID" or "<id> is a text-to-speech (embedding,
// decisions...) model and cannot be used with the chat/completions endpoint". OpenRouter fails the whole request
// when such a model is only in the routing array, so ChatCompletion drops it and retries. Empty if none.
String ChatInvalidModel(int http_status, const String& error);

// on_text gets each piece of streamed text (or the whole text without streaming). Text that has already been
// passed to on_text is never thrown away for a fallback: an error after it ends the call. on_reasoning gets each
// piece of streamed reasoning (with ChatOptions::include_reasoning), or the whole reasoning without streaming.
// on_retry reports every transport-level backoff wait before it happens: (wait_no, delay_seconds, reason) —
// the turn stays alive through network outages instead of burning all model candidates in a second.
ChatResult ChatCompletion(const AiProvider& p, const SecretLookup& secrets, const Vector<ChatMessage>& messages,
                          const ChatOptions& opt, Function<void (const String&)> on_text = {},
                          std::atomic<bool> *cancel = nullptr, Function<void (const String&)> on_reasoning = {},
                          Function<void (int wait_no, int delay_s, const String& reason)> on_retry = {});

// The provider's model list (GET <base>/v1/models, public on OpenRouter). free_only keeps OpenRouter ":free"
// models that output text; "~" aliases (moving targets) are left out. Empty + error on failure.
struct ModelInfo : Moveable<ModelInfo> {
	String id;
	int    context_length = 0;
	bool   reasoning = false;          // supports the "reasoning" parameter
};
// The key (api_key expanded with secrets) is sent when there is one (OpenAI requires it; OpenRouter does not).
Vector<ModelInfo> ListModels(const AiProvider& p, bool free_only, String& error, int timeout_ms = 20000,
                             const SecretLookup& secrets = SecretLookup());
Vector<ModelInfo> ParseModelsReply(const String& json, bool free_only);

// GET /api/v1/key of OpenRouter: checks the key without spending anything. Never contains the key.
struct OpenRouterKeyInfo {
	bool   ok = false;
	String error;
	String label;                      // OpenRouter's masked label of the key
	double usage = 0;                  // credits used
	double limit = -1;                 // -1 = no limit
	double limit_remaining = -1;
	bool   is_free_tier = false;
	String Describe() const;
};
OpenRouterKeyInfo CheckOpenRouterKey(const AiProvider& p, const SecretLookup& secrets, int timeout_ms = 15000,
                                     std::atomic<bool> *cancel = nullptr);

END_UPP_NAMESPACE

#endif
