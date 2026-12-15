#include "ConversationCtrl.h"

NAMESPACE_UPP

enum { C_ID, C_NAME, C_TYPE, C_URL, C_KEY, C_MODEL, C_VISION, C_MODELS, C_COUNT };

AiProviderEditor::AiProviderEditor()
{
	jobs_.SetPoster([](Function<void ()> f) { UPP::PostCallback(pick(f)); });
	for(int i = 0; i < AiProvider::TYPE_COUNT; i++)
		type_.Add(i, AiProvider::GetTypeString(i));
	list_.AddColumn("Id", 60).Edit(id_);
	list_.AddColumn("Name", 90).Edit(name_);
	list_.AddColumn("Type", 90).Edit(type_).SetConvert(type_);
	list_.AddColumn("Base URL", 170).Edit(url_);
	list_.AddColumn("API key", 120).Edit(key_);
	list_.AddColumn("Model", 110).Edit(model_);
	list_.AddColumn("Vision model", 100).Edit(vision_);
	list_.AddColumn("Models file", 120).Edit(models_file_);
	list_.Appending().Removing();
	list_.WhenAcceptEdit = [=] { WhenChange(); };
	list_.WhenArrayAction = [=] { WhenChange(); };
	add_.SetLabel("Add");
	add_openrouter_.SetLabel("Add OpenRouter");
	remove_.SetLabel("Remove");
	secret_.SetLabel("Set secret...");
	test_.SetLabel("Test");
	add_ << [=] {
		AiProvider p;
		p.id = Format("p%d", list_.GetCount() + 1);
		p.name = "New provider";
		p.type = AiProvider::GENERIC_OPENAI;
		p.base_url = "http://localhost:8080";
		AddRow(p);
		WhenChange();
	};
	add_openrouter_ << [=] {
		AiProvider p = OpenRouterPreset();
		for(int i = 0; i < list_.GetCount(); i++)
			if(list_.Get(i, C_ID) == p.id)
				p.id = Format("openrouter%d", list_.GetCount() + 1);
		AddRow(p);
		WhenChange();
		SetStatus("OpenRouter: key from " + p.api_key + ", models from " + p.models_file + " (Test checks the key)");
	};
	remove_ << [=] {
		if(list_.IsCursor()) {
			list_.Remove(list_.GetCursor());
			WhenChange();
		}
	};
	secret_ << [=] { SetSecret(); };
	test_ << [=] { Test(); };
	int h = Zy(24);
	Add(list_.HSizePos().VSizePos(0, h + Zy(30)));
	Add(add_.LeftPosZ(0, 80).BottomPos(Zy(28), h));
	Add(add_openrouter_.LeftPosZ(84, 110).BottomPos(Zy(28), h));
	Add(remove_.LeftPosZ(198, 80).BottomPos(Zy(28), h));
	Add(secret_.LeftPosZ(282, 100).BottomPos(Zy(28), h));
	Add(test_.LeftPosZ(386, 80).BottomPos(Zy(28), h));
	Add(status_.HSizePos().BottomPos(0, Zy(22)));
}

void AiProviderEditor::AddRow(const AiProvider& p)
{
	list_.Add(p.id, p.name, (int)p.type, p.base_url, p.api_key, p.model, p.vision_model, p.models_file);
	list_.GoEnd();
}

void AiProviderEditor::Set(const Vector<AiProvider>& providers)
{
	list_.Clear();
	extra_ = clone(providers);
	for(const AiProvider& p : providers)
		AddRow(p);
	if(list_.GetCount())
		list_.SetCursor(0);
}

AiProvider AiProviderEditor::Row(int i) const
{
	AiProvider p;
	p.id = list_.Get(i, C_ID);
	for(const AiProvider& e : extra_)
		if(e.id == p.id)
			p = e;
	p.id = list_.Get(i, C_ID);
	p.name = list_.Get(i, C_NAME);
	Value t = list_.Get(i, C_TYPE);
	p.type = IsNull(t) ? AiProvider::GENERIC_OPENAI : (AiProvider::Type)(int)t;
	p.base_url = list_.Get(i, C_URL);
	p.api_key = list_.Get(i, C_KEY);
	p.model = list_.Get(i, C_MODEL);
	p.vision_model = list_.Get(i, C_VISION);
	p.models_file = list_.Get(i, C_MODELS);
	return p;
}

void AiProviderEditor::Get(Vector<AiProvider>& providers) const
{
	providers.Clear();
	for(int i = 0; i < list_.GetCount(); i++)
		providers.Add(Row(i));
}

Vector<String> AiProviderEditor::GetIds() const
{
	Vector<String> v;
	for(int i = 0; i < list_.GetCount(); i++)
		v.Add(list_.Get(i, C_ID));
	return v;
}

String AiProviderEditor::GetLabel(int i) const
{
	return String(list_.Get(i, C_NAME)) + " (" + String(list_.Get(i, C_ID)) + ")";
}

void AiProviderEditor::SetStatus(const String& s, bool ok)
{
	status_.SetLabel(s);
	status_.SetInk(ok ? SColorText() : Color(180, 0, 0));
}

void AiProviderEditor::SetSecret()
{
	if(!list_.IsCursor())
		return;
	String id = list_.Get(C_ID);
	TopWindow dlg;
	dlg.Title("API key for " + id);
	EditString key;
	key.Password();
	Label l;
	l.SetLabel(WhenSetSecret ? "Key (stored in the private secrets file, not in the settings):"
	                         : "Key (stored as typed; prefer ${ENV_VAR} or ${file:PATH}):");
	Button ok, cancel;
	ok.SetLabel("OK");
	cancel.SetLabel("Cancel");
	dlg.SetRect(0, 0, Zx(460), Zy(110));
	dlg.Add(l.HSizePos(8, 8).TopPos(8, 20));
	dlg.Add(key.HSizePos(8, 8).TopPos(32, 22));
	dlg.Add(ok.RightPos(100, 84).BottomPos(8, 24));
	dlg.Add(cancel.RightPos(8, 84).BottomPos(8, 24));
	ok.Ok() << dlg.Breaker(IDOK);
	cancel.Cancel() << dlg.Breaker(IDCANCEL);
	if(dlg.Execute() != IDOK || String(~key).IsEmpty())
		return;
	if(WhenSetSecret) {
		WhenSetSecret(id, ~key);
		list_.Set(C_KEY, "${secret:" + id + "}");
		SetStatus("Secret '" + id + "' will be saved with the settings");
	}
	else
		list_.Set(C_KEY, ~key);
	WhenChange();
}

void AiProviderEditor::Test()
{
	if(!list_.IsCursor())
		return;
	AiProvider p = Row(list_.GetCursor());
	SecretLookup sec = WhenSecrets ? WhenSecrets() : SecretLookup();
	SetStatus("Working...");
	auto result = std::make_shared<String>();
	jobs_.Run([=](std::atomic<bool>& c) {
		if(p.IsOpenRouter()) {
			OpenRouterKeyInfo k = CheckOpenRouterKey(p, sec, 15000, &c);
			*result = k.ok ? Format("OK: %s; %d models in the models file", k.Describe(), ChatCandidates(p, "").GetCount())
			               : "Failed: " + k.error;
			return;
		}
		String err;
		Vector<ModelInfo> m = ListModels(p, false, err, 10000, sec);
		if(err.GetCount()) {
			*result = "Failed: " + err;
			return;
		}
		String models;
		for(int i = 0; i < min(m.GetCount(), 6); i++)
			models << (i ? ", " : "") << m[i].id;
		*result = Format("OK: %d models: %s%s", m.GetCount(), models, m.GetCount() > 6 ? ", ..." : "");
	}, [=] {
		SetStatus(*result, result->StartsWith("OK"));
	});
}

END_UPP_NAMESPACE
