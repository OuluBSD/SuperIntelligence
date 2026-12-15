#include "Ctrl.h"

NAMESPACE_UPP

AiSetupDlg::AiSetupDlg() {
	CtrlLayoutOKCancel(*this, "AI Providers & Account Settings");
	Sizeable().Zoomable();
	Add(editor.HSizePosZ(8, 8).VSizePosZ(8, 44));
	Vector<AiProvider> v;
	auto& mgr = AiManager();
	for (int i = 0; i < mgr.GetCount(); i++)
		v.Add(mgr[i]);
	editor.Set(v);
	editor.SetStatus("API key: a reference such as ${OPENAI_API_KEY} or ${file:~/key.txt} keeps it out of the settings file");
	ok.WhenAction = THISBACK(SaveAndClose);
}

void AiSetupDlg::Apply() {
	Vector<AiProvider> v;
	editor.Get(v);
	auto& mgr = AiManager();
	while (mgr.GetCount())
		mgr.Remove(mgr.GetCount() - 1);
	for (const AiProvider& p : v)
		mgr.Add() = p;
}

void AiSetupDlg::SaveAndClose() {
	Apply();
	AiManager().Save();
	editor.Shutdown();
	Break(IDOK);
}

void RunAiSetupModal() {
	AiSetupDlg dlg;
	dlg.Execute();
	dlg.editor.Shutdown();
}

END_UPP_NAMESPACE
