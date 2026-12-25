#include "Transcript.h"
#include <TerminalCore/Cell.h>

namespace Upp {

const ThemeRole& TranscriptRole(int style)
{
	const Theme& t = ActiveTheme();
	if(style >= TS_MD)
		switch(style - TS_MD) {
		case MD_HEADING:      return t.md_heading;
		case MD_BOLD:         return t.md_bold;
		case MD_ITALIC:       return t.md_italic;
		case MD_CODE:         return t.md_code;
		case MD_LIST_MARKER:  return t.md_list_marker;
		case MD_QUOTE_BAR:    return t.md_quote_bar;
		case MD_QUOTE_TEXT:   return t.md_quote_text;
		case MD_LINK_TEXT:    return t.md_link_text;
		case MD_LINK_URL:     return t.md_link_url;
		case MD_TABLE_BORDER: return t.md_table_border;
		case MD_TABLE_HEADER: return t.md_table_header;
		case MD_CODE_BLOCK:   return t.code_text;
		case MD_DIFF_MARKER:  return t.diff_marker;
		case MD_DIFF_ADD:     return t.diff_add_text;
		case MD_DIFF_DEL:     return t.diff_del_text;
		case MD_DIFF_ADD_BG:  return t.diff_add_bg;
		case MD_DIFF_DEL_BG:  return t.diff_del_bg;
		default:              return t.assistant_text;
		}
	switch(style) {
	case TS_USER_LABEL:      return t.user_label;
	case TS_ASSISTANT_LABEL: return t.assistant_label;
	case TS_ASSISTANT_TEXT:  return t.assistant_text;
	case TS_CODE:            return t.code_text;
	case TS_PANEL_BG:        return t.panel_bg;
	case TS_USER_BAR:        return t.user_bar;
	case TS_TOOL_BAR:        return t.tool_bar;
	case TS_MUTED:           return t.muted;
	case TS_THOUGHT_LABEL:   return t.thought_label;
	case TS_THOUGHT_OPEN:    return t.thought_open;
	case TS_THOUGHT_TEXT:    return t.thought_text;
	case TS_FOOTER_MODE:     return t.footer_mode;
	case TS_FOOTER_TEXT:     return t.footer_text;
	case TS_FOOTER_MUTED:    return t.footer_muted;
	case TS_TRANSCRIPT_BG:   return t.transcript_bg;
	case TS_DIVIDER:         return t.divider;
	default:                 return t.text;
	}
}

static int CellsOf(const WString& s)
{
	int n = 0;
	for(wchar c : s) n += max(0, GetCharWidth(c));
	return n;
}

static WString SafeLine(const String& text)
{
	WString w = ToUnicode(text, CHARSET_UTF8), out;
	for(wchar c : w) {
		if(c == '\t') out.Cat(WString(' ', 4));
		else if(c < 32 || c == 127) out.Cat('?');
		else out.Cat(c);
	}
	return out;
}

// Hard wrap to `columns` cells (tool output and commands keep their spacing).
static Vector<WString> HardWrap(const WString& line, int columns)
{
	Vector<WString> out;
	WString cur;
	int used = 0;
	for(wchar c : line) {
		int cw = max(0, GetCharWidth(c));
		if(used + cw > columns && cur.GetCount()) { out.Add(cur); cur.Clear(); used = 0; }
		cur.Cat(c); used += cw;
	}
	out.Add(cur);
	return out;
}

// Word wrap for plain text (reasoning, user messages).
static Vector<WString> WordWrap(const WString& line, int columns)
{
	Vector<WString> out;
	int pos = 0;
	if(line.IsEmpty()) { out.Add(WString()); return out; }
	while(pos < line.GetCount()) {
		int used = 0, start = pos, last_space = -1;
		while(pos < line.GetCount()) {
			int cw = max(0, GetCharWidth(line[pos]));
			if(used + cw > columns && pos > start) break;
			if(line[pos] == ' ') last_space = pos;
			used += cw; pos++;
		}
		int end = pos;
		if(pos < line.GetCount() && line[pos] == ' ')
			while(pos < line.GetCount() && line[pos] == ' ') pos++;
		else if(pos < line.GetCount() && last_space > start) {
			end = last_space;
			pos = last_space + 1;
			while(pos < line.GetCount() && line[pos] == ' ') pos++;
		}
		out.Add(line.Mid(start, end - start));
	}
	return out;
}

static StyledSpan Span(int from, int count, int style, int paper = -1)
{
	StyledSpan s;
	s.from = from; s.count = count; s.style = style; s.paper = paper;
	return s;
}

void TranscriptBuilder::Blank()
{
	lines.Add();
}

// A panel row: the bar at cell 2 and the text from cell 5; the panel paper starts at
// `fill_from` (3 for a user panel, whose bar sits on the transcript paper; 2 for a
// tool block, whose dark bar sits on the panel).
static StyledLine PanelRow(const WString& text, int bar_style, int fill_from, int right, int text_style = TS_TEXT)
{
	StyledLine l;
	l.text = WString("  ") + WString(0x2503, 1);
	if(text.GetCount()) l.text << WString("  ") << text;
	l.style = text_style;
	l.spans.Add(Span(2, 1, bar_style));
	l.fill_from = fill_from;
	l.fill_to = right;
	l.fill = TS_PANEL_BG;
	return l;
}

void TranscriptBuilder::UserPanel(const String& text, const String& time)
{
	lines.Add(PanelRow(WString(), TS_USER_BAR, 3, Right()));
	for(const String& raw : Split(text, '\n', false))
		for(const WString& w : WordWrap(SafeLine(raw), TextWidth(5)))
			lines.Add(PanelRow(w, TS_USER_BAR, 3, Right()));
	if(time.GetCount())
		lines.Add(PanelRow(SafeLine(time), TS_USER_BAR, 3, Right(), TS_MUTED));
	lines.Add(PanelRow(WString(), TS_USER_BAR, 3, Right()));
}

void TranscriptBuilder::Answer(const String& markdown)
{
	Vector<StyledLine> out;
	if(literal) {
		for(const String& raw : Split(markdown, '\n', false))
			for(const WString& w : WordWrap(SafeLine(raw), TextWidth(5))) {
				StyledLine& l = out.Add();
				l.text = WString(' ', 5) + w;
				l.style = TS_ASSISTANT_TEXT;
			}
	}
	else
		for(const MdLine& m : RenderTuiMarkdownStyled(markdown, TextWidth(5))) {
			StyledLine& l = out.Add();
			l.text = WString(' ', 5) + m.text;
			l.style = TS_ASSISTANT_TEXT;
			for(const MdSpan& s : m.spans)
				l.spans.Add(Span(s.from + 5, s.count, TS_MD + s.style, s.paper >= 0 ? TS_MD + s.paper : -1));
		}
	// No blank rows at the ends; the blocks around keep one blank row between them.
	auto blank = [](const WString& w) { for(wchar c : w) if(c != ' ') return false; return true; };
	while(out.GetCount() && blank(out.Top().text)) out.Drop();
	int first = 0;
	while(first < out.GetCount() && blank(out[first].text)) first++;
	for(int i = first; i < out.GetCount(); i++) lines.Add(out[i]);
}

void TranscriptBuilder::Thought(const String& key, const String& reasoning, const String& duration, bool open, bool streaming)
{
	open = open || !collapsible;
	StyledLine& h = lines.Add();
	String label = streaming ? String("Thinking") : "Thought" + (duration.GetCount() ? ": " + duration : String());
	h.text = WString(' ', 5) + ToUnicode((collapsible ? String(open ? "- " : "+ ") : String()) + label, CHARSET_UTF8);
	h.style = collapsible && open ? TS_THOUGHT_OPEN : TS_THOUGHT_LABEL;
	if(collapsible) h.toggle = key;
	if(!open || TrimBoth(reasoning).IsEmpty())
		return;
	lines.Add();
	Vector<String> paragraphs = Split(TrimBoth(reasoning), '\n', false);
	for(const String& raw : paragraphs)
		for(const WString& w : WordWrap(SafeLine(raw), TextWidth(7))) {
			StyledLine& l = lines.Add();
			l.text = WString(' ', 7) + w;
			l.style = TS_THOUGHT_TEXT;
		}
}

void TranscriptBuilder::ToolBlock(const String& key, const String& header, const String& output, bool has_result, bool open)
{
	open = open || !collapsible;
	int right = Right(), w = TextWidth(5);
	lines.Add(PanelRow(WString(), TS_TOOL_BAR, 2, right));
	for(const String& raw : Split(header, '\n', false))
		for(const WString& part : HardWrap(SafeLine(raw), w))
			lines.Add(PanelRow(part, TS_TOOL_BAR, 2, right));
	if(has_result) {
		Vector<String> out = Split(output, '\n', false);
		while(out.GetCount() && TrimBoth(out.Top()).IsEmpty()) out.Drop();
		if(out.GetCount()) {
			lines.Add(PanelRow(WString(), TS_TOOL_BAR, 2, right));
			bool fold = collapsible && out.GetCount() > TOOL_PREVIEW_LINES;
			int shown = fold && !open ? TOOL_PREVIEW_LINES : out.GetCount();
			for(int i = 0; i < shown; i++)
				for(const WString& part : HardWrap(SafeLine(out[i]), w))
					lines.Add(PanelRow(part, TS_TOOL_BAR, 2, right));
			if(fold) {
				if(!open) {
					StyledLine more = PanelRow(WString(0x2026, 1), TS_TOOL_BAR, 2, right);
					more.toggle = key;
					lines.Add(more);
				}
				lines.Add(PanelRow(WString(), TS_TOOL_BAR, 2, right));
				StyledLine click = PanelRow(WString(open ? "Click to collapse" : "Click to expand"), TS_TOOL_BAR, 2, right, TS_MUTED);
				click.toggle = key;
				lines.Add(click);
			}
		}
	}
	lines.Add(PanelRow(WString(), TS_TOOL_BAR, 2, right));
}

// The same folded block as ToolBlock, whose body is a FileEditDiff: the gutter carries the
// line number, deletes sit on the red paper, adds on the green one, context rows stay plain.
// The paper reaches the right edge like kilo's; a long source line wraps within its row.
void TranscriptBuilder::ToolBlockDiff(const String& key, const String& header, const Vector<FileDiffLine>& diff, bool open)
{
	open = open || !collapsible;
	int right = Right(), w = TextWidth(5);
	lines.Add(PanelRow(WString(), TS_TOOL_BAR, 2, right));
	for(const String& raw : Split(header, '\n', false))
		for(const WString& part : HardWrap(SafeLine(raw), w))
			lines.Add(PanelRow(part, TS_TOOL_BAR, 2, right));
	if(diff.GetCount()) {
		bool fold = collapsible && diff.GetCount() > TOOL_PREVIEW_LINES;
		int shown = fold && !open ? TOOL_PREVIEW_LINES : diff.GetCount();
		lines.Add(PanelRow(WString(), TS_TOOL_BAR, 2, right));
		for(int i = 0; i < shown; i++) {
			const FileDiffLine& d = diff[i];
			String num = d.number ? AsString(d.number) : String();
			while(num.GetLength() < 5)
				num = ' ' + num;
			char marker = d.kind == FD_DELETE ? '-' : d.kind == FD_ADD ? '+' : ' ';
			WString body = SafeLine(num);
			body << WString(' ', 1) << WString(marker, 1) << WString(' ', 1) << SafeLine(d.text);
			int need = right - 5 - CellsOf(body);
			if(need > 0)
				body << WString(' ', need);
			StyledLine l = PanelRow(body, TS_TOOL_BAR, 2, right);
			int n = CellsOf(body);
			if(d.kind == FD_CONTEXT) {
				l.spans.Add(Span(5, min(5, n), TS_MUTED, -1));
			}
			else {
				int bg = d.kind == FD_ADD ? TS_MD + MD_DIFF_ADD_BG : TS_MD + MD_DIFF_DEL_BG;
				l.spans.Add(Span(5, min(6, n), TS_MUTED, bg));
				l.spans.Add(Span(11, min(1, n - 11), d.kind == FD_ADD ? TS_MD + MD_DIFF_ADD : TS_MD + MD_DIFF_DEL, bg));
				if(n > 12)
					l.spans.Add(Span(12, n - 12, TS_TEXT, bg));
			}
			lines.Add(l);
		}
		if(fold) {
			if(!open) {
				StyledLine more = PanelRow(WString(0x2026, 1), TS_TOOL_BAR, 2, right);
				more.toggle = key;
				lines.Add(more);
			}
			lines.Add(PanelRow(WString(), TS_TOOL_BAR, 2, right));
			StyledLine click = PanelRow(WString(open ? "Click to collapse" : "Click to expand"), TS_TOOL_BAR, 2, right, TS_MUTED);
			click.toggle = key;
			lines.Add(click);
		}
	}
	lines.Add(PanelRow(WString(), TS_TOOL_BAR, 2, right));
}

void TranscriptBuilder::Footer(const String& mode, const String& model, const String& tail)
{
	StyledLine& l = lines.Add();
	WString m = SafeLine(mode), rest = SafeLine(" · " + model + (tail.GetCount() ? " · " + tail : String()));
	l.text = WString(' ', 5) + WString(0x25a3, 1) + WString("  ") + m + rest;
	l.style = TS_FOOTER_MUTED;
	l.spans.Add(Span(5, 1, TS_FOOTER_MODE));
	l.spans.Add(Span(8, m.GetCount(), TS_FOOTER_TEXT));
	// The rest of the row is clipped to the width.
	while(CellsOf(l.text) > Right() && l.text.GetCount()) l.text.Trim(l.text.GetCount() - 1);
}

void TranscriptBuilder::Error(const String& text)
{
	for(const String& raw : Split(text, '\n', false))
		for(const WString& w : WordWrap(SafeLine(raw), TextWidth(5))) {
			StyledLine& l = lines.Add();
			l.text = WString(' ', 5) + w;
			l.style = TS_TEXT;
		}
}

void TranscriptBuilder::Divider(const String& title)
{
	StyledLine& l = lines.Add();
	WString t = SafeLine(" " + title + " ");
	int total = max(0, Right() - 2), cells = CellsOf(t);
	int left = max(0, (total - cells) / 2), right = max(0, total - cells - left);
	l.text = WString(' ', 2) + WString(0x2500, left) + t + WString(0x2500, right);
	l.style = TS_DIVIDER;
}

String TranscriptBuilder::Text() const
{
	String out;
	for(int i = 0; i < lines.GetCount(); i++) {
		if(i) out << '\n';
		out << ToUtf8(lines[i].text);
	}
	return out;
}

String TranscriptBuilder::Dump() const
{
	String out;
	for(const StyledLine& l : lines) {
		String row = TrimRight(ToUtf8(l.text));
		out << row << (l.toggle.GetCount() ? "  <toggle " + l.toggle + ">" : String()) << '\n';
	}
	return out;
}

String ToolHeader(const String& name, const String& arguments)
{
	Value v = ParseJSON(arguments);
	if(name == "shell" && IsValueMap(v) && !IsNull(v["command"]))
		return "$ " + AsString(v["command"]);
	// The edit tools show their path alone: the block body is the diff of the change, so the
	// old and new texts in the header would only repeat it.
	if((name == "file_edit" || name == "edit" || name == "file_write" || name == "write") && IsValueMap(v)) {
		String path = AsString(v["path"]);
		if(path.IsEmpty())
			path = AsString(v["file"]);
		if(!path.IsEmpty())
			return "\xe2\x9a\x99 " + name + " [" + path + "]";
	}
	String args;
	if(IsValueMap(v)) {
		ValueMap m = v;
		for(int i = 0; i < m.GetCount(); i++) {
			if(args.GetCount()) args << ", ";
			String value = AsString(m.GetValue(i));
			if(value.GetCount() > 60) value = value.Left(57) + "...";
			args << AsString(m.GetKey(i)) << "=" << value;
		}
	}
	else
		args = arguments;
	return "\xe2\x9a\x99 " + name + (args.GetCount() ? " [" + args + "]" : String());
}

// Lines of a file's text, one per newline; a trailing newline does not add a phantom empty
// last line. Carriage returns go with the newline.
static Vector<String> DiffSourceLines(const String& s)
{
	Vector<String> out;
	if(s.IsEmpty())
		return out;
	int start = 0;
	for(int i = 0; i < s.GetLength(); i++)
		if(s[i] == '\n') {
			String line = s.Mid(start, i - start);
			if(line.EndsWith("\r"))
				line.Left(line.GetLength() - 1);
			out.Add(line);
			start = i + 1;
		}
	if(start < s.GetLength()) { // the text after the last newline is a line; nothing follows a final one
		String last = s.Mid(start);
		if(last.EndsWith("\r"))
			last.Left(last.GetLength() - 1);
		out.Add(last);
	}
	return out;
}

enum { DIFF_CONTEXT_LINES = 3 };

Vector<FileDiffLine> FileEditDiff(const String& name, const String& arguments, const String& workspace)
{
	Vector<FileDiffLine> out;
	if(name != "file_edit" && name != "edit" && name != "file_write" && name != "write")
		return out;
	Value v = ParseJSON(arguments);
	if(!IsValueMap(v))
		return out;
	String path = AsString(v["path"]);
	if(path.IsEmpty())
		path = AsString(v["file"]);
	if(path.IsEmpty())
		return out;
	String full = workspace.IsEmpty() || (path.GetCount() && path[0] == '/') ? path : AppendFileName(workspace, path);

	auto add = [&](const String& text, int number, int kind) {
		FileDiffLine l;
		l.text = text;
		l.number = number;
		l.kind = kind;
		out.Add(l);
	};

	String old_s = AsString(v["old_string"]);
	String new_s = AsString(v["new_string"]);
	if(!IsNull(v["content"]) || old_s.IsEmpty()) {
		// A full write or a creation: every line of the new content is an addition. The file
		// need not exist yet -- the write made it, and its content is the argument itself.
		String fresh = !IsNull(v["content"]) ? String(v["content"]) : new_s;
		Vector<String> lines = DiffSourceLines(fresh);
		for(int i = 0; i < lines.GetCount(); i++)
			add(lines[i], i + 1, FD_ADD);
		return out;
	}
	String current = LoadFile(full);
	if(current.IsVoid())
		return out; // unreadable target: the caller falls back to the plain tool output
	if(new_s.IsEmpty())
		return out; // a pure deletion has no trace left in the edited file to anchor on
	int pos = current.Find(new_s);
	if(pos < 0)
		return out; // the replacement text is gone from the file: nothing reliable to show
	// The edit ran before the result renders, so the file holds the new content; undoing the
	// replacement at its found spot rebuilds the old one -- the exact pair the backend wrote.
	Vector<String> olds = DiffSourceLines(current.Left(pos) + old_s + current.Mid(pos + new_s.GetLength()));
	Vector<String> news = DiffSourceLines(current);
	// One contiguous region differs; trim the equal lines around it so an inline replacement
	// shows whole lines and an append keeps its unchanged tail as context (kilo's view).
	int pre = 0;
	while(pre < min(olds.GetCount(), news.GetCount()) && olds[pre] == news[pre]) pre++;
	int suf = 0;
	while(suf < min(olds.GetCount(), news.GetCount()) - pre &&
	      olds[olds.GetCount() - 1 - suf] == news[news.GetCount() - 1 - suf])
		suf++;
	for(int i = max(0, pre - DIFF_CONTEXT_LINES); i < pre; i++)
		add(news[i], i + 1, FD_CONTEXT);
	for(int i = pre; i < olds.GetCount() - suf; i++)
		add(olds[i], i + 1, FD_DELETE);
	for(int i = pre; i < news.GetCount() - suf; i++)
		add(news[i], i + 1, FD_ADD);
	int after = news.GetCount() - suf;
	for(int i = after; i < min(news.GetCount(), after + DIFF_CONTEXT_LINES); i++)
		add(news[i], i + 1, FD_CONTEXT);
	return out;
}

String FormatDuration(int64 ms)
{
	if(ms < 0) ms = 0;
	if(ms < 1000) return AsString(ms) + "ms";
	if(ms < 60000) return AsString(ms / 1000) + "." + AsString(ms % 1000 / 100) + "s";
	return AsString(ms / 60000) + "m " + AsString(ms % 60000 / 1000) + "s";
}

String FormatMessageTime(Time t)
{
	if(IsNull(t)) return String();
	int h = t.hour % 12;
	return Format("%d:%02d %s", h ? h : 12, t.minute, t.hour < 12 ? "AM" : "PM");
}

void ScannerFrame(int tick, int *style, wchar *glyph)
{
	const int n = SCANNER_CELLS, period = 2 * (n - 1);
	int p = ((tick % period) + period) % period;
	int head = p < n ? p : period - p;
	int dir = p < n ? 1 : -1;
	if(p == 0) dir = 1;
	for(int i = 0; i < n; i++) { style[i] = 0; glyph[i] = 0x2b1d; } // ⬝
	style[head] = 1; glyph[head] = 0x25a0;                        // ■
	for(int k = 1; k <= 4; k++) {
		int at = head - dir * k;
		if(at >= 0 && at < n) { style[at] = 1 + k; glyph[at] = 0x25a0; }
	}
}

const ThemeRole& ScannerRole(int style)
{
	const Theme& t = ActiveTheme();
	switch(style) {
	case 1:  return t.scanner_head;
	case 2:  return t.scanner_tail1;
	case 3:  return t.scanner_tail2;
	case 4:  return t.scanner_tail3;
	case 5:  return t.scanner_tail4;
	default: return t.scanner_idle;
	}
}

// ---- --test-blocks ----

static bool BlockExpect(bool condition, const char *message)
{
	if(!condition)
		Cerr() << "FAIL: " << message << "\n";
	return condition;
}

static int CountRows(const String& dump, const char *text)
{
	int n = 0;
	for(const String& row : Split(dump, '\n', false))
		if(row.Find(text) >= 0) n++;
	return n;
}

bool RunBlockTests()
{
	bool ok = true;
	{
		// The compaction divider (153914.387): 44 + " Compaction " + 44 cells from cell 2 at 104 columns.
		TranscriptBuilder d;
		d.width = 104;
		d.Divider("Compaction");
		ok &= BlockExpect(d.lines.GetCount() == 1 && d.lines[0].style == TS_DIVIDER &&
		                  d.lines[0].text == WString(' ', 2) + WString(0x2500, 44) + WString(" Compaction ") + WString(0x2500, 44),
		                  "the compaction divider spans cells 2..101 with the title centered");
	}
	BlockStates states;
	ok &= BlockExpect(!states.IsOpen("tool:a"), "a block starts closed");
	states.Toggle("tool:a");
	ok &= BlockExpect(states.IsOpen("tool:a"), "toggle opens");
	states.Toggle("tool:a");
	ok &= BlockExpect(!states.IsOpen("tool:a") && states.GetCount() == 1, "toggle closes again");

	// Tool output: 14 lines fold to the first ten, "…" and "Click to expand".
	String output;
	for(int i = 1; i <= 14; i++) output << "line " << i << "\n";
	TranscriptBuilder closed;
	closed.width = 104;
	closed.ToolBlock("tool:c1", "$ seq 14", output, true, false);
	String c = closed.Dump();
	ok &= BlockExpect(CountRows(c, "line ") == 10 && c.Find("line 10\n") >= 0 && c.Find("line 11") < 0,
	                  "a closed tool block shows the first 10 output lines");
	ok &= BlockExpect(c.Find("\xe2\x80\xa6  <toggle tool:c1>") >= 0 && c.Find("Click to expand  <toggle tool:c1>") >= 0,
	                  "the cut ends with a toggle \xe2\x80\xa6 row and Click to expand");
	ok &= BlockExpect(closed.lines[0].fill_from == 2 && closed.lines[0].fill_to == 102 && closed.lines[1].text.StartsWith(WString("  \xe2\x94\x83  $ seq 14")),
	                  "the block is shaded from the bar to one cell before the scroll bar");
	TranscriptBuilder open;
	open.width = 104;
	open.ToolBlock("tool:c1", "$ seq 14", output, true, true);
	String o = open.Dump();
	ok &= BlockExpect(CountRows(o, "line ") == 14 && o.Find("Click to collapse  <toggle tool:c1>") >= 0 && o.Find("\xe2\x80\xa6") < 0,
	                  "an open tool block shows all lines and Click to collapse");
	TranscriptBuilder exact;
	exact.width = 104;
	String ten;
	for(int i = 1; i <= 10; i++) ten << "x" << i << "\n";
	exact.ToolBlock("tool:c2", "$ seq 10", ten, true, false);
	ok &= BlockExpect(CountRows(exact.Dump(), "toggle") == 0 && CountRows(exact.Dump(), " x") == 10,
	                  "ten lines or fewer are shown whole, without a toggle");
	TranscriptBuilder fixed;
	fixed.width = 104;
	fixed.collapsible = false;
	fixed.ToolBlock("tool:c1", "$ seq 14", output, true, false);
	ok &= BlockExpect(CountRows(fixed.Dump(), "line ") == 14 && CountRows(fixed.Dump(), "toggle") == 0,
	                  "without collapsible blocks the output is shown whole");
	TranscriptBuilder pending;
	pending.width = 104;
	pending.ToolBlock("tool:c3", "$ sleep 1", String(), false, false);
	ok &= BlockExpect(pending.lines.GetCount() == 3, "a running tool shows its command only");

	// Thought: closed, open, and open while streaming (the text grows, the state stays).
	TranscriptBuilder t1;
	t1.width = 104;
	t1.Thought("think:0", "First idea.", "1.2s", false, false);
	ok &= BlockExpect(t1.Dump() == "     + Thought: 1.2s  <toggle think:0>\n", "a closed Thought is one toggle row");
	BlockStates s;
	s.Toggle("think:0"); // opened while streaming
	TranscriptBuilder t2;
	t2.width = 104;
	t2.Thought("think:0", "First idea.", String(), s.IsOpen("think:0"), true);
	ok &= BlockExpect(t2.Dump() == "     - Thinking  <toggle think:0>\n\n       First idea.\n",
	                  "an open Thinking block shows the reasoning so far");
	TranscriptBuilder t3;
	t3.width = 104;
	t3.Thought("think:0", "First idea.\nSecond thought arrives.", String(), s.IsOpen("think:0"), true);
	ok &= BlockExpect(t3.Dump() == "     - Thinking  <toggle think:0>\n\n       First idea.\n       Second thought arrives.\n",
	                  "streamed reasoning appends while the block stays open");
	TranscriptBuilder t4;
	t4.width = 104;
	t4.Thought("think:0", "First idea.\nSecond thought arrives.", "1m 0s", s.IsOpen("think:0"), false);
	ok &= BlockExpect(t4.Dump().StartsWith("     - Thought: 1m 0s  <toggle think:0>\n\n       First idea.\n"),
	                  "the completed Thought keeps its open state");
	TranscriptBuilder narrow;
	narrow.width = 20;
	narrow.Thought("think:1", "alpha beta gamma delta", String(), true, false);
	ok &= BlockExpect(narrow.lines.GetCount() == 4 && narrow.lines[2].text == WString("       alpha beta") &&
	                  narrow.lines[3].text == WString("       gamma delta"), "reasoning wraps 7 cells in");

	// Panels, footers and the helpers.
	TranscriptBuilder u;
	u.width = 104;
	u.UserPanel("hello world!", "3:52 PM");
	ok &= BlockExpect(u.lines.GetCount() == 4 && u.lines[1].text == WString("  \xe2\x94\x83  hello world!") &&
	                  u.lines[2].style == TS_MUTED && u.lines[0].fill_from == 3 && u.lines[0].spans[0].style == TS_USER_BAR,
	                  "a user panel has a bar row, the text, the time and a bar row");
	u.Footer("Confirm", "fake/model", "1.9s");
	ok &= BlockExpect(u.lines.Top().text == WString("     \xe2\x96\xa3  Confirm \xc2\xb7 fake/model \xc2\xb7 1.9s"),
	                  "the footer names mode, model and duration");
	ok &= BlockExpect(ToolHeader("shell", "{\"command\":\"ls -l\"}") == "$ ls -l" &&
	                  ToolHeader("file_read", "{\"path\":\"a.txt\"}") == "\xe2\x9a\x99 file_read [path=a.txt]",
	                  "tool headers");
	ok &= BlockExpect(FormatDuration(779) == "779ms" && FormatDuration(1900) == "1.9s" && FormatDuration(21850) == "21.8s" &&
	                  FormatDuration(65000) == "1m 5s", "durations");
	ok &= BlockExpect(FormatMessageTime(Time(2026, 12, 19, 15, 52, 0)) == "3:52 PM" &&
	                  FormatMessageTime(Time(2026, 12, 19, 0, 5, 0)) == "12:05 AM", "message times");

	// The scanner: a head with a 4-cell tail, bouncing over 8 cells (period 14).
	int st[SCANNER_CELLS];
	wchar gl[SCANNER_CELLS];
	ScannerFrame(4, st, gl);
	ok &= BlockExpect(st[4] == 1 && st[3] == 2 && st[2] == 3 && st[1] == 4 && st[0] == 5 && st[5] == 0 &&
	                  gl[4] == 0x25a0 && gl[5] == 0x2b1d, "frame 4: head at 4, tail to the left");
	ScannerFrame(9, st, gl);
	ok &= BlockExpect(st[5] == 1 && st[6] == 2 && st[7] == 3 && st[4] == 0, "frame 9: moving back, tail to the right");
	int a[SCANNER_CELLS], b[SCANNER_CELLS];
	ScannerFrame(3, a, gl);
	ScannerFrame(3 + 14, b, gl);
	ok &= BlockExpect(memcmp(a, b, sizeof(a)) == 0, "the scanner repeats every 14 ticks");

	// The file-edit diff (kilo's "+ -" view): a replacement shows whole lines around the
	// change, an append keeps its unchanged head as context, a write adds every line.
	{
		String dir = AppendFileName(GetTempPath(), "sweagent_tui_diff_" + AsString(Random()) + AsString(Random()));
		RealizeDirectory(dir);
		// The file on disk is the edited one -- the tool ran before the transcript renders.
		SaveFile(AppendFileName(dir, "t.txt"), "alpha\nBETA\ngamma\n");
		SaveFile(AppendFileName(dir, "app.txt"), "one\ntwo\nthree\nfour\nfive\n");
		Vector<FileDiffLine> d = FileEditDiff("file_edit",
		                                      "{\"path\":\"t.txt\",\"old_string\":\"beta\",\"new_string\":\"BETA\"}", dir);
		ok &= BlockExpect(d.GetCount() == 4 && d[0].kind == FD_CONTEXT && d[0].number == 1 && d[0].text == "alpha" &&
		                  d[1].kind == FD_DELETE && d[1].number == 2 && d[1].text == "beta" &&
		                  d[2].kind == FD_ADD && d[2].number == 2 && d[2].text == "BETA" &&
		                  d[3].kind == FD_CONTEXT && d[3].number == 3 && d[3].text == "gamma",
		                  "a replacement diffs whole lines: context, delete, add, context");
		// The backend wrote the new content already, so re-splitting the appended file against
		// the reconstructed old one leaves the added tail as pure additions.
		SaveFile(AppendFileName(dir, "app.txt"), "one\ntwo\nthree\nfour\nfive\n");
		d = FileEditDiff("file_edit",
		                 "{\"path\":\"app.txt\",\"old_string\":\"three\",\"new_string\":\"three\\nfour\\nfive\"}", dir);
		ok &= BlockExpect(d.GetCount() == 5 && d[0].kind == FD_CONTEXT && d[0].number == 1 && d[0].text == "one" &&
		                  d[2].kind == FD_CONTEXT && d[2].number == 3 && d[2].text == "three" &&
		                  d[3].kind == FD_ADD && d[3].number == 4 && d[3].text == "four" &&
		                  d[4].kind == FD_ADD && d[4].number == 5 && d[4].text == "five",
		                  "an append keeps the unchanged head as context and numbers the tail as additions");
		d = FileEditDiff("file_write", "{\"path\":\"fresh.txt\",\"content\":\"x = 1\\ny = 2\\n\"}", dir);
		ok &= BlockExpect(d.GetCount() == 2 && d[0].kind == FD_ADD && d[0].number == 1 && d[0].text == "x = 1" &&
		                  d[1].kind == FD_ADD && d[1].number == 2 && d[1].text == "y = 2",
		                  "a full write adds every line, whether or not the file existed");
		d = FileEditDiff("edit", "{\"path\":\"created.txt\",\"new_string\":\"only line\"}", dir);
		ok &= BlockExpect(d.GetCount() == 1 && d[0].kind == FD_ADD && d[0].text == "only line",
		                  "a creation without old_string adds its single line");
		ok &= BlockExpect(FileEditDiff("shell", "{\"command\":\"ls\"}", dir).IsEmpty() &&
		                  FileEditDiff("file_read", "{\"path\":\"t.txt\"}", dir).IsEmpty(),
		                  "non-edit tools never diff");
		ok &= BlockExpect(FileEditDiff("file_edit", "{\"path\":\"ghost.txt\",\"old_string\":\"a\",\"new_string\":\"b\"}", dir).IsEmpty(),
		                  "an unreadable target falls back to the plain output");
		ok &= BlockExpect(FileEditDiff("file_edit",
		                              "{\"path\":\"t.txt\",\"old_string\":\"beta\",\"new_string\":\"NEVER-WRITTEN\"}", dir).IsEmpty(),
		                  "a replacement left no trace in the file: nothing to show");
		ok &= BlockExpect(ToolHeader("file_edit", "{\"path\":\"a.txt\",\"old_string\":\"x\",\"new_string\":\"yy\"}") ==
		                  "\xe2\x9a\x99 file_edit [a.txt]", "the edit header shows the path alone");

		// The painted block: gutter, markers, papers; more than ten lines fold like any tool.
		Vector<FileDiffLine> big;
		for(int i = 1; i <= 14; i++) {
			FileDiffLine l;
			l.text = "L" + AsString(i);
			l.number = i;
			l.kind = i % 3 ? FD_ADD : FD_DELETE;
			big.Add(l);
		}
		TranscriptBuilder db;
		db.width = 104;
		db.ToolBlockDiff("tool:d1", "\xe2\x9a\x99 file_edit [big.txt]", big, false);
		String dd = db.Dump();
		// Structure when closed: top blank, header, blank, ten body rows, "...", blank, click, bottom blank.
		ok &= BlockExpect(db.lines.GetCount() == 17 && CountRows(dd, "<toggle tool:d1>") == 2 &&
		                  dd.Find("Click to expand") >= 0 && dd.Find("L10") >= 0 && dd.Find("L11") < 0,
		                  "a fourteen-line diff folds to ten with the usual toggles");
		const StyledLine& row = db.lines[3]; // top blank, header, blank -- then the first body row
		// Spans: the panel bar, then number+gutter, the marker, and the rest of the row -- all
		// but the bar sit on the green paper.
		ok &= BlockExpect(row.text.StartsWith(WString("  \xe2\x94\x83      1 + L1")) &&
		                  row.spans.GetCount() == 4 && row.spans[0].style == TS_TOOL_BAR &&
		                  row.spans[1].paper == TS_MD + MD_DIFF_ADD_BG && row.spans[1].style == TS_MUTED &&
		                  row.spans[2].style == TS_MD + MD_DIFF_ADD && row.spans[2].paper == TS_MD + MD_DIFF_ADD_BG &&
		                  row.spans[3].paper == TS_MD + MD_DIFF_ADD_BG,
		                  "an added row carries its number, the green marker and the green paper");
		bool del_painted = false;
		for(int i = 3; i < db.lines.GetCount(); i++)
			if(db.lines[i].spans.GetCount() == 4 && db.lines[i].spans[1].paper == TS_MD + MD_DIFF_DEL_BG)
				del_painted = true;
		ok &= BlockExpect(del_painted, "a deleted row sits on the red paper");
		TranscriptBuilder dfull;
		dfull.width = 104;
		dfull.collapsible = false;
		dfull.ToolBlockDiff("tool:d2", "\xe2\x9a\x99 file_edit [big.txt]", big, true);
		ok &= BlockExpect(dfull.lines.GetCount() == 18 && CountRows(dfull.Dump(), "toggle") == 0,
		                  "without collapsible blocks the diff is shown whole");
	}
	if(ok)
		Cout() << "BLOCK_TEST_PASS\n";
	return ok;
}

}
