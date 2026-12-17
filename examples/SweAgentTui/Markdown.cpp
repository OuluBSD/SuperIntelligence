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
