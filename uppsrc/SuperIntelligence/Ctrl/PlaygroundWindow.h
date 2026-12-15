#ifndef _SuperIntelligence_Ctrl_PlaygroundWindow_h_
#define _SuperIntelligence_Ctrl_PlaygroundWindow_h_

#include <Core/Ext/AppLog.h>
#include <Core/Ext/AppRegistry.h>
#include <Docking/Docking.h>

#include "CompletionComponent.h"
#include "ChatAiComponent.h"
#include "AiSetupCtrl.h"

NAMESPACE_UPP

void RegisterPlaygroundComponents();

struct PlaygroundAppState {
	String active_tab_name;
	int active_tab_index = 0;

	void Jsonize(JsonIO& json) {
		json("active_tab_name", active_tab_name)
		    ("active_tab_index", active_tab_index);
	}
};

class PlaygroundDebugLog : public ParentCtrl {
public:
	typedef PlaygroundDebugLog CLASSNAME;

	PlaygroundDebugLog();
	void AddRecord(const AppLogRecord& record);
	void Clear();

private:
	ArrayCtrl list_;
};

class PlaygroundWindow : public DockWindow {
public:
	typedef PlaygroundWindow CLASSNAME;

	VfsTreeApp app;

	PlaygroundWindow();
	~PlaygroundWindow();
	void DockInit() override;
	void Close() override;

	void InitDemoWorkspace();

private:
	MenuBar menu_;
	ToolBar toolbar_;
	StatusBar status_;
	TabCtrl main_tabs_;
	AgentDashboardCtrl agents_;
	ConversationCtrl chat_;
	PlaygroundDebugLog debug_tab_;
	DockableCtrl workspace_dock_;
	AppLog log_;
	AppRegistry registry_;

	bool loaded_ = false;
	bool registered_ = false;
	int current_tab_ = 0;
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

	void ToolBarAgents(Bar& bar);
	void ToolBarChat(Bar& bar);
	void ToolBarDebug(Bar& bar);
	void UpdateToolBar(Bar& bar);
	void OnMainTabChanged();

	void InitDockers();
	void ResetDockLayout();
	void CacheDefaultLayout();
	void SetDefaultLayout();
	void SetDockVisible(DockableCtrl& dock, bool visible);
	void InitRegistry();
	bool LoadUserLayout();
	void SaveUserLayout();
	void LoadAppState();
	void SaveAppState();
	void SaveLayoutAs();
	void UpdateTitle();
	void LoadAgentPreview();
	void Log(const String& message);

	static String TabLayoutKey(int tab);
};

void RunAiPlayground();

END_UPP_NAMESPACE

#endif
