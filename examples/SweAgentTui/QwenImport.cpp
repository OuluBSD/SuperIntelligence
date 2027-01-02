#include "QwenImport.h"

namespace Upp {

// The qwen session store, as read from ~/Ohjelmat/qwen-code's own source (2027-01-02):
// ~/.qwen/projects/<cwd-slug>/chats/<uuid>.jsonl holds one record per line -- uuid/parentUuid
// chains, ISO timestamps, and message.parts of {text}, {text, thought}, {functionCall} or
// {functionResponse}. Only the human-visible turns are imported: type user with provenance
// real_user, type assistant, and the tool_result records answering calls; the system records
// (file-history snapshots, permission context, task notifications) never reach a reader.

namespace {

String sRoot()
{
	String env = GetEnv("QWEN_PROJECTS_DIR");
	return env.IsEmpty() ? AppendFileName(GetHomeDirectory(), ".qwen/projects") : env;
}

// "2026-12-29T12:55:15.347Z" -> epoch seconds, or 0 when it does not parse. Deliberately its
// own little scanner: the format is fixed by qwen's writer and a general parser would be more
// code than the five fields it reads here.
int64 sParseIso8601(const String& s)
{
	if(s.GetLength() < 20 || s[4] != '-' || s[7] != '-' || s[10] != 'T')
		return 0;
	auto num = [&s](int at, int len) -> int {
		int v = 0;
		for(int i = at; i < at + len; i++) {
			if(s[i] < '0' || s[i] > '9')
				return -1;
			v = v * 10 + (s[i] - '0');
		}
		return v;
	};
	int y = num(0, 4), mo = num(5, 2), d = num(8, 2);
	int h = num(11, 2), mi = num(14, 2), sec = num(17, 2);
	if(y < 1970 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || sec > 60)
		return 0;
	static const int dim[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	bool leap = y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
	int days = 0;
	for(int yy = 1970; yy < y; yy++)
		days += (yy % 4 == 0 && (yy % 100 != 0 || yy % 400 == 0)) ? 366 : 365;
	for(int m = 1; m < mo; m++)
		days += dim[m - 1] + (m == 2 && leap ? 1 : 0);
	days += d - 1;
	return int64(days) * 86400 + int64(h) * 3600 + int64(mi) * 60 + sec;
}

Time sTime(const String& iso)
{
	int64 e = sParseIso8601(iso);
	return e ? Time(e) : Time();
}

Value sParseLine(const String& line)
{
	try {
		return ParseJSON(line);
	}
	catch(...) {
		return Value();
	}
}

// A missing map key comes back as an Error value in this tree, not Null -- a plain type test
// would mistake the error for data. Asking the map first makes absent fields plain void
// Values everywhere downstream.
Value sGet(const Value& v, const char *key)
{
	if(!v.Is<ValueMap>())
		return Value();
	const ValueMap& m = v;
	return m.Get(String(key));
}

Vector<String> sLines(const String& text)
{
	Vector<String> out;
	int from = 0;
	for(;;) {
		int nl = text.Find('\n', from);
		out.Add(nl < 0 ? text.Mid(from) : text.Mid(from, nl - from));
		if(nl < 0)
			break;
		from = nl + 1;
	}
	return out;
}

// One turn's text out of the record's parts, in order: visible text joined by blank lines,
// the first thought part kept as reasoning.
void sReadParts(const Value& record, String& text, String& reasoning)
{
	Value parts = sGet(sGet(record, "message"), "parts");
	if(!parts.Is<ValueArray>())
		return;
	const ValueArray& list = parts;
	StringBuffer body;
	for(int i = 0; i < list.GetCount(); i++) {
		Value t = sGet(list[i], "text");
		if(t.Is<String>()) {
			String s = AsString(t);
			if(TrimBoth(s).IsEmpty())
				continue;
			if(body.GetCount())
				body << "\n\n";
			body << s;
		}
		Value th = sGet(list[i], "thought");
		if(th.Is<String>() && reasoning.IsEmpty() && !AsString(th).IsEmpty())
			reasoning = AsString(th);
	}
	text = String(body);
}

// The listing view of one session file, or nothing when it holds no importable turn.
bool sInspect(const String& path, const String& project, QwenSessionInfo& info, String& error)
{
	info = QwenSessionInfo();
	info.path = path;
	info.project = project;
	String text = LoadFile(path);
	if(text.IsEmpty()) {
		error = "cannot read " + path;
		return false;
	}
	const Vector<String>& lines = sLines(text);
	bool titled = false;
	for(int i = 0; i < lines.GetCount(); i++) {
		const String& line = lines[i];
		if(TrimRight("\r", line).IsEmpty() || line[0] != '{')
			continue;
		Value rec = sParseLine(TrimRight("\r", line));
		if(!rec.Is<ValueMap>())
			continue;
		Value id = sGet(rec, "sessionId");
		if(id.Is<String>() && info.session_id.IsEmpty())
			info.session_id = AsString(id);
		Value cwd = sGet(rec, "cwd");
		if(cwd.Is<String>() && info.cwd.IsEmpty())
			info.cwd = AsString(cwd);
		int64 ts = sParseIso8601(AsString(sGet(rec, "timestamp")));
		if(ts)
			info.updated = max(info.updated, ts);
		String type = AsString(sGet(rec, "type")), prov = AsString(sGet(rec, "provenance"));
		if((type == "user" && prov == "real_user") || type == "assistant") {
			info.messages++;
			if(!titled && type == "user") {
				String body, reasoning;
				sReadParts(rec, body, reasoning);
				String one = TrimBoth(body);
				one.Replace("\n", " ");
				one.Replace("\t", " ");
				// Blank runs squashed by hand -- this tree's Replace takes every occurrence at
				// once, and a per-char append would stringify through int promotion. Runs go by
				// Mid so only Strings ever get concatenated.
				String flat;
				for(int k = 0; k < one.GetCount();) {
					bool is_sp = one[k] == ' ';
					int j = k;
					while(j < one.GetCount() && (one[j] == ' ') == is_sp)
						j++;
					flat += is_sp ? String(" ") : one.Mid(k, j - k);
					k = j;
				}
				one = flat;
				if(!one.IsEmpty()) {
					info.title = one.Left(60);
					titled = true;
				}
			}
		}
	}
	return titled && !info.session_id.IsEmpty();
}

}

Vector<QwenSessionInfo> ListQwenSessions(String& error)
{
	error.Clear();
	Vector<QwenSessionInfo> out;
	String root = sRoot();
	if(!DirectoryExists(root)) {
		error = "no qwen sessions directory (" + root + ")";
		return out;
	}
	// This tree's FindFile hands back bare names; every path gets rejoined by hand.
	FindFile slug(AppendFileName(root, "*"));
	while(slug) {
		if(slug.IsFolder() && !slug.GetName().IsEmpty() && slug.GetName()[0] != '.' &&
		   slug.GetName() != "." && slug.GetName() != "..") {
			String project_dir = AppendFileName(root, slug.GetName());
			String chats = AppendFileName(project_dir, "chats");
			FindFile chat(AppendFileName(chats, "*.jsonl"));
			while(chat) {
				if(chat.IsFile()) {
					QwenSessionInfo info;
					String local_error;
					if(sInspect(AppendFileName(chats, chat.GetName()), slug.GetName(), info, local_error))
						out.Add(info);
				}
				++chat;
			}
		}
		++slug;
	}
	Sort(out, [](const QwenSessionInfo& a, const QwenSessionInfo& b) { return a.updated > b.updated; });
	return out;
}

bool ConvertQwenSession(const String& path, Conversation& conv, String& error)
{
	error.Clear();
	conv = Conversation();
	String text = LoadFile(path);
	if(text.IsEmpty()) {
		error = "cannot read " + path;
		return false;
	}
	const Vector<String>& lines = sLines(text);
	int last = -1; // the previous conversation message id, -1 before the first
	for(int li = 0; li < lines.GetCount(); li++) {
		const String& line = lines[li];
		if(TrimRight("\r", line).IsEmpty() || line[0] != '{')
			continue;
		Value rec = sParseLine(TrimRight("\r", line));
		if(!rec.Is<ValueMap>())
			continue;
		String type = AsString(sGet(rec, "type")), prov = AsString(sGet(rec, "provenance"));
		String stamp = AsString(sGet(rec, "timestamp"));
		Value parts = sGet(sGet(rec, "message"), "parts");
		if(!parts.Is<ValueArray>())
			continue;
		const ValueArray& list = parts;

		if(type == "user" && prov == "real_user") {
			String body, reasoning;
			sReadParts(rec, body, reasoning);
			if(TrimBoth(body).IsEmpty())
				continue;
			ConversationMessage& m = conv.Add(last, "user", body);
			m.created = sTime(stamp);
			last = m.id;
		}
		else if(type == "assistant") {
			String body, reasoning;
			sReadParts(rec, body, reasoning);
			bool has_calls = false;
			for(int i = 0; i < list.GetCount(); i++)
				if(!sGet(list[i], "functionCall").Is<void>())
					has_calls = true;
			// A call-only record still speaks: an empty answer with tool calls is a step. A
			// pure-thought record with neither text nor calls says nothing a reader needs.
			if(body.IsEmpty() && reasoning.IsEmpty() && !has_calls)
				continue;
			ConversationMessage& m = conv.Add(last, "assistant", body);
			m.created = sTime(stamp);
			m.model = AsString(sGet(rec, "model"));
			m.reasoning = reasoning;
			for(int i = 0; i < list.GetCount(); i++) {
				Value call = sGet(list[i], "functionCall");
				if(!call.Is<ValueMap>())
					continue;
				ToolCall tc;
				tc.id = AsString(sGet(call, "id"));
				tc.name = AsString(sGet(call, "name"));
				Value args = sGet(call, "args");
				tc.arguments = args.Is<void>() ? String() : AsJSON(args);
				m.tool_calls.Add(tc);
			}
			last = m.id;
		}
		else if(type == "tool_result") {
			for(int i = 0; i < list.GetCount(); i++) {
				Value resp = sGet(list[i], "functionResponse");
				if(!resp.Is<ValueMap>())
					continue;
				// The response object carries the tool's outcome ("output" for shell runs,
				// whatever else each tool returns); anything unrecognised rides as its JSON.
				Value inner = sGet(resp, "response");
				String content;
				Value out = sGet(inner, "output");
				if(out.Is<String>())
					content = AsString(out);
				else {
					Value res = sGet(inner, "result");
					if(res.Is<String>())
						content = AsString(res);
					else
						content = inner.Is<void>() ? String() : AsJSON(inner);
				}
				ConversationMessage& m = conv.Add(last, "tool", content);
				m.created = sTime(stamp);
				m.tool_call_id = AsString(sGet(resp, "id"));
				last = m.id;
			}
		}
		// Everything else -- system snapshots, notifications, permission context -- is dropped.
	}
	if(conv.messages.IsEmpty()) {
		error = "the session holds no importable turns";
		return false;
	}
	return true;
}

}