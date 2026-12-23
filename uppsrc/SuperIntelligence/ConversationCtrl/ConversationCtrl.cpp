#include "ConversationCtrl.h"

NAMESPACE_UPP

ConversationCtrl::ConversationCtrl()
{
	jobs_.SetPoster([](Function<void ()> f) { UPP::PostCallback(pick(f)); });

	tree_.NoRoot();
	tree_.WhenSel = [=] { OnTreeSel(); };
	tree_.WhenBar = [=](Bar& bar) { TreeMenu(bar); };
	new_chat_.SetLabel("New chat");
	new_chat_.Tip("A new conversation in the selected folder (Ctrl+N)");
	new_folder_.SetLabel("New folder");
	new_folder_.Tip("A folder in the selected folder; at the top level it is a project");
	new_chat_ << [=] { NewConversation(SelectedDir()); };
	new_folder_ << [=] { NewFolder(SelectedDir()); };
	int h = Zy(22);
	left_.Add(new_chat_.LeftPosZ(2, 80).TopPos(2, h));
	left_.Add(new_folder_.LeftPosZ(86, 80).TopPos(2, h));
	left_.Add(tree_.HSizePos().VSizePos(h + 6, 0));

	title_.SetFont(StdFont().Bold());
	provider_label_.SetText("Provider");
	model_label_.SetText("Model");
	model_.NullText("(provider's model)");
	sees_label_.SetText("Model sees");
	sees_.Add("original", "originals");
	sees_.Add("visual", "visual-versions");
	sees_.Tip("Which text of earlier messages is sent to the model: the original answers or the shown "
	          "visual-versions (humanized / edited)");
	sees_ <<= "original";
	sees_ << [=] {
		if(HasConversation()) {
			conv_.model_sees = ~sees_;
			Save();
		}
	};
	provider_ << [=] {
		if(HasConversation()) {
			conv_.provider = ~provider_;
			Save();
		}
	};
	model_ << [=] {
		if(HasConversation()) {
			conv_.model = TrimBoth(~model_);
			Save();
		}
	};
	for(int i = 0; i < CHAT_LAYOUT_COUNT; i++)
		layout_.Add(i, ChatLayoutLabel(i));
	layout_ <<= (int)CHAT_PAGES;
	layout_.Tip("How the messages are shown");
	layout_ << [=] { view_.SetLayout(~layout_); WhenLook(); };
	for(int i = 0; i < GetChatStyleCount(); i++)
		style_.Add(GetChatStyle(i).id, GetChatStyle(i).label);
	style_ <<= GetChatStyle(0).id;
	style_.Tip("Colors and fonts");
	style_ << [=] { view_.SetStyle(FindChatStyle(~style_)); WhenLook(); };

	view_.SetConversation(&conv_);
	view_.WhenBar = [=](Bar& bar, int id) { MessageMenu(bar, id); };
	input_.NoEofLine();
	input_.Tip("Message (Ctrl+Enter sends)");
	send_.SetLabel("Send");
	send_.Tip("Send (Ctrl+Enter)");
	stop_.SetLabel("Stop");
	send_ << [=] { Send(); };
	stop_ << [=] { Stop(); };

	right_.Add(title_.HSizePosZ(4, 260).TopPos(2, h));
	right_.Add(layout_.RightPosZ(132, 120).TopPos(2, h));
	right_.Add(style_.RightPosZ(4, 120).TopPos(2, h));
	int y2 = h + 4;
	right_.Add(provider_label_.LeftPosZ(4, 50).TopPos(y2, h));
	right_.Add(provider_.LeftPosZ(56, 136).TopPos(y2, h));
	right_.Add(model_label_.LeftPosZ(198, 38).TopPos(y2, h));
	right_.Add(model_.LeftPosZ(238, 170).TopPos(y2, h));
	right_.Add(sees_label_.LeftPosZ(414, 68).TopPos(y2, h));
	right_.Add(sees_.LeftPosZ(484, 128).TopPos(y2, h));
	header_x_ = 620;
	right_.Add(view_.HSizePos().VSizePos(y2 + h + 4, Zy(96)));
	right_.Add(input_.HSizePosZ(0, 76).BottomPosZ(28, 62));
	right_.Add(send_.RightPosZ(0, 72).BottomPosZ(62, 28));
	right_.Add(stop_.RightPosZ(0, 72).BottomPosZ(30, 28));
	right_.Add(status_.HSizePosZ(2, 2).BottomPosZ(2, 22));

	split_.Horz(left_, right_);
	split_.SetPos(2400);
	Add(split_.SizePos());
	SetStore(String());
	UpdateButtons();
}

ConversationCtrl::~ConversationCtrl()
{
	*alive_ = false;
	jobs_.Shutdown();
}

void ConversationCtrl::AddHeaderCtrl(Ctrl& c, int cx)
{
	right_.Add(c.LeftPosZ(header_x_, cx).TopPos(Zy(22) + 4, Zy(22)));
	header_x_ += cx + 6;
}

void ConversationCtrl::SetStore(const String& root)
{
	root_ = root;
	cur_.Clear();
	conv_ = Conversation();
	if(root_.GetCount()) {
		RealizeDirectory(root_);
		split_.NoZoom();
		view_.SetEmptyText("No conversation: New chat (Ctrl+N) or pick one on the left");
		RefreshTree();
		SetStatus("Conversations in " + root_);
	}
	else {
		split_.Zoom(1);
		view_.SetEmptyText(String());
	}
	ShowConversation();
}

void ConversationCtrl::SetConversation(const Conversation& c)
{
	conv_ = c;
	ShowConversation();
}

void ConversationCtrl::SetLayout(int layout)
{
	layout_ <<= clamp(layout, 0, CHAT_LAYOUT_COUNT - 1);
	view_.SetLayout(~layout_);
}

void ConversationCtrl::SetStyle(const String& id)
{
	const ChatStyle& s = FindChatStyle(id);
	style_ <<= s.id;
	view_.SetStyle(s);
}

bool ConversationCtrl::Key(dword key, int count)
{
	if(key == K_CTRL_ENTER) {
		Send();
		return true;
	}
	if(key == K_CTRL_N && root_.GetCount()) {
		NewConversation(SelectedDir());
		return true;
	}
	return ParentCtrl::Key(key, count);
}

void ConversationCtrl::ToolBar(Bar& bar)
{
	if(root_.IsEmpty())
		return;
	bar.Add("New chat", CtrlImg::new_doc(), [=] { NewConversation(SelectedDir()); }).Help("A new conversation");
	bar.Add("New folder", CtrlImg::Dir(), [=] { NewFolder(SelectedDir()); }).Help("A new folder");
}

void ConversationCtrl::UpdateButtons()
{
	send_.Enable(!busy_);
	stop_.Enable(busy_);
	new_chat_.Enable(!busy_);
	new_folder_.Enable(!busy_);
	tree_.Enable(!busy_);
	bool c = HasConversation();
	provider_.Enable(c && !busy_);
	model_.Enable(c && !busy_);
	sees_.Enable(c && !busy_);
}

int ConversationCtrl::BeginWork(const String& status)
{
	busy_ = true;
	UpdateButtons();
	SetStatus(status);
	return ++gen_;
}

bool ConversationCtrl::EndWork(int gen)
{
	if(gen != gen_)
		return false;
	busy_ = false;
	UpdateButtons();
	return true;
}

void ConversationCtrl::Stop()
{
	if(!busy_)
		return;
	gen_++;
	jobs_.Cancel(3000);
	busy_ = false;
	if(stream_id_ >= 0 && conv_.Find(stream_id_) >= 0) {
		ConversationMessage& m = conv_.Get(stream_id_);
		m.finish = "stopped";
		Save();
	}
	stream_id_ = -1;
	view_.SetPending(-1);
	Rebuild(false);
	SetStatus("Stopped.");
	UpdateButtons();
}

// Tree -----------------------------------------------------------------------------------------------

void ConversationCtrl::RefreshTree(const String& select)
{
	if(root_.IsEmpty())
		return;
	String sel = Nvl(select, cur_);
	tree_.Clear();
	Vector<int> parents;
	parents.Add(0);
	int sel_node = -1;
	for(const ConversationEntry& e : ListConversationTree(root_)) {
		parents.SetCount(e.depth + 1, parents.Top());
		int parent = parents[e.depth];
		ValueMap key;
		key("path", e.path)("folder", e.folder);
		int node = tree_.Add(parent, e.folder ? CtrlImg::Dir() : CtrlImg::File(), key, e.name, e.folder);
		if(e.folder)
			parents.At(e.depth + 1) = node;
		if(e.path == sel)
			sel_node = node;
	}
	tree_.OpenDeep(0);
	if(sel_node >= 0) {
		tree_.SetCursor(sel_node);
		tree_.ScrollIntoLine(sel_node);
	}
}

String ConversationCtrl::SelectedPath(bool *folder) const
{
	if(!tree_.IsCursor())
		return String();
	ValueMap m = tree_.Get(tree_.GetCursor());
	if(folder)
		*folder = m["folder"];
	return m["path"];
}

String ConversationCtrl::SelectedDir() const
{
	bool folder = false;
	String p = SelectedPath(&folder);
	if(folder)
		return p;
	int q = p.ReverseFind('/');
	return q >= 0 ? p.Left(q) : String();
}

void ConversationCtrl::TreeMenu(Bar& bar)
{
	bool folder = false;
	String p = SelectedPath(&folder);
	bar.Add(!busy_, "New chat here", [=] { NewConversation(SelectedDir()); });
	bar.Add(!busy_, "New folder here", [=] { NewFolder(SelectedDir()); });
	bar.Add(!busy_, "New project (top-level folder)", [=] { NewFolder(""); });
	bar.Separator();
	bar.Add(!busy_ && p.GetCount(), "Rename...", [=] { RenameEntry(); });
	bar.Add(!busy_ && p.GetCount() && !folder, "Move to...", [=] { MoveEntry(); });
	bar.Add(!busy_ && p.GetCount(), folder ? "Delete empty folder" : "Delete conversation...", [=] { DeleteEntry(); });
	bar.Separator();
	bar.Add("Refresh", [=] { RefreshTree(); });
}

void ConversationCtrl::NewConversation(const String& dir)
{
	if(busy_ || root_.IsEmpty())
		return;
	String err;
	String rel = Upp::NewConversation(root_, dir, String(), &err);
	if(rel.IsEmpty()) {
		Exclamation(DeQtf(err));
		return;
	}
	RefreshTree(rel);
	OpenConversation(rel);
	input_.SetFocus();
}

void ConversationCtrl::NewFolder(const String& dir)
{
	String name;
	if(!EditText(name, dir.IsEmpty() ? "New project" : "New folder", "Name") || TrimBoth(name).IsEmpty())
		return;
	String err;
	if(!CreateConversationFolder(root_, dir, name, &err)) {
		Exclamation(DeQtf(err));
		return;
	}
	RefreshTree((dir.GetCount() ? dir + "/" : String()) + SafeConversationName(name));
}

void ConversationCtrl::RenameEntry()
{
	bool folder = false;
	String p = SelectedPath(&folder);
	if(p.IsEmpty())
		return;
	String err;
	if(folder) {
		String name = GetFileName(p);
		if(!EditText(name, "Rename folder", "Name") || TrimBoth(name).IsEmpty())
			return;
		bool open_inside = cur_.StartsWith(p + "/");
		if(!RenameConversationFolder(root_, p, name, &err)) {
			Exclamation(DeQtf(err));
			return;
		}
		int q = p.ReverseFind('/');
		String np = (q >= 0 ? p.Left(q + 1) : String()) + SafeConversationName(name);
		if(open_inside)
			cur_ = np + cur_.Mid(p.GetCount());
		RefreshTree(np);
		return;
	}
	Conversation c;
	String full = AppendFileName(root_, p);
	if(!LoadConversation(full, c, &err)) {
		Exclamation(DeQtf(err));
		return;
	}
	String title = Nvl(c.title, c.AutoTitle());
	if(!EditText(title, "Rename conversation", "Title"))
		return;
	c.title = TrimBoth(title);
	if(p == cur_) {
		conv_.title = c.title;
		Save();
	}
	else
		SaveConversation(full, c);
	RefreshTree(p);
	if(p == cur_)
		title_.SetText(Nvl(conv_.title, conv_.AutoTitle()));
}

void ConversationCtrl::MoveEntry()
{
	bool folder = false;
	String p = SelectedPath(&folder);
	if(p.IsEmpty() || folder)
		return;
	TopWindow dlg;
	dlg.Title("Move conversation").SetRect(0, 0, Zx(360), Zy(90));
	DropList to;
	Button ok, cancel;
	to.Add("", "(top level)");
	for(const ConversationEntry& e : ListConversationTree(root_))
		if(e.folder)
			to.Add(e.path, e.path);
	to <<= SelectedDir();
	ok.SetLabel("Move");
	cancel.SetLabel("Cancel");
	dlg.Add(to.HSizePosZ(8, 8).TopPosZ(10, 24));
	dlg.Add(ok.RightPosZ(92, 80).BottomPosZ(8, 24));
	dlg.Add(cancel.RightPosZ(6, 80).BottomPosZ(8, 24));
	ok.Ok() <<= dlg.Acceptor(IDOK);
	cancel.Cancel() <<= dlg.Rejector(IDCANCEL);
	if(dlg.Execute() != IDOK)
		return;
	String dir = ~to;
	String err;
	if(!MoveConversation(root_, p, dir, &err)) {
		Exclamation(DeQtf(err));
		return;
	}
	String np = (dir.GetCount() ? dir + "/" : String()) + GetFileName(p);
	if(p == cur_)
		cur_ = np;
	RefreshTree(np);
}

void ConversationCtrl::DeleteEntry()
{
	bool folder = false;
	String p = SelectedPath(&folder);
	if(p.IsEmpty())
		return;
	if(!folder && !PromptYesNo("Delete the conversation [* " + DeQtf(AsString(tree_.GetValue(tree_.GetCursor()))) + "]?"))
		return;
	String err;
	if(!DeleteConversationEntry(root_, p, &err)) {
		Exclamation(DeQtf(err));
		return;
	}
	if(p == cur_) {
		cur_.Clear();
		conv_ = Conversation();
		ShowConversation();
	}
	RefreshTree();
	UpdateButtons();
}

void ConversationCtrl::OnTreeSel()
{
	bool folder = false;
	String p = SelectedPath(&folder);
	if(!folder && p.GetCount() && p != cur_ && !busy_)
		OpenConversation(p);
}

bool ConversationCtrl::OpenConversation(const String& rel)
{
	if(busy_ || root_.IsEmpty())
		return false;
	Conversation c;
	String err;
	if(!LoadConversation(AppendFileName(root_, rel), c, &err)) {
		SetStatus(err);
		return false;
	}
	conv_ = c;
	cur_ = rel;
	if(SelectedPath() != rel)
		RefreshTree(rel);
	ShowConversation();
	SetStatus(Format("%d messages; %s", conv_.messages.GetCount(), rel));
	return true;
}

void ConversationCtrl::ShowConversation()
{
	provider_ <<= conv_.provider;
	if(IsNull(~provider_) && provider_.GetCount())
		provider_.SetIndex(0);
	model_ <<= conv_.model;
	sees_ <<= conv_.model_sees;
	Rebuild();
	UpdateButtons();
	WhenOpen();
}

void ConversationCtrl::Rebuild(bool scroll_end)
{
	if(root_.GetCount() && cur_.IsEmpty())
		title_.SetText(String());
	else
		title_.SetText(Nvl(conv_.title, Nvl(conv_.AutoTitle(), String("New conversation"))));
	view_.SetPending(stream_id_);
	view_.Rebuild(scroll_end);
}

void ConversationCtrl::InsertInput(const String& text)
{
	String cur = ~input_;
	if(cur.GetCount() && !cur.EndsWith("\n"))
		cur << "\n";
	input_ <<= (cur + text).ToWString();
	input_.SetCursor(input_.GetLength());
	input_.SetFocus();
}

bool ConversationCtrl::Save()
{
	if(root_.IsEmpty()) {
		conv_.updated = GetSysTime();
		WhenChange();
		return true;
	}
	if(cur_.IsEmpty())
		return false;
	if(!SaveConversation(AppendFileName(root_, cur_), conv_)) {
		SetStatus("Cannot save " + cur_);
		return false;
	}
	WhenChange();
	return true;
}

// Providers ------------------------------------------------------------------------------------------

void ConversationCtrl::FillProviders()
{
	providers_.Clear();
	default_provider_.Clear();
	if(WhenProviders)
		WhenProviders(providers_, default_provider_);
	Value cur = ~provider_;
	provider_.Clear();
	provider_.Add("", "(default)");
	for(const AiProvider& p : providers_)
		provider_.Add(p.id, Nvl(p.name, p.id));
	provider_ <<= cur;
	if(IsNull(~provider_))
		provider_.SetIndex(0);
}

bool ConversationCtrl::ResolveProvider(AiProvider& p, String& model, String& why)
{
	String id = Nvl(conv_.provider, default_provider_);
	const AiProvider *q = nullptr;
	for(const AiProvider& a : providers_)
		if(a.id == id)
			q = &a;
	if(!q && providers_.GetCount())
		q = &providers_[0];
	if(q)
		p = *q;
	else if(FileExists(ExpandHomePath("~/openrouter-apikey.txt"))) {
		p = OpenRouterPreset();
		why = "no provider configured; using the OpenRouter key file";
	}
	else {
		why = "No AI provider: add one in the settings.";
		return false;
	}
	model = TrimBoth(conv_.model);
	return true;
}

// Messages -------------------------------------------------------------------------------------------

void ConversationCtrl::MessageMenu(Bar& bar, int id)
{
	if(conv_.Find(id) < 0)
		return;
	const ConversationMessage& m = conv_.Get(id);
	ChatMessageView *v = view_.FindView(id);
	bool idle = !busy_;
	bar.Add("Copy", [=] { WriteClipboardText(conv_.ShownText(id)); }).Help("Copy the shown text");
	if(v && v->IsSelection())
		bar.Add("Copy selection", [=] { if(ChatMessageView *w = view_.FindView(id)) WriteClipboardText(w->SelectedText()); });
	bar.Separator();
	// branch-versions
	if(m.role == "user")
		bar.Add(idle, "Edit and resend (new branch)...", [=] { EditResend(id); });
	else if(m.role == "assistant")
		bar.Add(idle, "Regenerate (new branch)", [=] { Generate(conv_.Get(id).parent); });
	Vector<int> sib = conv_.GetSiblings(id);
	if(sib.GetCount() > 1) {
		int k = FindIndex(sib, id);
		bar.Add(idle && k > 0, "Previous branch", [=] { SwitchBranch(id, -1); });
		bar.Add(idle && k + 1 < sib.GetCount(), "Next branch", [=] { SwitchBranch(id, 1); });
	}
	bar.Separator();
	WhenMessageBar(bar, id);
	// visual-versions
	bar.Add(idle, "Edit manually (new visual-version)...", [=] { EditVisual(id); });
	bar.Add(idle, "Duplicate visual-version", [=] { DuplicateVisual(id); });
	if(m.visuals.GetCount()) {
		bar.Sub("Visual-versions", [=](Bar& sub) {
			const ConversationMessage& mm = conv_.Get(id);
			sub.Add("Original", [=] { ShowVisual(id, -1); }).Radio(mm.visual < 0);
			for(int i = 0; i < mm.visuals.GetCount(); i++) {
				const VisualVersion& vv = mm.visuals[i];
				String t = Format("%d: %s", i + 1, vv.kind);
				if(vv.scope.GetCount() && vv.scope != "message")
					t << " (" << vv.scope << ")";
				t << " - " << Format("%02d:%02d", vv.created.hour, vv.created.minute);
				sub.Add(t, [=] { ShowVisual(id, i); }).Radio(mm.visual == i);
			}
		});
		bar.Add(m.visual >= 0, "Previous visual-version", [=] {
			const ConversationMessage& mm = conv_.Get(id);
			ShowVisual(id, mm.visual > 0 ? mm.visual - 1 : -1);
		});
		bar.Add(m.visual + 1 < m.visuals.GetCount(), "Next visual-version", [=] { ShowVisual(id, conv_.Get(id).visual + 1); });
		bar.Add(idle && m.visual >= 0, "Delete this visual-version", [=] { RemoveVisual(id); });
	}
}

void ConversationCtrl::Send()
{
	if(busy_)
		return;
	String text = TrimRight(String(~input_));
	if(TrimBoth(text).IsEmpty())
		return;
	if(!HasConversation()) {
		NewConversation(SelectedDir());
		if(!HasConversation())
			return;
	}
	int uid = conv_.Add(conv_.GetLast(), "user", text).id;
	input_.Clear();
	Save();
	if(WhenGenerate) {
		Rebuild();
		WhenGenerate(uid);
	}
	else
		Generate(uid);
	RefreshTree(cur_);
}

void ConversationCtrl::Generate(int parent)
{
	if(busy_ || conv_.Find(parent) < 0)
		return;
	AiProvider p;
	String model, why;
	FillProviders();
	if(!ResolveProvider(p, model, why)) {
		SetStatus(why);
		Rebuild();
		return;
	}
	auto prompt = std::make_shared<Vector<ChatMessage>>(conv_.BuildPrompt(parent));
	int aid = conv_.Add(parent, "assistant", String()).id;
	stream_id_ = aid;
	Save();
	Rebuild();
	int gen = BeginWork("Asking " + Nvl(model, Nvl(p.model, p.name)) + (why.GetCount() ? " (" + why + ")" : String()) + "...");
	SecretLookup sec = WhenSecrets ? WhenSecrets() : SecretLookup();
	auto res = std::make_shared<ChatResult>();
	auto alive = alive_;
	String conv_path = cur_;
	ChatOptions o;
	o.model = model;
	if(WhenOptions)
		WhenOptions(o);
	if(WhenTools)
		o.tools_json = WhenTools(conv_);
	auto run_tool = WhenToolCall;
	jobs_.Run([=](std::atomic<bool>& cancel) {
		Vector<ChatMessage> msgs = clone(*prompt);
		ChatOptions oo = o;
		auto on_text = [=](const String& piece) {
			PostCallback([=] {
				if(!*alive || gen != gen_ || cur_ != conv_path || conv_.Find(aid) < 0)
					return;
				conv_.Get(aid).content << piece;
				view_.UpdateMessage(aid);
			});
		};
		// Tool rounds: the model may call the host's tools; their results go back to it.
		for(int round = 0; round < 6; round++) {
			ChatResult r = ChatCompletion(p, sec, msgs, oo, on_text, &cancel);
			*res = pick(r);
			if(!res->ok || res->tool_calls.IsEmpty() || cancel || round == 5 || !run_tool)
				break;
			msgs.Add(res->GetMessage());
			if(res->text.GetCount())
				on_text("\n\n");                 // the next round's text starts a new paragraph
			for(const ToolCall& c : res->tool_calls) {
				bool ok = false;
				String out = run_tool(conv_path, c, ok, cancel);
				ChatMessage tm("tool", out);
				tm.tool_call_id = c.id;
				msgs.Add(tm);
				String line = c.name + "(" + TrimBoth(c.arguments).Left(120) + ")" + (ok ? String() : " - " + out.Left(120));
				PostCallback([=] {
					if(!*alive || gen != gen_ || cur_ != conv_path || conv_.Find(aid) < 0)
						return;
					String& log = conv_.Get(aid).tool_log;
					log << (log.GetCount() ? "\n" : "") << line;
					view_.UpdateMessage(aid);
				});
			}
			oo.model = res->model;             // stay with the model that called the tools
		}
	}, [=] {
		if(cur_ != conv_path || conv_.Find(aid) < 0 || !EndWork(gen))
			return;
		stream_id_ = -1;
		ConversationMessage& m = conv_.Get(aid);
		const ChatResult& r = *res;
		ChatResult rr;
		rr = r;
		if(run_tool)
			rr.tool_calls.Clear();             // the tool rounds are done: the reply has no open calls
		m.SetResult(rr);
		Save();
		Rebuild();
		RefreshTree(cur_);
		String info = r.ok ? Format("Answered by %s in %.1f s", r.model, r.elapsed_ms / 1000.0) : "Failed: " + r.error;
		if(r.ok && r.usage.completion_tokens)
			info << Format(", %d tokens", r.usage.completion_tokens);
		if(r.attempts.GetCount() > 1)
			info << Format(" (%d models tried)", r.attempts.GetCount());
		SetStatus(info);
	});
}

void ConversationCtrl::EditResend(int id)
{
	if(busy_ || conv_.Find(id) < 0)
		return;
	String text = conv_.Get(id).content;
	if(!EditTextDlg("Edit and resend (a new branch)", text) || TrimBoth(text).IsEmpty())
		return;
	int nid = conv_.Branch(id, text).id;
	Save();
	if(WhenGenerate) {
		Rebuild();
		WhenGenerate(nid);
	}
	else
		Generate(nid);
}

void ConversationCtrl::SwitchBranch(int id, int delta)
{
	Vector<int> sib = conv_.GetSiblings(id);
	int k = FindIndex(sib, id) + delta;
	if(k < 0 || k >= sib.GetCount())
		return;
	conv_.SelectBranch(sib[k]);
	Save();
	Rebuild(false);
	SetStatus(Format("Branch %d/%d", k + 1, sib.GetCount()));
}

void ConversationCtrl::EditVisual(int id)
{
	if(busy_ || conv_.Find(id) < 0)
		return;
	String text = conv_.ShownText(id);
	if(!EditTextDlg("Edit manually (a new visual-version)", text) || text == conv_.ShownText(id))
		return;
	VisualVersion v;
	v.kind = "edit";
	v.text = text;
	conv_.AddVisual(id, pick(v));
	Save();
	Rebuild(false);
}

void ConversationCtrl::DuplicateVisual(int id)
{
	if(busy_ || conv_.Find(id) < 0)
		return;
	VisualVersion v;
	const ConversationMessage& m = conv_.Get(id);
	if(m.visual >= 0 && m.visual < m.visuals.GetCount()) {
		v = m.visuals[m.visual];
		v.created = Null;
	}
	v.kind = "duplicate";
	v.text = conv_.ShownText(id);
	conv_.AddVisual(id, pick(v));
	Save();
	Rebuild(false);
}

void ConversationCtrl::ShowVisual(int id, int visual)
{
	if(conv_.Find(id) < 0)
		return;
	ConversationMessage& m = conv_.Get(id);
	m.visual = visual >= 0 && visual < m.visuals.GetCount() ? visual : -1;
	Save();
	Rebuild(false);
}

void ConversationCtrl::RemoveVisual(int id)
{
	if(busy_ || conv_.Find(id) < 0)
		return;
	ConversationMessage& m = conv_.Get(id);
	if(m.visual < 0 || !PromptYesNo(Format("Delete visual-version %d?", m.visual + 1)))
		return;
	conv_.RemoveVisual(id, m.visual);
	Save();
	Rebuild(false);
}

END_UPP_NAMESPACE
