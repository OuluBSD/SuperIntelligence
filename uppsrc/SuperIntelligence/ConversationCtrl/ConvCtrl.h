// A chat: the conversation store tree on the left (projects and folders as directories, conversations as
// *.chat.json files), the conversation on the right (provider, model, "model sees", layout, style), the
// composer below. Sending streams the answer from ChatCompletion() on a worker thread; tool calls run
// through the host's hooks. Branch-versions (edit and resend, regenerate, previous/next branch) and
// visual-versions (edit, duplicate, show, delete) are built in; the host adds its own message actions.
//
// Without a store (SetStore("")) there is no tree: the ctrl shows one in-memory conversation
// (SetConversation / GetConversation) and calls WhenChange instead of saving a file.
class ConversationCtrl : public ParentCtrl {
public:
	typedef ConversationCtrl CLASSNAME;

	ConversationCtrl();
	~ConversationCtrl();

	// Host hooks ------------------------------------------------------------------------------------
	// The providers to offer and the default provider id (empty = the first). Called by FillProviders.
	Function<void (Vector<AiProvider>& providers, String& default_id)> WhenProviders;
	// ${secret:} lookups for the provider keys (copied for each request; runs on a worker thread).
	Function<SecretLookup ()> WhenSecrets;
	// The tools JSON offered to the model for a conversation, empty = none.
	Function<String (const Conversation& c)> WhenTools;
	// Runs one explicit tool call on the worker thread; rel is the conversation path and cancel is live.
	Function<String (const String& rel, const ToolCall& call, bool& ok, std::atomic<bool>& cancel)> WhenToolCall;
	// Request options for the built-in generation (temperature, max tokens...); model is set before.
	Function<void (ChatOptions& o)> WhenOptions;
	// Replaces the built-in generation after the user message `user_id` (e.g. an agent run).
	Function<void (int user_id)> WhenGenerate;
	Event<Bar&, int> WhenMessageBar;   // extra items for the menu of message id
	Event<>          WhenOpen;         // another conversation (or none) is shown
	Event<>          WhenChange;       // the conversation was changed (after saving it)
	Event<>          WhenLook;         // the user chose another layout or style (persist GetLayout/GetStyleId)

	// Setup -----------------------------------------------------------------------------------------
	void   SetStore(const String& root);   // "" = one in-memory conversation, no tree
	String GetStore() const                { return root_; }
	void   SetConversation(const Conversation& c);   // in-memory mode
	void   FillProviders();
	void   SetLayout(int layout);
	int    GetLayout() const               { return view_.GetLayout(); }
	void   SetStyle(const String& id);
	String GetStyleId() const              { return view_.GetStyle().id; }
	void   AddHeaderCtrl(Ctrl& c, int cx); // a host ctrl after the "Model sees" list (cx before zooming)
	void   ToolBar(Bar& bar);              // New chat, New folder (store mode)

	// State -----------------------------------------------------------------------------------------
	bool   OpenConversation(const String& rel);
	String GetConversationPath() const     { return cur_; }
	bool   HasConversation() const         { return root_.IsEmpty() || cur_.GetCount(); }
	Conversation&       GetConversation()       { return conv_; }
	const Conversation& GetConversation() const { return conv_; }
	ConversationView&   GetView()               { return view_; }
	void   Reload()                        { if(!busy_) RefreshTree(); }
	void   InsertInput(const String& text);// appends to the message being written
	void   Send();                         // sends the composer text
	void   Generate(int parent);           // asks the model to answer after message `parent`
	bool   Save();                         // file (store) or WhenChange (in-memory)
	void   Rebuild(bool scroll_end = true);
	void   SetStatus(const String& s)      { status_.SetText(s); }
	String GetStatus() const               { return status_.GetText(); }

	// Work: one task at a time (the answer, or the host's work such as humanizing) -------------------
	bool   IsBusy() const                  { return busy_; }
	BackgroundJobs& Jobs()                 { return jobs_; }
	int    BeginWork(const String& status);// marks busy; returns the work's generation
	bool   EndWork(int gen);               // false when the work was stopped or replaced meanwhile
	bool   IsCurrent(int gen) const        { return gen == gen_; }
	std::shared_ptr<bool> GetAlive() const { return alive_; }   // false after the ctrl is gone
	void   Stop();
	void   Shutdown()                      { Stop(); }

	bool   Key(dword key, int count) override;

private:
	BackgroundJobs jobs_;
	std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
	bool    busy_ = false;
	int     gen_ = 0;
	String  root_;                      // the store directory, "" = in-memory
	String  cur_;                       // the open conversation, relative path; empty = none
	Conversation conv_;
	int     stream_id_ = -1;            // the message being streamed into
	Vector<AiProvider> providers_;
	String  default_provider_;

	Splitter     split_;
	ParentCtrl   left_, right_;
	TreeCtrl     tree_;
	Button       new_chat_, new_folder_;
	Label        title_, provider_label_, model_label_, sees_label_;
	DropList     provider_, sees_, layout_, style_;
	EditString   model_;
	ConversationView view_;
	DocEdit      input_;
	Button       send_, stop_;
	Label        status_;
	int          header_x_;             // where the next host header ctrl goes (before zooming)

	// tree
	void   RefreshTree(const String& select = String());
	String SelectedPath(bool *folder = nullptr) const;
	String SelectedDir() const;          // the folder of the selection, "" = top level
	void   TreeMenu(Bar& bar);
	void   NewConversation(const String& dir);
	void   NewFolder(const String& dir);
	void   RenameEntry();
	void   MoveEntry();
	void   DeleteEntry();
	void   OnTreeSel();

	// conversation
	void   ShowConversation();
	void   MessageMenu(Bar& bar, int id);
	bool   ResolveProvider(AiProvider& p, String& model, String& why);
	void   EditResend(int id);
	void   SwitchBranch(int id, int delta);
	void   EditVisual(int id);
	void   DuplicateVisual(int id);
	void   ShowVisual(int id, int visual);
	void   RemoveVisual(int id);
	void   UpdateButtons();
};
