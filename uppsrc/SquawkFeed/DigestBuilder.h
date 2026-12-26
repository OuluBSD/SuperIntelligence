/*! \file DigestBuilder.h
    Delta-aware digest builder for the squawk corpus (F2 migration phase 2).

    Byte-faithful port of the retired squawk/squawk_digest.py: walks the
    harvested corpus, filters already-reported videos through a watermark
    file, and emits an observation-class markdown digest plus a structured
    JSON twin. See Overlook tmp doc 31 section D1 and tmp doc 32 (worklog).
*/
#ifndef SQUAWKFEED_DIGESTBUILDER_H
#define SQUAWKFEED_DIGESTBUILDER_H

#include <Core/Core.h>

namespace SquawkFeed {

	struct DigestOptions {
		Upp::String corpus = R"~(C:\Users\sblo\squawk\corpus)~";
		Upp::String outbox = R"~(C:\Users\sblo\squawk\outbox)~";
		Upp::String state  = R"~(C:\Users\sblo\squawk\state\last_sent.json)~";
		int    days    = 0;     // 0 = no upload-date cutoff
		int    excerpt = 160;   // preview codepoints before truncation
		bool   full    = false; // ignore watermark, rebuild whole-corpus view
	};

	struct DigestResult {
		int    new_videos   = 0; // total entries across sections
		int    channels     = 0; // sections emitted
		int    md_bytes     = 0; // UTF-8 byte size of the markdown body
		Upp::String md_path;          // where the .md landed
		bool   ok           = false;
		Upp::String error;
	};

	// Build one digest run. Writes <stamp>-digest.{md,json} into opts.outbox
	// and updates the watermark unless opts.full. Returns ok=false with a
	// human-readable error on fatal I/O problems only.
	DigestResult BuildDigest(const DigestOptions& opts);

}

#endif
