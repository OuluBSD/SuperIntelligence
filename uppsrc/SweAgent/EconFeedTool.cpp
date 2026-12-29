#include <SweAgent/SweAgent.h>
#include <algorithm>
#include <stdio.h>
#include <time.h>
#include <ctype.h>

using namespace Upp;

// ---------- helpers (fork-safe: no AsInt/Snprintf/TrimWs/GetSysEnv/MakeLower in
// the BazaarCore-staged Core -- everything below is self-contained on purpose) ----------

static String Itos(int v) {
	char buf[16];
	snprintf(buf, sizeof(buf), "%d", v);
	return String(buf);
}

static String EconStrip(const String& s) {
	int a = 0, b = s.GetCount();
	while(a < b && isspace((unsigned char)s[a]))
		a++;
	while(b > a && isspace((unsigned char)s[b - 1]))
		b--;
	return s.Mid(a, b - a);
}

static String EconLower(const String& s) {
	String out;
	for(int i = 0; i < s.GetCount(); i++) {
		unsigned char c = (unsigned char)s[i];
		out.Cat((c >= 'A' && c <= 'Z') ? (char)(c + 32) : (char)c);
	}
	return out;
}

static String EconGs(const ValueMap& m, const char* key) {
	Value v = m[key];
	if(v.IsVoid() || IsNull(v))
		return String();
	return AsString(v);
}

// Accepts numeric JSON flavors AND all-digit strings (tolerant producers);
// anything else yields the default. Mirrors AgentSessionRuntime's endpoint-idom.
static int EconGi(const ValueMap& m, const char* key, int dflt) {
	Value v = m[key];
	if(v.Is<double>() || v.Is<int>())
		return (int)v;
	if(v.Is<String>()) {
		String s = EconStrip(AsString(v));
		if(s.IsEmpty())
			return dflt;
		int sign = 1, i = 0;
		if(s[0] == '-') { sign = -1; i = 1; }
		else if(s[0] == '+') { i = 1; }
		if(i >= s.GetCount())
			return dflt;
		long long acc = 0;
		for(; i < s.GetCount(); i++) {
			char c = s[i];
			if(c < '0' || c > '9')
				return dflt;
			acc = acc * 10 + (c - '0');
			if(acc > 4000000000LL)
				return dflt;
		}
		return (int)(sign * acc);
	}
	return dflt;
}

static String EconEscape(const String& s) {
	String out;
	static const char hex[] = "0123456789abcdef";
	for(int i = 0; i < s.GetCount(); i++) {
		unsigned char c = (unsigned char)s[i];
		switch(c) {
			case '"':  out += "\\\""; break;
			case '\\': out += "\\\\"; break;
			case '\n': out += "\\n";  break;
			case '\r': out += "\\r";  break;
			case '\t': out += "\\t";  break;
			default:
				if(c < 0x20) {
					out += "\\u00";
					out += hex[c >> 4];
					out += hex[c & 15];
				}
				else
					out += (char)c;
		}
	}
	return out;
}

// Canonical civil-from-days (Hinnant), epoch-shifted; avoids platform date libs.
struct EconCivil { int y, m, d, hh, mm; };

static EconCivil EconCivilFromEpoch(long long t) {
	long long days = t / 86400, secs = t % 86400;
	if(secs < 0) { secs += 86400; days--; }
	EconCivil r;
	r.hh = (int)(secs / 3600);
	r.mm = (int)((secs % 3600) / 60);
	long long z = days + 719468;
	long long era = (z >= 0 ? z : z - 146096) / 146097;
	unsigned doe = (unsigned)(z - era * 146097);
	unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	long long y = (long long)yoe + era * 400;
	unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	unsigned mp = (5 * doy + 2) / 153;
	unsigned dd = doy - (153 * mp + 2) / 5 + 1;
	int mnum = (int)mp + (mp < 10 ? 3 : -9);	// March-based cycle -> Jan-based
	if(mnum <= 2)
		y++;
	r.y = (int)y; r.m = mnum; r.d = (int)dd;
	return r;
}

static String EconStamp(long long ts) {
	EconCivil c = EconCivilFromEpoch(ts);
	char buf[32];
	snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d", c.y, c.m, c.d, c.hh, c.mm);
	return String(buf);
}

// ---------- EconEvent ----------

bool EconEvent::IsValid(String& error) const {
	error.Clear();
	if(ts <= 0) {
		error = "missing or non-positive ts";
		return false;
	}
	if(EconStrip(title).IsEmpty()) {
		error = "blank title";
		return false;
	}
	return true;
}

String EconEvent::ToLine() const {
	String s = "{";
	s += "\"ts\":" + Itos(ts);
	s += ",\"kind\":\"" + EconEscape(kind) + "\"";
	s += ",\"title\":\"" + EconEscape(title) + "\"";
	s += ",\"currency\":\"" + EconEscape(currency) + "\"";
	s += ",\"impact\":" + Itos(impact);
	s += ",\"forecast\":\"" + EconEscape(forecast) + "\"";
	s += ",\"previous\":\"" + EconEscape(previous) + "\"";
	s += ",\"actual\":\"" + EconEscape(actual) + "\"";
	s += ",\"source\":\"" + EconEscape(source) + "\"}";
	return s;
}

// ---------- EconFeedStore ----------

String EconFeedStore::ResolvePath(const String& workspace_dir, const String& explicit_path) {
	if(!explicit_path.IsEmpty())
		return explicit_path;
	String env = GetEnv("ECON_FEED_PATH");
	if(!env.IsEmpty())
		return env;
	String base = workspace_dir.IsEmpty() ? String(".") : workspace_dir;
	return AppendFileName(base, "econ-feed.jsonl");
}

bool EconFeedStore::Load(const String& path, EconFeedLoadResult& out) {
	out.events.Clear();
	out.bad_lines = 0;
	out.first_error.Clear();
	if(!FileExists(path)) {
		out.first_error = "cannot open feed file: " + path;
		return false;
	}
	String text = LoadFile(path);
	int pos = 0, lineno = 0;
	for(;;) {
		int nl = text.Find('\n', pos);
		String line = nl < 0 ? text.Mid(pos) : text.Mid(pos, nl - pos);
		lineno++;
		line = EconStrip(line);
		if(!line.IsEmpty() && line[0] != '#') {
			Value v = ParseJSON(line);
			if(!IsValueMap(v)) {
				out.bad_lines++;
				if(out.first_error.IsEmpty())
					out.first_error = "line " + Itos(lineno) + ": not a JSON object";
			}
			else {
				ValueMap m(v);
				EconEvent e;
				e.ts	= EconGi(m, "ts", 0);
				e.kind	= EconGs(m, "kind");
				e.title	= EconGs(m, "title");
				e.currency = EconGs(m, "currency");
				e.impact	= EconGi(m, "impact", 0);
				e.forecast	= EconGs(m, "forecast");
				e.previous	= EconGs(m, "previous");
				e.actual	= EconGs(m, "actual");
				e.source	= EconGs(m, "source");
				if(e.kind.IsEmpty())
					e.kind = "calendar";
				String error;
				if(!e.IsValid(error)) {
					out.bad_lines++;
					if(out.first_error.IsEmpty())
						out.first_error = "line " + Itos(lineno) + ": " + error;
				}
				else
					out.events.Add(e);
			}
		}
		if(nl < 0)
			break;
		pos = nl + 1;
	}
	std::stable_sort(out.events.Begin(), out.events.End(),
			[](const EconEvent& a, const EconEvent& b) { return a.ts < b.ts; });
	return true;
}

// ---------- EconFeedTool ----------

Vector<String> EconFeedTool::GetAliases() const {
	Vector<String> a;
	a.Add("econ_calendar");
	a.Add("economic_calendar");
	return a;
}

String EconFeedTool::GetDescription() const {
	return "Query the local economic-calendar / market-news feed (JSONL bridge fed by "
	       "the Overlook Aria-scraped calendar pipeline). Actions: 'recent' = events in "
	       "[now-hours, now]; 'upcoming' = [now, now+hours]; 'search' = whole-feed "
	       "substring match on title/currency via 'query'. Filters: kind "
	       "('calendar' or 'news'), currency (case-insensitive exact code), "
	       "min_impact (0 none..3 high), limit (default 20, clamp 1-200). Read-only.";
}

static ValueMap EconParam(const char* type, const char* description) {
	ValueMap p;
	p.Add("type", type);
	p.Add("description", description);
	return p;
}

ValueMap EconFeedTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("action", EconParam("string", "'recent' (default), 'upcoming' or 'search'"));
	properties.Add("kind", EconParam("string", "restrict to 'calendar' or 'news' ('' = both)"));
	properties.Add("hours", EconParam("number", "window size in hours for recent/upcoming (default 24)"));
	properties.Add("query", EconParam("string", "search substring matched case-insensitively against title and currency (action=search)"));
	properties.Add("currency", EconParam("string", "exact currency filter, case-insensitive ('' = all)"));
	properties.Add("min_impact", EconParam("number", "minimum impact level 0-3 (default 0)"));
	properties.Add("limit", EconParam("number", "max entries returned (default 20, clamp 1-200)"));
	properties.Add("path", EconParam("string", "explicit feed file path (overrides $ECON_FEED_PATH and workspace default)"));
	properties.Add("now_epoch", EconParam("number", "test hook: override 'now' epoch seconds for deterministic windows"));
	ValueMap schema;
	schema.Add("type", "object");
	schema.Add("properties", properties);
	ValueArray required;	// every parameter optional
	schema.Add("required", required);
	return schema;
}

Value EconFeedTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String action = EconGs(args, "action");
	if(action.IsEmpty())
		action = "recent";
	action = EconLower(action);
	bool is_recent = action == "recent", is_upcoming = action == "upcoming",
	     is_search = action == "search";
	if(!is_recent && !is_upcoming && !is_search)
		return "Error: action must be 'recent', 'upcoming' or 'search' (got '" + action + "')";

	String kind_filter = EconLower(EconStrip(EconGs(args, "kind")));
	if(!kind_filter.IsEmpty() && kind_filter != "calendar" && kind_filter != "news")
		return "Error: kind must be 'calendar' or 'news' (got '" + kind_filter + "')";

	int hours = EconGi(args, "hours", 24);
	if(hours < 0)
		hours = 0;
	int min_impact = EconGi(args, "min_impact", 0);
	int limit = EconGi(args, "limit", 20);
	if(limit < 1)
		limit = 1;
	if(limit > 200)
		limit = 200;
	String currency = EconGs(args, "currency");
	currency = EconLower(currency);
	String query = EconGs(args, "query");

	String path = EconFeedStore::ResolvePath(workspace_dir, EconGs(args, "path"));
	EconFeedLoadResult load;
	if(!EconFeedStore::Load(path, load))
		return "Error: " + load.first_error;

	long long now = EconGi(args, "now_epoch", 0);
	if(now <= 0)
		now = (long long)time(NULL);
	long long lo = now - (long long)hours * 3600;
	long long hi = now;
	if(is_upcoming) { lo = now; hi = now + (long long)hours * 3600; }
	if(is_search)  { lo = -4000000000000000000LL; hi = 4000000000000000000LL; }	// whole feed

	String out;
	out += "econ_feed action=" + action +
	       " window=[" + (is_search ? "*" : EconStamp(lo)) + " .. " +
	       (is_search ? "*" : EconStamp(hi)) + "]" +
	       " path=" + path +
	       " scanned=" + Itos(load.events.GetCount()) +
	       " bad=" + Itos(load.bad_lines) + "\n";
	String q = is_search ? EconLower(query) : String();
	int matched = 0, beyond = 0;
	for(int i = 0; i < load.events.GetCount(); i++) {
		const EconEvent& e = load.events[i];
		if(!is_search && (e.ts < lo || e.ts > hi))
			continue;
		if(!kind_filter.IsEmpty() && EconLower(e.kind) != kind_filter)
			continue;
		if(!currency.IsEmpty()) {
			String lc = EconLower(e.currency);
			if(lc != currency)
				continue;
		}
		if(e.impact < min_impact)
			continue;
		if(is_search) {
			String lt = EconLower(e.title);
			if(q.IsEmpty() || (lt.Find(q) < 0 && EconLower(e.currency).Find(q) < 0))
				continue;
		}
		if(matched >= limit) {
			beyond++;
			continue;
		}
		matched++;
		String cur = EconLower(e.currency.IsEmpty() ? "---" : e.currency);
		out += "[" + EconStamp(e.ts) + "] " + e.kind + " " + cur + " imp" +
		       Itos(e.impact) + " " + e.title;
		if(!e.forecast.IsEmpty() || !e.previous.IsEmpty() || !e.actual.IsEmpty())
			out += " | fcst=" + e.forecast + " prev=" + e.previous + " act=" + e.actual;
		if(!e.source.IsEmpty())
			out += " | src=" + e.source;
		out += "\n";
	}
	if(matched == 0)
		out += "(no events)\n";
	if(beyond > 0)
		out += "(" + Itos(beyond) + " more matches beyond limit=" + Itos(limit) + ")\n";
	return out;
}