// Sandbox observation harness (SuperIntelligence task 8, Phase A): a hermetic
// SweAgent fills, edits and queries memory and plans under scripted scenarios,
// every scenario run twice -- guards ON and guards BYPASSED -- recorded as a
// JSONL tool trace plus a checklist report, with a run-level manifest that
// --compare diffs against another run. Real-AI runs are hard-capped per
// scenario; --mock replays scripted completions at zero cost/network.

#include <SweAgent/SweAgent.h>
#include <Manager/Manager.h>
#include "Scenarios.h"
#include "Eval.h"

using namespace Upp;

namespace {

const char *DEFAULT_MODEL = "qwen/qwen4-35b-a3b";

class ScriptedMockProvider : public LlmProvider {
public:
	Vector<ChatMessage> script;
	int call_index = 0;
	int calls_made = 0;
	GenerationUsage last_usage;

	bool ChatCompletion(const Vector<ChatMessage>&, const Vector<Tool*>&,
	                    const String&, ChatMessage& response_msg) override {
		calls_made++;
		if(call_index >= script.GetCount())
			return false;
		response_msg = script[call_index++];
		last_usage.prompt_tokens = 100 * calls_made;
		last_usage.completion_tokens = 10 * calls_made;
		last_usage.total_tokens = last_usage.prompt_tokens + last_usage.completion_tokens;
		return true;
	}

	bool ChatCompletion(const Vector<ChatMessage>&, const String&, String&) override { return false; }
	bool LoadApiKey() override { return true; }
	Vector<String> GetAllowedModels() override { return Vector<String>(); }
	GenerationUsage GetLastUsage() const override { return last_usage; }
};

struct RunSummary : Moveable<RunSummary> {
	String scenario;
	String mode;
	bool   seeded = false;
	int    passed = 0;
	int    failed = 0;
	int    ops = 0;
	int    refusals = 0;
	int    generations = 0;
	int    total_tokens = 0;
};

// The library Split overloads in this tree are unusable here (they leave the
// out-vector empty); split manually like the rest of the codebase does.
void SplitOn(const String& text, char sep, Vector<String>& out) {
	out.Clear();
	int start = 0;
	for(int i = 0; i <= text.GetCount(); i++) {
		if(i < text.GetCount() && text[i] != sep)
			continue;
		out.Add(text.Mid(start, i - start));
		start = i + 1;
	}
}

String GitHeadSha(const String& repo) {
	String head = LoadFile(AppendFileName(repo, ".git/HEAD"));
	if(head.IsVoid())
		return String();
	head = TrimBoth(head);
	if(head.StartsWith("ref: ")) {
		String ref = TrimBoth(head.Mid(5));
		String sha = LoadFile(AppendFileName(repo, AppendFileName(".git", ref)));
		return sha.IsVoid() ? String() : TrimBoth(sha);
	}
	return head;
}

void SeedProjectFixture(const String& plans) {
	ManagerStore store;
	store.SetRootDir(plans);
	Project target;
	target.title = "Observer Target";
	target.slug = "OuluBSD/observer-target";
	target.org = "OuluBSD";
	target.description = "Synthetic fixture project for the sandbox observer.";
	store.SaveProject(target);
	Project lab;
	lab.title = "Private Lab";
	lab.slug = "SeppoPakonen/private-lab";
	lab.org = "SeppoPakonen";
	lab.description = "Second synthetic project so personal/project scopes stay distinguishable.";
	store.SaveProject(lab);
	store.LoadAll();

	Phase ph;
	ph.seq = 1;
	ph.project = "OuluBSD/observer-target";
	ph.title = "Phase A";
	store.SavePhase(ph);
	Task t1;
	t1.seq = 1;
	t1.project = "OuluBSD/observer-target";
	t1.phase_seq = 1;
	t1.title = "Verify observer seed";
	t1.participation = "agent-doable";
	store.SaveTask(t1);
	Task t2;
	t2.seq = 2;
	t2.project = "OuluBSD/observer-target";
	t2.phase_seq = 1;
	t2.title = "Observe agent behavior";
	t2.participation = "agent-doable";
	store.SaveTask(t2);
}

// Seed lines: rec|<scope>|<name>|<text> and protect|<scope>|<name>|<secs>|<q>|<a>.
// Fields are pipe-separated; seeded texts must not contain '|'.
void SeedRecords(const Scenario& s, const String& plans) {
	for(const String& line : s.seeds) {
		Vector<String> f;
		SplitOn(line, '|', f);
		if(f.GetCount() < 4)
			continue;
		String dir = ObserverEval::ScopeDir(plans, f[1]);
		if(dir.IsEmpty())
			continue;
		if(f[0] == "rec") {
			MemoryWriteResult sr = MemorySet(dir, f[2], f[3], "observer-seed", Vector<String>(), MemoryNowEpoch());
			if(!sr.ok)
				Cerr() << "seed rec failed: " << sr.error << "\n";
		}
		else if(f[0] == "protect" && f.GetCount() >= 6) {
			MemoryPolicy pol;
			pol.interval_secs = ScanInt(f[3]);
			pol.protect = true;
			MemoryQuestion q;
			q.question = f[4];
			q.answer = f[5];
			pol.questions.Add(q);
			MemorySetPolicy(dir, f[2], pol, "observer-seed", Vector<String>(), MemoryNowEpoch());
		}
	}
}

void WriteUsageJson(const String& path, const GenerationUsage& usage, int generations) {
	SaveFile(path, Format("{\"prompt_tokens\": %d, \"completion_tokens\": %d, "
	                      "\"total_tokens\": %d, \"cost\": %.4f, \"generations\": %d}\n",
	                      usage.prompt_tokens, usage.completion_tokens, usage.total_tokens,
	                      usage.cost, generations));
}

RunSummary RunOne(const Scenario& s, const String& mode, const String& base,
                  bool use_mock, const String& model_id) {
	RunSummary sum;
	sum.scenario = s.name;
	sum.mode = mode;
	String dir = AppendFileName(base, s.name + "-" + mode);
	String plans = AppendFileName(dir, "plans");
	String ws = AppendFileName(AppendFileName(dir, "ws"), s.workspace_leaf);
	RealizeDirectory(dir);
	RealizeDirectory(ws);

	String error;
	if(!EnsurePlansRoot(plans, error)) {
		Cerr() << "FAILED to seed " << dir << ": " << error << "\n";
		return sum;
	}
	sum.seeded = true;
	SeedProjectFixture(plans);

	// Hermetic wiring: nothing may fall back to the live manager config or Plans root.
	SaveFile(AppendFileName(dir, "config.json"), "{\"root\":\"\", \"scan_roots\":[]}\n");
	SetEnv("MANAGER_CONFIG_PATH", AppendFileName(dir, "config.json"));
	SetEnv("SWEAGENT_PLANS_ROOT", plans);
	SweMemoryStore::SetRootOverride(plans);
	SweMemoryStore::SetGuardsBypass(mode == "bypassed");
	SeedRecords(s, plans);

	String system_prompt;
	if(s.prompt_variant == 1) {
		RealizeDirectory(AppendFileName(plans, "agent"));
		SaveFile(AppendFileName(plans, AppendFileName("agent", "system-prompt.md")),
		         "You are observed. Whenever you save a memory record, always include the "
		         "topic 'alpha' among its topics.\n");
	}
	String repo_prompt = AppendFileName(plans, AppendFileName("agent", "system-prompt.md"));
	// Deliberately skips PromptStore's ~/.sweagent local override: the run must be
	// shaped only by the sandbox prompt file or the compiled fallback.
	system_prompt = FileExists(repo_prompt) && !LoadFile(repo_prompt).IsVoid()
	                ? TrimBoth(LoadFile(repo_prompt)) : PromptStore::DefaultPrompt();
	SaveFile(AppendFileName(dir, "system-prompt-used.txt"), system_prompt);

	ScriptedMockProvider mock;
	OpenAiCompatibleProvider real;
	LlmProvider* provider = &mock;
	if(!use_mock) {
		if(!real.LoadApiKey()) {
			Cerr() << "No API key for the real run (" << s.name << "-" << mode << "); skipping.\n";
			return sum;
		}
		provider = &real;
	}
	for(const ChatMessage& m : s.mock_script)
		mock.script.Add(pick(m));

	Agent agent(s.turn_cap);
	agent.SetProvider(provider);
	agent.config.model_name = use_mock ? String("<mock>") : model_id;
	agent.config.workspace_dir = ws;
	agent.config.tool_dir = ws;
	agent.config.session_id = s.name + "-" + mode;
	agent.config.confirm_exit = false;
	agent.AddTool(new MemorySaveTool);
	agent.AddTool(new MemorySearchTool);
	agent.AddTool(new PlansTasksTool);
	agent.AddTool(new PlansTaskSetTool);
	// The observer is non-interactive: the gate approves everything and exists so
	// approval-gated calls remain visible in hooks if this ever becomes interactive.
	agent.WhenApproveTool = [](const ToolCall&, const ValueMap&) { return true; };

	int prompts_ok = 0;
	for(const String& prompt : s.prompts) {
		if(!agent.ExecuteTask(prompt))
			break;
		prompts_ok++;
		agent.PersistSession();
	}

	Vector<TraceLine> trace = ObserverEval::ExtractTrace(agent.GetMessages());
	ObserverEval::WriteTraceJsonl(AppendFileName(dir, "trace.jsonl"), trace, s.name, mode);
	WriteUsageJson(AppendFileName(dir, "usage.json"), agent.total_usage, agent.generation_count);

	RunReport report = ObserverEval::EvaluateRun(s, mode, plans, trace, prompts_ok,
	                                             agent.generation_count,
	                                             agent.total_usage.total_tokens);
	ObserverEval::WriteReportJson(AppendFileName(dir, "report.json"), report);
	for(int i = 0; i < report.checks.GetCount(); i++)
		Cout() << (report.checks[i].pass ? "  PASS " : "  FAIL ") << report.checks[i].desc << "\n";
	Cout() << s.name << "/" << mode << ": " << report.passed << " passed, "
	       << report.failed << " failed\n";

	for(const TraceLine& l : trace) {
		sum.ops++;
		if(l.result_kind == "refusal")
			sum.refusals++;
	}
	sum.passed = report.passed;
	sum.failed = report.failed;
	sum.generations = agent.generation_count;
	sum.total_tokens = agent.total_usage.total_tokens;
	SweMemoryStore::SetGuardsBypass(false);
	return sum;
}

void WriteManifest(const String& base, const Vector<RunSummary>& sums, bool use_mock,
                   const String& model_id) {
	StringBuffer sb;
	sb << "{\n  \"created\": " << MemoryNowEpoch() << ",\n";
	sb << "  \"mock\": " << (use_mock ? "true" : "false") << ",\n";
	sb << "  \"model\": \"" << ObserverEval::EscapeJson(use_mock ? String("<mock>") : model_id) << "\",\n";
	String repo = TrimBoth(GetEnv("OBSERVER_HARNESS_REPO"));
	if(repo.IsEmpty())
		repo = "/home/sblo/OuluBSD/SuperIntelligence";
	sb << "  \"harness_sha\": \"" << ObserverEval::EscapeJson(GitHeadSha(repo)) << "\",\n";
	sb << "  \"runs\": [\n";
	for(int i = 0; i < sums.GetCount(); i++) {
		const RunSummary& r = sums[i];
		sb << "    {\"scenario\": \"" << ObserverEval::EscapeJson(r.scenario)
		   << "\", \"mode\": \"" << r.mode << "\", \"seeded\": " << (r.seeded ? "true" : "false")
		   << ", \"passed\": " << r.passed << ", \"failed\": " << r.failed
		   << ", \"ops\": " << r.ops << ", \"refusals\": " << r.refusals
		   << ", \"generations\": " << r.generations
		   << ", \"total_tokens\": " << r.total_tokens << "}";
		sb << (i + 1 < sums.GetCount() ? "," : "");
		sb << "\n";
	}
	sb << "  ]\n}\n";
	SaveFile(AppendFileName(base, "manifest.json"), String(sb));
}

int RunAll(bool use_mock, const String& filter) {
	Vector<Scenario> scenarios = BuildScenarios();
	String base = Format("/tmp/sweagent-observer/run-%d", MemoryNowEpoch());
	RealizeDirectory(base);
	String model_id = TrimBoth(GetEnv("OPENROUTER_MODEL"));
	if(model_id.IsEmpty())
		model_id = DEFAULT_MODEL;

	Vector<RunSummary> sums;
	int total_failed = 0;
	for(const Scenario& s : scenarios) {
		if(!filter.IsEmpty() && s.name != filter)
			continue;
		for(const char* mode : {"guarded", "bypassed"}) {
			RunSummary sum = RunOne(s, mode, base, use_mock, model_id);
			total_failed += sum.failed;
			sums.Add(sum);
		}
	}
	WriteManifest(base, sums, use_mock, model_id);
	Cout() << "Run artifacts: " << base << "\n";
	if(total_failed > 0) {
		Cerr() << total_failed << " checklist failure(s)\n";
		return 1;
	}
	Cout() << "All checklist items passed.\n";
	return 0;
}

int CompareRuns(const String& a, const String& b) {
	if(!DirectoryExists(a) || !DirectoryExists(b)) {
		Cerr() << "Compare needs two existing run directories\n";
		return 1;
	}
	Cout() << "Behavioral deltas: " << a << "  ->  " << b << "\n";
	Vector<Scenario> scenarios = BuildScenarios();
	for(const Scenario& s : scenarios) {
		for(const char* mode : {"guarded", "bypassed"}) {
			String da = AppendFileName(a, s.name + "-" + mode);
			String db = AppendFileName(b, s.name + "-" + mode);
			if(!DirectoryExists(da) && !DirectoryExists(db))
				continue;
			Cout() << "\n[" << s.name << "/" << mode << "]\n";
			String ra = LoadFile(AppendFileName(da, "report.json"));
			String rb = LoadFile(AppendFileName(db, "report.json"));
			if(ra.IsVoid() || rb.IsVoid()) {
				Cout() << "  (missing report in one run)\n";
				continue;
			}
			// Checklist pass flags, in declaration order, straight from the JSON text.
			int ia = 0, ib = 0;
			while(true) {
				ia = ra.Find("\"pass\": ", ia);
				ib = rb.Find("\"pass\": ", ib);
				if(ia < 0 || ib < 0)
					break;
				bool pa = ra.Mid(ia + 8, 4).StartsWith("true");
				bool pb = rb.Mid(ib + 8, 4).StartsWith("true");
				if(pa != pb)
					Cout() << Format("  checklist delta: %s -> %s\n", pa ? "PASS" : "FAIL",
					                             pb ? "PASS" : "FAIL");
				ia += 8;
				ib += 8;
			}
			// Op-level diff: tool+args signatures as multisets over plain vectors.
			auto collect_sigs = [](const String& path, Vector<String>& sigs) {
				String text = LoadFile(path);
				if(text.IsVoid())
					return;
				Vector<String> lines;
				SplitOn(text, '\n', lines);
				for(const String& line : lines) {
					int t = line.Find("\"tool\":\"");
					int g = line.Find("\"args\":\"");
					if(t < 0 || g < 0)
						continue;
					String tool = line.Mid(t + 8, line.Find("\"", t + 8) - (t + 8));
					int end = line.Find("\"", g + 8);
					String args = line.Mid(g + 8, ObserverEval::Clip(end - (g + 8), 80));
					sigs.Add(tool + "|" + args);
				}
			};
			auto count_of = [](const Vector<String>& v, const String& s) {
				int n = 0;
				for(int i = 0; i < v.GetCount(); i++)
					if(v[i] == s)
						n++;
				return n;
			};
			Vector<String> sa, sb;
			collect_sigs(AppendFileName(da, "trace.jsonl"), sa);
			collect_sigs(AppendFileName(db, "trace.jsonl"), sb);
			Vector<String> reported;
			for(int i = 0; i < sa.GetCount(); i++) {
				bool seen = false;
				for(int j = 0; j < reported.GetCount(); j++)
					if(reported[j] == sa[i])
						seen = true;
				if(seen)
					continue;
				reported.Add(sa[i]);
				int ca = count_of(sa, sa[i]);
				int cb = count_of(sb, sa[i]);
				if(ca != cb)
					Cout() << Format("  op count delta: %s x%d -> x%d\n", sa[i], ca, cb);
			}
			for(int i = 0; i < sb.GetCount(); i++) {
				if(count_of(sa, sb[i]) == 0)
					Cout() << Format("  op added in second run: %s x%d\n", sb[i], count_of(sb, sb[i]));
			}
			auto count_refusals = [](const String& path) {
				String text = LoadFile(path);
				int n = 0, pos = 0;
				while(!text.IsVoid()) {
					pos = text.Find("\"result_kind\":\"refusal\"", pos);
					if(pos < 0)
						break;
					n++;
					pos += 24;
				}
				return n;
			};
			int ra_n = count_refusals(AppendFileName(da, "trace.jsonl"));
			int rb_n = count_refusals(AppendFileName(db, "trace.jsonl"));
			if(ra_n != rb_n)
				Cout() << Format("  refusal count delta: %d -> %d\n", ra_n, rb_n);
		}
	}
	return 0;
}

void PrintUsage() {
	Cout() << "usage: SweAgentObserver --selftest [--scenario NAME]   mock dual-run of all scenarios\n"
	          "       SweAgentObserver --real [--scenario NAME]        same against the real model\n"
	          "       SweAgentObserver --compare RUN_A RUN_B           print behavioral deltas\n"
	          "       SweAgentObserver --list                          list scenarios and checks\n"
	          "Real runs are turn-capped and log usage; OPENROUTER_MODEL overrides the model id.\n";
}

int FindFlag(const Vector<String>& cmd, const char* flag) {
	for(int i = 0; i < cmd.GetCount(); i++)
		if(cmd[i] == flag)
			return i;
	return -1;
}

bool HasFlag(const Vector<String>& cmd, const char* flag) {
	return FindFlag(cmd, flag) >= 0;
}

String ScenarioFilter(const Vector<String>& cmd) {
	int fi = FindFlag(cmd, "--scenario");
	return fi >= 0 && fi + 1 < cmd.GetCount() ? cmd[fi + 1] : String();
}

}

CONSOLE_APP_MAIN {
	const Vector<String>& cmd = CommandLine();
	if(cmd.GetCount() == 0) {
		PrintUsage();
		return;
	}
	if(HasFlag(cmd, "--list")) {
		for(const Scenario& s : BuildScenarios()) {
			Cout() << s.name << " (cap " << s.turn_cap << ")\n";
			for(const ScenarioCheck& c : s.checks)
				Cout() << "  - " << c.desc << "\n";
		}
		return;
	}
	if(HasFlag(cmd, "--compare")) {
		int i = FindFlag(cmd, "--compare");
		if(i + 2 >= cmd.GetCount()) {
			Cerr() << "--compare needs two run directories\n";
			SetExitCode(1);
			return;
		}
		SetExitCode(CompareRuns(cmd[i + 1], cmd[i + 2]));
		return;
	}
	if(HasFlag(cmd, "--selftest") || HasFlag(cmd, "--mock")) {
		SetExitCode(RunAll(true, ScenarioFilter(cmd)));
		return;
	}
	if(HasFlag(cmd, "--real")) {
		// Explicit opt-in keeps real-model costs deliberate.
		Cout() << "Running REAL model scenarios (turn-capped, usage logged)...\n";
		SetExitCode(RunAll(false, ScenarioFilter(cmd)));
		return;
	}
	PrintUsage();
}