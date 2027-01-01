// Headless checks of the shared chat code: SuperIntelligence/Provider (ChatCompletion and friends) and
// SuperIntelligence/Conversation. Most cases come from PersonalIntelligence's PersonalCoreCheck, where the code
// was written. A fake HTTP server stands in for OpenRouter; --openrouter also talks to the real one (free models
// from ~/openrouter-models.txt, key ~/openrouter-apikey.txt).
#include <SuperIntelligence/Conversation/Conversation.h>

using namespace Upp;

static int sFailures;

#define CHECK(cond, msg) \
	do { if(cond) Cout() << "OK   " << msg << "\n"; \
	     else { Cout() << "FAIL " << msg << "\n"; sFailures++; } } while(0)

static void sFakeLlamaServer(TcpSocket& listener, const Vector<String>& pieces, int pause_ms, String& request,
                             bool chunked = true)
{
	TcpSocket s;
	for(;;) {                          // a /tokenize request first gets 3 tokens, then the real reply
		if(!s.Accept(listener))
			return;
		s.Timeout(5000);
		String hdr;
		while(hdr.Find("\r\n\r\n") < 0 && !s.IsEof() && !s.IsError())
			hdr.Cat(s.Get(1));
		int len = 0;
		for(const String& ln : Split(hdr, '\n'))
			if(ToLower(ln).StartsWith("content-length:"))
				len = StrInt(TrimBoth(ln.Mid(15)));
		request = hdr + s.GetAll(len);
		if(!request.StartsWith("POST /tokenize"))
			break;
		String b = "{\"tokens\":[1,2,3]}";
		s.PutAll("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " + AsString(b.GetCount())
		         + "\r\nConnection: close\r\n\r\n" + b);
		s.Close();
	}
	for(int i = 0; i < pieces.GetCount(); i++) {
		String p = pieces[i];
		if(chunked && i > 0)
			p = Format("%x\r\n", p.GetCount()) + p + "\r\n";
		if(!s.PutAll(p))
			break;
		Sleep(pause_ms);
	}
	if(chunked)
		s.PutAll("0\r\n\r\n");
	s.Close();
}

CONSOLE_APP_MAIN
{
	bool openrouter = false, keep = false;
	for(const String& a : CommandLine()) {
		if(a == "--openrouter") openrouter = true;
		else if(a == "--keep") keep = true;
	}
	String work = AppendFileName(GetTempPath(), "ChatCheck-" + AsString(getpid()));
	RealizeDirectory(work);

	// Value references, roles, messages
	{
		SetEnv("CHAT_CHECK_VAR", "envvalue");
		SecretLookup secrets = [](const String& n) { return n == "k" ? String("secretvalue") : String(); };
		CHECK(ExpandValueRefs("a ${CHAT_CHECK_VAR} ${secret:k} ${secret:missing}|", secrets) == "a envvalue secretvalue |",
		      "ExpandValueRefs: env and secrets");
		CHECK(ExpandValueRefs("~/x") == AppendFileName(GetHomeDirectory(), "x") && ExpandValueRefs("${secret:k}").IsEmpty(),
		      "ExpandValueRefs: home, no secret store");
		CHECK(ParseMessageRole("assistant") == MessageRole::ASSISTANT && ParseMessageRole("x") == MessageRole::USER
		      && String(MessageRoleName(MessageRole::TOOL)) == "tool", "message roles");
		ChatMessage m("assistant", "hi");
		m.tool_calls.Add().name = "t";
		ChatMessage l;
		LoadFromJson(l, StoreAsJson(m));
		CHECK(l.role == MessageRole::ASSISTANT && l.content == "hi" && l.tool_calls.GetCount() == 1, "ChatMessage JSON round trip");
	}

	// Providers: one config type for the Playground and PersonalIntelligence
	{
		AiProvider p;
		LoadFromJson(p, "{\"name\":\"old\",\"type\":6,\"url\":\"http://h:8000/v1/\",\"token\":\"tk\",\"priority\":3}");
		CHECK(p.base_url == "http://h:8000/v1/" && p.api_key == "tk" && p.priority == 3 && p.type == AiProvider::GENERIC_OPENAI,
		      "AiProvider reads the Playground's url/token keys");
		AiProvider q;
		LoadFromJson(q, StoreAsJson(p));
		CHECK(q.base_url == p.base_url && q.api_key == "tk" && StoreAsJson(p).Find("\"token\"") < 0, "and saves base_url/api_key");
		AiProvider e;
		e.base_url = "https://openrouter.ai/api/v1";
		CHECK(e.GetChatEndpoint() == "https://openrouter.ai/api/v1/chat/completions" && e.IsOpenRouter(), "OpenRouter endpoint");
		e.base_url = "http://llama.example:8080";
		CHECK(e.GetChatEndpoint() == "http://llama.example:8080/v1/chat/completions"
		      && e.GetEndpoint("/v1/models") == "http://llama.example:8080/v1/models", "llama.cpp endpoint gets /v1");
		e.base_url = "https://api.openai.com/";
		CHECK(e.GetChatEndpoint() == "https://api.openai.com/v1/chat/completions", "OpenAI endpoint");
	}

	// Server-sent events
	{
		String buf, text;
		int n = 0;
		bool done = false;
		auto on = [&](const Value& v) { n++; AiProvider::AddCompletionDelta(v, text); };
		ParseSseEvents(buf, "data: {\"choices\":[{\"text\":\"Hel", on, &done);
		CHECK(n == 0 && buf.GetCount(), "a partial event waits for the rest");
		ParseSseEvents(buf, "lo\"}]}\n\ndata: {\"choices\":[{\"delta\":{\"content\":\" you\"}}]}\n\ndata: [DONE]\n\n", on, &done);
		CHECK(n == 2 && text == "Hello you" && done && buf.IsEmpty(), "events split across chunks are joined: " + text);
	}

	// Replies, tool calls, reasoning
	{
		ChatResult r;
		CHECK(ParseChatReply("{\"id\":\"gen-1\",\"provider\":\"P\",\"model\":\"m\",\"choices\":[{\"message\":{\"role\":\"assistant\","
		                     "\"content\":null,\"reasoning\":\"think\",\"tool_calls\":[{\"id\":\"c1\",\"type\":\"function\","
		                     "\"function\":{\"name\":\"shell\",\"arguments\":\"{}\"}}]},\"finish_reason\":\"tool_calls\"}],"
		                     "\"usage\":{\"prompt_tokens\":4,\"completion_tokens\":1,\"total_cost\":0.5}}", r)
		      && r.id == "gen-1" && r.provider == "P" && r.reasoning == "think" && r.text.IsEmpty() && r.tool_calls.GetCount() == 1
		      && r.tool_calls[0].name == "shell" && r.usage.total_tokens == 5 && r.usage.cost == 0.5 && r.finish_reason == "tool_calls",
		      "ParseChatReply: tool calls, reasoning, generation id, usage");
		ChatResult bad;
		CHECK(!ParseChatReply("{\"error\":{\"message\":\"Provider returned error\"}}", bad) && bad.error == "Provider returned error",
		      "ParseChatReply: an error object");
		ChatMessage am = r.GetMessage();
		CHECK(am.role == MessageRole::ASSISTANT && am.tool_calls.GetCount() == 1 && am.reasoning == "think", "the assistant message of a result");
		Vector<ToolCall> calls;
		AddToolCallDeltas(calls, ParseJSON("[{\"index\":0,\"id\":\"c1\",\"function\":{\"name\":\"read\",\"arguments\":\"{\\\"pa\"}}]"));
		AddToolCallDeltas(calls, ParseJSON("[{\"index\":0,\"function\":{\"arguments\":\"th\\\":\\\"x\\\"}\"}}]"));
		CHECK(calls.GetCount() == 1 && calls[0].id == "c1" && calls[0].arguments == "{\"path\":\"x\"}", "streamed tool call deltas joined");
		Vector<ChatMessage> msgs;
		ChatMessage tm(MessageRole::ASSISTANT, "");
		tm.tool_calls = clone(calls);
		msgs.Add(tm);
		ChatMessage res("tool", "result");
		res.tool_call_id = "c1";
		msgs.Add(res);
		ChatOptions to;
		to.tools_json = "[{\"type\":\"function\",\"function\":{\"name\":\"read\",\"parameters\":{}}}]";
		to.reasoning = "high";
		to.include_reasoning = true;
		Value rq = ParseJSON(ChatRequestJson(msgs, "m", Vector<String>(), to));
		CHECK(rq["tools"].GetCount() == 1 && rq["messages"][0]["tool_calls"][0]["function"]["name"] == "read"
		      && rq["messages"][1]["tool_call_id"] == "c1" && rq["messages"][1]["role"] == "tool"
		      && rq["include_reasoning"] == true && rq["reasoning"]["effort"] == "high" && IsNull(rq["reasoning"]["exclude"]),
		      "tool calls, results and visible reasoning in the request");
		AiProvider cp;
		cp.model = "openrouter/a/b";
		Vector<String> c = ChatCandidates(cp, "", "x/y, a/b\nz/w");
		CHECK(c.GetCount() == 3 && c[0] == "a/b" && c[1] == "x/y", "explicit candidates, openrouter/ prefix dropped: " + Join(c, " "));
	}

	// AI chat (OpenAI compatible, OpenRouter): key files, model candidates, fallback, streaming
	{
		String keyfile = AppendFileName(work, "key.txt");
		SaveFile(keyfile, "  sk-test-123\n");
		CHECK(ExpandValueRefs("${file:" + keyfile + "}") == "sk-test-123" && ExpandValueRefs("${file:/nonexistent/k}").IsEmpty(),
		         "${file:PATH} expands to the trimmed file contents");
		Vector<String> ml = ParseModelList("a/x:free, b/y:free\nopenrouter/c/z,a/x:free,\n");
		CHECK(ml.GetCount() == 3 && ml[0] == "a/x:free" && ml[2] == "c/z", "model list parsing: " + Join(ml, " "));
		String mfile = AppendFileName(work, "models.txt");
		SaveFile(mfile, "m/one:free,m/two:free,m/three:free");
		AiProvider pr = OpenRouterPreset(keyfile, mfile);
		CHECK(pr.IsOpenRouter() && pr.api_key == "${file:" + keyfile + "}" && pr.model.IsEmpty(),
		         "OpenRouter preset keeps the key in its file");
		Vector<String> c = ChatCandidates(pr, "m/two:free");
		CHECK(c.GetCount() == 3 && c[0] == "m/two:free" && c[1] == "m/one:free" && FindIndex(c, "m/two") < 0,
		         "candidates: requested model first, never a paid variant of a :free model: " + Join(c, " "));
		Vector<ChatMessage> msgs;
		msgs.Add(ChatMessage("user", "Say hi"));
		ChatOptions o;
		o.temperature = 0.2;
		Value rq = ParseJSON(ChatRequestJson(msgs, "m/one:free", Vector<String>() << "m/one:free" << "m/two:free", o));
		ChatOptions ro;
		ro.reasoning = "off";
		Value rq_off = ParseJSON(ChatRequestJson(msgs, "m", Vector<String>(), ro));
		ro.reasoning = "low";
		Value rq_low = ParseJSON(ChatRequestJson(msgs, "m", Vector<String>(), ro));
		CHECK(rq_off["reasoning"]["enabled"] == false && rq_low["reasoning"]["effort"] == "low"
		         && IsNull(rq_low["models"]) && IsNull(ParseJSON(ChatRequestJson(msgs, "m", Vector<String>(), o))["reasoning"]),
		         "reasoning off/effort in the request");
		CHECK(rq["model"] == "m/one:free" && rq["models"].GetCount() == 2 && rq["stream"] == true
		         && (double)rq["temperature"] == 0.2 && rq["messages"][0]["content"] == "Say hi" && IsNull(rq["max_tokens"]),
		         "chat request JSON with OpenRouter routing array");
		Vector<ModelInfo> mi = ParseModelsReply("{\"data\":[{\"id\":\"a/x:free\",\"context_length\":1000,\"architecture\":{\"output_modalities\":[\"text\"]},\"supported_parameters\":[\"reasoning\"]},"
		    "{\"id\":\"a/x\"},{\"id\":\"~a/latest:free\"},{\"id\":\"img/y:free\",\"architecture\":{\"output_modalities\":[\"image\"]}}]}", true);
		CHECK(mi.GetCount() == 1 && mi[0].id == "a/x:free" && mi[0].reasoning && mi[0].context_length == 1000,
		         "free model list: text models only, no aliases");
		CHECK(ChatShouldFallBack(429) && ChatShouldFallBack(503) && ChatShouldFallBack(404)
		         && !ChatShouldFallBack(401) && !ChatShouldFallBack(402) && !ChatShouldFallBack(400),
		         "fallback only for rate limits, unavailable models and server errors");
		CHECK(ChatWrongModel(400, "HTTP 400: x:free is a text-to-speech model and cannot be used with the chat/completions endpoint")
		         && !ChatWrongModel(400, "HTTP 400: invalid JSON") && !ChatWrongModel(401, "cannot be used with the chat/completions"),
		         "400 about the model (not a chat model) moves on");

		TcpSocket listener;
		int port = 0;
		for(int p = 28960; p < 29010 && !port; p++)
			if(listener.Listen(p, 4)) port = p;
		if(port) {
			AiProvider fake = pr;
			fake.base_url = "http://127.0.0.1:" + AsString(port) + "/api/v1";
			SecretLookup none;
			String ok_head = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nTransfer-Encoding: chunked\r\n\r\n";
			auto ev = [](const String& model, const String& content) {
				return "data: {\"model\":\"" + model + "\",\"choices\":[{\"delta\":{\"content\":\"" + content + "\"},\"finish_reason\":null}]}\n\n";
			};
			String done = "data: {\"model\":\"m/two:free\",\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\"}],"
			              "\"usage\":{\"prompt_tokens\":5,\"completion_tokens\":2,\"cost\":0}}\n\ndata: [DONE]\n\n";
			// 1. first model rate limited, second streams
			Vector<Vector<String>> replies;
			replies.Add() << "HTTP/1.1 429 Too Many Requests\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n"
			                 "{\"error\":{\"code\":429,\"message\":\"Rate limit exceeded: free-models-per-min\"}}";
			replies.Add() << ok_head << ": OPENROUTER PROCESSING\n\n" << ev("m/two:free", "Hi") << ev("m/two:free", " there") << done;
			Vector<String> requests;
			Thread th;
			auto serve = [&] {
				for(const Vector<String>& rp : replies) {
					String rq;
					sFakeLlamaServer(listener, rp, 20, rq, rp[0].Find("chunked") >= 0);
					requests.Add(rq);
				}
			};
			th.Run(serve);
			Vector<String> pieces;
			ChatResult r = ChatCompletion(fake, none, msgs, ChatOptions(), [&](const String& t) { pieces.Add(t); });
			th.Wait();
			CHECK(r.ok && r.text == "Hi there" && pieces.GetCount() == 2 && r.model == "m/two:free"
			         && r.attempts.GetCount() == 2 && r.attempts[0].status == 429 && r.attempts[0].error.Find("Rate limit") >= 0
			         && r.usage.prompt_tokens == 5 && r.usage.completion_tokens == 2 && r.usage.total_tokens == 7 && r.finish_reason == "stop",
			         Format("429 falls back to the next model, which streams '%s' (%d attempts) %s", r.text,
			                r.attempts.GetCount(), r.error));
			CHECK(requests.GetCount() == 2 && requests[0].Find("POST /api/v1/chat/completions") == 0
			         && requests[0].Find("Bearer sk-test-123") >= 0 && requests[0].Find("HTTP-Referer") < 0
			         && requests[0].Find("X-Title") < 0,
			         "requests go to <base>/chat/completions with the key from the file and no identifying headers");

			// 2. a bad key stops at once
			replies.Clear();
			replies.Add() << "HTTP/1.1 401 Unauthorized\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n"
			                 "{\"error\":{\"code\":401,\"message\":\"No auth credentials found\"}}";
			th.Run(serve);
			r = ChatCompletion(fake, none, msgs, ChatOptions());
			th.Wait();
			CHECK(!r.ok && r.attempts.GetCount() == 1 && r.error.Find("401") >= 0 && r.error.Find("No auth") >= 0,
			         "401 does not fall back: " + r.error);

			// 3. error inside the stream before any text falls back; after text it ends the call, text kept
			replies.Clear();
			replies.Add() << ok_head << "data: {\"error\":{\"code\":502,\"message\":\"Provider returned error\"},\"choices\":[{\"delta\":{\"content\":\"\"},\"finish_reason\":\"error\"}]}\n\n";
			replies.Add() << ok_head << ev("m/two:free", "Part") << "data: {\"error\":{\"code\":502,\"message\":\"Provider disconnected\"}}\n\n";
			th.Run(serve);
			r = ChatCompletion(fake, none, msgs, ChatOptions());
			th.Wait();
			CHECK(!r.ok && r.attempts.GetCount() == 2 && r.text == "Part" && r.error.Find("Provider disconnected") >= 0,
			         Format("stream errors: fallback before text, stop after it (%d attempts, text '%s')", r.attempts.GetCount(), r.text));

			// 4. without streaming
			replies.Clear();
			replies.Add() << "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n"
			                 "{\"model\":\"m/one:free\",\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\" Whole reply \"},"
			                 "\"finish_reason\":\"stop\"}],\"usage\":{\"prompt_tokens\":3,\"completion_tokens\":2}}";
			th.Run(serve);
			ChatOptions ns;
			ns.stream = false;
			r = ChatCompletion(fake, none, msgs, ns);
			th.Wait();
			CHECK(r.ok && r.text == "Whole reply" && r.model == "m/one:free" && r.usage.completion_tokens == 2,
			         "non-streamed reply: " + r.text + " " + r.error);

			// 5. key check
			replies.Clear();
			replies.Add() << "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n"
			                 "{\"data\":{\"label\":\"sk-or-v1-abc...xyz\",\"usage\":0.25,\"limit\":null,\"is_free_tier\":true}}";
			th.Run(serve);
			OpenRouterKeyInfo k = CheckOpenRouterKey(fake, none);
			th.Wait();
			CHECK(k.ok && k.is_free_tier && k.usage == 0.25 && k.limit < 0 && requests.Top().Find("GET /api/v1/key") == 0
			         && k.Describe().Find("sk-test") < 0,
			         "OpenRouter key check: " + k.Describe());
			listener.Close();
		}
		else
			CHECK(false, "listen on a local port for the fake chat server");

		if(openrouter) {
			AiProvider live = OpenRouterPreset();
			SecretLookup none;
			OpenRouterKeyInfo k = CheckOpenRouterKey(live, none);
			CHECK(k.ok, "OpenRouter key: " + k.Describe());
			Vector<String> cand = ChatCandidates(live, "");
			bool all_free = cand.GetCount() > 0;
			for(const String& m : cand)
				if(!m.EndsWith(":free")) all_free = false;
			if(!all_free)
				CHECK(false, "OpenRouter live chat skipped: ~/openrouter-models.txt must list only :free models");
			else {
				ChatOptions lo;
				lo.max_tokens = 64;
				lo.timeout_s = 90;
				Vector<ChatMessage> m;
				m.Add(ChatMessage("user", "Reply with exactly the word: pong"));
				String streamed;
				ChatResult r = ChatCompletion(live, none, m, lo, [&](const String& t) { streamed << t; });
				String tried;
				for(const ChatAttempt& a : r.attempts)
					tried << " " << a.model << "=" << (a.error.GetCount() ? a.error.Left(60) : String("ok"));
				CHECK(r.ok && ToLower(r.text).Find("pong") >= 0 && TrimBoth(streamed) == r.text,
				         Format("OpenRouter live chat: '%s' from %s in %d ms, %d attempts:%s %s", r.text, r.model,
				                (int)r.elapsed_ms, r.attempts.GetCount(), tried, r.error));
			}
		}
	}

	// Conversations: branch-versions, visual-versions, prompt policy, store
	{
		Conversation c;
		c.system = "Be brief.";
		int u1 = c.Add(-1, "user", "Hello there").id;
		int a1 = c.Add(u1, "assistant", "Hi.").id;
		int u2 = c.Add(a1, "user", "Write code").id;
		int a2 = c.Add(u2, "assistant", "Here:\n```cpp\nint x;\n```\nDone.").id;
		CHECK(c.GetPath().GetCount() == 4 && c.GetLast() == a2, "path follows the newest messages");
		int u2b = c.Branch(u2, "Write prose").id;
		CHECK(c.GetPath().GetCount() == 3 && c.GetLast() == u2b && c.GetSiblings(u2).GetCount() == 2,
		         "editing a message forks a branch-version");
		int a2b = c.Add(u2b, "assistant", "Once upon a time.").id;
		c.SelectBranch(u2);
		CHECK(c.GetLast() == a2, "switching back shows the old branch with its answer");
		c.SelectBranch(u2b);
		CHECK(c.GetLast() == a2b, "and the new branch keeps its own answer");
		VisualVersion v;
		v.kind = "humanized";
		v.text = "Hey, hi.";
		int vi = c.AddVisual(a1, v);
		CHECK(vi == 0 && c.ShownText(a1) == "Hey, hi." && c.Get(a1).content == "Hi.", "a visual-version is shown, the original kept");
		VisualVersion e;
		e.kind = "edit";
		e.text = "Hey there.";
		c.AddVisual(a1, e);
		CHECK(c.Get(a1).visuals[1].source == 0, "a visual-version remembers its source");
		c.RemoveVisual(a1, 0);
		CHECK(c.Get(a1).visuals.GetCount() == 1 && c.Get(a1).visuals[0].source == -1 && c.Get(a1).visual == 0,
		         "removing a source visual re-links the others");
		Vector<ChatMessage> pr = c.BuildPrompt();
		CHECK(pr.GetCount() == 5 && pr[0].role == MessageRole::SYSTEM && pr[2].content == "Hi." && pr[3].content == "Write prose",
		         "the model sees the originals by default");
		c.model_sees = "visual";
		pr = c.BuildPrompt(u2b);
		CHECK(pr.GetCount() == 4 && pr[2].content == "Hey there.", "model_sees visual sends the shown text, up to a message");
		c.Get(a2b).error = "HTTP 500";
		c.Get(a2b).content.Clear();
		CHECK(c.BuildPrompt().GetCount() == 4, "a failed empty answer is not sent");
		CHECK(c.AutoTitle() == "Hello there", "auto title");
		Conversation d = c;
		d.Remove(u2);
		CHECK(d.messages.GetCount() == 4 && d.Find(a2) < 0 && d.Find(a2b) >= 0, "removing a message removes its branch only");

		String root = AppendFileName(work, "conversations");
		String err;
		CHECK(CreateConversationFolder(root, "", "Project A", &err) && CreateConversationFolder(root, "Project A", "Forms", &err)
		         && !CreateConversationFolder(root, "", "Project A", &err), "projects and folders");
		String rel = NewConversation(root, "Project A/Forms", "Tax form", &err);
		CHECK(rel == "Project A/Forms/Tax form.chat.json", "a new conversation file: " + rel);
		String rel2 = NewConversation(root, "Project A/Forms", "Tax form", &err);
		CHECK(rel2 == "Project A/Forms/Tax form 2.chat.json", "names stay unique");
		CHECK(NewConversation(root, "../x", "bad", &err).IsEmpty(), "no paths outside the store");
		String full = AppendFileName(root, rel);
		CHECK(SaveConversation(full, c), "conversation saved");
		Conversation l;
		CHECK(LoadConversation(full, l) && l.messages.GetCount() == c.messages.GetCount()
		         && l.GetLast() == a2b && l.Get(a1).visuals.GetCount() == 1 && l.next_id == c.next_id
		         && l.model_sees == "visual", "conversation loaded with branches and visuals");
		Vector<ConversationEntry> tree = ListConversationTree(root);
		CHECK(tree.GetCount() == 4 && tree[0].folder && tree[0].name == "Project A" && tree[1].name == "Forms"
		         && tree[1].depth == 1 && !tree[2].folder && tree[2].depth == 2, "tree: folders, then conversations");
		CHECK(!DeleteConversationEntry(root, "Project A", &err), "a folder with content is not deleted");
		CHECK(MoveConversation(root, rel2, "Project A", &err) && FileExists(AppendFileName(root, "Project A/Tax form 2.chat.json")),
		         "conversation moved");
		CHECK(RenameConversationFolder(root, "Project A/Forms", "Web forms", &err) && DirectoryExists(AppendFileName(root, "Project A/Web forms")),
		         "folder renamed");
		CHECK(DeleteConversationEntry(root, "Project A/Tax form 2.chat.json", &err) && DeleteConversationEntry(root, "Project A/Web forms/Tax form.chat.json", &err)
		         && DeleteConversationEntry(root, "Project A/Web forms", &err), "conversation and empty folder deleted");

	}

	// Jobs: done runs after work; shutdown waits
	{
		BackgroundJobs jobs;
		std::atomic<int> state(0);
		jobs.Run([&](std::atomic<bool>&) { Sleep(50); state = 1; }, [&] { if(state == 1) state = 2; });
		int64 end = msecs() + 3000;
		while(state != 2 && msecs() < end)
			Sleep(5);
		CHECK(state == 2, "BackgroundJobs work then done");
		std::atomic<bool> saw_cancel(false);
		jobs.Run([&](std::atomic<bool>& c) { while(!c) Sleep(5); saw_cancel = true; });
		jobs.Shutdown();
		CHECK(saw_cancel && jobs.GetActive() == 0, "BackgroundJobs shutdown cancels and waits");
		state = 0;
		jobs.Run([&](std::atomic<bool>&) { state = 1; });
		Sleep(100);
		CHECK(state == 0, "BackgroundJobs runs nothing after shutdown");
	}
	{
		BackgroundJobs jobs;
		std::atomic<int> done(0);
		std::atomic<bool> saw_cancel(false);
		jobs.Run([&](std::atomic<bool>& c) { while(!c) Sleep(5); saw_cancel = true; }, [&] { done = -1; });
		jobs.Cancel();
		CHECK(saw_cancel && jobs.GetActive() == 0 && done == 0, "BackgroundJobs cancel stops the job, its done is dropped");
		jobs.Run([&](std::atomic<bool>& c) { if(!c) done = 1; }, [&] { if(done == 1) done = 2; });
		int64 end = msecs() + 3000;
		while(done != 2 && msecs() < end)
			Sleep(5);
		CHECK(done == 2, "BackgroundJobs runs new jobs after cancel");
	}

	// Agent steps in a conversation: reasoning, tool calls, tool results
	{
		Conversation c;
		c.system = "sys";
		int u = c.Add(-1, "user", "List files").id;
		ChatResult r;
		r.ok = true;
		r.model = "m/a";
		r.reasoning = "look first";
		r.finish_reason = "tool_calls";
		r.usage.completion_tokens = 3;
		ToolCall& tc = r.tool_calls.Add();
		tc.id = "c1"; tc.name = "list_dir"; tc.arguments = "{\"path\":\".\"}";
		int a1 = c.AddResult(u, r).id;
		int t1 = c.AddToolResult(a1, "c1", "main.cpp").id;
		ChatResult fin;
		fin.ok = true; fin.text = "  There is main.cpp.  "; fin.model = "m/a"; fin.finish_reason = "stop";
		int a2 = c.AddResult(t1, fin).id;
		Vector<ChatMessage> pr = c.BuildPrompt();
		CHECK(pr.GetCount() == 5 && pr[2].role == MessageRole::ASSISTANT && pr[2].tool_calls.GetCount() == 1
		      && pr[3].role == MessageRole::TOOL && pr[3].tool_call_id == "c1" && pr[4].content == "There is main.cpp."
		      && pr[2].reasoning == "look first", "agent steps go to the prompt as tool calls and results");
		Value rq = ParseJSON(ChatRequestJson(pr, "m", Vector<String>(), ChatOptions()));
		CHECK(rq["messages"][2]["tool_calls"][0]["id"] == "c1" && rq["messages"][3]["tool_call_id"] == "c1"
		      && IsNull(rq["messages"][2]["reasoning"]), "and into the request JSON, without reasoning");
		Vector<ChatMessage> h;
		h.Add(ChatMessage("system", "s1"));
		h.Add(ChatMessage("user", "u"));
		h.Add(pr[2]);
		h.Add(pr[3]);
		Conversation fm = Conversation::FromMessages(h);
		Vector<ChatMessage> back = fm.BuildPrompt();
		CHECK(fm.system == "s1" && fm.messages.GetCount() == 3 && back.GetCount() == 4 && back[2].tool_calls.GetCount() == 1
		      && back[3].tool_call_id == "c1" && back[2].reasoning == "look first", "a message list becomes a linear conversation and back");
		String f = AppendFileName(work, "agent.chat.json");
		Conversation l;
		CHECK(SaveConversation(f, c) && LoadConversation(f, l) && l.Get(a1).reasoning == "look first"
		      && l.Get(a1).tool_calls.GetCount() == 1 && l.Get(a1).usage.completion_tokens == 3
		      && l.Get(t1).tool_call_id == "c1" && l.Get(a2).finish == "stop", "agent steps saved and loaded");
		Conversation cp = c;
		CHECK(cp.Get(a1).tool_calls.GetCount() == 1 && cp.Get(a1).reasoning == "look first", "deep copy keeps agent steps");
		ChatResult stop;
		stop.cancelled = true; stop.error = "cancelled";
		ConversationMessage& sm = c.AddResult(a2, stop);
		CHECK(sm.finish == "stopped" && sm.error.IsEmpty(), "a stopped request is not an error");
		ChatResult bad;
		bad.error = "HTTP 500";
		CHECK(c.AddResult(a2, bad).error == "HTTP 500", "a failed request keeps its error");
		String old = "{\"title\":\"old\",\"next_id\":2,\"messages\":[{\"id\":1,\"parent\":-1,\"role\":\"user\",\"content\":\"hi\"}]}";
		String of = AppendFileName(work, "old.chat.json");
		SaveFile(of, old);
		Conversation oc;
		CHECK(LoadConversation(of, oc) && oc.messages.GetCount() == 1 && oc.messages[0].tool_calls.IsEmpty()
		      && oc.BuildPrompt().GetCount() == 1, "a file without the new keys loads");
	}

	// Network-outage resilience: a transport-level failure (no HTTP reply at all) waits with an
	// escalating, cancellable backoff instead of burning every model candidate in under a second.
	{
		AiProvider dead;
		dead.base_url = "http://127.0.0.1:1/";   // nothing listens: instant ECONNREFUSED, status stays 0
		dead.model = "m/x";
		Vector<ChatMessage> msgs;
		msgs.Add(ChatMessage("user", "hi"));
		ChatOptions o;
		o.stream = false;
		o.timeout_s = 5;
		o.net_retry_waits = 3;
		o.net_retry_base_s = 1;
		o.net_retry_cap_s = 2;
		int waits = 0, first_delay = -1, last_delay = -1;
		int64 t0 = msecs();
		ChatResult r = ChatCompletion(dead, SecretLookup(), msgs, o, {}, nullptr, {},
		    [&](int wait_no, int delay_s, const String& reason) {
				waits++;
				if(wait_no == 1)
					first_delay = delay_s;
				last_delay = delay_s;
				CHECK(reason.GetCount() > 0, "the retry report carries the transport reason");
			});
		int64 spent = msecs() - t0;
		CHECK(waits == 3 && first_delay == 1 && last_delay == 2 && !r.ok && !r.cancelled,
		      "transport failure: 3 waits reported with escalating delays capped at 2s");
		CHECK(r.attempts.GetCount() == 4 && r.attempts[0].status == 0 && r.attempts.Top().status == 0,
		      "each wait retried the SAME candidate; every attempt logged with status 0");
		CHECK(r.error.Find("m/x") >= 0, "exhausted waits surface the model-prefixed error: " + r.error);
		CHECK(spent >= 2800, "the waits really slept (~5s scheduled): " + AsString(spent) + "ms");
	}
	{
		AiProvider dead;
		dead.base_url = "http://127.0.0.1:1/";
		dead.model = "m/x";
		Vector<ChatMessage> msgs;
		msgs.Add(ChatMessage("user", "hi"));
		ChatOptions o;
		o.stream = false;
		o.timeout_s = 5;
		o.net_retry_waits = 10;
		o.net_retry_base_s = 5;
		o.net_retry_cap_s = 60;
		std::atomic<bool> cancel(false);
		int64 t0 = msecs();
		ChatResult r = ChatCompletion(dead, SecretLookup(), msgs, o, {}, &cancel, {},
		    [&](int wait_no, int, const String&) { if(wait_no == 1) cancel = true; });
		int64 spent = msecs() - t0;
		CHECK(r.cancelled && r.error == "cancelled" && spent < 3000,
		      "cancel during a network wait ends the call at once (" + AsString(spent) + "ms)");
	}

	if(!keep)
		DeleteFolderDeep(work);
	if(sFailures) {
		Cout() << sFailures << " FAILED\n";
		SetExitCode(1);
	}
	else
		Cout() << "ALL OK\n";
}
