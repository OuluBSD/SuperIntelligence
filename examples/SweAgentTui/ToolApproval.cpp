#include "ToolApproval.h"
#include "StartFlow.h"
#ifdef PLATFORM_POSIX
#include <arpa/inet.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <poll.h>
#include <unistd.h>
#include <cstring>
#endif
#include <thread>

namespace Upp {

static String PrintableLine(const String& s)
{
	String out;
	for(int i = 0; i < s.GetCount(); i++) {
		byte c = (byte)s[i];
		if(c == '\t') out << "    ";
		else out.Cat(c < 32 || c == 127 ? '?' : (char)c);
	}
	return out;
}

static String ClipCells(const String& line, int cells)
{
	WString w = ToUnicode(line, CHARSET_UTF8);
	if(w.GetCount() <= cells)
		return line;
	return FromUnicode(w.Left(max(0, cells - 3)), CHARSET_UTF8) + "...";
}

PopupSpec ToolApprovalSpec(const AgentToolApproval& approval, const String& thread)
{
	enum { WIDTH = 90, LINES = 8 };
	bool shell = approval.tool == "shell";
	PopupSpec s;
	s.id = "tool-approval";
	String title = shell ? String("Run this shell command?")
	             : approval.tool == "file_write" ? String("Write this file?")
	             : approval.tool == "file_edit" ? String("Edit this file?")
	             : "Run the " + approval.tool + " tool?";
	s.message << title << "\n\n";
	String what = Nvl(approval.summary, approval.arguments);
	Vector<String> lines = Split(what, '\n', false);
	while(lines.GetCount() && TrimBoth(lines.Top()).IsEmpty())
		lines.Drop();
	for(int i = 0; i < min(lines.GetCount(), (int)LINES); i++)
		s.message << ClipCells((i == 0 && shell ? "  $ " : "    ") + PrintableLine(lines[i]), WIDTH) << "\n";
	if(lines.GetCount() > LINES)
		s.message << Format("    ... (%d more lines)\n", lines.GetCount() - LINES);
	s.message << "\n" << ClipCells("Thread: " + PrintableLine(thread), WIDTH) << "\n"
	          << ClipCells("Directory: " + PrintableLine(approval.directory), WIDTH);
	s.rows << (shell ? "Yes, run it" : "Yes, allow it")
	       << "Yes, and don't ask again for " + approval.tool + " in this thread"
	       << (shell ? "No, don't run it (ESC)" : "No, don't allow it (ESC)");
	s.min_width = 60;
	return s;
}

AgentToolDecision ToolApprovalDecision(int choice)
{
	return choice == 0 ? AgentToolDecision::APPROVE_ONCE
	     : choice == 1 ? AgentToolDecision::APPROVE_FOR_SESSION
	     : AgentToolDecision::DENY;
}

bool AskToolApproval(AgentSessionRuntime& runtime, const String& session_id, const String& thread, PopupRunner run)
{
	AgentToolApproval approval;
	if(!runtime.GetToolApproval(session_id, approval))
		return false;
	PopupResult r = run(ToolApprovalSpec(approval, thread));
	String error; // the request may have ended meanwhile (stopped, shut down): nothing to decide then
	runtime.DecideToolApproval(session_id, approval.request_id, ToolApprovalDecision(r.choice), error);
	return true;
}

// --- The operator questionnaire (Seppo 2026-12-30) ---------------------------------------

static const char QUESTIONNAIRE_ID[] = "questionnaire";
static const char CUSTOM_ANSWER_ROW[] = "Type a custom answer";

// Word-wraps the model's question to the box content width, keeping its paragraph breaks.
static Vector<String> WrapQuestionLines(const String& text, int width)
{
	Vector<String> out;
	for(const String& para : Split(text, '\n', false)) {
		String trimmed = TrimBoth(para);
		if(trimmed.IsEmpty()) {
			out.Add(String());
			continue;
		}
		String line;
		for(const String& word : Split(trimmed, ' ', false)) {
			if(word.IsEmpty())
				continue;
			if(line.IsEmpty())
				line = word;
			else if(line.GetCount() + 1 + word.GetCount() <= width)
				line << " " << word;
			else {
				out.Add(line);
				line = word;
			}
		}
		while(line.GetCount() > width) { // one very long word: hard-split it
			out.Add(line.Left(width));
			line = line.Mid(width);
		}
		out.Add(line);
	}
	return out;
}

PopupSpec QuestionnaireSpec(const AgentQuestion& question, const String& thread)
{
	enum { WIDTH = 84 };
	PopupSpec s;
	s.id = QUESTIONNAIRE_ID;
	StringBuffer msg;
	Vector<String> lines = WrapQuestionLines(question.AskCount() ? question.Item(0).text : String(), WIDTH);
	for(int i = 0; i < lines.GetCount(); i++) {
		if(i)
			msg << "\n";
		msg << PrintableLine(lines[i]);
	}
	if(!thread.IsEmpty())
		msg << "\n\n" << ClipCells("Thread: " + PrintableLine(thread), WIDTH);
	s.message = String(msg);
	String options = question.AskCount() ? question.Item(0).options : String();
	int start = 0;
	for(int i = 0; i <= options.GetCount(); i++) {
		if(i == options.GetCount() || options[i] == '\n') {
			String line = TrimBoth(options.Mid(start, i - start));
			if(!line.IsEmpty())
				s.rows.Add(PrintableLine(ClipCells(line, WIDTH - 4)));
			start = i + 1;
		}
	}
	if(!s.rows.IsEmpty())
		s.rows.Add(CUSTOM_ANSWER_ROW);
	s.tall = s.rows.GetCount() > 8;
	s.min_width = 56;
	return s;
}

// --- The batched questionnaire (Seppo 2026-12-31): one ask carries up to a dozen related
// questions; the operator walks their pages, then reviews and submits from the overview. -----

static const char PREV_ROW[] = "← Previous question";
static const char REVIEW_ROW[] = "Review answers ▸";
static const char SUBMIT_ROW[] = "Submit answers";

// Row-map of a question page, shared by the builder and the driver below:
//   [option rows...] [Type a custom answer] [← Previous question (page>0)] [Review answers ▸]
struct QuestionPageRows {
	int options = 0;   // count of selectable option rows
	int custom = 0;    // index of the custom-answer row
	int previous = -1; // index of the previous-question row (-1 on the first page)
	int review = 0;    // index of the review row
};

static QuestionPageRows QuestionPageLayout(const AgentQuestion& question, int index)
{
	QuestionPageRows rows;
	String options = question.Item(index).options;
	int start = 0;
	for(int i = 0; i <= options.GetCount(); i++) {
		if(i == options.GetCount() || options[i] == '\n') {
			if(!TrimBoth(options.Mid(start, i - start)).IsEmpty())
				rows.options++;
			start = i + 1;
		}
	}
	rows.custom = rows.options;
	rows.previous = index > 0 ? rows.options + 1 : -1;
	rows.review = rows.options + 1 + (index > 0 ? 1 : 0);
	return rows;
}

PopupSpec QuestionPageSpec(const AgentQuestion& question, int index, const String& thread)
{
	PopupSpec s = QuestionnaireSpec(question, thread); // wraps item 0's shape -- rebuild for this item
	enum { WIDTH = 84 };
	s.message.Clear();
	StringBuffer msg;
	if(question.AskCount() > 1)
		msg << Format("Question %d of %d\n\n", index + 1, question.AskCount());
	Vector<String> lines = WrapQuestionLines(question.Item(index).text, WIDTH);
	for(int i = 0; i < lines.GetCount(); i++) {
		if(i)
			msg << "\n";
		msg << PrintableLine(lines[i]);
	}
	if(!thread.IsEmpty())
		msg << "\n\n" << ClipCells("Thread: " + PrintableLine(thread), WIDTH);
	s.message = String(msg);
	String options = question.Item(index).options;
	s.rows.Clear();
	int start = 0;
	for(int i = 0; i <= options.GetCount(); i++) {
		if(i == options.GetCount() || options[i] == '\n') {
			String line = TrimBoth(options.Mid(start, i - start));
			if(!line.IsEmpty())
				s.rows.Add(PrintableLine(ClipCells(line, WIDTH - 4)));
			start = i + 1;
		}
	}
	if(!s.rows.IsEmpty())
		s.rows.Add(CUSTOM_ANSWER_ROW);
	QuestionPageRows rows = QuestionPageLayout(question, index);
	if(rows.previous >= 0)
		s.rows.Add(PREV_ROW);
	s.rows.Add(REVIEW_ROW);
	s.tall = s.rows.GetCount() > 8;
	s.min_width = 56;
	return s;
}

// The review page: every question with its (current) answer, then the submit row. An empty
// answer reads as "not answered" through the whole flow -- picking and typing never store blank.
// `warning` carries the re-prompt line after an incomplete submit attempt (the box stays open:
// closing it would throw the walked pages away, live find 2026-12-31).
PopupSpec QuestionOverviewSpec(const AgentQuestion& question, const Vector<String>& answers, const String& thread,
                               const String& warning = String())
{
	enum { WIDTH = 84 };
	PopupSpec s;
	s.id = QUESTIONNAIRE_ID;
	StringBuffer msg;
	msg << (warning.IsEmpty() ? String("Review your answers, then submit.") : warning);
	if(!thread.IsEmpty())
		msg << "\n\n" << ClipCells("Thread: " + PrintableLine(thread), WIDTH);
	s.message = String(msg);
	int n = question.AskCount();
	for(int i = 0; i < n; i++) {
		String answer = i < answers.GetCount() ? answers[i] : String();
		s.rows.Add(PrintableLine(ClipCells(Format("%d. %s → %s", i + 1, question.Item(i).text,
		                                      answer.IsEmpty() ? String("(not answered)") : answer), WIDTH - 4)));
	}
	s.rows.Add(SUBMIT_ROW);
	s.tall = s.rows.GetCount() > 8;
	s.min_width = 56;
	return s;
}

// Runs the input phase under a question page; returns the typed text, or false on ESC/empty
// (both read as a deferral of the whole ask, like the single-question flow).
static bool AskTypedAnswer(PopupRunner& run, PopupSpec page, String& answer)
{
	PopupSpec typed = page;
	typed.rows.Clear();
	typed.input = true;
	typed.masked = false;
	PopupResult t = run(typed);
	if(t.choice < 0)
		return false;
	answer = TrimBoth(t.input);
	return !answer.IsEmpty();
}

// The batch flow: walk the pages, collect answers locally, deliver the complete set atomically
// when the operator submits from the overview. Any ESC anywhere defers the whole ask.
bool AskMultiQuestionnaire(AgentSessionRuntime& runtime, const String& session_id, const String& thread,
                           PopupRunner run, AgentQuestion& question)
{
	int n = question.AskCount();
	Vector<String> answers;
	for(int i = 0; i < n; i++)
		answers.Add(String());
	String warning; // set by an incomplete submit, shown once on the next overview
	int page = 0;
	for(;;) {
		if(page < n) {
			PopupSpec page_spec = QuestionPageSpec(question, page, thread);
			QuestionPageRows rows = QuestionPageLayout(question, page);
			PopupResult r = run(page_spec);
			if(r.choice < 0)
				return false; // ESC defers; the whole ask keeps waiting
			if(r.choice < rows.options) {
				answers[page] = page_spec.rows[r.choice];
				page++;
				continue;
			}
			if(r.choice == rows.custom) {
				String typed_answer;
				page_spec.initial = answers[page]; // reopening a page shows its answer for editing
				if(AskTypedAnswer(run, page_spec, typed_answer)) {
					answers[page] = typed_answer;
					page++;
				}
				continue; // ESC or empty stays on this page's decision (loop re-prompts)
			}
			if(rows.previous >= 0 && r.choice == rows.previous) {
				page--;
				continue;
			}
			if(r.choice == rows.review) {
				page = n;
				continue;
			}
			return false; // unknown row: treat as a deferral rather than guess
		}
		// The overview page. An incomplete submit re-prompts HERE with the gaps named -- closing
		// the box would lose the walked pages, and a silent defer reads as "nothing happened".
		PopupSpec overview = QuestionOverviewSpec(question, answers, thread, warning);
		warning.Clear();
		PopupResult r = run(overview);
		if(r.choice < 0)
			return false;
		if(r.choice < n) {
			page = r.choice; // jumping back to edit a question
			continue;
		}
		if(r.choice == n) { // Submit answers
			int missing = 0;
			for(int i = 0; i < n; i++)
				if(answers[i].IsEmpty())
					missing++;
			if(missing) {
				warning = Format("%d question%s still unanswered -- answer them or press ESC to defer.",
				                 missing, missing == 1 ? "" : "s");
				continue;
			}
			String error;
			return runtime.AnswerQuestions(session_id, answers, error);
		}
		return false;
	}
}

bool AskQuestionnaire(AgentSessionRuntime& runtime, const String& session_id, const String& thread, PopupRunner run)
{
	AgentQuestion question;
	if(!runtime.GetPendingQuestion(session_id, question))
		return false;
	if(question.AskCount() > 1)
		return AskMultiQuestionnaire(runtime, session_id, thread, run, question);
	PopupSpec list = QuestionnaireSpec(question, thread);
	if(!list.rows.IsEmpty()) {
		PopupResult r = run(list);
		if(r.choice < 0)
			return false; // ESC defers; the question keeps waiting for a later attempt
		if(r.choice < list.rows.GetCount() - 1) {
			String error;
			return runtime.AnswerQuestion(session_id, list.rows[r.choice], error);
		}
	}
	// Free-form question, or the custom row was picked: an editable answer under the question.
	String answer;
	if(!AskTypedAnswer(run, list, answer))
		return false; // ESC or submitted-without-typing reads as a deferral
	String error; // the session may have stopped meanwhile: nothing to answer then
	return runtime.AnswerQuestion(session_id, answer, error);
}

String ClipToolResult(const String& text, int max_lines)
{
	Vector<String> lines = Split(text, '\n', false);
	while(lines.GetCount() && lines.Top().IsEmpty())
		lines.Drop();
	if(lines.GetCount() <= max_lines)
		return Join(lines, "\n");
	int more = lines.GetCount() - max_lines;
	lines.SetCount(max_lines);
	return Join(lines, "\n") + Format("\n... (%d more lines)", more);
}

String MissingKeyText(const AgentSessionInfo& info)
{
	String ref = info.api_key_reference;
	if(ref.IsEmpty()) {
		OpenAiCompatibleProvider provider; // the runtime's provider falls back to its default key file
		ref = "${file:" + provider.api_key_path + "}";
	}
	if(!ExpandValueRefs(ref).IsEmpty())
		return String();
	int vendor = FindStartVendor(info.provider_endpoint);
	String name = vendor >= 0 ? String(GetStartVendor(vendor).name) : String("this endpoint");
	return "No API key is set for " + name + ".\n"
	       "Go back to the thread list (ESC), press c, then LLM config, API key.";
}

String ReadableTurnError(const String& error)
{
	String e = ToLower(error);
	if(e.Find("401") >= 0 || e.Find("403") >= 0 || e.Find("unauthorized") >= 0 || e.Find("api key") >= 0 ||
	   e.Find("auth") >= 0)
		return error + "\nCheck the API key: thread list (ESC), c, LLM config, API key.";
	if(e.Find("404") >= 0 || e.Find("model") >= 0)
		return error + "\nCheck the model: thread list (ESC), c, LLM config, Model.";
	return error;
}

// ---- --test-tools ----

static bool ToolExpect(bool condition, const char *message)
{
	if(!condition)
		Cerr() << "FAIL: " << message << "\n";
	return condition;
}

static void ToolSetTestEnv(const char *name, const String& value)
{
#ifdef PLATFORM_POSIX
	setenv(name, ~value, 1);
#else
	_putenv_s(name, ~value);
#endif
}

namespace {

class ScriptProvider : public LlmProvider {
public:
	Vector<ChatMessage> script;
	std::atomic<int> calls{0};
	void Reset() { calls = 0; } // a restored runtime gets a fresh provider like a new process
	bool ChatCompletion(const Vector<ChatMessage>&, const Vector<Tool*>&, const String&, ChatMessage& r) override {
		int i = calls++;
		if(i >= script.GetCount())
			return false;
		r = script[i];
		return true;
	}
	bool ChatCompletion(const Vector<ChatMessage>&, const String&, String&) override { return false; }
	bool LoadApiKey() override { return true; }
	Vector<String> GetAllowedModels() override { return Vector<String>(); }
};

ChatMessage ShellCall(const String& id, const String& command)
{
	ChatMessage m;
	m.role = MessageRole::ASSISTANT;
	ToolCall& tc = m.tool_calls.Add();
	tc.id = id;
	tc.name = "shell";
	ValueMap args;
	args.Add("command", command);
	tc.arguments = AsJSON(Value(args));
	return m;
}

ChatMessage Text(const String& text)
{
	ChatMessage m;
	m.role = MessageRole::ASSISTANT;
	m.content = text;
	return m;
}

// An "ask_question" call of the scripted provider: raises the questionnaire; the test answers
// it through AnswerQuestion while the worker parks on the raise.
ChatMessage AskCall(const String& id, const String& question, const String& options)
{
	ChatMessage m;
	m.role = MessageRole::ASSISTANT;
	ToolCall& tc = m.tool_calls.Add();
	tc.id = id;
	tc.name = "ask_question";
	ValueMap args;
	args.Add("question", question);
	if(!options.IsEmpty())
		args.Add("options", options);
	tc.arguments = AsJSON(Value(args));
	return m;
}

// A batched "ask_question" call (Seppo 2026-12-31): the model passes its related decisions as
// one JSON array through "questions"; each entry may carry an options array or newline string.
ChatMessage AskBatchCall(const String& id, const Vector<String>& questions_json)
{
	ChatMessage m;
	m.role = MessageRole::ASSISTANT;
	ToolCall& tc = m.tool_calls.Add();
	tc.id = id;
	tc.name = "ask_question";
	ValueMap args;
	StringBuffer joined;
	for(int i = 0; i < questions_json.GetCount(); i++) {
		if(i)
			joined << ",";
		joined << questions_json[i];
	}
	args.Add("questions", "[" + String(joined) + "]");
	tc.arguments = AsJSON(Value(args));
	return m;
}

// A "tty" tool call of the scripted provider: write `send` to the attached console, then read
// the wait window's output back as the tool result.
ChatMessage TtyCall(const String& id, const String& send)
{
	ChatMessage m;
	m.role = MessageRole::ASSISTANT;
	ToolCall& tc = m.tool_calls.Add();
	tc.id = id;
	tc.name = "tty";
	ValueMap args;
	args.Add("send", send);
	tc.arguments = AsJSON(Value(args));
	return m;
}

// A local OpenAI-compatible endpoint on 127.0.0.1 with canned replies: a JSON
// body, or (when the request asks to stream) the same reply as SSE events.
struct FakeOpenAiServer {
	struct Reply {
		int status = 200;
		String json;
		Vector<String> events;
		Reply() {}
		Reply(const Reply& o) : status(o.status), json(o.json), events(clone(o.events)) {}
		Reply(Reply&&) = default;
		Reply& operator=(const Reply& o) { status = o.status; json = o.json; events = clone(o.events); return *this; }
	};
	Array<Reply> replies;
	TcpSocket listener;
	int port = 0;
	std::thread thread;
	std::atomic<bool> stop{false};
	std::mutex mutex;
	Vector<String> bodies, auth;
	int next = 0;

	bool Start() {
		uint32 loopback = htonl(INADDR_LOOPBACK);
		for(int i = 0; i < 50 && !port; i++) {
			int p = 20000 + Random(20000);
			if(listener.Listen(p, 5, false, true, &loopback))
				port = p;
		}
		if(!port)
			return false;
		thread = std::thread([this] { Run(); });
		return true;
	}
	void Stop() {
		stop = true;
		if(thread.joinable())
			thread.join();
		listener.Close();
	}
	String Url() const { return Format("http://127.0.0.1:%d/v1/chat/completions", port); }
	void Run() {
		while(!stop) {
			TcpSocket s;
			s.Timeout(100);
			if(!s.Accept(listener))
				continue;
			s.Timeout(5000);
			int length = 0;
			String authorization;
			for(;;) {
				String line = TrimBoth(s.GetLine());
				if(line.IsEmpty() || s.IsError())
					break;
				int colon = line.Find(':');
				if(colon < 0)
					continue;
				String name = ToLower(TrimBoth(line.Left(colon))), value = TrimBoth(line.Mid(colon + 1));
				if(name == "content-length") length = ScanInt(value);
				if(name == "authorization") authorization = value;
			}
			String body = length > 0 ? s.GetAll(length) : String();
			Reply reply;
			{
				std::lock_guard<std::mutex> lock(mutex);
				bodies.Add(body);
				auth.Add(authorization);
				if(next < replies.GetCount())
					reply = replies[next++];
				else {
					reply.status = 500;
					reply.json = "{\"error\":{\"message\":\"no canned reply left\"}}";
				}
			}
			bool stream = reply.status == 200 && body.Find("\"stream\":true") >= 0 && reply.events.GetCount();
			String content;
			if(stream) {
				for(const String& e : reply.events)
					content << "data: " << e << "\n\n";
				content << "data: [DONE]\n\n";
			}
			else
				content = reply.json;
			String head = Format("HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %d\r\nConnection: close\r\n\r\n",
			                     reply.status, reply.status == 200 ? "OK" : reply.status == 401 ? "Unauthorized" : "Error",
			                     stream ? "text/event-stream" : "application/json", content.GetCount());
			s.PutAll(head + content);
			s.Close();
		}
	}
};

FakeOpenAiServer::Reply ToolCallReply(const String& id, const String& command)
{
	FakeOpenAiServer::Reply r;
	ValueMap args;
	args.Add("command", command);
	String call = Format("{\"index\":0,\"id\":\"%s\",\"type\":\"function\",\"function\":{\"name\":\"shell\",\"arguments\":%s}}",
	                     id, AsJSON(AsJSON(Value(args))));
	String usage = "\"usage\":{\"prompt_tokens\":10,\"completion_tokens\":5,\"total_tokens\":15}";
	r.json = "{\"model\":\"fake/http-model\",\"choices\":[{\"index\":0,\"message\":{\"role\":\"assistant\",\"content\":null,"
	         "\"tool_calls\":[" + call + "]},\"finish_reason\":\"tool_calls\"}]," + usage + "}";
	r.events << "{\"model\":\"fake/http-model\",\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\",\"tool_calls\":[" +
	            call + "]},\"finish_reason\":null}]}"
	         << "{\"model\":\"fake/http-model\",\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"tool_calls\"}]," + usage + "}";
	return r;
}

FakeOpenAiServer::Reply TextReply(const String& a, const String& b)
{
	FakeOpenAiServer::Reply r;
	String usage = "\"usage\":{\"prompt_tokens\":20,\"completion_tokens\":2,\"total_tokens\":22}";
	r.json = "{\"model\":\"fake/http-model\",\"choices\":[{\"index\":0,\"message\":{\"role\":\"assistant\",\"content\":" +
	         AsJSON(a + b) + "},\"finish_reason\":\"stop\"}]," + usage + "}";
	r.events << "{\"model\":\"fake/http-model\",\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\",\"content\":" +
	            AsJSON(a) + "},\"finish_reason\":null}]}"
	         << "{\"model\":\"fake/http-model\",\"choices\":[{\"index\":0,\"delta\":{\"content\":" + AsJSON(b) +
	            "},\"finish_reason\":\"stop\"}]," + usage + "}";
	return r;
}

// A streamed answer whose reasoning arrives first, in two pieces.
FakeOpenAiServer::Reply ReasoningReply(const String& r1, const String& r2, const String& text)
{
	FakeOpenAiServer::Reply r;
	String usage = "\"usage\":{\"prompt_tokens\":9,\"completion_tokens\":4,\"total_tokens\":13}";
	r.json = "{\"model\":\"fake/http-model\",\"choices\":[{\"index\":0,\"message\":{\"role\":\"assistant\",\"content\":" +
	         AsJSON(text) + ",\"reasoning\":" + AsJSON(r1 + r2) + "},\"finish_reason\":\"stop\"}]," + usage + "}";
	r.events << "{\"model\":\"fake/http-model\",\"choices\":[{\"index\":0,\"delta\":{\"role\":\"assistant\",\"reasoning\":" +
	            AsJSON(r1) + "},\"finish_reason\":null}]}"
	         << "{\"model\":\"fake/http-model\",\"choices\":[{\"index\":0,\"delta\":{\"reasoning\":" + AsJSON(r2) +
	            "},\"finish_reason\":null}]}"
	         << "{\"model\":\"fake/http-model\",\"choices\":[{\"index\":0,\"delta\":{\"content\":" + AsJSON(text) +
	            "},\"finish_reason\":\"stop\"}]," + usage + "}";
	return r;
}

bool WaitApproval(AgentSessionRuntime& runtime, const String& id)
{
	AgentToolApproval a;
	for(int64 end = msecs() + 10000; msecs() < end; Sleep(2))
		if(runtime.GetToolApproval(id, a))
			return true;
	return false;
}

bool WaitQuestion(AgentSessionRuntime& runtime, const String& id)
{
	AgentQuestion q;
	for(int64 end = msecs() + 10000; msecs() < end; Sleep(2))
		if(runtime.GetPendingQuestion(id, q))
			return true;
	return false;
}

bool WaitStatus(AgentSessionRuntime& runtime, const String& id, const char *status)
{
	AgentSessionInfo info;
	for(int64 end = msecs() + 10000; msecs() < end; Sleep(2))
		if(runtime.GetInfo(id, info) && info.status == status)
			return true;
	return false;
}

String LastOf(AgentSessionRuntime& runtime, const String& id, const char *role)
{
	Conversation c;
	runtime.GetConversation(id, c);
	String out;
	for(int m : c.GetPath())
		if(c.Get(m).role == role)
			out = c.Get(m).content;
	return out;
}

struct Answers {
	Vector<int> choices;
	Array<PopupSpec> shown;
	PopupRunner Runner() {
		return [this](const PopupSpec& spec) {
			shown.Add(spec);
			PopupResult r;
			r.choice = choices.GetCount() ? choices[0] : -1;
			if(choices.GetCount()) choices.Remove(0);
			return r;
		};
	}
};

#ifdef PLATFORM_POSIX
// A unix-domain echo console for the tty tests: every byte read from an accepted connection
// goes straight back to it, so a written "AT" comes back as the tool result.
struct UnixEchoServer {
	String path;
	int listen_fd = -1;
	std::thread thread;
	std::atomic<bool> stop{false};
	bool Start(const String& p) {
		path = p;
		::unlink(p);
		listen_fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
		if(listen_fd < 0)
			return false;
		struct sockaddr_un addr;
		memset(&addr, 0, sizeof(addr));
		addr.sun_family = AF_UNIX;
		::strncpy(addr.sun_path, ~path, sizeof(addr.sun_path) - 1);
		if(::bind(listen_fd, (struct sockaddr*)&addr, sizeof(addr)) < 0 ||
		   ::listen(listen_fd, 4) < 0) {
			::close(listen_fd);
			listen_fd = -1;
			return false;
		}
		thread = std::thread([this] { Loop(); });
		return true;
	}
	void Loop() {
		while(!stop.load()) {
			struct pollfd pfd = { listen_fd, POLLIN, 0 };
			if(::poll(&pfd, 1, 100) <= 0)
				continue;
			int c = ::accept(listen_fd, nullptr, nullptr);
			if(c < 0)
				continue;
			char buf[512];
			for(;;) {
				ssize_t n = ::read(c, buf, sizeof(buf));
				if(n <= 0)
					break;
				ssize_t off = 0;
				while(off < n) {
					ssize_t w = ::write(c, buf + off, (size_t)(n - off));
					if(w <= 0)
						break;
					off += w;
				}
			}
			::close(c);
		}
	}
	void Stop() {
		stop = true;
		if(thread.joinable())
			thread.join();
		if(listen_fd >= 0) {
			::close(listen_fd);
			listen_fd = -1;
		}
		if(!path.IsEmpty())
			::unlink(~path);
	}
};
#endif

}

bool RunToolTests()
{
	String home = AppendFileName(GetTempPath(), "sweagent_tui_tools_" + SessionStore::GenerateId());
	RealizeDirectory(home);
	SetHomeDirectory(home);
	ToolSetTestEnv("HOME", home);
	ToolSetTestEnv("SWEAGENT_SETTINGS", AppendFileName(home, ".sweagent/settings.yaml"));
	bool ok = ToolExpect(GetHomeDirectory() == home, "tools test runs in a temporary HOME");
	if(!ok)
		return false;
	String work = AppendFileName(home, "work");
	RealizeDirectory(work);

	// The popup.
	AgentToolApproval a;
	a.tool = "shell"; a.summary = "echo hi\nls -l"; a.directory = "/w"; a.request_id = "c1";
	PopupSpec spec = ToolApprovalSpec(a, "testi");
	ok &= ToolExpect(spec.id == "tool-approval" && spec.message.StartsWith("Run this shell command?\n\n  $ echo hi\n    ls -l\n") &&
	             spec.message.Find("Thread: testi\nDirectory: /w") >= 0 && spec.rows.GetCount() == 3 &&
	             spec.rows[0] == "Yes, run it" && spec.rows[1] == "Yes, and don't ask again for shell in this thread" &&
	             spec.rows[2] == "No, don't run it (ESC)" && spec.focus == 0,
	             "the approval popup shows the command, thread, folder and three choices");
	a.summary = "x\x1b[31m\t" + String('y', 200);
	PopupSpec clipped = ToolApprovalSpec(a, "t");
	ok &= ToolExpect(clipped.message.Find('\x1b') < 0 && clipped.message.Find("  $ x?[31m    yyy") >= 0 && clipped.message.Find("...\n") >= 0,
	             "control characters are replaced and long lines clipped");
	String many;
	for(int i = 0; i < 12; i++) many << "line " << i << "\n";
	a.summary = many;
	ok &= ToolExpect(ToolApprovalSpec(a, "t").message.Find("    ... (4 more lines)") >= 0, "a long command shows 8 lines");
	a.tool = "file_write"; a.summary = "notes.txt";
	PopupSpec file = ToolApprovalSpec(a, "t");
	ok &= ToolExpect(file.message.StartsWith("Write this file?\n\n    notes.txt\n") && file.rows[0] == "Yes, allow it",
	             "a file tool shows its path");
	ok &= ToolExpect(ToolApprovalDecision(0) == AgentToolDecision::APPROVE_ONCE &&
	             ToolApprovalDecision(1) == AgentToolDecision::APPROVE_FOR_SESSION &&
	             ToolApprovalDecision(2) == AgentToolDecision::DENY && ToolApprovalDecision(-1) == AgentToolDecision::DENY,
	             "choices map to decisions; ESC denies");
	ok &= ToolExpect(ClipToolResult("a\nb\n") == "a\nb" && ClipToolResult("1\n2\n3\n4", 2) == "1\n2\n... (2 more lines)",
	             "long tool results are clipped in the history");
	ok &= ToolExpect(ReadableTurnError("LLM request failed: HTTP 401 Unauthorized").Find("Check the API key") >= 0 &&
	             ReadableTurnError("LLM request failed: HTTP 404 Not Found: model x").Find("Check the model") >= 0 &&
	             ReadableTurnError("Max steps reached") == "Max steps reached", "turn errors get a hint");
	AgentSessionInfo keyless;
	keyless.provider_endpoint = "https://openrouter.ai/api/v1/chat/completions";
	keyless.api_key_reference = "${file:~/openrouter-apikey.txt}";
	ok &= ToolExpect(MissingKeyText(keyless).StartsWith("No API key is set for OpenRouter.") &&
	             MissingKeyText(keyless).Find("press c, then LLM config, API key") >= 0, "a missing key points to c");
	const String fake_key = "sk-or-v1-FAKE-tools-0123456789";
	SaveFile(AppendFileName(home, "openrouter-apikey.txt"), fake_key);
	ok &= ToolExpect(MissingKeyText(keyless).IsEmpty(), "a stored key is found");

	// The approval flow with a fake provider and APPROVED_TOOLS.
	AgentConfig config;
	config.workspace_dir = work;
	config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
	config.model_name = "fake/model";
	config.max_steps = 4;
	ArrayMap<String, ScriptProvider> providers;
	providers.Add("Deny").script << ShellCall("d1", "printf x > denied.txt") << Text("ok, not run");
	providers.Add("Esc").script << ShellCall("e1", "printf x > esc.txt") << Text("ok, not run");
	providers.Add("Once").script << ShellCall("o1", "printf approved") << Text("ran");
	providers.Add("Session").script << ShellCall("s1", "printf 1 > s1.txt") << ShellCall("s2", "printf 2 > s2.txt")
	                                << ShellCall("s3", "printf 3 > s3.txt") << Text("all three");
	providers.Add("Yolo").script << ShellCall("y1", "printf y > yolo.txt") << Text("ran");
	String kept_sid; // the remember-approval session, checked again after a runtime restart below
	{
		AgentSessionRuntime runtime(AppendFileName(home, "catalog.json"), [&](const AgentSessionInfo& info) -> LlmProvider* {
			return &providers.Get(info.name);
		}, AgentSessionToolPolicy::APPROVED_TOOLS, AgentSessionTextStreamPolicy::TEXT_DELTAS);
		String id, error;
		Answers answers;
		answers.choices << 2;
		ok &= ToolExpect(runtime.Create("Deny", config, id, error) && runtime.Send(id, "run", error) && WaitApproval(runtime, id),
		             "confirm: the shell call waits");
		ok &= ToolExpect(AskToolApproval(runtime, id, "Deny", answers.Runner()) && answers.shown.GetCount() == 1 &&
		             answers.shown[0].message.Find("$ printf x > denied.txt") >= 0 &&
		             answers.shown[0].message.Find("Directory: " + work) >= 0, "the popup shows the waiting call");
		ok &= ToolExpect(WaitStatus(runtime, id, "ready") && !FileExists(AppendFileName(work, "denied.txt")) &&
		             LastOf(runtime, id, "tool") == Agent::DENIED_OBSERVATION && LastOf(runtime, id, "assistant") == "ok, not run",
		             "No: the command does not run and the model is told");
		ok &= ToolExpect(!AskToolApproval(runtime, id, "Deny", answers.Runner()) && answers.shown.GetCount() == 1,
		             "nothing waits afterwards: no popup");
		answers.choices << -1;
		ok &= ToolExpect(runtime.Create("Esc", config, id, error) && runtime.Send(id, "run", error) && WaitApproval(runtime, id) &&
		             AskToolApproval(runtime, id, "Esc", answers.Runner()) && WaitStatus(runtime, id, "ready") &&
		             !FileExists(AppendFileName(work, "esc.txt")), "ESC denies");
		answers.choices << 0;
		ok &= ToolExpect(runtime.Create("Once", config, id, error) && runtime.Send(id, "run", error) && WaitApproval(runtime, id) &&
		             AskToolApproval(runtime, id, "Once", answers.Runner()) && WaitStatus(runtime, id, "ready") &&
		             LastOf(runtime, id, "tool").Find("approved") >= 0, "Yes: the command runs and its output is the result");
		answers.choices << 1;
		int shown = answers.shown.GetCount();
		ok &= ToolExpect(runtime.Create("Session", config, id, error) && runtime.Send(id, "run", error) && WaitApproval(runtime, id) &&
		             AskToolApproval(runtime, id, "Session", answers.Runner()) && WaitStatus(runtime, id, "ready") &&
		             FileExists(AppendFileName(work, "s1.txt")) && FileExists(AppendFileName(work, "s2.txt")) &&
		             answers.shown.GetCount() == shown + 1, "don't ask again: the second shell call runs without a popup");
		AgentSessionInfo remembered;
		ok &= ToolExpect(runtime.GetInfo(id, remembered) && FindIndex(remembered.approved_tools, String("shell")) >= 0,
		             "the remembered approval is stored with the session (survives resume/restart)");
		kept_sid = id;
		AgentConfig yolo = config;
		yolo.mode = "yolo"; // Security: Require approvals [off]
		std::atomic<int> requests{0};
		runtime.WhenToolApproval = [&](const AgentToolApproval&) { requests++; };
		ok &= ToolExpect(runtime.Create("Yolo", yolo, id, error) && runtime.Send(id, "run", error) &&
		             WaitStatus(runtime, id, "ready") && FileExists(AppendFileName(work, "yolo.txt")) && requests == 0,
		             "yolo: the command runs without asking");
		runtime.Shutdown();
	}
	{
		// The questionnaire (Seppo 2026-12-30): a scripted ask_question call parks the worker
		// on the operator channel; the pending view shows question and options; each delivered
		// answer becomes the tool result verbatim and the turn finishes.
		AskQuestionTool alone;
		ValueMap qa;
		qa.Add("question", String("hi"));
		ok &= ToolExpect(AsString(alone.Execute(qa, work)).Find("no operator channel") >= 0,
		                 "an unattached ask tool reports the missing operator channel");
		ValueMap qb;
		qb.Add("options", String("a\nb"));
		ok &= ToolExpect(AsString(alone.Execute(qb, work)).Find("missing required parameter") >= 0,
		                 "the question parameter is required");

		ArrayMap<String, ScriptProvider> q_providers;
		q_providers.Add("Q").script << AskCall("q1", "Which ethernet driver stays?", "igc0\nvtnet0")
		                            << AskCall("q2", "Free-form follow-up?", "") << Text("both noted");
		AgentSessionRuntime q_runtime(AppendFileName(home, "catalog-q.json"), [&](const AgentSessionInfo& info) -> LlmProvider* {
			return &q_providers.Get(info.name);
		}, AgentSessionToolPolicy::STANDARD_TOOLS, AgentSessionTextStreamPolicy::NON_STREAMING);
		String qid, qerror;
		AgentConfig q_config = config;
		ok &= ToolExpect(q_runtime.Create("Q", q_config, qid, qerror) && q_runtime.Send(qid, "decide", qerror),
		                 "the question session starts");
		bool raised = WaitQuestion(q_runtime, qid);
		AgentQuestion shown;
		q_runtime.GetPendingQuestion(qid, shown);
		ok &= ToolExpect(raised && shown.AskCount() == 1 && shown.Item(0).text == "Which ethernet driver stays?" &&
		                 shown.Item(0).options == "igc0\nvtnet0" && !shown.request_id.IsEmpty() &&
		                 shown.session_id == qid, "the wait shows the model's question and its options");
		String noq_error;
		ok &= ToolExpect(q_runtime.AnswerQuestion(qid, "vtnet0", qerror),
		                 "the first answer is accepted");
		bool raised2 = WaitQuestion(q_runtime, qid);
		AgentQuestion shown2;
		q_runtime.GetPendingQuestion(qid, shown2);
		ok &= ToolExpect(raised2 && shown2.AskCount() == 1 && shown2.Item(0).text == "Free-form follow-up?" &&
		                 shown2.Item(0).options.IsEmpty(),
		                 "the second ask arrives free-form, with no options");
		ok &= ToolExpect(q_runtime.AnswerQuestion(qid, "maybe later", qerror) &&
		             WaitStatus(q_runtime, qid, "ready") &&
		             LastOf(q_runtime, qid, "tool") == "maybe later" &&
		             LastOf(q_runtime, qid, "assistant") == "both noted",
		             "each answer is delivered verbatim and the turn completes");
		ok &= ToolExpect(!q_runtime.AnswerQuestion(qid, "x", noq_error) && noq_error.Find("no question") >= 0,
	                 "answering with nothing waiting reports plainly");

		// The spec itself: wrapped question, thread line, one row per option plus the custom row.
		AgentQuestion qg;
		qg.session_id = "s"; qg.request_id = "ask-1";
		qg.items[0].text = "Which ethernet driver stays?";
		qg.items[0].options = "igc0\nvtnet0\nSomething else";
		qg.count = 1;
		PopupSpec qs = QuestionnaireSpec(qg, "eth-test");
		ok &= ToolExpect(qs.id == QUESTIONNAIRE_ID && qs.message.Find("Which ethernet driver stays?") >= 0 &&
		                 qs.message.Find("Thread: eth-test") >= 0 && qs.rows.GetCount() == 4 &&
		                 qs.rows[0] == "igc0" && qs.rows[2] == "Something else" &&
		                 qs.rows[3] == CUSTOM_ANSWER_ROW && !qs.input,
		                 "the questionnaire lists the question, the options and the custom row");

		// The popup flows on live sessions of the same runtime: pick, custom detour, ESC defer.
		q_providers.Add("Q2").script << AskCall("q3", "Proceed with igc0?", "yes\nno") << Text("proceeding");
		String uid, uerror;
		ok &= ToolExpect(q_runtime.Create("Q2", q_config, uid, uerror) && q_runtime.Send(uid, "go", uerror) &&
		             WaitQuestion(q_runtime, uid), "the popup session parks on its question");
		Vector<int> picks;
		Vector<String> typed_inputs;
		Array<PopupSpec> shown_pops;
		PopupRunner poprun = [&](const PopupSpec& spec) {
			shown_pops.Add(spec);
			PopupResult r;
			r.choice = picks.GetCount() ? picks[0] : -1;
			if(picks.GetCount())
				picks.Remove(0);
			if(spec.input && typed_inputs.GetCount()) { // only input phases carry typed text
				r.input = typed_inputs[0];
				typed_inputs.Remove(0);
			}
			return r;
		};
		picks.Add(1); // "no" is row 1
		ok &= ToolExpect(AskQuestionnaire(q_runtime, uid, "Q2", poprun) &&
		             shown_pops.GetCount() == 1 && shown_pops.Top().message.Find("Proceed with igc0?") >= 0 &&
		             WaitStatus(q_runtime, uid, "ready") && LastOf(q_runtime, uid, "tool") == "no" &&
		             LastOf(q_runtime, uid, "assistant") == "proceeding",
		             "picking an option answers the question and finishes the turn");
		q_providers.Add("Q3").script << AskCall("q4", "Driver swap now?", "igc0\nvtnet0") << Text("noted");
		String wid, werror;
		int shown_before = shown_pops.GetCount();
		ok &= ToolExpect(q_runtime.Create("Q3", q_config, wid, werror) && q_runtime.Send(wid, "go", werror) &&
		             WaitQuestion(q_runtime, wid), "the custom-detour session parks");
		picks.Add(2);              // the custom row (rows: igc0, vtnet0, custom)
		picks.Add(0);              // the input phase accepts with its single row
		typed_inputs.Add("vtnet until reboot");
		bool answered_q3 = AskQuestionnaire(q_runtime, wid, "Q3", poprun);
		ok &= ToolExpect(answered_q3 && shown_pops.GetCount() == shown_before + 2 &&
		                 shown_pops.Top().input && !shown_pops.Top().masked,
		                 Format("the custom row opens an editable answer (answered=%d shown=%d/%d)",
		                        answered_q3, shown_pops.GetCount(), shown_before + 2));
		ok &= ToolExpect(WaitStatus(q_runtime, wid, "ready") &&
		                 LastOf(q_runtime, wid, "tool") == "vtnet until reboot",
		                 "the typed answer is delivered and the turn finishes");
		q_providers.Add("Q4").script << AskCall("q5", "Defer me?", "a\nb") << Text("resumed");
		String did, derror;
		ok &= ToolExpect(q_runtime.Create("Q4", q_config, did, derror) && q_runtime.Send(did, "go", derror) &&
		             WaitQuestion(q_runtime, did), "the deferring session parks");
		picks.Add(-1); // ESC
		AgentQuestion still_there;
		String derr;
		ok &= ToolExpect(!AskQuestionnaire(q_runtime, did, "Q4", poprun) &&
		             q_runtime.GetPendingQuestion(did, still_there),
		             "ESC defers without answering, and the question keeps waiting");
		ok &= ToolExpect(q_runtime.AnswerQuestion(did, "a", derr) && WaitStatus(q_runtime, did, "ready"),
		             "the deferred question is answered through the normal path afterwards");

		// The batched ask (Seppo 2026-12-31): two related decisions ride in ONE call; the flow
		// walks their pages and delivers the reviewed set when the overview is submitted.
		q_providers.Add("QB").script << AskBatchCall("qb1", {
			String("{\"question\":\"Pick the driver\",\"options\":[\"igc0\",\"vtnet0\"]}"),
			String("{\"question\":\"Reboot now?\",\"options\":\"yes\\nno\"}")
		}) << Text("batch done");
		String bid, berror;
		ok &= ToolExpect(q_runtime.Create("QB", q_config, bid, berror) && q_runtime.Send(bid, "go", berror) &&
		             WaitQuestion(q_runtime, bid), "the batch session parks on its questions");
		AgentQuestion batch_q;
		q_runtime.GetPendingQuestion(bid, batch_q);
		ok &= ToolExpect(batch_q.AskCount() == 2 && batch_q.Item(0).text == "Pick the driver" &&
		                 batch_q.Item(0).options == "igc0\nvtnet0" && batch_q.Item(1).options == "yes\nno",
		                 "both questions of the batch wait side by side");
		Vector<int> bpicks;
		PopupRunner bpop = [&](const PopupSpec&) {
			PopupResult r;
			r.choice = bpicks.GetCount() ? bpicks[0] : -1;
			if(bpicks.GetCount())
				bpicks.Remove(0);
			return r;
		};
		bpicks.Add(0); // Q1 page: "igc0" (rows: igc0, vtnet0, custom, review)
		bpicks.Add(1); // Q2 page: "no"  (rows: yes, no, custom, previous, review)
		bpicks.Add(2); // overview: Submit answers (rows: two summaries, submit)
		ok &= ToolExpect(AskQuestionnaire(q_runtime, bid, "QB", bpop) &&
		             WaitStatus(q_runtime, bid, "ready") &&
		             LastOf(q_runtime, bid, "tool").Find("1. Pick the driver") >= 0 &&
		             LastOf(q_runtime, bid, "tool").Find("Answer: igc0") >= 0 &&
		             LastOf(q_runtime, bid, "tool").Find("2. Reboot now?") >= 0 &&
		             LastOf(q_runtime, bid, "tool").Find("Answer: no") >= 0 &&
		             LastOf(q_runtime, bid, "assistant") == "batch done",
		             "submitting the overview delivers every answer numbered under its question");

		// Composer-side partial fill: one answer takes the first open slot and the wait ends
		// only once the whole batch is covered.
		q_providers.Add("QC").script << AskBatchCall("qc1", {
			String("{\"question\":\"Slot one?\",\"options\":[\"a\",\"b\"]}"),
			String("{\"question\":\"Slot two?\",\"options\":[\"c\",\"d\"]}")
		}) << Text("partial done");
		String cid2, cerr2;
		ok &= ToolExpect(q_runtime.Create("QC", q_config, cid2, cerr2) && q_runtime.Send(cid2, "go", cerr2) &&
		             WaitQuestion(q_runtime, cid2), "the partial-fill session parks");
		ok &= ToolExpect(q_runtime.AnswerQuestion(cid2, "a-picked", cerr2),
		                 "the first single answer is accepted");
		AgentQuestion half_q;
		ok &= ToolExpect(q_runtime.GetPendingQuestion(cid2, half_q) && half_q.FirstUnanswered() == 1,
		                 "the unfilled slot keeps the ask waiting");
		String full_error;
		Vector<String> rest;
		rest.Add(String()); // the already-filled slot is not re-delivered...
		rest.Add("d-typed");
		ok &= ToolExpect(q_runtime.AnswerQuestions(cid2, rest, full_error) &&
		             WaitStatus(q_runtime, cid2, "ready") &&
		             LastOf(q_runtime, cid2, "tool").Find("Answer: a-picked") >= 0 &&
		             LastOf(q_runtime, cid2, "tool").Find("Answer: d-typed") >= 0,
		             "the atomic submit completes the batch with its earlier partial answer kept");

		// An unfinished batch defers instead of submitting blanks: answer one page, jump to the
		// overview, hit Submit with the other still open -- the ask must keep waiting.
		q_providers.Add("QD").script << AskBatchCall("qd1", {
			String("{\"question\":\"One?\",\"options\":[\"x\",\"y\"]}"),
			String("{\"question\":\"Two?\",\"options\":[\"z\",\"w\"]}")
		}) << Text("deferred batch");
		String ddid, dderr;
		ok &= ToolExpect(q_runtime.Create("QD", q_config, ddid, dderr) && q_runtime.Send(ddid, "go", dderr) &&
		             WaitQuestion(q_runtime, ddid), "the deferring batch parks");
		Vector<int> dpicks;
		dpicks.Add(0); // Q1: "x"
		dpicks.Add(3); // Q1 page review row -> overview
		dpicks.Add(2); // overview Submit with question two unanswered
		PopupRunner dpop = [&](const PopupSpec&) {
			PopupResult r;
			r.choice = dpicks.GetCount() ? dpicks[0] : -1;
			if(dpicks.GetCount())
				dpicks.Remove(0);
			return r;
		};
		AgentQuestion open_q;
		String dfinish;
		ok &= ToolExpect(!AskQuestionnaire(q_runtime, ddid, "QD", dpop) &&
		             q_runtime.GetPendingQuestion(ddid, open_q) && open_q.AskCount() == 2,
		                 "an incomplete submit defers and the batch keeps waiting");
		Vector<String> both;
		both.Add("x");
		both.Add("w");
		ok &= ToolExpect(q_runtime.AnswerQuestions(ddid, both, dfinish) &&
		             WaitStatus(q_runtime, ddid, "ready"),
		                 "the deferred batch is completed through the direct path afterwards");
		q_runtime.Shutdown();
	}
	{
		// A pause mid-question voids the wait instead of hanging the worker (the same release
		// path approvals ride: cancel_requested wakes the condition variable).
		ArrayMap<String, ScriptProvider> c_providers;
		c_providers.Add("C").script << AskCall("c1", "Abort question?", "yes\nno") << Text("never runs");
		AgentSessionRuntime c_runtime(AppendFileName(home, "catalog-c.json"), [&](const AgentSessionInfo& info) -> LlmProvider* {
			return &c_providers.Get(info.name);
		}, AgentSessionToolPolicy::STANDARD_TOOLS, AgentSessionTextStreamPolicy::NON_STREAMING);
		String cid, cerror;
		AgentConfig c_config = config;
		ok &= ToolExpect(c_runtime.Create("C", c_config, cid, cerror) && c_runtime.Send(cid, "decide", cerror),
		                 "the aborting session starts");
		bool raised = false;
		AgentQuestion shown;
		for(int i = 0; i < 300 && !raised; i++) {
			Sleep(50);
			raised = c_runtime.GetPendingQuestion(cid, shown);
		}
		ok &= ToolExpect(raised, "the aborting session raises its question");
		String perr;
		bool paused = c_runtime.Pause(cid, perr);
		bool left_running = false;
		for(int i = 0; i < 200; i++) { // up to ~10 s for the worker to unwind
			Sleep(50);
			AgentSessionInfo info;
			if(c_runtime.GetInfo(cid, info) && info.status != "running" && info.status != "queued")
				break;
			left_running = i == 199;
		}
		AgentSessionInfo after;
		ok &= ToolExpect(paused && !left_running && c_runtime.GetInfo(cid, after) &&
		             after.status != "running" && after.status != "queued" &&
		             !c_runtime.GetPendingQuestion(cid, shown),
		             Format("pause unwinds the waiting question (status %s)", ~after.status));
		c_runtime.Shutdown();
	}
	{
		// A fresh runtime over the same catalog (daemon restart, resume after reboot): the
		// remembered approval must suppress the prompt without anyone deciding again.
		AgentSessionRuntime runtime(AppendFileName(home, "catalog.json"), [&](const AgentSessionInfo& info) -> LlmProvider* {
			return &providers.Get(info.name);
		}, AgentSessionToolPolicy::APPROVED_TOOLS, AgentSessionTextStreamPolicy::TEXT_DELTAS);
		String error;
		providers.Get("Session").Reset();
		AgentSessionInfo rinfo;
		bool got = runtime.GetInfo(kept_sid, rinfo);
		// A restored session comes back stopped/paused like any recovered thread; sending
		// into it means "resume and run" (the TUI's rule), so wake it before the check.
		if(got && rinfo.status != "running" && rinfo.status != "queued") {
			String rerr;
			runtime.Resume(kept_sid, true, rerr);
		}
		// If the gate forgot the decision it would park on a fresh approval instead of
		// reaching "ready", so the status alone proves silence.
		ok &= ToolExpect(got && runtime.Send(kept_sid, "run once more", error) && WaitStatus(runtime, kept_sid, "ready") &&
		             FileExists(AppendFileName(work, "s3.txt")),
		             Format("restart: the remembered tool runs silently from the restored session (status was %s)",
		                    got ? AsString(rinfo.status) : "?"));
		AgentSessionInfo restored;
		ok &= ToolExpect(runtime.GetInfo(kept_sid, restored) &&
		             FindIndex(restored.approved_tools, String("shell")) >= 0,
		             "restart: the restored session still carries its remembered approvals");
		runtime.Shutdown();
	}

#ifdef PLATFORM_POSIX
	{
		// The tty bridge (Seppo, 2026-12-30): channel-level round trip first, then the whole
		// path through Create/Send/approval with a scripted "tty" call against an echo console.
		String sock = AppendFileName(home, "tty-echo.sock");
		TtyChannel direct;
		String terr;
		UnixEchoServer echo;
		ok &= ToolExpect(echo.Start(sock), "the echo console listens on a unix socket");
		ok &= ToolExpect(direct.Open(sock, terr), Format("the channel connects (%s)", ~terr));
		bool wrote = direct.Write("ping\n", terr);
		String echoed = direct.Drain(1500);
		ok &= ToolExpect(wrote && echoed.Find("ping") >= 0,
		                 Format("the write reaches the console and the echo comes back (%s)", ClipToolResult(echoed, 2)));
		direct.Close();
		ok &= ToolExpect(direct.GetEndpoint().IsEmpty(), "closing detaches the channel");

		AgentConfig tty_config = config;
		tty_config.tty_endpoint = sock;
		ArrayMap<String, ScriptProvider> tty_providers;
		tty_providers.Add("Tty").script << TtyCall("t1", "AT\r") << Text("console ok");
		AgentSessionRuntime tty_runtime(AppendFileName(home, "tty-catalog.json"),
		                            [&](const AgentSessionInfo& info) -> LlmProvider* {
			                            return &tty_providers.Get(info.name);
		                            }, AgentSessionToolPolicy::APPROVED_TOOLS, AgentSessionTextStreamPolicy::TEXT_DELTAS);
		String tid,terror2;
		Answers answers;
		answers.choices << 0;
		ok &= ToolExpect(tty_runtime.Create("Tty", tty_config, tid, terror2),
		             "tty: the session creates with its endpoint attached");
		AgentSessionInfo tinfo;
		tty_runtime.GetInfo(tid, tinfo);
		ok &= ToolExpect(tinfo.tty_endpoint == sock, "the created session carries the endpoint");
		ok &= ToolExpect(tty_runtime.Send(tid, "say AT", terror2) && WaitApproval(tty_runtime, tid),
		             "tty: the call waits for approval like shell does");
		ok &= ToolExpect(AskToolApproval(tty_runtime, tid, "Tty", answers.Runner()) &&
		             answers.shown.GetCount() == 1 && answers.shown[0].message.Find("tty") >= 0,
		             "tty: the approval popup names the tool");
		ok &= ToolExpect(WaitStatus(tty_runtime, tid, "ready") &&
		             LastOf(tty_runtime, tid, "tool").Find("AT") >= 0 &&
		             LastOf(tty_runtime, tid, "assistant") == "console ok",
		             "tty: the echoed command is the tool result and the turn finishes");
		ok &= ToolExpect(tty_runtime.SetTty(tid, String(), terror2), "tty: SetTty(\"\") detaches");
		tty_runtime.GetInfo(tid, tinfo);
		ok &= ToolExpect(tinfo.tty_endpoint.IsEmpty(), "tty: the catalog shows the attachment cleared");
		tty_providers.Get("Tty").Reset();
		tty_providers.Get("Tty").script.Clear();
		tty_providers.Get("Tty").script << TtyCall("t2", "AT") << Text("not reached");
		// Yolo for this phase: the detached call must reach the tool (and its "not attached"
		// report) without parking on an approval nobody would answer in this probe.
		ok &= ToolExpect(tty_runtime.SetApprovalMode(tid, "yolo", terror2), "tty: yolo for the detached re-send");
		ok &= ToolExpect(tty_runtime.Send(tid, "again", terror2) && WaitStatus(tty_runtime, tid, "ready") &&
		             LastOf(tty_runtime, tid, "tool").Find("no tty is attached") >= 0,
		             "tty: after detaching the tool reports the missing attachment instead of failing obscurely");
		// A character device opens too: /dev/null takes writes and never answers.
		TtyChannel dev;
		ok &= ToolExpect(dev.Open("/dev/null", terr), "/dev/null opens as a character device");
		dev.Write("x", terr);
		ok &= ToolExpect(dev.Drain(300).Find("no tty output") >= 0, "a silent device reports no output");
		dev.Close();
		echo.Stop();
		tty_runtime.Shutdown();
	}
#endif

	// The real OpenAiCompatibleProvider against a local fake endpoint.
	FakeOpenAiServer server;
	server.replies.Add(ToolCallReply("http-call-1", "printf http-ok"));
	server.replies.Add(TextReply("HTTP ", "done"));
	FakeOpenAiServer::Reply denied;
	denied.status = 401;
	denied.json = "{\"error\":{\"message\":\"No auth credentials found\",\"code\":401}}";
	server.replies.Add(denied);
	server.replies.Add(ReasoningReply("Thinking about ", "the answer.", "Reasoned answer"));
	ok &= ToolExpect(server.Start(), "the fake endpoint listens on 127.0.0.1");
	if(server.port) {
		AgentConfig http = config;
		http.provider_endpoint = server.Url();
		http.api_key = "${file:~/openrouter-apikey.txt}";
		http.model_name = "fake/http-model";
		AgentSessionRuntime runtime(AppendFileName(home, "http-catalog.json"), {}, AgentSessionToolPolicy::APPROVED_TOOLS,
		                            AgentSessionTextStreamPolicy::TEXT_DELTAS);
		String deltas;
		std::mutex delta_mutex;
		runtime.WhenStream = [&](const AgentSessionStreamEvent& e) {
			std::lock_guard<std::mutex> lock(delta_mutex);
			if(e.kind == AgentSessionStreamKind::TEXT_DELTA) deltas << e.text;
		};
		String id, error;
		Answers answers;
		answers.choices << 0;
		ok &= ToolExpect(runtime.Create("HTTP", http, id, error) && runtime.Send(id, "run printf", error) && WaitApproval(runtime, id),
		             "HTTP: the streamed tool call waits for approval");
		ok &= ToolExpect(AskToolApproval(runtime, id, "HTTP", answers.Runner()) && answers.shown.GetCount() == 1 &&
		             answers.shown[0].message.Find("$ printf http-ok") >= 0, "HTTP: the popup shows the command");
		ok &= ToolExpect(WaitStatus(runtime, id, "ready") && LastOf(runtime, id, "tool").Find("http-ok") >= 0 &&
		             LastOf(runtime, id, "assistant") == "HTTP done", "HTTP: the command ran and the answer arrived");
		{
			std::lock_guard<std::mutex> lock(delta_mutex);
			ok &= ToolExpect(deltas == "HTTP done", "HTTP: the answer streamed as deltas");
		}
		std::lock_guard<std::mutex> lock(server.mutex);
		ok &= ToolExpect(server.bodies.GetCount() == 2 && server.auth.GetCount() == 2 &&
		             server.auth[0] == "Bearer " + fake_key && server.auth[1] == server.auth[0],
		             "HTTP: the key from the key file is sent as the bearer token");
		ok &= ToolExpect(server.bodies.GetCount() == 2 && server.bodies[0].Find("\"fake/http-model\"") >= 0 &&
		             server.bodies[0].Find("\"name\":\"shell\"") >= 0 && server.bodies[0].Find("\"stream\":true") >= 0 &&
		             server.bodies[1].Find("http-ok") >= 0 && server.bodies[1].Find("http-call-1") >= 0,
		             "HTTP: requests carry the model, the tools and the tool result");
	}
	if(server.port) {
		AgentConfig http = config;
		http.provider_endpoint = server.Url();
		http.api_key = "${file:~/openrouter-apikey.txt}";
		http.model_name = "fake/http-model";
		AgentSessionRuntime runtime(AppendFileName(home, "http-error-catalog.json"), {}, AgentSessionToolPolicy::APPROVED_TOOLS,
		                            AgentSessionTextStreamPolicy::TEXT_DELTAS);
		String id, error;
		AgentSessionInfo info;
		ok &= ToolExpect(runtime.Create("HTTP error", http, id, error) && runtime.Send(id, "hello", error) &&
		             WaitStatus(runtime, id, "error") && runtime.GetInfo(id, info) && info.last_error.Find("401") >= 0 &&
		             ReadableTurnError(info.last_error).Find("Check the API key") >= 0,
		             "HTTP 401: the turn fails with a readable error");
		ok &= ToolExpect(info.last_error.Find(fake_key) < 0, "the error does not contain the key");
		runtime.Shutdown();
	}
	if(server.port) {
		// TEXT_AND_REASONING_DELTAS: the reasoning streams before the text, in one sequence.
		AgentConfig http = config;
		http.provider_endpoint = server.Url();
		http.api_key = "${file:~/openrouter-apikey.txt}";
		http.model_name = "fake/http-model";
		AgentSessionRuntime runtime(AppendFileName(home, "http-reasoning-catalog.json"), {}, AgentSessionToolPolicy::NO_TOOLS,
		                            AgentSessionTextStreamPolicy::TEXT_AND_REASONING_DELTAS);
		String trace;
		int64 expected_sequence = 0;
		bool ordered = true;
		std::mutex trace_mutex;
		runtime.WhenStream = [&](const AgentSessionStreamEvent& e) {
			std::lock_guard<std::mutex> lock(trace_mutex);
			if(e.sequence != expected_sequence++) ordered = false;
			if(e.kind == AgentSessionStreamKind::REASONING_DELTA) trace << "R[" << e.text << "]";
			else if(e.kind == AgentSessionStreamKind::TEXT_DELTA) trace << "T[" << e.text << "]";
			else if(e.kind == AgentSessionStreamKind::COMPLETE) trace << "C";
		};
		String id, error;
		Conversation c;
		ok &= ToolExpect(runtime.Create("HTTP reasoning", http, id, error) && runtime.Send(id, "think", error) &&
		             WaitStatus(runtime, id, "ready"), "HTTP reasoning: the turn completes");
		for(int64 end = msecs() + 5000; msecs() < end; Sleep(2)) {
			std::lock_guard<std::mutex> lock(trace_mutex);
			if(trace.EndsWith("C")) break;
		}
		{
			std::lock_guard<std::mutex> lock(trace_mutex);
			ok &= ToolExpect(trace == "R[Thinking about ]R[the answer.]T[Reasoned answer]C" && ordered,
			             "HTTP reasoning: reasoning deltas stream before the text in one ordered sequence");
		}
		runtime.GetConversation(id, c);
		String reasoning;
		for(int m : c.GetPath()) if(c.Get(m).role == "assistant") reasoning = c.Get(m).reasoning;
		ok &= ToolExpect(reasoning == "Thinking about the answer." && LastOf(runtime, id, "assistant") == "Reasoned answer",
		             "HTTP reasoning: the message keeps the whole reasoning once");
		std::lock_guard<std::mutex> lock(server.mutex);
		ok &= ToolExpect(server.bodies.GetCount() == 4 && server.bodies.Top().Find("\"stream\":true") >= 0,
		                 "HTTP reasoning: one streamed request");
		runtime.Shutdown();
	}
	server.Stop();
	// The peek store's fold rules (Seppo 2027-01-01): append-only full revisions keyed by id,
	// junk lines skip, event history survives the fold, and an unknown scope mirrors nothing.
	{
		PeekStore store(AppendFileName(home, "peeks-fold.jsonl"));
		String perr;
		PeekNote n;
		n.author = "operator";
		n.title = "check the lane builds";
		n.body = "Rebuild the zone seats before lunch.";
		ok &= ToolExpect(store.Append(n, perr), ~String("peek append: ") + perr);
		ok &= ToolExpect(!n.id.IsEmpty() && n.created > 0, "append stamps id and created");
		Vector<PeekNote> notes = store.ReadAll(perr);
		ok &= ToolExpect(notes.GetCount() == 1 && notes[0].id == n.id && notes[0].Status() == "pending" &&
		             notes[0].LastAnswer().IsEmpty() && notes[0].PromoteRef().IsEmpty(),
		             "a fresh note folds to pending with no answer or promote ref");
		PeekEvent ev;
		ev.kind = "answer";
		ev.by = "worker-1";
		ev.text = "All six lanes cycle clean.";
		notes[0].events.Add(ev);
		ok &= ToolExpect(store.Append(notes[0], perr), ~String("peek revision: ") + perr);
		notes = store.ReadAll(perr);
		ok &= ToolExpect(notes.GetCount() == 1 && notes[0].Status() == "answered" &&
		             notes[0].LastAnswer() == "All six lanes cycle clean." &&
		             notes[0].events.GetCount() == 1 && notes[0].events[0].by == "worker-1",
		             "the last revision wins the fold and keeps the pinned answerer");
		PeekEvent pe;
		pe.kind = "promote";
		pe.by = "operator";
		pe.text = "seeded-thread-id";
		notes[0].events.Add(pe);
		ok &= ToolExpect(store.Append(notes[0], perr), ~String("peek promote: ") + perr);
		notes = store.ReadAll(perr);
		ok &= ToolExpect(notes.GetCount() == 1 && notes[0].Status() == "promoted" &&
		             notes[0].PromoteRef() == "seeded-thread-id" && notes[0].events.GetCount() == 2,
		             "a promoted note links its conversation and keeps both events");
		// Junk lines skip like the board's replay, and a second id stays its own note.
		SaveFile(store.GetPath(), LoadFile(store.GetPath()) + "{broken json\nthis line has no braces either\n");
		PeekNote other;
		other.author = "operator";
		other.title = "second peek";
		other.body = "Unrelated steering.";
		ok &= ToolExpect(store.Append(other, perr), ~String("second peek append: ") + perr);
		notes = store.ReadAll(perr);
		ok &= ToolExpect(notes.GetCount() == 2 && notes.Top().title == "second peek",
		                 "junk lines skip and distinct ids stay distinct");
		DeleteFile(store.GetPath());
	}
	DeleteFolderDeep(home);
	if(ok)
		Cout() << "TOOLS_TEST_PASS\n";
	return ok;
}

}
