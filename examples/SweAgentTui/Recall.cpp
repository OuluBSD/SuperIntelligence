#include "Recall.h"
#include <SweAgent/SweAgent.h>

namespace Upp {

static Function<int64 ()>& RecallClock()
{
	static Function<int64 ()> clock;
	return clock;
}

void SetRecallClock(Function<int64 ()> clock)
{
	RecallClock() = pick(clock);
}

int64 RecallNow()
{
	return RecallClock() ? RecallClock()() : (int64)time(nullptr);
}

String RecallFolder()
{
	return GetFileFolder(AuthStore::GetSettingsPath());
}

// ---- files ----

static const char *HISTORY_FILE = "prompt-history.jsonl";
static const char *STASH_FILE = "prompt-stash.jsonl";
static const char *FRECENCY_FILE = "frecency.jsonl";

// The JSON objects of a file's lines; `dropped` counts the lines that are not one.
static Vector<ValueMap> ReadLines(const String& path, int& dropped)
{
	Vector<ValueMap> out;
	dropped = 0;
	String text = LoadFile(path);
	for(const String& line : Split(text, '\n')) {
		if(TrimBoth(line).IsEmpty()) continue;
		Value v = ParseJSON(line);
		if(!IsValueMap(v)) { dropped++; continue; }
		out.Add(v);
	}
	return out;
}

static void WriteLines(const String& path, const Vector<ValueMap>& lines)
{
	String text;
	for(const ValueMap& m : lines) text << AsJSON(m) << "\n";
	RealizeDirectory(GetFileFolder(path));
	SaveFile(path, text);
}

static void AppendLine(const String& path, const ValueMap& m)
{
	RealizeDirectory(GetFileFolder(path));
	FileAppend f(path);
	if(f) f.Put(AsJSON(m) + "\n");
}

static String TextOf(const ValueMap& m, const char *key)
{
	Value v = m[key];
	return IsString(v) ? String(v) : String();
}

static int64 IntOf(const ValueMap& m, const char *key)
{
	Value v = m[key];
	return IsNumber(v) ? (int64)(double)v : 0;
}

static ValueMap HistoryLine(const PromptEntry& e)
{
	ValueMap m;
	m.Add("thread", e.thread);
	m.Add("text", e.text);
	if(e.shell) m.Add("shell", true);
	return m;
}

static ValueMap StashLine(const StashEntry& e)
{
	ValueMap m;
	m.Add("text", e.text);
	m.Add("time", e.time);
	if(e.thread.GetCount()) m.Add("thread", e.thread);
	return m;
}

static ValueMap FrecencyLine(const String& key, int count, int64 last)
{
	ValueMap m;
	m.Add("key", key);
	m.Add("count", count);
	m.Add("last", last);
	return m;
}

void RecallStore::SaveHistory() const
{
	Vector<ValueMap> lines;
	for(const PromptEntry& e : history_) lines.Add(HistoryLine(e));
	WriteLines(Path(HISTORY_FILE), lines);
}

void RecallStore::SaveStash() const
{
	Vector<ValueMap> lines;
	for(const StashEntry& e : stash_) lines.Add(StashLine(e));
	WriteLines(Path(STASH_FILE), lines);
}

void RecallStore::SaveFrecency() const
{
	Vector<ValueMap> lines;
	for(int i = 0; i < frecency_.GetCount(); i++)
		lines.Add(FrecencyLine(frecency_.GetKey(i), frecency_[i].a, frecency_[i].b));
	WriteLines(Path(FRECENCY_FILE), lines);
}

void RecallStore::Load(const String& folder)
{
	folder_ = folder.GetCount() ? folder : RecallFolder();
	history_.Clear();
	stash_.Clear();
	frecency_.Clear();
	int dropped = 0;
	// History: the last MAX_HISTORY prompts of each thread.
	Vector<ValueMap> lines = ReadLines(Path(HISTORY_FILE), dropped);
	VectorMap<String, int> per_thread;
	Vector<bool> keep;
	for(int i = lines.GetCount() - 1; i >= 0; i--) {
		String text = TextOf(lines[i], "text");
		bool ok = text.GetCount() && per_thread.GetAdd(TextOf(lines[i], "thread"), 0)++ < MAX_HISTORY;
		keep.Insert(0, ok);
		if(!ok) dropped++;
	}
	for(int i = 0; i < lines.GetCount(); i++)
		if(keep[i]) {
			PromptEntry& e = history_.Add();
			e.thread = TextOf(lines[i], "thread");
			e.text = TextOf(lines[i], "text");
			e.shell = lines[i]["shell"] == Value(true);
		}
	if(dropped) SaveHistory();
	// Stash: the newest MAX_STASH drafts.
	lines = ReadLines(Path(STASH_FILE), dropped);
	for(const ValueMap& m : lines) {
		String text = TextOf(m, "text");
		if(text.IsEmpty()) { dropped++; continue; }
		StashEntry& e = stash_.Add();
		e.text = text;
		e.time = IntOf(m, "time");
		e.thread = TextOf(m, "thread");
	}
	if(stash_.GetCount() > MAX_STASH) {
		dropped += stash_.GetCount() - MAX_STASH;
		stash_.Remove(0, stash_.GetCount() - MAX_STASH);
	}
	if(dropped) SaveStash();
	// Frecency: the last line of a key wins; the MAX_FRECENCY most recently used keys.
	lines = ReadLines(Path(FRECENCY_FILE), dropped);
	int entries = 0;
	for(const ValueMap& m : lines) {
		String key = TextOf(m, "key");
		if(key.IsEmpty()) { dropped++; continue; }
		entries++;
		frecency_.GetAdd(key) = MakeTuple(max(1, (int)IntOf(m, "count")), IntOf(m, "last"));
	}
	if(frecency_.GetCount() > MAX_FRECENCY) {
		Vector<int> order;
		for(int i = 0; i < frecency_.GetCount(); i++) order.Add(i);
		StableSort(order, [&](int a, int b) { return frecency_[a].b > frecency_[b].b; });
		Vector<int> drop;
		for(int i = MAX_FRECENCY; i < order.GetCount(); i++) drop.Add(order[i]);
		Sort(drop);
		frecency_.Remove(drop);
	}
	if(dropped || entries > frecency_.GetCount()) SaveFrecency(); // compacts repeated keys too
}

void RecallStore::AddPrompt(const String& thread, const String& text, bool shell)
{
	if(TrimBoth(text).IsEmpty()) return;
	Vector<int> mine;
	for(int i = 0; i < history_.GetCount(); i++)
		if(history_[i].thread == thread) mine.Add(i);
	if(mine.GetCount()) {
		const PromptEntry& last = history_[mine.Top()];
		if(last.text == text && last.shell == shell) return;
	}
	PromptEntry& e = history_.Add();
	e.thread = thread;
	e.text = text;
	e.shell = shell;
	if(mine.GetCount() >= MAX_HISTORY) {
		history_.Remove(mine[0]);
		SaveHistory();
		return;
	}
	AppendLine(Path(HISTORY_FILE), HistoryLine(e));
}

Vector<PromptEntry> RecallStore::Prompts(const String& thread, bool shell) const
{
	Vector<PromptEntry> out;
	for(const PromptEntry& e : history_)
		if(e.thread == thread && (shell || !e.shell)) out.Add(e);
	return out;
}

void RecallStore::ForgetThread(const String& thread)
{
	int n = history_.GetCount();
	history_.RemoveIf([&](int i) { return history_[i].thread == thread; });
	if(history_.GetCount() != n) SaveHistory();
}

void RecallStore::Push(const String& text, const String& thread)
{
	if(TrimBoth(text).IsEmpty()) return;
	StashEntry& e = stash_.Add();
	e.text = text;
	e.time = RecallNow();
	e.thread = thread;
	if(stash_.GetCount() > MAX_STASH) {
		stash_.Remove(0, stash_.GetCount() - MAX_STASH);
		SaveStash();
		return;
	}
	AppendLine(Path(STASH_FILE), StashLine(e));
}

bool RecallStore::Take(int i, StashEntry& entry)
{
	if(i < 0 || i >= stash_.GetCount()) return false;
	entry = stash_[i];
	Remove(i);
	return true;
}

bool RecallStore::Pop(StashEntry& entry)
{
	return Take(stash_.GetCount() - 1, entry);
}

void RecallStore::Remove(int i)
{
	if(i < 0 || i >= stash_.GetCount()) return;
	stash_.Remove(i);
	SaveStash();
}

void RecallStore::Touch(const String& key)
{
	if(key.IsEmpty()) return;
	Tuple<int, int64>& f = frecency_.GetAdd(key, MakeTuple(0, (int64)0));
	f.a++;
	f.b = RecallNow();
	AppendLine(Path(FRECENCY_FILE), FrecencyLine(key, f.a, f.b));
	if(frecency_.GetCount() > MAX_FRECENCY) {
		int oldest = 0;
		for(int i = 1; i < frecency_.GetCount(); i++)
			if(frecency_[i].b < frecency_[oldest].b) oldest = i;
		frecency_.Remove(oldest);
		SaveFrecency();
	}
}

int RecallStore::Uses(const String& key) const
{
	int i = frecency_.Find(key);
	return i >= 0 ? frecency_[i].a : 0;
}

double RecallStore::Score(const String& key, int64 now) const
{
	int i = frecency_.Find(key);
	if(i < 0) return 0;
	double days = max<int64>(0, now - frecency_[i].b) / 86400.0;
	return frecency_[i].a / (1 + days);
}

Vector<String> RecallStore::Top(const String& prefix, int max_count, int64 now) const
{
	Vector<int> order;
	for(int i = 0; i < frecency_.GetCount(); i++)
		if(frecency_.GetKey(i).StartsWith(prefix)) order.Add(i);
	StableSort(order, [&](int a, int b) {
		double sa = Score(frecency_.GetKey(a), now), sb = Score(frecency_.GetKey(b), now);
		return sa != sb ? sa > sb : frecency_[a].b > frecency_[b].b;
	});
	Vector<String> out;
	for(int i = 0; i < order.GetCount() && i < max_count; i++) out.Add(frecency_.GetKey(order[i]));
	return out;
}

RecallStore& Recall()
{
	static RecallStore store;
	static bool loaded = false;
	String folder = RecallFolder();
	if(!loaded || store.Folder() != folder) {
		store.Load(folder);
		loaded = true;
	}
	return store;
}

// ---- browsing ----

bool HistoryBrowse::Step(const Vector<PromptEntry>& list, int dir, const String& text, PromptEntry& out)
{
	if(back > 0 && text != shown) Reset(); // edited: the composer's text is the user's again
	if(back == 0 && !text.IsEmpty()) return false;
	int next = back + (dir < 0 ? 1 : -1);
	if(next < 0 || next > list.GetCount()) return false;
	back = next;
	out = next ? list[list.GetCount() - next] : PromptEntry();
	shown = out.text;
	return true;
}

// ---- texts ----

String RecallAge(int64 t, int64 now)
{
	int64 d = max<int64>(0, now - t);
	if(d < 60) return "just now";
	if(d < 3600) return AsString(d / 60) + "m ago";
	if(d < 86400) return AsString(d / 3600) + "h ago";
	if(d < 7 * 86400) return AsString(d / 86400) + "d ago";
	time_t tt = (time_t)t;
	struct tm a;
	if(!localtime_r(&tt, &a)) return String();
	return Format("%04d-%02d-%02d", a.tm_year + 1900, a.tm_mon + 1, a.tm_mday);
}

String StashPreview(const String& text, int cells)
{
	String first = text;
	int nl = first.Find('\n');
	if(nl >= 0) first.Trim(nl);
	WString w = ToUnicode(TrimBoth(first), CHARSET_UTF8);
	w.Replace("\t", " ");
	if(w.GetCount() > cells) w = w.Left(max(1, cells - 1)) + WString(0x2026, 1);
	return FromUnicode(w, CHARSET_UTF8);
}

int TextLines(const String& text)
{
	String t = TrimRight(text);
	int n = 1;
	for(char c : t) if(c == '\n') n++;
	return n;
}

PickerSpec StashPickerSpec(const Vector<StashEntry>& stash, int64 now)
{
	PickerSpec s;
	s.id = "stash";
	s.title = "Stash";
	for(int i = stash.GetCount() - 1; i >= 0; i--) {
		const StashEntry& e = stash[i];
		PickerItem& it = s.items.Add(PickerItem(StashPreview(e.text), RecallAge(e.time, now)));
		int lines = TextLines(e.text);
		if(lines > 1) it.shortcut = Format("~%d lines", lines);
		it.value = i;
	}
	s.hints << "restore" << "enter" << "delete" << "ctrl+d";
	s.actions.Add(PickerAction(K_CTRL_D, STASH_DELETE, "Press ctrl+d again to confirm"));
	return s;
}

PopupSpec StashPopupSpec(const Vector<StashEntry>& stash, int64 now)
{
	PopupSpec s;
	s.id = "stash";
	s.message = "Stashed drafts (Enter restores, ESC cancels):";
	for(int i = stash.GetCount() - 1; i >= 0; i--)
		s.rows.Add(StashPreview(stash[i].text) + "  (" + RecallAge(stash[i].time, now) + ")");
	s.tall = true;
	return s;
}

int StashPopupEntry(const Vector<StashEntry>& stash, int row)
{
	return row >= 0 && row < stash.GetCount() ? stash.GetCount() - 1 - row : -1;
}

String ModelRecallKey(const String& model)
{
	return "model:" + model;
}

void AddRecentSection(PickerSpec& spec, Function<String (const PickerItem&)> key, int max)
{
	RecallStore& store = Recall();
	int64 now = RecallNow();
	Vector<int> used;
	Vector<double> score;
	for(int i = 0; i < spec.items.GetCount(); i++) {
		String k = key(spec.items[i]);
		double s = k.GetCount() ? store.Score(k, now) : 0;
		if(s <= 0) continue;
		bool seen = false; // one copy per key
		for(int j : used) seen |= key(spec.items[j]) == k;
		if(seen) continue;
		used.Add(i);
		score.Add(s);
	}
	Vector<int> order;
	for(int i = 0; i < used.GetCount(); i++) order.Add(i);
	StableSort(order, [&](int a, int b) { return score[a] > score[b]; });
	Vector<PickerItem> recent;
	for(int i = 0; i < order.GetCount() && i < max; i++) {
		PickerItem it = spec.items[used[order[i]]];
		it.section = "Recent";
		it.browse = true;
		recent.Add(it);
	}
	if(recent.IsEmpty()) return;
	if(spec.focus >= 0) spec.focus += recent.GetCount();
	spec.items.Insert(0, pick(recent));
}

}

// ---- --test-recall ----

#include "Commands.h"

namespace Upp {

static bool RecallExpect(bool condition, const String& message)
{
	if(!condition)
		Cerr() << "FAIL: " << message << "\n";
	return condition;
}

static void RecallSetEnv(const char *name, const String& value)
{
#ifdef PLATFORM_POSIX
	setenv(name, ~value, 1);
#else
	_putenv_s(name, ~value);
#endif
}

static String Shape(const PickerSpec& spec, const String& query)
{
	String out;
	for(const PickerRow& r : PickerRows(spec, query))
		out << (r.IsItem() ? spec.items[r.item].label : r.heading.GetCount() ? "#" + r.heading : String("-")) << "|";
	return out;
}

bool RunRecallTests()
{
	bool ok = true;
	// A fake HOME: the files go to <home>/.sweagent, never to the real one.
	String home = AppendFileName(GetTempPath(), "sweagent_tui_recall_" + AsString(Random()) + AsString(Random()));
	RealizeDirectory(home);
	SetHomeDirectory(home);
	RecallSetEnv("SWEAGENT_SETTINGS", AppendFileName(home, ".sweagent/settings.yaml"));
	String folder = AppendFileName(home, ".sweagent");
	ok &= RecallExpect(RecallFolder() == folder && Recall().Folder() == folder, "the files are in the fake HOME: " + RecallFolder());
	if(!ok) return false;
	int64 now = 1797692040; // 2026-12-19 14:54:00 UTC
	SetRecallClock([&] { return now; });

	// 1. Prompt history: per thread, the same prompt twice in a row once, shell commands marked.
	RecallStore st;
	st.Load(folder);
	ok &= RecallExpect(st.Prompts("t1").IsEmpty() && st.Stash().IsEmpty() && st.Top("", 5, now).IsEmpty(),
	                   "no files: empty stores");
	st.AddPrompt("t1", "first", false);
	st.AddPrompt("t1", "second\nwith two lines", false);
	st.AddPrompt("t1", "second\nwith two lines", false);
	st.AddPrompt("t2", "other thread", false);
	st.AddPrompt("t1", "ls -l", true);
	st.AddPrompt("t1", "  ", false);
	Vector<PromptEntry> p = st.Prompts("t1");
	ok &= RecallExpect(p.GetCount() == 3 && p[0].text == "first" && p[2].shell && st.Prompts("t1", false).GetCount() == 2 &&
	                   st.Prompts("t2").GetCount() == 1, "history: three prompts of t1 (one shell), one of t2");
	RecallStore again;
	again.Load(folder);
	p = again.Prompts("t1");
	ok &= RecallExpect(p.GetCount() == 3 && p[1].text == "second\nwith two lines" && p[2].shell && !p[0].shell,
	                   "history: read back the same");
	// The limit: the last 50 of a thread are kept; the file is rewritten without the oldest.
	for(int i = 0; i < 60; i++) st.AddPrompt("t3", Format("prompt %d", i), false);
	p = st.Prompts("t3");
	ok &= RecallExpect(p.GetCount() == RecallStore::MAX_HISTORY && p[0].text == "prompt 10" && p.Top().text == "prompt 59",
	                   "history: 50 per thread");
	again.Load(folder);
	ok &= RecallExpect(again.Prompts("t3").GetCount() == 50 && again.Prompts("t1").GetCount() == 3, "history: 50 per thread on disk");
	st.ForgetThread("t3");
	again.Load(folder);
	ok &= RecallExpect(again.Prompts("t3").IsEmpty() && again.Prompts("t2").GetCount() == 1, "a deleted thread's prompts go");
	// Older or damaged files: a broken line and an empty text are dropped, unknown keys and a
	// missing "shell" load; the file heals.
	String hist = AppendFileName(folder, "prompt-history.jsonl");
	SaveFile(hist, "{\"thread\":\"t9\",\"text\":\"old\",\"extra\":1}\nnot json\n{\"thread\":\"t9\",\"text\":\"\"}\n"
	               "{\"thread\":\"t9\",\"text\":\"newer\",\"shell\":false}\n");
	again.Load(folder);
	p = again.Prompts("t9");
	ok &= RecallExpect(p.GetCount() == 2 && p[0].text == "old" && p[1].text == "newer" && !p[0].shell &&
	                   LoadFile(hist).Find("not json") < 0, "history: an older, damaged file loads and heals");

	// 2. Browsing: Up from the empty composer, older, older, the end; Down back to empty; an
	// edited text stops it; a non-empty draft is not replaced.
	Vector<PromptEntry> list = again.Prompts("t9");
	HistoryBrowse b;
	PromptEntry e;
	ok &= RecallExpect(b.Step(list, -1, "", e) && e.text == "newer" && b.Step(list, -1, "newer", e) && e.text == "old" &&
	                   !b.Step(list, -1, "old", e) && b.back == 2, "Up: newer, old, then no further");
	ok &= RecallExpect(b.Step(list, 1, "old", e) && e.text == "newer" && b.Step(list, 1, "newer", e) && e.text.IsEmpty() &&
	                   !b.Step(list, 1, "", e) && b.back == 0, "Down: newer, the empty composer, then no further");
	ok &= RecallExpect(!b.Step(list, -1, "my draft", e), "a draft is not replaced");
	ok &= RecallExpect(b.Step(list, -1, "", e) && !b.Step(list, -1, "newer, edited", e) && b.back == 0,
	                   "an edited prompt is the user's draft");
	ok &= RecallExpect(!b.Step(Vector<PromptEntry>(), -1, "", e), "no prompts: Up moves the caret");

	// 3. The stash: push, the newest pops first, take one, delete one, 50 at most, on disk.
	st.Push("draft one", "t1");
	now += 300;
	st.Push("draft two\nline 2\nline 3", "t1");
	now += 7200;
	st.Push("draft three", "t2");
	st.Push(" ", "t2");
	ok &= RecallExpect(st.Stash().GetCount() == 3 && st.Stash()[0].time == now - 7500, "stash: three drafts with their times");
	PickerSpec sp = StashPickerSpec(st.Stash(), now);
	ok &= RecallExpect(sp.title == "Stash" && sp.items.GetCount() == 3 && sp.items[0].label == "draft three" &&
	                   sp.items[0].detail == "just now" && sp.items[1].label == "draft two" &&
	                   sp.items[1].detail == "2h ago" && sp.items[1].shortcut == "~3 lines" && sp.items[2].detail == "2h ago" &&
	                   sp.items[0].value == 2 && sp.actions.GetCount() == 1 && sp.actions[0].key == K_CTRL_D &&
	                   sp.actions[0].code == STASH_DELETE && sp.actions[0].confirm.GetCount(),
	                   "stash picker: newest first, the age, ~3 lines, ctrl+d twice deletes");
	PopupSpec pp = StashPopupSpec(st.Stash(), now);
	ok &= RecallExpect(pp.rows.GetCount() == 3 && pp.rows[0] == "draft three  (just now)" && StashPopupEntry(st.Stash(), 0) == 2 &&
	                   StashPopupEntry(st.Stash(), 2) == 0 && StashPopupEntry(st.Stash(), 3) < 0,
	                   "stash popup: newest first, rows map to entries");
	again.Load(folder);
	ok &= RecallExpect(again.Stash().GetCount() == 3 && again.Stash()[1].text == "draft two\nline 2\nline 3" &&
	                   again.Stash()[1].thread == "t1", "stash on disk");
	StashEntry se;
	ok &= RecallExpect(st.Pop(se) && se.text == "draft three" && st.Take(0, se) && se.text == "draft one" &&
	                   st.Stash().GetCount() == 1, "pop the newest, take the oldest");
	st.Remove(0);
	again.Load(folder);
	ok &= RecallExpect(st.Stash().IsEmpty() && again.Stash().IsEmpty() && !st.Pop(se), "removed; empty on disk; nothing to pop");
	for(int i = 0; i < 55; i++) st.Push(Format("d%d", i), "t1");
	again.Load(folder);
	ok &= RecallExpect(st.Stash().GetCount() == 50 && st.Stash()[0].text == "d5" && again.Stash().GetCount() == 50 &&
	                   again.Stash()[0].text == "d5", "stash: the newest 50");

	// 4. Frecency: uses over days since the last one; Top ranks; a reload keeps the last line
	// of each key and rewrites the file compact.
	now = 1797692040;
	st.Touch("model:a");
	st.Touch("model:b"); st.Touch("model:b");
	st.Touch("command:x");
	ok &= RecallExpect(st.Uses("model:b") == 2 && st.Score("model:b", now) == 2 && st.Score("model:none", now) == 0,
	                   "frecency: two uses today score 2");
	ok &= RecallExpect(fabs(st.Score("model:b", now + 86400) - 1) < 1e-9, "a day later half of it");
	Vector<String> top = st.Top("model:", 5, now);
	ok &= RecallExpect(top.GetCount() == 2 && top[0] == "model:b" && top[1] == "model:a", "Top: b, then a");
	now += 10 * 86400;
	st.Touch("model:a");
	top = st.Top("model:", 1, now);
	ok &= RecallExpect(top.GetCount() == 1 && top[0] == "model:a", "a recent use beats older ones: " + (top.GetCount() ? top[0] : String()));
	String fpath = AppendFileName(folder, "frecency.jsonl");
	int lines_before = Split(LoadFile(fpath), '\n').GetCount();
	again.Load(folder);
	ok &= RecallExpect(lines_before == 5 && Split(LoadFile(fpath), '\n').GetCount() == 3 && again.Uses("model:a") == 2 &&
	                   again.Uses("model:b") == 2, "frecency on disk: 5 lines compact to 3 keys");
	SaveFile(fpath, LoadFile(fpath) + "garbage\n{\"key\":\"old:k\"}\n");
	again.Load(folder);
	ok &= RecallExpect(again.Uses("old:k") == 1 && LoadFile(fpath).Find("garbage") < 0, "an older line without count loads as one use");

	// 5. Texts.
	ok &= RecallExpect(RecallAge(now, now) == "just now" && RecallAge(now - 61, now) == "1m ago" &&
	                   RecallAge(now - 3 * 3600, now) == "3h ago" && RecallAge(now - 2 * 86400, now) == "2d ago" &&
	                   RecallAge(1797692040 - 8 * 86400, 1797692040) == "2026-12-11", "ages");
	ok &= RecallExpect(StashPreview("  hello\tworld \nmore") == "hello world" && StashPreview(String('x', 60), 10) ==
	                   "xxxxxxxxx\xe2\x80\xa6" && TextLines("a\nb\n") == 2 && TextLines("a") == 1, "preview and line count");

	// 6. The command table: Up/Down only in the Input pane; ctrl+s; ctrl+o in the thread.
	String old_theme = ActiveThemeName();
	SelectTheme("kilo");
	Theme kilo = ActiveTheme();
	ok &= RecallExpect(FindKeyCommand(K_UP, CW_INPUT, kilo) == CMD_HISTORY_PREV && FindKeyCommand(K_DOWN, CW_INPUT, kilo) == CMD_HISTORY_NEXT &&
	                   FindKeyCommand(K_UP, CW_HISTORY, kilo) < 0 && FindKeyCommand(K_UP, CW_LIST, kilo) < 0 &&
	                   FindKeyCommand(K_CTRL_S, CW_INPUT, kilo) == CMD_STASH && FindKeyCommand(K_CTRL_S, CW_HISTORY, kilo) < 0 &&
	                   FindKeyCommand(K_CTRL_O, CW_HISTORY, kilo) == CMD_STASH_LIST && FindKeyCommand(K_CTRL_O, CW_LIST, kilo) < 0 &&
	                   FindSlashCommand("/unstash") == CMD_STASH_POP && FindSlashCommand("/stashes") == CMD_STASH_LIST,
	                   "keys: up, down, ctrl+s, ctrl+o; /unstash, /stashes");

	// 7. Recent sections from Recall() (the fake HOME's store): the palette and the model picker.
	PickerSpec plain = CommandPaletteSpec(CW_THREAD, kilo, true);
	ok &= RecallExpect(Shape(plain, String()).StartsWith("#Thread|"), "no uses yet: no Recent section");
	NoteCommandUse(CMD_MODE);
	NoteCommandUse(CMD_MODE);
	NoteCommandUse(CMD_COMPACT);
	NoteCommandUse(CMD_PALETTE); // not listed: not counted
	NoteCommandUse(CMD_NEW_THREAD); // not in this view: not shown
	PickerSpec pal = CommandPaletteSpec(CW_THREAD, kilo, true);
	String shape = Shape(pal, String());
	ok &= RecallExpect(shape.StartsWith("#Recent|Cycle the agent mode|Compact the conversation|-|#Thread|Send|") &&
	                   Recall().Uses(CommandRecallKey(CMD_PALETTE)) == 0, "palette: Recent first: " + shape);
	ok &= RecallExpect(Shape(pal, "mode").StartsWith("#Agent|Cycle the agent mode|") && Shape(pal, "mode").Find("Recent") < 0,
	                   "typing hides the Recent copies: " + Shape(pal, "mode"));
	ok &= RecallExpect(Shape(CommandPaletteSpec(CW_THREAD, kilo), String()) == Shape(plain, String()),
	                   "without recent: the Task49 palette");
	PopupSpec models;
	models.id = "model";
	models.message = "Choose a OpenRouter model:";
	models.rows << "a/one" << "b/two*" << "c/three";
	PickerSpec mp;
	ok &= RecallExpect(PopupAsPicker(models, mp) && Shape(mp, String()) == "a/one|b/two|c/three|", "model picker without uses");
	SelectTheme("noctium");
	RunPopupOrPicker(models, [](const PopupSpec&) { PopupResult x; x.choice = 2; return x; });
	SelectTheme("kilo");
	ok &= RecallExpect(Recall().Uses(ModelRecallKey("c/three")) == 1, "a model chosen in a popup box counts");
	Recall().Touch(ModelRecallKey("b/two"));
	Recall().Touch(ModelRecallKey("b/two"));
	ok &= RecallExpect(PopupAsPicker(models, mp) && Shape(mp, String()) == "#Recent|b/two|c/three|-|a/one|b/two|c/three|" &&
	                   mp.items[0].current && mp.items[0].value == 1 && Shape(mp, "thr") == "c/three|",
	                   "model picker: Recent b/two (current), c/three: " + Shape(mp, String()));
	SelectTheme(old_theme);
	SetRecallClock(Function<int64 ()>());
	DeleteFolderDeep(home);
	if(ok) Cout() << "RECALL_TEST_PASS\n";
	return ok;
}

}
