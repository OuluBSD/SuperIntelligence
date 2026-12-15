// The AiProvider list editor: one row per provider (id, name, type, base URL, API key, model, vision model,
// models file); Add, Add OpenRouter (key and models from ~/openrouter-*.txt), Remove, Set secret, Test.
// The API key column holds a key reference (${secret:id}, ${ENV}, ${file:PATH}) or, where the host has no
// secret store, the key itself.
class AiProviderEditor : public ParentCtrl {
public:
	typedef AiProviderEditor CLASSNAME;

	AiProviderEditor();

	// Optional secret store: when set, "Set secret..." asks for a key, calls this (id, key) and writes
	// ${secret:id} into the row. WhenSecrets resolves ${secret:} for Test.
	Function<void (const String& id, const String& key)> WhenSetSecret;
	Function<SecretLookup ()>                             WhenSecrets;
	Event<>                                               WhenChange;   // rows added, removed or edited

	void Set(const Vector<AiProvider>& providers);
	void Get(Vector<AiProvider>& providers) const;   // keeps the fields that have no column (proxy, priority...)
	Vector<String> GetIds() const;
	String GetLabel(int i) const;                    // "Name (id)"
	int    GetCount() const                          { return list_.GetCount(); }
	void   SetStatus(const String& s, bool ok = true);
	void   Test();
	void   Shutdown()                                { jobs_.Cancel(3000); }
	bool   AcceptEdit()                              { return list_.AcceptEnter(); }   // commits a cell being edited

private:
	BackgroundJobs     jobs_;
	Vector<AiProvider> extra_;                       // the loaded providers, for the fields without a column
	ArrayCtrl  list_;
	EditString id_, name_, url_, key_, model_, vision_, models_file_;
	DropList   type_;
	Button     add_, add_openrouter_, remove_, secret_, test_;
	Label      status_;

	AiProvider Row(int i) const;
	void       AddRow(const AiProvider& p);
	void       SetSecret();
};
