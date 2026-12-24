#include "ThemeEdit.h"

namespace Upp {

void ThemeEdit::ReadlineCut(bool before)
{
	int cur = GetCursor();
	WString s; // the edit's text as wide chars, for the shared line scans
	for(int i = 0; i < GetLength(); i++)
		s.Cat((wchar)(*this)[i]);
	if(before) {
		int a = WLineStart(s, cur);
		if(a == cur) return;
		Remove(a, cur - a);
		SetCursor(a);
	}
	else {
		int e = WLineEnd(s, cur);
		if(e == cur) return;
		Remove(cur, e - cur);
		SetCursor(cur);
	}
}

void ThemeEdit::InsertTab()
{
	RemoveSelection();
	int pos = GetCursor();
	Insert(pos, "\t");
	SetCursor(pos + 1);
}

}