#ifndef _SweAgentTui_Markdown_h_
#define _SweAgentTui_Markdown_h_
#include <Core/Core.h>
namespace Upp {
// Textual terminal presentation; never opens links or executes code.
String RenderTuiMarkdown(const String& source, int columns);

// Styled presentation (themes whose markdown_literal flag is off): the markup is
// hidden and replaced by styles. Each line fits `columns` cells; spans name the
// style of a character range (characters, not cells) and an optional paper.
enum MdStyle {
	MD_TEXT, MD_HEADING, MD_BOLD, MD_ITALIC, MD_CODE, MD_LIST_MARKER, MD_QUOTE_BAR, MD_QUOTE_TEXT,
	MD_LINK_TEXT, MD_LINK_URL, MD_TABLE_BORDER, MD_TABLE_HEADER, MD_CODE_BLOCK, MD_DIFF_MARKER,
	MD_DIFF_ADD, MD_DIFF_DEL, MD_DIFF_ADD_BG, MD_DIFF_DEL_BG, MD_STYLE_COUNT
};
struct MdSpan : Moveable<MdSpan> {
	int from = 0, count = 0;
	int style = MD_TEXT;
	int paper = -1; // an MdStyle paper (MD_DIFF_ADD_BG, MD_DIFF_DEL_BG) or -1
};
struct MdLine : Moveable<MdLine> {
	WString        text;
	Vector<MdSpan> spans; // in order, not overlapping; unstyled text has no span
	MdLine() {}
	MdLine(const MdLine& o) : text(o.text), spans(clone(o.spans)) {}
	MdLine& operator=(const MdLine& o) { text = o.text; spans = clone(o.spans); return *this; }
};
Vector<MdLine> RenderTuiMarkdownStyled(const String& source, int columns);
// Golden form: each line with its spans as {style:text} or {style/paper:text};
// '{', '}' and '\' in the text are escaped with '\'.
String         DumpMarkdownStyled(const Vector<MdLine>& lines);
const char    *MdStyleName(int style);
}
#endif
