#ifndef _SweAgentTui_ThemeEdit_h_
#define _SweAgentTui_ThemeEdit_h_
#include <CtrlLib/CtrlLib.h>
#include "Theme.h"

namespace Upp {

// The line scans of the readline cuts: the start of the line holding `pos`, and its end (the
// trailing '\n' excluded). ThemeEdit::ReadlineCut and the front page's prompt editor cut with
// exactly these, so both editors bound their lines identically.
inline int WLineStart(const WString& s, int pos) { int i = pos; while(i > 0 && s[i - 1] != '\n') i--; return i; }
inline int WLineEnd(const WString& s, int pos)   { int i = pos; while(i < s.GetCount() && s[i] != '\n') i++; return i; }

// The prompt editor both prompts share: the thread view's input pane (through TuiDocEdit) and
// the front page's prompt host a ThemeEdit, so they type, move and cut identically. All editing
// behaviour comes from U++'s DocEdit -- Enter adds a newline, the arrows/Home/End move,
// Backspace/Delete cut around the caret; what this base adds is only the readline line cuts
// Ctrl-U and Ctrl-K and the tab insertion the two prompts had duplicated.
class ThemeEdit : public DocEdit {
public:
	// Readline line cuts in the edit: U removes the text before the cursor on its line, K the
	// text after it (to the line end). Positions are wide chars, so Unicode stays whole.
	void ReadlineCut(bool before);
	// Insert a tab at the cursor, dropping any selection first.
	void InsertTab();
};

}

#endif