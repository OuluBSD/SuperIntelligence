#ifndef _SweAgent_EconFeedTool_h_
#define _SweAgent_EconFeedTool_h_

// Economic-calendar / market-news bridge foundation (Overlook mgr task 6/13 F1, S2).
//
// Feed contract (JSONL -- one JSON object per line, UTF-8):
//   ts        number  epoch seconds UTC                REQUIRED, must be > 0
//   title     string                                REQUIRED, non-blank
//   kind      string  "calendar" | "news"            missing -> "calendar"
//   currency  string  ISO-ish code, "" = multi/uncoded (filters case-insensitive)
//   impact    number  0 none, 1 low, 2 medium, 3 high  missing -> 0
//   forecast / previous / actual  strings, may be "" or "-" (kept verbatim)
//   source    string  provenance label ("ff-calmeta", "aria-live", ...)
// Unknown keys are ignored. Blank lines and lines starting with '#' are skipped.
// A line that fails to parse OR lacks ts/title counts as bad (reported, skipped).
//
// Producers (later increments of 6/13): OverlookCli calendar-export verb reading
// CalendarCommon's store; ff-crawl derived stores under /musiikki or ~/ff-crawl.
// Consumer: EconFeedTool below + tests/EconFeedCheck.

struct EconEvent : Moveable<EconEvent> {
	int		ts = 0;
	String		kind = "calendar";
	String		title;
	String		currency;
	int		impact = 0;
	String		forecast, previous, actual;
	String		source;

	void Jsonize(JsonIO& json) {
		json("ts", ts)("kind", kind)("title", title)("currency", currency)
		   ("impact", impact)("forecast", forecast)("previous", previous)
		   ("actual", actual)("source", source);
	}
	bool IsValid(String& error) const;	// ts > 0 && non-blank title; sets error
	String ToLine() const;			// canonical single-line JSON re-serialization
};

struct EconFeedLoadResult {
	Vector<EconEvent> events;		// sorted by ts ascending (stable)
	int			bad_lines = 0;
	String			first_error;
};

class EconFeedStore {
public:
	// Resolution order: explicit path arg > $ECON_FEED_PATH > <workspace>/econ-feed.jsonl
	static String ResolvePath(const String& workspace_dir, const String& explicit_path);
	// Returns false ONLY when the file cannot be opened/read; per-line problems land
	// in out.bad_lines / out.first_error and the load still succeeds.
	static bool Load(const String& path, EconFeedLoadResult& out);
};

class EconFeedTool : public Tool {
public:
	virtual String GetName() const override { return "econ_feed"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};

#endif