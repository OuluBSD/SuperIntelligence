#include "SweAgent.h"

NAMESPACE_UPP

#include "CronScheduler.h"

Event<const CronJob&> CronScheduler::WhenTaskJob;

struct CronFile {
	Vector<CronJob> jobs;

	void Jsonize(JsonIO& json) {
		json("jobs", jobs);
	}
};

static ValueMap CronStringParam(const String& description) {
	ValueMap p;
	p.Add("type", "string");
	p.Add("description", description);
	return p;
}

static ValueMap CronNumberParam(const String& description) {
	ValueMap p;
	p.Add("type", "number");
	p.Add("description", description);
	return p;
}

static ValueMap CronToolJsonSchema(const ValueMap& properties, const ValueArray& required) {
	ValueMap schema;
	schema.Add("type", "object");
	schema.Add("properties", properties);
	schema.Add("required", required);
	return schema;
}

bool CronJob::IsValid(String& error) const {
	if(id.IsEmpty()) {
		error = "Cron job has empty id";
		return false;
	}
	if(name.IsEmpty()) {
		error = "Cron job has empty name";
		return false;
	}
	if(kind != "shell" && kind != "task") {
		error = "Cron job has invalid kind: " + kind;
		return false;
	}
	if(kind == "shell" && command.IsEmpty()) {
		error = "Cron shell job has empty command";
		return false;
	}
	if(kind == "task" && prompt.IsEmpty()) {
		error = "Cron task job has empty prompt";
		return false;
	}
	if(interval_mins < 1) {
		error = "Cron job interval must be at least 1 minute";
		return false;
	}
	return true;
}

String CronScheduler::GetStorePath(const String& workspace_dir) {
	String base = workspace_dir.IsEmpty() ? String(".") : workspace_dir;
	return AppendFileName(base, AppendFileName(".sweagent", "cron.json"));
}

bool CronScheduler::Load(const String& workspace_dir, Vector<CronJob>& jobs) {
	jobs.Clear();
	String path = GetStorePath(workspace_dir);
	if(!FileExists(path))
		return true;
	String content = LoadFile(path);
	if(content.IsVoid())
		return false;
	CronFile f;
	if(!LoadFromJson(f, ~content))
		return false;
	jobs = clone(f.jobs);
	return true;
}

bool CronScheduler::Save(const String& workspace_dir, const Vector<CronJob>& jobs) {
	String path = GetStorePath(workspace_dir);
	RealizeDirectory(GetFileFolder(path));
	CronFile f;
	f.jobs = clone(jobs);
	return SaveFile(path, StoreAsJson(f));
}

String CronScheduler::Add(const String& workspace_dir, const CronJob& job, String& error) {
	error.Clear();
	String id = job.id;
	if(id.IsEmpty())
		id = "job-" + Format("%d", (int)time(nullptr)) + "-" + Format("%d", (int)Random(1000000));
	CronJob checked = job;
	checked.id = id;
	if(!checked.IsValid(error))
		return String();
	Vector<CronJob> jobs;
	Load(workspace_dir, jobs);
	for(int i = 0; i < jobs.GetCount(); i++) {
		if(jobs[i].id == id) {
			error = "Cron job id already exists: " + id;
			return String();
		}
	}
	CronJob copy = job;
	copy.id = id;
	if(copy.next_run <= 0)
		copy.next_run = 0;
	copy.run_count = job.run_count;
	jobs.Add(copy);
	if(!Save(workspace_dir, jobs)) {
		error = "Failed to save cron store";
		return String();
	}
	return id;
}

bool CronScheduler::Remove(const String& workspace_dir, const String& id) {
	Vector<CronJob> jobs;
	if(!Load(workspace_dir, jobs))
		return false;
	int found = -1;
	for(int i = 0; i < jobs.GetCount(); i++) {
		if(jobs[i].id == id) {
			found = i;
			break;
		}
	}
	if(found < 0)
		return false;
	jobs.Remove(found);
	return Save(workspace_dir, jobs);
}

bool CronScheduler::Enable(const String& workspace_dir, const String& id, bool enabled, String& error) {
	error.Clear();
	Vector<CronJob> jobs;
	if(!Load(workspace_dir, jobs))
		return false;
	int found = -1;
	for(int i = 0; i < jobs.GetCount(); i++) {
		if(jobs[i].id == id) {
			found = i;
			break;
		}
	}
	if(found < 0) {
		error = "Cron job not found: " + id;
		return false;
	}
	jobs[found].enabled = enabled;
	if(!Save(workspace_dir, jobs)) {
		error = "Failed to save cron store";
		return false;
	}
	return true;
}

Vector<CronJob> CronScheduler::RunDue(const String& workspace_dir, int64 now_epoch) {
	Vector<CronJob> executed;
	Vector<CronJob> jobs;
	if(!Load(workspace_dir, jobs))
		return executed;
	for(int i = 0; i < jobs.GetCount(); i++) {
		CronJob& job = jobs[i];
		if(!job.enabled || job.next_run > now_epoch)
			continue;
		CronJob copy = job;
		if(job.kind == "shell") {
			Vector<String> bash_args;
			bash_args.Add("-c");
			bash_args.Add(copy.command);
			const char* cd = workspace_dir.IsEmpty() ? NULL : ~workspace_dir;
			LocalProcess process;
			if(process.Start("bash", bash_args, NULL, cd)) {
				String out;
				int exit_code = process.Finish(out);
				if(exit_code != 0)
					out.Clear();
			}
		}
		else if(job.kind == "task") {
			if(WhenTaskJob)
				WhenTaskJob(copy);
		}
		job.next_run = now_epoch + (int64)job.interval_mins * 60;
		job.run_count++;
		executed.Add(job);
	}
	Save(workspace_dir, jobs);
	return executed;
}

Vector<String> CronCreateTool::GetAliases() const {
	Vector<String> a;
	a.Add("cronCreate");
	return a;
}

String CronCreateTool::GetDescription() const {
	return "Create a persistent cron job. Parameters: name (string, required), kind (string: 'shell' or 'task', required), command (string, required for shell), prompt (string, required for task), interval_mins (number, required, >= 1), id (string, optional), enabled (boolean-ish, optional, default true).";
}

ValueMap CronCreateTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("name", CronStringParam("Short job name (required)."));
	properties.Add("kind", CronStringParam("Job kind: 'shell' or 'task' (required)."));
	properties.Add("command", CronStringParam("Shell command line (required for shell jobs)."));
	properties.Add("prompt", CronStringParam("Agent task prompt (required for task jobs)."));
	properties.Add("interval_mins", CronNumberParam("Run interval in minutes (required, at least 1)."));
	properties.Add("id", CronStringParam("Optional explicit job id; generated when omitted."));
	properties.Add("enabled", CronStringParam("boolean-ish accepted as string \"true\"/\"false\" or number: "
		"enable the job immediately (default true)."));
	ValueArray required;
	required.Add("name");
	required.Add("kind");
	required.Add("interval_mins");
	return CronToolJsonSchema(properties, required);
}

Value CronCreateTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String name = TrimBoth(AsString(args["name"]));
	String kind = AsString(args["kind"]);
	String command = AsString(args["command"]);
	String prompt = AsString(args["prompt"]);
	String id = AsString(args["id"]);
	if(IsNull(args["interval_mins"]))
		return "Error: missing required parameter 'interval_mins'.";
	int interval_mins = max(1, (int)args["interval_mins"]);
	bool enabled = true;
	Value ev = args["enabled"];
	if(!ev.IsVoid()) {
		String es = AsString(ev);
		enabled = (es == "true" || es == "1" || (int)ev != 0);
	}
	CronJob job;
	job.name = name;
	job.kind = kind;
	job.command = command;
	job.prompt = prompt;
	job.id = id;
	job.interval_mins = interval_mins;
	job.enabled = enabled;
	String error;
	String id_out = CronScheduler::Add(workspace_dir, job, error);
	if(id_out.IsEmpty())
		return "Error: " + error;
	return "Cron job created: " + id_out + " (" + kind + ", every " + Format("%d", interval_mins) + " min).";
}

Vector<String> CronListTool::GetAliases() const {
	Vector<String> a;
	a.Add("cronList");
	return a;
}

String CronListTool::GetDescription() const {
	return "List persistent cron jobs with id, name, kind, interval, enabled flag and next run time.";
}

ValueMap CronListTool::GetParametersSchema() const {
	ValueMap properties;
	ValueArray required;
	return CronToolJsonSchema(properties, required);
}

Value CronListTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	Vector<CronJob> jobs;
	CronScheduler::Load(workspace_dir, jobs);
	if(jobs.IsEmpty())
		return "No cron jobs.";
	StringBuffer sb;
	for(int i = 0; i < jobs.GetCount(); i++) {
		const CronJob& job = jobs[i];
		sb << job.id << " | " << job.name << " | " << job.kind << " | every "
			<< Format("%d", job.interval_mins) << " min | "
			<< (job.enabled ? "enabled" : "disabled") << " | next_run "
			<< AsString(job.next_run) << " | runs " << Format("%d", job.run_count) << "\n";
	}
	return String(sb);
}

Vector<String> CronDeleteTool::GetAliases() const {
	Vector<String> a;
	a.Add("cronDelete");
	return a;
}

String CronDeleteTool::GetDescription() const {
	return "Delete a persistent cron job by id.";
}

ValueMap CronDeleteTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("id", CronStringParam("Cron job id to delete."));
	ValueArray required;
	required.Add("id");
	return CronToolJsonSchema(properties, required);
}

Value CronDeleteTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String id = AsString(args["id"]);
	if(id.IsEmpty())
		return "Error: missing required parameter 'id'.";
	if(!CronScheduler::Remove(workspace_dir, id))
		return "Error: cron job not found: " + id + ".";
	return "Cron job deleted: " + id + ".";
}

END_UPP_NAMESPACE
