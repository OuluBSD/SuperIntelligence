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

// The qwen-code large-paste collapse. Ctrl-V arrives here from both routes -- a typed key and
// the TUI backend's bracketed paste (FinishPaste populates the clipboard and dispatches exactly
// one K_CTRL_V) -- so the decision to collapse lives in one place. Same clipboard chain as
// TextCtrl::Paste(), then either the verbatim insert or the placeholder token; same thresholds
// as qwen's InputPrompt.tsx (> PASTE_CHAR_LIMIT chars OR more than PASTE_LINE_LIMIT lines).
bool ThemeEdit::Key(dword key, int count)
{
	if(key == K_CTRL_V && IsEditable()) {
		DoPasteCollapsed();
		return true;
	}
	return DocEdit::Key(key, count);
}

void ThemeEdit::PrunePastes()
{
	// A token the user deleted by hand has no blob left to stand for; dropping it also frees
	// its " #id" suffix for reuse, the way qwen's freePlaceholderId does.
	String doc = Get();
	for(int i = paste_tokens_.GetCount() - 1; i >= 0; i--)
		if(doc.Find(paste_tokens_[i]) < 0) {
			paste_tokens_.Remove(i);
			paste_bodies_.Remove(i);
		}
}

void ThemeEdit::DoPasteCollapsed()
{
	WString w = ReadClipboardUnicodeText();
	if(w.IsEmpty())
		w = ReadClipboardText().ToWString();
	if(w.IsEmpty())
		w = GetPasteText().ToWString();
	if(w.IsEmpty())
		return;
	PrunePastes();
	bool large = w.GetCount() > PASTE_CHAR_LIMIT;
	if(!large) {
		int lines = 1;
		for(int i = 0; i < w.GetCount(); i++)
			if(w[i] == '\n')
				lines++;
		large = lines > PASTE_LINE_LIMIT;
	}
	String inserted;
	if(large) {
		// qwen's token form: "[Pasted Content N chars]", with " #id" only while another paste of
		// the very same length is still live, so the common single paste stays clean.
		String base = "[Pasted Content " + AsString(w.GetCount()) + " chars]";
		String token = base; // id 1
		for(int id = 2; ; id++) {
			bool taken = false;
			for(int i = 0; i < paste_tokens_.GetCount(); i++)
				if(paste_tokens_[i] == token) { taken = true; break; }
			if(!taken)
				break;
			token = base + " #" + AsString(id);
		}
		paste_tokens_.Add(token);
		paste_bodies_.Add(w);
		inserted = token;
	}
	RemoveSelection();
	int pos = (int)min<int64>(GetCursor(), GetLength());
	if(large)
		Insert(pos, inserted);
	else
		Insert(pos, w);
	SetCursor(pos + (large ? inserted.GetLength() : w.GetCount()));
	Action();
}

// The composer text with every live token replaced by its raw blob -- what the runtime gets at
// send time. Expanded text goes straight to the output and is never rescanned, so a blob that
// itself contains token-like text cannot loop.
String ThemeEdit::ExpandPastes()
{
	if(paste_tokens_.IsEmpty())
		return Get();
	String doc = Get();
	String out;
	int i = 0;
	while(i < doc.GetLength()) {
		int hit = -1;
		for(int k = 0; k < paste_tokens_.GetCount(); k++)
			if(doc.Mid(i).Find(paste_tokens_[k]) == 0) { hit = k; break; }
		if(hit >= 0) {
			out += paste_bodies_[hit].ToString();
			i += paste_tokens_[hit].GetLength();
		}
		else
			out.Cat(doc[i++]);
	}
	return out;
}

}