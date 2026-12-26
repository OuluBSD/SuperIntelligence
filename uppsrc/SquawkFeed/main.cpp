/*! \file main.cpp
    SquawkFeed CLI -- F2 squawk processing verbs (migration phase 1 of
    Overlook tmp doc 31). Verbs:

      normalize <file.vtt>...   VTT -> <stem>.txt beside each input
      digest                    (phase 2 -- delta digest builder)
      post <digest.md> <rcpt>   (phase 3 -- broker delivery)

    Only `normalize` exists so far; the other verbs are announced stubs
    so the pipeline can point at this exe before each phase lands.
*/

#include "Normalizer.h"

using namespace Upp;
using namespace SquawkFeed;

static void PrintUsage()
{
	Cout() << "SquawkFeed <verb> [args]\n"
	       << "  normalize <file.vtt>...        write <stem>.txt beside each input\n"
	       << "  digest [--days N] [...]        (not implemented yet -- phase 2)\n"
	       << "  post <digest.md> <recipient>   (not implemented yet -- phase 3)\n";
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
	if(verb == "digest" || verb == "post") {
		Cerr() << "SquawkFeed " << verb << ": not implemented yet (migration phases 2/3).\n";
		SetExitCode(2);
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