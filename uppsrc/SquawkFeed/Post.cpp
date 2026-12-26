/*! \file Post.cpp
    Port of squawk_post_broker.py's delivery contract.

    Wire shape is identical to what the Python posted (and to what
    SweAgentSend sends): one JSON-line request {command:send, sender,
    recipient, text, request_id} per message; transport lives entirely in
    AgentSessionRuntime::RequestBroker (Windows: endpoint-descriptor +
    loopback TCP, shipped f1efee8). Sender stays fixed "squawk" here --
    unlike SweAgentSend we deliberately do NOT read SWEAGENT_SESSION_ID.

    Size policy: the runtime hard-caps single messages at 16 KiB; we keep
    the proven 14 KiB working cap and cut ONLY at '\n## ' section
    boundaries so each part stays a clean set of channel sections. An
    over-cap section falls back to blank-line splits; if even that cannot
    produce a fitting piece we refuse loudly instead of exceeding the cap.
*/
#include "Post.h"
#include <SweAgent/SweAgent.h>

using namespace Upp;

namespace SquawkFeed {

static const int PART_CAP = 14 * 1024; // bytes per broker message (16 KiB hard cap minus margin)

static int FindFrom(const String& s, int from, const char *needle)
	// This fork's String::Find has no positional overload (same wall as
	// phase 1); byte-scan instead. Substring search on UTF-8 bytes is safe.
{
	int nlen = (int)strlen(needle);
	const char *p = s;
	for(int i = from; i + nlen <= s.GetLength(); i++)
		if(strncmp(p + i, needle, nlen) == 0)
			return i;
	return -1;
}

static Vector<String> SplitBlankSeparated(const String& s)
	// Paragraphs delimited by whitespace-only lines; used solely by the
	// oversized-section fallback below, so byte fidelity beyond size
	// safety is not a requirement here.
{
	static const char *WS = " \t\r\v\f";
	Vector<String> paras;
	String cur;
	int pos = 0;
	while(true) {
		int j = FindFrom(s, pos, "\n");
		String line = (j >= 0) ? s.Mid(pos, j - pos) : s.Mid(pos);
		bool blank = true;
		for(int k = 0; k < line.GetLength(); k++)
			if(strchr(WS, line[k]) == 0) {
				blank = false;
				break;
			}
		if(!blank) {
			if(!cur.IsEmpty())
				cur += "\n";
			cur += line;
		}
		else if(!cur.IsEmpty()) {
			paras.Add(cur);
			cur.Clear();
		}
		if(j < 0)
			break;
		pos = j + 1;
	}
	if(!cur.IsEmpty())
		paras.Add(cur);
	return paras;
}

Vector<String> SplitDigestParts(const String& text)
{
	Vector<String> parts;
	if(text.GetCount() <= PART_CAP) {
		parts.Add(text);
		return parts;
	}

	// Block boundaries: each block STARTS at its own leading newline run of
	// a "\n## " marker, extended BACKWARDS over any '\r' bytes so the marker
	// arrives as a whole "\r\n" pair. A boundary landing directly after '\n'
	// would leave a LONE '\r' at the previous part's tail -- the broker's
	// JSON parser drops that byte silently and reconstruction loses one
	// byte per boundary (caught by the P1 gate, 2026-12-26). Blocks still
	// tile the input exactly, so concatenation stays byte-exact. Text
	// without any marker yields a single whole-text block.
	Vector<int> starts;
	starts.Add(0);
	for(int i = 0; (i = FindFrom(text, i, "\n## ")) >= 0; i += 4) {
		int b = i;
		if(b > 0 && text[b - 1] == '\r')
			b--;
		starts.Add(b);
	}

	// Fallback splitter for a section that alone exceeds the cap: cut on
	// blank lines; refuse loudly if a single paragraph still won't fit.
	// (Hand-rolled: this fork has no SplitByRegexp.)
	auto emit_fitting = [&](const String& chunk) -> bool {
		if(chunk.GetCount() <= PART_CAP) {
			parts.Add(chunk);
			return true;
		}
		Vector<String> para = SplitBlankSeparated(chunk);
		String cur;
		for(int k = 0; k < para.GetCount(); k++) {
			if(para[k].GetCount() > PART_CAP)
				return false; // single paragraph beyond any split we offer
			String candidate = cur.IsEmpty() ? para[k] : cur + "\n\n" + para[k];
			if(candidate.GetCount() > PART_CAP) {
				parts.Add(cur);
				cur = para[k];
			}
			else
				cur = candidate;
		}
		if(!cur.IsEmpty())
			parts.Add(cur);
		return true;
	};

	String cur;
	for(int k = 0; k < starts.GetCount(); k++) {
		int from = starts[k];
		int to   = (k + 1 < starts.GetCount()) ? starts[k + 1] : text.GetLength();
		String block = text.Mid(from, to - from);
		if(block.GetCount() > PART_CAP) {
			// oversized section: flush what we have, then blank-line split it
			if(!cur.IsEmpty()) {
				parts.Add(cur);
				cur.Clear();
			}
			if(!emit_fitting(block))
				return Vector<String>();
			continue;
		}
		String candidate = cur + block; // blocks carry their own leading '\n'
		if(candidate.GetCount() > PART_CAP && !cur.IsEmpty()) {
			parts.Add(cur);
			cur = block;
		}
		else
			cur = candidate;
	}
	if(!cur.IsEmpty())
		parts.Add(cur);

	// Label multi-part deliveries exactly like the Python did (its f-string
	// newline became CRLF through Windows text-mode writes). A single part
	// -- text fit whole, or an oversized lone section split into one piece --
	// stays unlabeled, matching the Python's behavior.
	if(parts.GetCount() <= 1)
		return parts;
	Vector<String> labeled;
	int total = parts.GetCount();
	for(int k = 0; k < total; k++)
		labeled.Add("[squawk digest part " + Format("%d/%d]\r\n", k + 1, total) + parts[k]);
	return labeled;
}

bool PostDigestText(const String& text, const String& socket_path,
                    const String& recipient, String& error)
{
	if(recipient.IsEmpty()) {
		error = "no recipient given";
		return false;
	}
	Vector<String> parts = SplitDigestParts(text);
	if(parts.IsEmpty()) {
		error = "digest cannot be split into broker-sized parts without violating the size cap";
		return false;
	}
	for(int i = 0; i < parts.GetCount(); i++) {
		ValueMap request;
		request.Add("command", "send");
		request.Add("sender", "squawk");
		request.Add("recipient", recipient);
		request.Add("text", parts[i]);
		request.Add("request_id", SessionStore::GenerateId());
		ValueMap response;
		String one_error;
		if(!AgentSessionRuntime::RequestBroker(socket_path, request, response, one_error)) {
			error = one_error.IsEmpty() ? "broker rejected the message" : one_error;
			return false;
		}
		Cout() << "POSTED part " << (i + 1) << "/" << parts.GetCount()
		       << " (" << AsString(response["status"]) << ")\n";
	}
	return true;
}

}