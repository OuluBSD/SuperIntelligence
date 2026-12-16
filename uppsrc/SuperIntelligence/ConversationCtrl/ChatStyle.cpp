#include "ConversationCtrl.h"

NAMESPACE_UPP

static const char *sLayoutId[] = { "pages", "bubbles", "log", "trace", "terminal" };
static const char *sLayoutLabel[] = { "Pages", "Bubbles", "Log", "Agent trace", "Terminal REPL" };

String ChatLayoutId(int layout)
{
	return layout >= 0 && layout < CHAT_LAYOUT_COUNT ? sLayoutId[layout] : sLayoutId[0];
}

String ChatLayoutLabel(int layout)
{
	return layout >= 0 && layout < CHAT_LAYOUT_COUNT ? sLayoutLabel[layout] : sLayoutLabel[0];
}

int FindChatLayout(const String& id)
{
	for(int i = 0; i < CHAT_LAYOUT_COUNT; i++)
		if(id == sLayoutId[i])
			return i;
	return CHAT_PAGES;
}

Color ChatStyle::Paper(const String& role) const
{
	return role == "user" ? paper_user : role == "tool" ? paper_tool : role == "system" ? paper_system
	                                                                                    : paper_assistant;
}

Color ChatStyle::Accent(const String& role) const
{
	return role == "user" ? accent_user : role == "tool" || role == "system" ? accent_tool : accent_assistant;
}

static Array<ChatStyle>& sStyles()
{
	static Array<ChatStyle> a;
	if(a.IsEmpty()) {
		// Classic: the look PersonalIntelligence has always had (system colors, light blue user pages).
		ChatStyle& c = a.Add();
		c.id = "classic";
		c.label = "Classic";
		c.background = SColorFace();
		c.paper_user = Color(238, 244, 255);
		c.paper_assistant = White();
		c.paper_tool = Color(246, 246, 240);
		c.paper_system = Color(250, 246, 232);
		c.accent_user = Color(60, 100, 190);
		c.accent_assistant = Color(60, 140, 60);
		c.accent_tool = Color(150, 110, 40);
		c.text = Black();
		c.header = Black();
		c.dim = Color(128, 128, 128);
		c.error = Color(170, 0, 0);
		c.warn = Color(150, 100, 0);
		c.code = Color(20, 40, 130);
		c.link = Color(0, 0, 200);
		c.border = Color(200, 200, 200);
		c.header_font = StdFont().Bold();
		c.margin = 6;
		c.gap = 8;
		c.radius = 0;

		// Flat: white page, soft grey bubbles, rounded corners.
		ChatStyle& f = a.Add();
		f = c;
		f.id = "flat";
		f.label = "Flat";
		f.background = White();
		f.paper_user = Color(222, 236, 255);
		f.paper_assistant = Color(242, 242, 242);
		f.paper_tool = Color(246, 243, 233);
		f.paper_system = Color(250, 246, 232);
		f.header = Color(90, 90, 90);
		f.border = Color(228, 228, 228);
		f.header_font = StdFont();
		f.margin = 8;
		f.gap = 10;
		f.radius = 10;

		// Dark.
		ChatStyle& d = a.Add();
		d = f;
		d.id = "dark";
		d.label = "Dark";
		d.background = Color(30, 31, 34);
		d.paper_user = Color(38, 56, 88);
		d.paper_assistant = Color(48, 50, 54);
		d.paper_tool = Color(44, 44, 36);
		d.paper_system = Color(52, 46, 34);
		d.accent_user = Color(120, 160, 240);
		d.accent_assistant = Color(120, 200, 120);
		d.accent_tool = Color(210, 170, 90);
		d.text = Color(222, 222, 222);
		d.header = Color(170, 170, 170);
		d.dim = Color(140, 140, 140);
		d.error = Color(240, 110, 110);
		d.warn = Color(230, 180, 90);
		d.code = Color(150, 190, 250);
		d.link = Color(120, 170, 250);
		d.border = Color(64, 66, 70);
	}
	return a;
}

int GetChatStyleCount()                { return sStyles().GetCount(); }
const ChatStyle& GetChatStyle(int i)   { return sStyles()[clamp(i, 0, GetChatStyleCount() - 1)]; }

const ChatStyle& FindChatStyle(const String& id)
{
	for(const ChatStyle& s : sStyles())
		if(s.id == id)
			return s;
	return sStyles()[0];
}

String QtfColor(Color c)
{
	return Format("(%d.%d.%d)", c.GetR(), c.GetG(), c.GetB());
}

// Markdown-ish text: ``` fences as code, # headings bold.
static String sTextQtf(const String& text, const ChatStyle& s, int max_lines = INT_MAX)
{
	String qtf;
	bool code = false;
	Vector<String> lines = Split(text, '\n', false);
	int n = 0;
	for(int i = 0; i < lines.GetCount() && n < max_lines; i++) {
		String ln = TrimRight(lines[i]);
		if(TrimLeft(ln).StartsWith("```")) {
			code = !code;
			String info = TrimBoth(TrimLeft(ln).Mid(3));
			if(code)
				qtf << "[1@" << QtfColor(s.dim) << " " << DeQtf(info.GetCount() ? "code: " + info : String("code")) << "]&";
			continue;
		}
		n++;
		if(code)
			qtf << "[C2@" << QtfColor(s.code) << " " << (ln.GetCount() ? DeQtf(ln) : String(" ")) << "]&";
		else if(ln.StartsWith("#")) {
			int k = 0;
			while(k < ln.GetCount() && ln[k] == '#')
				k++;
			qtf << "[* " << DeQtf(TrimLeft(ln.Mid(k))) << "]&";
		}
		else
			qtf << DeQtf(ln) << "&";
	}
	if(qtf.EndsWith("&"))
		qtf.Trim(qtf.GetCount() - 1);
	return qtf;
}

static String sToggle(int id, bool expanded, const String& label, const ChatStyle& s)
{
	return "[^toggle:" + AsString(id) + "^@" + QtfColor(s.link) + " " + (expanded ? "\xe2\x96\xbe " : "\xe2\x96\xb8 ")
	       + DeQtf(label) + "]";
}

String ChatMessageQtf(const ConversationMessage& m, const String& text, bool pending, const ChatStyle& s,
                      bool trace, bool expanded, bool summary, bool terminal)
{
	String ink = terminal ? "[C@" + QtfColor(s.text) + " " : "[@" + QtfColor(s.text) + " ";
	if(summary) {
		String first = TrimBoth(text);
		int nl = first.Find('\n');
		bool more = nl >= 0 || first.GetCount() > 160 || m.tool_calls.GetCount() || m.reasoning.GetCount();
		if(nl >= 0)
			first.Trim(nl);
		if(first.IsEmpty() && m.tool_calls.GetCount())
			first = "\xe2\x86\x92 " + m.tool_calls[0].name + "(" + TrimBoth(m.tool_calls[0].arguments) + ")";
		if(first.IsEmpty() && pending)
			first = "...";
		String role = m.role == "user" ? String("You") : m.role == "assistant" ? String("Assistant") : m.role;
		String q = ink + (more ? sToggle(m.id, false, "", s) : String("  ")) + " [*@" + QtfColor(s.Accent(m.role)) + " "
		           + DeQtf(role) + ":] " + DeQtf(first.Left(160)) + (first.GetCount() > 160 ? "..." : "");
		if(m.error.GetCount())
			q << " [@" << QtfColor(s.error) << " (error)]";
		return q + "]";
	}

	String qtf;
	if(trace && m.reasoning.GetCount()) {
		qtf << sToggle(m.id, expanded, Format("reasoning (%d characters)", m.reasoning.GetCount()), s) << "&";
		if(expanded)
			qtf << "[/@" << QtfColor(s.dim) << " " << sTextQtf(m.reasoning, s) << "]&";
	}
	String body;
	if(trace && m.role == "tool") {
		int lines = Split(text, '\n', false).GetCount();
		body = sTextQtf(text, s, expanded ? INT_MAX : 4);
		body = "[C@" + QtfColor(s.code) + " " + body + "]";
		if(lines > 4)
			body << "&" << sToggle(m.id, expanded, expanded ? "less" : Format("%d more lines", lines - 4), s);
	}
	else
		body = sTextQtf(text, s);
	qtf << body;
	for(const ToolCall& c : m.tool_calls) {       // every layout shows the calls; trace can expand long arguments
		String args = TrimBoth(c.arguments);
		if(!(trace && expanded) && args.GetCount() > 120)
			args = args.Left(120) + "...";
		if(qtf.GetCount())
			qtf << "&";
		qtf << "[C@" << QtfColor(s.accent_tool) << " \xe2\x86\x92 " << DeQtf(c.name) << "(" << DeQtf(args) << ")]";
	}
	if(m.tool_log.GetCount()) {
		String log;
		for(const String& l : Split(m.tool_log, '\n'))
			log << "[1@" << QtfColor(s.dim) << " tool: " << DeQtf(l) << "]&";
		qtf = log + qtf;
	}
	if(pending && text.IsEmpty() && m.tool_calls.IsEmpty())
		qtf << "[@" << QtfColor(s.dim) << " ...]";
	if(m.error.GetCount())
		qtf << "&[@" << QtfColor(s.error) << " Error: " << DeQtf(m.error) << "]";
	else if(m.finish == "length")
		qtf << "&[@" << QtfColor(s.warn) << " (cut off at the token limit)]";
	else if(m.finish == "stopped")
		qtf << "&[@" << QtfColor(s.dim) << " (stopped)]";
	return ink + qtf + "]";
}

String ChatMessageHeader(const Conversation& c, int id)
{
	const ConversationMessage& m = c.Get(id);
	String h = m.role == "user" ? String("You") : m.role == "assistant" ? String("Assistant")
	         : m.role == "tool" ? String("Tool result") : m.role;
	if(m.model.GetCount())
		h << " (" << m.model << ")";
	Vector<int> sib = c.GetSiblings(id);
	if(sib.GetCount() > 1)
		h << Format("   branch %d/%d", FindIndex(sib, id) + 1, sib.GetCount());
	if(m.visual >= 0 && m.visual < m.visuals.GetCount()) {
		const VisualVersion& v = m.visuals[m.visual];
		h << Format("   visual %d/%d: %s", m.visual + 1, m.visuals.GetCount(), v.kind);
		if(v.scope.GetCount() && v.scope != "message")
			h << " (" << v.scope << ")";
	}
	else if(m.visuals.GetCount())
		h << Format("   original (%d visual)", m.visuals.GetCount());
	return h;
}

bool EditTextDlg(const String& title, String& text)
{
	TopWindow dlg;
	dlg.Title(title).Sizeable().SetRect(0, 0, Zx(640), Zy(420));
	DocEdit edit;
	Button ok, cancel;
	ok.SetLabel("OK");
	cancel.SetLabel("Cancel");
	dlg.Add(edit.HSizePosZ(6, 6).VSizePosZ(6, 40));
	dlg.Add(ok.RightPosZ(92, 80).BottomPosZ(8, 24));
	dlg.Add(cancel.RightPosZ(6, 80).BottomPosZ(8, 24));
	ok.Ok() <<= dlg.Acceptor(IDOK);
	cancel.Cancel() <<= dlg.Rejector(IDCANCEL);
	edit <<= text.ToWString();
	edit.SetFocus();
	if(dlg.Execute() != IDOK)
		return false;
	text = ~edit;
	return true;
}

END_UPP_NAMESPACE
