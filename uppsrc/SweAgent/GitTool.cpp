#include "SweAgent.h"
#include "GitTool.h"

NAMESPACE_UPP

static ValueMap GitToolJsonSchema(const ValueMap& properties, const ValueArray& required) {
	ValueMap schema;
	schema.Add("type", "object");
	schema.Add("properties", properties);
	schema.Add("required", required);
	return schema;
}

static ValueMap GitStringParam(const String& description) {
	ValueMap p;
	p.Add("type", "string");
	p.Add("description", description);
	return p;
}

static String TruncateOutput(const String& s, int max_chars = 4000) {
	if(s.GetCount() <= max_chars)
		return s;
	return s.Left(max_chars) + "\n...(truncated)";
}

static String RunGit(const String& workspace_dir, const Vector<String>& git_args, int& exit_code) {
	StringBuffer sb;
	sb << "git";
	for(int i = 0; i < git_args.GetCount(); i++)
		sb << " '" << git_args[i] << "'";
	Vector<String> bash_args;
	bash_args.Add("-c");
	bash_args.Add(String(sb));
	LocalProcess process;
	const char* cd = workspace_dir.IsEmpty() ? NULL : ~workspace_dir;
	if(!process.Start("bash", bash_args, NULL, cd)) {
		exit_code = -1;
		return "Error: failed to start git.";
	}
	String out;
	exit_code = process.Finish(out);
	return out;
}

Vector<String> GitTool::GetAliases() const {
	Vector<String> a;
	a.Add("git_tool");
	return a;
}

String GitTool::GetDescription() const {
	return "Run read-only git inspection and git-worktree management commands in the workspace. "
	       "Operations: status, diff, log, branch, worktree_add, worktree_list, worktree_remove, "
	       "worktree_prune. Never commits, pushes or touches the index.";
}

ValueMap GitTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("operation", GitStringParam("One of: status, diff, log, branch, worktree_add, "
		"worktree_list, worktree_remove, worktree_prune."));
	properties.Add("path", GitStringParam("Worktree path for worktree_add / worktree_remove (relative to "
		"workspace); branch/commit-ish for diff and log (optional)."));
	properties.Add("branch", GitStringParam("Branch or commit-ish: required by worktree_add; optional "
		"start-point for worktree_add; commit range for log/diff."));
	properties.Add("force", GitStringParam("boolean-ish accepted as string \"true\"/\"false\" or number: "
		"for worktree_remove to delete dirty worktrees."));
	ValueArray required;
	required.Add("operation");
	return GitToolJsonSchema(properties, required);
}

Value GitTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	static const char *known_operations[] = {
		"status", "diff", "log", "branch",
		"worktree_add", "worktree_list", "worktree_remove", "worktree_prune"
	};
	String operation = AsString(args["operation"]);
	if(operation.IsEmpty())
		return "Error: missing required parameter 'operation'.";
	bool known = false;
	for(int i = 0; i < (int)(sizeof(known_operations) / sizeof(known_operations[0])); i++)
		if(operation == known_operations[i])
			known = true;
	if(!known)
		return "Error: unknown operation '" + operation + "'.";

	String branch = AsString(args["branch"]);
	String path = AsString(args["path"]);
	if(branch.Find('\'') >= 0)
		return "Error: invalid character in parameter 'branch'.";
	if(path.Find('\'') >= 0)
		return "Error: invalid character in parameter 'path'.";

	bool force = false;
	Value fv = args["force"];
	if(!fv.IsVoid()) {
		String fs = AsString(fv);
		force = (fs == "true" || fs == "1" || (int)fv != 0);
	}

	int exit_code = 0;
	String output;
	Vector<String> git_args;

	if(operation == "status") {
		git_args.Add("--no-optional-locks");
		git_args.Add("status");
		git_args.Add("--porcelain=v1");
		git_args.Add("-b");
		output = RunGit(workspace_dir, git_args, exit_code);
		if(exit_code != 0)
			return "Error: git status failed:\n" + output;
		Vector<String> status_lines = Split(output, '\n');
		StringBuffer status_body;
		for(int i = 0; i < status_lines.GetCount(); i++)
			if(!TrimBoth(status_lines[i]).StartsWith("##"))
				status_body << status_lines[i] << "\n";
		if(TrimBoth(String(status_body)).IsEmpty())
			return "Git status: clean.";
		return TruncateOutput(output);
	}
	if(operation == "diff") {
		git_args.Add("--no-optional-locks");
		git_args.Add("diff");
		if(!branch.IsEmpty())
			git_args.Add(branch);
		output = RunGit(workspace_dir, git_args, exit_code);
		if(exit_code != 0)
			return "Error: git diff failed:\n" + output;
		if(output.IsEmpty())
			return "No changes.";
		return TruncateOutput(output);
	}
	if(operation == "log") {
		git_args.Add("--no-optional-locks");
		git_args.Add("log");
		git_args.Add("--oneline");
		git_args.Add("-n");
		git_args.Add("20");
		if(!branch.IsEmpty())
			git_args.Add(branch);
		output = RunGit(workspace_dir, git_args, exit_code);
		if(exit_code != 0)
			return "Error: git log failed:\n" + output;
		if(output.IsEmpty())
			return "No commits.";
		return TruncateOutput(output);
	}
	if(operation == "branch") {
		git_args.Add("--no-optional-locks");
		git_args.Add("branch");
		git_args.Add("--list");
		git_args.Add("-a");
		output = RunGit(workspace_dir, git_args, exit_code);
		if(exit_code != 0)
			return "Error: git branch failed:\n" + output;
		if(output.IsEmpty())
			return "No branches.";
		return TruncateOutput(output);
	}
	if(operation == "worktree_add") {
		if(path.IsEmpty())
			return "Error: missing required parameter 'path' for operation 'worktree_add'.";
		if(branch.IsEmpty())
			return "Error: missing required parameter 'branch' for operation 'worktree_add'.";
		if(path.StartsWith("/") || path.Find("..") >= 0 || path.Find('\\') >= 0)
			return "Error: invalid path for operation 'worktree_add'.";
		Vector<String> probe;
		probe.Add("rev-parse");
		probe.Add("--verify");
		probe.Add("--quiet");
		probe.Add("refs/heads/" + branch);
		int probe_exit = 0;
		RunGit(workspace_dir, probe, probe_exit);
		git_args.Add("worktree");
		git_args.Add("add");
		if(probe_exit != 0) {
			git_args.Add("-b");
			git_args.Add(branch);
			git_args.Add(path);
		}
		else {
			git_args.Add(path);
			git_args.Add(branch);
		}
		output = RunGit(workspace_dir, git_args, exit_code);
		if(exit_code != 0)
			return "Error: git worktree add failed:\n" + output;
		return "Worktree added at " + path + " (branch " + branch + ").";
	}
	if(operation == "worktree_list") {
		git_args.Add("worktree");
		git_args.Add("list");
		git_args.Add("--porcelain");
		output = RunGit(workspace_dir, git_args, exit_code);
		if(exit_code != 0)
			return "Error: git worktree list failed:\n" + output;
		if(output.IsEmpty())
			return "No worktrees.";
		return TruncateOutput(output);
	}
	if(operation == "worktree_remove") {
		if(path.IsEmpty())
			return "Error: missing required parameter 'path' for operation 'worktree_remove'.";
		git_args.Add("worktree");
		git_args.Add("remove");
		if(force)
			git_args.Add("--force");
		git_args.Add(path);
		output = RunGit(workspace_dir, git_args, exit_code);
		if(exit_code != 0)
			return "Error: git worktree remove failed:\n" + output;
		return "Worktree removed: " + path + ".";
	}
	if(operation == "worktree_prune") {
		git_args.Add("worktree");
		git_args.Add("prune");
		git_args.Add("-v");
		output = RunGit(workspace_dir, git_args, exit_code);
		if(exit_code != 0)
			return "Error: git worktree prune failed:\n" + output;
		if(output.IsEmpty())
			return "Worktree metadata pruned.";
		return output;
	}
	return String();
}

END_UPP_NAMESPACE
