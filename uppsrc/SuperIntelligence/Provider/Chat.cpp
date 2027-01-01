#include "Provider.h"

NAMESPACE_UPP

const char *MessageRoleName(MessageRole r)
{
	switch(r) {
	case MessageRole::SYSTEM:    return "system";
	case MessageRole::ASSISTANT: return "assistant";
	case MessageRole::TOOL:      return "tool";
	default:                     return "user";
	}
}

MessageRole ParseMessageRole(const String& name)
{
	String n = ToLower(TrimBoth(name));
	if(n == "system")    return MessageRole::SYSTEM;
	if(n == "assistant") return MessageRole::ASSISTANT;
	if(n == "tool")      return MessageRole::TOOL;
	return MessageRole::USER;
}

String ExpandHomePath(const String& path)
{
	if(path == "~")
		return GetHomeDirectory();
	if(path.StartsWith("~/"))
		return AppendFileName(GetHomeDirectory(), path.Mid(2));
	return path;
}

String ExpandValueRefs(const String& s, const SecretLookup& secrets)
{
	String out;
	int i = 0;
	while(i < s.GetCount()) {
		if(s[i] == '$' && i + 1 < s.GetCount() && s[i + 1] == '{') {
			int e = s.Find('}', i + 2);
			if(e > 0) {
				String name = s.Mid(i + 2, e - i - 2);
				if(name.StartsWith("secret:"))
					out << (secrets ? secrets(name.Mid(7)) : String());
				else if(name.StartsWith("file:")) {
					String f = LoadFile(ExpandHomePath(TrimBoth(name.Mid(5))));
					out << (f.IsVoid() ? String() : TrimBoth(f));
				}
				else
					out << GetEnv(name);
				i = e + 1;
				continue;
			}
		}
		out.Cat(s[i++]);
	}
	return ExpandHomePath(out);
}

bool ParseSseEvents(String& buffer, const String& data, Function<void (const Value&)> on_event, bool *done)
{
	buffer.Cat(data);
	bool ok = true;
	for(;;) {
		int lf = buffer.Find('\n');
		if(lf < 0)
			break;
		String line = TrimRight(buffer.Left(lf));
		buffer.Remove(0, lf + 1);
		if(!line.StartsWith("data:"))
			continue;              // blank separators, comments, "event:" lines
		String payload = TrimBoth(line.Mid(5));
		if(payload == "[DONE]") {
			if(done)
				*done = true;
			continue;
		}
		if(payload.IsEmpty())
			continue;
		Value v = ParseJSON(payload);
		if(IsError(v) || !IsValueMap(v)) {
			ok = false;
			continue;
		}
		if(on_event)
			on_event(v);
	}
	return ok;
}

ChatResult& ChatResult::operator=(const ChatResult& r)
{
	if(this == &r)
		return *this;
	ok = r.ok;
	cancelled = r.cancelled;
	text = r.text;
	reasoning = r.reasoning;
	id = r.id;
	model = r.model;
	provider = r.provider;
	finish_reason = r.finish_reason;
	usage = r.usage;
	elapsed_ms = r.elapsed_ms;
	status = r.status;
	error = r.error;
	attempts = clone(r.attempts);
	tool_calls = clone(r.tool_calls);
	return *this;
}

ChatMessage ChatResult::GetMessage() const
{
	ChatMessage m(MessageRole::ASSISTANT, text);
	m.reasoning = reasoning;
	m.tool_calls = clone(tool_calls);
	return m;
}

AiProvider OpenRouterPreset(const String& key_file, const String& models_file)
{
	AiProvider p;
	p.id = "openrouter";
	p.name = "OpenRouter";
	p.type = AiProvider::GENERIC_OPENAI;
	p.base_url = "https://openrouter.ai/api/v1";
	p.api_key = "${file:" + key_file + "}";
	p.models_file = models_file;
	return p;
}

Vector<String> ParseModelList(const String& text)
{
	Vector<String> out;
	String t = text;
	t.Replace("\r", "");
	t.Replace("\n", ",");
	for(String m : Split(t, ',')) {
		m = TrimBoth(m);
		if(m.StartsWith("openrouter/"))
			m = m.Mid(11);
		if(m.GetCount() && !m.StartsWith("#") && FindIndex(out, m) < 0)
			out.Add(m);
	}
	return out;
}

Vector<String> ChatCandidates(const AiProvider& p, const String& model, const String& models)
{
	Vector<String> out;
	auto add = [&](const String& m) {
		String s = TrimBoth(m);
		if(s.StartsWith("openrouter/"))
			s = s.Mid(11);
		if(s.GetCount() && FindIndex(out, s) < 0)
			out.Add(s);
	};
	add(model);
	add(p.model);
	if(models.GetCount())
		for(const String& m : ParseModelList(models))
			add(m);
	else if(p.models_file.GetCount())
		for(const String& m : ParseModelList(LoadFile(ExpandHomePath(p.models_file))))
			add(m);
	return out;
}

String ChatRequestJson(const Vector<ChatMessage>& messages, const String& model, const Vector<String>& routing,
                       const ChatOptions& opt)
{
	JsonArray msgs;
	for(const ChatMessage& m : messages) {
		Json jm;
		jm("role", MessageRoleName(m.role))("content", m.content);
		if(m.tool_call_id.GetCount())
			jm("tool_call_id", m.tool_call_id);
		if(m.tool_calls.GetCount()) {
			JsonArray a;
			for(const ToolCall& c : m.tool_calls)
				a << Json("id", c.id)("type", "function")("function", Json("name", c.name)("arguments", c.arguments));
			jm("tool_calls", a);
		}
		msgs << jm;
	}
	Json j;
	j("model", model);
	if(routing.GetCount() > 1) {
		JsonArray r;
		for(const String& m : routing)
			r << m;
		j("models", r);
	}
	j("messages", msgs);
	if(opt.temperature >= 0)
		j("temperature", opt.temperature);
	if(opt.max_tokens > 0)
		j("max_tokens", opt.max_tokens);
	if(opt.stream)
		j("stream", true);
	if(opt.tools_json.GetCount())
		j.CatRaw("tools", opt.tools_json);
	if(opt.reasoning == "off")
		j("reasoning", Json("enabled", false));
	else if(opt.reasoning.GetCount()) {
		if(opt.include_reasoning)
			j("reasoning", Json("effort", opt.reasoning));
		else
			j("reasoning", Json("effort", opt.reasoning)("exclude", true));
	}
	if(opt.include_reasoning)
		j("include_reasoning", true);
	return j;
}

void AddToolCallDeltas(Vector<ToolCall>& calls, const Value& deltas)
{
	if(!IsValueArray(deltas))
		return;
	for(int i = 0; i < deltas.GetCount(); i++) {
		Value d = deltas[i];
		int ix = IsNull(d["index"]) ? calls.GetCount() : (int)d["index"];
		if(ix < 0 || ix > 64)
			continue;
		if(ix >= calls.GetCount())
			calls.SetCount(ix + 1);
		ToolCall& c = calls[ix];
		if(!IsNull(d["id"]) && AsString(d["id"]).GetCount())
			c.id = d["id"];
		Value f = d["function"];
		if(!IsNull(f["name"]) && AsString(f["name"]).GetCount())
			c.name = f["name"];
		if(!IsNull(f["arguments"]))
			c.arguments << AsString(f["arguments"]);
	}
}

bool ChatWrongModel(int status, const String& error)
{
	String e = ToLower(error);
	return status == 400 && (e.Find("cannot be used with the chat/completions") >= 0
	                         || e.Find("reasoning is mandatory") >= 0 || e.Find("requires a non-empty 'tools'") >= 0);
}

String ChatInvalidModel(int status, const String& error)
{
	if(status != 400)
		return String();
	int q = error.Find(" is not a valid model ID");
	if(q < 0 && error.Find("cannot be used with the chat/completions") >= 0)
		q = error.Find(" is a");
	if(q < 0)
		return String();
	String s = TrimRight(error.Left(q));
	int b = max(s.ReverseFind(' '), s.ReverseFind('"'));
	return TrimBoth(b >= 0 ? s.Mid(b + 1) : s);
}

bool ChatShouldFallBack(int status)
{
	// 0 = no reply at all; 404 = model or endpoint not available; 408 timeout; 429 rate limited;
	// 5xx = provider down or overloaded. 400/401/402/403 are about the request, key or credits:
	// another model would fail the same way.
	return status == 0 || status == 404 || status == 408 || status == 429 || status >= 500;
}

static String sErrorText(const Value& e)
{
	if(IsValueMap(e)) {
		String msg = e["message"];
		Value meta = e["metadata"];
		if(IsValueMap(meta) && !IsNull(meta["raw"]))
			msg << " (" << AsString(meta["raw"]).Left(200) << ")";
		return msg.GetCount() ? msg : AsJSON(e).Left(300);
	}
	return AsString(e).Left(300);
}

static void sReadMeta(const Value& v, ChatResult& r)
{
	if(!IsNull(v["id"]) && AsString(v["id"]).GetCount())
		r.id = v["id"];
	if(!IsNull(v["provider"]) && AsString(v["provider"]).GetCount())
		r.provider = v["provider"];
	Value u = v["usage"];
	if(!IsValueMap(u))
		return;
	if(!IsNull(u["prompt_tokens"]))
		r.usage.prompt_tokens = u["prompt_tokens"];
	if(!IsNull(u["completion_tokens"]))
		r.usage.completion_tokens = u["completion_tokens"];
	if(!IsNull(u["total_tokens"]))
		r.usage.total_tokens = u["total_tokens"];
	else
		r.usage.total_tokens = r.usage.prompt_tokens + r.usage.completion_tokens;
	if(!IsNull(u["cost"]))
		r.usage.cost = u["cost"];
	else if(!IsNull(u["total_cost"]))
		r.usage.cost = u["total_cost"];
}

static void sFinishCalls(Vector<ToolCall>& calls, ChatResult& r)
{
	for(ToolCall& c : calls)
		if(c.name.GetCount()) {
			if(c.id.IsEmpty())
				c.id = Format("call_%d", r.tool_calls.GetCount() + 1);
			r.tool_calls.Add(c);
		}
}

bool ParseChatReply(const String& json, ChatResult& r)
{
	Value v = ParseJSON(json);
	if(!IsValueMap(v)) {
		r.error = "invalid reply";
		return false;
	}
	if(!IsNull(v["error"])) {
		r.error = sErrorText(v["error"]);
		return false;
	}
	if(!IsNull(v["model"]))
		r.model = v["model"];
	sReadMeta(v, r);
	Value ch = v["choices"];
	if(!IsValueArray(ch) || ch.GetCount() == 0) {
		r.error = "reply has no choices";
		return false;
	}
	Value msg = ch[0]["message"];
	r.text = IsString(msg["content"]) ? String(msg["content"]) : String();
	if(!IsNull(msg["reasoning"]))
		r.reasoning = AsString(msg["reasoning"]);
	Vector<ToolCall> calls;
	AddToolCallDeltas(calls, msg["tool_calls"]);
	r.tool_calls.Clear();
	sFinishCalls(calls, r);
	if(!IsNull(ch[0]["finish_reason"]))
		r.finish_reason = ch[0]["finish_reason"];
	return true;
}

ChatResult ChatCompletion(const AiProvider& p, const SecretLookup& secrets, const Vector<ChatMessage>& messages,
                          const ChatOptions& opt, Function<void (const String&)> on_text, std::atomic<bool> *cancel,
                          Function<void (const String&)> on_reasoning,
                          Function<void (int wait_no, int delay_s, const String& reason)> on_retry)
{
	ChatResult r;
	int64 t0 = msecs();
	Vector<String> candidates = ChatCandidates(p, opt.model, opt.models);
	if(p.base_url.IsEmpty())
		r.error = "provider " + Nvl(p.id, p.name) + " has no base URL";
	else if(candidates.IsEmpty())
		r.error = "no model: set the provider's model or models file";
	if(r.error.GetCount())
		return r;
	String key = ExpandValueRefs(p.api_key, secrets);
	bool openrouter = p.IsOpenRouter();
	String url = p.GetChatEndpoint();
	int budget = opt.fallback ? max(1, opt.max_attempts) : 1;   // gone / non-chat models don't count
	int attempts = opt.fallback ? candidates.GetCount() : 1;
	int net_waits = 0;    // transport-level backoff waits used so far (separate from the model budget)

	ChatOptions ropt = opt;            // reasoning may change per model
	bool reasoning_retry = false;
	for(int a = 0; a < attempts && budget > 0; a++) {
		ropt.reasoning = reasoning_retry ? String("low") : opt.reasoning;
		const String& model = candidates[a];
		Vector<String> routing;
		if(openrouter && opt.fallback) {
			routing.Add(model);
			for(int k = a + 1; k < candidates.GetCount() && routing.GetCount() < 3; k++)
				routing.Add(candidates[k]);
		}
		HttpRequest h(url);
		h.POST();
		h.ContentType("application/json");
		if(key.GetCount())
			h.Header("Authorization", "Bearer " + key);
		if(p.proxy.GetCount())
			h.Proxy(p.proxy);
		h.PostData(ChatRequestJson(messages, model, routing, ropt));
		h.Timeout(opt.timeout_s * 1000);
		h.RequestTimeout(opt.timeout_s * 1000);
		h.MaxContentSize(64 * 1024 * 1024);
		if(cancel)
			h.WhenWait = [&] { if(*cancel) h.Abort(); };

		String text, reasoning, sse, stream_error, served_model;
		Vector<ToolCall> calls;
		bool delivered = false;    // text already given to on_text
		if(opt.stream) {
			h.WhenContent = [&](const void *ptr, int size) {
				if(cancel && *cancel) {
					h.Abort();
					return;
				}
				ParseSseEvents(sse, String((const char *)ptr, size), [&](const Value& v) {
					if(cancel && *cancel)
						return;
					if(!IsNull(v["error"])) {
						stream_error = sErrorText(v["error"]);
						return;
					}
					if(!IsNull(v["model"]))
						served_model = v["model"];
					sReadMeta(v, r);
					Value ch = v["choices"];
					if(IsValueArray(ch) && ch.GetCount()) {
						Value delta = ch[0]["delta"];
						AddToolCallDeltas(calls, delta["tool_calls"]);
						if(!IsNull(delta["reasoning"])) {
							String piece = AsString(delta["reasoning"]);
							reasoning << piece;
							if(on_reasoning && piece.GetCount())
								on_reasoning(piece);
						}
						String piece = delta["content"];
						if(piece.GetCount()) {
							text.Cat(piece);
							delivered = true;
							if(on_text)
								on_text(piece);
						}
						if(!IsNull(ch[0]["finish_reason"]))
							r.finish_reason = ch[0]["finish_reason"];
					}
				});
			};
		}
		String body = h.Execute();
		ChatAttempt& at = r.attempts.Add();
		at.model = model;
		at.status = h.GetStatusCode();
		if(cancel && *cancel) {
			r.cancelled = true;
			r.text = text;
			r.model = Nvl(served_model, model);
			r.error = at.error = "cancelled";
			break;
		}
		if(h.IsError() || !h.IsSuccess()) {
			if(h.IsError() && !h.GetStatusCode()) {
				at.status = 0;
				at.error = h.GetErrorDesc();
			}
			else {
				String detail = h.GetContent();
				Value e = ParseJSON(detail);
				at.error = Format("HTTP %d %s", at.status, h.GetReasonPhrase());
				if(IsValueMap(e) && !IsNull(e["error"]))
					at.error << ": " << sErrorText(e["error"]);
				else if(TrimBoth(detail).GetCount())
					at.error << ": " << TrimBoth(detail.Left(300));
			}
			if(at.status == 0 && !delivered && opt.net_retry_waits > 0 && net_waits < opt.net_retry_waits) {
				// No HTTP reply at all: the network (or the server process) is down. Every candidate is
				// equally unreachable, so wait with an escalating, cancellable backoff and retry the SAME
				// candidate instead of burning the model budget through dead DNS in under a second.
				int base = opt.net_retry_base_s > 0 ? opt.net_retry_base_s : 5;
				int cap  = opt.net_retry_cap_s  > 0 ? opt.net_retry_cap_s  : 60;
				int delay = min(cap, base << min(net_waits, 6));
				net_waits++;
				LOG("ChatCompletion: transport failure (" << at.error << "); waiting " << delay
				    << "s before retry " << net_waits << "/" << opt.net_retry_waits << " of " << model);
				if(on_retry)
					on_retry(net_waits, delay, at.error);
				for(int waited_ms = 0; waited_ms < delay * 1000; waited_ms += 250) {
					if(cancel && *cancel)
						break;
					Sleep(min(250, delay * 1000 - waited_ms));
				}
				if(cancel && *cancel) {
					r.cancelled = true;
					r.text = text;
					r.model = model;
					r.error = at.error = "cancelled";
					break;
				}
				a--;    // stay on this candidate; the loop's a++ nets out
				continue;
			}
			String invalid = ChatInvalidModel(at.status, at.error);
			int k = invalid.GetCount() && !delivered ? FindIndex(candidates, invalid) : -1;
			if(k >= 0) {                   // a gone model (maybe only in the routing array): drop it, retry
				candidates.Remove(k);
				attempts = opt.fallback ? candidates.GetCount() : min(1, candidates.GetCount());
				a = k < a ? a - 2 : a - 1;
				continue;
			}
			if(!delivered && !reasoning_retry && opt.reasoning == "off" && at.status == 400
			   && ToLower(at.error).Find("reasoning is mandatory") >= 0) {
				reasoning_retry = true;    // the same model again with short, hidden reasoning
				a--;
				continue;
			}
			reasoning_retry = false;
			bool wrong_model = ChatWrongModel(at.status, at.error);
			if(delivered || (!ChatShouldFallBack(at.status) && !wrong_model))
				break;
			if(at.status != 404 && at.status != 429 && !wrong_model)
				budget--;          // these fail at once: skipping them is cheap
			continue;
		}
		if(!opt.stream) {
			ChatResult reply;
			if(!ParseChatReply(body, reply)) {
				at.error = reply.error;
				budget--;
				continue;          // OpenRouter reports provider failures with 200 and an error object
			}
			if(on_reasoning && reply.reasoning.GetCount())
				on_reasoning(reply.reasoning);
			if(on_text && reply.text.GetCount())
				on_text(reply.text);
			delivered = true;
			r.id = reply.id;
			r.provider = reply.provider;
			r.usage = reply.usage;
			r.finish_reason = reply.finish_reason;
			served_model = reply.model;
			text = reply.text;
			reasoning = reply.reasoning;
			calls = pick(reply.tool_calls);
		}
		else if(stream_error.GetCount()) {
			at.error = stream_error;
			if(delivered) {
				r.text = text;
				break;
			}
			budget--;
			continue;
		}
		reasoning_retry = false;
		r.ok = true;
		sFinishCalls(calls, r);
		r.text = TrimBoth(text);
		r.reasoning = TrimBoth(reasoning);
		r.model = Nvl(served_model, model);
		break;
	}
	r.elapsed_ms = msecs() - t0;
	if(r.attempts.GetCount())
		r.status = r.attempts.Top().status;
	if(!r.ok && !r.cancelled && r.attempts.GetCount()) {
		const ChatAttempt& last = r.attempts.Top();
		r.error = last.model + ": " + last.error;
		if(r.attempts.GetCount() > 1)
			r.error << Format(" (%d models tried)", r.attempts.GetCount());
	}
	return r;
}

Vector<ModelInfo> ParseModelsReply(const String& json, bool free_only)
{
	Vector<ModelInfo> out;
	Value d = ParseJSON(json)["data"];
	if(!IsValueArray(d))
		return out;
	for(int i = 0; i < d.GetCount(); i++) {
		Value m = d[i];
		String id = m["id"];
		if(id.IsEmpty() || (free_only && (!id.EndsWith(":free") || id.StartsWith("~"))))
			continue;
		Value outm = m["architecture"]["output_modalities"];
		bool text = !IsValueArray(outm);
		for(int k = 0; IsValueArray(outm) && k < outm.GetCount(); k++)
			if(outm[k] == "text")
				text = true;
		if(!text || (free_only && id.Find("toolcall") >= 0))   // tool-call-only models cannot answer in text
			continue;
		ModelInfo& mi = out.Add();
		mi.id = id;
		if(!IsNull(m["context_length"]))
			mi.context_length = m["context_length"];
		Value sp = m["supported_parameters"];
		for(int k = 0; IsValueArray(sp) && k < sp.GetCount(); k++)
			if(sp[k] == "reasoning")
				mi.reasoning = true;
	}
	Sort(out, [](const ModelInfo& a, const ModelInfo& b) { return a.id < b.id; });
	return out;
}

Vector<ModelInfo> ListModels(const AiProvider& p, bool free_only, String& error, int timeout_ms,
                             const SecretLookup& secrets)
{
	HttpRequest h(p.GetEndpoint("/v1/models"));
	String key = ExpandValueRefs(p.api_key, secrets);
	if(key.GetCount())
		h.Header("Authorization", "Bearer " + key);
	h.Timeout(timeout_ms);
	h.RequestTimeout(timeout_ms);
	h.MaxContentSize(64 * 1024 * 1024);
	if(p.proxy.GetCount())
		h.Proxy(p.proxy);
	String body = h.Execute();
	if(!h.IsSuccess()) {
		error = h.IsError() && !h.GetStatusCode() ? h.GetErrorDesc() : Format("HTTP %d %s", h.GetStatusCode(), h.GetReasonPhrase());
		return Vector<ModelInfo>();
	}
	Vector<ModelInfo> r = ParseModelsReply(body, free_only);
	if(r.IsEmpty())
		error = "no models in the reply";
	return r;
}

String OpenRouterKeyInfo::Describe() const
{
	if(!ok)
		return error;
	String s = "key " + Nvl(label, String("(no label)"));
	s << Format(", used %.4f", usage);
	if(limit >= 0)
		s << Format(" of %.2f (%.4f left)", limit, limit_remaining);
	else
		s << ", no limit";
	if(is_free_tier)
		s << ", free tier";
	return s;
}

OpenRouterKeyInfo CheckOpenRouterKey(const AiProvider& p, const SecretLookup& secrets, int timeout_ms,
                                     std::atomic<bool> *cancel)
{
	OpenRouterKeyInfo k;
	String key = ExpandValueRefs(p.api_key, secrets);
	if(key.IsEmpty()) {
		k.error = "no API key (" + Nvl(p.api_key, String("empty")) + ")";
		return k;
	}
	HttpRequest h(p.GetEndpoint("/v1/key"));
	h.Header("Authorization", "Bearer " + key);
	h.Timeout(timeout_ms);
	h.RequestTimeout(timeout_ms);
	if(p.proxy.GetCount())
		h.Proxy(p.proxy);
	if(cancel)
		h.WhenWait = [&] { if(*cancel) h.Abort(); };
	String body = h.Execute();
	if(!h.IsSuccess()) {
		k.error = h.IsError() && !h.GetStatusCode() ? h.GetErrorDesc()
		          : Format("HTTP %d %s", h.GetStatusCode(), h.GetReasonPhrase());
		Value e = ParseJSON(h.GetContent());
		if(IsValueMap(e) && !IsNull(e["error"]))
			k.error << ": " << sErrorText(e["error"]);
		return k;
	}
	Value d = ParseJSON(body)["data"];
	if(!IsValueMap(d)) {
		k.error = "unexpected reply from /key";
		return k;
	}
	k.ok = true;
	k.label = d["label"];
	if(!IsNull(d["usage"]))
		k.usage = d["usage"];
	if(!IsNull(d["limit"]))
		k.limit = d["limit"];
	if(!IsNull(d["limit_remaining"]))
		k.limit_remaining = d["limit_remaining"];
	k.is_free_tier = d["is_free_tier"] == true;
	return k;
}

END_UPP_NAMESPACE
