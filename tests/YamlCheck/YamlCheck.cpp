// Headless repro driver for the ppc64-BE stack-smash seen when SweAgentTui saves
// an API key (AuthStore::SaveSettings -> new SweAgentConfig -> LoadYAML ->
// ParseYAML -> YamlParser::ParseMap -> ValueMap::Add/UnShare/Clone -> canary fail).
// Phases escalate from pure parse to the exact save path; each prints progress so
// an abort pinpoints the failing phase.
#include <SweAgent/SweAgent.h>
#include <cstdlib>
#include <cstdio>

using namespace Upp;

static int sFailures;

#define YCHECK(cond, msg) \
	do { if(cond) Cout() << "OK   " << msg << "\n"; \
	     else { Cout() << "FAIL " << msg << "\n"; sFailures++; } } while(0)

struct MiniCase : Moveable<MiniCase> {
	const char *name;
	String yaml;
	MiniCase(const char *n, const String &y) : name(n), yaml(y) {}
};

static void PhaseA(int n)
{
	Cout() << "== A: ParseYAML ladders x" << n << " ==\n";
	Vector<MiniCase> cases;
	cases.Add(MiniCase("empty",        ""           ));
	cases.Add(MiniCase("scalar-int",   "a: 1\n"     ));
	cases.Add(MiniCase("scalar-str",   "a: hello\n" ));
	cases.Add(MiniCase("quoted-str",   "a: \"hel lo\"\n"));
	cases.Add(MiniCase("esc-str",      "a: \"he\\tllo\"\n"));
	cases.Add(MiniCase("scalar-bool",  "a: true\n"  ));
	cases.Add(MiniCase("scalar-null",  "a: null\n"  ));
	cases.Add(MiniCase("scalar-float", "a: 3.0\n"   ));
	cases.Add(MiniCase("neg-float",    "a: -3.14\n" ));
	cases.Add(MiniCase("two-keys",     "a: 1\nb: 2\n"));
	cases.Add(MiniCase("nested-map",   "agent:\n  mode: confirm\n  step: 0\n"));
	cases.Add(MiniCase("long-str73",   "a: \"sk-or-v1-0123456789abcdef0123456789ABCDEF0123456789abcdef0123456789xy\"\n"));
	cases.Add(MiniCase("full-default", SweAgentConfig::GetDefaultMiniYaml()));
	for(int k = 0; k < cases.GetCount(); k++) {
		fprintf(stderr, "-- A case '%s' len=%d\n", cases[k].name, cases[k].yaml.GetLength());
		for(int i = 0; i < n; i++) {
			Value v = ParseYAML(cases[k].yaml, true);
			if(!cases[k].yaml.IsEmpty() && v.IsNull()) {
				YCHECK(false, "case " << cases[k].name << " parsed null at iter " << i);
				return;
			}
		}
		YCHECK(true, "case " << cases[k].name << " survived");
	}
}

static void PhaseB(int n)
{
	Cout() << "== B: construct SweAgentConfig x" << n << " ==\n";
	for(int i = 0; i < n; i++) {
		SweAgentConfig sc;             // ctor runs LoadYAML(default) internally
		if(sc.agent.mode != "confirm") {
			YCHECK(false, "phase B bad default at iter " << i);
			return;
		}
		if(i % 500 == 499)
			Cout() << "  B iter " << (i + 1) << " alive\n";
	}
	YCHECK(true, "phase B survived");
}

static void PhaseC(int n)
{
	Cout() << "== C: AuthStore::SaveSettings roundtrip x" << n << " ==\n";
	// Same shape the UI produces when a raw OpenRouter key is pasted: a
	// provider endpoint plus a 73-char api_key string.
	String kFakeKey = String("sk-or-v1-");
	while(kFakeKey.GetLength() < 73)
		kFakeKey += "0123456789abcdef0123456789ABCDEF";
	kFakeKey = kFakeKey.Left(73);
	for(int i = 0; i < n; i++) {
		AgentConfig config;
		config.api_key = kFakeKey;
		String error;
		if(!AuthStore::SaveSettings(config, error)) {
			YCHECK(false, "phase C save failed at iter " << i << ": " << error);
			return;
		}
		AgentConfig back;
		if(!AuthStore::LoadSettings(back, error)) {
			YCHECK(false, "phase C load failed at iter " << i << ": " << error);
			return;
		}
		if(back.api_key != kFakeKey) {
			YCHECK(false, "phase C key mismatch at iter " << i);
			return;
		}
		if(i % 200 == 199)
			Cout() << "  C iter " << (i + 1) << " alive\n";
	}
	YCHECK(true, "phase C survived");
}

static void PhaseD(int n)
{
	Cout() << "== D: ToYAML -> ParseYAML roundtrip x" << n << " ==\n";
	for(int i = 0; i < n; i++) {
		SweAgentConfig sc;
		sc.agent.api_key = String("sk-or-v1-") + AsString(i * 7919 % 1000000000);
		String yaml = sc.ToYAML();
		SweAgentConfig sc2;
		if(!sc2.LoadYAML(yaml)) {
			YCHECK(false, "phase D reparse failed at iter " << i);
			return;
		}
		if(sc2.agent.api_key != sc.agent.api_key) {
			YCHECK(false, "phase D mismatch at iter " << i);
			return;
		}
		if(i % 200 == 199)
			Cout() << "  D iter " << (i + 1) << " alive\n";
	}
	YCHECK(true, "phase D survived");
}

int main(int argc, char *argv[])
{
	int n = 2000;
	if(argc > 1)
		n = atoi(argv[1]);
	String only = argc > 2 ? String(argv[2]) : String();
	// Keep the harness away from the real ~/.sweagent
	SetEnv("SWEAGENT_SETTINGS", "/tmp/yamlcheck-settings.yaml");
	DeleteFile("/tmp/yamlcheck-settings.yaml");

	Cout() << "YamlCheck: n=" << n << "\n";
	int m = n < 200 ? n : 200;
	// stderr markers survive an abort even when the stdout buffer is lost
	if(only.IsEmpty() || only.Find('A') >= 0) { fprintf(stderr, ">> PHASE A\n"); PhaseA(n); }
	if(only.IsEmpty() || only.Find('B') >= 0) { fprintf(stderr, ">> PHASE B\n"); PhaseB(n); }
	if(only.IsEmpty() || only.Find('C') >= 0) { fprintf(stderr, ">> PHASE C\n"); PhaseC(m); }
	if(only.IsEmpty() || only.Find('D') >= 0) { fprintf(stderr, ">> PHASE D\n"); PhaseD(m); }

	Cout() << (sFailures ? "FAILED" : "ALL OK") << " (" << sFailures << ")\n";
	return sFailures ? 1 : 0;
}