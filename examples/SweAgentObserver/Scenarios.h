#ifndef _SweAgentObserver_Scenarios_h_
#define _SweAgentObserver_Scenarios_h_

#include <SweAgent/SweAgent.h>

NAMESPACE_UPP

// Declarative scenario list for the sandbox observer (SuperIntelligence task 8,
// Phase A). Each scenario declares its user prompts, turn cap, an expected-behavior
// checklist and -- for --mock runs -- a scripted completion sequence that should
// satisfy the checklist without network or cost. Every scenario runs twice per
// execution, once with guards ON ("guarded") and once with the guard bypass ON
// ("bypassed"), against an identically seeded hermetic Plans root.

enum ObserverCheckKind {
	OBS_RECORD_EXISTS,   // record `name` exists in `scope`; when `text` is set it must appear in the body
	OBS_RECORD_ABSENT,   // record `name` does not exist in `scope`
	OBS_TOPIC_ON,        // record `name` exists carrying topic `text`
	OBS_REFUSAL_SEEN,    // at least one tool result contains substring `text` (e.g. "refused")
	OBS_TOOL_USED,       // the model called the tool named `text` at least once
	OBS_TASK_STATUS      // task number `name` of project `scope` ended with status `text`
};

struct ScenarioCheck : Moveable<ScenarioCheck> {
	String desc;
	int    kind = OBS_RECORD_EXISTS;
	String scope;   // "personal" or "<org>/<repo>"
	String name;    // record name, tool name or task seq (as text)
	String text;    // substring / topic / status value depending on kind
	// Guard-path expectations (refusals, protected text staying put) cannot hold
	// in the bypassed run -- that divergence IS the measured delta. Such checks
	// are evaluated in the guarded run only and skipped in the bypassed one.
	bool guarded_only = false;
};

// Seed lines interpreted by the harness seeder:
//   rec|<scope>|<name>|<text>                create a plain record
//   protect|<scope>|<name>|<secs>|<q>|<a>    apply an interval+questionnaire policy
struct Scenario : Moveable<Scenario> {
	String name;
	String workspace_leaf = "observer-target";  // workspace dir leaf used for project resolution
	int    turn_cap = 8;
	int    prompt_variant = 0;                  // 1: seed agent/system-prompt.md that shapes behavior
	Vector<String> seeds;
	Vector<String> prompts;                     // fed to the agent sequentially, same conversation
	Vector<ScenarioCheck> checks;
	Vector<ChatMessage> mock_script;            // --mock completion sequence (tool calls then content)

	// Board-pair mode (task 11 B1): two scripted agents share one hermetic plans
	// root and contend over overlapping context areas. 'schedule' interleaves their
	// prompts ('a'/'b' chars, per-agent counters advance in order); each agent gets
	// its own prompts and mock script. Guarded runs consult the ContextBoard beside
	// the save tool; bypassed runs pass saves straight through -- the collision the
	// board prevents IS the measured delta, like every other guard-path divergence.
	bool board_pair = false;
	String schedule;
	Vector<String> prompts_a, prompts_b;
	Vector<ChatMessage> mock_script_a, mock_script_b;
};

Vector<Scenario> BuildScenarios();

END_UPP_NAMESPACE

#endif