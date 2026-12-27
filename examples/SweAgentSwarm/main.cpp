// Task 10 O1 driver: run a bounded swarm over the Plans work queue through the
// SwarmOrchestrator. ONE parameter picks the backend (Seppo Q1): --transport
// thread keeps every worker in-process; --transport process gives each worker
// its own SweAgentBrokerHost --daemon backend (slow stack). With --adopt the
// backends are ALREADY RUNNING at the conventional locations under --process-root
// -- that is the tmux-monitor setup: boot daemons + SweAgentTui panes by hand
// (or via the proof script), then let this driver assign work over the wire.
//
//   SweAgentSwarm [--transport thread|process] [--workspace DIR]
//                 [--project org/repo] [--goals FILE] [--secs N]
//                 [--max-workers N] [--steps N] [--adopt] [--out FILE]
//
// Goals file: one worker per line, "name <TAB-or-spaces> brief"; '#' comments.
// Without --goals a single default worker is spawned to work the queue.
// Repeatable --task "title" feeds inline work items (proof runs without touching
// any real Plans queue); inline items win over --project when both are present.

#include <SweAgent/SweAgent.h>

using namespace Upp;

namespace {

void PrintUsage() {
	Cout() << "usage: SweAgentSwarm [--transport thread|process] [--workspace DIR]\n"
	          "                     [--project org/repo] [--goals FILE] [--secs N]\n"
	          "                     [--max-workers N] [--steps N] [--adopt] [--out FILE]\n"
	          "  --transport  thread (default) or process (one daemon backend per worker)\n"
	          "  --workspace  the ONE shared checkout workers edit (must already exist)\n"
	          "  --project    Plans slug whose task queue feeds assignment\n"
	          "  --goals      worker roster file (name + brief per line)\n"
	          "  --secs       wall budget for the whole run (default 600)\n"
	          "  --nudge-secs push a supervisor nudge to every worker this often (0 = off)\n"
	          "  --mailbox    consume the swarm mailbox under the Plans root during the run\n"
	          "  --adopt      process mode only: attach to daemons booted elsewhere at\n"
	          "               <process-root>/workers/<name>/sessions.json (tmux setup)\n"
	          "  --task       inline work item title (repeatable; wins over --project)\n";
}

String FindFlag(const Vector<String>& cmd, const char *flag, String fallback = String()) {
	for(int i = 0; i + 1 < cmd.GetCount(); i++)
		if(cmd[i] == flag)
			return cmd[i + 1];
	return fallback;
}

int FindInt(const Vector<String>& cmd, const char *flag, int fallback) {
	String v = FindFlag(cmd, flag);
	return v.IsEmpty() ? fallback : ScanInt(v);
}

bool HasFlag(const Vector<String>& cmd, const char *flag) {
	for(int i = 0; i < cmd.GetCount(); i++)
		if(cmd[i] == flag)
			return true;
	return false;
}

Vector<String> FindAll(const Vector<String>& cmd, const char *flag) {
	Vector<String> values;
	for(int i = 0; i + 1 < cmd.GetCount(); i++)
		if(cmd[i] == flag)
			values.Add(cmd[i + 1]);
	return values;
}

// Manual splitter: staged Core Split leaves vectors empty (Memory catalog).
Vector<String> ReadGoalLines(const String& path, String& error) {
	Vector<String> lines;
	String text = LoadFile(path);
	if(text.IsVoid()) {
		error = "cannot read the goals file " + path;
		return lines;
	}
	int start = 0;
	while(start <= text.GetCount()) {
		int nl = text.Find("\n", start);
		String line = nl >= 0 ? text.Mid(start, nl - start) : text.Mid(start);
		start = nl >= 0 ? nl + 1 : text.GetCount() + 1;
		// Manual trim incl. CR: staged Core keeps Replace/TrimBoth awkward here.
		String trimmed;
		int b = 0, e = line.GetCount();
		auto spacey = [](char c) {
			return c == ' ' || c == '\t' || c == '\r';
		};
		while(b < e && spacey(line[b]))
			b++;
		while(e > b && spacey(line[e - 1]))
			e--;
		trimmed = line.Mid(b, e - b);
		if(trimmed.IsEmpty() || trimmed.Left(1) == "#")
			continue;
		lines.Add(trimmed);
	}
	return lines;
}

}

CONSOLE_APP_MAIN {
	const Vector<String>& cmd = CommandLine();
	if(HasFlag(cmd, "--help") || HasFlag(cmd, "-h")) {
		PrintUsage();
		return;
	}
	String transport = FindFlag(cmd, "--transport", "thread");
	String workspace = FindFlag(cmd, "--workspace", ".");
	String project = FindFlag(cmd, "--project");
	String goals_file = FindFlag(cmd, "--goals");
	String out_path = FindFlag(cmd, "--out");
	int secs = FindInt(cmd, "--secs", 600);
	int max_workers = FindInt(cmd, "--max-workers", 4);
	int steps = FindInt(cmd, "--steps", 10);
	int nudge_secs = FindInt(cmd, "--nudge-secs", 0);
	bool adopt = HasFlag(cmd, "--adopt");
	String process_root = FindFlag(cmd, "--process-root");

	if(!DirectoryExists(workspace)) {
		Cerr() << "SweAgentSwarm: workspace '" << workspace << "' does not exist\n";
		SetExitCode(2);
		return;
	}
	if(transport != "thread" && transport != "process") {
		Cerr() << "SweAgentSwarm: --transport must be thread or process\n";
		SetExitCode(2);
		return;
	}

	SwarmConfig config;
	config.goal = "Assigned work from the project queue; use the context board before writes.";
	config.workspace_dir = workspace;
	config.plans_project = project;
	config.transport = transport;
	config.process_root = process_root;
	config.adopt_daemons = adopt;
	config.budget.max_run_seconds = secs;
	config.budget.max_workers = max_workers;
	config.budget.steps_per_worker = steps;
	config.nudge_every_secs = nudge_secs;
	config.swarm_mailbox = HasFlag(cmd, "--mailbox");

	Vector<String> tasks = FindAll(cmd, "--task");
	for(int i = 0; i < tasks.GetCount(); i++) {
		SwarmWorkItem item;
		item.seq = i + 1;
		item.title = tasks[i];
		item.description = "Inline proof item; reply with a short acknowledgment, no tool calls.";
		config.inline_items.Add(item);
	}

	if(goals_file.IsEmpty()) {
		SwarmWorkerSpec w;
		w.name = "swarm-worker";
		w.brief = "You are the swarm worker. Work the assigned tasks from the project queue; "
		          "claim each with plans_task_set and record results there.";
		w.workspace_dir = workspace;
		config.workers.Add(w);
	}
	else {
		String error;
		Vector<String> lines = ReadGoalLines(goals_file, error);
		if(!error.IsEmpty()) {
			Cerr() << "SweAgentSwarm: " << error << "\n";
			SetExitCode(2);
			return;
		}
		for(int i = 0; i < lines.GetCount(); i++) {
			String line = lines[i];
			int split = line.Find("\t");
			if(split < 0) { // first whitespace run separates name from brief
				for(int j = 0; j < line.GetCount(); j++)
					if(line[j] == ' ' || line[j] == '\t') {
						split = j;
						break;
					}
			}
			if(split <= 0 || split + 1 >= line.GetCount()) {
				Cerr() << "SweAgentSwarm: goals line needs 'name<space>brief': " << line << "\n";
				SetExitCode(2);
				return;
			}
			SwarmWorkerSpec w;
			w.name = TrimBoth(line.Left(split));
			w.brief = TrimBoth(line.Mid(split + 1));
			w.workspace_dir = workspace;
			config.workers.Add(w);
		}
	}

	// Slow-stack monitors: with process mode the worker sockets follow the catalog
	// convention, so print where a SweAgentTui would attach BEFORE the run starts.
	if(transport == "process") {
		String root = process_root.IsEmpty() ? String("(temp scratch)") : process_root;
		Cout() << "worker endpoints (attach a TUI with SWEAGENT_BROKER_SOCKET=<socket>):\n";
		for(int i = 0; i < config.workers.GetCount(); i++) {
			String dir = root + "/workers/" + config.workers[i].name;
			Cout() << "  " << config.workers[i].name << "\t" << dir
			       << "/agent-runtime/sessions.sock\n";
		}
	}

	SwarmOrchestrator orch;
	orch.WhenStatus = [&](const String& s) { Cout() << "status: " << s << "\n"; };
	SwarmResult result = orch.Run(config, Function<bool()>());

	StringBuffer js;
	js << "{\n  \"success\": " << (result.success ? "true" : "false")
	   << ",\n  \"status\": \"" << result.status << "\""
	   << ",\n  \"pushes_sent\": " << result.pushes_sent
	   << ",\n  \"pushes_queued\": " << result.pushes_queued
	   << ",\n  \"mails_delivered\": " << result.mails_delivered
	   << ",\n  \"board_consults\": " << result.board_consults
	   << ",\n  \"board_deferrals\": " << result.board_deferrals
	   << ",\n  \"wall_ms\": " << result.wall_ms
	   << ",\n  \"note\": \"" << result.note << "\""
	   << ",\n  \"undeliverable\": [";
	for(int i = 0; i < result.undeliverable.GetCount(); i++) {
		js << AsJSON(StoreAsJsonValue(result.undeliverable[i]));
		if(i + 1 < result.undeliverable.GetCount())
			js << ",";
	}
	js << "],\n  \"assignments\": [\n";
	for(int i = 0; i < result.assignments.GetCount(); i++) {
		js << "    " << AsJSON(StoreAsJsonValue(result.assignments[i]));
		if(i + 1 < result.assignments.GetCount())
			js << ",";
		js << "\n";
	}
	js << "  ]\n}\n";
	String text = String(js); // bench pattern: staged StringBuffer needs the explicit conversion
	Cout() << text;
	if(!out_path.IsEmpty())
		SaveFile(out_path, text);
	SetExitCode(result.success ? 0 : 1);
}