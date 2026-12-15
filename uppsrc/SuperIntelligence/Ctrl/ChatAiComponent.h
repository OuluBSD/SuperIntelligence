#ifndef _SuperIntelligence_Ctrl_ChatAiComponent_h_
#define _SuperIntelligence_Ctrl_ChatAiComponent_h_

#include <Vfs/Ctrl/Ctrl.h>
#include <SuperIntelligence/Provider/Provider.h>
#include <SweAgent/SweAgent.h>

NAMESPACE_UPP

// A Playground chat: its settings and one Conversation (stored in the tree as its JSON). Old trees with a
// "messages" array (role user/assistant/thought/action/observation/error) are converted when loaded.
struct ChatThread : VfsValueExt {
	CLASSTYPE(ChatThread)

	double       temperature = 0.7;
	bool         swe_mode = true;
	String       workspace_dir = ".";
	int          max_steps = 10;
	Conversation conversation;       // system = the system instruction, model = the model ("" = provider's)

	ChatThread(VfsValue& n);
	virtual ~ChatThread();

	void Visit(Vis& v) override;

	static Conversation FromLegacy(const Value& messages);
};

// Config panel + ConversationCtrl (no store tree). SWE mode runs the agent and appends its steps (reasoning,
// tool calls, tool results) to the conversation, shown in the Agent trace layout; otherwise the reply is
// streamed from the conversation's provider.
class ChatAiCtrl : public WithChatAiLayout<VfsValueExtCtrl> {
public:
	typedef ChatAiCtrl CLASSNAME;

	bool force_mock = false;         // SWE mode: the scripted provider instead of a real one
	ConversationCtrl chat;

	ChatAiCtrl();
	virtual ~ChatAiCtrl();

	void Data() override;
	void SendMessage(const String& text);
	void ClearMessages();
	void SyncToThread();
	void ExecuteSweTask(int user_id);
	bool IsBusy() const              { return chat.IsBusy(); }

private:
	void FromChat();                 // chat's conversation -> thread
};

END_UPP_NAMESPACE

#endif
