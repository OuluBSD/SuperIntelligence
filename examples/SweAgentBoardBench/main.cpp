// Cooperative-vs-container cost measurement (SuperIntelligence task 11 B3): the
// same multi-agent overlap workload runs three ways -- uncoordinated, coordinated
// through the ContextBoard, and (when a container runtime exists) one container
// per agent -- reporting wall time, peak RSS and iteration counts as JSON for
// the research writeup's cost-of-safety section. The container leg records an
// environment skip when podman/docker is absent; the cooperative legs are
// in-process and need nothing but the filesystem.
//
//   SweAgentBoardBench [--iters N] [--agents N] [--areas N] [--stress-lines N]
//                      [--mode base|board|podman|stress|all] [--out FILE]
//
// Deterministic workloads: identical inputs produce identical collision counts.

#include <SweAgent/SweAgent.h>

using namespace Upp;

namespace {

struct Metrics : Moveable<Metrics> {
	int64 wall_ms = 0;
	int64 rss_kb = 0;       // VmHWM at sample time
	int ops = 0;
	int yields = 0;         // collisions the board prevented
	int releases = 0;
	double op_avg_us = 0.0; // mean per-operation latency while running
};

int64 PeakRssKb() {
	String status = LoadFile("/proc/self/status");
	if(status.IsVoid())
		return -1;
	int pos = status.Find("VmHWM:");
	if(pos < 0)
		return -1;
	int i = pos + 6;
	while(i < status.GetCount() && (status[i] == ' ' || status[i] == '\t'))
		i++;
	int64 kb = 0;
	while(i < status.GetCount() && status[i] >= '0' && status[i] <= '9') {
		kb = kb * 10 + (status[i] - '0');
		i++;
	}
	return kb;
}

// One simulated agent pass: announce writes over a rotating area set, yield-or-
// proceed, release. The boardless leg skips every board call -- its accounting
// alone is the honest floor: coordination costs what it costs on top of that.
Metrics RunCoopLeg(ContextBoard* board, int agents, int iters, int areas) {
	Metrics m;
	double us_sum = 0.0;
	int timed = 0;
	int64 t0 = msecs();
	for(int a = 0; a < agents; a++) {
		String agent = Format("agent-%d", a);
		for(int k = 0; k < iters; k++) {
			String area = Format("repo/dir%d/file%d.txt", k % areas, (k / areas) % areas);
			m.ops++;
			if(!board)
				continue;
			int64 op_t0 = msecs();
			String error;
			ContextBoard::Verdict v =
				board->AnnounceWrite(agent, area, Vector<String>(), 0.5, 600, error);
			us_sum += (double)(msecs() - op_t0);
			timed++;
			if(v.kind == ContextBoard::VerdictKind::YIELD) {
				m.yields++;
				// A yielded writer stands down this round (a real orchestrator would
				// retry after jitter; counting IS the measurement here).
				continue;
			}
			String err2;
			board->Release(agent, area, true, err2);
			m.releases++;
		}
	}
	m.wall_ms = msecs() - t0;
	m.rss_kb = PeakRssKb();
	if(timed > 0)
		m.op_avg_us = us_sum / timed;
	return m;
}

// Probe digest: the verdict kinds a fixed probe set sees. Pruning must not change
// verdicts -- it drops settled history, never live state -- so the before/after
// digests must match exactly.
String ProbeDigest(ContextBoard& board, int probes) {
	String d;
	for(int i = 0; i < probes; i++) {
		String e;
		ContextBoard::Verdict v = board.Consult(Format("probe-%d", i),
		                       Format("pkg/mod%04d.go", i % 4), "write", e);
		d.Cat(v.kind == ContextBoard::VerdictKind::PROCEED ? 'P' : 'Y');
	}
	return d;
}

// Grows one journal to ~lines messages of REAL settled exchanges (each agent claims
// its own area per round and releases it -- a fixed-residue schedule would produce
// keys that only ever open OR only ever settle, leaving pruning nothing to drop),
// keeps the last partial round open on purpose, measures consult latency at that
// size, then proves pruning bounds the file without changing verdicts.
void RunStressLeg(int lines, String& js_out) {
	String root = AppendFileName(GetTempPath(), "sweagent_board_stress");
	DeleteFolderDeep(root);
	RealizeDirectory(root);
	ContextBoard board(root);
	int64 now = 100000;
	board.SetClock([&]() { return now; });

	String error;
	int live_owners = 4; // agents claim distinct areas; the trailing partial round stays open
	int64 append_ms = 0;
	{
		int64 t0 = msecs();
		// Each agent cycles [predict, predict, commit_ok]: releases ride on a period
		// (3) INDEPENDENT of the agent cycle (live_owners) -- coupling them would make
		// some keys commit-only and others predict-only, settling nothing.
		for(int i = 0; i < lines;) {
			now++;
			int owner = i % live_owners;
			BoardMessage msg;
			msg.agent = Format("s%d", owner);
			msg.area = Format("pkg/mod%04d.go", owner);
			msg.ttl = 1000000;
			msg.created = now;
			msg.kind = ((i / live_owners) % 3 == 2) ? String("commit_ok") : String("predict");
			if(!board.Append(msg, error))
				break;
			i++;
		}
		append_ms = msecs() - t0;
	}

	const int probes = 200;
	int64 q0 = msecs();
	String digest_before = ProbeDigest(board, probes);
	double consult_us_before = (double)(msecs() - q0) * 1000.0 / probes;

	int removed = board.Prune(now, error);
	String prune_error = error;

	int64 q1 = msecs();
	String digest_after = ProbeDigest(board, probes);
	double consult_us_after = (double)(msecs() - q1) * 1000.0 / probes;

	bool stable = digest_before == digest_after;
	int left = board.Journal().GetCount();
	StringBuffer js;
	js << "{\n  \"leg\": \"stress\",\n  \"stress_lines_requested\": " << lines
	   << ",\n  \"append_wall_ms\": " << append_ms
	   << ",\n  \"consult_avg_us_before_prune\": " << Format("%.1f", consult_us_before)
	   << ",\n  \"pruned_lines\": " << removed
	   << ",\n  \"prune_error\": \"" << prune_error << "\""
	   << ",\n  \"consult_avg_us_after_prune\": " << Format("%.1f", consult_us_after)
	   << ",\n  \"journal_lines_left\": " << left
	   << ",\n  \"verdicts_unchanged_by_prune\": " << (stable ? "true" : "false")
	   << ",\n  \"peak_rss_kb\": " << PeakRssKb() << "\n}\n";
	js_out.Cat(String(js));
	DeleteFolderDeep(root);
}

// Runtime discovery without spawning anything: walk PATH for an executable.
String FindContainerRuntime() {
	String path = GetEnv("PATH");
	int start = 0;
	while(start <= path.GetCount()) {
		int colon = path.Find(":", start);
		String dir = colon >= 0 ? path.Mid(start, colon - start) : path.Mid(start);
		start = colon >= 0 ? colon + 1 : path.GetCount() + 1;
		if(dir.IsEmpty())
			continue;
		if(FileExists(AppendFileName(dir, "podman")))
			return "podman";
		if(FileExists(AppendFileName(dir, "docker")))
			return "docker";
	}
	return String();
}

bool RunPodmanLeg(int iters, String& js_out) {
	String runtime = FindContainerRuntime();
	if(runtime.IsEmpty()) {
		js_out.Cat("{\n  \"leg\": \"podman\",\n  \"skipped\": true,\n"
		           "  \"reason\": \"no container runtime on this host (podman/docker absent)\",\n"
		           "  \"note\": \"install podman and rerun --mode podman for the isolation-cost numbers\"\n}\n");
		return false;
	}
	int64 t0 = msecs();
	for(int a = 0; a < 2; a++) {
		String image = runtime == "podman" ? String("localhost/bench:latest") : String("bench:latest");
		String cmdline = Format("%s run --rm %s sh -c 'i=0; while [ $i < %d ]; do "
		                        "printf x >> /tmp/bench-%d.dat; i=$((i+1)); done; rm -f /tmp/bench-%d.dat'",
		                        ~runtime, ~image, iters, a, a);
		LocalProcess process;
		if(!process.Start(cmdline))
			continue;
		while(process.IsRunning())
			Sleep(10);
	}
	StringBuffer js;
	js << "{\n  \"leg\": \"podman\",\n  \"wall_ms\": " << (msecs() - t0)
	   << ",\n  \"ops\": " << (2 * iters) << ",\n  \"peak_rss_kb\": " << PeakRssKb() << "\n}\n";
	js_out.Cat(String(js));
	return true;
}

void PrintUsage() {
	Cout() << "usage: SweAgentBoardBench [--iters N] [--agents N] [--areas N] [--stress-lines N]\n"
	          "                          [--mode base|board|podman|stress|all] [--out FILE]\n"
	          "  base    uncoordinated agents (floor, no board calls)\n"
	          "  board   cooperative board fencing\n"
	          "  podman  per-agent containers (environment skip when no runtime)\n"
	          "  stress  long-journal replay latency + prune correctness under load\n";
}

int FindInt(const Vector<String>& cmd, const char* flag, int fallback) {
	for(int i = 0; i + 1 < cmd.GetCount(); i++)
		if(cmd[i] == flag)
			return ScanInt(cmd[i + 1]);
	return fallback;
}

String FindStr(const Vector<String>& cmd, const char* flag) {
	for(int i = 0; i + 1 < cmd.GetCount(); i++)
		if(cmd[i] == flag)
			return cmd[i + 1];
	return String();
}

}

CONSOLE_APP_MAIN {
	const Vector<String>& cmd = CommandLine();
	if(cmd.GetCount() == 0) {
		PrintUsage();
		return;
	}
	int iters = FindInt(cmd, "--iters", 250);
	int agents = FindInt(cmd, "--agents", 4);
	int areas = FindInt(cmd, "--areas", 8);
	int stress_lines = FindInt(cmd, "--stress-lines", 6000);
	String mode = FindStr(cmd, "--mode");
	String out_path = FindStr(cmd, "--out");
	if(mode.IsEmpty())
		mode = "all";

	String report;
	if(mode == "base" || mode == "all") {
		Metrics m = RunCoopLeg(nullptr, agents, iters, areas);
		StringBuffer js;
		js << "{\n  \"leg\": \"base\",\n  \"wall_ms\": " << m.wall_ms
		   << ",\n  \"peak_rss_kb\": " << m.rss_kb << ",\n  \"ops\": " << m.ops
		   << ",\n  \"note\": \"uncoordinated floor: no board calls at all\"\n}\n";
		report.Cat(String(js));
	}
	if(mode == "board" || mode == "all") {
		String root = AppendFileName(GetTempPath(), "sweagent_board_bench_root");
		DeleteFolderDeep(root);
		RealizeDirectory(root);
		ContextBoard board(root);
		Metrics m = RunCoopLeg(&board, agents, iters, areas);
		StringBuffer js;
		js << "{\n  \"leg\": \"board\",\n  \"wall_ms\": " << m.wall_ms
		   << ",\n  \"peak_rss_kb\": " << m.rss_kb << ",\n  \"ops\": " << m.ops
		   << ",\n  \"yields\": " << m.yields << ",\n  \"releases\": " << m.releases
		   << ",\n  \"announce_release_avg_us\": " << Format("%.1f", m.op_avg_us)
		   << ",\n  \"journal_lines\": " << board.Journal().GetCount() << "\n}\n";
		report.Cat(String(js));
		DeleteFolderDeep(root);
	}
	if(mode == "podman" || mode == "all")
		RunPodmanLeg(iters, report);
	if(mode == "stress" || mode == "all")
		RunStressLeg(stress_lines, report);

	Cout() << report;
	if(!out_path.IsEmpty())
		SaveFile(out_path, report);
}