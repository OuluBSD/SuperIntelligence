#include "Markdown.h"
#include <TerminalCore/Cell.h>

namespace Upp {

static String SafeText(const String& text)
{
 String out;
 for(int i = 0; i < text.GetCount(); i++) {
  byte c = (byte)text[i];
  if(c == '\r') { if(i + 1 < text.GetCount() && text[i + 1] == '\n') continue; out.Cat('\n'); }
  else if(c == '\n') out.Cat('\n');
  else if(c == '\t') out << "    ";
  else if(c < 32 || c == 127) out.Cat('?');
  else out.Cat(c);
 }
 return out;
}

static int CellCount(const WString& text)
{
 int n = 0;
 for(int i = 0; i < text.GetCount(); i++) n += max(0, GetCharWidth(text[i]));
 return n;
}

static String InlineText(const String& s)
{
 String out;
 for(int i = 0; i < s.GetCount();) {
  if(s[i] == '`') {
   int end = s.Find('`', i + 1);
   if(end < 0) { out << s.Mid(i); break; }
   out << s.Mid(i, end - i + 1); i = end + 1; continue;
  }
  if(s[i] == '[') {
   int end = s.Find("](", i + 1);
   int close = end >= 0 ? s.Find(')', end + 2) : -1;
   if(end > i + 1 && close > end + 2) {
    out << s.Mid(i + 1, end - i - 1) << " <" << s.Mid(end + 2, close - end - 2) << ">";
    i = close + 1; continue;
   }
  }
  if(s.Mid(i, 2) == "**") {
   int end = s.Find("**", i + 2);
   if(end > i + 2) { out << '*' << s.Mid(i + 2, end - i - 2) << '*'; i = end + 2; continue; }
  }
  if(s[i] == '*') {
   int end = s.Find('*', i + 1);
   if(end > i + 1) { out << '_' << s.Mid(i + 1, end - i - 1) << '_'; i = end + 1; continue; }
  }
  out.Cat(s[i++]);
 }
 return out;
}

static void WrapLine(String& out, const String& text, int columns, const String& continuation = String(), bool hard = false)
{
 WString w = ToUnicode(text, CHARSET_UTF8);
 WString prefix = ToUnicode(continuation, CHARSET_UTF8);
 if(CellCount(prefix) >= columns) prefix.Clear();
 int pos = 0;
 bool first = true;
 if(w.IsEmpty()) { out.Cat('\n'); return; }
 while(pos < w.GetCount()) {
  int used = first ? 0 : CellCount(prefix);
  int start = pos, last_space = -1;
  if(!first) out << ToUtf8(prefix);
  while(pos < w.GetCount()) {
   int cw = max(0, GetCharWidth(w[pos]));
   if(used + cw > columns && pos > start) break;
   if(w[pos] == ' ') last_space = pos;
   used += cw; pos++;
  }
  int end = pos;
  if(!hard && pos < w.GetCount() && w[pos] == ' ') {
   while(pos < w.GetCount() && w[pos] == ' ') pos++;
  }
  else if(!hard && pos < w.GetCount() && last_space > start) {
   end = last_space;
   pos = last_space + 1;
   while(pos < w.GetCount() && w[pos] == ' ') pos++;
  }
  out << ToUtf8(~w + start, end - start) << '\n';
  first = false;
 }
}

static bool Fence(const String& line, int& count, String& suffix)
{
 int i = 0; while(i < line.GetCount() && i < 3 && line[i] == ' ') i++;
 int start = i; while(i < line.GetCount() && line[i] == '`') i++;
 count = i - start;
 if(count < 3) return false;
 suffix = TrimBoth(line.Mid(i));
 return true;
}

String RenderTuiMarkdown(const String& source, int columns)
{
 columns = max(2, columns);
 String safe = SafeText(source);
 Vector<String> lines;
 int start = 0;
 for(int i = 0; i < safe.GetCount(); i++) if(safe[i] == '\n') {
  lines.Add(safe.Mid(start, i - start)); start = i + 1;
 }
 if(start < safe.GetCount()) lines.Add(safe.Mid(start));
 bool trailing = safe.EndsWith("\n");
 String out;
 for(int i = 0; i < lines.GetCount(); i++) {
  String line = lines[i], suffix; int ticks = 0;
  if(Fence(line, ticks, suffix)) {
   int close = -1;
   for(int j = i + 1; j < lines.GetCount(); j++) {
    int n = 0; String tail;
    if(Fence(lines[j], n, tail) && n >= ticks && tail.IsEmpty()) { close = j; break; }
   }
   if(close < 0) {
    for(; i < lines.GetCount(); i++) WrapLine(out, lines[i], columns, String(), true);
    break;
   }
   WrapLine(out, suffix.IsEmpty() ? String("Code:") : String("Code (") + suffix + "):", columns);
   for(int j = i + 1; j < close; j++) WrapLine(out, "| " + lines[j], columns, "| ", true);
   i = close; continue;
  }
  int hashes = 0;
  while(hashes < line.GetCount() && hashes < 6 && line[hashes] == '#') hashes++;
  if(hashes && hashes < line.GetCount() && line[hashes] == ' ') {
   String title = InlineText(TrimBoth(line.Mid(hashes + 1)));
   WrapLine(out, title, columns);
   int n = min(columns, max(1, CellCount(ToUnicode(title, CHARSET_UTF8))));
   out << String(hashes == 1 ? '=' : '-', n) << '\n';
   continue;
  }
  if(line.GetCount() >= 2 && (line[0] == '-' || line[0] == '*' || line[0] == '+') && line[1] == ' ') {
   WrapLine(out, "- " + InlineText(line.Mid(2)), columns, "  ");
   continue;
  }
  int digits = 0;
  while(digits < line.GetCount() && line[digits] >= '0' && line[digits] <= '9') digits++;
  if(digits > 0 && digits + 1 < line.GetCount() &&
     (line[digits] == '.' || line[digits] == ')') && line[digits + 1] == ' ') {
   WrapLine(out, InlineText(line), columns, String(' ', digits + 2));
   continue;
  }
  WrapLine(out, InlineText(line), columns);
 }
 if(!trailing && out.EndsWith("\n")) out.Trim(out.GetCount() - 1);
 return out;
}
}

// ---- Styled presentation ----

namespace Upp {

namespace {

struct SChar : Moveable<SChar> {
	wchar c = ' ';
	int   style = MD_TEXT;
	int   paper = -1;
};

using SLine = Vector<SChar>;

void Put(SLine& out, const WString& s, int style, int paper = -1)
{
	for(wchar c : s) {
		SChar& x = out.Add();
		x.c = c; x.style = style; x.paper = paper;
	}
}

void Put(SLine& out, const char *s, int style, int paper = -1)
{
	Put(out, ToUnicode(s, CHARSET_UTF8), style, paper);
}

int Cells(const SLine& s, int from = 0, int to = -1)
{
	if(to < 0) to = s.GetCount();
	int n = 0;
	for(int i = from; i < to; i++) n += max(0, GetCharWidth(s[i].c));
	return n;
}

int Cells(const WString& s)
{
	int n = 0;
	for(wchar c : s) n += max(0, GetCharWidth(c));
	return n;
}

WString WTrimLeft(const WString& s)
{
	int i = 0;
	while(i < s.GetCount() && (s[i] == ' ' || s[i] == '\t')) i++;
	return s.Mid(i);
}

WString WTrim(const WString& s)
{
	WString t = WTrimLeft(s);
	int n = t.GetCount();
	while(n > 0 && (t[n - 1] == ' ' || t[n - 1] == '\t')) n--;
	return t.Left(n);
}

bool IsWordChar(wchar c) { return IsLetter(c) || IsDigit(c) || c == '_'; }

int FindW(const WString& s, const WString& what, int from)
{
	return s.Find(what, from);
}

// Inline markup of one line: `code`, **bold**, __bold__, *italic*, _italic_, [text](url).
void Inline(SLine& out, const WString& s, int base)
{
	for(int i = 0; i < s.GetCount();) {
		wchar c = s[i];
		if(c == '`') {
			int end = s.Find('`', i + 1);
			if(end > i + 1) {
				Put(out, s.Mid(i + 1, end - i - 1), MD_CODE);
				i = end + 1;
				continue;
			}
		}
		if(c == '[') {
			int mid = FindW(s, WString("]("), i + 1);
			int close = mid >= 0 ? s.Find(')', mid + 2) : -1;
			if(mid > i + 1 && close > mid + 2) {
				Put(out, s.Mid(i + 1, mid - i - 1), MD_LINK_TEXT);
				Put(out, WString(" (") + s.Mid(mid + 2, close - mid - 2) + WString(")"), MD_LINK_URL);
				i = close + 1;
				continue;
			}
		}
		if((c == '*' || c == '_') && i + 1 < s.GetCount() && s[i + 1] == c &&
		   (c == '*' || i == 0 || !IsWordChar(s[i - 1]))) {
			WString mark(c, 2);
			int end = FindW(s, mark, i + 2);
			if(end > i + 2 && s[i + 2] != ' ') {
				int inner = out.GetCount();
				Inline(out, s.Mid(i + 2, end - i - 2), MD_BOLD);
				for(int k = inner; k < out.GetCount(); k++)
					if(out[k].style == MD_TEXT || out[k].style == base) out[k].style = MD_BOLD;
				i = end + 2;
				continue;
			}
		}
		if((c == '*' || c == '_') && i + 1 < s.GetCount() && s[i + 1] != ' ' && s[i + 1] != c &&
		   (c == '*' || i == 0 || !IsWordChar(s[i - 1]))) {
			int end = s.Find(c, i + 1);
			while(end > 0 && c == '_' && end + 1 < s.GetCount() && IsWordChar(s[end + 1]))
				end = s.Find(c, end + 1);
			if(end > i + 1 && s[end - 1] != ' ') {
				Put(out, s.Mid(i + 1, end - i - 1), MD_ITALIC);
				i = end + 1;
				continue;
			}
		}
		SChar& x = out.Add();
		x.c = c; x.style = base;
		i++;
	}
}

// Word wrap (or hard wrap) to `columns` cells; continuation lines start with `cont`.
void Wrap(Vector<SLine>& out, const SLine& text, int columns, const SLine& first, const SLine& cont, bool hard = false)
{
	SLine prefix0 = clone(first), prefix = clone(cont);
	if(Cells(prefix0) >= columns) prefix0.Clear();
	if(Cells(prefix) >= columns) prefix.Clear();
	if(text.IsEmpty()) { out.Add(clone(prefix0)); return; }
	int pos = 0;
	bool first_line = true;
	while(pos < text.GetCount()) {
		SLine line = clone(first_line ? prefix0 : prefix);
		int used = Cells(line);
		int start = pos, last_space = -1;
		while(pos < text.GetCount()) {
			int cw = max(0, GetCharWidth(text[pos].c));
			if(used + cw > columns && pos > start) break;
			if(text[pos].c == ' ') last_space = pos;
			used += cw; pos++;
		}
		int end = pos;
		if(!hard && pos < text.GetCount() && text[pos].c == ' ') {
			while(pos < text.GetCount() && text[pos].c == ' ') pos++;
		}
		else if(!hard && pos < text.GetCount() && last_space > start) {
			end = last_space;
			pos = last_space + 1;
			while(pos < text.GetCount() && text[pos].c == ' ') pos++;
		}
		for(int i = start; i < end; i++) line.Add(text[i]);
		// No trailing blanks after a word wrap.
		while(!hard && line.GetCount() > Cells(first_line ? prefix0 : prefix) && line.Top().c == ' ' && line.Top().paper < 0)
			line.Drop();
		out.Add(pick(line));
		first_line = false;
	}
}

MdLine ToMdLine(const SLine& s)
{
	MdLine l;
	for(int i = 0; i < s.GetCount(); i++) {
		l.text.Cat(s[i].c);
		if(s[i].style == MD_TEXT && s[i].paper < 0)
			continue;
		if(l.spans.GetCount()) {
			MdSpan& last = l.spans.Top();
			if(last.from + last.count == i && last.style == s[i].style && last.paper == s[i].paper) {
				last.count++;
				continue;
			}
		}
		MdSpan& sp = l.spans.Add();
		sp.from = i; sp.count = 1; sp.style = s[i].style; sp.paper = s[i].paper;
	}
	return l;
}

bool FenceLine(const WString& line, int& count, WString& suffix)
{
	int i = 0; while(i < line.GetCount() && i < 3 && line[i] == ' ') i++;
	int start = i; while(i < line.GetCount() && line[i] == '`') i++;
	count = i - start;
	if(count < 3) return false;
	suffix = WTrim(line.Mid(i));
	return true;
}

bool IsTableRow(const WString& line)
{
	WString t = WTrim(line);
	return t.GetCount() >= 2 && t[0] == '|';
}

bool IsTableSeparator(const WString& line)
{
	WString t = WTrim(line);
	if(t.GetCount() < 3 || t[0] != '|') return false;
	bool dash = false;
	for(wchar c : t) {
		if(c == '-') dash = true;
		else if(c != '|' && c != ':' && c != ' ') return false;
	}
	return dash;
}

Vector<WString> TableCells(const WString& line)
{
	WString t = WTrim(line);
	if(t.GetCount() && t[0] == '|') t.Remove(0);
	if(t.GetCount() && t[t.GetCount() - 1] == '|') t.Trim(t.GetCount() - 1);
	Vector<WString> cells;
	WString cell;
	bool code = false;
	for(wchar c : t) {
		if(c == '`') code = !code;
		if(c == '|' && !code) { cells.Add(WTrim(cell)); cell.Clear(); }
		else cell.Cat(c);
	}
	cells.Add(WTrim(cell));
	return cells;
}

void Border(Vector<SLine>& out, const Vector<int>& widths, const char *left, const char *mid, const char *right)
{
	SLine l;
	Put(l, left, MD_TABLE_BORDER);
	for(int c = 0; c < widths.GetCount(); c++) {
		Put(l, WString(0x2500, widths[c]), MD_TABLE_BORDER);
		Put(l, c + 1 < widths.GetCount() ? mid : right, MD_TABLE_BORDER);
	}
	out.Add(pick(l));
}

// A Markdown table as a box-drawn grid across the whole width (columns share the
// spare width evenly), or false when it cannot fit.
bool Table(Vector<SLine>& out, const Vector<WString>& rows, int columns)
{
	Vector<Vector<SLine>> cells;
	int ncol = 0;
	for(int r = 0; r < rows.GetCount(); r++) {
		Vector<WString> texts = TableCells(rows[r]);
		Vector<SLine>& row = cells.Add();
		for(const WString& t : texts) Inline(row.Add(), t, r == 0 ? MD_TABLE_HEADER : MD_TEXT);
		ncol = max(ncol, row.GetCount());
	}
	int inner = columns - (ncol + 1);
	if(ncol == 0 || inner < ncol) return false;
	Vector<int> widths;
	widths.SetCount(ncol, 1);
	for(const Vector<SLine>& row : cells)
		for(int c = 0; c < row.GetCount(); c++) widths[c] = max(widths[c], Cells(row[c]));
	int sum = 0;
	for(int w : widths) sum += w;
	if(sum <= inner) {
		int extra = inner - sum;
		for(int c = 0; c < ncol; c++) widths[c] += extra / ncol + (c < extra % ncol ? 1 : 0);
	}
	else
		while(sum > inner) {
			int widest = 0;
			for(int c = 1; c < ncol; c++) if(widths[c] > widths[widest]) widest = c;
			if(widths[widest] <= 1) return false;
			widths[widest]--; sum--;
		}
	Border(out, widths, "┌", "┬", "┐");
	for(int r = 0; r < cells.GetCount(); r++) {
		Vector<Vector<SLine>> wrapped;
		int height = 1;
		for(int c = 0; c < ncol; c++) {
			Vector<SLine>& w = wrapped.Add();
			if(c < cells[r].GetCount()) Wrap(w, cells[r][c], widths[c], SLine(), SLine());
			height = max(height, w.GetCount());
		}
		for(int y = 0; y < height; y++) {
			SLine l;
			Put(l, "│", MD_TABLE_BORDER);
			for(int c = 0; c < ncol; c++) {
				int used = 0;
				if(y < wrapped[c].GetCount()) {
					used = Cells(wrapped[c][y]);
					l.Append(wrapped[c][y]);
				}
				Put(l, WString(' ', max(0, widths[c] - used)), MD_TEXT);
				Put(l, "│", MD_TABLE_BORDER);
			}
			out.Add(pick(l));
		}
		if(r == 0 && cells.GetCount() > 1) Border(out, widths, "├", "┼", "┤");
	}
	Border(out, widths, "└", "┴", "┘");
	return true;
}

// One line of a ```diff block: the +/- marker, the text and the line paper.
SLine DiffLine(const WString& line)
{
	SLine l;
	int sign = line.GetCount() ? line[0] : 0;
	bool header = line.StartsWith(WString("---")) || line.StartsWith(WString("+++"));
	if(sign == '-' || sign == '+') {
		int paper = sign == '-' ? MD_DIFF_DEL_BG : MD_DIFF_ADD_BG;
		int marker = header ? 3 : 1;
		Put(l, line.Left(marker), MD_DIFF_MARKER, paper);
		Put(l, line.Mid(marker), header || sign == '+' ? MD_DIFF_ADD : MD_DIFF_DEL, paper);
	}
	else
		Put(l, line, MD_TEXT);
	return l;
}

}

Vector<MdLine> RenderTuiMarkdownStyled(const String& source, int columns)
{
	columns = max(2, columns);
	Vector<WString> lines = Split(ToUnicode(SafeText(source), CHARSET_UTF8), '\n', false);
	if(lines.GetCount() && lines.Top().IsEmpty()) lines.Drop(); // a trailing newline ends the last line
	Vector<SLine> out;
	SLine none;
	for(int i = 0; i < lines.GetCount(); i++) {
		const WString& line = lines[i];
		WString suffix;
		int ticks = 0;
		if(FenceLine(line, ticks, suffix)) {
			// The fences are hidden; an unclosed fence (still streaming) runs to the end.
			int close = lines.GetCount();
			for(int j = i + 1; j < lines.GetCount(); j++) {
				int n = 0; WString tail;
				if(FenceLine(lines[j], n, tail) && n >= ticks && tail.IsEmpty()) { close = j; break; }
			}
			bool diff = suffix == WString("diff") || suffix == WString("patch");
			for(int j = i + 1; j < close; j++) {
				SLine code;
				if(diff) code = DiffLine(lines[j]);
				else Put(code, lines[j], MD_CODE_BLOCK);
				Wrap(out, code, columns, none, none, true);
			}
			i = close;
			continue;
		}
		if(IsTableRow(line) && i + 1 < lines.GetCount() && IsTableSeparator(lines[i + 1])) {
			Vector<WString> rows;
			rows.Add(line);
			int j = i + 2;
			for(; j < lines.GetCount() && IsTableRow(lines[j]); j++) rows.Add(lines[j]);
			if(Table(out, rows, columns)) { i = j - 1; continue; }
		}
		int hashes = 0;
		while(hashes < line.GetCount() && hashes < 6 && line[hashes] == '#') hashes++;
		if(hashes && hashes < line.GetCount() && line[hashes] == ' ') {
			SLine title;
			Inline(title, WTrim(line.Mid(hashes + 1)), MD_HEADING);
			Wrap(out, title, columns, none, none);
			continue;
		}
		int indent = 0;
		while(indent < line.GetCount() && line[indent] == ' ') indent++;
		WString body = line.Mid(indent);
		if(body.GetCount() >= 1 && body[0] == '>') {
			SLine bar, text;
			Put(bar, WString(' ', indent), MD_TEXT);
			Put(bar, "│", MD_QUOTE_BAR);
			Put(bar, " ", MD_TEXT);
			Inline(text, WTrimLeft(body.Mid(1)), MD_QUOTE_TEXT);
			Wrap(out, text, columns, bar, bar);
			continue;
		}
		if(body.GetCount() >= 2 && (body[0] == '-' || body[0] == '*' || body[0] == '+') && body[1] == ' ') {
			SLine marker, cont, text;
			Put(marker, WString(' ', indent), MD_TEXT);
			Put(marker, "- ", MD_LIST_MARKER);
			Put(cont, WString(' ', indent + 2), MD_TEXT);
			Inline(text, body.Mid(2), MD_TEXT);
			Wrap(out, text, columns, marker, cont);
			continue;
		}
		int digits = 0;
		while(digits < body.GetCount() && IsDigit(body[digits])) digits++;
		if(digits > 0 && digits + 1 < body.GetCount() && (body[digits] == '.' || body[digits] == ')') && body[digits + 1] == ' ') {
			SLine marker, cont, text;
			Put(marker, WString(' ', indent), MD_TEXT);
			Put(marker, body.Left(digits + 2), MD_LIST_MARKER);
			Put(cont, WString(' ', indent + digits + 2), MD_TEXT);
			Inline(text, body.Mid(digits + 2), MD_TEXT);
			Wrap(out, text, columns, marker, cont);
			continue;
		}
		bool rule = body.GetCount() >= 3;
		for(wchar c : body) if(c != '-' && c != '*' && c != '_') rule = false;
		if(rule) {
			SLine l;
			Put(l, WString(0x2500, columns), MD_TABLE_BORDER);
			out.Add(pick(l));
			continue;
		}
		SLine text;
		Inline(text, line, MD_TEXT);
		Wrap(out, text, columns, none, none);
	}
	Vector<MdLine> result;
	for(const SLine& l : out) result.Add(ToMdLine(l));
	return result;
}

const char *MdStyleName(int style)
{
	static const char *names[] = {
		"text", "heading", "bold", "italic", "code", "list", "quote-bar", "quote", "link", "url",
		"border", "th", "codeblock", "diff-mark", "diff-add", "diff-del", "add-bg", "del-bg"
	};
	return style >= 0 && style < MD_STYLE_COUNT ? names[style] : "?";
}

String DumpMarkdownStyled(const Vector<MdLine>& lines)
{
	String out;
	for(const MdLine& l : lines) {
		int s = 0;
		for(int i = 0; i < l.text.GetCount(); i++) {
			if(s < l.spans.GetCount() && l.spans[s].from == i) {
				out << '{' << MdStyleName(l.spans[s].style);
				if(l.spans[s].paper >= 0) out << '/' << MdStyleName(l.spans[s].paper);
				out << ':';
			}
			wchar c = l.text[i];
			if(c == '{' || c == '}' || c == '\\') out << '\\';
			out << ToUtf8(WString(c, 1));
			if(s < l.spans.GetCount() && l.spans[s].from + l.spans[s].count == i + 1) { out << '}'; s++; }
		}
		out << '\n';
	}
	return out;
}

}
