/*! \file DigestBuilder.cpp
    Port of squawk_digest.py (semantic ground truth, quirks included):

      * corpus walk: channel dirs sorted, then *.info.json sorted inside
        each; NA-* files, _type=="playlist" entries and id-less entries
        are skipped; malformed JSON files are skipped silently;
      * watermark delta: video ids present in the state file are skipped
        unless --full; under --full the state is neither read nor written;
      * optional --days cutoff on upload_date (YYYYMMDD, UTC midnight);
      * md entry '- [YYYY-MM-DD] title <url>' plus a '  > preview' line
        when a transcript twin exists (.en-orig.txt preferred, else
        .en.txt): outer-strip, newlines->spaces, truncate to N CODEPOINTS
        cutting back to the last space, then '...';
      * all three output files use CRLF: every Python-produced file is
        CRLF because Windows text-mode writes translated the newlines,
        and byte parity depends on matching that;
      * the JSON twin keeps the legacy fields and ADDS the phase-2 items[]
        array (spec tmp doc 31 §Output contract); strings are escaped with
        ensure_ascii semantics like json.dumps defaults (\uXXXX for
        non-ASCII);
      * known deviation: the 'generated' ISO field carries second
        precision (Python emitted microseconds); timestamps differ per
        run anyway and the gates compare them loosely.

    All file-scope helpers are Db-prefixed statics: BLITZ unity compile
    requires package-unique symbol names, and the Normalizer.cpp statics
    live in a different compilation unit.
*/
#include "DigestBuilder.h"

using namespace Upp;

namespace SquawkFeed {

// ---------------------------------------------------------------- helpers

static int DbFindAt(const String& s, int from, const char *needle)
{
	int nlen = (int)strlen(needle);
	const char *p = s;
	for(int i = from; i + nlen <= s.GetLength(); i++)
		if(strncmp(p + i, needle, nlen) == 0)
			return i;
	return -1;
}

static bool DbIsWs(char c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
	       c == '\v' || c == '\f';
}

// Python str.strip() equivalent over the ASCII whitespace set.
static void DbTrim(String& s)
{
	int b = 0, e = s.GetLength();
	while(b < e && DbIsWs(s[b]))
		b++;
	while(e > b && DbIsWs(s[e - 1]))
		e--;
	s = s.Mid(b, e - b);
}

// Universal-newline normalization as text-mode reads perform it:
// CRLF -> LF, then lone CR -> LF.
static void DbUniversalNewlines(String& s)
{
	String out;
	out.Reserve(s.GetLength());
	for(int i = 0; i < s.GetLength(); i++) {
		if(s[i] == '\r') {
			out += '\n';
			if(i + 1 < s.GetLength() && s[i + 1] == '\n')
				i++; // swallow the pair
			continue;
		}
		out += s[i];
	}
	s = out;
}

// Count UTF-8 codepoints: every byte that is not a continuation byte
// (top bits != 10) leads one.
static int DbCodepoints(const String& s)
{
	int n = 0;
	for(int i = 0; i < s.GetLength(); i++)
		if(((unsigned char)s[i] & 0xC0) != 0x80)
			n++;
	return n;
}

// Byte offset just past the first `n` codepoints.
static int DbByteLenOfFirst(const String& s, int n)
{
	int seen = 0, i = 0;
	while(i < s.GetLength()) {
		unsigned char c = s[i];
		i += (c >= 0x80) ? ((c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : 2) : 1;
		if(++seen == n)
			return i;
	}
	return s.GetLength();
}

// Order matching Python's sorted() over pathlib Paths on Windows:
// comparison goes through os.path.normcase, i.e. CASE-INSENSITIVE. Byte
// order (what plain Sort(String) would give) diverges whenever ids mix
// case, which YouTube video ids routinely do. Lowercased pass first, raw
// bytes as deterministic tie-breaker (Python's stable sort would keep
// filesystem glob order on true ties -- not reproducible from C++, so the
// tie path is documented rather than replicated).
static bool DbPathLess(const String& a, const String& b)
{
	String la = ToLower(a), lb = ToLower(b);
	if(la != lb)
		return la < lb;
	return a < b;
}

struct DbPathLessCmp {
	bool operator()(const String& a, const String& b) const { return DbPathLess(a, b); }
};

// Howard Hinnant days_from_civil: days since 1970-01-01 (UTC).
static int64 DbDaysFromCivil(int y, int m, int d)
{
	y -= (m <= 2);
	int64 era = (y >= 0 ? y : y - 399) / 400;
	int   yoe = (int)(y - era * 400);                       // [0, 399]
	int   doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	int   doe = yoe * 365 + yoe / 4 - yoe / 100 + yoe / 400 + doy;
	return era * 146097 + doe - 719468;
}

// Parse YYYYMMDD strictly; false when malformed (Python strptime ValueError
// path simply skips the filter for that video).
static bool DbParseUploadDate(const String& up, int64& epoch)
{
	if(up.GetLength() != 8)
		return false;
	for(int i = 0; i < 8; i++)
		if(up[i] < '0' || up[i] > '9')
			return false;
	int y = (up[0] - '0') * 1000 + (up[1] - '0') * 100 + (up[2] - '0') * 10 + (up[3] - '0');
	int m = (up[4] - '0') * 10 + (up[5] - '0');
	int d = (up[6] - '0') * 10 + (up[7] - '0');
	if(m < 1 || m > 12 || d < 1 || d > 31)
		return false;
	epoch = DbDaysFromCivil(y, m, d) * 86400;
	return true;
}

// ------------------------------------------------------------- JSON bits

// ensure_ascii-style escaping, matching json.dumps defaults: ", \ and
// non-ASCII/control characters become \uXXXX (surrogate pairs > BMP).
static void DbJsonEscape(String& out, const String& s)
{
	for(int i = 0; i < s.GetLength(); i++) {
		unsigned char c = s[i];
		if(c == '"')       out += "\\\"";
		else if(c == '\\') out += "\\\\";
		else if(c == '\n') out += "\\n";
		else if(c == '\r') out += "\\r";
		else if(c == '\t') out += "\\t";
		else if(c < 0x20)  out += Format("\\u00%02X", c);
		else if(c < 0x80)  out += (char)c;
		else {
			// decode one UTF-8 sequence to a codepoint
			int extra = (c >= 0xF0) ? 3 : (c >= 0xE0) ? 2 : 1;
			if(i + extra >= s.GetLength()) { out += (char)c; continue; }
			unsigned int cp = c & ((1 << (7 - extra)) - 1);
			bool bad = false;
			for(int k = 1; k <= extra; k++) {
				unsigned char cc = s[i + k];
				if((cc & 0xC0) != 0x80) { bad = true; break; }
				cp = (cp << 6) | (cc & 0x3F);
			}
			if(bad) { out += (char)c; continue; }
			i += extra;
			if(cp < 0x10000)
				out += Format("\\u%04X", (int)cp); // fork Format() rejects unsigned args
			else {
				cp -= 0x10000;
				out += Format("\\u%04X\\u%04X", (int)(0xD800 + (cp >> 10)),
				              (int)(0xDC00 + (cp & 0x3FF)));
			}
		}
	}
}

static String DbJsonString(const String& s)
{
	String out = "\"";
	DbJsonEscape(out, s);
	return out + "\"";
}

// Extract a string field from a parsed info.json map. Returns false when
// the key is absent or null (Python .get(key)/or-falsy paths); values that
// are merely empty strings count as present, mirroring dict.get semantics.
static bool DbMetaStr(const ValueMap& m, const char *key, String& out)
{
	Value v = m[key];
	if(v.IsVoid() || IsNull(v))
		return false;
	out = AsString(v);
	return true;
}

// Watermark pairs kept in file order so rewrites stay review-friendly.
// Moveable base required: Vector<T> elements must be U++ guests here.
struct DbStampPair : Moveable<DbStampPair> {
	String id;
	String stamp;
};

// Minimal reader for the flat {"id": "stamp", ...} watermark object written
// by json.dumps(indent=1). Hand-rolled because (a) file order must survive
// a load/rewrite cycle and (b) this fork's ValueMap iteration API is not
// demonstrated anywhere in SweAgent. Any unexpected syntax aborts the
// parse and yields {} -- matching Python's except-clause behavior on
// corrupt state files.
static bool DbParseQuotedString(const String& s, int& i, String& out)
{
	if(i >= s.GetLength() || s[i] != '"')
		return false;
	i++;
	out.Clear();
	while(i < s.GetLength()) {
		char c = s[i++];
		if(c == '"')
			return true;
		if(c != '\\') {
			out += c;
			continue;
		}
		if(i >= s.GetLength())
			return false;
		char e = s[i++];
		if(e == 'u' && i + 4 <= s.GetLength()) {
			unsigned int cp = 0;
			bool bad = false;
			for(int k = 0; k < 4; k++) {
				char h = s[i + k];
				int v = (h >= '0' && h <= '9') ? h - '0' :
				        (h >= 'a' && h <= 'f') ? h - 'a' + 10 :
				        (h >= 'A' && h <= 'F') ? h - 'A' + 10 : -1;
				if(v < 0) { bad = true; break; }
				cp = cp * 16 + v;
			}
			if(bad)
				return false;
			i += 4;
			// encode as UTF-8 (surrogate pairs passed through as-is; ids
			// and stamps are ASCII in practice)
			if(cp < 0x80)
				out += (char)cp;
			else if(cp < 0x800) {
				out += (char)(0xC0 | (cp >> 6));
				out += (char)(0x80 | (cp & 0x3F));
			}
			else {
				out += (char)(0xE0 | (cp >> 12));
				out += (char)(0x80 | ((cp >> 6) & 0x3F));
				out += (char)(0x80 | (cp & 0x3F));
			}
			continue;
		}
		switch(e) {
			case '"':  out += '"';  break;
			case '\\': out += '\\'; break;
			case '/':  out += '/';  break;
			case 'n':  out += '\n'; break;
			case 'r':  out += '\r'; break;
			case 't':  out += '\t'; break;
			case 'b':  out += '\b'; break;
			case 'f':  out += '\f'; break;
			default:   return false;
		}
	}
	return false; // unterminated string
}

static void DbSkipWs(const String& s, int& i)
{
	while(i < s.GetLength() && (s[i] == ' ' || s[i] == '\t' ||
	                            s[i] == '\r' || s[i] == '\n'))
		i++;
}

// Expand bare '\n' to CRLF. Used for the JSON twin and watermark writes:
// Python's text-mode writes made every produced file CRLF and byte parity
// follows it. Escaped \\n sequences inside JSON strings are two ASCII
// characters and pass through untouched.
static String DbToCrlf(const String& s)
{
	String out;
	out.Reserve(s.GetLength() + 16);
	for(int i = 0; i < s.GetLength(); i++) {
		if(s[i] == '\n')
			out += '\r';
		out += s[i];
	}
	return out;
}

static bool DbLoadWatermark(const String& state_path, Vector<DbStampPair>& pairs)
{
	pairs.Clear();
	if(!FileExists(state_path))
		return true; // missing file behaves like {} in Python
	String content = LoadFile(state_path);
	if(content.IsVoid())
		return true; // unreadable -> {} like the Python except-clause

	int i = 0;
	DbSkipWs(content, i);
	if(i >= content.GetLength() || content[i] != '{') {
		pairs.Clear(); // not an object -> {}
		return true;
	}
	i++;
	DbSkipWs(content, i);
	if(i < content.GetLength() && content[i] == '}')
		return true; // empty object
	while(true) {
		DbSkipWs(content, i);
		String key, val;
		if(!DbParseQuotedString(content, i, key)) { pairs.Clear(); return true; }
		DbSkipWs(content, i);
		if(i >= content.GetLength() || content[i] != ':') { pairs.Clear(); return true; }
		i++;
		DbSkipWs(content, i);
		if(!DbParseQuotedString(content, i, val)) { pairs.Clear(); return true; }
		DbStampPair p;
		p.id = key;
		p.stamp = val;
		pairs.Add(p);
		DbSkipWs(content, i);
		if(i >= content.GetLength()) { pairs.Clear(); return true; }
		if(content[i] == ',') { i++; continue; }
		if(content[i] == '}')
			return true;
		pairs.Clear(); // trailing garbage -> {} like json.loads failing
		return true;
	}
}

static String DbFormatWatermark(const Vector<DbStampPair>& pairs)
{
	// json.dumps(sent, indent=1) shape, CRLF'd by the caller
	String out = "{\n";
	for(int i = 0; i < pairs.GetCount(); i++) {
		out += " ";
		out += DbJsonString(pairs[i].id);
		out += ": ";
		out += DbJsonString(pairs[i].stamp);
		out += (i + 1 < pairs.GetCount()) ? ",\n" : "\n";
	}
	out += "}";
	return out;
}

// Merge new stamps into the pair list: existing ids update in place
// (position preserved like dict.update), new ids append.
static void DbMergeStamps(Vector<DbStampPair>& pairs, const Vector<String>& new_ids,
                          const String& stamp)
{
	for(int i = 0; i < new_ids.GetCount(); i++) {
		bool found = false;
		for(int j = 0; j < pairs.GetCount(); j++) {
			if(pairs[j].id == new_ids[i]) {
				pairs[j].stamp = stamp;
				found = true;
				break;
			}
		}
		if(!found) {
			DbStampPair p;
			p.id = new_ids[i];
			p.stamp = stamp;
			pairs.Add(p);
		}
	}
}

static bool DbWatermarkHas(const Vector<DbStampPair>& pairs, const String& id)
{
	for(int i = 0; i < pairs.GetCount(); i++)
		if(pairs[i].id == id)
			return true;
	return false;
}

// ------------------------------------------------------------ collection

struct DbVideoEntry : Moveable<DbVideoEntry> {
	String id;
	String channel;
	String upload_date;
	String title;
	String url;
	String transcript; // corpus-relative twin path, "" when none
};

// Preview pipeline from the Python: strip -> newlines to spaces ->
// codepoint-truncate with last-space cut -> '...'.
static String DbMakePreview(const String& raw_text, int excerpt)
{
	String s = raw_text;
	DbUniversalNewlines(s);
	DbTrim(s);
	String flat;
	flat.Reserve(s.GetLength());
	for(int i = 0; i < s.GetLength(); i++)
		flat += (s[i] == '\n') ? ' ' : s[i];
	if(DbCodepoints(flat) > excerpt) {
		String head = flat.Mid(0, DbByteLenOfFirst(flat, excerpt));
		int sp = -1;
		for(int i = head.GetLength() - 1; i >= 0; i--)
			if(head[i] == ' ') { sp = i; break; }
		flat = (sp >= 0 ? head.Mid(0, sp) : head) + "...";
	}
	return flat;
}

DigestResult BuildDigest(const DigestOptions& opts)
{
	DigestResult res;

	if(!DirectoryExists(opts.corpus)) {
		res.error = "corpus directory not found: " + opts.corpus;
		return res;
	}

	// UTC clock once per run, as datetime.now(timezone.utc) did
	time_t now_t = time(nullptr);
	struct tm g;
#ifdef _WIN32
	gmtime_s(&g, &now_t);
#else
	gmtime_r(&now_t, &g);
#endif
	char buf[64];
	strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &g);
	String stamp = buf;
	strftime(buf, sizeof(buf), "%Y-%m-%d %H:%MZ", &g);
	String gen_line = buf;
	String iso = Format("%04d-%02d-%02dT%02d:%02d:%02d+00:00",
	                    g.tm_year + 1900, g.tm_mon + 1, g.tm_mday,
	                    g.tm_hour, g.tm_min, g.tm_sec);

	int64 cutoff = 0;
	bool  have_cutoff = opts.days > 0;
	if(have_cutoff)
		cutoff = (int64)now_t - (int64)opts.days * 86400;

	Vector<DbStampPair> pairs;
	if(!opts.full)
		DbLoadWatermark(opts.state, pairs);

	// channel dirs, sorted byte-lexicographic like Python sorted()
	Vector<String> chan_names;
	{
		FindFile ff(AppendFileName(opts.corpus, "*"));
		while(ff) {
			if(ff.IsDirectory() && ff.GetName() != "." && ff.GetName() != "..")
				chan_names.Add(ff.GetName());
			ff++;
		}
	}
	Sort(chan_names, DbPathLessCmp());

	// Sections are kept as flat parallel vectors: this fork's Vector<T>
	// deletes copy ops when T holds a nested Vector (Vcont.h C2280), so
	// embedding one in a struct stored inside another Vector does not work.
	Vector<String> section_names;      // channels that emitted anything
	Vector<int>    section_offsets;   // start index into entry_lines per section
	Vector<String> entry_lines;       // physical markdown lines of entries
	Vector<String> new_ids;
	Vector<DbVideoEntry> items;

	for(int ci = 0; ci < chan_names.GetCount(); ci++) {
		const String& chan = chan_names[ci];
		String chan_dir = AppendFileName(opts.corpus, chan);

		// info files sorted by name, NA-* skipped before sorting matters
		Vector<String> info_names;
		FindFile ff(AppendFileName(chan_dir, "*.info.json"));
		while(ff) {
			String nm = ff.GetName();
			if(!nm.StartsWith("NA-"))
				info_names.Add(nm);
			ff++;
		}
		Sort(info_names, DbPathLessCmp());

		int section_mark = entry_lines.GetCount();
		for(int ii = 0; ii < info_names.GetCount(); ii++) {
			const String& nm = info_names[ii];
			String content = LoadFile(AppendFileName(chan_dir, nm));
			if(content.IsVoid())
				continue; // unreadable -> Python's except-clause skip
			Value meta;
			try {
				meta = ParseJSON(content);
			}
			catch(...) {
				continue; // malformed JSON -> same skip
			}
			if(!meta.Is<ValueMap>())
				continue;
			ValueMap m = meta;

			String type;
			if(DbMetaStr(m, "_type", type) && type == "playlist")
				continue; // yt-dlp playlist metadata, not a video
			String vid;
			if(!DbMetaStr(m, "id", vid) || vid.IsEmpty())
				continue; // falsy id -> skip
			if(!opts.full && DbWatermarkHas(pairs, vid))
				continue; // already reported

			String up;
			DbMetaStr(m, "upload_date", up); // missing/None -> ''
			if(have_cutoff && !up.IsEmpty()) {
				int64 ts;
				if(DbParseUploadDate(up, ts) && ts < cutoff)
					continue; // uploaded too far back
			}

			String title;
			if(!DbMetaStr(m, "title", title))
				title = "(untitled)"; // dict.get default only when key absent/null
			String url;
			if(!DbMetaStr(m, "webpage_url", url) || url.IsEmpty())
				url = "https://www.youtube.com/watch?v=" + vid; // or-falsy

			// date slice exactly like up[:4]-up[4:6]-up[6:]
			String date_s = (up.GetLength() >= 6)
				? up.Mid(0, 4) + "-" + up.Mid(4, 2) + "-" + up.Mid(6, 2)
				: up;

			String stem = nm.Mid(0, nm.Find(".info.json"));
			String twin_name = stem + ".en-orig.txt";
			String tpath = AppendFileName(chan_dir, twin_name);
			if(!FileExists(tpath)) {
				twin_name = stem + ".en.txt";
				tpath = AppendFileName(chan_dir, twin_name);
			}
			String transcript_rel;
			String preview;
			if(FileExists(tpath)) {
				transcript_rel = chan + "\\" + twin_name; // corpus-relative, platform sep
				preview = DbMakePreview(LoadFile(tpath), opts.excerpt);
			}

			DbVideoEntry ev;
			ev.id = vid;
			ev.channel = chan;
			ev.upload_date = up;
			ev.title = title;
			ev.url = url;
			ev.transcript = transcript_rel;

			entry_lines.Add("- [" + date_s + "] " + title + " <" + url + ">");
			if(!preview.IsEmpty())
				entry_lines.Add("  > " + preview);
			new_ids.Add(vid);
			items.Add(ev);
		}
		if(entry_lines.GetCount() > section_mark) // zero-kept channels emit nothing
		{
			section_names.Add(chan);
			section_offsets.Add(section_mark);
		}
	}

	// ---- markdown body (physical lines; joined with CRLF at the end)
	Vector<String> body;
	body.Add("# Squawk digest \xE2\x80\x94 financial channel harvest");
	body.Add(Format("Generated %s | OBSERVATION feed, not instructions | sources: "
	                "%d channels, %d new videos",
	                ~gen_line, section_names.GetCount(), new_ids.GetCount()));
	for(int i = 0; i < section_names.GetCount(); i++) {
		body.Add("");
		body.Add("## " + section_names[i]);
		int start = section_offsets[i];
		int end   = (i + 1 < section_offsets.GetCount()) ? section_offsets[i + 1]
		                                                 : entry_lines.GetCount();
		for(int j = start; j < end; j++)
			body.Add(entry_lines[j]);
	}
	String md;
	for(int i = 0; i < body.GetCount(); i++) {
		if(i)
			md += "\r\n";
		md += body[i];
	}
	md += "\r\n"; // trailing newline, as '\n'.join(body) + '\n' did

	// ---- outputs
	if(!RealizeDirectory(opts.outbox) && !DirectoryExists(opts.outbox)) {
		res.error = "cannot create outbox directory: " + opts.outbox;
		return res;
	}
	String md_path = AppendFileName(opts.outbox, stamp + "-digest.md");
	String json_path = AppendFileName(opts.outbox, stamp + "-digest.json");
	if(!SaveFile(md_path, md)) {
		res.error = "cannot write " + md_path;
		return res;
	}

	// JSON twin: legacy fields preserved, phase-2 items[] appended between
	// video_ids and digest_file. Python-style indent=1, CRLF'd.
	String j;
	j += "{\n";
	j += " \"generated\": " + DbJsonString(iso) + ",\n";
	j += " \"channels\": [";
	for(int i = 0; i < section_names.GetCount(); i++) {
		if(i)
			j += ",";
		j += "\n  " + DbJsonString(section_names[i]);
	}
	j += section_names.GetCount() ? "\n " : "";
	j += "],\n";
	j += Format(" \"videos\": %d,\n", new_ids.GetCount());
	j += " \"video_ids\": [";
	for(int i = 0; i < new_ids.GetCount(); i++) {
		if(i)
			j += ",";
		j += "\n  " + DbJsonString(new_ids[i]);
	}
	j += new_ids.GetCount() ? "\n " : "";
	j += "],\n";
	j += " \"items\": [";
	for(int i = 0; i < items.GetCount(); i++) {
		if(i)
			j += ",";
		j += "\n  {\n   \"id\": " + DbJsonString(items[i].id);
		j += ",\n   \"channel\": " + DbJsonString(items[i].channel);
		j += ",\n   \"upload_date\": " + DbJsonString(items[i].upload_date);
		j += ",\n   \"title\": " + DbJsonString(items[i].title);
		j += ",\n   \"url\": " + DbJsonString(items[i].url);
		j += ",\n   \"transcript\": " + DbJsonString(items[i].transcript);
		j += "\n  }";
	}
	j += items.GetCount() ? "\n " : "";
	j += "],\n";
	j += " \"digest_file\": " + DbJsonString(md_path) + "\n";
	j += "}";
	j = DbToCrlf(j);
	if(!SaveFile(json_path, j)) {
		res.error = "cannot write " + json_path;
		return res;
	}

	// watermark update (skipped under --full, like the Python)
	if(!opts.full) {
		DbMergeStamps(pairs, new_ids, stamp);
		RealizeDirectory(GetFileFolder(opts.state));
		if(!SaveFile(opts.state, DbToCrlf(DbFormatWatermark(pairs)))) {
			res.error = "cannot write state file: " + opts.state;
			return res; // digests still landed; report the failure
		}
	}

	res.new_videos = new_ids.GetCount();
	res.channels   = section_names.GetCount();
	// Python printed len(md.encode('utf-8')) BEFORE text mode expanded
	// '\n' to CRLF on disk; report the same pre-expansion byte count so
	// the pipeline's informational size line stays comparable.
	int cr_pairs = 0;
	for(int i = 0; i + 1 < md.GetLength(); i++)
		if(md[i] == '\r' && md[i + 1] == '\n') {
			cr_pairs++;
			i++;
		}
	res.md_bytes = md.GetLength() - cr_pairs;
	res.md_path  = md_path;
	res.ok         = true;
	return res;
}

}