#include <SuperIntelligence/ConversationCtrl/ConversationCtrl.h>

NAMESPACE_UPP

AgentDashboardCtrl::AgentPane::AgentPane()
{
	Add(view);
	view.SetLayout(CHAT_TRACE);
}

void AgentDashboardCtrl::AgentPane::SetData(const String& name, const String& status,
	                                         const Conversation& snapshot)
{
	String text = name.IsEmpty() ? id : name;
	if(status.GetCount())
		text << " | " << status;
	label = text;
	conversation = snapshot;
	view.SetConversation(&conversation);
	view.SetLayout(CHAT_TRACE);
	view.Rebuild();
	Refresh();
}

void AgentDashboardCtrl::AgentPane::Layout()
{
	Size sz = GetSize();
	int header_height = Zy(28);
	view.SetRect(0, header_height, sz.cx, max(0, sz.cy - header_height));
}

void AgentDashboardCtrl::AgentPane::Paint(Draw& draw)
{
	int header_height = Zy(28);
	draw.DrawRect(0, 0, GetSize().cx, header_height, SColorFace());
	draw.DrawText(Zx(8), Zy(4), label, StdFont().Bold(), SColorText());
}

AgentDashboardCtrl::AgentDashboardCtrl()
{
	Add(empty.SizePos());
	empty.SetLabel("No active agents");
	empty.SetAlign(ALIGN_CENTER);
	Add(scroll.RightPos(0, Zx(14)).VSizePos());
	scroll.SetLine(Zy(80));
	scroll.WhenScroll = [=] { PositionAgents(); };
	SetFrame(BlackFrame());
	Layout();
}

AgentDashboardCtrl::~AgentDashboardCtrl()
{
	alive->store(false);
}

int AgentDashboardCtrl::FindAgent(const String& id) const
{
	for(int i = 0; i < agents.GetCount(); i++)
		if(agents[i].id == id)
			return i;
	return -1;
}

bool AgentDashboardCtrl::SetAgent(const String& id, const String& name, const String& status,
	                              const Conversation& snapshot)
{
	if(id.IsEmpty())
		return false;
	int i = FindAgent(id);
	if(i < 0) {
		i = agents.GetCount();
		agents.Add();
		agents[i].id = id;
		Add(agents[i]);
	}
	agents[i].SetData(name, status, snapshot);
	empty.Hide();
	Layout();
	return true;
}

bool AgentDashboardCtrl::RemoveAgent(const String& id)
{
	int i = FindAgent(id);
	if(i < 0)
		return false;
	RemoveChild(&agents[i]);
	agents.Remove(i);
	if(agents.IsEmpty())
		empty.Show();
	Layout();
	return true;
}

void AgentDashboardCtrl::ClearAgents()
{
	for(int i = agents.GetCount() - 1; i >= 0; i--)
		RemoveChild(&agents[i]);
	agents.Clear();
	empty.Show();
	Layout();
}

void AgentDashboardCtrl::PostAgentUpdate(String id, String name, String status, Conversation snapshot)
{
	auto guard = alive;
	PostCallback([=] {
		if(guard->load())
			SetAgent(id, name, status, snapshot);
	});
}

const Conversation *AgentDashboardCtrl::GetConversation(const String& id) const
{
	int i = FindAgent(id);
	return i < 0 ? nullptr : &agents[i].conversation;
}

ConversationView *AgentDashboardCtrl::GetView(const String& id)
{
	int i = FindAgent(id);
	return i < 0 ? nullptr : &agents[i].view;
}

String AgentDashboardCtrl::GetAgentLabel(const String& id) const
{
	int i = FindAgent(id);
	return i < 0 ? String() : agents[i].label;
}

void AgentDashboardCtrl::Layout()
{
	Size sz = GetSize();
	empty.SetRect(GetSize());
	if(agents.IsEmpty()) {
		scroll.Hide();
		scroll.SetTotal(0);
		scroll.SetPage(sz.cy);
		return;
	}

	gap = Zx(8);
	scroll_width = Zx(14);
	int min_width = Zx(380);
	int min_height = Zy(240);
	int width = max(0, sz.cx);
	int rows = 1;
	columns = 1;
	auto grid = [&](int cx) {
		columns = max(1, min(4, (cx + gap) / (min_width + gap)));
		rows = (agents.GetCount() + columns - 1) / columns;
	};
	grid(width);
	int fit_height = rows ? (sz.cy - gap * (rows - 1)) / rows : sz.cy;
	bool needs_scroll = fit_height < min_height;
	if(needs_scroll) {
		width = max(0, width - scroll_width);
		grid(width);
		card_height = min_height;
	}
	else
		card_height = max(0, fit_height);
	card_width = columns ? (width - gap * (columns - 1)) / columns : width;
	content_height = rows * card_height + gap * (rows - 1);

	scroll.Show(needs_scroll);
	scroll.SetTotal(content_height);
	scroll.SetPage(sz.cy);
	scroll.SetLine(max(1, card_height / 4));
	PositionAgents();
}

void AgentDashboardCtrl::PositionAgents()
{
	int offset = scroll.IsShown() ? scroll.Get() : 0;
	for(int i = 0; i < agents.GetCount(); i++) {
		int col = i % columns;
		int row = i / columns;
		int x = col * (card_width + gap);
		int y = row * (card_height + gap) - offset;
		agents[i].SetRect(x, y, card_width, card_height);
		agents[i].Layout();
	}
	if(scroll.IsShown())
		scroll.SetRect(max(0, GetSize().cx - scroll_width), 0, scroll_width, GetSize().cy);
}

END_UPP_NAMESPACE
