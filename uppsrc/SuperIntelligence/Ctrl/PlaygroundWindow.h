#ifndef _SuperIntelligence_Ctrl_PlaygroundWindow_h_
#define _SuperIntelligence_Ctrl_PlaygroundWindow_h_

#include <Core/Ext/AppLog.h>
#include <Core/Ext/AppRegistry.h>
#include <Docking/Docking.h>
#include <atomic>
#include <memory>
#include <vector>

#include "CompletionComponent.h"
#include "ChatAiComponent.h"
#include "AiSetupCtrl.h"

NAMESPACE_UPP

void RegisterPlaygroundComponents();

struct PlaygroundAppState {
	String active_node_id;
	String active_tab_name;
	int active_tab_index = 0;

	void Jsonize(JsonIO& json) {
		json("active_node_id", active_node_id)
		    ("active_tab_name", active_tab_name)
		    ("active_tab_index", active_tab_index);
	}
};

struct AgentPreviewThread : VfsValueExt {
	CLASSTYPE(AgentPreviewThread)
	AgentPreviewThread(VfsValue& n) : VfsValueExt(n) {}
	void Visit(Vis&) override {}
};

class AgentPreviewCtrl : public VfsValueExtCtrl {
public:
	AgentDashboardCtrl dashboard;

	AgentPreviewCtrl();
	void Data() override;
	void LoadPreview();
};

struct PlaygroundChatThread : VfsValueExt {
	CLASSTYPE(PlaygroundChatThread)
	PlaygroundChatThread(VfsValue& n) : VfsValueExt(n) {}
	void Visit(Vis&) override {}
};

struct PlaygroundLocalToolAccess;

class PlaygroundChatCtrl : public VfsValueExtCtrl {
public:
	typedef PlaygroundChatCtrl CLASSNAME;
	ConversationCtrl chat;
	PlaygroundChatCtrl();
	~PlaygroundChatCtrl() override;
	void Data() override;
	void SetStorePath(const String& path);
	bool ConfigureLocalShell(const String& workspace, bool user_confirmed);
	void DisableLocalShell();
	bool IsLocalShellEnabled() const;

private:
	String store_path_;
	Button local_shell_button_;
	std::shared_ptr<PlaygroundLocalToolAccess> local_tool_access_;
	void PromptLocalShellOptIn();
};

struct PlaygroundDebugThread : VfsValueExt {
	CLASSTYPE(PlaygroundDebugThread)
	PlaygroundDebugThread(VfsValue& n) : VfsValueExt(n) {}
	void Visit(Vis&) override {}
};

class PlaygroundDebugLog : public VfsValueExtCtrl {
public:
	typedef PlaygroundDebugLog CLASSNAME;

	PlaygroundDebugLog();
	void Data() override;
	void AddRecord(const AppLogRecord& record);
	void Clear();

private:
	ArrayCtrl list_;
};

struct AgentSessionsThread : VfsValueExt {
	CLASSTYPE(AgentSessionsThread)
	AgentSessionsThread(VfsValue& n) : VfsValueExt(n) {}
	void Visit(Vis&) override {}
};

class AgentSessionsCtrl : public VfsValueExtCtrl {
public:
	typedef AgentSessionsCtrl CLASSNAME;
	AgentSessionsCtrl();
	~AgentSessionsCtrl();
	void Data() override;
	void SetRuntime(AgentSessionRuntime* runtime);
	void Refresh();
	bool SubmitPrompt(const String& id, const String& text);
	void Layout() override;
	bool HasRuntime() const { return runtime_ != nullptr; }
	int GetSessionCount() const { return (int)panes_.size(); }

private:
	struct Pane;
	AgentSessionRuntime* runtime_ = nullptr;
	Button add_agent_;
	Button import_agent_;
	Button rate_limits_button_;
	Label empty_;
	ScrollBar scroll_;
	std::vector<std::unique_ptr<Pane>> panes_;
	std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
	int columns_ = 1;
	int pane_width_ = 0;
	int pane_height_ = 0;
	int gap_ = 0;
	int content_height_ = 0;
	int scroll_width_ = 0;

	void CreateAgent();
	void ImportAgent();
	void ConfigureRateLimits();
	void FocusSession(const String& id);
	void PositionPanes();
};

class PlaygroundToolBarSpacer : public Ctrl {
public:
	Size GetMinSize() const override { return Size(1, ToolBar::GetStdHeight()); }
};

class PlaygroundWindow : public DockWindow {
public:
	typedef PlaygroundWindow CLASSNAME;

	VfsTreeApp app;

	PlaygroundWindow();
	~PlaygroundWindow();
	void DockInit() override;
	void Close() override;
	bool HasWorkspacePanesInCorrectAreas();
	int GetToolbarHeight() const { return toolbar_.GetSize().cy; }

	void InitDemoWorkspace();

private:
	MenuBar menu_;
	ToolBar toolbar_;
	PlaygroundToolBarSpacer toolbar_spacer_;
	StatusBar status_;
	DockableCtrl workspace_dock_;
	AppLog log_;
	AppRegistry registry_;
	AgentSessionRuntime sessions_;
	std::shared_ptr<std::atomic<bool>> ui_alive_ = std::make_shared<std::atomic<bool>>(true);
	PlaygroundDebugLog* active_debug_ = nullptr;

	bool loaded_ = false;
	bool registered_ = false;
	String default_layout_data_;

	void MainMenu(Bar& bar);
	void MenuApp(Bar& bar);
	void MenuEdit(Bar& bar);
	void MenuView(Bar& bar);
	void MenuWindows(Bar& bar);
	void MenuHelp(Bar& bar);
	void FileMenu(Bar& bar);
	void NewWorkspace();
	void OpenWorkspace();
	void SaveWorkspace();
	void SaveWorkspaceAs();

	void UpdateToolBar(Bar& bar);
	void OnNodeSelected(VfsValue& node);

	void InitDockers();
	void ResetDockLayout();
	void CacheDefaultLayout();
	void SetDefaultLayout();
	void InitRegistry();
	bool LoadUserLayout();
	void SaveUserLayout();
	void LoadAppState();
	void SaveAppState();
	void SaveLayoutAs();
	void UpdateTitle();
	void Log(const String& message);

	static String TabLayoutKey(int tab);
};

void RunAiPlayground();

END_UPP_NAMESPACE

#endif
