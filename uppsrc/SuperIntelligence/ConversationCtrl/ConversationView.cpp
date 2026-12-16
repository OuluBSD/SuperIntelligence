#include "ConversationCtrl.h"

NAMESPACE_UPP

// ChatMessageView --------------------------------------------------------------------------------------

void ChatMessageView::RightDown(Point p, dword keyflags)
{
	SetFocus();
	MenuBar::Execute(WhenBar);
}

double ChatMessageView::SelectionHint() const
{
	return GetLength() > 0 ? (double)GetCursor() / GetLength() : 0;
}

int ChatMessageView::HeightFor(int cx) const
{
	Zoom z = GetRichTextStdScreenZoom();
	int m = Zx(margin);
	int dots = max(100, (cx - 2 * m) / z);
	return z * Get().GetHeight(Rect(0, 0, dots, INT_MAX)).y + 2 * m;
}

void ChatPages::Layout()
{
	if(views) {
		int w = max(Zx(100), GetTabWidth());
		for(int i = 0; i < GetCount() && i < views->GetCount(); i++) {
			ChatMessageView& v = (*views)[i];
			GetItem(i).Height(v.HeightFor(w) + Zy(4));
		}
	}
	PageCtrl::Layout();
}

// ChatFlow ---------------------------------------------------------------------------------------------

ChatFlow::ChatFlow()
{
	AddFrame(sb);
	sb.SetLine(Zy(24));
	sb.WhenScroll = [=] { Position(); Refresh(); };
}

static void sRoundRect(Draw& w, const Rect& r, int rad, Color c)
{
	rad = min(rad, min(r.Width(), r.Height()) / 2);
	if(rad <= 0) {
		w.DrawRect(r, c);
		return;
	}
	int d = 2 * rad;
	w.DrawRect(r.left + rad, r.top, r.Width() - d, r.Height(), c);
	w.DrawRect(r.left, r.top + rad, r.Width(), r.Height() - d, c);
	w.DrawEllipse(r.left, r.top, d, d, c);
	w.DrawEllipse(r.right - d, r.top, d, d, c);
	w.DrawEllipse(r.left, r.bottom - d, d, d, c);
	w.DrawEllipse(r.right - d, r.bottom - d, d, d, c);
}

void ChatFlow::Arrange()
{
	if(!views || !style)
		return;
	const ChatStyle& s = *style;
	int W = GetSize().cx;
	int gap = Zx(s.gap);
	int rad = Zx(s.radius);
	int inset = layout == CHAT_BUBBLES ? max(rad / 2, Zx(2)) : 0;
	int hh = (layout == CHAT_TERMINAL ? Monospace() : s.header_font).GetCy() + Zy(2);
	int y = gap;
	for(int i = 0; i < places.GetCount() && i < views->GetCount(); i++) {
		Place& p = places[i];
		ChatMessageView& v = (*views)[i];
		if(layout == CHAT_BUBBLES) {
			int maxw = max(Zx(120), W * 78 / 100);
			int bw = clamp(p.want + 2 * Zx(s.margin) + 2 * inset + Zx(8), Zx(80), maxw);
			int x = p.right ? W - gap - bw : gap;
			int hx = p.right ? W - gap - GetTextSize(p.header_text, s.header_font).cx : gap + Zx(4);
			p.header = Point(hx, y);
			y += hh;
			int bh = v.HeightFor(bw - 2 * inset) + 2 * inset;
			p.box = RectC(x, y, bw, bh);
			p.body = p.box.Deflated(inset);
			y = p.box.bottom + gap;
		}
		else if(layout == CHAT_LOG) {
			int bw = W - 2 * gap;
			int bh = v.HeightFor(bw);
			p.header = Null;
			p.box = RectC(gap, y, bw, bh);
			p.body = p.box;
			y = p.box.bottom + 1;
		}
		else if(layout == CHAT_TRACE) {
			int bar = Zx(4);
			p.header = Point(gap + bar + Zx(4), y);
			y += hh;
			int bw = W - 2 * gap;
			int bh = v.HeightFor(bw - bar - Zx(2));
			p.box = RectC(gap, y, bw, bh);
			p.body = Rect(p.box.left + bar + Zx(2), p.box.top, p.box.right, p.box.bottom);
			y = p.box.bottom + gap;
		}
		else {
			p.header = Point(gap, y);
			y += hh;
			int bw = W - 2 * gap;
			int bh = v.HeightFor(bw);
			p.box = RectC(gap, y, bw, bh);
			p.body = p.box;
			y = p.box.bottom + gap;
		}
	}
	sb.SetTotal(y);
	sb.SetPage(GetSize().cy);
	Position();
	Refresh();
}

void ChatFlow::Position()
{
	if(!views)
		return;
	int dy = sb.Get();
	for(int i = 0; i < places.GetCount() && i < views->GetCount(); i++)
		(*views)[i].SetRect(places[i].body.Offseted(0, -dy));
}

void ChatFlow::Layout()
{
	Arrange();
}

void ChatFlow::Paint(Draw& w)
{
	Size sz = GetSize();
	if(!style) {
		w.DrawRect(sz, SColorPaper());
		return;
	}
	const ChatStyle& s = *style;
	w.DrawRect(sz, s.background);
	int dy = sb.Get();
	for(const Place& p : places) {
		Rect box = p.box.Offseted(0, -dy);
		if(box.bottom < 0 - Zy(40) || box.top > sz.cy + Zy(40))
			continue;
		if(!IsNull(p.header))
			w.DrawText(p.header.x, p.header.y - dy, p.header_text,
			           layout == CHAT_TERMINAL ? Monospace() : s.header_font, s.header);
		if(layout == CHAT_BUBBLES)
			sRoundRect(w, box, Zx(s.radius), p.paper);
		else if(layout == CHAT_LOG)
			w.DrawRect(box.left, box.bottom, box.Width(), 1, s.border);
		else if(layout == CHAT_TRACE)
			w.DrawRect(box.left, box.top, Zx(4), box.Height(), p.accent);
		else
			w.DrawRect(box.left, box.bottom, box.Width(), 1, s.border);
	}
}

// ConversationView -------------------------------------------------------------------------------------

ConversationView::ConversationView()
{
	style = &GetChatStyle(0);
	pages.views = &views;
	flow.views = &views;
	flow.style = style;
	Add(pages.SizePos());
	Add(flow.SizePos());
	Add(empty.HSizePosZ(8, 8).TopPosZ(8, 40));
	empty.SetAlign(ALIGN_CENTER);
	flow.Hide();
}

void ConversationView::SetLayout(int l)
{
	layout = clamp(l, 0, CHAT_LAYOUT_COUNT - 1);
	flow.layout = layout;
	Rebuild(false);
}

void ConversationView::SetStyle(const ChatStyle& s)
{
	style = &s;
	flow.style = style;
	Rebuild(false);
}

ChatMessageView *ConversationView::FindView(int id)
{
	for(ChatMessageView& v : views)
		if(v.id == id)
			return &v;
	return nullptr;
}

String ConversationView::Qtf(int id) const
{
	const ConversationMessage& m = conv->Get(id);
	bool exp = expanded.Find(id) >= 0;
	String q = ChatMessageQtf(m, conv->ShownText(id), id == pending, *style, layout == CHAT_TRACE, exp,
	                          layout == CHAT_LOG && !exp, layout == CHAT_TERMINAL);
	if(layout == CHAT_LOG && exp)
		q = "[^toggle:" + AsString(id) + "^@" + QtfColor(style->link) + " \xe2\x96\xbe] " + q;
	return q;
}

void ConversationView::OnLink(int id, const String& link)
{
	if(!link.StartsWith("toggle:"))
		return;
	int i = expanded.Find(id);
	if(i >= 0)
		expanded.Remove(i);
	else
		expanded.Add(id);
	UpdateMessage(id);
}

// A bubble's wanted width: its longest line (code and long text take the maximum).
static int sWantedWidth(const ConversationMessage& m, String text)
{
	for(const ToolCall& c : m.tool_calls)
		text << "\n-> " << c.name << "(" << TrimBoth(c.arguments).Left(120) << ")";
	if(text.Find("```") >= 0)
		return INT_MAX / 4;
	int w = 0;
	Font f = StdFont().Height(StdFont().GetHeight() * 5 / 4);
	for(const String& ln : Split(text, '\n', false))
		w = max(w, GetTextSize(ln.ToWString(), f).cx);
	return max(w + Zx(12), Zx(40));
}

void ConversationView::Rebuild(bool scroll_end)
{
	int keep = pages.Get();
	pages.Clear();
	flow.places.Clear();
	views.Clear();
	bool any = conv && conv->messages.GetCount();
	empty.SetText(any ? String() : empty_text);
	empty.Show(!any && empty_text.GetCount());
	pages.Show(layout == CHAT_PAGES);
	flow.Show(layout != CHAT_PAGES);
	if(!any) {
		flow.Arrange();
		return;
	}
	for(int id : conv->GetPath()) {
		const ConversationMessage& m = conv->Get(id);
		ChatMessageView& v = views.Add();
		v.id = id;
		v.margin = style->margin;
		v.NoSb().NoHyperlinkDecoration().Margins(Zx(style->margin)).SetZoom(GetRichTextStdScreenZoom());
		v.Background(style->Paper(m.role));
		v.SetQTF(Qtf(id));
		v.WhenBar = [=](Bar& bar) { WhenBar(bar, id); };
		v.WhenWheel = [=](int z) { if(layout == CHAT_PAGES) pages.Wheel(z); else flow.Wheel(z); };
		v.WhenLink = [=](const String& l) { OnLink(id, l); };
		if(layout == CHAT_PAGES)
			pages.Add(v, ChatMessageHeader(*conv, id));
		else {
			flow.Add(v);
			ChatFlow::Place& p = flow.places.Add();
			p.header_text = ChatMessageHeader(*conv, id);
			p.paper = style->Paper(m.role);
			p.accent = style->Accent(m.role);
			p.right = m.role == "user";
			p.want = layout == CHAT_BUBBLES ? sWantedWidth(conv->Get(id), conv->ShownText(id)) : 0;
		}
	}
	if(layout == CHAT_PAGES) {
		pages.Layout();
		if(views.GetCount())
			pages.Set(scroll_end ? views.GetCount() - 1 : minmax(keep, 0, views.GetCount() - 1));
	}
	else {
		flow.Arrange();
		if(scroll_end)
			flow.ScrollEnd();
	}
}

void ConversationView::UpdateMessage(int id)
{
	ChatMessageView *v = FindView(id);
	if(!v || !conv || conv->Find(id) < 0)
		return;
	v->SetQTF(Qtf(id));
	if(layout == CHAT_PAGES) {
		pages.Layout();
		pages.Set(views.GetCount() - 1);
	}
	else {
		int i = FindIndex(conv->GetPath(), id);
		if(i >= 0 && i < flow.places.GetCount() && layout == CHAT_BUBBLES)
			flow.places[i].want = sWantedWidth(conv->Get(id), conv->ShownText(id));
		flow.Arrange();
		if(id == pending)
			flow.ScrollEnd();
	}
}

END_UPP_NAMESPACE
