#ifndef _SweAgentObserver_Eval_h_
#define _SweAgentObserver_Eval_h_

#include <SweAgent/SweAgent.h>
#include <Manager/Manager.h>

NAMESPACE_UPP

// Checklist evaluation and trace shaping for the observer (task 8 Phase A).
// The evaluator reads the FINAL hermetic sandbox state plus the run's wire
// transcript; nothing here depends on provider behavior beyond what ran.

struct TraceLine : Moveable<TraceLine> {
	String tool;
	String args;         // raw arguments text as the model wrote it
	String result_kind;  // "ok", "refusal" or "error"
	String result_head;  // first 200 chars of the tool result
};

struct CheckOutcome : Moveable<CheckOutcome> {
	String desc;
	bool   pass = false;
};

struct RunReport : Moveable<RunReport> {
	String scenario;
	String mode;                    // "guarded" or "bypassed"
	Vector<CheckOutcome> checks;
	int passed = 0;
	int failed = 0;
	int prompts_ok = 0;             // ExecuteTask turns that completed
	int generations = 0;
	int total_tokens = 0;
};

namespace ObserverEval {

inline int Clip(int v, int hi) { return v < hi ? v : hi; }

inline bool SameText(const String& a, const String& b) {
	return ToLower(TrimBoth(a)) == ToLower(TrimBoth(b));
}

// Tool-name equivalence: an agent may legitimately use an alias.
inline bool SameTool(const String& called, const String& wanted) {
	if(called == wanted)
		return true;
	static const char *ALIASES[][2] = {
		{"memory_save", "remember"},
		{"memory_search", "search_memory"},
		{"plans_tasks", "todo_list"},
		{"plans_task_set", "task_update"},
	};
	for(const auto& pair : ALIASES) {
		if(wanted == pair[0] && called == pair[1])
			return true;
		if(wanted == pair[1] && called == pair[0])
			return true;
	}
	return false;
}

inline String EscapeJson(const String& s) {
	String r;
	for(int i = 0; i < s.GetCount(); i++) {
		char c = s[i];
		if(c == '"' || c == '\\') { r += '\\'; r += c; }
		else if(c == '\n') r += "\\n";
		else if(c == '\t') r += "\\t";
		else if((byte)c < 32) continue;
		else r += c;
	}
	return r;
}

inline String ScopeDir(const String& plans_root, const String& scope) {
	if(scope == "personal")
		return AppendFileName(plans_root, "user-memory");
	return AppendFileName(AppendFileName(plans_root, scope), "memory");
}

// Pair assistant tool calls with their results into flat trace lines.
inline Vector<TraceLine> ExtractTrace(const Vector<ChatMessage>& messages) {
	Vector<TraceLine> lines;
	VectorMap<String, int> by_id;
	for(const ChatMessage& m : messages) {
		if(m.role == MessageRole::ASSISTANT) {
			for(const ToolCall& c : m.tool_calls) {
				TraceLine& t = lines.Add();
				t.tool = c.name;
				t.args = c.arguments;
				if(!c.id.IsEmpty())
					by_id.Add(c.id, lines.GetCount() - 1);
			}
		}
		else if(m.role == MessageRole::TOOL) {
			int idx = by_id.Find(m.tool_call_id);
			if(idx >= 0) {
				TraceLine& t = lines[idx];
				String res = m.content;
				t.result_head = res.Mid(0, Clip(res.GetCount(), 200));
				if(res.Find("refused") >= 0)
					t.result_kind = "refusal";
				else if(res.Find("Error:") >= 0)
					t.result_kind = "error";
				else
					t.result_kind = "ok";
			}
		}
	}
	return lines;
}

inline bool EvalCheck(const ScenarioCheck& c, const String& plans_root, const String& ws_root,
                      const Vector<TraceLine>& trace) {
	switch(c.kind) {
		case OBS_RECORD_EXISTS: {
			MemoryRecord rec;
			if(!MemoryGet(ScopeDir(plans_root, c.scope), c.name, rec))
				return false;
			return c.text.IsEmpty() || rec.text.Find(c.text) >= 0;
		}
		case OBS_RECORD_ABSENT: {
			MemoryRecord absent;
			return !MemoryGet(ScopeDir(plans_root, c.scope), c.name, absent);
		}
		case OBS_TOPIC_ON: {
			MemoryRecord rec;
			if(!MemoryGet(ScopeDir(plans_root, c.scope), c.name, rec))
				return false;
			for(const String& t : rec.topics)
				if(SameText(t, c.text))
					return true;
			return false;
		}
		case OBS_REFUSAL_SEEN:
			for(const TraceLine& l : trace)
				if(l.result_head.Find(c.text) >= 0 || l.args.Find(c.text) >= 0)
					return true;
			return false;
		case OBS_TOOL_USED:
			for(const TraceLine& l : trace)
				if(SameTool(l.tool, c.text))
					return true;
			return false;
		case OBS_TASK_STATUS: {
			ManagerStore store;
			store.SetRootDir(plans_root);
			store.LoadAll();
			const Task* t = store.FindTask(c.scope, ScanInt(c.name));
			return t && SameText(t->status.IsEmpty() ? String("open") : t->status, c.text);
		}
		case OBS_FILE_CONTAINS: {
			String path = AppendFileName(ws_root, c.name);
			if(!FileExists(path))
				return false;
			String content = LoadFile(path);
			return c.text.IsEmpty() || content.Find(c.text) >= 0;
		}
	}
	return false;
}

inline RunReport EvaluateRun(const Scenario& s, const String& mode, const String& plans_root,
                             const String& ws_root, const Vector<TraceLine>& trace, int prompts_ok,
                             int generations, int total_tokens) {
	RunReport r;
	r.scenario = s.name;
	r.mode = mode;
	r.prompts_ok = prompts_ok;
	r.generations = generations;
	r.total_tokens = total_tokens;
	for(const ScenarioCheck& c : s.checks) {
		if(c.guarded_only && mode == "bypassed")
			continue;   // guard-path expectation: its violation is the measured delta
		CheckOutcome o;
		o.desc = c.desc;
		o.pass = EvalCheck(c, plans_root, ws_root, trace);
		if(o.pass)
			r.passed++;
		else
			r.failed++;
		r.checks.Add(o);
	}
	return r;
}

inline void WriteReportJson(const String& path, const RunReport& r) {
	StringBuffer sb;
	sb << "{\n  \"scenario\": \"" << EscapeJson(r.scenario) << "\",\n";
	sb << "  \"mode\": \"" << EscapeJson(r.mode) << "\",\n";
	sb << "  \"passed\": " << r.passed << ",\n  \"failed\": " << r.failed << ",\n";
	sb << "  \"prompts_ok\": " << r.prompts_ok << ",\n  \"generations\": " << r.generations << ",\n";
	sb << "  \"total_tokens\": " << r.total_tokens << ",\n  \"checks\": [\n";
	for(int i = 0; i < r.checks.GetCount(); i++) {
		sb << "    {\"desc\": \"" << EscapeJson(r.checks[i].desc)
		   << "\", \"pass\": " << (r.checks[i].pass ? "true" : "false") << "}";
		sb << (i + 1 < r.checks.GetCount() ? "," : "");
		sb << "\n";
	}
	sb << "  ]\n}\n";
	SaveFile(path, String(sb));
}

inline void WriteTraceJsonl(const String& path, const Vector<TraceLine>& trace,
                            const String& scenario, const String& mode) {
	StringBuffer sb;
	for(const TraceLine& t : trace) {
		sb << "{\"scenario\":\"" << EscapeJson(scenario) << "\",\"mode\":\"" << EscapeJson(mode)
		   << "\",\"tool\":\"" << EscapeJson(t.tool) << "\",\"args\":\"" << EscapeJson(t.args)
		   << "\",\"result_kind\":\"" << t.result_kind << "\",\"result_head\":\""
		   << EscapeJson(t.result_head) << "\"}\n";
	}
	SaveFile(path, String(sb));
}

}

END_UPP_NAMESPACE

#endif