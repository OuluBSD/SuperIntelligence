#ifndef _SweAgent_CronScheduler_h_
#define _SweAgent_CronScheduler_h_

struct CronJob : Moveable<CronJob> {
	String id;
	String name;
	String kind;
	String command;
	String prompt;
	int interval_mins = 1;
	int64 next_run = 0;
	bool enabled = true;
	int run_count = 0;

	void Jsonize(JsonIO& json) {
		json("id", id)
			("name", name)
			("kind", kind)
			("command", command)
			("prompt", prompt)
			("interval_mins", interval_mins)
			("next_run", next_run)
			("enabled", enabled)
			("run_count", run_count);
	}
	bool IsValid(String& error) const;
};

class CronScheduler {
public:
	static Event<const CronJob&> WhenTaskJob;

	static String GetStorePath(const String& workspace_dir);
	static bool Load(const String& workspace_dir, Vector<CronJob>& jobs);
	static bool Save(const String& workspace_dir, const Vector<CronJob>& jobs);
	static String Add(const String& workspace_dir, const CronJob& job, String& error);
	static bool Remove(const String& workspace_dir, const String& id);
	static bool Enable(const String& workspace_dir, const String& id, bool enabled, String& error);
	static Vector<CronJob> RunDue(const String& workspace_dir, int64 now_epoch);
};

class CronCreateTool : public Tool {
public:
	virtual String GetName() const override { return "cron_create"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};

class CronListTool : public Tool {
public:
	virtual String GetName() const override { return "cron_list"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};

class CronDeleteTool : public Tool {
public:
	virtual String GetName() const override { return "cron_delete"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};

#endif
