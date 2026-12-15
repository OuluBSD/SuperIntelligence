// Side-by-side, display-only views of active agent conversations. SetAgent is for the GUI thread;
// PostAgentUpdate accepts immutable snapshots from workers and applies them on the GUI thread.
// Stop posting before destroying the control; already queued snapshots are dropped on teardown.
class AgentDashboardCtrl : public Ctrl {
public:
	typedef AgentDashboardCtrl CLASSNAME;

	AgentDashboardCtrl();
	~AgentDashboardCtrl();

	bool SetAgent(const String& id, const String& title, const String& status, const Conversation& snapshot);
	bool RemoveAgent(const String& id);
	void ClearAgents();
	void PostAgentUpdate(String id, String title, String status, Conversation snapshot);

	int GetCount() const { return agents.GetCount(); }
	const Conversation *GetConversation(const String& id) const;
	ConversationView *GetView(const String& id);
	String GetAgentLabel(const String& id) const;

	void Layout() override;

private:
	struct AgentPane : ParentCtrl {
		String id;
		String label;
		Conversation conversation;
		ConversationView view;

		AgentPane();
		void SetData(const String& name, const String& status, const Conversation& snapshot);
		void Layout() override;
		void Paint(Draw& draw) override;
	};

	Array<AgentPane> agents;
	Label empty;
	ScrollBar scroll;
	std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
	int columns = 1;
	int card_width = 0;
	int card_height = 0;
	int gap = 0;
	int content_height = 0;
	int scroll_width = 0;

	int FindAgent(const String& id) const;
	void PositionAgents();
};
