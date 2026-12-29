#include <SweAgent/SweAgent.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

using namespace Upp;

// Coverage matrix for the EconFeed bridge foundation (Overlook mgr 6/13 F1):
//   PARSE   : mixed-validity JSONL, comments/blanks, unknown keys, missing/empty/all-bad files
//   FILTERS : recent/upcoming windows incl. exact boundaries, search (title+currency),
//             currency case-insensitivity, min_impact, limit clamp + overflow notice,
//             ordering, bad-action refusal, value-segment rendering
//   SCHEMA  : name/aliases/description/properties-present, ToLine round-trip w/ escaping,
//             UTC stamp correctness (incl. leap day + year boundary), ResolvePath precedence,
//             now_epoch determinism
// Every argument is passed as a String on purpose -- EconGi tolerates digit strings, which
// keeps this test independent of Value-int constructor availability in the fork.

static int g_pass = 0, g_fail = 0;

static void Check(bool cond, const char* name) {
	if(cond) { g_pass++; printf("PASS %s\n", name); }
	else     { g_fail++; printf("FAIL %s\n", name); }
}

static bool Has(const String& hay, const String& needle) {
	return hay.Find(needle) >= 0;
}

static String Itos2(int v) {
	char buf[16];
	snprintf(buf, sizeof(buf), "%d", v);
	return String(buf);
}

static const long long NOW = 1797508800LL;	// 2026-12-17T12:00:00Z (BoE stamp -- poetic)

struct Fixture {
	String dir, path;
	Fixture() {
		dir = "/tmp/econfeed-check-" + Itos2((int)time(NULL));
		DirectoryDelete(dir);
		RealizeDirectory(dir);
		path = AppendFileName(dir, "feed.jsonl");
		String txt;
		txt += "# comment line\n";
		txt += "\n";
		txt += "{\"ts\":1797494400,\"kind\":\"news\",\"title\":\"BoE Bailey remarks\",\"currency\":\"GBP\",\"impact\":0,\"source\":\"aria-live\"}\n";
		txt += "{\"ts\":1797505200,\"kind\":\"calendar\",\"title\":\"ECB rate decision\",\"currency\":\"EUR\",\"impact\":3,\"forecast\":\"4.25%\",\"previous\":\"4.00%\",\"actual\":\"4.00%\",\"extra_key\":\"ignored\",\"source\":\"ff-calmeta\"}\n";
		txt += "{\"ts\":1797505199,\"kind\":\"calendar\",\"title\":\"US CPI y/y\",\"currency\":\"USD\",\"impact\":3}\n";
		txt += "{\"ts\":1797512400,\"kind\":\"calendar\",\"title\":\"BoJ outlook report\",\"currency\":\"JPY\",\"impact\":2}\n";
		txt += "{\"ts\":1767225600,\"kind\":\"calendar\",\"title\":\"old EURUSD data point\",\"currency\":\"EUR\",\"impact\":1}\n";
		txt += "{\"ts\":1709164800,\"kind\":\"calendar\",\"title\":\"leap day marker\",\"currency\":\"EUR\",\"impact\":1}\n";
		txt += "{not json\n";
		txt += "{\"title\":\"no ts field\",\"currency\":\"USD\"}\n";
		txt += "{\"ts\":1797505200,\"title\":\"   \"}\n";
		txt += "\n";
		SaveFile(path, txt);
	}
	~Fixture() {
		FileDelete(path);
		DirectoryDelete(dir);
	}
};

static String RunTool(const ValueMap& args, const String& ws) {
	EconFeedTool tool;
	Value r = tool.Execute(args, ws);
	return AsString(r);
}

static ValueMap BaseArgs(const Fixture& f) {
	ValueMap a;
	a.Add("path", f.path);
	a.Add("now_epoch", Itos2((int)NOW));	// NOW fits int32 until 2038 -- fine for tests
	return a;
}

int main() {
	Fixture f;

	// ---------- PARSE group ----------
	{
		EconFeedLoadResult out;
		bool ok = EconFeedStore::Load(f.path, out);
		Check(ok, "P1 load-ok-on-mixed-fixture");
		Check(out.events.GetCount() == 6, "P2 six-valid-events");
		Check(out.bad_lines == 3, "P3 three-bad-lines-counted");
		Check(Has(out.first_error, "not a JSON object"), "P4 first-error-reports-bad-line");
	}
	{
		EconFeedLoadResult out;
		Check(!EconFeedStore::Load("/tmp/definitely-not-here-" + Itos2((int)time(NULL)) + ".jsonl", out),
		      "P6 missing-file-returns-false");
	}
	{
		String p = AppendFileName(f.dir, "empty.jsonl");
		SaveFile(p, "");
		EconFeedLoadResult out;
		bool ok = EconFeedStore::Load(p, out);
		Check(ok && out.events.GetCount() == 0 && out.bad_lines == 0, "P7 empty-file-clean");
		FileDelete(p);
	}
	{
		String p = AppendFileName(f.dir, "allbad.jsonl");
		SaveFile(p, "{oops\n{\"title\":\"x\"}\n");
		EconFeedLoadResult out;
		bool ok = EconFeedStore::Load(p, out);
		Check(ok && out.events.GetCount() == 0 && out.bad_lines == 2, "P8 all-bad-still-loads");
		FileDelete(p);
	}

	// ---------- FILTER group (now_epoch pinned) ----------
	{
		ValueMap a = BaseArgs(f);	// default action=recent, hours=24
		String out = RunTool(a, f.dir);
		Check(Has(out, "[2026-12-17 11:00]") && Has(out, "BoE Bailey"),
		      "F1 recent-24h-window-membership");
		// US CPI (now-3601s) IS inside the 24h window; only the two ancient rows must be out
		Check(Has(out, "US CPI") && !Has(out, "old EURUSD") && !Has(out, "leap day"),
		      "F1b recent-24h-membership-full");
		Check(Has(out, "scanned=6") && Has(out, "bad=3"), "F1c header-scanned-bad-counts");
	}
	{
		ValueMap a = BaseArgs(f);
		a.Add("hours", String("1"));
		String out = RunTool(a, f.dir);
		Check(Has(out, "[2026-12-17 11:00]"), "F2 boundary-inclusive-lower-edge");
		Check(!Has(out, "US CPI"), "F2b one-second-outside-excluded");
	}
	{
		ValueMap a = BaseArgs(f);
		a.Add("action", String("upcoming"));
		String out = RunTool(a, f.dir);
		Check(Has(out, "BoJ outlook") && !Has(out, "ECB rate") && !Has(out, "Bailey"),
		      "F3 upcoming-only");
	}
	{
		ValueMap a = BaseArgs(f);
		a.Add("action", String("search"));
		a.Add("query", String("bailey"));
		String out = RunTool(a, f.dir);
		Check(Has(out, "BoE Bailey") && !Has(out, "ECB rate"), "F4 search-title-substring");
	}
	{
		ValueMap a = BaseArgs(f);
		a.Add("action", String("search"));
		a.Add("query", String("jpy"));
		String out = RunTool(a, f.dir);
		Check(Has(out, "BoJ outlook"), "F4b search-matches-currency");
	}
	{
		ValueMap a = BaseArgs(f);
		a.Add("action", String("search"));
		String out = RunTool(a, f.dir);
		Check(Has(out, "(no events)"), "F5 search-empty-query-no-hits");
	}
	{
		ValueMap a = BaseArgs(f);
		a.Add("currency", String("eur"));
		String lower = RunTool(a, f.dir);
		a.Set("currency", String("EUR"));	// Add would append a duplicate key
		String upper = RunTool(a, f.dir);
		Check(lower == upper && Has(lower, "ECB rate") && !Has(lower, "Bailey"),
		      "F6 currency-filter-case-insensitive");
	}
	{
		ValueMap a = BaseArgs(f);
		a.Add("action", String("search"));
		a.Add("query", String("bailey"));
		a.Add("kind", String("calendar"));
		String out = RunTool(a, f.dir);
		Check(Has(out, "(no events)"), "F12 kind-calendar-excludes-news");
		a.Set("kind", String("news"));
		out = RunTool(a, f.dir);
		Check(Has(out, "BoE Bailey") && !Has(out, "ECB rate"), "F12b kind-news-only");
	}
	{
		ValueMap a = BaseArgs(f);
		a.Add("kind", String("tarot"));
		String out = RunTool(a, f.dir);
		Check(Has(out, "Error: kind must be"), "F13 bad-kind-refusal");
	}
	{
		ValueMap a = BaseArgs(f);
		a.Add("min_impact", String("2"));
		String out = RunTool(a, f.dir);
		Check(Has(out, "ECB rate") && !Has(out, "Bailey") && !Has(out, "old EURUSD"),
		      "F7 min-impact-exclusion");
	}
	{
		ValueMap a = BaseArgs(f);
		a.Add("limit", String("1"));
		String out = RunTool(a, f.dir);
		// three events sit in the 24h window (Bailey, US CPI, ECB) -> two beyond
		Check(Has(out, "BoE Bailey") && Has(out, "2 more matches beyond limit=1"),
		      "F8 limit-truncation-notice");
		a.Set("limit", String("0"));
		String clamped = RunTool(a, f.dir);
		Check(Has(clamped, "beyond limit=1"), "F8b limit-clamp-to-one");
	}
	{
		ValueMap a = BaseArgs(f);
		String out = RunTool(a, f.dir);
		Check(out.Find("Bailey") < out.Find("ECB rate"), "F9 ascending-ts-ordering");
	}
	{
		ValueMap a = BaseArgs(f);
		a.Add("action", String("history"));
		String out = RunTool(a, f.dir);
		Check(Has(out, "Error: action must be"), "F10 bad-action-refusal");
	}
	{
		ValueMap a = BaseArgs(f);
		String out = RunTool(a, f.dir);
		Check(Has(out, "| fcst=4.25% prev=4.00% act=4.00% | src=ff-calmeta"),
		      "F11 value-segments-rendered");
		String line_c;
		int i = out.Find("BoE Bailey");
		if(i >= 0) {
			int j = out.Find('\n', i);
			line_c = out.Mid(i, (j < 0 ? out.GetCount() : j) - i);
		}
		Check(!line_c.IsEmpty() && !Has(line_c, "| fcst="), "F11b no-value-event-omits-segment");
	}

	// ---------- SCHEMA / round-trip / stamps / path / determinism ----------
	{
		EconFeedTool t;
		String aliases;	// fork has no Vector::Compose -- join manually
		for(int i = 0; i < t.GetAliases().GetCount(); i++) {
			if(i > 0)
				aliases += ",";
			aliases += t.GetAliases()[i];
		}
		Check(t.GetName() == "econ_feed" && Has(aliases, "econ_calendar")
		      && !t.GetDescription().IsEmpty(), "S1 identity-and-description");
		ValueMap schema = t.GetParametersSchema();
		Value props = schema["properties"];
		bool all_keys = IsValueMap(props)
		    && !IsNull(props["action"]) && !IsNull(props["kind"]) && !IsNull(props["hours"])
		    && !IsNull(props["query"]) && !IsNull(props["currency"])
		    && !IsNull(props["min_impact"]) && !IsNull(props["limit"])
		    && !IsNull(props["path"]) && !IsNull(props["now_epoch"]);
		Check(AsString(schema["type"]) == "object" && all_keys, "S2 schema-shape");
	}
	{
		EconEvent e;
		e.ts = 1797505200; e.kind = "calendar";
		e.title = String("\"quoted\"\nnewline\ttab ") + (char)1;
		e.currency = "EUR"; e.impact = 3;
		e.forecast = "4.25%"; e.previous = "4.00%"; e.actual = "4.00%"; e.source = "ff-calmeta";
		String line = e.ToLine();
		Value v = ParseJSON(line);
		Check(IsValueMap(v), "S3 roundtrip-parses");
		ValueMap m(v);
		Value tv = m["ts"];
		bool ts_ok = (tv.Is<double>() || tv.Is<int>()) && (int)tv == e.ts;
		bool same = AsString(m["title"]) == e.title
		         && AsString(m["currency"]) == e.currency
		         && AsString(m["source"]) == e.source
		         && AsString(m["forecast"]) == e.forecast
		         && AsString(m["actual"]) == e.actual
		         && ts_ok;
		Check(same, "S3b roundtrip-fields-equal");
	}
	{
		ValueMap a = BaseArgs(f);
		a.Add("action", String("search"));
		a.Add("query", String("leap day"));
		String out = RunTool(a, f.dir);
		Check(Has(out, "[2024-02-29 00:00]"), "S4 stamp-leap-day");
		a.Set("query", String("old EURUSD"));	// Add would append a duplicate key
		out = RunTool(a, f.dir);
		Check(Has(out, "[2026-01-01 00:00]"), "S5 stamp-year-boundary");
	}
	{
		unsetenv("ECON_FEED_PATH");
		Check(EconFeedStore::ResolvePath(f.dir, "") == AppendFileName(f.dir, "econ-feed.jsonl"),
		      "S6a resolve-workspace-default");
		setenv("ECON_FEED_PATH", "/tmp/env-feed.jsonl", 1);
		Check(EconFeedStore::ResolvePath(f.dir, "") == "/tmp/env-feed.jsonl",
		      "S6b resolve-env-overrides");
		Check(EconFeedStore::ResolvePath(f.dir, "/tmp/explicit.jsonl") == "/tmp/explicit.jsonl",
		      "S6c resolve-explicit-wins");
		unsetenv("ECON_FEED_PATH");
	}
	{
		ValueMap a = BaseArgs(f);
		RunTool(a, f.dir);
		Check(RunTool(a, f.dir) == RunTool(a, f.dir), "S7 now-determinism");
	}

	printf("\n%d/%d checks passed\n", g_pass, g_pass + g_fail);
	return g_fail == 0 ? 0 : 1;
}