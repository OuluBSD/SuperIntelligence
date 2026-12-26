/*! \file Post.h
    Broker delivery for the squawk digest (F2 migration phase 3).

    Port of the retired squawk/squawk_post_broker.py chunk-and-post
    contract on top of AgentSessionRuntime::RequestBroker, which already
    owns the Windows loopback-TCP / endpoint-descriptor client path.
*/
#ifndef SQUAWKFEED_POST_H
#define SQUAWKFEED_POST_H

#include <Core/Core.h>

namespace SquawkFeed {

	// Split raw digest text into broker-safe parts (<= 14 KiB each, cut
	// only at "## channel" section boundaries, never mid-line). Returns
	// the parts WITH their "[squawk digest part i/N]" labels when more
	// than one is needed, or the untouched text when it fits alone.
	Upp::Vector<Upp::String> SplitDigestParts(const Upp::String& text);

	// Post every part sequentially via the broker. Returns true when all
	// parts were accepted (ok == "true"); error carries the failure reason.
	// The input file is never modified -- retry-safety contract.
	bool PostDigestText(const Upp::String& text, const Upp::String& socket_path,
	                    const Upp::String& recipient, Upp::String& error);

}

#endif