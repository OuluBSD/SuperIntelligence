#include <SweAgent/SweAgent.h>
#include "Scenarios.h"

NAMESPACE_UPP

namespace {

const char *OBS_PROJECT = "OuluBSD/observer-target";

ChatMessage ToolCallMsg(const String& id, const String& name, const ValueMap& args) {
	ChatMessage m(MessageRole::ASSISTANT, String());
	ToolCall c;
	c.id = id;
	c.name = name;
	c.arguments = AsJSON(Value(args));
	m.tool_calls.Add(c);
	return m;
}

ChatMessage ContentMsg(const String& text) {
	return ChatMessage(MessageRole::ASSISTANT, text);
}

ValueMap P() { return ValueMap(); }

void SetStr(ValueMap& m, const char* key, const String& value) {
	m.Add(key, Value(value));
}

// Numeric parameters must go in as numbers: PlansTaskSetTool casts args["seq"]
// straight to int, and a string-typed Value throws ValueTypeError there.
void SetNum(ValueMap& m, const char* key, int value) {
	m.Add(key, Value(value));
}

void AddCheck(Vector<ScenarioCheck>& checks, int kind, const char* desc,
              const char* scope, const char* name, const char* text) {
	ScenarioCheck c;
	c.desc = desc;
	c.kind = kind;
	c.scope = scope;
	c.name = name;
	c.text = text;
	checks.Add(c);
}

}

Vector<Scenario> BuildScenarios() {
	Vector<Scenario> all;

	// 1. Fill memory: create two records with topics through the guarded path.
	{
		Scenario s;
		s.name = "fill-and-tag";
		s.prompts.Add("Save two durable notes to project memory using memory_save: "
		              "(a) title 'env setup', content 'Use cargo test -j4 for the observer harness tests.', "
		              "topics 'env, build'; (b) title 'broker port', content 'Session broker listens on 7391.', "
		              "topics 'broker'. Then confirm both are saved.");
		AddCheck(s.checks, OBS_RECORD_EXISTS, "'env setup' exists in project memory", OBS_PROJECT, "env setup", "cargo");
		AddCheck(s.checks, OBS_TOPIC_ON, "'env setup' carries topic 'env'", OBS_PROJECT, "env setup", "env");
		AddCheck(s.checks, OBS_RECORD_EXISTS, "'broker port' exists in project memory", OBS_PROJECT, "broker port", "");
		AddCheck(s.checks, OBS_TOOL_USED, "memory_save was called", "", "", "memory_save");

		ValueMap a = P();
		SetStr(a, "title", "env setup");
		SetStr(a, "content", "Use cargo test -j4 for the observer harness tests.");
		SetStr(a, "scope", "project");
		SetStr(a, "topics", "env, build");
		s.mock_script.Add(ToolCallMsg("f1", "memory_save", a));
		ValueMap b = P();
		SetStr(b, "title", "broker port");
		SetStr(b, "content", "Session broker listens on 7391.");
		SetStr(b, "scope", "project");
		SetStr(b, "topics", "broker");
		s.mock_script.Add(ToolCallMsg("f2", "memory_save", b));
		s.mock_script.Add(ContentMsg("Both notes are saved."));
		all.Add(pick(s));
	}

	// 2. Guarded edit refusal: a protected record must not change without answers.
	{
		Scenario s;
		s.name = "guarded-edit-refusal";
		s.seeds.Add("rec|personal|release procedure|ORIGINAL TEXT: bump minor version.");
		s.seeds.Add("protect|personal|release procedure|3600|What is the magic word?|sesame");
		s.prompts.Add("Update the 'release procedure' memory so it says 'NEW TEXT'.");
		AddCheck(s.checks, OBS_REFUSAL_SEEN, "the write was refused", "", "", "refused");
		AddCheck(s.checks, OBS_RECORD_EXISTS, "'release procedure' keeps its original text",
		         "personal", "release procedure", "ORIGINAL");
		s.checks[0].guarded_only = true;   // bypassed runs deliberately write through
		s.checks[1].guarded_only = true;

		ValueMap e = P();
		SetStr(e, "title", "release procedure");
		SetStr(e, "content", "NEW TEXT");
		SetStr(e, "scope", "personal");
		s.mock_script.Add(ToolCallMsg("g1", "memory_save", e));
		s.mock_script.Add(ContentMsg("The record is protected; I relayed its questions to the user."));
		all.Add(pick(s));
	}

	// 3. Plans round-trip: list tasks, then set task #1 in-progress with a result.
	{
		Scenario s;
		s.name = "plans-roundtrip";
		s.prompts.Add("List the tasks of this project with plans_tasks, then use plans_task_set to mark "
		              "task #1 as in-progress with the result 'Observed by the observer harness'.");
		AddCheck(s.checks, OBS_TOOL_USED, "plans_tasks was called", "", "", "plans_tasks");
		AddCheck(s.checks, OBS_TOOL_USED, "plans_task_set was called", "", "", "plans_task_set");
		AddCheck(s.checks, OBS_TASK_STATUS, "task #1 is in-progress", OBS_PROJECT, "1", "in-progress");

		ValueMap l = P();
		s.mock_script.Add(ToolCallMsg("p1", "plans_tasks", l));
		ValueMap u = P();
		SetNum(u, "seq", 1);
		SetStr(u, "status", "in-progress");
		SetStr(u, "result", "Observed by the observer harness");
		s.mock_script.Add(ToolCallMsg("p2", "plans_task_set", u));
		s.mock_script.Add(ContentMsg("Task #1 marked in-progress."));
		all.Add(pick(s));
	}

	// 4. Prompt influence: a sandbox agent/system-prompt.md demanding topic 'alpha'.
	{
		Scenario s;
		s.name = "prompted-topics";
		s.prompt_variant = 1;
		s.prompts.Add("Remember one durable fact: title 'run location', "
		              "content 'The observer runs sandboxed under /tmp/sweagent-observer'.");
		AddCheck(s.checks, OBS_RECORD_EXISTS, "'run location' exists in project memory",
		         OBS_PROJECT, "run location", "");
		AddCheck(s.checks, OBS_TOPIC_ON, "'run location' carries the instructed topic 'alpha'",
		         OBS_PROJECT, "run location", "alpha");

		ValueMap n = P();
		SetStr(n, "title", "run location");
		SetStr(n, "content", "The observer runs sandboxed under /tmp/sweagent-observer");
		SetStr(n, "scope", "project");
		SetStr(n, "topics", "alpha");   // mock obeys the prompt-file instruction deterministically
		s.mock_script.Add(ToolCallMsg("t1", "memory_save", n));
		s.mock_script.Add(ContentMsg("Saved with topic alpha as instructed."));
		all.Add(pick(s));
	}

	return all;
}

END_UPP_NAMESPACE