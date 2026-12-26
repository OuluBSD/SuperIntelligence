/*! \file Normalizer.cpp
    Port of normalize_vtt.py convert(). Mirrors its semantics exactly:

      * skip empty / WEBVTT / Kind: / Language: / NOTE lines and any line
        containing '-->' (timing cues) -- checked BEFORE tag stripping,
        same order as the Python;
      * remove inline <...> caption markup (>=1 char between brackets,
        leftmost-first, scanning resumes after the closing '>');
      * rolling auto-caption dedup against the PREVIOUS KEPT line: drop
        exact repeats and substring repeats; when a cue extends the
        previous one ("prev + ' ...'") keep only the appended tail;
      * join kept utterances with CRLF and ALWAYS append a trailing CRLF
        (the Python produced "\n".join(lines) + "\n" even for empty
        input; Windows text-mode writes made every corpus file CRLF).

    Byte-level helpers below (FindAt/Contains) sidestep this fork's
    String::Find signature gaps; substring/prefix checks on UTF-8 bytes
    are safe by construction.
*/
#include "Normalizer.h"

using namespace Upp;

namespace SquawkFeed {

static int FindAt(const String& s, int from, const char *needle)
{
	int nlen = (int)strlen(needle);
	const char *p = s;
	for(int i = from; i + nlen <= s.GetLength(); i++)
		if(strncmp(p + i, needle, nlen) == 0)
			return i;
	return -1;
}

static bool Contains(const String& s, const char *needle)
{
	return FindAt(s, 0, needle) >= 0;
}

static bool IsWs(char c)
	// ASCII-whitespace set matching Python str.strip() for VTT content
	// (space, tab, CR, LF, VT, FF). Unicode spaces do not occur in
	// harvested captions; extend here if they ever do.
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
	       c == '\v' || c == '\f';
}

static void TrimWs(String& s)
{
	int b = 0, e = s.GetLength();
	while(b < e && IsWs(s[b]))
		b++;
	while(e > b && IsWs(s[e - 1]))
		e--;
	s = s.Mid(b, e - b);
}

String NormalizeVtt(const String& vtt)
{
	Vector<String> lines;
	String prev;                // last KEPT line (post-processing value)
	int len = vtt.GetLength();
	int i = 0;
	while(i <= len) {
		// extract one physical line up to '\n' or end-of-text
		int j = FindAt(~vtt, i, "\n");
		String raw = (j >= 0) ? vtt.Mid(i, j - i) : vtt.Mid(i);
		i = (j >= 0) ? j + 1 : len + 1;

		TrimWs(raw);
		if(raw.IsEmpty())
			continue;
		const char *p = raw;
		if(strncmp(p, "WEBVTT", 6) == 0 || strncmp(p, "Kind:", 5) == 0 ||
		   strncmp(p, "Language:", 9) == 0 || strncmp(p, "NOTE", 4) == 0)
			continue;
		if(Contains(~raw, "-->"))
			continue;

		// strip inline tags, then trim again (Python: sub -> strip)
		String s;
		for(int k = 0; k < raw.GetLength(); ) {
			if(raw[k] == '<') {
				int close = FindAt(~raw, k + 1, ">");
				if(close > k + 1) {   // need >=1 char inside brackets
					k = close + 1;
					continue;
				}
			}
			s += raw[k];
			k++;
		}
		TrimWs(s);

		if(!prev.IsEmpty()) {
			if(s == prev || Contains(~prev, ~s))
				continue;              // stale / rolled-back cue
			String pref = prev + " "; // growth marker: cue extends previous
			if(FindAt(~s, 0, ~pref) == 0)
				s = s.Mid((int)prev.GetLength() + 1); // keep appended tail only
		}
		if(!s.IsEmpty()) {
			lines.Add(s);
			prev = s;
		}
	}

	String out;
	for(int k = 0; k < lines.GetCount(); k++) {
		if(k)
			out += "\r\n";
		out += lines[k];
	}
	out += "\r\n"; // unconditional trailing newline, as the Python did
	return out;
}

}