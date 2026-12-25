#ifndef _SweAgentTui_Transcript_h_
#define _SweAgentTui_Transcript_h_
#include <Core/Core.h>
#include "Markdown.h"
#include "Theme.h"

namespace Upp {

// Transcript styles: each names a theme role. The first five are the literal
// (noctium) paragraph styles; TS_MD + MdStyle are the styled Markdown roles.
enum TranscriptStyle {
	TS_TEXT, TS_USER_LABEL, TS_ASSISTANT_LABEL, TS_ASSISTANT_TEXT, TS_CODE,
	TS_PANEL_BG, TS_USER_BAR, TS_TOOL_BAR, TS_MUTED, TS_THOUGHT_LABEL, TS_THOUGHT_OPEN, TS_THOUGHT_TEXT,
	TS_FOOTER_MODE, TS_FOOTER_TEXT, TS_FOOTER_MUTED, TS_TRANSCRIPT_BG, TS_DIVIDER,
	TS_MD = 100,
};
const ThemeRole& TranscriptRole(int style);

struct StyledSpan : Moveable<StyledSpan> {
	int from = 0, count = 0; // characters of the line
	int style = TS_TEXT;
	int paper = -1;          // a style whose color is the paper, or -1
};

// One transcript row as shown (already wrapped to the transcript width).
struct StyledLine : Moveable<StyledLine> {
	WString            text;
	int                style = TS_TEXT; // the ink of characters without a span
	Vector<StyledSpan> spans;
	int                fill_from = -1, fill_to = -1; // cells painted with `fill` as paper
	int                fill = -1;
	String             toggle;          // a click (or the toggle key) here opens/closes this block

	StyledLine() {}
	StyledLine(const StyledLine& o) : text(o.text), style(o.style), spans(clone(o.spans)), fill_from(o.fill_from),
	                                  fill_to(o.fill_to), fill(o.fill), toggle(o.toggle) {}
	StyledLine& operator=(const StyledLine& o) { StyledLine c(o); text = c.text; style = c.style; spans = pick(c.spans);
	                                             fill_from = c.fill_from; fill_to = c.fill_to; fill = c.fill; toggle = c.toggle; return *this; }
};

// The open/closed state of collapsible blocks (Thought, tool output), by a key that
// stays the same while a block streams and after its turn completes.
class BlockStates {
	VectorMap<String, bool> open_;
public:
	bool IsOpen(const String& key) const { int i = open_.Find(key); return i >= 0 && open_[i]; }
	bool Has(const String& key) const { return open_.Find(key) >= 0; }
	void Set(const String& key, bool open) { open_.GetAdd(key) = open; }
	void Toggle(const String& key) { Set(key, !IsOpen(key)); }
	int  GetCount() const { return open_.GetCount(); }
};

enum { TOOL_PREVIEW_LINES = 10 };

// One line of a file-edit diff shown inside a tool block (kilo's "+ -" view): the source
// line without its marker, the line number to print in the gutter (0 = none) and the kind.
enum FileDiffKind { FD_CONTEXT, FD_DELETE, FD_ADD };
struct FileDiffLine : Moveable<FileDiffLine> {
	String text;
	int number = 0;
	int kind = FD_CONTEXT;
};

// The diff of a file_edit/file_write tool call, computed from its arguments and the file as
// it is on disk now (the edit has run by the time the result renders). A replacement shows
// three context lines above and below, the old lines as deletes and the new as adds; a full
// write or a creation shows every line as an add. Empty when the call is no edit tool, the
// file cannot be read or the replaced text cannot be found -- the caller then shows the
// plain tool output instead.
Vector<FileDiffLine> FileEditDiff(const String& name, const String& arguments, const String& workspace);

// Builds the styled transcript (themes with message_panels): user panels with a left
// bar, Markdown answers indented 5 cells, Thought and tool blocks, assistant footers.
struct TranscriptBuilder {
	Vector<StyledLine> lines;
	int  width = 80;              // transcript width in cells
	bool collapsible = true;      // theme flag collapsible_blocks: blocks fold
	bool literal = false;         // theme flag markdown_literal: answers as typed

	int  Right() const { return max(8, width - 2); } // the fill ends one cell before the scroll bar
	int  TextWidth(int left) const { return max(2, Right() - left); }

	void Blank();
	void UserPanel(const String& text, const String& time = String());
	void Answer(const String& markdown);
	// "+ Thought: 1.2s" (closed) / "- Thought: 1.2s" and the reasoning (open). While
	// `streaming` the label is "Thinking" and the text grows with each delta.
	void Thought(const String& key, const String& reasoning, const String& duration, bool open, bool streaming);
	// A shaded block: "$ command" (or "⚙ tool args"), the output; more than
	// TOOL_PREVIEW_LINES output lines fold to the first ten, "…" and "Click to expand".
	void ToolBlock(const String& key, const String& header, const String& output, bool has_result, bool open);
	// The same block whose body is a FileEditDiff: deletes on a red paper, adds on green,
	// context rows plain, each with its line number in the gutter (kilo's diff view).
	void ToolBlockDiff(const String& key, const String& header, const Vector<FileDiffLine>& diff, bool open);
	// "▣  Mode · model · 1.9s" or "· interrupted"; no third part while the turn runs.
	void Footer(const String& mode, const String& model, const String& tail);
	void Error(const String& text);
	// "──── Compaction ────": a rule from cell 2 to the right edge with the title centered.
	void Divider(const String& title);

	String Text() const;  // the rows joined with '\n'
	// The rows as plain text with markers for tests: "<" toggle ">" at the end of toggle rows.
	String Dump() const;
};

// The shell command of a tool call ("$ ls"), or "⚙ name args" for other tools.
String ToolHeader(const String& name, const String& arguments);
// Kilo-like durations: 779ms, 1.9s, 21.8s, 1m 5s.
String FormatDuration(int64 ms);
// "3:52 PM".
String FormatMessageTime(Time t);

// The working scanner (8 cells): a bright head with a four-cell fading tail that
// moves back and forth. `tick` is the animation step (the UI timer, or the fake
// clock in replays); styles are 0 = idle, 1 = head, 2..5 = tail1..tail4.
enum { SCANNER_CELLS = 8 };
void   ScannerFrame(int tick, int *style, wchar *glyph);
const ThemeRole& ScannerRole(int style);

bool RunBlockTests();

}

#endif
