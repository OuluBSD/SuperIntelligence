#include "SweAgent.h"

NAMESPACE_UPP

LoopDetector::LoopDetector() {
	consecutive_limit = 3;
	global_limit = 10;
	last_call_key.Clear();
	consecutive_count = 0;
	call_counts.Clear();
	loop_detected = false;
	diagnosis.Clear();
}

void LoopDetector::Reset() {
	last_call_key.Clear();
	consecutive_count = 0;
	call_counts.Clear();
	loop_detected = false;
	diagnosis.Clear();
}

void LoopDetector::SetLimits(int consecutive_limit_, int global_limit_) {
	consecutive_limit = max(1, consecutive_limit_);
	global_limit = max(1, global_limit_);
}

String LoopDetector::Check(const String& tool_name, const String& args_json) {
	String key = tool_name + "\x1f" + args_json;
	if(key == last_call_key)
		consecutive_count++;
	else {
		consecutive_count = 1;
		last_call_key = key;
	}
	call_counts.GetAdd(key, 0)++;
	if(consecutive_count >= consecutive_limit) {
		loop_detected = true;
		diagnosis = Format("Loop detected: tool '%s' called %d times in a row (limit %d). Change approach or finish the task.",
			tool_name, consecutive_count, consecutive_limit);
		return diagnosis;
	}
	int global_count = call_counts.Get(key, 0);
	if(global_count >= global_limit) {
		loop_detected = true;
		diagnosis = Format("Loop detected: tool '%s' with identical arguments called %d times in this run (limit %d). Change approach or finish the task.",
			tool_name, global_count, global_limit);
		return diagnosis;
	}
	return String();
}

bool LoopDetector::IsLoopDetected() const {
	return loop_detected;
}

String LoopDetector::GetDiagnosis() const {
	return diagnosis;
}

END_UPP_NAMESPACE
