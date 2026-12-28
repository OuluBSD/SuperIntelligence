#include "SweAgent.h"
#include "PlansTool.h"

#include <Manager/Manager.h>

NAMESPACE_UPP

namespace {

ValueMap PlansToolSchema(const ValueMap& properties, const ValueArray& required) {
	ValueMap schema;
	schema.Add("type", "object");
	schema.Add("properties", properties);
	schema.Add("required", required);
	return schema;
}

// The store for one operation: root from the manager config (or the test knobs),
// every project loaded. nullptr when no root resolves at all.
ManagerStore *PlansStoreFor(String& error) {
	static ManagerStore store;
	static String loaded_for;
	String root = SweMemoryStore::PlansRoot();
	if(root.IsEmpty()) {
		error = "no Plans root is configured; ask the user to set one with 'mgr config set root <path>'";
		return nullptr;
	}
	if(loaded_for != root) {
		store.SetRootDir(root);
		store.ApplyConfigBindings();
		store.LoadAll();
		loaded_for = root;
	}
	return &store;
}

// The project a parameter names, falling back to the session's project tag and
// then to the workspace's own project.
String ResolveProject(const String& project_param, const String& project_tag,
                      const String& workspace_dir, ManagerStore& store, String& error) {
	String slug = TrimBoth(project_param);
	if(slug.IsEmpty())
		slug = SweMemoryStore::ProjectSlugForTag(project_tag);
	if(slug.IsEmpty() && !workspace_dir.IsEmpty())
		slug = SweMemoryStore::ProjectSlugForWorkspace(workspace_dir);
	if(slug.IsEmpty()) {
		error = project_tag.IsEmpty()
		      ? "no project given and the workspace does not resolve to one; pass 'project' as <org>/<repo>"
		      : "the session's project tag does not name a registered project";
		return String();
	}
	slug = store.ResolveProjectSlug(slug);
	if(slug.IsEmpty()) {
		error = "unknown project: " + (project_param.IsEmpty() ? project_tag : TrimBoth(project_param));
		return String();
	}
	return slug;
}

const Task *FindTaskRow(ManagerStore& store, const String& slug, int seq) {
	for(const Task* t : store.TasksFor(slug))
		if(t->seq == seq)
			return t;
	return nullptr;
}

}

Vector<String> PlansTasksTool::GetAliases() const {
	Vector<String> a;
	a.Add("todo_list");
	return a;
}

String PlansTasksTool::GetDescription() const {
	return "List a managed project's phases, tasks and their status, or show one task in full. Parameters: "
	       "project (string, optional: <org>/<repo>; defaults to the session's project tag, then the focused workspace's project), phase "
	       "(number, optional filter), seq (number, optional: print that task's full description, instructions "
	       "and result). Read-only.";
}

ValueMap PlansTasksTool::GetParametersSchema() const {
	ValueMap properties;
	ValueMap project_p;
	project_p.Add("type", "string");
	project_p.Add("description", "Project slug <org>/<repo>; omitted means the session's project tag, then the focused workspace's project.");
	properties.Add("project", project_p);
	ValueMap phase_p;
	phase_p.Add("type", "number");
	phase_p.Add("description", "Only list tasks of this phase.");
	properties.Add("phase", phase_p);
	ValueMap seq_p;
	seq_p.Add("type", "number");
	seq_p.Add("description", "Show this task's full record instead of listing.");
	properties.Add("seq", seq_p);
	ValueArray required;
	return PlansToolSchema(properties, required);
}

Value PlansTasksTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String error;
	ManagerStore* store = PlansStoreFor(error);
	if(!store)
		return "Error: " + error + ".";
	String slug = ResolveProject(AsString(args["project"]), session_ctx.project_tag, workspace_dir, *store, error);
	if(slug.IsEmpty())
		return "Error: " + error + ".";

	int seq = (int)(IsNull(args["seq"]) ? Value(0) : args["seq"]);
	if(seq > 0) {
		const Task* t = FindTaskRow(*store, slug, seq);
		if(!t)
			return Format("No task #%d in %s.", seq, slug);
		StringBuffer sb;
		sb << Format("Task #%d: %s\nStatus: %s\nPhase: %d\nUrgency: %d%s\nParticipation: %s\nNext: %s\n\n",
		          t->seq, t->title, t->status.IsEmpty() ? "open" : t->status, t->phase_seq,
		          t->urgency == 0 ? 3 : t->urgency,
		          t->urgency_note.IsEmpty() ? String() : " (" + t->urgency_note + ")",
		          t->participation,
		          t->link_next_task == 0 ? String("-") : AsString(t->link_next_task));
		if(!t->description.IsEmpty())
			sb << "Description:\n" << t->description << "\n\n";
		if(!t->instructions.IsEmpty())
			sb << "Instructions:\n" << t->instructions << "\n\n";
		sb << "Result:\n" << (t->result.IsEmpty() ? String("(empty)") : t->result);
		return String(sb);
	}

	int phase = (int)(IsNull(args["phase"]) ? Value(0) : args["phase"]);
	const Project* p = store->FindProject(slug);
	StringBuffer sb;
	sb << Format("%s", slug);
	if(p && !p->description.IsEmpty())
		sb << " - " << p->description;
	sb << "\n";
	// Tasks whose phase_seq matches no listed phase (hand-written JSON with a string
	// "phase", or a moved-away seq) used to vanish from every section -- a supervisor
	// would conclude "no tasks". List them under their real phase_seq instead.
	Vector<int> filed;
	for(const Phase* ph : store->PhasesFor(slug)) {
		filed.Add(ph->seq); // every real phase counts as filed, even outside the filter below
		if(phase > 0 && ph->seq != phase)
			continue;
		filed.Add(ph->seq);
		sb << Format("ph%d %s\n", ph->seq, ph->title);
		bool any = false;
		for(const Task* t : store->TasksForPhase(slug, ph->seq)) {
			any = true;
			sb << Format("  #%d [%s] %s (u%d)\n", t->seq,
			             t->status.IsEmpty() ? "open" : t->status, t->title,
			             t->urgency == 0 ? 3 : t->urgency);
		}
		if(!any)
			sb << "  (no tasks)\n";
	}
	for(const Task* t : store->TasksFor(slug)) {
		bool known = false;
		for(int s : filed)
			if(s == t->phase_seq) known = true;
		if(!known)
			sb << Format("UNFILED #%d [phase_seq:%d] [%s] %s (u%d)\n", t->seq, t->phase_seq,
			             t->status.IsEmpty() ? "open" : t->status, t->title,
			             t->urgency == 0 ? 3 : t->urgency);
	}
	return String(sb);
}

Vector<String> PlansTaskSetTool::GetAliases() const {
	Vector<String> a;
	a.Add("task_update");
	return a;
}

String PlansTaskSetTool::GetDescription() const {
	return "Change fields of one task in a managed project (native replacement for 'mgr set task'). Parameters: "
	       "project (string, optional like plans_tasks), seq (number, required), and any of status "
	       "('open', 'in-progress', 'done', 'blocked', 'cancelled'), result, instructions, title, description, "
	       "participation, urgency (number 1-5), phase (move the task to another phase). Writes ask first.";
}

ValueMap PlansTaskSetTool::GetParametersSchema() const {
	ValueMap properties;
	ValueMap project_p;
	project_p.Add("type", "string");
	project_p.Add("description", "Project slug <org>/<repo>; omitted means the session's project tag, then the focused workspace's project.");
	properties.Add("project", project_p);
	ValueMap seq_p;
	seq_p.Add("type", "number");
	seq_p.Add("description", "The task to change.");
	properties.Add("seq", seq_p);
	const char *fields[] = {"status", "result", "instructions", "title", "description", "participation"};
	for(const char* f : fields) {
		ValueMap fp;
		fp.Add("type", "string");
		fp.Add("description", String("New value for the task's ") + f + ".");
		properties.Add(f, fp);
	}
	ValueMap urgency_p;
	urgency_p.Add("type", "number");
	urgency_p.Add("description", "New urgency 1-5 (1 most urgent).");
	properties.Add("urgency", urgency_p);
	ValueMap phase_p;
	phase_p.Add("type", "number");
	phase_p.Add("description", "Move the task into this phase seq.");
	properties.Add("phase", phase_p);
	ValueArray required;
	required.Add("seq");
	return PlansToolSchema(properties, required);
}

Value PlansTaskSetTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String error;
	ManagerStore* store = PlansStoreFor(error);
	if(!store)
		return "Error: " + error + ".";
	int seq = (int)(IsNull(args["seq"]) ? Value(0) : args["seq"]);
	if(seq <= 0)
		return "Error: missing required parameter 'seq'.";
	String slug = ResolveProject(AsString(args["project"]), session_ctx.project_tag, workspace_dir, *store, error);
	if(slug.IsEmpty())
		return "Error: " + error + ".";
	const Task* t = FindTaskRow(*store, slug, seq);
	if(!t)
		return Format("Error: no task #%d in %s.", seq, slug);
	int phase_seq = t->phase_seq;

	StringBuffer out;
	bool failed = false;
	bool touched = false;
	auto apply = [&](const char* field) {
		if(IsNull(args[field]) || AsString(args[field]).IsEmpty())
			return;
		touched = true;
		Vector<String> cmd_args;
		cmd_args << slug << AsString(phase_seq) << AsString(seq) << String(field) << AsString(args[field]);
		if(CmdSetTask(*store, cmd_args, true) != 0) {
			failed = true;
			out << Format("%s: refused\n", field);
		}
		else {
			out << Format("%s: set\n", field);
			store->LoadAll();   // later fields see the fresh tree
			const Task* nt = FindTaskRow(*store, slug, seq);
			if(nt)
				phase_seq = nt->phase_seq;
		}
	};

	apply("title");
	apply("description");
	apply("instructions");
	apply("result");
	apply("status");
	apply("participation");
	if(!IsNull(args["urgency"])) {
		touched = true;
		int u = (int)args["urgency"];
		if(u < 1 || u > 5)
			out << "urgency: refused (needs 1-5)\n";
		else {
			Vector<String> cmd_args;
			cmd_args << slug << AsString(phase_seq) << AsString(seq) << "urgency" << AsString(u);
			if(CmdSetTask(*store, cmd_args, true) != 0) {
				failed = true;
				out << "urgency: refused\n";
			}
			else {
				out << Format("urgency: set to %d\n", u);
				store->LoadAll();
			}
		}
	}
	if(!IsNull(args["phase"])) {
		touched = true;
		int ph = (int)args["phase"];
		Vector<String> cmd_args;
		cmd_args << slug << AsString(phase_seq) << AsString(seq) << "phase" << AsString(ph);
		if(CmdSetTask(*store, cmd_args, true) != 0) {
			failed = true;
			out << "phase: refused\n";
		}
		else {
			out << Format("phase: moved to %d\n", ph);
			store->LoadAll();
		}
	}
	if(!touched)
		return "Nothing to change: pass at least one field besides 'seq'.";
	if(failed)
		return "Error: some fields were refused.\n" + String(out);
	return String(out);
}

END_UPP_NAMESPACE