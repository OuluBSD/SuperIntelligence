// One message: right-click opens the message menu, the wheel scrolls the list, links toggle collapsed parts.
class ChatMessageView : public RichTextView {
public:
	int          id = -1;
	int          margin = 6;                  // pixels before zooming
	Event<Bar&>  WhenBar;
	Event<int>   WhenWheel;

	void RightDown(Point p, dword keyflags) override;
	void MouseWheel(Point p, int zdelta, dword keyflags) override { WhenWheel(zdelta); }
	String SelectedText() const       { return GetSelectionData("text"); }
	double SelectionHint() const;     // where the selection is, 0..1 of the text
	int    HeightFor(int cx) const;   // the height of the text at width cx (pixels, with margins)
};

// The Pages layout: PageCtrl with message pages as high as their text.
class ChatPages : public PageCtrl {
public:
	Array<ChatMessageView> *views = nullptr;
	void Layout() override;
	void Wheel(int zdelta)            { PageCtrl::MouseWheel(Point(0, 0), zdelta, 0); }
};

// Bubbles, Log and Trace: messages stacked in a scrolled area that paints headers, bubbles and bars.
class ChatFlow : public Ctrl {
public:
	struct Place : Moveable<Place> {
		Rect   box;                       // bubble / row / block, in content coordinates
		Rect   body;                      // where the message view goes
		Point  header = Null;             // header text position, Null = none
		String header_text;
		Color  paper, accent;
		bool   right = false;
		int    want = 0;                  // bubbles: the wanted body width
	};

	ChatFlow();

	Array<ChatMessageView> *views = nullptr;
	Vector<Place>           places;
	const ChatStyle        *style = nullptr;
	int                     layout = CHAT_BUBBLES;

	void Paint(Draw& w) override;
	void Layout() override;
	void MouseWheel(Point p, int zdelta, dword keyflags) override { Wheel(zdelta); }
	void Wheel(int zdelta)            { sb.Wheel(zdelta); }
	void ScrollEnd()                  { sb.End(); }
	void Arrange();                       // recomputes places and positions the views

private:
	ScrollBar sb;
	void Position();
};

// One Conversation (not owned: it must outlive the view; call Rebuild after changing it) in a layout and style.
class ConversationView : public ParentCtrl {
public:
	typedef ConversationView CLASSNAME;

	ConversationView();

	Event<Bar&, int> WhenBar;                         // the menu of message id

	void SetConversation(const Conversation *c)       { conv = c; }
	void SetPending(int id)                           { pending = id; }   // the message being streamed, -1 = none
	void SetEmptyText(const String& t)                { empty_text = t; }
	void Rebuild(bool scroll_end = true);
	void UpdateMessage(int id);                       // new text of a streamed message; keeps the end in sight

	void SetLayout(int layout);
	int  GetLayout() const                            { return layout; }
	void SetStyle(const ChatStyle& s);
	const ChatStyle& GetStyle() const                 { return *style; }

	ChatMessageView *FindView(int id);
	int  GetCount() const                             { return views.GetCount(); }

private:
	const Conversation    *conv = nullptr;
	const ChatStyle       *style;
	int                    layout = CHAT_PAGES;
	int                    pending = -1;
	String                 empty_text;
	Index<int>             expanded;                  // messages with their collapsed parts open
	Array<ChatMessageView> views;
	ChatPages              pages;
	ChatFlow               flow;
	Label                  empty;

	String Qtf(int id) const;
	void   OnLink(int id, const String& link);
	void   Relayout(bool scroll_end);
};
