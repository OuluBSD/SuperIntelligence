// GUI checks of the shared chat GUI. Run under Xvfb with a scratch HOME:
//   Xvfb :99 & DISPLAY=:99 HOME=<scratch> bin/ChatCtrlCheck [--shots=DIR]
// Renders a conversation with branches, visual-versions, reasoning and tool steps in every layout x style
// (PNG files in --shots), streams an answer from a fake server, stops one, shuts down while streaming,
// and round-trips the provider editor.
#include <SuperIntelligence/ConversationCtrl/ConversationCtrl.h>
#include <plugin/png/png.h>

using namespace Upp;

static int sFailures;

#define CHECK(cond, msg) \
	do { if(cond) Cout() << "OK   " << msg << "\n"; \
	     else { Cout() << "FAIL " << msg << "\n"; sFailures++; } } while(0)

static void sPump(int ms)
{
	int64 end = msecs() + ms;
	while(msecs() < end) {
		Ctrl::ProcessEvents();
		Sleep(5);
	}
}

static bool sPumpUntil(Function<bool ()> cond, int ms)
{
	int64 end = msecs() + ms;
	while(msecs() < end) {
		Ctrl::ProcessEvents();
		if(cond())
			return true;
		Sleep(5);
	}
	return cond();
}

static Conversation sSample()
{
	Conversation c;
	c.title = "Sample";
	c.system = "You are helpful.";
	int u1 = c.Add(-1, "user", "List the files and explain main.cpp.").id;
	ChatResult r;
	r.ok = true;
	r.model = "demo/model";
	r.reasoning = "I should look at the directory first, then read main.cpp.";
	r.finish_reason = "tool_calls";
	ToolCall& tc = r.tool_calls.Add();
	tc.id = "c1"; tc.name = "list_dir"; tc.arguments = "{\"path\":\".\"}";
	int a1 = c.AddResult(u1, r).id;
	int t1 = c.AddToolResult(a1, "c1", "main.cpp\nMakefile\nREADME.md\nsrc/\nsrc/util.cpp\nsrc/util.h\ntests/").id;
	ChatResult f;
	f.ok = true;
	f.model = "demo/model";
	f.finish_reason = "stop";
	f.text = "# main.cpp\nIt starts the program:\n```cpp\nint main() { return Run(); }\n```\nThe rest lives in src/.";
	int a2 = c.AddResult(t1, f).id;
	VisualVersion v;
	v.kind = "edit";
	v.text = "main.cpp only calls Run(); everything else is in src/.";
	c.AddVisual(a2, pick(v));
	c.Branch(u1, "Only list the files.");        // a second branch of the first message...
	c.SelectBranch(u1);                           // ...but show the first one
	return c;
}

struct TestWin : TopWindow {
	ConversationCtrl chat;
	TestWin() { Add(chat.SizePos()); SetRect(0, 0, 1000, 720); }
};

GUI_APP_MAIN
{
	String shots;
	for(const String& a : CommandLine())
		if(a.StartsWith("--shots="))
			shots = a.Mid(8);
	String work = AppendFileName(GetTempPath(), "ChatCtrlCheck-" + AsString(getpid()));
	RealizeDirectory(work);
	if(shots.GetCount())
		RealizeDirectory(shots);

	// Every layout x style renders every shown message --------------------------------------------
	{
		Conversation c = sSample();
		int shown = c.GetPath().GetCount();
		TestWin w;
		w.chat.SetConversation(c);
		w.Open();
		for(int l = 0; l < CHAT_LAYOUT_COUNT; l++)
			for(int s = 0; s < GetChatStyleCount(); s++) {
				w.chat.SetLayout(l);
				w.chat.SetStyle(GetChatStyle(s).id);
				sPump(150);
				ConversationView& v = w.chat.GetView();
				bool sized = v.GetCount() == shown;
				for(int i = 0; i < v.GetCount() && sized; i++) {
					ChatMessageView *m = v.FindView(w.chat.GetConversation().GetPath()[i]);
					sized = m && m->GetRect().Height() > 4 && m->GetRect().Width() > 40;
				}
				String name = ChatLayoutId(l) + "-" + GetChatStyle(s).id;
				CHECK(sized, Format("%s: %d of %d messages laid out", name, v.GetCount(), shown));
				if(shots.GetCount()) {
					ImageDraw iw(w.GetSize());
					w.DrawCtrl(iw);
					PNGEncoder().SaveFile(AppendFileName(shots, name + ".png"), iw);
				}
			}
		// Bubbles: the user's message on the right, the assistant's on the left.
		w.chat.SetLayout(CHAT_BUBBLES);
		sPump(100);
		const Conversation& cv = w.chat.GetConversation();
		Vector<int> path = cv.GetPath();
		ChatMessageView *u = w.chat.GetView().FindView(path[0]);
		ChatMessageView *a = w.chat.GetView().FindView(path[1]);
		int vw = w.chat.GetView().GetSize().cx;
		CHECK(u && a && u->GetRect().right > vw * 3 / 4 && a->GetRect().left < vw / 4, "bubbles: user right, assistant left");
		// Trace: the tool result is cut to 4 lines until its link is followed.
		w.chat.SetLayout(CHAT_TRACE);
		sPump(100);
		ChatMessageView *t = w.chat.GetView().FindView(path[2]);
		int h0 = t ? t->GetRect().Height() : 0;
		if(t)
			t->WhenLink("toggle:" + AsString(path[2]));
		sPump(100);
		t = w.chat.GetView().FindView(path[2]);
		CHECK(t && t->GetRect().Height() > h0, Format("trace: expanding the tool result grows it (%d -> %d)", h0,
		                                              t ? t->GetRect().Height() : 0));
		// Log: collapsed rows are one line high.
		w.chat.SetLayout(CHAT_LOG);
		sPump(100);
		ChatMessageView *row = w.chat.GetView().FindView(path[3]);
		CHECK(row && row->GetRect().Height() < StdFont().GetCy() * 3, "log: a collapsed row is one line");
		w.Close();
	}

	// Streaming from a fake server, into a conversation in a store ----------------------------------
	TcpSocket listener;
	int port = 0;
	for(int p = 29110; p < 29160 && !port; p++)
		if(listener.Listen(p, 4)) port = p;
	CHECK(port, "listen on a local port for the fake chat server");
	if(port) {
		AiProvider fake;
		fake.id = "fake";
		fake.name = "Fake";
		fake.type = AiProvider::GENERIC_OPENAI;
		fake.base_url = "http://127.0.0.1:" + AsString(port) + "/v1";
		fake.model = "fake/model";
		auto ev = [](const String& content) {
			return "data: {\"model\":\"fake/model\",\"choices\":[{\"delta\":{\"content\":\"" + content + "\"},\"finish_reason\":null}]}\n\n";
		};
		auto serve = [&](int pieces, int pause_ms) {
			TcpSocket s;
			if(!s.Accept(listener))
				return;
			s.Timeout(5000);
			String hdr;
			while(hdr.Find("\r\n\r\n") < 0 && !s.IsEof() && !s.IsError())
				hdr.Cat(s.Get(1));
			int len = 0;
			for(const String& ln : Split(hdr, '\n'))
				if(ToLower(ln).StartsWith("content-length:"))
					len = StrInt(TrimBoth(ln.Mid(15)));
			s.GetAll(len);
			s.PutAll("HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nConnection: close\r\n\r\n");
			for(int i = 0; i < pieces; i++) {
				if(!s.PutAll(ev(Format("w%d ", i))))
					return;
				Sleep(pause_ms);
			}
			s.PutAll("data: {\"model\":\"fake/model\",\"choices\":[{\"delta\":{},\"finish_reason\":\"stop\"}],"
			         "\"usage\":{\"prompt_tokens\":4,\"completion_tokens\":5}}\n\ndata: [DONE]\n\n");
			s.Close();
		};
		String store = AppendFileName(work, "store");
		{
			TestWin w;
			w.chat.WhenProviders = [&](Vector<AiProvider>& v, String& def) { v.Add(fake); def = "fake"; };
			w.chat.SetStore(store);
			w.chat.FillProviders();
			w.Open();
			int updates = 0;
			w.chat.WhenChange = [&] { updates++; };
			Thread th;
			th.Run([&] { serve(5, 60); });
			w.chat.InsertInput("Hello?");
			w.chat.Send();
			CHECK(w.chat.IsBusy() && w.chat.GetConversationPath().GetCount(), "sending opens a new conversation and starts");
			bool done = sPumpUntil([&] { return !w.chat.IsBusy(); }, 8000);
			th.Wait();
			const Conversation& c = w.chat.GetConversation();
			const ConversationMessage& last = c.Get(c.GetLast());
			CHECK(done && last.role == "assistant" && last.content == "w0 w1 w2 w3 w4" && last.model == "fake/model"
			      && last.usage.completion_tokens == 5 && last.finish == "stop",
			      "streamed answer stored: '" + last.content + "' " + last.error);
			Conversation l;
			CHECK(LoadConversation(AppendFileName(store, w.chat.GetConversationPath()), l) && l.messages.GetCount() == 2
			      && l.Get(l.GetLast()).content == last.content, "and saved in the store");
			CHECK(w.chat.GetStatus().StartsWith("Answered by fake/model"), "status: " + w.chat.GetStatus());

			// Stop while streaming.
			th.Run([&] { serve(40, 100); });
			w.chat.InsertInput("Again, slowly");
			w.chat.Send();
			sPumpUntil([&] { const Conversation& cc = w.chat.GetConversation(); return cc.Get(cc.GetLast()).content.GetCount() > 0; }, 4000);
			w.chat.Stop();
			const Conversation& c2 = w.chat.GetConversation();
			CHECK(!w.chat.IsBusy() && c2.Get(c2.GetLast()).finish == "stopped" && w.chat.Jobs().GetActive() == 0,
			      "Stop ends the request and marks the answer stopped");
			th.Wait();
			w.Close();
		}
		// Shut down while streaming (the window goes away mid-answer).
		{
			Thread th;
			th.Run([&] { serve(40, 100); });
			{
				TestWin w;
				w.chat.WhenProviders = [&](Vector<AiProvider>& v, String& def) { v.Add(fake); };
				w.chat.FillProviders();
				w.Open();
				w.chat.InsertInput("Bye");
				w.chat.Send();
				sPump(300);
				w.chat.Shutdown();
				w.Close();
			}
			sPump(200);
			th.Wait();
			CHECK(true, "closing while streaming does not crash");
		}
	}

	// Provider editor round trip ---------------------------------------------------------------------
	{
		TopWindow win;
		AiProviderEditor ed;
		win.Add(ed.SizePos());
		win.SetRect(0, 0, 900, 300);
		Vector<AiProvider> in;
		AiProvider& a = in.Add();
		a.id = "local"; a.name = "Local"; a.type = AiProvider::GENERIC_OPENAI; a.base_url = "http://localhost:8080";
		a.proxy = "http://proxy:3128"; a.priority = 4; a.timeout_secs = 99;
		AiProvider& b = in.Add();
		b = OpenRouterPreset();
		ed.Set(in);
		win.Open();
		sPump(50);
		Vector<AiProvider> out;
		ed.Get(out);
		CHECK(out.GetCount() == 2 && out[0].proxy == "http://proxy:3128" && out[0].priority == 4 && out[0].timeout_secs == 99
		      && out[1].api_key == b.api_key && out[1].models_file == b.models_file && out[1].type == AiProvider::GENERIC_OPENAI
		      && StoreAsJson(out[1]) == StoreAsJson(b), "provider editor keeps every field");
		CHECK(ed.GetIds().GetCount() == 2 && ed.GetLabel(0) == "Local (local)", "ids and labels");
		win.Close();
	}

	DeleteFolderDeep(work);
	if(sFailures) {
		Cout() << sFailures << " FAILED\n";
		SetExitCode(1);
	}
	else
		Cout() << "ALL OK\n";
}
