/*! \file main.cpp
    SquawkFeed CLI -- F2 squawk processing verbs (migration phases 1-2 of
    Overlook tmp doc 31). Verbs:

      normalize <file.vtt>...   VTT -> <stem>.txt beside each input
      digest [flags]            delta-aware observation digest builder
      post [--socket F] <md> [recipient]   broker delivery (phase 3)
*/

#include <limits.h>
#include <stdlib.h>

#include <SquawkFeed/Normalizer.h>
#include <SquawkFeed/DigestBuilder.h>
#include <SquawkFeed/Post.h>

using namespace Upp;
using namespace SquawkFeed;

static void PrintUsage()
{
	Cout() << "SquawkFeed <verb> [args]\n"
	       << "  normalize <file.vtt>...          write <stem>.txt beside each input\n"
	       << "  digest [--days N] [--excerpt C] [--full] [--corpus D] [--outbox D]\n"
	       << "                                 [--state F] build one delta digest\n"
	       << "  post [--socket F] <digest.md> [recipient]\n"
	       << "                                 deliver via the session broker\n";
}

static String TranscriptPathFor(const String& vtt_path)
	// Python parity: Path.with_suffix('.txt') replaces the LAST extension
	// only ("a.b.vtt" -> "a.b.txt"); no-dot names just get ".txt".
	// Manual path split -- avoids FS-helper API drift in this fork.
{
	String prefix; // directory portion including its trailing separator
	String name    = vtt_path;
	int sep = -1;
	for(int i = 0; i < (int)vtt_path.GetLength(); i++) {
		char c = vtt_path[i];
		if(c == '/' || c == '\\')
			sep = i;
	}
	if(sep >= 0) {
		prefix = vtt_path.Mid(0, sep + 1);
		name   = vtt_path.Mid(sep + 1);
	}
	int dot = -1;
	for(int i = (int)name.GetLength() - 1; i >= 0; i--) {
		if(name[i] == '.') {
			dot = i;
			break;
		}
	}
	if(dot >= 0)
		name = name.Mid(0, dot);
	return prefix + name + ".txt";
}

static int RunNormalize(const Vector<String>& args)
{
	if(args.GetCount() == 0) {
		Cerr() << "SquawkFeed normalize: no .vtt files given\n";
		PrintUsage();
		return 2;
	}
	int ok = 0, fail = 0;
	for(int i = 0; i < args.GetCount(); i++) {
		const String& src = args[i];
		if(!FileExists(src)) {
			Cerr() << "FAIL " << src << ": cannot read\n";
			fail++;
			continue;
		}
		String data = LoadFile(src); // raw bytes kept verbatim; corpus is well-formed UTF-8
		String out_path = TranscriptPathFor(src);
		if(!SaveFile(out_path, NormalizeVtt(data))) {
			Cerr() << "FAIL " << src << ": cannot write " << out_path << "\n";
			fail++;
			continue;
		}
		Cout() << "OK " << src << " -> " << out_path << "\n";
		ok++;
	}
	Cout() << ok << " converted, " << fail << " failed\n";
	return fail ? 1 : 0;
}

// Strict integer parse for flag values (argparse rejects non-integers too).
static bool SfParseInt(const String& s, int& out)
{
	const char *p = s;
	char *end = nullptr;
	long long v = strtoll(p, &end, 10);
	if(end == p || *end != '\0' || v < INT_MIN || v > INT_MAX)
		return false;
	out = (int)v;
	return true;
}

// Flag parser shared by the value-taking digest flags: accepts both
// "--flag value" and "--flag=value", mirroring argparse. Returns false on
// unknown/malformed input after reporting to Cerr.
static bool DbTakeValue(const Vector<String>& args, int& i, const char *name,
                        const char *&value)
{
	String pref = String("--") + name;
	const String& a = args[i];
	if(a == pref) {
		if(i + 1 >= args.GetCount()) {
			Cerr() << "SquawkFeed digest: " << pref << " requires a value\n";
			return false;
		}
		value = ~args[++i];
		return true;
	}
	if(a.StartsWith(pref + "=")) {
		value = ~a.Mid((int)pref.GetLength() + 1);
		return true;
	}
	return false;
}

static int RunDigest(const Vector<String>& args)
{
	DigestOptions opts;
	for(int i = 0; i < args.GetCount(); ) {
		const String& a = args[i];
		const char *val = nullptr;
		if(a == "--full") {
			opts.full = true;
			i++;
			continue;
		}
		// --max-bytes is accepted-and-ignored on purpose: the Python tool
		// defined it but never read it; keeping it preserves CLI parity for
		// any invocation that still passes it.
		if(a == "--days" || a.StartsWith("--days=")) {
			if(!DbTakeValue(args, i, "days", val))
				return 2;
			if(!SfParseInt(String(val), opts.days)) {
				Cerr() << "SquawkFeed digest: invalid integer '" << val << "' for --days\n";
				return 2;
			}
			i++;
			continue;
		}
		if(a == "--excerpt" || a.StartsWith("--excerpt=")) {
			if(!DbTakeValue(args, i, "excerpt", val))
				return 2;
			if(!SfParseInt(String(val), opts.excerpt)) {
				Cerr() << "SquawkFeed digest: invalid integer '" << val << "' for --excerpt\n";
				return 2;
			}
			i++;
			continue;
		}
		if(a == "--max-bytes" || a.StartsWith("--max-bytes=")) {
			if(!DbTakeValue(args, i, "max-bytes", val))
				return 2;
			i++; // parsed, discarded (dead flag in the Python original)
			continue;
		}
		if(a == "--corpus" || a.StartsWith("--corpus=")) {
			if(!DbTakeValue(args, i, "corpus", val))
				return 2;
			opts.corpus = val;
			i++;
			continue;
		}
		if(a == "--outbox" || a.StartsWith("--outbox=")) {
			if(!DbTakeValue(args, i, "outbox", val))
				return 2;
			opts.outbox = val;
			i++;
			continue;
		}
		if(a == "--state" || a.StartsWith("--state=")) {
			if(!DbTakeValue(args, i, "state", val))
				return 2;
			opts.state = val;
			i++;
			continue;
		}
		Cerr() << "SquawkFeed digest: unrecognized argument " << a << "\n";
		PrintUsage();
		return 2;
	}

	DigestResult res = BuildDigest(opts);
	if(!res.ok) {
		Cerr() << "SquawkFeed digest: " << res.error << "\n";
		return 1;
	}
	// Stdout contract shared with squawk_pipeline.ps1 stage 3: one line
	// matching '(\d+) new videos' and one containing ' -> ' + md path.
	Cout() << "digest: " << res.new_videos << " new videos across "
	       << res.channels << " channels -> " << res.md_path << "\n";
	Cout() << "message size: " << res.md_bytes << " bytes\n";
	return 0;
}

static int RunPost(const Vector<String>& args)
{
	String socket_path;
	String md_path;
	String recipient;
	for(int i = 0; i < args.GetCount(); ) {
		const char *val = nullptr;
		if(args[i] == "--socket" || args[i].StartsWith("--socket=")) {
			if(!DbTakeValue(args, i, "socket", val))
				return 2;
			socket_path = val;
			i++;
			continue;
		}
		if(md_path.IsEmpty()) {
			md_path = args[i];
			i++;
			continue;
		}
		if(recipient.IsEmpty()) {
			recipient = args[i];
			i++;
			continue;
		}
		Cerr() << "SquawkFeed post: unexpected argument " << args[i] << "\n";
		PrintUsage();
		return 2;
	}
	if(md_path.IsEmpty() || !FileExists(md_path)) {
		Cerr() << "SquawkFeed post: digest file not found"
		       << (md_path.IsEmpty() ? String(" (none given)") : " " + md_path) << "\n";
		return 2;
	}

	// Recipient resolution matches the retired Python: argv wins, then env,
	// then the production default session id.
	if(recipient.IsEmpty())
		recipient = GetEnv("SQUAWK_RECIPIENT");
	if(recipient.IsEmpty())
		recipient = "digest-receiver";

	// Socket resolution: explicit flag > env > the same ConfigFile-relative
	// default SweAgentSend derives. The pipeline always sets SWEAGENT_SOCKET.
	if(socket_path.IsEmpty())
		socket_path = GetEnv("SWEAGENT_SOCKET");
	if(socket_path.IsEmpty())
		socket_path = AppendFileName(AppendFileName(
			GetFileFolder(ConfigFile("neutral_agent_sessions.json")),
			"agent-runtime"), "sessions.sock");

	String text = LoadFile(md_path); // CRLF preserved verbatim; broker text is raw bytes
	String error;
	if(!PostDigestText(text, socket_path, recipient, error)) {
		Cerr() << "SquawkFeed post: " << error
		       << " -- digest stays in place for retry\n";
		return 1;
	}
	return 0;
}

CONSOLE_APP_MAIN
{
	const Vector<String>& cmd = CommandLine(); // fork convention: excludes argv[0]
	if(cmd.IsEmpty()) {
		PrintUsage();
		SetExitCode(2);
		return;
	}
	const String& verb = cmd[0];
	Vector<String> rest;
	for(int i = 1; i < cmd.GetCount(); i++)
		rest.Add(cmd[i]);

	if(verb == "normalize") {
		SetExitCode(RunNormalize(rest));
		return;
	}
	if(verb == "digest") {
		SetExitCode(RunDigest(rest));
		return;
	}
	if(verb == "post") {
		SetExitCode(RunPost(rest));
		return;
	}
	if(verb == "--help" || verb == "-h") {
		PrintUsage();
		return;
	}
	Cerr() << "SquawkFeed: unknown verb " << verb << "\n";
	PrintUsage();
	SetExitCode(2);
}