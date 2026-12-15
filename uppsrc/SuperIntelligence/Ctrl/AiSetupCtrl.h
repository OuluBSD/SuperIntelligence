#ifndef _SuperIntelligence_Ctrl_AiSetupCtrl_h_
#define _SuperIntelligence_Ctrl_AiSetupCtrl_h_

NAMESPACE_UPP

// The AiManager() providers in an AiProviderEditor; OK saves them.
class AiSetupDlg : public WithSetupAiLayout<TopWindow> {
public:
	typedef AiSetupDlg CLASSNAME;

	AiProviderEditor editor;

	AiSetupDlg();
	void Apply();          // editor -> AiManager()
	void SaveAndClose();
};

void RunAiSetupModal();

END_UPP_NAMESPACE

#endif
