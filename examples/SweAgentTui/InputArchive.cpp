#include "InputArchive.h"
#include <SweAgent/SweAgent.h> // ExpandHomePath + the package types the TUI already links
#include <ctime>

namespace Upp {

// Local-time helpers: the archive is a human record, so its date and HH:MM follow the
// machine's own clock (same wall time an operator reads off the terminal).
static void sLocalParts(int64 epoch, int& year, int& month, int& day, int& hour, int& minute)
{
	time_t t = (time_t)epoch;
#ifdef PLATFORM_POSIX
	struct tm lt;
	localtime_r(&t, &lt);
	year = lt.tm_year + 1900; month = lt.tm_mon + 1; day = lt.tm_mday;
	hour = lt.tm_hour; minute = lt.tm_min;
#else
	struct tm lt;
	localtime_s(&lt, &t);
	year = lt.tm_year + 1900; month = lt.tm_mon + 1; day = lt.tm_mday;
	hour = lt.tm_hour; minute = lt.tm_min;
#endif
}

String InputArchive::DefaultDirectory()
{
	return ExpandHomePath("~/Documents/MyAgentInputs");
}

InputArchive::InputArchive()
	: dir_(DefaultDirectory())
{
}

void InputArchive::SetDirectory(const String& dir)
{
	dir_ = dir;
	keys_.Clear();
	keys_loaded_ = false;
}

void InputArchive::Capture(const InputEntry& e)
{
	InputEntry entry = pick(e);
	if(entry.at <= 0)
		entry.at = (int64)time(nullptr);
	entry.id = next_id_++;
	pending_.Add(pick(entry));
}

bool InputArchive::LoadKeys(String& error)
{
	error.Clear();
	keys_loaded_ = true;
	String text = LoadFile(AppendFileName(dir_, "archived.keys"));
	if(text.IsVoid())
		return true; // no state yet: nothing archived
	int pos = 0;
	while(pos <= text.GetCount()) {
		int nl = text.Find("\n", pos);
		String line = nl >= 0 ? text.Mid(pos, nl - pos) : text.Mid(pos);
		pos = nl >= 0 ? nl + 1 : text.GetCount() + 1;
		line = TrimBoth(line);
		if(!line.IsEmpty())
			keys_.Add(line);
	}
	return true;
}

static bool sAppendLine(const String& path, const String& line, String& error)
{
	FILE* f = fopen(~path, "ab");
	if(!f) {
		error = "cannot open " + path;
		return false;
	}
	String payload = line;
	payload.Cat("\n");
	const char* data = ~payload;
	size_t want = payload.GetCount();
	size_t done = fwrite(data, 1, want, f);
	fclose(f);
	if(done != want) {
		error = "short write on " + path;
		return false;
	}
	return true;
}

// One journal record: a Jsonize struct keeps the vector fields serializable through the
// same StoreAsJsonValue path the swarm mailbox uses (a raw ValueMap cannot carry them).
struct ArchiveRecord : Moveable<ArchiveRecord> {
	String key;
	int64  at = 0;
	String session_id, session_name, workspace, text;
	Vector<String> tools;
	int    errors = 0;
	String finish;
	int64  tokens_in = 0, tokens_out = 0, duration_ms = 0;

	void Jsonize(JsonIO& j) {
		j("key", key)("at", at)("session_id", session_id)("session_name", session_name)
		  ("workspace", workspace)("text", text)("tools", tools)("errors", errors)("finish", finish)
		  ("tokens_in", tokens_in)("tokens_out", tokens_out)("duration_ms", duration_ms);
	}
};

static String sBlockquote(const String& text) {
	String out;
	int pos = 0;
	while(pos <= text.GetCount()) {
		int nl = text.Find("\n", pos);
		String line = nl >= 0 ? text.Mid(pos, nl - pos) : text.Mid(pos);
		pos = nl >= 0 ? nl + 1 : text.GetCount() + 1;
		if(out.GetCount())
			out << "\n";
		out << "> " << line;
	}
	return out;
}

bool InputArchive::FlushThread(const String& session_id, int user_message_id,
                               const InputDigest& digest, String& error)
{
	error.Clear();
	if(session_id.IsEmpty())
		return true;
	if(!LoadKeys(error))
		return false;
	if(!DirectoryExists(dir_)) {
		RealizeDirectory(dir_);
		if(!DirectoryExists(dir_)) {
			error = "cannot create " + dir_;
			return false;
		}
	}
	// Collect this thread's fresh entries first; a persisted key drops the entry silently,
	// a failed write keeps it pending for the next turn end. Entries captured AFTER the
	// flushed turn (a newer send already queued for the same thread) keep their place --
	// the removal at the end goes by id, never by thread.
	Vector<InputEntry> fresh;
	Vector<int> fresh_ids;
	String key = session_id + ":" + AsString(user_message_id);
	bool known = false;
	for(const String& k : keys_)
		if(k == key) { known = true; break; }
	if(known) {
		// Already archived (a repeated flush hook or a replayed turn): drop the queued
		// duplicates instead of writing them a second time.
		for(int i = pending_.GetCount() - 1; i >= 0; i--)
			if(pending_[i].session_id == session_id)
				pending_.Remove(i);
		return true;
	}
	for(int i = 0; i < pending_.GetCount(); i++)
		if(pending_[i].session_id == session_id) {
			fresh.Add(pick(pending_[i]));
			fresh_ids.Add(pending_[i].id);
		}
	if(fresh.IsEmpty())
		return true;
	int year, month, day, hour, minute;
	sLocalParts(fresh[0].at, year, month, day, hour, minute);
	String stem = Format("%04d-%02d-%02d", year, month, day);
	String md_path = AppendFileName(dir_, stem + ".md");
	String jsonl_path = AppendFileName(dir_, stem + ".jsonl");
	for(const InputEntry& e : fresh) {
		sLocalParts(e.at, year, month, day, hour, minute);
		String block = String("## ") + Format("%02d:%02d", hour, minute) + " -- " + e.session_name +
		             "\n\n" + sBlockquote(e.text) +
		             "\n\n**Between turns:** " + digest.Text();
		if(!sAppendLine(md_path, block, error))
			return false;
		ArchiveRecord rec;
		rec.key = key;
		rec.at = e.at;
		rec.session_id = e.session_id;
		rec.session_name = e.session_name;
		rec.workspace = e.workspace;
		rec.text = e.text;
		for(const String& t : digest.tools) // the staged Vector is move-only: copy by hand
			rec.tools.Add(t);
		rec.errors = digest.errors;
		rec.finish = digest.finish;
		rec.tokens_in = digest.tokens_in;
		rec.tokens_out = digest.tokens_out;
		rec.duration_ms = digest.duration_ms;
		if(!sAppendLine(jsonl_path, AsJSON(StoreAsJsonValue(rec)), error))
			return false;
		if(!sAppendLine(AppendFileName(dir_, "archived.keys"), key, error))
			return false;
		keys_.Add(key);
	}
	// Remove exactly the entries written -- by id, so anything else of the thread stays.
	for(int i = pending_.GetCount() - 1; i >= 0; i--)
		for(const int id : fresh_ids)
			if(pending_[i].id == id) {
				pending_.Remove(i);
				break;
			}
	return true;
}

// ---- --test-input-archive ------------------------------------------------------------------

static bool ArchiveExpect(bool condition, const char *message)
{
	if(!condition)
		Cerr() << "FAIL: " << message << "\n";
	return condition;
}

bool RunInputArchiveTests()
{
	bool ok = true;
	String home = AppendFileName(GetTempPath(), "sweagent_tui_archive_" + SessionStore::GenerateId());
	RealizeDirectory(home);
	SetHomeDirectory(home);
	ok &= ArchiveExpect(InputArchive::DefaultDirectory() == AppendFileName(home, "Documents/MyAgentInputs"),
                     "the default directory is ~/Documents/MyAgentInputs");

	InputDigest digest;
	digest.tools.Add("shell");
	digest.tools.Add("file_read");
	digest.errors = 1;
	digest.finish = "stop";
	digest.tokens_in = 1200;
	digest.tokens_out = 340;
	digest.duration_ms = 42500;

	InputArchive archive;
	archive.SetDirectory(AppendFileName(home, "Documents/MyAgentInputs"));
	InputEntry e;
	e.session_id = "sess-1";
	e.session_name = "fleet cycling";
	e.workspace = "/srv/zone/ws";
	e.text = "first line\nsecond line";
	archive.Capture(e);
	ok &= ArchiveExpect(archive.PendingCount() == 1, "capture queues the entry");

	String error;
	ok &= ArchiveExpect(archive.FlushThread("sess-1", 7, digest, error), ~String("flush succeeds: ") + error);
	ok &= ArchiveExpect(archive.PendingCount() == 0, "a flushed entry leaves the pending list");
	String stem;
	{ // today's local date, recomputed the same way the writer does
		int y, mo, d, h, mi;
		time_t t = time(nullptr);
#ifdef PLATFORM_POSIX
		struct tm lt;
		localtime_r(&t, &lt);
		y = lt.tm_year + 1900; mo = lt.tm_mon + 1; d = lt.tm_mday;
#else
		struct tm lt;
		localtime_s(&lt, &t);
		y = lt.tm_year + 1900; mo = lt.tm_mon + 1; d = lt.tm_mday;
#endif
		stem = Format("%04d-%02d-%02d", y, mo, d);
	}
	String md = LoadFile(AppendFileName(archive.GetDirectory(), stem + ".md"));
	ok &= ArchiveExpect(md.Find("## ") >= 0 && md.Find("-- fleet cycling") >= 0 &&
                     md.Find("> first line") >= 0 && md.Find("> second line") >= 0 &&
                     md.Find("**Between turns:** tools: shell, file_read | errors: 1 | finish: stop | "
                                 "tokens: in 1200 / out 340 | took 43 s") >= 0,
                     ~String("the day's markdown carries the header, the verbatim quote and the digest: ") + md);
	String jsonl = LoadFile(AppendFileName(archive.GetDirectory(), stem + ".jsonl"));
	ok &= ArchiveExpect(jsonl.Find("\"key\":\"sess-1:7\"") >= 0 && jsonl.Find("\"session_name\":\"fleet cycling\"") >= 0 &&
                     jsonl.Find("\"tools\":[\"shell\",\"file_read\"]") >= 0 && jsonl.Find("\"duration_ms\":42500") >= 0,
                     ~String("the sidecar carries the mining record: ") + jsonl);
	ok &= ArchiveExpect(LoadFile(AppendFileName(archive.GetDirectory(), "archived.keys")).Find("sess-1:7") >= 0,
                     "the dedup key persisted");

	// The same turn end again writes nothing: the persisted key drops the re-run silently...
	String before_md = md, before_jsonl = jsonl;
	InputEntry again = e;
	again.id = 0;
	archive.Capture(again);
	ok &= ArchiveExpect(archive.FlushThread("sess-1", 7, digest, error) &&
                     LoadFile(AppendFileName(archive.GetDirectory(), stem + ".md")) == before_md &&
                     LoadFile(AppendFileName(archive.GetDirectory(), stem + ".jsonl")) == before_jsonl &&
                     archive.PendingCount() == 0,
                     ~String("a restarted frontend never double-writes: ") + error);

	// ...and an entry captured for a LATER turn keeps its place through this thread's flush.
	InputEntry newer = e;
	newer.text = "queued while the next turn still runs";
	archive.Capture(newer);
	InputEntry other = e;
	other.session_id = "sess-2";
	other.text = "another thread's prompt";
	archive.Capture(other);
	ok &= ArchiveExpect(archive.FlushThread("sess-1", 8, digest, error) &&
                     archive.PendingCount() == 1 && archive.GetPending()[0].session_id == "sess-2",
                     ~String("fresh entries survive a flush and only their own thread is touched: ") + error);

	// A directory that cannot be created fails loudly and keeps everything pending.
	InputArchive broken;
	broken.SetDirectory("/proc/no-such-input-archive");
	InputEntry stuck = e;
	broken.Capture(stuck);
	ok &= ArchiveExpect(!broken.FlushThread("sess-1", 9, digest, error) && !error.IsEmpty() &&
                     broken.PendingCount() == 1,
                     ~String("an unwritable directory reports why and loses nothing: ") + error);

	DeleteFolderDeep(home);
	if(ok)
		Cout() << "INPUT_ARCHIVE_TEST_PASS\n";
	return ok;
}

}