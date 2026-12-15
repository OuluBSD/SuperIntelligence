#ifndef _SweAgent_LoopDetection_h_
#define _SweAgent_LoopDetection_h_

class LoopDetector {
public:
	LoopDetector();

	void Reset();
	void SetLimits(int consecutive_limit_, int global_limit_);
	int GetConsecutiveLimit() const { return consecutive_limit; }
	int GetGlobalLimit() const { return global_limit; }

	String Check(const String& tool_name, const String& args_json);
	bool IsLoopDetected() const;
	String GetDiagnosis() const;

private:
	int consecutive_limit;
	int global_limit;
	String last_call_key;
	int consecutive_count;
	VectorMap<String, int> call_counts;
	bool loop_detected;
	String diagnosis;
};

#endif
