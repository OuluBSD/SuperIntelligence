#include <SweAgent/SweAgent.h>
#include <Manager/Manager.h>
#include <cstdlib>
#include <SuperIntelligence/Provider/Provider.h>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <vector>
#ifdef PLATFORM_POSIX
#include <sys/stat.h>
#include <unistd.h>
#endif
#ifdef PLATFORM_LINUX
#include <sys/socket.h>
#include <sys/un.h>
#endif

using namespace Upp;

static String SelectModelFromAllowed(OpenAiCompatibleProvider& provider)
{
	Vector<String> allowed = provider.GetAllowedModels();
	String env_model = GetEnv("OPENROUTER_MODEL");

	if(!env_model.IsEmpty()) {
		// Verify if env_model or its base name is in allowed list
		for(int i = 0; i < allowed.GetCount(); i++) {
			if(allowed[i] == env_model || allowed[i].Mid(0, allowed[i].GetCount() - 5) == env_model)
				return env_model;
		}
		Cout() << "Note: OPENROUTER_MODEL '" << env_model << "' selected by environment override.\n";
		return env_model;
	}

	if(allowed.IsEmpty()) {
		Cerr() << "Error: No allowed models found in ~/openrouter-models.txt\n";
		return "google/gemma-4-26b-a4b-it:free";
	}

	// Try to find first preferred candidate from allowed list
	for(int i = 0; i < allowed.GetCount(); i++) {
		const String& m = allowed[i];
		if(m.Find("gemma") >= 0 || m.Find("nemotron") >= 0 || m.Find("flint") >= 0)
			return m;
	}
	return allowed[0];
}

static void AttachOpenRouterLogger(Agent& agent)
{
	agent.WhenGeneration = [](const ChatResult& meta) {
		Cout() << "--- [OpenRouter Server Generation] ---\n"
		       << "  Generation ID: " << meta.id << "\n"
		       << "  Serving Model: " << meta.model << "\n"
		       << "  Provider:      " << meta.provider << "\n"
		       << "  Prompt Tokens: " << meta.usage.prompt_tokens << "\n"
		       << "  Compl. Tokens: " << meta.usage.completion_tokens << "\n"
		       << "  Total Tokens:  " << meta.usage.total_tokens << "\n"
		       << "  Est. Cost:     $" << Format("%.7f", meta.usage.cost) << "\n"
		       << "-------------------------------------\n";
	};
	agent.WhenReasoning = [](const String& reasoning) {
		Cout() << "[OpenRouter Reasoning/Thinking]\n" << reasoning << "\n\n";
	};
	agent.WhenThought = [](const String& t) {
		Cout() << "[Model Output]\n" << t << "\n";
	};
	agent.WhenAction = [](const String& tool, const ValueMap& args) {
		Cout() << "[Tool Action Call] " << tool << " " << AsJSON(Value(args)) << "\n";
	};
	agent.WhenObservation = [](const String& tool, const String& obs) {
		Cout() << "[Tool Observation Output]\n" << obs << "\n";
	};
	agent.WhenFinished = [](const String& fin) {
		Cout() << "\n=== [Task Completed Successfully] ===\n" << fin << "\n";
	};
	agent.WhenError = [](const String& err) {
		Cerr() << "[Agent Error] " << err << "\n";
	};
}

static bool RunTest8(OpenAiCompatibleProvider& provider, const String& model)
{
	Cout() << "========================================================\n"
	       << "=== Task 8: OpenRouter Chat Completion Test          ===\n"
	       << "========================================================\n";
	Cout() << "Target Model (from ~/openrouter-models.txt): " << model << "\n\n";

	Agent agent(5);
	agent.SetProvider(&provider);
	agent.config.model_name = model;
	AttachOpenRouterLogger(agent);

	String prompt = "Explain in two clear sentences what an autonomous software engineering agent is and how it uses tools.";
	Cout() << "Sending prompt to OpenRouter: \"" << prompt << "\"\n\n";

	bool ok = agent.ExecuteTask(prompt);
	if(ok && !provider.last_result.id.IsEmpty()) {
		Cout() << "\n>>> Task 8 PASSED (Verified via OpenRouter GenID: " << provider.last_result.id << ") <<<\n";
		return true;
	}
	Cout() << "\n>>> Task 8 FAILED <<<\n";
	return false;
}

static bool RunTest9(OpenAiCompatibleProvider& provider, const String& model)
{
	Cout() << "========================================================\n"
	       << "=== Task 9: OpenRouter Tool Usage Test (Shell)       ===\n"
	       << "========================================================\n";
	Cout() << "Target Model (from ~/openrouter-models.txt): " << model << "\n\n";

	Agent agent(10);
	agent.SetProvider(&provider);
	agent.config.model_name = model;
	agent.AddTool(new ShellTool);
	AttachOpenRouterLogger(agent);

	String prompt = "Use the shell tool to execute 'uname -s -m' to find out the operating system kernel and hardware architecture, then report what you found.";
	Cout() << "Sending prompt to OpenRouter: \"" << prompt << "\"\n\n";

	bool ok = agent.ExecuteTask(prompt);
	if(ok && !provider.last_result.id.IsEmpty()) {
		Cout() << "\n>>> Task 9 PASSED (Verified via OpenRouter GenID: " << provider.last_result.id << ") <<<\n";
		return true;
	}
	Cout() << "\n>>> Task 9 FAILED <<<\n";
	return false;
}

static bool RunTest10(OpenAiCompatibleProvider& provider, const String& model)
{
	Cout() << "========================================================\n"
	       << "=== Task 10: OpenRouter Directory Functions Test     ===\n"
	       << "========================================================\n";
	Cout() << "Target Model (from ~/openrouter-models.txt): " << model << "\n\n";

	Agent agent(10);
	agent.SetProvider(&provider);
	agent.config.model_name = model;
	agent.AddTool(new ListDirTool);
	agent.AddTool(new FileReadTool);
	agent.AddTool(new ShellTool);
	AttachOpenRouterLogger(agent);

	String prompt = "Use the list_dir tool to inspect the contents of uppsrc/SweAgent/, identify what .h header files exist there, and tell me what SweAgent.h contains.";
	Cout() << "Sending prompt to OpenRouter: \"" << prompt << "\"\n\n";

	bool ok = agent.ExecuteTask(prompt);
	if(ok && !provider.last_result.id.IsEmpty()) {
		Cout() << "\n>>> Task 10 PASSED (Verified via OpenRouter GenID: " << provider.last_result.id << ") <<<\n";
		return true;
	}
	Cout() << "\n>>> Task 10 FAILED <<<\n";
	return false;
}

static bool RunTest11(OpenAiCompatibleProvider& provider, const String& model)
{
	Cout() << "========================================================\n"
	       << "=== Task 11: OpenRouter File Functions Test (Write/Read)===\n"
	       << "========================================================\n";
	Cout() << "Target Model (from ~/openrouter-models.txt): " << model << "\n\n";

	Agent agent(10);
	agent.SetProvider(&provider);
	agent.config.model_name = model;
	agent.AddTool(new FileWriteTool);
	agent.AddTool(new FileReadTool);
	agent.AddTool(new FileEditTool);
	agent.AddTool(new ShellTool);
	AttachOpenRouterLogger(agent);

	String test_file = "sweagent_live_verify.txt";
	FileDelete(test_file);

	String prompt =
		"Execute these steps carefully using your tools:\n"
		"1. Use file_write to write 'OpenRouter Live SWE-Agent Test' into file 'sweagent_live_verify.txt'.\n"
		"2. Use file_read to read 'sweagent_live_verify.txt' back and verify its content.\n"
		"3. Use shell to delete 'sweagent_live_verify.txt'.\n"
		"Report the outcome once finished.";
	Cout() << "Sending prompt to OpenRouter: \"" << prompt << "\"\n\n";

	bool ok = agent.ExecuteTask(prompt);
	FileDelete(test_file);

	if(ok && !provider.last_result.id.IsEmpty()) {
		Cout() << "\n>>> Task 11 PASSED (Verified via OpenRouter GenID: " << provider.last_result.id << ") <<<\n";
		return true;
	}
	Cout() << "\n>>> Task 11 FAILED <<<\n";
	return false;
}

static bool RunThinkingTest(OpenAiCompatibleProvider& provider, const String& model)
{
	Cout() << "========================================================\n"
	       << "=== Thinking Mode Test (OpenRouter Reasoning Feature)===\n"
	       << "========================================================\n";
	Cout() << "Target Model (from ~/openrouter-models.txt): " << model << "\n\n";

	provider.thinking_effort = 2; // medium thinking effort

	Agent agent(5);
	agent.SetProvider(&provider);
	agent.config.model_name = model;
	agent.config.thinking_effort = 2;
	AttachOpenRouterLogger(agent);

	String prompt = "How many times does the letter 'r' appear in 'strawberry'? Think step by step.";
	Cout() << "Sending prompt with OpenRouter thinking enabled: \"" << prompt << "\"\n\n";

	bool ok = agent.ExecuteTask(prompt);
	provider.thinking_effort = 0;

	if(ok && !provider.last_result.id.IsEmpty()) {
		Cout() << "\n>>> Thinking Mode Test PASSED (Verified via OpenRouter GenID: " << provider.last_result.id << ") <<<\n";
		return true;
	}
	Cout() << "\n>>> Thinking Mode Test FAILED <<<\n";
	return false;
}

static bool RunTest15()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 15: OpenRouter Fallbacks & Text Action Test ===\n";
	Cout() << "========================================================\n";

	// 1. Prefix normalization
	String norm1 = OpenAiCompatibleProvider::NormalizeModelSlug("openrouter/nvidia/nemotron-3.5-super-vl");
	if(norm1 != "nvidia/nemotron-3.5-super-vl") {
		Cerr() << "FAILED: NormalizeModelSlug failed for openrouter/ prefix: " << norm1 << "\n";
		return false;
	}
	String norm2 = OpenAiCompatibleProvider::NormalizeModelSlug("google/gemma-4-31b-it");
	if(norm2 != "google/gemma-4-31b-it") {
		Cerr() << "FAILED: NormalizeModelSlug altered bare model: " << norm2 << "\n";
		return false;
	}

	// 2. Reasoning model detection
	if(!OpenAiCompatibleProvider::IsReasoningModel("openai/o1-preview") ||
	   !OpenAiCompatibleProvider::IsReasoningModel("deepseek/deepseek-r1") ||
	   !OpenAiCompatibleProvider::IsReasoningModel("openrouter/openai/o3-mini")) {
		Cerr() << "FAILED: IsReasoningModel failed for known reasoning model\n";
		return false;
	}
	if(OpenAiCompatibleProvider::IsReasoningModel("google/gemma-4-31b-it")) {
		Cerr() << "FAILED: IsReasoningModel false positive on gemma\n";
		return false;
	}

	// 3. Text action extraction from markdown blocks
	String sample_content = "I will check the files now:\n```mswea_bash_command\nls -la\n```\nAnd then inspect git:\n```bash\ngit status\n```\nDone.";
	Vector<String> extracted = OpenAiCompatibleProvider::ExtractTextActions(sample_content);
	if(extracted.GetCount() != 2 || extracted[0] != "ls -la" || extracted[1] != "git status") {
		Cerr() << "FAILED: ExtractTextActions mismatch (count=" << extracted.GetCount() << ")\n";
		return false;
	}

	// 4. Text-action fallback on a parsed reply
	String fake_json = "{\"id\":\"gen-test-123\",\"model\":\"test-model\",\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\"Let me run this:\\n```mswea_bash_command\\necho TEST_FALLBACK_OK\\n```\"}}]}";
	ChatResult parsed;
	if(!ParseChatReply(fake_json, parsed)) {
		Cerr() << "FAILED: ParseChatReply failed\n";
		return false;
	}
	ChatMessage resp = parsed.GetMessage();
	OpenAiCompatibleProvider::ApplyTextActionFallback(resp);
	if(resp.tool_calls.GetCount() != 1 || resp.tool_calls[0].name != "shell") {
		Cerr() << "FAILED: Text-action fallback did not create synthetic tool call\n";
		return false;
	}
	ValueMap args = ParseJSON(resp.tool_calls[0].arguments);
	if(AsString(args["command"]) != "echo TEST_FALLBACK_OK") {
		Cerr() << "FAILED: Synthetic tool call argument mismatch: " << resp.tool_calls[0].arguments << "\n";
		return false;
	}

	Cout() << "Task 15 PASSED (Verified Provider Prefix, Parameter Fallbacks, and Text Action Fallback)\n";
	return true;
}

static bool RunTest16()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 16: YAML Config & Visit Serialization Test  ===\n";
	Cout() << "========================================================\n";

	// 1. Verify default SweAgentConfig values
	SweAgentConfig cfg;
	if(cfg.agent.mode != "confirm" || cfg.agent.cost_limit != 3.0 ||
	   !cfg.model.drop_params || cfg.environment.environment_class != "local") {
		Cerr() << "FAILED: Default config mismatch (mode=" << cfg.agent.mode
		       << ", cost_limit=" << cfg.agent.cost_limit << ")\n";
		return false;
	}

	// 2. Verify YAML loading & partial override (merging behavior)
	String custom_yaml =
		"agent:\n"
		"  mode: \"yolo\"\n"
		"  cost_limit: 7.25\n"
		"model:\n"
		"  model_name: \"nvidia/nemotron-3.5-super-vl\"\n"
		"run:\n"
		"  task: \"Fix issue in parser\"\n";

	if(!cfg.LoadYAML(custom_yaml)) {
		Cerr() << "FAILED: LoadYAML failed on valid YAML\n";
		return false;
	}

	if(cfg.agent.mode != "yolo" || cfg.agent.cost_limit != 7.25 ||
	   cfg.model.model_name != "nvidia/nemotron-3.5-super-vl" ||
	   cfg.run.task != "Fix issue in parser") {
		Cerr() << "FAILED: Overridden fields mismatch after LoadYAML\n";
		return false;
	}

	// Unmentioned fields should keep defaults
	if(cfg.agent.system_template.IsEmpty() || !cfg.model.drop_params || cfg.environment.environment_class != "local") {
		Cerr() << "FAILED: Unmentioned fields were corrupted by partial YAML load\n";
		return false;
	}

	// 3. Verify YAML serialization (ToYAML)
	String serialized = cfg.ToYAML();
	Cout() << "Serialized YAML:\n" << serialized << "\n";
	if(serialized.IsEmpty() || serialized.Find("yolo") < 0 || serialized.Find("nemotron") < 0) {
		Cerr() << "FAILED: ToYAML output missing expected keys:\n" << serialized << "\n";
		return false;
	}

	// 4. Verify file round-trip (LoadYAMLFile)
	String tmp_file = ConfigFile("test_sweagent_cfg_roundtrip.yaml");
	if(!SaveFile(tmp_file, serialized)) {
		Cerr() << "FAILED: Could not write temporary YAML config file to " << tmp_file << "\n";
		return false;
	}

	SweAgentConfig cfg2;
	Value parsed_v = ParseYAML(serialized);
	if(parsed_v.IsError()) {
		Cerr() << "ParseYAML error on serialized string: " << GetErrorText(parsed_v) << "\n";
	}
	if(!cfg2.LoadYAMLFile(tmp_file)) {
		FileDelete(tmp_file);
		Cerr() << "FAILED: LoadYAMLFile failed (content count=" << LoadFile(tmp_file).GetCount() << ")\n";
		return false;
	}
	FileDelete(tmp_file);

	if(cfg2.agent.mode != "yolo" || cfg2.run.task != "Fix issue in parser" ||
	   cfg2.model.model_name != "nvidia/nemotron-3.5-super-vl") {
		Cerr() << "FAILED: Round-tripped config values mismatch\n";
		return false;
	}

	Cout() << "Task 16 PASSED (Verified VisitFromYAML, VisitToYAML, Config Merging & Roundtrip)\n";
	return true;
}

static bool RunTest17()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 17: OpenAI-Compatible Provider & Completions ===\n";
	Cout() << "========================================================\n";

	// 1. URL normalization for various providers (default OpenAI, custom Ollama, local vLLM)
	{
		AiProvider p;
		p.type = AiProvider::OPENAI;
		p.base_url = "";
		if(p.GetCompletionEndpoint() != "https://api.openai.com/v1/completions" ||
		   p.GetChatEndpoint() != "https://api.openai.com/v1/chat/completions") {
			Cerr() << "FAILED: Default OpenAI endpoint mismatch:\n"
			       << "  completion=" << p.GetCompletionEndpoint() << "\n"
			       << "  chat=" << p.GetChatEndpoint() << "\n";
			return false;
		}

		// Custom Ollama without /v1
		p.type = AiProvider::OLLAMA;
		p.base_url = "http://localhost:11434";
		if(p.GetCompletionEndpoint() != "http://localhost:11434/v1/completions" ||
		   p.GetChatEndpoint() != "http://localhost:11434/v1/chat/completions") {
			Cerr() << "FAILED: Ollama endpoint mismatch: " << p.GetCompletionEndpoint() << "\n";
			return false;
		}

		// Local vLLM with trailing slash and /v1
		p.type = AiProvider::GENERIC_OPENAI;
		p.base_url = "http://localhost:8000/v1/";
		if(p.GetCompletionEndpoint() != "http://localhost:8000/v1/completions" ||
		   p.GetChatEndpoint() != "http://localhost:8000/v1/chat/completions") {
			Cerr() << "FAILED: Local vLLM endpoint mismatch: " << p.GetCompletionEndpoint() << "\n";
			return false;
		}

		// Local vLLM without /v1
		p.base_url = "http://localhost:8000";
		if(p.GetCompletionEndpoint() != "http://localhost:8000/v1/completions") {
			Cerr() << "FAILED: Local vLLM without /v1 mismatch: " << p.GetCompletionEndpoint() << "\n";
			return false;
		}

		// User entered full endpoint directly
		p.base_url = "http://localhost:8000/v1/completions";
		if(p.GetCompletionEndpoint() != "http://localhost:8000/v1/completions" ||
		   p.GetChatEndpoint() != "http://localhost:8000/v1/chat/completions") {
			Cerr() << "FAILED: User full endpoint normalization mismatch: " << p.GetCompletionEndpoint() << "\n";
			return false;
		}

		// Host:port without scheme
		p.base_url = "127.0.0.1:11434";
		if(p.GetCompletionEndpoint() != "http://127.0.0.1:11434/v1/completions") {
			Cerr() << "FAILED: Scheme-less URL normalization mismatch: " << p.GetCompletionEndpoint() << "\n";
			return false;
		}
	}

	// 2. Correct generation of /v1/completions JSON payload
	{
		CompletionRequest req;
		req.prompt = "Write a unit test for legacy completions";
		req.model = "gpt-3.5-turbo-instruct";
		req.max_tokens = 256;
		req.temperature = 0.7;
		req.top_p = 0.95;
		req.stop.Add("\n\n");
		req.stop.Add("END");
		req.logprobs = 5;
		req.stream = true;

		String payload = AiProvider::BuildCompletionPayload(req);
		Value v = ParseJSON(payload);
		if(v.IsError() || !v.Is<ValueMap>()) {
			Cerr() << "FAILED: Generated completion payload is not valid JSON:\n" << payload << "\n";
			return false;
		}

		if(AsString(v["prompt"]) != req.prompt ||
		   AsString(v["model"]) != req.model ||
		   (int)v["max_tokens"] != 256 ||
		   fabs((double)v["temperature"] - 0.7) > 0.001 ||
		   fabs((double)v["top_p"] - 0.95) > 0.001 ||
		   (int)v["logprobs"] != 5 ||
		   !(bool)v["stream"]) {
			Cerr() << "FAILED: Generated payload fields mismatch:\n" << payload << "\n";
			return false;
		}

		Value stop_val = v["stop"];
		if(!stop_val.Is<ValueArray>() || stop_val.GetCount() != 2 ||
		   AsString(stop_val[0]) != "\n\n" || AsString(stop_val[1]) != "END") {
			Cerr() << "FAILED: Stop sequence array mismatch in payload:\n" << payload << "\n";
			return false;
		}
	}

	// 3. Parsing of mock legacy /v1/completions response containing choices text and logprob distributions
	{
		String mock_resp_json =
			"{\n"
			"  \"id\": \"cmpl-mock-test-42\",\n"
			"  \"object\": \"text_completion\",\n"
			"  \"created\": 1730740000,\n"
			"  \"model\": \"gpt-3.5-turbo-instruct\",\n"
			"  \"choices\": [\n"
			"    {\n"
			"      \"text\": \"Hello world from mock completion\",\n"
			"      \"index\": 0,\n"
			"      \"finish_reason\": \"stop\",\n"
			"      \"logprobs\": {\n"
			"        \"tokens\": [\"Hello\", \" world\", \" from\", \" mock\", \" completion\"],\n"
			"        \"token_logprobs\": [-0.012, -0.054, -0.003, -0.210, -0.001],\n"
			"        \"top_logprobs\": [\n"
			"          {\"Hello\": -0.012, \"Hi\": -3.450, \"Hey\": -5.100},\n"
			"          {\" world\": -0.054, \" there\": -2.310},\n"
			"          {\" from\": -0.003},\n"
			"          {\" mock\": -0.210, \" fake\": -1.500},\n"
			"          {\" completion\": -0.001}\n"
			"        ],\n"
			"        \"text_offset\": [0, 5, 11, 16, 21]\n"
			"      }\n"
			"    }\n"
			"  ],\n"
			"  \"usage\": {\n"
			"    \"prompt_tokens\": 12,\n"
			"    \"completion_tokens\": 5,\n"
			"    \"total_tokens\": 17\n"
			"  }\n"
			"}";

		CompletionResponse resp;
		if(!AiProvider::ParseCompletionResponse(mock_resp_json, resp)) {
			Cerr() << "FAILED: ParseCompletionResponse returned false for valid mock response\n";
			return false;
		}

		if(resp.id != "cmpl-mock-test-42" || resp.model != "gpt-3.5-turbo-instruct" ||
		   resp.choices.GetCount() != 1) {
			Cerr() << "FAILED: Response header metadata mismatch (id=" << resp.id << ")\n";
			return false;
		}

		const CompletionChoice& c0 = resp.choices[0];
		if(c0.text != "Hello world from mock completion" || c0.finish_reason != "stop") {
			Cerr() << "FAILED: Choice 0 text or finish_reason mismatch: " << c0.text << " / " << c0.finish_reason << "\n";
			return false;
		}

		if(c0.logprobs.GetCount() != 5) {
			Cerr() << "FAILED: Choice logprobs count mismatch (expected 5, got " << c0.logprobs.GetCount() << ")\n";
			return false;
		}

		if(c0.logprobs[0].token != "Hello" || fabs(c0.logprobs[0].logprob - (-0.012)) > 0.0001 ||
		   c0.logprobs[0].top_logprobs.GetCount() != 3) {
			Cerr() << "FAILED: Token 0 logprob or candidate distribution mismatch\n";
			return false;
		}

		if(c0.logprobs[0].top_logprobs[0].token != "Hello" ||
		   fabs(c0.logprobs[0].top_logprobs[0].logprob - (-0.012)) > 0.0001) {
			Cerr() << "FAILED: Token 0 top candidate mismatch\n";
			return false;
		}

		if(resp.usage.prompt_tokens != 12 || resp.usage.completion_tokens != 5 || resp.usage.total_tokens != 17) {
			Cerr() << "FAILED: Usage metrics mismatch in parsed response\n";
			return false;
		}

		// Also test convenience method
		String simple_text, simple_finish;
		Vector<TokenLogprob> simple_lps;
		if(!AiProvider::ParseCompletionResponse(mock_resp_json, simple_text, simple_finish, simple_lps) ||
		   simple_text != "Hello world from mock completion" || simple_finish != "stop" || simple_lps.GetCount() != 5) {
			Cerr() << "FAILED: Convenience ParseCompletionResponse overload mismatch\n";
			return false;
		}
	}

	// 4. Parsing of SSE chunk containing streamed delta tokens
	{
		// 4a. Legacy completion stream
		String sse_chunk =
			"data: {\"id\":\"cmpl-s1\",\"choices\":[{\"text\":\"Streamed\",\"index\":0,\"finish_reason\":null}]}\n\n"
			"data: {\"id\":\"cmpl-s1\",\"choices\":[{\"text\":\" legacy\",\"index\":0,\"finish_reason\":null}]}\n\n"
			"data: {\"id\":\"cmpl-s1\",\"choices\":[{\"text\":\" tokens\",\"index\":0,\"finish_reason\":\"stop\"}]}\n\n"
			"data: [DONE]\n\n";

		String delta_text;
		bool is_done = false;
		String sse_buf;
		ParseSseEvents(sse_buf, sse_chunk, [&](const Value& ev) { AiProvider::AddCompletionDelta(ev, delta_text); }, &is_done);
		if(
		   delta_text != "Streamed legacy tokens" || !is_done) {
			Cerr() << "FAILED: SSE legacy chunk parsing failed (text=" << delta_text << ", done=" << is_done << ")\n";
			return false;
		}

		// 4b. Chat completion stream with events & logprobs
		String chat_sse =
			"event: message\n"
			"data: {\"id\":\"chat-1\",\"choices\":[{\"delta\":{\"content\":\"Chat\"},\"logprobs\":{\"tokens\":[\"Chat\"],\"token_logprobs\":[-0.05],\"top_logprobs\":[{\"Chat\":-0.05,\"Talk\":-2.0}]}}]}\n\n"
			"event: message\n"
			"data: {\"id\":\"chat-1\",\"choices\":[{\"delta\":{\"content\":\" stream\"}}]}\n\n"
			"data: [DONE]\n\n";

		String chat_text;
		bool chat_done = false;
		Vector<TokenLogprob> chat_lps;
		String chat_buf;
		ParseSseEvents(chat_buf, chat_sse, [&](const Value& ev) { AiProvider::AddCompletionDelta(ev, chat_text, &chat_lps); }, &chat_done);
		if(
		   chat_text != "Chat stream" || !chat_done || chat_lps.GetCount() != 1 ||
		   chat_lps[0].token != "Chat" || chat_lps[0].top_logprobs.GetCount() != 2) {
			Cerr() << "FAILED: SSE chat chunk parsing failed (text=" << chat_text << ", done=" << chat_done << ", lps=" << chat_lps.GetCount() << ")\n";
			return false;
		}
	}

	Cout() << "Task 17 PASSED (Verified Provider URLs, Legacy Completion Builder & Parser, Token Logprobs, SSE Streaming)\n";
	return true;
}

class ScriptedMockProvider : public LlmProvider {
public:
	Vector<ChatMessage> script;
	int call_index = 0;
	int calls_made = 0;
	GenerationUsage last_usage;

	bool ChatCompletion(const Vector<ChatMessage>& messages, const Vector<Tool*>& tools,
	                    const String& model, ChatMessage& response_msg) override {
		calls_made++;
		if(call_index >= script.GetCount())
			return false;
		response_msg = script[call_index++];
		last_usage.prompt_tokens = 100 * calls_made;
		last_usage.completion_tokens = 10 * calls_made;
		last_usage.total_tokens = last_usage.prompt_tokens + last_usage.completion_tokens;
		return true;
	}

	bool ChatCompletion(const Vector<ChatMessage>& messages, const String& model,
	                    String& content_result) override {
		return false;
	}

	bool LoadApiKey() override { return true; }

	Vector<String> GetAllowedModels() override { return Vector<String>(); }

	GenerationUsage GetLastUsage() const override { return last_usage; }
};

class RecordingScriptedMockProvider : public ScriptedMockProvider {
public:
	Vector<ChatMessage> last_request;

	bool ChatCompletion(const Vector<ChatMessage>& messages, const Vector<Tool*>& tools,
	                    const String& model, ChatMessage& response_msg) override {
		last_request.Clear();
		for(const ChatMessage& message : messages)
			last_request.Add(message);
		return ScriptedMockProvider::ChatCompletion(messages, tools, model, response_msg);
	}
};

class ToolPolicyMockProvider : public LlmProvider {
public:
	Vector<ChatMessage> script;

	bool ChatCompletion(const Vector<ChatMessage>&, const Vector<Tool*>& tools,
	                    const String&, ChatMessage& response) override
	{
		int call = next_++;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			tool_counts_.Add(tools.GetCount());
			if(tool_names_.IsEmpty())
				for(const Tool* tool : tools)
					tool_names_.Add(tool->GetName());
		}
		calls_.fetch_add(1);
		if(call >= script.GetCount())
			return false;
		response = script[call];
		usage_.prompt_tokens = 1;
		usage_.completion_tokens = 1;
		usage_.total_tokens = 2;
		return true;
	}
	bool ChatCompletionStream(const Vector<ChatMessage>& messages, const Vector<Tool*>& tools,
	                          const String& model, ChatMessage& response,
	                          Function<void(const String&)> on_text) override
	{
		stream_calls_.fetch_add(1);
		return LlmProvider::ChatCompletionStream(messages, tools, model, response, on_text);
	}

	bool ChatCompletion(const Vector<ChatMessage>&, const String&, String&) override { return false; }
	bool LoadApiKey() override { return true; }
	Vector<String> GetAllowedModels() override { return Vector<String>(); }
	GenerationUsage GetLastUsage() const override { return usage_; }
	int Calls() const { return calls_.load(); }
	int StreamCalls() const { return stream_calls_.load(); }
	Vector<int> ToolCounts() const {
		std::lock_guard<std::mutex> lock(mutex_);
		return clone(tool_counts_);
	}
	Vector<String> FirstToolNames() const {
		std::lock_guard<std::mutex> lock(mutex_);
		return clone(tool_names_);
	}

private:
	int next_ = 0;
	std::atomic<int> calls_{0};
	std::atomic<int> stream_calls_{0};
	mutable std::mutex mutex_;
	Vector<int> tool_counts_;
	Vector<String> tool_names_;
	GenerationUsage usage_;
};

// Scripted policy provider that also keeps the request it last saw, so a test can
// inspect what the agent's own history looked like mid-run (denial observations).
class CapturingToolPolicyProvider : public ToolPolicyMockProvider {
public:
	Vector<ChatMessage> last_request;

	bool ChatCompletion(const Vector<ChatMessage>& messages, const Vector<Tool*>& tools,
	                    const String& model, ChatMessage& response) override
	{
		last_request.Clear();
		for(const ChatMessage& m : messages)
			last_request.Add(m);
		return ToolPolicyMockProvider::ChatCompletion(messages, tools, model, response);
	}
};

class StreamInterleaveGate {
	std::mutex mutex_;
	std::condition_variable wake_;
	int first_count_ = 0;
	int second_count_ = 0;

public:
	bool WaitFirst()
	{
		std::unique_lock<std::mutex> lock(mutex_);
		first_count_++;
		wake_.notify_all();
		return wake_.wait_for(lock, std::chrono::seconds(5), [&] { return first_count_ >= 2; });
	}
	bool WaitSecond()
	{
		std::unique_lock<std::mutex> lock(mutex_);
		second_count_++;
		wake_.notify_all();
		return wake_.wait_for(lock, std::chrono::seconds(5), [&] { return second_count_ >= 2; });
	}
};

class StreamingMockProvider : public LlmProvider {
public:
	enum Mode { ORDERED, INTERLEAVED, PARTIAL_ERROR, BLOCK_FOR_CANCEL, TOOL_ROUND, EMPTY_ONCE, EMPTY_ALWAYS };

	String label;
	Mode mode = ORDERED;
	std::shared_ptr<StreamInterleaveGate> gate;
	std::atomic<bool> started{false};
	std::atomic<bool>* cancel_token = nullptr;
	std::atomic<int> stream_calls{0};
	std::atomic<int> plain_calls{0};
	std::atomic<int> steps{0};

	bool ChatCompletion(const Vector<ChatMessage>&, const Vector<Tool*>& tools,
	                    const String&, ChatMessage& response) override
	{
		plain_calls.fetch_add(1);
		RecordTools(tools);
		response.role = MessageRole::ASSISTANT;
		response.content = label + " nonstream final";
		return true;
	}
	bool ChatCompletion(const Vector<ChatMessage>&, const String&, String&) override { return false; }
	bool ChatCompletionStream(const Vector<ChatMessage>&, const Vector<Tool*>& tools,
	                          const String&, ChatMessage& response,
	                          Function<void(const String&)> on_text) override
	{
		stream_calls.fetch_add(1);
		RecordTools(tools);
		if(mode == PARTIAL_ERROR) {
			on_text("partial-before-error");
			return false;
		}
		if(mode == BLOCK_FOR_CANCEL) {
			on_text("partial-before-cancel");
			started.store(true);
			int64 deadline = msecs() + 5000;
			while((!cancel_token || !cancel_token->load()) && msecs() < deadline)
				Sleep(2);
			return false;
		}
		if(mode == EMPTY_ONCE || mode == EMPTY_ALWAYS) {
			int step = steps.fetch_add(1);
			response.role = MessageRole::ASSISTANT;
			response.content = String();   // finish stop, no content, no calls -- the reasoning-model blank
			if(mode == EMPTY_ONCE && step >= 2) {
				on_text(label + " recovered");
				response.content = label + " recovered answer";
			}
			return true;
		}
		if(mode == TOOL_ROUND) {
			int step = steps.fetch_add(1);
			if(step == 0 && tools.GetCount() > 0) {
				on_text("pre-tool-delta");
				response.role = MessageRole::ASSISTANT;
				response.content = String();
				ToolCall& call = response.tool_calls.Add();
				call.id = "multi-step-call";
				call.name = "file_read";
				call.arguments = "{\"path\": \"definitely-missing-regression.txt\"}";
				return true;   // tool round: the agent runs it and requests again
			}
			on_text("post-tool-delta");
			response.role = MessageRole::ASSISTANT;
			response.content = label + " after-tool response";
			return true;
		}
		if(mode == INTERLEAVED) {
			on_text(label + "-delta-1");
			if(!gate || !gate->WaitFirst())
				return false;
			on_text(label + "-delta-2");
			if(!gate->WaitSecond())
				return false;
		}
		else {
			on_text("first-delta");
			on_text("second-delta");
		}
		response.role = MessageRole::ASSISTANT;
		response.content = label + " final response";
		return true;
	}
	bool LoadApiKey() override { return true; }
	Vector<String> GetAllowedModels() override { return Vector<String>(); }
	void SetCancelToken(std::atomic<bool>* token) override { cancel_token = token; }
	GenerationUsage GetLastUsage() const override { return GenerationUsage(); }
	int Calls() const { return stream_calls.load() + plain_calls.load(); }
	Vector<int> ToolCounts() const {
		std::lock_guard<std::mutex> lock(mutex_);
		return clone(tool_counts_);
	}

private:
	mutable std::mutex mutex_;
	Vector<int> tool_counts_;
	void RecordTools(const Vector<Tool*>& tools)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		tool_counts_.Add(tools.GetCount());
	}
};

class StreamEventLog {
	mutable std::mutex mutex_;
	std::vector<AgentSessionStreamEvent> events_;

public:
	void Add(const AgentSessionStreamEvent& event)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		events_.push_back(event);
	}
	std::vector<AgentSessionStreamEvent> Snapshot() const
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return events_;
	}
};

static bool WaitForStreamState(AgentSessionRuntime& runtime, const String& id,
	                            const StreamingMockProvider& provider, const String& status)
{
	int64 deadline = msecs() + 5000;
	while(msecs() < deadline) {
		AgentSessionInfo info;
		if(runtime.GetInfo(id, info) && info.status == status && provider.Calls() > 0)
			return true;
		Sleep(5);
	}
	return false;
}

static bool ConversationHasMessage(const Conversation& conversation, const String& role,
	                               const String& text)
{
	for(int id : conversation.GetPath()) {
		const ConversationMessage& message = conversation.Get(id);
		if(message.role == role && message.content == text)
			return true;
	}
	return false;
}

static ChatMessage MakeToolCallResponse(const String& id, const String& name, const String& args_json)
{
	ChatMessage m;
	m.role = MessageRole::ASSISTANT;
	ToolCall tc;
	tc.id = id;
	tc.name = name;
	tc.arguments = args_json;
	m.tool_calls.Add(tc);
	return m;
}

static ChatMessage MakeContentResponse(const String& content)
{
	ChatMessage m;
	m.role = MessageRole::ASSISTANT;
	m.content = content;
	return m;
}

static void AddUnsolicitedShellScript(ToolPolicyMockProvider& provider, const String& marker)
{
	ValueMap args;
	args.Add("command", "printf escaped > '" + marker + "'");
	provider.script.Add(MakeToolCallResponse("unrequested-shell", "shell", AsJSON(Value(args))));
	provider.script.Add(MakeContentResponse("No tool was executed."));
}

static bool WaitForRuntimeReady(AgentSessionRuntime& runtime, const String& id,
	                            const ToolPolicyMockProvider& provider, int expected_calls)
{
	int64 deadline = msecs() + 5000;
	while(msecs() < deadline) {
		AgentSessionInfo info;
		if(runtime.GetInfo(id, info) && info.status == "ready" && provider.Calls() >= expected_calls)
			return true;
		Sleep(5);
	}
	return false;
}

static bool CheckNoToolsTurn(AgentSessionRuntime& runtime, const String& id,
	                         const ToolPolicyMockProvider& provider, const String& marker,
	                         const String& prior_text, const String& label)
{
	String error;
	if(!runtime.Send(id, "ask for an unauthorized shell action", error)) {
		Cerr() << "FAILED: " << label << " send failed: " << error << "\n";
		return false;
	}
	if(!WaitForRuntimeReady(runtime, id, provider, 2)) {
		Cerr() << "FAILED: " << label << " did not finish its scripted provider rounds\n";
		return false;
	}
	Vector<int> counts = provider.ToolCounts();
	if(counts.GetCount() != 2 || counts[0] != 0 || counts[1] != 0) {
		Cerr() << "FAILED: " << label << " provider request did not have an empty tool list\n";
		return false;
	}
	Conversation conversation;
	if(!runtime.GetConversation(id, conversation)) {
		Cerr() << "FAILED: " << label << " conversation could not be read\n";
		return false;
	}
	bool rejected = false, final_response = false, prior_preserved = prior_text.IsEmpty();
	for(int message_id : conversation.GetPath()) {
		const ConversationMessage& message = conversation.Get(message_id);
		if(message.role == "tool" && message.tool_call_id == "unrequested-shell" &&
		   message.content.Find("Tool 'shell' not found") >= 0)
			rejected = true;
		if(message.role == "assistant" && message.content == "No tool was executed.")
			final_response = true;
		if(message.content == prior_text && message.role != "tool")
			prior_preserved = true;
	}
	if(!rejected || !final_response || !prior_preserved || FileExists(marker)) {
		Cerr() << "FAILED: " << label << " executed an unsolicited tool, lost transcript or missed rejection\n";
		return false;
	}
	return true;
}

static bool RunTest18()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 18: Loop Detector Unit Test                 ===\n";
	Cout() << "========================================================\n";

	LoopDetector d;
	if(d.GetConsecutiveLimit() != 3 || d.GetGlobalLimit() != 10) {
		Cerr() << "FAILED: Default limits mismatch\n";
		return false;
	}
	if(!d.Check("shell", "{\"command\":\"a\"}").IsEmpty() ||
	   !d.Check("list_dir", "{}").IsEmpty()) {
		Cerr() << "FAILED: Distinct first calls must not fire\n";
		return false;
	}
	if(!d.Check("shell", "{\"command\":\"a\"}").IsEmpty()) {
		Cerr() << "FAILED: Non-consecutive repeat must not fire\n";
		return false;
	}
	d.Reset();
	if(!d.Check("shell", "{\"command\":\"a\"}").IsEmpty() ||
	   !d.Check("shell", "{\"command\":\"a\"}").IsEmpty()) {
		Cerr() << "FAILED: First two consecutive calls must not fire\n";
		return false;
	}
	String fired = d.Check("shell", "{\"command\":\"a\"}");
	if(fired.Find("Loop detected") < 0 || fired.Find("in a row") < 0 || !d.IsLoopDetected()) {
		Cerr() << "FAILED: Third consecutive call must fire: " << fired << "\n";
		return false;
	}
	d.Reset();
	if(d.IsLoopDetected() || !d.GetDiagnosis().IsEmpty() || !d.Check("shell", "{\"command\":\"a\"}").IsEmpty()) {
		Cerr() << "FAILED: Reset must clear all state\n";
		return false;
	}

	LoopDetector g;
	for(int i = 0; i < 9; i++) {
		if(!g.Check("shell", "{\"n\":1}").IsEmpty() || !g.Check("list_dir", "{}").IsEmpty()) {
			Cerr() << "FAILED: Interleaved calls must not fire (i=" << i << ")\n";
			return false;
		}
	}
	String global_fired = g.Check("shell", "{\"n\":1}");
	if(global_fired.Find("Loop detected") < 0 || global_fired.Find("identical arguments") < 0) {
		Cerr() << "FAILED: Tenth global duplicate must fire: " << global_fired << "\n";
		return false;
	}

	LoopDetector c;
	c.SetLimits(0, -5);
	if(c.GetConsecutiveLimit() != 1 || c.GetGlobalLimit() != 1) {
		Cerr() << "FAILED: SetLimits clamping mismatch\n";
		return false;
	}
	if(c.Check("t", "{}").IsEmpty()) {
		Cerr() << "FAILED: Limit 1 must fire on first call\n";
		return false;
	}

	Cout() << "Task 18 PASSED (Verified consecutive/global detection, reset and clamping)\n";
	return true;
}

static bool RunTest19()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 19: TodoWrite Tool & Persistence Test       ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_todo_test");
	RealizeDirectory(ws);
	String store = TodoStore::GetStorePath(ws);
	FileDelete(store);

	TodoWriteTool tool;
	String r = tool.Execute(ValueMap(), ws);
	if(r != "Error: missing required parameter 'todos'.") {
		Cerr() << "FAILED: Missing todos error mismatch: " << r << "\n";
		return false;
	}

	ValueMap t1;
	t1.Add("content", "Implement loop detection");
	t1.Add("status", "in_progress");
	t1.Add("priority", "high");
	ValueMap t2;
	t2.Add("content", "Write docs");
	t2.Add("status", "pending");
	t2.Add("priority", "low");
	ValueArray todos;
	todos.Add(Value(t1));
	todos.Add(Value(t2));
	ValueMap args;
	args.Add("todos", Value(todos));

	r = tool.Execute(args, ws);
	if(r.Find("Todo list updated") < 0 || r.Find("[in_progress] (high) Implement loop detection") < 0 ||
	   r.Find("[pending] (low) Write docs") < 0) {
		Cerr() << "FAILED: Valid write output mismatch: " << r << "\n";
		return false;
	}
	if(!FileExists(store)) {
		Cerr() << "FAILED: Store file missing: " << store << "\n";
		return false;
	}

	Vector<TodoItem> loaded;
	if(!TodoStore::Load(ws, loaded) || loaded.GetCount() != 2 ||
	   loaded[0].content != "Implement loop detection" || loaded[1].status != "pending") {
		Cerr() << "FAILED: Reloaded todo state mismatch\n";
		return false;
	}

	ValueMap bad;
	bad.Add("content", "x");
	bad.Add("status", "done");
	bad.Add("priority", "high");
	ValueArray ba;
	ba.Add(Value(bad));
	ValueMap bad_args;
	bad_args.Add("todos", Value(ba));
	r = tool.Execute(bad_args, ws);
	if(r.Find("invalid status") < 0) {
		Cerr() << "FAILED: Invalid status error mismatch: " << r << "\n";
		return false;
	}

	ValueMap empty_item;
	empty_item.Add("content", "");
	empty_item.Add("status", "pending");
	empty_item.Add("priority", "low");
	ValueArray ea;
	ea.Add(Value(empty_item));
	ValueMap empty_args;
	empty_args.Add("todos", Value(ea));
	r = tool.Execute(empty_args, ws);
	if(r.Find("empty content") < 0) {
		Cerr() << "FAILED: Empty content error mismatch: " << r << "\n";
		return false;
	}

	ValueMap non_array_args;
	non_array_args.Add("todos", Value("nope"));
	r = tool.Execute(non_array_args, ws);
	if(r.Find("must be an array") < 0) {
		Cerr() << "FAILED: Non-array error mismatch: " << r << "\n";
		return false;
	}

	ValueArray junk_arr;
	junk_arr.Add(Value("junk"));
	ValueMap junk_args;
	junk_args.Add("todos", Value(junk_arr));
	r = tool.Execute(junk_args, ws);
	if(r.Find("is not an object") < 0) {
		Cerr() << "FAILED: Non-object item error mismatch: " << r << "\n";
		return false;
	}

	SaveFile(store, "not json {{{");
	Vector<TodoItem> junk;
	if(TodoStore::Load(ws, junk)) {
		Cerr() << "FAILED: Malformed store file must fail to load\n";
		return false;
	}

	FileDelete(store);
	Vector<TodoItem> fresh;
	if(!TodoStore::Load(ws, fresh) || fresh.GetCount() != 0) {
		Cerr() << "FAILED: Missing store file must load as fresh empty state\n";
		return false;
	}

	Cout() << "Task 19 PASSED (Verified validation, persistence, reload and error paths)\n";
	return true;
}

static bool RunTest21()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 21: LSP Client & Tool Against Clangd        ===\n";
	Cout() << "========================================================\n";

	String clangd;
	for(String dir : Split(GetEnv("PATH"), ':', false)) {
		String candidate = AppendFileName(dir, "clangd");
		if(FileExists(candidate)) {
			clangd = candidate;
			break;
		}
	}
	String llvm_clangd = "/usr/lib/llvm/23/bin/clangd";
	if(clangd.IsEmpty() && FileExists(llvm_clangd))
		clangd = llvm_clangd;
	if(clangd.IsEmpty()) {
		Cout() << "Note: clangd not found, LSP test skipped.\n";
		return true;
	}

	String ws = AppendFileName(GetTempPath(), "sweagent_lsp_test");
	RealizeDirectory(ws);
	String header_path = AppendFileName(ws, "fixture.h");
	String source_path = AppendFileName(ws, "fixture.cpp");
	SaveFile(header_path,
		"int Answer();\n"
		"int Unreferenced();\n"
		"int HeaderOnly() { return 7; }\n");
	SaveFile(source_path,
		"#include \"fixture.h\"\n"
		"int Answer() { return 42; }\n"
		"int main() { return Answer() + HeaderOnly(); }\n");

	LspTool tool(clangd, ws);
	ValueMap open_args;
	open_args.Add("operation", Value("documentSymbol"));
	open_args.Add("path", Value("fixture.h"));
	String r = tool.Execute(open_args, ws);
	if(r.Find("Answer") < 0) {
		Cerr() << "FAILED: documentSymbol missing 'Answer': " << r << "\n";
		return false;
	}

	ValueMap def_args;
	def_args.Add("operation", Value("goToDefinition"));
	def_args.Add("path", Value("fixture.cpp"));
	def_args.Add("line", Value(3));
	def_args.Add("character", Value(32));
	r = tool.Execute(def_args, ws);
	if(r.Find("fixture.h") < 0) {
		Cerr() << "FAILED: goToDefinition did not resolve to fixture.h: " << r << "\n";
		return false;
	}

	ValueMap sym_args;
	sym_args.Add("operation", Value("workspaceSymbol"));
	sym_args.Add("query", Value("Unreferenced"));
	r = tool.Execute(sym_args, ws);
	if(r.Find("Unreferenced") < 0) {
		Cerr() << "FAILED: workspaceSymbol query failed: " << r << "\n";
		return false;
	}

	ValueMap hover_args;
	hover_args.Add("operation", Value("hover"));
	hover_args.Add("path", Value("fixture.cpp"));
	hover_args.Add("line", Value(3));
	hover_args.Add("character", Value(32));
	r = tool.Execute(hover_args, ws);
	if(r.Find("int") < 0) {
		Cerr() << "FAILED: hover on HeaderOnly missing 'int': " << r << "\n";
		return false;
	}

	ValueMap bad_args;
	bad_args.Add("operation", Value("goToDefinition"));
	r = tool.Execute(bad_args, ws);
	if(r != "Error: missing required parameter 'path' for operation 'goToDefinition'.") {
		Cerr() << "FAILED: Missing path error mismatch: " << r << "\n";
		return false;
	}

	ValueMap unknown_args;
	unknown_args.Add("operation", Value("teleport"));
	r = tool.Execute(unknown_args, ws);
	if(r.Find("unknown operation") < 0) {
		Cerr() << "FAILED: Unknown operation error mismatch: " << r << "\n";
		return false;
	}

	FileDelete(header_path);
	FileDelete(source_path);
	Cout() << "Task 21 PASSED (Verified clangd initialize, symbols, definition and validation)\n";
	return true;
}

static bool RunTest22()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 22: End-to-End Offline Agent CLI Flow       ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_e2e_test");
	RealizeDirectory(ws);
	String todo_store = TodoStore::GetStorePath(ws);
	FileDelete(todo_store);

	ScriptedMockProvider prov;
	prov.script.Add(MakeToolCallResponse("t1", "todo_write",
		"{\"todos\":[{\"content\":\"Plan the fix\",\"status\":\"in_progress\",\"priority\":\"high\"}]}"));
	prov.script.Add(MakeToolCallResponse("t2", "shell", "{\"command\":\"echo E2E_MARK > e2e_marker.txt\"}"));
	prov.script.Add(MakeToolCallResponse("t3", "file_read", "{\"path\":\"e2e_marker.txt\"}"));
	prov.script.Add(MakeToolCallResponse("t4", "todo_write",
		"{\"todos\":[{\"content\":\"Plan the fix\",\"status\":\"completed\",\"priority\":\"high\"}]}"));
	prov.script.Add(MakeContentResponse("Task completed."));

	Agent agent(10);
	agent.SetProvider(&prov);
	agent.config.workspace_dir = ws;
	agent.AddTool(new ShellTool);
	agent.AddTool(new FileReadTool);
	agent.AddTool(new TodoWriteTool);
	Vector<String> events;
	agent.WhenAction = [&](const String& tool, const ValueMap& args) {
		events.Add("action:" + tool);
	};
	agent.WhenFinished = [&](const String& fin) {
		events.Add("finished:" + fin);
	};

	bool ok = agent.ExecuteTask("Run the end-to-end offline flow.");
	if(!ok || prov.calls_made != 5) {
		Cerr() << "FAILED: Agent run mismatch (ok=" << ok << ", calls=" << prov.calls_made << ")\n";
		return false;
	}
	if(events.GetCount() != 5 || events[0] != "action:todo_write" ||
	   events[3] != "action:todo_write" || events[4] != "finished:Task completed.") {
		Cerr() << "FAILED: Event sequence mismatch\n";
		for(int i = 0; i < events.GetCount(); i++)
			Cerr() << "  event " << i << ": " << events[i] << "\n";
		return false;
	}

	String marker = LoadFile(AppendFileName(ws, "e2e_marker.txt"));
	if(marker.Find("E2E_MARK") < 0) {
		Cerr() << "FAILED: Shell tool did not create marker file\n";
		return false;
	}

	Vector<TodoItem> todos;
	if(!TodoStore::Load(ws, todos) || todos.GetCount() != 1 ||
	   todos[0].status != "completed") {
		Cerr() << "FAILED: Todo state not persisted correctly\n";
		return false;
	}

	ChatMessage last = prov.script[4];
	(void)last;
	const Vector<ChatMessage>& history = agent.GetMessages();
	bool saw_tool_result = false;
	for(int i = 0; i < history.GetCount(); i++)
		if(history[i].role == MessageRole::TOOL)
			saw_tool_result = true;
	if(!saw_tool_result) {
		Cerr() << "FAILED: History missing tool messages\n";
		return false;
	}

	FileDelete(todo_store);
	FileDelete(AppendFileName(ws, "e2e_marker.txt"));
	Cout() << "Task 22 PASSED (Verified offline end-to-end: todo, shell, read, history)\n";
	return true;
}

static bool RunTest23()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 23: Session Store Roundtrip & Listing       ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_session_test");
	RealizeDirectory(ws);
	String dir = SessionStore::GetSessionDir(ws);
	DeleteFolderDeep(dir);

	AgentSession s;
	s.id = "sess-a";
	s.task = "First task";
	ChatMessage m1;
	m1.role = MessageRole::USER;
	m1.content = "hello";
	ChatMessage m2;
	m2.role = MessageRole::ASSISTANT;
	m2.content = "world";
	m2.reasoning = "thinking";
	s.conversation.Append(m1);
	s.conversation.Append(m2);
	if(!SessionStore::Save(ws, s)) {
		Cerr() << "FAILED: Save returned false\n";
		return false;
	}
	if(!SessionStore::Exists(ws, "sess-a")) {
		Cerr() << "FAILED: Exists after Save is false\n";
		return false;
	}

	AgentSession loaded;
	if(!SessionStore::Load(ws, "sess-a", loaded) || !loaded.IsValid() ||
	   loaded.task != "First task" || loaded.GetMessages().GetCount() != 2 ||
	   loaded.GetMessages()[1].content != "world" || loaded.GetMessages()[1].reasoning != "thinking") {
		Cerr() << "FAILED: Roundtrip mismatch\n";
		return false;
	}
	if(loaded.created <= 0 || loaded.updated <= 0) {
		Cerr() << "FAILED: Timestamps not stamped (created=" << loaded.created << ", updated=" << loaded.updated << ")\n";
		return false;
	}

	AgentSession s2;
	s2.id = "sess-b";
	s2.task = "Second task";
	SessionStore::Save(ws, s2);
	Vector<String> ids = SessionStore::List(ws);
	if(ids.GetCount() != 2 || ids[0] != "sess-a" || ids[1] != "sess-b") {
		Cerr() << "FAILED: List mismatch\n";
		for(int i = 0; i < ids.GetCount(); i++)
			Cerr() << "  id: " << ids[i] << "\n";
		return false;
	}

	String bad_id = SessionStore::GenerateId();
	if(bad_id.Find("-") < 0 || bad_id.Find("/") >= 0) {
		Cerr() << "FAILED: GenerateId not filename-safe: " << bad_id << "\n";
		return false;
	}

	SaveFile(AppendFileName(dir, "sess-c.json"), "broken {{{ json");
	AgentSession broken;
	if(SessionStore::Load(ws, "sess-c", broken)) {
		Cerr() << "FAILED: Corrupt session file must fail to load\n";
		return false;
	}
	ids = SessionStore::List(ws);
	if(ids.GetCount() != 3 || ids[2] != "sess-c") {
		Cerr() << "FAILED: List should include corrupt file id\n";
		return false;
	}

	if(!SessionStore::Delete(ws, "sess-b") || SessionStore::Exists(ws, "sess-b")) {
		Cerr() << "FAILED: Delete/Exists mismatch\n";
		return false;
	}
	if(!SessionStore::Delete(ws, "sess-nonexistent")) {
		Cerr() << "FAILED: Delete of missing session should return true\n";
		return false;
	}

	// Sessions saved before the transcript became a Conversation have a "history" array.
	SaveFile(AppendFileName(SessionStore::GetSessionDir(ws), "sess-old.json"),
	         "{\"id\":\"sess-old\",\"task\":\"t\",\"created\":1,\"updated\":2,\"history\":["
	         "{\"role\":0,\"content\":\"sys\"},{\"role\":1,\"content\":\"do it\"},"
	         "{\"role\":2,\"content\":\"\",\"reasoning\":\"r\",\"tool_calls\":[{\"id\":\"c1\",\"name\":\"shell\",\"arguments\":\"{}\"}]},"
	         "{\"role\":3,\"content\":\"ok\",\"tool_call_id\":\"c1\"}]}");
	AgentSession old;
	Vector<ChatMessage> oh;
	if(SessionStore::Load(ws, "sess-old", old))
		oh = old.GetMessages();
	if(old.conversation.system != "sys" || oh.GetCount() != 4 || oh[2].tool_calls.GetCount() != 1 ||
	   oh[2].reasoning != "r" || oh[3].tool_call_id != "c1" || oh[3].role != MessageRole::TOOL) {
		Cerr() << "FAILED: old history session not converted (" << oh.GetCount() << " messages)\n";
		return false;
	}
	SessionStore::Delete(ws, "sess-old");

	SessionStore::Delete(ws, "sess-a");
	SessionStore::Delete(ws, "sess-c");
	DeleteFolderDeep(dir);
	Cout() << "Task 23 PASSED (Verified save/load/list/delete, timestamps, corrupt handling)\n";
	return true;
}

static bool RunTest24()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 24: Agent Session Persistence Across Runs   ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_persist_test");
	RealizeDirectory(ws);
	String dir = SessionStore::GetSessionDir(ws);
	DeleteFolderDeep(dir);

	{
		ScriptedMockProvider prov;
		prov.script.Add(MakeToolCallResponse("p1", "shell", "{\"command\":\"echo P1 > p1.txt\"}"));
		prov.script.Add(MakeContentResponse("First run done."));

		Agent agent(10);
		agent.SetProvider(&prov);
		agent.config.workspace_dir = ws;
		agent.config.session_id = "persist-test";
		agent.AddTool(new ShellTool);
		if(!agent.ExecuteTask("Do phase one.")) {
			Cerr() << "FAILED: First run must succeed\n";
			return false;
		}
	}

	if(!SessionStore::Exists(ws, "persist-test")) {
		Cerr() << "FAILED: Session file not persisted after first run\n";
		return false;
	}

	{
		ScriptedMockProvider prov;
		prov.script.Add(MakeContentResponse("Resumed and finished."));

		Agent agent(10);
		agent.SetProvider(&prov);
		agent.config.workspace_dir = ws;
		agent.config.session_id = "persist-test";
		agent.AddTool(new ShellTool);
		int user_msgs = 0;
		agent.WhenAction = [&](const String& tool, const ValueMap& args) { (void)tool; (void)args; };

		if(!agent.ExecuteTask("Now phase two.")) {
			Cerr() << "FAILED: Resumed run must succeed\n";
			return false;
		}

		const Vector<ChatMessage>& history = agent.GetMessages();
		for(int i = 0; i < history.GetCount(); i++) {
			if(history[i].role == MessageRole::USER)
				user_msgs++;
			if(history[i].role == MessageRole::ASSISTANT &&
			   history[i].content == "First run done.")
				user_msgs += 100;
		}
		if(history.GetCount() < 4 || user_msgs < 101) {
			Cerr() << "FAILED: Resumed history incomplete (count=" << history.GetCount()
			       << ", user+assistant=" << user_msgs << ")\n";
			return false;
		}
		int sys_count = 0;
		for(int i = 0; i < history.GetCount(); i++)
			if(history[i].role == MessageRole::SYSTEM)
				sys_count++;
		if(sys_count > 1) {
			Cerr() << "FAILED: Duplicate system messages after resume: " << sys_count << "\n";
			return false;
		}
	}

	AgentSession final_s;
	if(!SessionStore::Load(ws, "persist-test", final_s) || final_s.conversation.messages.IsEmpty()) {
		Cerr() << "FAILED: Final session not persisted after resumed run\n";
		return false;
	}
	String last_content;
	Vector<ChatMessage> final_h = final_s.GetMessages();
	for(int i = final_h.GetCount() - 1; i >= 0; i--) {
		if(final_h[i].role == MessageRole::ASSISTANT &&
		   final_h[i].tool_calls.IsEmpty()) {
			last_content = final_h[i].content;
			break;
		}
	}
	if(last_content != "Resumed and finished.") {
		Cerr() << "FAILED: Final assistant content mismatch: " << last_content << "\n";
		return false;
	}

	{
		Agent agent(10);
		agent.config.workspace_dir = ws;
		agent.config.session_id = "persist-test";
		if(!agent.ResumeSession("persist-test")) {
			Cerr() << "FAILED: ResumeSession for rewind failed: " << agent.session_error << "\n";
			return false;
		}
		int full_count = agent.GetMessages().GetCount();
		if(!agent.RewindSession(2) || agent.GetMessages().GetCount() >= full_count ||
		   agent.GetMessages().Top().role != MessageRole::USER) {
			Cerr() << "FAILED: Rewind result invalid (full=" << full_count
			       << ", now=" << agent.GetMessages().GetCount() << ")\n";
			return false;
		}
		AgentSession rewound;
		if(!SessionStore::Load(ws, "persist-test", rewound) ||
		   rewound.GetMessages().GetCount() != agent.GetMessages().GetCount()) {
			Cerr() << "FAILED: Rewound state not persisted\n";
			return false;
		}
	}

	SessionStore::Delete(ws, "persist-test");
	DeleteFolderDeep(dir);
	FileDelete(AppendFileName(ws, "p1.txt"));

	// Legacy `history` sessions must also resume through the normal agent workflow.
	String legacy_ws = AppendFileName(GetTempPath(), "sweagent_legacy_session_workflow");
	String legacy_dir = SessionStore::GetSessionDir(legacy_ws);
	DeleteFolderDeep(legacy_dir);
	RealizeDirectory(legacy_dir);
	SaveFile(AppendFileName(legacy_dir, "legacy.json"),
	         "{\"id\":\"legacy\",\"task\":\"Legacy task\",\"history\":["
	         "{\"role\":0,\"content\":\"Legacy system\"},"
	         "{\"role\":1,\"content\":\"Prior request\"},"
	         "{\"role\":2,\"content\":\"\",\"reasoning\":\"Legacy reasoning\","
	         "\"tool_calls\":[{\"id\":\"legacy-call\",\"name\":\"read_file\",\"arguments\":\"{}\"}]},"
	         "{\"role\":3,\"content\":\"Legacy tool result\",\"tool_call_id\":\"legacy-call\"},"
	         "{\"role\":2,\"content\":\"Prior response\"}]} ");
	ScriptedMockProvider legacy_provider;
	legacy_provider.script.Add(MakeContentResponse("Legacy session continued."));
	Agent legacy_agent(2);
	legacy_agent.SetProvider(&legacy_provider);
	legacy_agent.config.workspace_dir = legacy_ws;
	legacy_agent.config.system_prompt = "Current system";
	legacy_agent.config.model_name = "demo/model";
	if(!legacy_agent.ResumeSession("legacy")) {
		Cerr() << "FAILED: ResumeSession rejected legacy history: " << legacy_agent.session_error << "\n";
		return false;
	}
	Vector<ChatMessage> legacy_messages = legacy_agent.GetMessages();
	if(legacy_messages.GetCount() != 5 || legacy_messages[1].content != "Prior request" ||
	   legacy_messages[2].reasoning != "Legacy reasoning" ||
	   legacy_messages[2].tool_calls.GetCount() != 1 ||
	   legacy_messages[3].tool_call_id != "legacy-call" || legacy_messages[4].content != "Prior response") {
		Cerr() << "FAILED: ResumeSession lost converted legacy transcript fields\n";
		return false;
	}
	if(!legacy_agent.ExecuteTask("Continue the legacy task") || legacy_provider.calls_made != 1) {
		Cerr() << "FAILED: legacy session did not continue with the scripted provider\n";
		return false;
	}
	AgentSession migrated;
	if(!SessionStore::Load(legacy_ws, "legacy", migrated) ||
	   migrated.GetMessages().Top().content != "Legacy session continued." ||
	   LoadFile(AppendFileName(legacy_dir, "legacy.json")).Find("\"conversation\"") < 0) {
		Cerr() << "FAILED: resumed legacy session was not persisted in the new format\n";
		return false;
	}
	DeleteFolderDeep(legacy_dir);
	Cout() << "Task 24 PASSED (Verified resume, rewind, continuation and persistence)\n";
	return true;
}

static bool RunTest41()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 41: Agent Team Plan, Workers and Cancellation ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_team_runner_test");
	DeleteFolderDeep(ws);
	RealizeDirectory(ws);
	ScriptedMockProvider provider;
	provider.script.Add(MakeContentResponse(
		"[{\"title\":\"Inspect fixture\",\"task\":\"Inspect the fixture\",\"role\":\"Reviewer\"},"
		"{\"title\":\"Run checks\",\"task\":\"Run the focused checks\",\"role\":\"Tester\"}]"));
	provider.script.Add(MakeToolCallResponse("review-write", "shell", "{\"command\":\"printf reviewer > reviewer.txt\"}"));
	provider.script.Add(MakeContentResponse("Fixture inspected."));
	provider.script.Add(MakeToolCallResponse("test-write", "shell", "{\"command\":\"printf tester > tester.txt\"}"));
	provider.script.Add(MakeContentResponse("Checks completed."));

	AgentTeamConfig config;
	config.goal = "Review the fixture and run focused checks.";
	config.workspace_dir = ws;
	config.model_name = "demo/model";
	config.planner_max_steps = 1;
	config.worker_max_steps = 3;
	config.max_run_seconds = 30;
	AgentTeamRunner runner;
	runner.provider = &provider;
	Vector<AgentTeamTodo> plan;
	Vector<String> todo_events;
	Vector<String> agent_ids;
	int conversation_updates = 0;
	bool saw_nonempty_snapshot = false;
	runner.WhenPlan = [&](const Vector<AgentTeamTodo>& tasks) { plan = clone(tasks); };
	runner.WhenTodo = [&](int i, const AgentTeamTodo& todo) {
		todo_events.Add(Format("%d:%s", i, todo.status));
	};
	runner.WhenAgent = [&](const String& id, const String&, const String&, const Conversation& conversation) {
		conversation_updates++;
		bool seen = false;
		for(const String& existing : agent_ids)
			if(existing == id)
				seen = true;
		if(!seen)
			agent_ids.Add(id);
		if(!conversation.GetPath().IsEmpty())
			saw_nonempty_snapshot = true;
	};
	std::atomic<bool> stop_requested(false);
	AgentTeamResult result = runner.Run(config, [&] { return stop_requested.load(); });
	if(!result.success || result.status != "Complete" || provider.calls_made != 5 || plan.GetCount() != 2 ||
	   plan[0].title != "Inspect fixture" || plan[0].status != "pending" ||
	   plan[1].title != "Run checks" || plan[1].status != "pending" ||
	   result.todos.GetCount() != 2 || result.todos[0].status != "completed" ||
	   result.todos[1].status != "completed" ||
	   todo_events.GetCount() != 4 || todo_events[0] != "0:in_progress" || todo_events[1] != "0:completed" ||
	   todo_events[2] != "1:in_progress" || todo_events[3] != "1:completed" ||
	   agent_ids.GetCount() != 3 || conversation_updates < 10 || !saw_nonempty_snapshot ||
	   TrimBoth(LoadFile(AppendFileName(ws, "reviewer.txt"))) != "reviewer" ||
	   TrimBoth(LoadFile(AppendFileName(ws, "tester.txt"))) != "tester") {
		Cerr() << "FAILED: Agent team did not plan and execute the scripted tasks correctly (" << result.status << ")\n";
		DeleteFolderDeep(ws);
		return false;
	}
	DeleteFolderDeep(ws);

	ScriptedMockProvider cancel_provider;
	cancel_provider.script.Add(MakeContentResponse(
		"[{\"title\":\"One task\",\"task\":\"Do one task\",\"role\":\"Worker\"}]"));
	cancel_provider.script.Add(MakeToolCallResponse("cancel-sleep", "shell", "{\"command\":\"exec sleep 10\"}"));
	AgentTeamRunner cancel_runner;
	cancel_runner.provider = &cancel_provider;
	std::atomic<bool> cancel(false);
	String cancel_ws = AppendFileName(GetTempPath(), "sweagent_team_runner_cancel_test");
	DeleteFolderDeep(cancel_ws);
	RealizeDirectory(cancel_ws);
	AgentTeamConfig cancel_config = config;
	cancel_config.workspace_dir = cancel_ws;
	cancel_config.tool_timeout_seconds = 5;
	Thread cancel_thread;
	int64 cancel_started = msecs();
	cancel_thread.Run([&] {
		Sleep(250);
		cancel.store(true);
	});
	AgentTeamResult stopped = cancel_runner.Run(cancel_config, [&] { return cancel.load(); });
	cancel_thread.Wait();
	int64 cancel_elapsed = msecs() - cancel_started;
	if(stopped.success || stopped.status != "Stopped" || cancel_provider.calls_made != 2 || cancel_elapsed > 3000) {
		Cerr() << "FAILED: Agent Team did not terminate an active shell on Stop (" << cancel_elapsed << " ms)\n";
		DeleteFolderDeep(cancel_ws);
		return false;
	}
	DeleteFolderDeep(cancel_ws);

	ScriptedMockProvider timeout_provider;
	timeout_provider.script.Add(MakeContentResponse(
		"[{\"title\":\"One task\",\"task\":\"Do one task\",\"role\":\"Worker\"}]"));
	timeout_provider.script.Add(MakeToolCallResponse("timeout-sleep", "shell", "{\"command\":\"exec sleep 10\"}"));
	timeout_provider.script.Add(MakeContentResponse("The timed-out command was stopped safely."));
	AgentTeamRunner timeout_runner;
	timeout_runner.provider = &timeout_provider;
	bool saw_tool_timeout = false;
	timeout_runner.WhenAgent = [&](const String& id, const String&, const String&, const Conversation& c) {
		if(id != "worker-task-1")
			return;
		for(const ChatMessage& message : c.BuildPrompt())
			if(message.role == MessageRole::TOOL && message.content.Find("timed out after 1 seconds") >= 0)
				saw_tool_timeout = true;
	};
	String timeout_ws = AppendFileName(GetTempPath(), "sweagent_team_runner_timeout_test");
	DeleteFolderDeep(timeout_ws);
	RealizeDirectory(timeout_ws);
	AgentTeamConfig timeout_config = config;
	timeout_config.workspace_dir = timeout_ws;
	timeout_config.tool_timeout_seconds = 1;
	int64 timeout_started = msecs();
	std::atomic<bool> never_cancel_timeout(false);
	AgentTeamResult timed_tool = timeout_runner.Run(timeout_config, [&] { return never_cancel_timeout.load(); });
	int64 tool_elapsed = msecs() - timeout_started;
	if(!timed_tool.success || timeout_provider.calls_made != 3 || !saw_tool_timeout || tool_elapsed > 3000) {
		Cerr() << "FAILED: Agent Team shell tool did not honor its timeout (" << tool_elapsed << " ms)\n";
		DeleteFolderDeep(timeout_ws);
		return false;
	}
	DeleteFolderDeep(timeout_ws);

	ScriptedMockProvider deadline_provider;
	deadline_provider.script.Add(MakeContentResponse(
		"[{\"title\":\"One task\",\"task\":\"Do one task\",\"role\":\"Worker\"}]"));
	AgentTeamRunner deadline_runner;
	deadline_runner.provider = &deadline_provider;
	deadline_runner.WhenAgent = [&](const String& id, const String&, const String&, const Conversation& c) {
		int last = c.GetLast();
		if(id == "planner" && last >= 0 && c.Get(last).role == "user")
			Sleep(1050);
	};
	// A workspace of its own, as the runs above: `ws` is deleted after the first run, and the
	// runner does not start without its workspace.
	String deadline_ws = AppendFileName(GetTempPath(), "sweagent_team_runner_deadline_test");
	DeleteFolderDeep(deadline_ws);
	RealizeDirectory(deadline_ws);
	AgentTeamConfig deadline_config = config;
	deadline_config.workspace_dir = deadline_ws;
	deadline_config.max_run_seconds = 1;
	std::atomic<bool> never_cancel(false);
	AgentTeamResult timed_out = deadline_runner.Run(deadline_config, [&] { return never_cancel.load(); });
	DeleteFolderDeep(deadline_ws);
	if(timed_out.success || timed_out.status != "Deadline exceeded" || deadline_provider.calls_made != 1) {
		Cerr() << "FAILED: Agent team did not enforce its global deadline (" << timed_out.status << ", "
		       << deadline_provider.calls_made << " provider calls)\n";
		return false;
	}
	Cout() << "Task 41 PASSED (Planner, sequential workers, snapshots, tool timeout and cancellation)\n";
	return true;
}

static bool RunTest25()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 25: Plans Memory Store & Guarded Writes     ===\n";
	Cout() << "========================================================\n";

	// Isolated root override so the live Plans store is never touched.
	String root = AppendFileName(GetTempPath(), "sweagent_memory_root");
	DeleteFolderDeep(root);
	if(!RealizeDirectory(root)) {
		Cerr() << "FAILED: cannot create test root\n";
		return false;
	}
	SweMemoryStore::SetRootOverride(root);

	String ws = AppendFileName(GetTempPath(), "sweagent_memory_test");
	RealizeDirectory(ws);

	MemorySaveTool save_tool;
	MemorySearchTool search_tool;

	ValueMap n1;
	n1.Add("title", Value("build_commands"));
	n1.Add("content", Value("The project uses uppbuilder.\nBuild with: uppbuilder examples/SweAgentDemo -m CLANG\n"));
	String r = save_tool.Execute(n1, ws);
	if(r.Find("Memory saved: 'build_commands'") < 0 || r.Find("personal memory") < 0 ||
	   r.Find("created") < 0) {
		Cerr() << "FAILED: Save note 1 output mismatch: " << r << "\n";
		return false;
	}

	ValueMap n2;
	n2.Add("title", Value("architecture"));
	n2.Add("content", Value("SweAgent is headless. The agent loop is a ReAct loop.\n"));
	r = save_tool.Execute(n2, ws);
	if(r.Find("Memory saved: 'architecture'") < 0 || r.Find("personal memory") < 0 ||
	   r.Find("created") < 0) {
		Cerr() << "FAILED: Save note 2 output mismatch: " << r << "\n";
		return false;
	}

	Vector<String> notes = SweMemoryStore::ListNotes(ws);
	if(notes.GetCount() != 2 || notes[0] != "architecture" || notes[1] != "build_commands") {
		Cerr() << "FAILED: ListNotes mismatch\n";
		return false;
	}

	ValueMap q;
	q.Add("query", Value("headless"));
	r = search_tool.Execute(q, ws);
	if(r.Find("architecture") < 0 || r.Find("SweAgent is headless.") < 0 ||
	   r.Find("[personal]") < 0 || r.Find("(score 1)") < 0) {
		Cerr() << "FAILED: Single-term search mismatch: " << r << "\n";
		return false;
	}

	ValueMap q2;
	q2.Add("query", Value("uppbuilder build"));
	r = search_tool.Execute(q2, ws);
	if(r.Find("build_commands") < 0 || r.Find("architecture") >= 0 ||
	   r.Find("(score 10)") < 0) {
		Cerr() << "FAILED: Ranked multi-term search mismatch: " << r << "\n";
		return false;
	}

	ValueMap q3;
	q3.Add("query", Value("uppbuilder build"));
	q3.Add("max_results", Value(1));
	r = search_tool.Execute(q3, ws);
	if(r.Find("build_commands") < 0 || r.Find("architecture") >= 0) {
		Cerr() << "FAILED: max_results truncation mismatch: " << r << "\n";
		return false;
	}

	ValueMap q4;
	q4.Add("query", Value("zzzqqq"));
	r = search_tool.Execute(q4, ws);
	if(r != "No memory notes match the query.") {
		Cerr() << "FAILED: No-match output mismatch: " << r << "\n";
		return false;
	}

	if(search_tool.Execute(ValueMap(), ws) != "Error: missing required parameter 'query'.") {
		Cerr() << "FAILED: Missing query error mismatch\n";
		return false;
	}
	ValueMap no_title;
	no_title.Add("content", Value("x"));
	if(save_tool.Execute(no_title, ws) != "Error: missing required parameter 'title'.") {
		Cerr() << "FAILED: Missing title error mismatch\n";
		return false;
	}

	if(SweMemoryStore::SanitizeTitle("a b/c") != "a_b_c" ||
	   SweMemoryStore::SanitizeTitle(".") != "untitled" ||
	   SweMemoryStore::SanitizeTitle("") != "untitled") {
		Cerr() << "FAILED: SanitizeTitle mismatch\n";
		return false;
	}

	// Guarded edit path: protect with a questionnaire, refuse a wrong answer
	// with a penalty, accept the correct one once the window has passed.
	String pdir = SweMemoryStore::PersonalDir();
	MemoryPolicy pol;
	MemoryQuestion mq;
	mq.question = "What loop drives SweAgent?";
	mq.answer = "ReAct";
	pol.questions.Add(mq);
	pol.protect = true;
	MemoryWriteResult pw = MemorySetPolicy(pdir, "architecture", pol, "test",
	                                       Vector<String>(), MemoryNowEpoch());
	if(!pw.ok) {
		Cerr() << "FAILED: policy apply: " << pw.error << "\n";
		return false;
	}

	ValueArray wrong_answers;
	wrong_answers.Add(Value("wrong"));
	ValueMap bad;
	bad.Add("title", Value("architecture"));
	bad.Add("content", Value("tampered text\n"));
	bad.Add("answers", Value(wrong_answers));
	r = save_tool.Execute(bad, ws);
	if(r.Find("Error: refused") < 0 || r.Find("relay these questions") < 0) {
		Cerr() << "FAILED: Wrong-answer refusal mismatch: " << r << "\n";
		return false;
	}
	MemoryRecord tampered;
	if(MemoryGet(pdir, "architecture", tampered) && tampered.text.Find("tampered") >= 0) {
		Cerr() << "FAILED: protected record was overwritten\n";
		return false;
	}

	// Even the correct answer stays refused while the penalty window is open.
	ValueArray right_answers;
	right_answers.Add(Value("ReAct"));
	ValueMap good;
	good.Add("title", Value("architecture"));
	good.Add("content", Value("SweAgent is headless. Loop: ReAct.\n"));
	good.Add("answers", Value(right_answers));
	r = save_tool.Execute(good, ws);
	if(r.Find("refused") < 0 || r.Find("Guard:") < 0) {
		Cerr() << "FAILED: Penalty-window refusal mismatch: " << r << "\n";
		return false;
	}

	// Raw IO time travel: clear the penalty instead of waiting five minutes.
	MemoryRecord rec;
	if(!MemoryGet(pdir, "architecture", rec)) {
		Cerr() << "FAILED: record unreadable after refusals\n";
		return false;
	}
	rec.policy.penalty_until = 0;
	if(!MemorySaveRecord(rec, AppendFileName(pdir, MemoryFileName("architecture")))) {
		Cerr() << "FAILED: penalty reset not persisted\n";
		return false;
	}
	r = save_tool.Execute(good, ws);
	if(r.Find("Memory saved: 'architecture'") < 0 || r.Find("updated") < 0) {
		Cerr() << "FAILED: Correct-answer update mismatch: " << r << "\n";
		return false;
	}

	// Erasure stays unguarded even while the record is protected.
	if(!MemoryDelete(pdir, "architecture")) {
		Cerr() << "FAILED: guarded delete mismatch\n";
		return false;
	}
	if(SweMemoryStore::ListNotes(ws).GetCount() != 1) {
		Cerr() << "FAILED: list after erase mismatch\n";
		return false;
	}

	// Tool-level topics: comma-splitting on write, omitted keeps the stored list,
	// replacement and clearing, and the search tool honoring the topic filter.
	auto probe_args = [](const char* content, const char* topics) {
		ValueMap m;
		m.Add("title", Value("topic probe"));
		m.Add("content", Value(content));
		m.Add("scope", Value("personal"));
		if(topics)
			m.Add("topics", Value(topics));
		return m;
	};
	String rs = save_tool.Execute(probe_args("zephyr quokka alignment probe\n", " ui ,  smoke "), ws);
	if(rs.Find("Memory saved: 'topic probe'") < 0 || rs.Find("created") < 0) {
		Cerr() << "FAILED: topics create mismatch: " << rs << "\n";
		return false;
	}
	MemoryRecord tprobe;
	if(!MemoryGet(pdir, "topic probe", tprobe)) {
		Cerr() << "FAILED: topic probe unreadable\n";
		return false;
	}
	if(tprobe.topics.GetCount() != 2 || tprobe.topics[0] != "ui" || tprobe.topics[1] != "smoke") {
		Cerr() << "FAILED: topics not split/trimmed on write\n";
		return false;
	}
	rs = save_tool.Execute(probe_args("zephyr quokka alignment probe v2\n", NULL), ws);
	if(rs.Find("updated") < 0) {
		Cerr() << "FAILED: topics-preserving edit mismatch: " << rs << "\n";
		return false;
	}
	if(!MemoryGet(pdir, "topic probe", tprobe) ||
	   tprobe.topics.GetCount() != 2 || tprobe.text.Find("v2") < 0) {
		Cerr() << "FAILED: text-only edit clobbered stored topics\n";
		return false;
	}
	ValueMap tq;
	tq.Add("query", Value("quokka"));
	tq.Add("topic", Value("smoke"));
	rs = AsString(search_tool.Execute(tq, ws));
	if(rs.Find("topic probe [personal]") < 0) {
		Cerr() << "FAILED: topic-filtered search miss: " << rs << "\n";
		return false;
	}
	tq.Clear();
	tq.Add("query", Value("quokka"));
	tq.Add("topic", Value("nope"));
	if(AsString(search_tool.Execute(tq, ws)).Find("No memory notes match") < 0) {
		Cerr() << "FAILED: wrong-topic search should be empty\n";
		return false;
	}
	rs = save_tool.Execute(probe_args("zephyr quokka alignment probe v3\n", "gamma"), ws);
	if(rs.Find("updated") < 0) {
		Cerr() << "FAILED: topic replacement mismatch: " << rs << "\n";
		return false;
	}
	if(!MemoryGet(pdir, "topic probe", tprobe) ||
	   tprobe.topics.GetCount() != 1 || tprobe.topics[0] != "gamma") {
		Cerr() << "FAILED: replace-semantics mismatch\n";
		return false;
	}
	// An explicit empty list clears the topics.
	rs = save_tool.Execute(probe_args("zephyr quokka alignment probe v4", ""), ws);
	if(rs.Find("updated") < 0) {
		Cerr() << "FAILED: topic clear mismatch: " << rs << "\n";
		return false;
	}
	if(!MemoryGet(pdir, "topic probe", tprobe) || !tprobe.topics.IsEmpty()) {
		Cerr() << "FAILED: empty topic list did not clear\n";
		return false;
	}
	if(!MemoryDelete(pdir, "topic probe")) {
		Cerr() << "FAILED: topic probe cleanup failed\n";
		return false;
	}

	// Guard-bypass affordance (observer dual-run mode): a write the interval guard
	// refuses lands once the bypass is on and refuses again once it is off.
	ValueMap bargs;
	bargs.Add("title", Value("bypass probe"));
	bargs.Add("content", Value("first\n"));
	bargs.Add("scope", Value("personal"));
	rs = save_tool.Execute(bargs, ws);
	if(rs.Find("created") < 0) {
		Cerr() << "FAILED: bypass setup create mismatch: " << rs << "\n";
		return false;
	}
	MemoryPolicy bpol;
	bpol.interval_secs = 3600;
	if(!MemorySetPolicy(pdir, "bypass probe", bpol, "test", Vector<String>(), MemoryNowEpoch()).ok) {
		Cerr() << "FAILED: bypass policy apply\n";
		return false;
	}
	ValueMap bedit;
	bedit.Add("title", Value("bypass probe"));
	bedit.Add("content", Value("second\n"));
	bedit.Add("scope", Value("personal"));
	rs = save_tool.Execute(bedit, ws);
	if(rs.Find("refused") < 0) {
		Cerr() << "FAILED: interval guard did not refuse before bypass\n";
		return false;
	}
	SweMemoryStore::SetGuardsBypass(true);
	rs = save_tool.Execute(bedit, ws);
	if(rs.Find("updated") < 0) {
		Cerr() << "FAILED: bypassed write was refused: " << rs << "\n";
		return false;
	}
	SweMemoryStore::SetGuardsBypass(false);
	MemoryRecord brec;
	if(!MemoryGet(pdir, "bypass probe", brec) || brec.text.Find("second") < 0) {
		Cerr() << "FAILED: bypassed write did not land\n";
		return false;
	}
	rs = save_tool.Execute(bedit, ws);   // content unchanged -> still within interval
	if(rs.Find("refused") < 0) {
		Cerr() << "FAILED: guard did not re-arm after bypass off\n";
		return false;
	}
	if(!MemoryDelete(pdir, "bypass probe")) {
		Cerr() << "FAILED: bypass probe cleanup failed\n";
		return false;
	}

	// Per-tool personal exclusion.
	MemorySaveTool offline_tool;
	offline_tool.include_personal = false;
	ValueMap sp;
	sp.Add("title", Value("no-personal"));
	sp.Add("content", Value("x"));
	sp.Add("scope", Value("personal"));
	r = offline_tool.Execute(sp, ws);
	if(r.Find("cannot save") < 0 || r.Find("excluded") < 0) {
		Cerr() << "FAILED: personal exclusion mismatch: " << r << "\n";
		return false;
	}

	// One-time import of legacy workspace notes.
	String ws2 = AppendFileName(GetTempPath(), "sweagent_import_ws");
	RealizeDirectory(AppendFileName(ws2, ".sweagent/memory"));
	SaveFile(AppendFileName(ws2, AppendFileName(".sweagent/memory", "legacy_note.md")),
	         "imported body\n");
	if(SweMemoryStore::ImportLegacyNotes(ws2) != 1) {
		Cerr() << "FAILED: legacy import count mismatch\n";
		return false;
	}
	bool found_legacy = false;
	for(const String& n : SweMemoryStore::ListNotes(ws2))
		if(n == "legacy_note") found_legacy = true;
	if(!found_legacy || SweMemoryStore::ImportLegacyNotes(ws2) != 0) {
		Cerr() << "FAILED: legacy import idempotence mismatch\n";
		return false;
	}
	// A successful import retires the legacy directory out of scope.
	if(DirectoryExists(AppendFileName(ws2, AppendFileName(".sweagent", "memory")))) {
		Cerr() << "FAILED: legacy directory not retired\n";
		return false;
	}
	if(!FileExists(AppendFileName(ws2, AppendFileName(".sweagent", "memory.imported/legacy_note.md")))) {
		Cerr() << "FAILED: retired note file missing\n";
		return false;
	}

	SweMemoryStore::SetRootOverride(String());
	DeleteFolderDeep(ws);
	DeleteFolderDeep(ws2);
	DeleteFolderDeep(root);
	Cout() << "Task 25 PASSED (Verified guarded save, topics, ranked search, questionnaire, penalty, erase and import)\n";
	return true;
}

static bool RunTest26()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 26: Session Fork & Transcript Export        ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_fork_test");
	RealizeDirectory(ws);
	String dir = SessionStore::GetSessionDir(ws);
	DeleteFolderDeep(dir);

	{
		ScriptedMockProvider prov;
		prov.script.Add(MakeToolCallResponse("f1", "shell", "{\"command\":\"echo F1 > f1.txt\"}"));
		prov.script.Add(MakeContentResponse("Fork run done."));

		Agent agent(10);
		agent.SetProvider(&prov);
		agent.config.workspace_dir = ws;
		agent.config.session_id = "fork-src";
		agent.AddTool(new ShellTool);
		if(!agent.ExecuteTask("Run the fork source.")) {
			Cerr() << "FAILED: Source run must succeed\n";
			return false;
		}

		if(agent.ForkSession("")) {
			Cerr() << "FAILED: Fork with empty id must fail\n";
			return false;
		}
		if(!agent.ForkSession("fork-copy")) {
			Cerr() << "FAILED: ForkSession failed: " << agent.session_error << "\n";
			return false;
		}
		if(!SessionStore::Exists(ws, "fork-copy") || !SessionStore::Exists(ws, "fork-src")) {
			Cerr() << "FAILED: Fork file missing\n";
			return false;
		}

		if(!agent.ExportSession(AppendFileName(ws, AppendFileName("exported", "transcript.md")))) {
			Cerr() << "FAILED: ExportSession failed: " << agent.session_error << "\n";
			return false;
		}
		String md = LoadFile(AppendFileName(ws, AppendFileName("exported", "transcript.md")));
		if(md.Find("# Agent session transcript") < 0 || md.Find("## USER") < 0 ||
		   md.Find("## ASSISTANT") < 0 || md.Find("Fork run done.") < 0 ||
		   md.Find("tool_call shell (f1)") < 0) {
			Cerr() << "FAILED: Exported transcript mismatch:\n" << md << "\n";
			return false;
		}

		Agent fresh(10);
		fresh.config.workspace_dir = ws;
		if(fresh.ForkSession("orphan")) {
			Cerr() << "FAILED: Fork without active session must fail\n";
			return false;
		}
	}

	AgentSession forked;
	if(!SessionStore::Load(ws, "fork-copy", forked) || forked.GetMessages().GetCount() < 2) {
		Cerr() << "FAILED: Forked session history mismatch\n";
		return false;
	}

	SessionStore::Delete(ws, "fork-src");
	SessionStore::Delete(ws, "fork-copy");
	DeleteFolderDeep(dir);
	DeleteFolderDeep(AppendFileName(ws, "exported"));
	FileDelete(AppendFileName(ws, "f1.txt"));
	Cout() << "Task 26 PASSED (Verified fork, export, and negative cases)\n";
	return true;
}

static bool RunTest27()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 27: Git Inspection & Worktree Tool          ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_git_test");
	DeleteFolderDeep(ws);
	RealizeDirectory(ws);

	String setup = "cd '" + ws + "' && git init -q && "
		"git -c user.email=t@t -c user.name=t add -A && "
		"echo hello > a.txt && git add a.txt && "
		"git -c user.email=t@t -c user.name=t commit -qm initial";
	if(system(~setup) != 0) {
		Cerr() << "FAILED: git setup failed\n";
		return false;
	}

	GitTool git_tool;

	ValueMap st;
	st.Add("operation", Value("status"));
	String r = git_tool.Execute(st, ws);
	if(r != "Git status: clean.") {
		Cerr() << "FAILED: clean status mismatch: " << r << "\n";
		return false;
	}

	SaveFile(AppendFileName(ws, "a.txt"), "hello\nworld\n");
	r = git_tool.Execute(st, ws);
	if(r.Find(" a.txt") < 0 || r.Find("M") < 0) {
		Cerr() << "FAILED: dirty status mismatch: " << r << "\n";
		return false;
	}

	ValueMap diff;
	diff.Add("operation", Value("diff"));
	r = git_tool.Execute(diff, ws);
	if(r.Find("+world") < 0) {
		Cerr() << "FAILED: diff mismatch: " << r << "\n";
		return false;
	}

	ValueMap log;
	log.Add("operation", Value("log"));
	r = git_tool.Execute(log, ws);
	if(r.Find("initial") < 0) {
		Cerr() << "FAILED: log mismatch: " << r << "\n";
		return false;
	}

	ValueMap br;
	br.Add("operation", Value("branch"));
	r = git_tool.Execute(br, ws);
	if(r.Find("*") < 0 || (r.Find("main") < 0 && r.Find("master") < 0)) {
		Cerr() << "FAILED: branch mismatch: " << r << "\n";
		return false;
	}

	ValueMap wta;
	wta.Add("operation", Value("worktree_add"));
	r = git_tool.Execute(wta, ws);
	if(r != "Error: missing required parameter 'path' for operation 'worktree_add'.") {
		Cerr() << "FAILED: missing path error mismatch: " << r << "\n";
		return false;
	}
	wta.Add("path", Value("../escape"));
	wta.Add("branch", Value("feat-x"));
	r = git_tool.Execute(wta, ws);
	if(r != "Error: invalid path for operation 'worktree_add'.") {
		Cerr() << "FAILED: invalid path error mismatch: " << r << "\n";
		return false;
	}
	ValueMap wta2;
	wta2.Add("operation", Value("worktree_add"));
	wta2.Add("path", Value("wt-x"));
	wta2.Add("branch", Value("feat-x"));
	r = git_tool.Execute(wta2, ws);
	if(r != "Worktree added at wt-x (branch feat-x).") {
		Cerr() << "FAILED: worktree add mismatch: " << r << "\n";
		return false;
	}

	ValueMap wtl;
	wtl.Add("operation", Value("worktree_list"));
	r = git_tool.Execute(wtl, ws);
	if(r.Find("wt-x") < 0) {
		Cerr() << "FAILED: worktree list mismatch: " << r << "\n";
		return false;
	}

	ValueMap wtr;
	wtr.Add("operation", Value("worktree_remove"));
	r = git_tool.Execute(wtr, ws);
	if(r != "Error: missing required parameter 'path' for operation 'worktree_remove'.") {
		Cerr() << "FAILED: missing remove path error mismatch: " << r << "\n";
		return false;
	}
	wtr.Add("path", Value("wt-x"));
	r = git_tool.Execute(wtr, ws);
	if(r != "Worktree removed: wt-x.") {
		Cerr() << "FAILED: worktree remove mismatch: " << r << "\n";
		return false;
	}

	ValueMap wtp;
	wtp.Add("operation", Value("worktree_prune"));
	r = git_tool.Execute(wtp, ws);
	if(r.Find("Worktree metadata pruned.") < 0 && r.Find("removed") < 0 && r.IsEmpty()) {
		Cerr() << "FAILED: worktree prune mismatch: " << r << "\n";
		return false;
	}

	ValueMap quote;
	quote.Add("operation", Value("worktree_add"));
	quote.Add("path", Value("ok"));
	quote.Add("branch", Value("bad'branch"));
	r = git_tool.Execute(quote, ws);
	if(r.Find("invalid character in parameter 'branch'") < 0) {
		Cerr() << "FAILED: quote sanitization mismatch: " << r << "\n";
		return false;
	}

	ValueMap unk;
	unk.Add("operation", Value("push"));
	r = git_tool.Execute(unk, ws);
	if(r != "Error: unknown operation 'push'.") {
		Cerr() << "FAILED: unknown operation mismatch: " << r << "\n";
		return false;
	}

	DeleteFolderDeep(ws);
	Cout() << "Task 27 PASSED (Verified status/diff/log/branch, worktree lifecycle and sanitization)\n";
	return true;
}

static bool RunTest29()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 29: Cost Accounting & Usage Export          ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_cost_test");
	RealizeDirectory(ws);
	String dir = SessionStore::GetSessionDir(ws);
	DeleteFolderDeep(dir);

	{
		ScriptedMockProvider prov;
		prov.script.Add(MakeContentResponse("one"));
		prov.script.Add(MakeContentResponse("two"));

		Agent agent(10);
		agent.SetProvider(&prov);
		agent.config.workspace_dir = ws;
		agent.config.session_id = "cost-test";
		agent.config.price_input_per_million = 3.0;
		agent.config.price_output_per_million = 15.0;
		if(!agent.ExecuteTask("cost run one")) {
			Cerr() << "FAILED: First cost run failed\n";
			return false;
		}
		if(agent.total_usage.prompt_tokens != 100 || agent.total_usage.completion_tokens != 10 ||
		   agent.total_usage.total_tokens != 110 || agent.generation_count != 1) {
			Cerr() << "FAILED: First run usage mismatch (p=" << agent.total_usage.prompt_tokens
			       << ", c=" << agent.total_usage.completion_tokens << ")\n";
			return false;
		}
	}

	{
		ScriptedMockProvider prov;
		prov.script.Add(MakeContentResponse("three"));

		Agent agent(10);
		agent.SetProvider(&prov);
		agent.config.workspace_dir = ws;
		agent.config.session_id = "cost-test";
		agent.config.price_input_per_million = 3.0;
		agent.config.price_output_per_million = 15.0;
		if(!agent.ExecuteTask("cost run two")) {
			Cerr() << "FAILED: Resumed cost run failed\n";
			return false;
		}
		if(agent.total_usage.prompt_tokens != 200 || agent.total_usage.completion_tokens != 20 ||
		   agent.total_usage.total_tokens != 220 || agent.generation_count != 2) {
			Cerr() << "FAILED: Accumulated usage mismatch (p=" << agent.total_usage.prompt_tokens
			       << ", c=" << agent.total_usage.completion_tokens << ", gens=" << agent.generation_count << ")\n";
			return false;
		}
		double expected = (100.0 + 100.0) * 3.0 / 1000000.0 + (10.0 + 10.0) * 15.0 / 1000000.0;
		if(fabs(agent.total_cost - expected) > 1e-9) {
			Cerr() << "FAILED: Cost mismatch: " << agent.total_cost << " expected " << expected << "\n";
			return false;
		}

		String report = agent.UsageReport();
		if(report.Find("| prompt tokens | 200 |") < 0 ||
		   report.Find("| total tokens | 220 |") < 0 ||
		   report.Find("$0.000900") < 0) {
			Cerr() << "FAILED: Usage report mismatch:\n" << report << "\n";
			return false;
		}

		agent.ExportUsage(AppendFileName(ws, AppendFileName("usage", "report.md")));
		String md = LoadFile(AppendFileName(ws, AppendFileName("usage", "report.md")));
		if(md.Find("220") < 0 || md.Find("$0.000900") < 0) {
			Cerr() << "FAILED: Exported usage mismatch\n";
			return false;
		}
	}

	AgentSession persisted;
	if(!SessionStore::Load(ws, "cost-test", persisted) ||
	   persisted.usage.prompt_tokens != 200 || fabs(persisted.cost - 0.0009) > 1e-9) {
		Cerr() << "FAILED: Persisted usage mismatch\n";
		return false;
	}

	SessionStore::Delete(ws, "cost-test");
	DeleteFolderDeep(dir);
	DeleteFolderDeep(AppendFileName(ws, "usage"));
	Cout() << "Task 29 PASSED (Verified usage accumulation, pricing, report, export, persistence)\n";
	return true;
}

static bool RunTest28()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 28: Cron Scheduler & Job Tools              ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_cron_test");
	RealizeDirectory(ws);
	String store = CronScheduler::GetStorePath(ws);
	FileDelete(store);
	FileDelete(AppendFileName(ws, "cron_marker.txt"));

	Vector<String> fired_tasks;
	CronScheduler::WhenTaskJob = [&](const CronJob& job) {
		fired_tasks.Add(job.id + ":" + job.prompt);
	};

	CronCreateTool create_tool;
	CronListTool list_tool;
	CronDeleteTool delete_tool;

	ValueMap c1;
	c1.Add("name", Value("cleanup"));
	c1.Add("kind", Value("shell"));
	c1.Add("command", Value("echo CRON_MARK > cron_marker.txt"));
	c1.Add("interval_mins", Value(1));
	c1.Add("id", Value("j1"));
	String r = create_tool.Execute(c1, ws);
	if(r != "Cron job created: j1 (shell, every 1 min).") {
		Cerr() << "FAILED: shell job creation mismatch: " << r << "\n";
		return false;
	}

	ValueMap c2;
	c2.Add("name", Value("task job"));
	c2.Add("kind", Value("task"));
	c2.Add("prompt", Value("do the thing"));
	c2.Add("interval_mins", Value(2));
	c2.Add("id", Value("j2"));
	r = create_tool.Execute(c2, ws);
	if(r != "Cron job created: j2 (task, every 2 min).") {
		Cerr() << "FAILED: task job creation mismatch: " << r << "\n";
		return false;
	}

	ValueMap bad;
	bad.Add("kind", Value("shell"));
	bad.Add("command", Value("x"));
	bad.Add("interval_mins", Value(5));
	r = create_tool.Execute(bad, ws);
	if(r.Find("Cron job has empty name") < 0) {
		Cerr() << "FAILED: invalid job error mismatch: " << r << "\n";
		return false;
	}

	ValueMap dup;
	dup.Add("name", Value("dup"));
	dup.Add("kind", Value("shell"));
	dup.Add("command", Value("true"));
	dup.Add("interval_mins", Value(1));
	dup.Add("id", Value("j1"));
	r = create_tool.Execute(dup, ws);
	if(r != "Error: Cron job id already exists: j1") {
		Cerr() << "FAILED: duplicate id error mismatch: " << r << "\n";
		return false;
	}

	r = list_tool.Execute(ValueMap(), ws);
	if(r.Find("j1") < 0 || r.Find("j2") < 0 || r.Find("enabled") < 0) {
		Cerr() << "FAILED: list mismatch: " << r << "\n";
		return false;
	}

	Vector<CronJob> executed = CronScheduler::RunDue(ws, 1000);
	if(executed.GetCount() != 2 || fired_tasks.GetCount() != 1 ||
	   fired_tasks[0] != "j2:do the thing") {
		Cerr() << "FAILED: first RunDue mismatch (executed=" << executed.GetCount()
		       << ", fired=" << fired_tasks.GetCount() << ")\n";
		return false;
	}
	String marker = LoadFile(AppendFileName(ws, "cron_marker.txt"));
	if(marker.Find("CRON_MARK") < 0) {
		Cerr() << "FAILED: shell job did not write marker\n";
		return false;
	}

	Vector<CronJob> jobs;
	CronScheduler::Load(ws, jobs);
	if(jobs.GetCount() != 2 || jobs[0].next_run != 1060 || jobs[1].next_run != 1120 ||
	   jobs[0].run_count != 1 || jobs[1].run_count != 1) {
		Cerr() << "FAILED: next_run persistence mismatch\n";
		return false;
	}

	if(!CronScheduler::RunDue(ws, 1050).IsEmpty()) {
		Cerr() << "FAILED: RunDue before due time must execute nothing\n";
		return false;
	}

	executed = CronScheduler::RunDue(ws, 1121);
	if(executed.GetCount() != 2 || executed[0].run_count != 2) {
		Cerr() << "FAILED: second RunDue mismatch\n";
		return false;
	}

	String err;
	if(!CronScheduler::Enable(ws, "j1", false, err) || !err.IsEmpty()) {
		Cerr() << "FAILED: Enable failed: " << err << "\n";
		return false;
	}
	fired_tasks.Clear();
	executed = CronScheduler::RunDue(ws, 2000);
	if(executed.GetCount() != 1 || executed[0].id != "j2" || fired_tasks.GetCount() != 1) {
		Cerr() << "FAILED: disabled job ran or task job did not fire\n";
		return false;
	}

	r = delete_tool.Execute(ValueMap(), ws);
	if(r != "Error: missing required parameter 'id'.") {
		Cerr() << "FAILED: missing id error mismatch: " << r << "\n";
		return false;
	}
	ValueMap del;
	del.Add("id", Value("j2"));
	r = delete_tool.Execute(del, ws);
	if(r != "Cron job deleted: j2.") {
		Cerr() << "FAILED: delete mismatch: " << r << "\n";
		return false;
	}
	ValueMap del2;
	del2.Add("id", Value("nope"));
	r = delete_tool.Execute(del2, ws);
	if(r != "Error: cron job not found: nope.") {
		Cerr() << "FAILED: delete missing error mismatch: " << r << "\n";
		return false;
	}

	CronScheduler::WhenTaskJob.Clear();
	FileDelete(store);
	FileDelete(AppendFileName(ws, "cron_marker.txt"));
	Cout() << "Task 28 PASSED (Verified create/list/delete, shell+task runs, scheduling)\n";
	return true;
}

static bool RunTest31()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 31: Skills Loader & Skill Tool              ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_skills_test");
	RealizeDirectory(ws);
	String skills_dir = SkillStore::GetSkillsDir(ws);
	DeleteFolderDeep(skills_dir);

	RealizeDirectory(AppendFileName(skills_dir, "code-review"));
	SaveFile(AppendFileName(AppendFileName(skills_dir, "code-review"), "SKILL.md"),
		"---\n"
		"name: code-review\n"
		"description: \"Reviews code for quality\"\n"
		"---\n"
		"Check naming, error handling and tests.\n");
	SaveFile(AppendFileName(skills_dir, "deploy.md"),
		"---\n"
		"name: deploy\n"
		"description: Deployment checklist\n"
		"---\n"
		"Run all offline tests before deploying.\n");

	Vector<SkillEntry> skills = SkillStore::List(ws);
	if(skills.GetCount() != 2 || skills[0].name != "code-review" ||
	   skills[1].name != "deploy" || skills[0].description != "Reviews code for quality") {
		Cerr() << "FAILED: Skill scan mismatch (count=" << skills.GetCount() << ")\n";
		return false;
	}

	SkillTool tool;
	ValueMap args;
	args.Add("name", Value("deploy"));
	String r = tool.Execute(args, ws);
	if(r.Find("Skill 'deploy' loaded.") < 0 || r.Find("Deployment checklist") < 0 ||
	   r.Find("Run all offline tests before deploying.") < 0) {
		Cerr() << "FAILED: skill load output mismatch: " << r << "\n";
		return false;
	}

	args = ValueMap();
	args.Add("name", Value("code-review"));
	r = tool.Execute(args, ws);
	if(r.Find("Reviews code for quality") < 0 || r.Find("Check naming, error handling and tests.") < 0) {
		Cerr() << "FAILED: dir skill load mismatch: " << r << "\n";
		return false;
	}

	r = tool.Execute(ValueMap(), ws);
	if(r != "Error: missing required parameter 'name'.") {
		Cerr() << "FAILED: missing name error mismatch: " << r << "\n";
		return false;
	}
	ValueMap missing;
	missing.Add("name", Value("nope"));
	r = tool.Execute(missing, ws);
	if(r != "Error: skill not found: nope.") {
		Cerr() << "FAILED: missing skill error mismatch: " << r << "\n";
		return false;
	}

	SaveFile(AppendFileName(skills_dir, "flat.md"), "Plain flat skill without frontmatter.\n");
	SkillEntry flat;
	if(!SkillStore::Get(ws, "flat", flat) || flat.content.Find("Plain flat skill") < 0) {
		Cerr() << "FAILED: flat skill fallback mismatch\n";
		return false;
	}

	DeleteFolderDeep(skills_dir);
	Cout() << "Task 31 PASSED (Verified scan, frontmatter parse, load and fallback)\n";
	return true;
}

static bool RunTest30()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 30: Config Profiles Store                   ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_profile_test");
	RealizeDirectory(ws);
	String store = ProfileStore::GetStorePath(ws);
	FileDelete(store);

	AgentProfile p1;
	p1.name = "fast";
	p1.model_name = "z-ai/glm-flash-latest";
	p1.thinking_effort = "off";
	p1.price_input_per_million = 0.14;
	p1.price_output_per_million = 0.28;
	String err;
	if(!ProfileStore::Upsert(ws, p1, err) || !err.IsEmpty()) {
		Cerr() << "FAILED: Upsert p1 failed: " << err << "\n";
		return false;
	}

	AgentProfile p2;
	p2.name = "deep";
	p2.model_name = "anthropic/claude-sonnet-latest";
	p2.thinking_effort = "high";
	p2.price_input_per_million = 4.0;
	p2.price_output_per_million = 20.0;
	if(!ProfileStore::Upsert(ws, p2, err) || !err.IsEmpty()) {
		Cerr() << "FAILED: Upsert p2 failed: " << err << "\n";
		return false;
	}

	AgentProfile p2b = p2;
	p2b.model_name = "anthropic/claude-fable-latest";
	if(!ProfileStore::Upsert(ws, p2b, err) || !err.IsEmpty()) {
		Cerr() << "FAILED: Upsert update failed: " << err << "\n";
		return false;
	}

	Vector<String> names = ProfileStore::List(ws);
	if(names.GetCount() != 2 || names[0] != "deep" || names[1] != "fast") {
		Cerr() << "FAILED: List mismatch\n";
		return false;
	}

	AgentProfile got;
	if(!ProfileStore::Get(ws, "deep", got) || got.model_name != "anthropic/claude-fable-latest" ||
	   got.thinking_effort != "high" || fabs(got.price_output_per_million - 20.0) > 1e-9) {
		Cerr() << "FAILED: Get after update mismatch\n";
		return false;
	}

	AgentProfile bad;
	bad.name = "x";
	bad.thinking_effort = "turbo";
	if(ProfileStore::Upsert(ws, bad, err) || err != "Profile has invalid thinking effort: turbo") {
		Cerr() << "FAILED: invalid effort mismatch: " << err << "\n";
		return false;
	}

	AgentConfig cfg;
	cfg.model_name = "original";
	cfg.thinking_effort = 1;
	cfg.price_input_per_million = 1.0;
	AgentProfile app;
	app.name = "apply";
	app.model_name = "new/model";
	app.thinking_effort = "high";
	app.price_output_per_million = 7.5;
	ProfileStore::ApplyTo(app, cfg);
	if(cfg.model_name != "new/model" || cfg.thinking_effort != 3 ||
	   fabs(cfg.price_output_per_million - 7.5) > 1e-9) {
		Cerr() << "FAILED: ApplyTo mismatch\n";
		return false;
	}

	AgentProfile empty_app;
	ProfileStore::ApplyTo(empty_app, cfg);
	if(cfg.model_name != "new/model") {
		Cerr() << "FAILED: ApplyTo of empty profile changed config\n";
		return false;
	}

	if(!ProfileStore::Delete(ws, "fast") || ProfileStore::List(ws).GetCount() != 1) {
		Cerr() << "FAILED: Delete mismatch\n";
		return false;
	}
	if(!ProfileStore::Delete(ws, "nonexistent")) {
		Cerr() << "FAILED: Delete missing should return true\n";
		return false;
	}
	if(ProfileStore::Get(ws, "fast", got)) {
		Cerr() << "FAILED: Get of deleted profile should fail\n";
		return false;
	}

	ProfileStore::Delete(ws, "deep");
	FileDelete(store);
	Cout() << "Task 30 PASSED (Verified upsert, update, list, get, apply and delete)\n";
	return true;
}

static bool RunTest34()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 34: Agent CLI Command Processing            ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_cli_test");
	RealizeDirectory(ws);
	DeleteFolderDeep(SessionStore::GetSessionDir(ws));
	DeleteFolderDeep(SkillStore::GetSkillsDir(ws));

	ScriptedMockProvider prov;
	prov.script.Add(MakeToolCallResponse("c1", "shell", "{\"command\":\"echo CLI_OK > cli_marker.txt\"}"));
	prov.script.Add(MakeContentResponse("CLI task done."));
	prov.script.Add(MakeContentResponse("Second task done."));

	Agent agent(10);
	agent.SetProvider(&prov);
	agent.config.workspace_dir = ws;
	agent.AddTool(new ShellTool);
	agent.AddTool(new FileReadTool);

	AgentCli cli;
	cli.SetAgent(&agent);

	if(cli.HandleLine("/help").Find("Commands:") < 0) {
		Cerr() << "FAILED: /help output mismatch\n";
		return false;
	}
	if(cli.HandleLine("/tools").Find("shell") < 0 || cli.HandleLine("/tools").Find("file_read") < 0) {
		Cerr() << "FAILED: /tools output mismatch\n";
		return false;
	}
	if(cli.HandleLine("/definitely-not-a-command") != "Unknown command: /definitely-not-a-command (try /help)") {
		Cerr() << "FAILED: unknown command mismatch\n";
		return false;
	}

	if(cli.HandleLine("/session new cli-test") != "Session set to cli-test (a new one starts on the next task).") {
		Cerr() << "FAILED: /session new mismatch\n";
		return false;
	}

	String task_out = cli.HandleLine("run the cli marker task");
	if(task_out.Find("-> shell(") < 0 || task_out.Find("<- shell:") < 0 ||
	   task_out.Find("CLI task done.") < 0) {
		Cerr() << "FAILED: task output mismatch: " << task_out << "\n";
		return false;
	}
	if(!FileExists(AppendFileName(ws, "cli_marker.txt"))) {
		Cerr() << "FAILED: shell tool did not create marker\n";
		return false;
	}
	if(cli.HandleLine("/stats").Find("| prompt tokens | 300 |") < 0) {
		Cerr() << "FAILED: /stats output mismatch\n";
		return false;
	}
	cli.HandleLine("second run");
	if(!SessionStore::Exists(ws, "cli-test")) {
		Cerr() << "FAILED: session not persisted via cli run\n";
		return false;
	}
	if(cli.HandleLine("/sessions").Find("cli-test") < 0) {
		Cerr() << "FAILED: /sessions output mismatch\n";
		return false;
	}
	if(cli.HandleLine("/fork cli-copy") != "Forked to cli-copy.") {
		Cerr() << "FAILED: /fork mismatch\n";
		return false;
	}
	String export_path = AppendFileName(ws, "cli_export.md");
	if(cli.HandleLine("/export " + export_path) != "Exported to " + export_path + ".") {
		Cerr() << "FAILED: /export mismatch\n";
		return false;
	}
	String md = LoadFile(export_path);
	if(md.Find("## USER") < 0 || md.Find("CLI task done.") < 0) {
		Cerr() << "FAILED: exported transcript mismatch\n";
		return false;
	}
	int full_count = agent.GetMessages().GetCount();
	String rewind_out = cli.HandleLine("/rewind 2");
	if(!rewind_out.StartsWith("Rewound to ") || agent.GetMessages().GetCount() >= full_count ||
	   agent.GetMessages().Top().role != MessageRole::USER) {
		Cerr() << "FAILED: /rewind mismatch: " << rewind_out << "\n";
		return false;
	}

	if(cli.HandleLine("/todos") != "No todos. All tasks completed or list cleared.") {
		Cerr() << "FAILED: /todos empty mismatch\n";
		return false;
	}
	// Isolated memory root so the /memory checks never touch the live store.
	String mem_root = AppendFileName(GetTempPath(), "sweagent_cli_mem_root");
	DeleteFolderDeep(mem_root);
	RealizeDirectory(mem_root);
	SweMemoryStore::SetRootOverride(mem_root);
	if(cli.HandleLine("/memory") != "No memory notes.") {
		Cerr() << "FAILED: /memory empty mismatch\n";
		return false;
	}
	MemorySaveTool saver;
	ValueMap note;
	note.Add("title", Value("cli-note"));
	note.Add("content", Value("the cli test note\n"));
	saver.Execute(note, ws);
	if(cli.HandleLine("/memory cli test").Find("cli-note") < 0) {
		Cerr() << "FAILED: /memory search mismatch\n";
		return false;
	}
	SweMemoryStore::SetRootOverride(String());
	DeleteFolderDeep(mem_root);

	if(cli.HandleLine("/skills") != "No skills.") {
		Cerr() << "FAILED: /skills empty mismatch\n";
		return false;
	}
	String skills_dir = SkillStore::GetSkillsDir(ws);
	RealizeDirectory(skills_dir);
	SaveFile(AppendFileName(skills_dir, "go.md"),
		"---\nname: go\ndescription: Go skill\n---\nJust go.\n");
	if(cli.HandleLine("/skills").Find("go - Go skill") < 0) {
		Cerr() << "FAILED: /skills list mismatch\n";
		return false;
	}
	if(cli.HandleLine("/skill go") != "Just go.") {
		Cerr() << "FAILED: /skill load mismatch\n";
		return false;
	}

	if(cli.HandleLine("/cron list") != "No cron jobs.") {
		Cerr() << "FAILED: /cron list empty mismatch\n";
		return false;
	}
	if(cli.HandleLine("/profiles") != "No profiles.") {
		Cerr() << "FAILED: /profiles empty mismatch\n";
		return false;
	}
	if(cli.HandleLine("/profile nope") != "ERROR: profile not found: nope") {
		Cerr() << "FAILED: /profile missing mismatch\n";
		return false;
	}

	if(cli.HandleLine("/new") != "New chat: a session starts with your next message.") {
		Cerr() << "FAILED: /new mismatch\n";
		return false;
	}
	if(!agent.config.session_id.IsEmpty()) {
		Cerr() << "FAILED: /new did not clear session\n";
		return false;
	}
	prov.script.Add(MakeContentResponse("Fresh session ok."));
	String auto_out = cli.HandleLine("task that starts a fresh session");
	String auto_sid = agent.config.session_id;
	if(auto_sid.IsEmpty() || auto_sid == "cli-test" || auto_sid == "cli-copy") {
		Cerr() << "FAILED: auto-session not generated\n";
		return false;
	}
	if(!SessionStore::Exists(ws, auto_sid)) {
		Cerr() << "FAILED: auto session not persisted\n";
		return false;
	}
	if(auto_out.Find("[new session: " + auto_sid + "]") < 0 ||
	   auto_out.Find("Fresh session ok.") < 0) {
		Cerr() << "FAILED: auto-session output mismatch: " << auto_out << "\n";
		return false;
	}

	if(!cli.HandleLine("/quit").StartsWith("Bye.")) {
		Cerr() << "FAILED: /quit mismatch\n";
		return false;
	}
	if(!cli.ShouldQuit()) {
		Cerr() << "FAILED: ShouldQuit not set\n";
		return false;
	}
	cli.ResetQuit();
	if(cli.ShouldQuit()) {
		Cerr() << "FAILED: ResetQuit failed\n";
		return false;
	}

	SessionStore::Delete(ws, "cli-test");
	SessionStore::Delete(ws, "cli-copy");
	SessionStore::Delete(ws, auto_sid);
	FileDelete(AppendFileName(ws, "cli_marker.txt"));
	FileDelete(export_path);
	DeleteFolderDeep(SessionStore::GetSessionDir(ws));
	DeleteFolderDeep(skills_dir);
	Cout() << "Task 34 PASSED (Verified commands, task output, sessions, memory, skills)\n";
	return true;
}

static bool RunTest32()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 32: Web Search Tool (Local Mock Server)     ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_search_test");
	RealizeDirectory(ws);
	FileDelete(AppendFileName(ws, AppendFileName(".sweagent", "websearch.json")));

	String script_path = AppendFileName(GetTempPath(), "sweagent_search_server.py");
	SaveFile(script_path,
		"import sys\n"
		"from http.server import BaseHTTPRequestHandler, HTTPServer\n"
		"class H(BaseHTTPRequestHandler):\n"
		"    def do_GET(self):\n"
		"        body = b'{\"results\":[{\"title\":\"First Result\",\"url\":\"https://example.com/1\",\"snippet\":\"first snippet\"},{\"title\":\"Second Result\",\"url\":\"https://example.com/2\",\"snippet\":\"second snippet\"}]}'\n"
		"        self.send_response(200)\n"
		"        self.send_header('Content-Type', 'application/json')\n"
		"        self.send_header('Content-Length', str(len(body)))\n"
		"        self.end_headers()\n"
		"        self.wfile.write(body)\n"
		"    def log_message(self, *a):\n"
		"        pass\n"
		"HTTPServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()\n");
	String kill_cmd = "pkill -f sweagent_search_server.py";
	system(~kill_cmd);
	if(system(~("python3 '" + script_path + "' 8933 >/dev/null 2>&1 &")) != 0) {
		Cerr() << "FAILED: mock server launch failed\n";
		return false;
	}
	Sleep(800);

	String err;
	WebSearchClient::SetEndpoint(ws, "http://127.0.0.1:8933/search", err);
	if(!err.IsEmpty()) {
		Cerr() << "FAILED: SetEndpoint error: " << err << "\n";
		return false;
	}

	String result = WebSearchClient::Search(WebSearchClient::GetEndpoint(ws), "test query", 5, err);
	if(!err.IsEmpty()) {
		Cerr() << "FAILED: Search error: " << err << "\n";
		return false;
	}
	if(result.Find("1. First Result") < 0 || result.Find("https://example.com/1") < 0 ||
	   result.Find("first snippet") < 0 || result.Find("2. Second Result") < 0) {
		Cerr() << "FAILED: JSON results mismatch: " << result << "\n";
		return false;
	}

	WebSearchTool tool;
	ValueMap sargs;
	sargs.Add("query", Value("anything"));
	sargs.Add("max_results", Value(1));
	String r = tool.Execute(sargs, ws);
	if(r.Find("First Result") < 0 || r.Find("Second Result") >= 0) {
		Cerr() << "FAILED: max_results truncation mismatch: " << r << "\n";
		return false;
	}

	ValueMap bad;
	bad.Add("operation", Value("teleport"));
	r = tool.Execute(bad, ws);
	if(r != "Error: unknown operation 'teleport'.") {
		Cerr() << "FAILED: unknown op mismatch: " << r << "\n";
		return false;
	}
	ValueMap noq;
	noq.Add("operation", Value("search"));
	r = tool.Execute(noq, ws);
	if(r != "Error: missing required parameter 'query'.") {
		Cerr() << "FAILED: missing query mismatch: " << r << "\n";
		return false;
	}

	WebSearchClient::SetEndpoint(ws, "", err);
	if(!err.IsEmpty()) {
		Cerr() << "FAILED: endpoint reset error: " << err << "\n";
		return false;
	}
	if(!WebSearchClient::GetEndpoint(ws).IsEmpty()) {
		Cerr() << "FAILED: endpoint reset left a value\n";
		return false;
	}
	WebSearchClient::SetEndpoint(ws, "ftp://bad", err);
	if(err != "Web search endpoint must be an http(s) URL") {
		Cerr() << "FAILED: invalid url validation mismatch: " << err << "\n";
		return false;
	}

	system(~kill_cmd);
	FileDelete(script_path);
	FileDelete(AppendFileName(ws, AppendFileName(".sweagent", "websearch.json")));
	Cout() << "Task 32 PASSED (Verified JSON search, truncation, endpoint persistence and validation)\n";
	return true;
}

static bool RunTest33()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 33: MCP Stdio Client & Tool Bridge          ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_mcp_test");
	RealizeDirectory(ws);

	String script_path = AppendFileName(GetTempPath(), "sweagent_mcp_server.py");
	SaveFile(script_path,
		"import sys, json\n"
		"def send(o):\n"
		"    sys.stdout.write(json.dumps(o) + chr(10))\n"
		"    sys.stdout.flush()\n"
		"for line in sys.stdin:\n"
		"    line = line.strip()\n"
		"    if not line:\n"
		"        continue\n"
		"    try:\n"
		"        req = json.loads(line)\n"
		"    except Exception:\n"
		"        continue\n"
		"    m = req.get('method')\n"
		"    rid = req.get('id')\n"
		"    if m == 'initialize':\n"
		"        send({'jsonrpc':'2.0','id':rid,'result':{'protocolVersion':'2024-11-05','serverInfo':{'name':'test'}}})\n"
		"    elif m == 'tools/list':\n"
		"        send({'jsonrpc':'2.0','id':rid,'result':{'tools':[{'name':'echo_tool','description':'Echoes input'},{'name':'greet','description':'Says hi'}]}})\n"
		"    elif m == 'tools/call':\n"
		"        name = (req.get('params') or {}).get('name')\n"
		"        args = (req.get('params') or {}).get('arguments') or {}\n"
		"        if name == 'echo_tool':\n"
		"            text = 'echo: ' + json.dumps(args)\n"
		"        elif name == 'greet':\n"
		"            text = 'hello ' + str(args.get('who', 'world'))\n"
		"        else:\n"
		"            send({'jsonrpc':'2.0','id':rid,'error':{'code':-32602,'message':'unknown tool'}})\n"
		"            continue\n"
		"        send({'jsonrpc':'2.0','id':rid,'result':{'content':[{'type':'text','text':text}],'isError':False}})\n"
		"    elif rid is not None:\n"
		"        send({'jsonrpc':'2.0','id':rid,'error':{'code':-32601,'message':'unknown method'}})\n");

	String cmd = "python3 " + script_path;
	McpProcessClient client;
	if(!client.Start(cmd)) {
		Cerr() << "FAILED: MCP client start failed: " << client.GetError() << "\n";
		return false;
	}
	if(!client.Initialize("SweAgentTest", 30000)) {
		Cerr() << "FAILED: MCP initialize failed: " << client.GetError() << "\n";
		return false;
	}
	Vector<String> tools = client.ListTools(30000);
	if(tools.GetCount() != 2 || tools[0] != "echo_tool" || tools[1] != "greet") {
		Cerr() << "FAILED: tools/list mismatch\n";
		return false;
	}
	ValueMap greet_args;
	greet_args.Add("who", Value("mcp"));
	Value call_result = client.CallTool("greet", Value(greet_args), 30000);
	if(call_result.IsVoid()) {
		Cerr() << "FAILED: tools/call failed: " << client.GetError() << "\n";
		return false;
	}
	ValueArray content = call_result["content"];
	if(content.GetCount() != 1 || AsString(ValueMap(content[0])["text"]) != "hello mcp") {
		Cerr() << "FAILED: tools/call content mismatch\n";
		return false;
	}
	client.Stop();

	McpTool tool(cmd);
	ValueMap list_args;
	list_args.Add("operation", Value("list"));
	String r = tool.Execute(list_args, ws);
	if(r.Find("MCP server tools: echo_tool, greet") < 0) {
		Cerr() << "FAILED: McpTool list mismatch: " << r << "\n";
		return false;
	}

	ValueMap call_args;
	call_args.Add("operation", Value("call"));
	call_args.Add("tool", Value("echo_tool"));
	ValueMap eargs;
	eargs.Add("k", Value("v"));
	call_args.Add("args", Value(eargs));
	r = tool.Execute(call_args, ws);
	if(r.Find("echo: {\"k\": \"v\"}") < 0) {
		Cerr() << "FAILED: McpTool call mismatch: " << r << "\n";
		return false;
	}

	ValueMap bad_call;
	bad_call.Add("operation", Value("call"));
	bad_call.Add("tool", Value("missing"));
	r = tool.Execute(bad_call, ws);
	if(r.Find("server error") < 0) {
		Cerr() << "FAILED: unknown tool error mismatch: " << r << "\n";
		return false;
	}

	ValueMap unk;
	unk.Add("operation", Value("nope"));
	r = tool.Execute(unk, ws);
	if(r != "Error: unknown operation 'nope'.") {
		Cerr() << "FAILED: unknown op mismatch: " << r << "\n";
		return false;
	}

	FileDelete(script_path);
	Cout() << "Task 33 PASSED (Verified initialize, tools/list, tools/call and error paths)\n";
	return true;
}

// Test 35: curl runs in the background while the test serves its request; the marker file
// <out>.done appears when curl has written <out>.
static void StartCurl(const String& out, const String& args)
{
	FileDelete(out);
	FileDelete(out + ".done");
	system(~("(curl -s -o '" + out + "' " + args + "; touch '" + out + ".done') >/dev/null 2>&1 &"));
}

static String CurlResult(const String& out)
{
	for(int i = 0; i < 200 && !FileExists(out + ".done"); i++)
		Sleep(50);
	return LoadFile(out);
}

static bool RunTest35()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 35: Web UI Server (HTTP API + Chat Page)    ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_web_test");
	RealizeDirectory(ws);
	DeleteFolderDeep(SessionStore::GetSessionDir(ws));

	ScriptedMockProvider prov;
	prov.script.Add(MakeContentResponse("Web task done."));

	Agent agent(10);
	agent.SetProvider(&prov);
	agent.config.workspace_dir = ws;
	agent.AddTool(new ShellTool);

	AgentWebServer server(agent, 8935);
	if(!server.Start()) {
		Cerr() << "FAILED: server start failed (port 8935 busy?)\n";
		return false;
	}

	// The curl outputs go to the test workspace (under the temp path), not a fixed /tmp folder.
	String page_path = AppendFileName(ws, "web_page.html");
	StartCurl(page_path, "http://127.0.0.1:8935/");
	bool handled = false;
	for(int i = 0; i < 60 && !handled; i++)
		handled = server.PollRequest(100);
	if(!handled) {
		Cerr() << "FAILED: GET / was never handled\n";
		return false;
	}
	String page = CurlResult(page_path);
	if(page.Find("<html") < 0 || page.Find("SweAgent Web UI") < 0) {
		Cerr() << "FAILED: chat page mismatch\n";
		return false;
	}

	String out_path = AppendFileName(ws, "web_task.json");
	StartCurl(out_path, "-X POST -H 'Content-Type: application/json' -d '{\"task\":\"hello web\"}' http://127.0.0.1:8935/api/task");
	handled = false;
	for(int i = 0; i < 60 && !handled; i++)
		handled = server.PollRequest(100);
	if(!handled) {
		Cerr() << "FAILED: POST /api/task was never handled\n";
		return false;
	}
	String out = CurlResult(out_path);
	if(out.Find("\"output\"") < 0 || out.Find("Web task done.") < 0) {
		Cerr() << "FAILED: task response mismatch: " << out << "\n";
		return false;
	}

	String sess_path = AppendFileName(ws, "web_sessions.json");
	StartCurl(sess_path, "http://127.0.0.1:8935/api/sessions");
	handled = false;
	for(int i = 0; i < 60 && !handled; i++)
		handled = server.PollRequest(100);
	if(!handled) {
		Cerr() << "FAILED: GET /api/sessions was never handled\n";
		return false;
	}
	String sess = CurlResult(sess_path);
	if(sess.Find("\"sessions\"") < 0 || sess.Find("cli") >= 0) {
		Cerr() << "FAILED: sessions response mismatch: " << sess << "\n";
		return false;
	}

	String nf_path = AppendFileName(ws, "web_404.json");
	StartCurl(nf_path, "http://127.0.0.1:8935/api/nope");
	handled = false;
	for(int i = 0; i < 60 && !handled; i++)
		handled = server.PollRequest(100);
	if(!handled || CurlResult(nf_path).Find("unknown endpoint") < 0) {
		Cerr() << "FAILED: 404 endpoint mismatch\n";
		return false;
	}

	server.Stop();
	DeleteFolderDeep(SessionStore::GetSessionDir(ws));
	Cout() << "Task 35 PASSED (Verified chat page, task endpoint, sessions and 404)\n";
	return true;
}

static bool RunTest36()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 36: Auth Store & Interactive /auth Wizard   ===\n";
	Cout() << "========================================================\n";

	String old_settings_env;
	bool had_old_settings = false;
	const char *prev = getenv("SWEAGENT_SETTINGS");
	if(prev) {
		old_settings_env = prev;
		had_old_settings = true;
	}
	String settings_path = AppendFileName(GetTempPath(), "sweagent_test_settings.yaml");
	FileDelete(settings_path);
	setenv("SWEAGENT_SETTINGS", ~settings_path, 1);

	String ws = AppendFileName(GetTempPath(), "sweagent_auth_test");
	RealizeDirectory(ws);

	String script_path = AppendFileName(GetTempPath(), "sweagent_models_server.py");
	SaveFile(script_path,
		"import sys\n"
		"from http.server import BaseHTTPRequestHandler, HTTPServer\n"
		"class H(BaseHTTPRequestHandler):\n"
		"    def do_GET(self):\n"
		"        body = b'{\"data\":[{\"id\":\"mock/model-alpha\",\"architecture\":{\"output_modalities\":[\"text\"]}},{\"id\":\"mock/model-beta\",\"architecture\":{\"output_modalities\":[\"text\"]}},{\"id\":\"other/gamma\"},{\"id\":\"fish-audio/s2\",\"architecture\":{\"output_modalities\":[\"audio\"]}},{\"id\":\"test/embed\",\"architecture\":{\"output_modalities\":[\"embeddings\"]}},{\"id\":\"test/image\",\"architecture\":{\"output_modalities\":[\"image\"]}}]}'\n"
		"        self.send_response(200)\n"
		"        self.send_header('Content-Type', 'application/json')\n"
		"        self.send_header('Content-Length', str(len(body)))\n"
		"        self.end_headers()\n"
		"        self.wfile.write(body)\n"
		"    def log_message(self, *a):\n"
		"        pass\n"
		"HTTPServer(('127.0.0.1', int(sys.argv[1])), H).serve_forever()\n");
	String kill_cmd = "pkill -f sweagent_models_server.py";
	system(~kill_cmd);
	if(system(~("python3 '" + script_path + "' 8937 >/dev/null 2>&1 &")) != 0) {
		Cerr() << "FAILED: mock models server launch failed\n";
		return false;
	}
	Sleep(800);

	String error;
	AgentConfig defaults;
	if(!AuthStore::LoadSettings(defaults, error) || !error.IsEmpty()) {
		Cerr() << "FAILED: fresh LoadSettings failed: " << error << "\n";
		return false;
	}
	if(AuthStore::MaskKey("sk-or-test-1234567890abcdef") != "sk-or...cdef") {
		Cerr() << "FAILED: MaskKey mismatch: " << AuthStore::MaskKey("sk-or-test-1234567890abcdef") << "\n";
		return false;
	}
	if(AuthStore::ParseModelsList("not json {{{", error) && error.IsEmpty()) {
		Cerr() << "FAILED: malformed catalog must error\n";
		return false;
	}

	ScriptedMockProvider prov;
	Agent agent(10);
	agent.SetProvider(&prov);
	agent.config.workspace_dir = ws;
	agent.config.provider_endpoint = "http://127.0.0.1:8937/chat/completions";

	AgentCli cli;
	cli.SetAgent(&agent);

	String status = cli.HandleLine("/auth status");
	if(status.Find("(not set)") < 0 || status.Find("settings:") < 0 || status.Find("8937") < 0) {
		Cerr() << "FAILED: /auth status mismatch: " << status << "\n";
		return false;
	}

	String wizard1 = cli.HandleLine("/auth");
	if(wizard1.Find("Step 1/2") < 0 || wizard1.Find("Enter your API key") < 0) {
		Cerr() << "FAILED: wizard step 1 prompt mismatch: " << wizard1 << "\n";
		return false;
	}
	if(cli.HandleLine("/cancel") != "Auth setup cancelled.") {
		Cerr() << "FAILED: wizard cancel mismatch\n";
		return false;
	}

	String wizard2 = cli.HandleLine("/auth");
	if(wizard2.Find("Step 1/2") < 0) {
		Cerr() << "FAILED: wizard restart mismatch\n";
		return false;
	}
	String wizard3 = cli.HandleLine("sk-or-test-1234567890abcdef");
	if(wizard3.Find("Step 2/2") < 0 || wizard3.Find("Catalog has 3 text-output models") < 0 ||
	   wizard3.Find("mock/model-alpha") < 0 || wizard3.Find("mock/model-beta") < 0 ||
	   wizard3.Find("other/gamma") < 0 || wizard3.Find("fish-audio") >= 0 ||
	   wizard3.Find("test/embed") >= 0 || wizard3.Find("test/image") >= 0) {
		Cerr() << "FAILED: wizard step 2 model list mismatch: " << wizard3 << "\n";
		return false;
	}
	String done = cli.HandleLine("2");
	if(done.Find("Auth setup complete") < 0 || done.Find("mock/model-beta") < 0 ||
	   done.Find("sk-or...cdef") < 0 || done.Find("Settings saved.") < 0) {
		Cerr() << "FAILED: wizard completion mismatch: " << done << "\n";
		return false;
	}

	AgentConfig reloaded;
	if(!AuthStore::LoadSettings(reloaded, error) || !error.IsEmpty()) {
		Cerr() << "FAILED: settings reload failed: " << error << "\n";
		return false;
	}
	if(reloaded.api_key != "sk-or-test-1234567890abcdef" || reloaded.model_name != "mock/model-beta" ||
	   reloaded.provider_endpoint != "http://127.0.0.1:8937/chat/completions") {
		Cerr() << "FAILED: persisted settings mismatch (key/model/endpoint)\n";
		return false;
	}

	String key_set = cli.HandleLine("/auth key sk-or-second-99887766554433221100");
	if(key_set.Find("sk-or...1100") < 0 || key_set.Find("(saved)") < 0) {
		Cerr() << "FAILED: /auth key mismatch: " << key_set << "\n";
		return false;
	}

	String models_out = cli.HandleLine("/models beta");
	if(models_out.Find("1. mock/model-beta") < 0 || models_out.Find("other/gamma") >= 0) {
		Cerr() << "FAILED: /models filter mismatch: " << models_out << "\n";
		return false;
	}

	String chain_out = cli.HandleLine("/models mock,alpha");
	if(chain_out.Find("1. mock/model-alpha") < 0 || chain_out.Find("model-beta") >= 0 ||
	   chain_out.Find("Matching models: 1 of 3") < 0) {
		Cerr() << "FAILED: /models chained filter mismatch: " << chain_out << "\n";
		return false;
	}
	String model_pick = cli.HandleLine("/model 1");
	if(model_pick.Find("Model set: mock/model-alpha (saved).") < 0) {
		Cerr() << "FAILED: /model number-from-filtered-view mismatch: " << model_pick << "\n";
		return false;
	}
	String model_out = cli.HandleLine("/model mock/model-alpha");
	if(model_out.Find("Model set: mock/model-alpha (saved).") < 0) {
		Cerr() << "FAILED: /model mismatch: " << model_out << "\n";
		return false;
	}
	AuthStore::LoadSettings(reloaded, error);
	if(reloaded.model_name != "mock/model-alpha" || reloaded.api_key != "sk-or-second-99887766554433221100") {
		Cerr() << "FAILED: setter persistence mismatch\n";
		return false;
	}

	String menu_close = cli.HandleLine("/models beta");
	if(menu_close.Find("1. mock/model-beta") < 0)
		Cout() << "menu open: " << menu_close << "\n";
	String menu_closed = cli.HandleLine("");
	if(menu_closed.Find("Model menu closed.") < 0) {
		Cerr() << "FAILED: /models empty-line close mismatch: " << menu_closed << "\n";
		return false;
	}

	String wf1 = cli.HandleLine("/auth");
	String wf1b = cli.HandleLine("");
	String wf2 = cli.HandleLine("mock,alpha");
	if(wf2.Find("Matching models: 1 of 3") < 0 || wf2.Find("mock/model-alpha") < 0) {
		Cerr() << "FAILED: wizard chained filter mismatch: " << wf2 << "\n";
		return false;
	}
	String wf3 = cli.HandleLine("1");
	if(wf3.Find("Auth setup complete") < 0 || wf3.Find("mock/model-alpha") < 0) {
		Cerr() << "FAILED: wizard filter selection mismatch: " << wf3 << "\n";
		return false;
	}
	String wf4 = cli.HandleLine("/auth");
	String wf5 = cli.HandleLine("");
	if(wf5.Find("Step 2/2") < 0) {
		Cerr() << "FAILED: wizard empty-keep key mismatch: " << wf5 << "\n";
		return false;
	}
	String wf6 = cli.HandleLine("");
	if(wf6.Find("Auth setup complete") < 0 || wf6.Find("mock/model-alpha") < 0) {
		Cerr() << "FAILED: wizard empty-keep model mismatch: " << wf6 << "\n";
		return false;
	}

	system(~kill_cmd);
	FileDelete(script_path);
	FileDelete(settings_path);
	if(had_old_settings)
		setenv("SWEAGENT_SETTINGS", ~old_settings_env, 1);
	else
		unsetenv("SWEAGENT_SETTINGS");
	DeleteFolderDeep(ws);
	Cout() << "Task 36 PASSED (Verified wizard flow, model catalog, setters and persistence)\n";
	return true;
}

static bool RunTest37()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 37: Fallback Provider Lifetime (No SetProv) ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_fallback_test");
	RealizeDirectory(ws);

	String script_path = AppendFileName(GetTempPath(), "sweagent_completions_server.py");
	SaveFile(script_path,
		"import sys, json\n"
		"from http.server import BaseHTTPRequestHandler, HTTPServer\n"
		"class H(BaseHTTPRequestHandler):\n"
		"    def do_POST(self):\n"
		"        length = int(self.headers.get('Content-Length', 0))\n"
		"        self.rfile.read(length)\n"
		"        body = json.dumps({'choices':[{'message':{'role':'assistant','content':'Mock ok.'}}],"
		"'usage':{'prompt_tokens':50,'completion_tokens':5,'total_tokens':55}}).encode()\n"
		"        self.send_response(200)\n"
		"        self.send_header('Content-Type', 'application/json')\n"
		"        self.send_header('Content-Length', str(len(body)))\n"
		"        self.end_headers()\n"
		"        self.wfile.write(body)\n"
		"    def log_message(self, *a):\n"
		"        pass\n"
		"server = HTTPServer(('127.0.0.1', int(sys.argv[1])), H)\n"
		"open(sys.argv[2], 'w').write('ready')\n"
		"server.serve_forever()\n");
	system("pkill -f sweagent_completions_server.py"); // a server left by an older build
	String pid_path = script_path + ".pid";
	String ready_path = script_path + ".ready"; // written once the server listens
	FileDelete(pid_path);
	FileDelete(ready_path);
	// The fake server is stopped on every return from this test, also when a check fails.
	struct ServerGuard {
		String pid_path, ready_path, script_path;
		~ServerGuard() {
			int pid = atoi(TrimBoth(LoadFile(pid_path)));
			if(pid > 0)
				system(~Format("kill %d 2>/dev/null", pid));
			FileDelete(pid_path);
			FileDelete(ready_path);
			FileDelete(script_path);
		}
	} server_guard{pid_path, ready_path, script_path};
	if(system(~("python3 '" + script_path + "' 8939 '" + ready_path + "' >/dev/null 2>&1 & echo $! > '" + pid_path + "'")) != 0) {
		Cerr() << "FAILED: mock completions server launch failed\n";
		return false;
	}
	for(int i = 0; i < 200 && !FileExists(ready_path); i++)
		Sleep(50);
	if(!FileExists(ready_path)) {
		Cerr() << "FAILED: mock completions server did not listen on port 8939\n";
		return false;
	}

	Agent agent(10);
	agent.config.workspace_dir = ws;
	agent.config.provider_endpoint = "http://127.0.0.1:8939/chat/completions";
	agent.config.api_key = "test-key";
	// A model of its own: without one the fallback provider takes ~/openrouter-models.txt,
	// which a fake HOME does not have ("no model").
	agent.config.model_name = "mock/fallback-model";
	agent.config.session_id = "fallback-test";
	agent.config.price_input_per_million = 2.0;
	agent.config.price_output_per_million = 4.0;

	String err1;
	agent.WhenError = [&](const String& e) { err1 = e; };
	if(!agent.ExecuteTask("task one")) {
		Cerr() << "FAILED: first fallback task failed: " << err1 << "\n";
		return false;
	}
	if(agent.total_usage.total_tokens != 55) {
		Cerr() << "FAILED: first task usage mismatch: " << agent.total_usage.total_tokens << "\n";
		return false;
	}

	String err2;
	if(!agent.ExecuteTask("task two")) {
		Cerr() << "FAILED: second fallback task crashed or failed (dangling provider?)\n";
		return false;
	}
	if(agent.total_usage.total_tokens != 110) {
		Cerr() << "FAILED: second task usage mismatch: " << agent.total_usage.total_tokens << "\n";
		return false;
	}
	if(fabs(agent.total_cost - (100.0 * 2.0 + 10.0 * 4.0) / 1000000.0) > 1e-9) {
		Cerr() << "FAILED: fallback cost mismatch: " << agent.total_cost << "\n";
		return false;
	}

	{
		AgentCli cli;
		cli.SetAgent(&agent);
		cli.HandleLine("/hide-thinking");
		String out = cli.HandleLine("third task with thinking hidden");
		if(out.Find("Mock ok.") < 0 || out.Find("  * ") >= 0) {
			Cerr() << "FAILED: hide-thinking output mismatch: " << out << "\n";
			return false;
		}
	}

	{
		ScriptedMockProvider dup_prov;
		ChatMessage dup;
		dup.role = MessageRole::ASSISTANT;
		dup.content = "Same text.";
		dup.reasoning = "Same text.";
		dup_prov.script.Add(dup);
		agent.SetProvider(&dup_prov);
		AgentCli cli;
		cli.SetAgent(&agent);
		String out = cli.HandleLine("dedup task");
		int first = out.Find("Same text.");
		int second = first >= 0 ? out.Find("Same text.", first + 1) : -1;
		if(first < 0 || second >= 0) {
			Cerr() << "FAILED: dedup mismatch (occurrences=" << (first < 0 ? 0 : (second < 0 ? 1 : 2)) << ")\n";
			return false;
		}
		if(cli.HandleLine("/theme light") != "Theme set: light." ||
		   cli.HandleLine("/theme none") != "Theme set: none." ||
		   cli.HandleLine("/theme dark") != "Theme set: dark." ||
		   cli.HandleLine("/theme bogus").Find("Unknown theme") < 0) {
			Cerr() << "FAILED: /theme command mismatch\n";
			return false;
		}
	}

	DeleteFolderDeep(ws);
	Cout() << "Task 37 PASSED (Verified fallback provider survives across tasks)\n";
	return true;
}

static bool RunTest38()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 38: User Interrupt (Cancel Mid-Task)        ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_cancel_test");
	RealizeDirectory(ws);
	DeleteFolderDeep(SessionStore::GetSessionDir(ws));

	ScriptedMockProvider prov;
	for(int i = 0; i < 6; i++)
		prov.script.Add(MakeToolCallResponse(Format("k%d", i), "shell",
			"{\"command\":\"echo K" + Format("%d", i) + " > k_marker.txt\"}"));

	Agent agent(20);
	agent.SetProvider(&prov);
	agent.config.workspace_dir = ws;
	agent.config.session_id = "cancel-test";
	agent.AddTool(new ShellTool);

	Vector<String> events;
	Vector<String> errors;
	bool cancelled = false;
	agent.WhenObservation = [&](const String& tool, const String& observation) {
		events.Add(observation);
		if(!cancelled) {
			cancelled = true;
			agent.Cancel();
		}
	};
	agent.WhenError = [&](const String& error) {
		errors.Add(error);
	};

	volatile bool done = false;
	CoWork worker;
	worker & [&] {
		agent.ExecuteTask("long running task");
		done = true;
	};
	while(!done)
		Sleep(10);
	worker.Finish();

	if(errors.IsEmpty() || errors[0].Find("cancel") < 0) {
		Cerr() << "FAILED: cancel error missing\n";
		return false;
	}
	if(prov.calls_made != 1) {
		Cerr() << "FAILED: provider should be called once before cancel, got " << prov.calls_made << "\n";
		return false;
	}

	AgentSession kept;
	if(!SessionStore::Load(ws, "cancel-test", kept) || kept.conversation.messages.IsEmpty()) {
		Cerr() << "FAILED: cancelled session not persisted\n";
		return false;
	}

	ScriptedMockProvider prov2;
	prov2.script.Add(MakeContentResponse("Resumed after cancel."));
	agent.SetProvider(&prov2);
	if(!agent.ExecuteTask("continue after cancel")) {
		Cerr() << "FAILED: resumed task after cancel failed\n";
		return false;
	}

	SessionStore::Delete(ws, "cancel-test");
	DeleteFolderDeep(SessionStore::GetSessionDir(ws));
	FileDelete(AppendFileName(ws, "k_marker.txt"));
	Cout() << "Task 38 PASSED (Verified mid-task cancel, persistence and resume)\n";
	return true;
}

static bool RunTest39()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 39: Legacy Session Resume Through Agent      ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_legacy_resume_test");
	String dir = SessionStore::GetSessionDir(ws);
	DeleteFolderDeep(dir);
	RealizeDirectory(dir);

	String id = "legacy-agent-resume";
	String legacy_json =
		"{\"id\":\"legacy-agent-resume\",\"task\":\"legacy task\",\"created\":1,\"updated\":2,\"history\":["
		"{\"role\":0,\"content\":\"legacy system\"},"
		"{\"role\":1,\"content\":\"legacy user request\"},"
		"{\"role\":2,\"content\":\"\",\"reasoning\":\"legacy reasoning\","
		"\"tool_calls\":[{\"id\":\"legacy-call\",\"name\":\"shell\",\"arguments\":\"{\\\"command\\\":\\\"echo legacy\\\"}\"}]},"
		"{\"role\":3,\"content\":\"legacy tool result\",\"tool_call_id\":\"legacy-call\"}]}";
	if(!SaveFile(AppendFileName(dir, id + ".json"), legacy_json)) {
		Cerr() << "FAILED: Could not write synthetic legacy session fixture\n";
		return false;
	}

	RecordingScriptedMockProvider provider;
	provider.script.Add(MakeContentResponse("Resumed from legacy session."));
	Agent agent(10);
	agent.SetProvider(&provider);
	agent.config.workspace_dir = ws;
	agent.config.session_id = id;
	agent.config.system_prompt = "legacy system";
	if(!agent.ExecuteTask("continue legacy session")) {
		Cerr() << "FAILED: Agent did not resume the legacy session\n";
		return false;
	}

	const Vector<ChatMessage>& prompt = provider.last_request;
	if(provider.calls_made != 1 || prompt.GetCount() != 5 ||
	   prompt[0].role != MessageRole::SYSTEM || prompt[0].content != "legacy system" ||
	   prompt[1].role != MessageRole::USER || prompt[1].content != "legacy user request" ||
	   prompt[2].role != MessageRole::ASSISTANT || prompt[2].reasoning != "legacy reasoning" ||
	   prompt[2].tool_calls.GetCount() != 1 || prompt[2].tool_calls[0].id != "legacy-call" ||
	   prompt[3].role != MessageRole::TOOL || prompt[3].tool_call_id != "legacy-call" ||
	   prompt[3].content != "legacy tool result" ||
	   prompt[4].role != MessageRole::USER || prompt[4].content != "continue legacy session") {
		Cerr() << "FAILED: Agent prompt did not preserve the converted legacy transcript\n";
		return false;
	}

	String saved_json = LoadFile(AppendFileName(dir, id + ".json"));
	AgentSession saved;
	if(saved_json.Find("\"conversation\"") < 0 || saved_json.Find("\"history\"") >= 0 ||
	   !SessionStore::Load(ws, id, saved) || saved.GetMessages().GetCount() != 6 ||
	   saved.GetMessages()[5].content != "Resumed from legacy session.") {
		Cerr() << "FAILED: Agent did not persist the resumed session in Conversation format\n";
		return false;
	}

	SessionStore::Delete(ws, id);
	DeleteFolderDeep(dir);
	Cout() << "Task 39 PASSED (Legacy history converted, resumed by Agent, and re-saved as Conversation; no live provider)\n";
	return true;
}

static bool RunTest20()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 20: Agent Loop Detection Integration Test   ===\n";
	Cout() << "========================================================\n";

	{
		ScriptedMockProvider prov;
		prov.script.Add(MakeToolCallResponse("c1", "shell", "{\"command\":\"echo LOOP_A\"}"));
		prov.script.Add(MakeToolCallResponse("c2", "shell", "{\"command\":\"echo LOOP_A\"}"));
		prov.script.Add(MakeToolCallResponse("c3", "shell", "{\"command\":\"echo LOOP_A\"}"));

		Agent agent(10);
		agent.SetProvider(&prov);
		agent.AddTool(new ShellTool);
		String error_text;
		agent.WhenError = [&](const String& err) { error_text = err; };

		bool ok = agent.ExecuteTask("test loop abort");
		if(ok) {
			Cerr() << "FAILED: Task must abort on loop detection\n";
			return false;
		}
		if(prov.calls_made != 3) {
			Cerr() << "FAILED: Provider call count mismatch: " << prov.calls_made << "\n";
			return false;
		}
		if(error_text.Find("Loop detected") < 0 || error_text.Find("in a row") < 0) {
			Cerr() << "FAILED: Loop error message mismatch: " << error_text << "\n";
			return false;
		}
		if(!agent.loop_detector.IsLoopDetected()) {
			Cerr() << "FAILED: Detector state must persist after abort\n";
			return false;
		}
	}

	{
		ScriptedMockProvider prov;
		prov.script.Add(MakeToolCallResponse("d1", "shell", "{\"command\":\"echo LOOP_OK\"}"));
		prov.script.Add(MakeToolCallResponse("d2", "list_dir", "{}"));
		prov.script.Add(MakeContentResponse("All done."));

		Agent agent(10);
		agent.SetProvider(&prov);
		agent.AddTool(new ShellTool);
		agent.AddTool(new ListDirTool);
		String finished_text;
		agent.WhenFinished = [&](const String& fin) { finished_text = fin; };

		bool ok = agent.ExecuteTask("test normal flow");
		if(!ok || prov.calls_made != 3 || finished_text != "All done.") {
			Cerr() << "FAILED: Normal flow mismatch (ok=" << ok << ", calls=" << prov.calls_made
			       << ", finished=" << finished_text << ")\n";
			return false;
		}
		if(agent.loop_detector.IsLoopDetected()) {
			Cerr() << "FAILED: Normal flow must not trigger detection\n";
			return false;
		}
	}

	{
		ScriptedMockProvider prov;
		prov.script.Add(MakeToolCallResponse("e1", "shell", "{\"command\":\"echo X\"}"));
		prov.script.Add(MakeToolCallResponse("e2", "shell", "{\"command\":\"echo X\"}"));
		prov.script.Add(MakeContentResponse("Should not be reached."));

		Agent agent(10);
		agent.SetProvider(&prov);
		agent.config.loop_detection_enabled = false;
		agent.AddTool(new ShellTool);

		bool ok = agent.ExecuteTask("test disabled detection");
		if(!ok || prov.calls_made != 3) {
			Cerr() << "FAILED: Disabled detection must run script to completion (ok=" << ok
			       << ", calls=" << prov.calls_made << ")\n";
			return false;
		}
	}

	Cout() << "Task 20 PASSED (Verified loop abort, normal completion and disable switch)\n";
	return true;
}

class BlockingTestTool : public Tool {
public:
	std::atomic<bool>* started = nullptr;
	std::atomic<bool>* released = nullptr;
	BlockingTestTool(std::atomic<bool>* started_, std::atomic<bool>* released_)
		: started(started_), released(released_) {}

	String GetName() const override { return "blocking_test"; }
	String GetDescription() const override { return "Wait for the test to release this tool."; }
	ValueMap GetParametersSchema() const override { return ValueMap(); }
	Value Execute(const ValueMap&, const String&) const override {
		started->store(true);
		for(int i = 0; i < 500 && !released->load(); i++)
			Sleep(5);
		return released->load() ? String("gate released") : String("gate timed out");
	}
};

class BlockingCancelableProvider : public LlmProvider {
public:
	std::atomic<bool> started{false};
	std::atomic<bool> release{false};
	std::atomic<bool>* cancel = nullptr;
	int calls_made = 0;

	bool ChatCompletion(const Vector<ChatMessage>&, const Vector<Tool*>&, const String&,
	                    ChatMessage& response) override {
		calls_made++;
		started.store(true);
		while(!release.load())
			Sleep(5);
		if(cancel && cancel->load())
			return false;
		response.role = MessageRole::ASSISTANT;
		response.content = "completed";
		return true;
	}
	bool ChatCompletion(const Vector<ChatMessage>&, const String&, String&) override { return false; }
	bool LoadApiKey() override { return true; }
	Vector<String> GetAllowedModels() override { return Vector<String>(); }
	void SetCancelToken(std::atomic<bool>* token) override { cancel = token; }
};

static bool RunTest42()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 42: Neutral Session Runtime and Steering   ===\n";
	Cout() << "========================================================\n";

	String root = AppendFileName(GetTempPath(), "sweagent_neutral_runtime_test");
	String workspace = AppendFileName(root, "workspace");
	String catalog = AppendFileName(root, "sessions.json");
	DeleteFolderDeep(root);
	RealizeDirectory(workspace);

	std::atomic<bool> tool_started(false), tool_released(false);
	RecordingScriptedMockProvider steering_provider;
	steering_provider.script.Add(MakeToolCallResponse("gate-call", "blocking_test", "{}"));
	steering_provider.script.Add(MakeContentResponse("Finished the queued peer message."));
	Agent steering_agent;
	steering_agent.SetProvider(&steering_provider);
	steering_agent.config.model_name = "test/mock";
	steering_agent.config.system_prompt = "Neutral test agent.";
	steering_agent.AddTool(new BlockingTestTool(&tool_started, &tool_released));
	std::atomic<bool> first_ok(false);
	Thread steering_thread;
	steering_thread.Run([&] { first_ok.store(steering_agent.ExecuteTask("initial user prompt")); });
	int64 deadline = msecs() + 3000;
	while(!tool_started.load() && msecs() < deadline)
		Sleep(5);
	if(!tool_started.load() || !steering_agent.QueueInput("peer message during tool")) {
		tool_released.store(true);
		steering_thread.Wait();
		Cerr() << "FAILED: could not queue peer input during an active tool call\n";
		DeleteFolderDeep(root);
		return false;
	}
	tool_released.store(true);
	steering_thread.Wait();
	Vector<ChatMessage>& request = steering_provider.last_request;
	if(!first_ok.load() || steering_provider.calls_made != 2 || request.IsEmpty() ||
	   request.Top().role != MessageRole::USER || request.Top().content != "peer message during tool") {
		Cerr() << "FAILED: queued input was not steered after the complete tool result batch\n";
		DeleteFolderDeep(root);
		return false;
	}
	int last_user = request.GetCount() - 1;
	if(last_user < 3 || request[last_user - 1].role != MessageRole::TOOL ||
	   request[last_user - 1].tool_call_id != "gate-call") {
		Cerr() << "FAILED: tool result did not precede the steered user message\n";
		DeleteFolderDeep(root);
		return false;
	}

	ScriptedMockProvider cancel_provider;
	cancel_provider.script.Add(MakeToolCallResponse("cancel-shell", "shell", "{\"command\":\"exec sleep 10\"}"));
	Agent cancel_agent;
	cancel_agent.SetProvider(&cancel_provider);
	cancel_agent.config.model_name = "test/mock";
	cancel_agent.config.tool_timeout_secs = 30;
	cancel_agent.AddTool(new ShellTool);
	std::atomic<bool> shell_started(false), task_ok(true);
	cancel_agent.WhenAction = [&](const String&, const ValueMap&) { shell_started.store(true); };
	Thread cancel_thread;
	cancel_thread.Run([&] { task_ok.store(cancel_agent.ExecuteTask("cancel shell task")); });
	deadline = msecs() + 3000;
	while(!shell_started.load() && msecs() < deadline)
		Sleep(5);
	if(!shell_started.load()) {
		cancel_agent.Cancel();
		cancel_thread.Wait();
		Cerr() << "FAILED: cancellable shell did not start\n";
		DeleteFolderDeep(root);
		return false;
	}
	Sleep(100);
	int64 cancel_started = msecs();
	cancel_agent.Cancel();
	cancel_thread.Wait();
	Vector<ChatMessage> cancelled_history = cancel_agent.GetMessages();
	int64 cancel_elapsed = msecs() - cancel_started;
	if(task_ok.load() || cancel_elapsed > 3000 || cancelled_history.IsEmpty() ||
	   cancelled_history.Top().role != MessageRole::TOOL ||
	   cancelled_history.Top().tool_call_id != "cancel-shell" ||
	   cancelled_history.Top().content.Find("cancelled") < 0) {
		Cerr() << "FAILED: shell cancellation was not fast or left an incomplete tool call ("
		       << cancel_elapsed << " ms)\n";
		DeleteFolderDeep(root);
		return false;
	}

	ScriptedMockProvider runtime_provider;
	runtime_provider.script.Add(MakeContentResponse("neutral runtime reply"));
	runtime_provider.script.Add(MakeContentResponse("continued after restart"));
	String runtime_id;
	{
		AgentSessionRuntime runtime(catalog);
		runtime.WhenProvider = [&](const AgentSessionInfo&) { return &runtime_provider; };
		AgentConfig config;
		config.workspace_dir = workspace;
		config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
		config.model_name = "test/mock";
		String error;
		if(!runtime.Create("Neutral A", config, runtime_id, error) ||
		   !runtime.Send(runtime_id, "first runtime prompt", error)) {
			Cerr() << "FAILED: create/send neutral runtime session: " << error << "\n";
			DeleteFolderDeep(root);
			return false;
		}
		deadline = msecs() + 5000;
		AgentSessionInfo info;
		while(msecs() < deadline) {
			runtime.GetInfo(runtime_id, info);
			if(info.status == "ready")
				break;
			Sleep(10);
		}
		if(info.status != "ready" || runtime_provider.calls_made != 1 ||
		   !info.pending_messages.IsEmpty()) {
			Cerr() << "FAILED: neutral runtime did not finish and acknowledge its first prompt\n";
			DeleteFolderDeep(root);
			return false;
		}
		runtime.Shutdown();
	}
	ScriptedMockProvider restarted_provider;
	restarted_provider.script.Add(MakeContentResponse("continued after restart"));
	{
		AgentSessionRuntime recovered(catalog, [&](const AgentSessionInfo&) { return &restarted_provider; });
		AgentSessionInfo info;
		Conversation transcript;
		if(!recovered.GetInfo(runtime_id, info) || info.status != "paused" ||
		   !recovered.GetConversation(runtime_id, transcript) || restarted_provider.calls_made != 0) {
			Cerr() << "FAILED: recovered session did not stay paused with its transcript intact\n";
			DeleteFolderDeep(root);
			return false;
		}
		String error;
		if(!recovered.Resume(runtime_id, false, error) || !recovered.Send(runtime_id, "second runtime prompt", error)) {
			Cerr() << "FAILED: resume/send after restart: " << error << "\n";
			DeleteFolderDeep(root);
			return false;
		}
		deadline = msecs() + 5000;
		while(msecs() < deadline) {
			recovered.GetInfo(runtime_id, info);
			if(info.status == "ready")
				break;
			Sleep(10);
		}
		if(info.status != "ready" || restarted_provider.calls_made != 1 ||
		   !recovered.GetConversation(runtime_id, transcript) || transcript.GetPath().GetCount() < 4) {
			Cerr() << "FAILED: resumed neutral session state=" << info.status
			       << ", provider calls=" << restarted_provider.calls_made
			       << ", transcript messages=" << transcript.GetPath().GetCount() << "\n";
			DeleteFolderDeep(root);
			return false;
		}
		recovered.Shutdown();
	}

	String stop_root = AppendFileName(GetTempPath(), "sweagent_runtime_stop_test");
	String stop_workspace = AppendFileName(stop_root, "workspace");
	String stop_catalog = AppendFileName(stop_root, "sessions.json");
	DeleteFolderDeep(stop_root);
	RealizeDirectory(stop_workspace);
	BlockingCancelableProvider blocking_provider;
	{
		AgentSessionRuntime stop_runtime(stop_catalog,
			[&](const AgentSessionInfo&) { return &blocking_provider; });
		AgentConfig config;
		config.workspace_dir = stop_workspace;
		config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
		config.model_name = "test/blocking";
		String id, error;
		if(!stop_runtime.Create("Stopping Agent", config, id, error) ||
		   !stop_runtime.Send(id, "cancel provider test", error)) {
			Cerr() << "FAILED: start runtime provider cancellation fixture: " << error << "\n";
			DeleteFolderDeep(stop_root);
			DeleteFolderDeep(root);
			return false;
		}
		int64 stop_deadline = msecs() + 3000;
		while(!blocking_provider.started.load() && msecs() < stop_deadline)
			Sleep(5);
		if(!blocking_provider.started.load()) {
			Cerr() << "FAILED: blocking provider did not start\n";
			DeleteFolderDeep(stop_root);
			DeleteFolderDeep(root);
			return false;
		}
		if(!stop_runtime.Pause(id, error)) {
			Cerr() << "FAILED: pause active provider: " << error << "\n";
			DeleteFolderDeep(stop_root);
			DeleteFolderDeep(root);
			return false;
		}
		AgentSessionInfo info;
		stop_runtime.GetInfo(id, info);
		if(info.status != "stopping" || stop_runtime.Resume(id, false, error)) {
			Cerr() << "FAILED: runtime resumed before cancellation completed\n";
			blocking_provider.release.store(true);
			stop_runtime.Shutdown();
			DeleteFolderDeep(stop_root);
			DeleteFolderDeep(root);
			return false;
		}
		blocking_provider.release.store(true);
		stop_deadline = msecs() + 3000;
		while(msecs() < stop_deadline) {
			stop_runtime.GetInfo(id, info);
			if(info.status == "paused")
				break;
			Sleep(5);
		}
		if(info.status != "paused" || blocking_provider.calls_made != 1) {
			Cerr() << "FAILED: active provider cancellation did not settle to paused state\n";
			stop_runtime.Shutdown();
			DeleteFolderDeep(stop_root);
			DeleteFolderDeep(root);
			return false;
		}
		if(!stop_runtime.Resume(id, false, error)) {
			Cerr() << "FAILED: resume after provider settled: " << error << "\n";
			DeleteFolderDeep(stop_root);
			DeleteFolderDeep(root);
			return false;
		}
		stop_runtime.Shutdown();
	}
	DeleteFolderDeep(stop_root);

	String rate_root = AppendFileName(GetTempPath(), "sweagent_peer_rate_test");
	String rate_workspace = AppendFileName(rate_root, "workspace");
	String rate_catalog = AppendFileName(rate_root, "sessions.json");
	DeleteFolderDeep(rate_root);
	RealizeDirectory(rate_workspace);
	ScriptedMockProvider unused_provider;
	String sender_id, recipient_id;
	{
		AgentSessionRuntime rate_runtime(rate_catalog, [&](const AgentSessionInfo&) { return &unused_provider; });
		AgentConfig config;
		config.workspace_dir = rate_workspace;
		config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
		config.model_name = "test/mock";
		String error;
		if(!rate_runtime.Create("Sender", config, sender_id, error) ||
		   !rate_runtime.Create("Recipient", config, recipient_id, error) ||
		   !rate_runtime.Pause(recipient_id, error)) {
			Cerr() << "FAILED: create local broker sessions: " << error << "\n";
			DeleteFolderDeep(rate_root);
			return false;
		}
		ValueMap request, response;
		request.Add("command", "list");
		if(!AgentSessionRuntime::RequestBroker(rate_runtime.GetBrokerPath(), request, response, error) ||
		   ValueArray(response["sessions"]).GetCount() != 2) {
			Cerr() << "FAILED: local broker list request: " << error << "\n";
			DeleteFolderDeep(rate_root);
			return false;
		}
		for(int i = 0; i < 6; i++) {
			request.Clear();
			response.Clear();
			request.Add("command", "send");
			request.Add("sender", sender_id);
			request.Add("recipient", recipient_id);
			request.Add("text", "peer message " + AsString(i + 1));
			request.Add("request_id", "rate-test-" + AsString(i + 1));
			if(!AgentSessionRuntime::RequestBroker(rate_runtime.GetBrokerPath(), request, response, error) ||
			   AsString(response["status"]) != "queued") {
				Cerr() << "FAILED: permitted peer IPC send: " << error << "\n";
				DeleteFolderDeep(rate_root);
				return false;
			}
			if(i == 0) {
				ValueMap duplicate_response;
				if(!AgentSessionRuntime::RequestBroker(rate_runtime.GetBrokerPath(), request, duplicate_response, error)) {
					Cerr() << "FAILED: duplicate IPC request retry was not acknowledged: " << error << "\n";
					DeleteFolderDeep(rate_root);
					return false;
				}
				AgentSessionInfo duplicate_info;
				rate_runtime.GetInfo(recipient_id, duplicate_info);
				if(duplicate_info.pending_messages.GetCount() != 1) {
					Cerr() << "FAILED: duplicate peer IPC request created a second queued message\n";
					DeleteFolderDeep(rate_root);
					return false;
				}
			}
		}
		request.Clear();
		response.Clear();
		request.Add("command", "send");
		request.Add("sender", sender_id);
		request.Add("recipient", recipient_id);
		request.Add("text", "rate limited peer message");
		if(!AgentSessionRuntime::RequestBroker(rate_runtime.GetBrokerPath(), request, response, error) ||
		   AsString(response["status"]) != "waiting_for_approval") {
			Cerr() << "FAILED: over-limit peer message was not saved for approval: " << error << "\n";
			DeleteFolderDeep(rate_root);
			return false;
		}
		AgentSessionInfo info;
		rate_runtime.GetInfo(recipient_id, info);
		if(info.pending_messages.GetCount() != 7 || !info.pending_messages.Top().rate_limited) {
			Cerr() << "FAILED: rate-limited message is missing from durable pending queue\n";
			DeleteFolderDeep(rate_root);
			return false;
		}
		String pending_id = info.pending_messages.Top().id;
		if(rate_runtime.ApprovePending(recipient_id, pending_id, false, error) ||
		   !rate_runtime.ApprovePending(recipient_id, pending_id, true, error)) {
			Cerr() << "FAILED: rate-limited message approval and one-shot override\n";
			DeleteFolderDeep(rate_root);
			return false;
		}
		rate_runtime.Shutdown();
	}
	{
		AgentSessionRuntime rate_recovered(rate_catalog, [&](const AgentSessionInfo&) { return &unused_provider; });
		bool waits = false;
		String error;
		if(!rate_recovered.SendFrom(sender_id, recipient_id, "after restart", waits, error,
		                           "retry-after-restart") || !waits) {
			Cerr() << "FAILED: peer-pair rate history was not persisted across restart: " << error << "\n";
			DeleteFolderDeep(rate_root);
			return false;
		}
		if(!rate_recovered.SendFrom(sender_id, recipient_id, "after restart", waits, error,
		                           "retry-after-restart")) {
			Cerr() << "FAILED: persisted request receipt did not acknowledge a retried send: " << error << "\n";
			DeleteFolderDeep(rate_root);
			return false;
		}
		AgentSessionInfo recovered_info;
		if(!rate_recovered.GetInfo(recipient_id, recovered_info) || !recovered_info.needs_review ||
		   recovered_info.pending_messages.GetCount() != 8 ||
		   rate_recovered.Resume(recipient_id, false, error)) {
			Cerr() << "FAILED: recovered pending messages did not require explicit review\n";
			DeleteFolderDeep(rate_root);
			return false;
		}
		for(int i = 0; i < 12; i++)
			if(!rate_recovered.Send(recipient_id, "recovered user message " + AsString(i), error)) {
				Cerr() << "FAILED: durable pending queue rejected a message before its 20-item cap\n";
				DeleteFolderDeep(rate_root);
				return false;
			}
		if(rate_recovered.Send(recipient_id, "overflow message", error) ||
		   error.Find("queue is full") < 0) {
			Cerr() << "FAILED: pending-message queue did not enforce its capacity\n";
			DeleteFolderDeep(rate_root);
			return false;
		}
		rate_recovered.Shutdown();
	}
	for(int window = 0; window < 4; window++) {
		AgentMessageRateLimiter limiter;
		AgentMessageRateLimits limits;
		limits.per_minute = window == 0 ? 2 : 100;
		limits.per_five_minutes = window == 1 ? 2 : 100;
		limits.per_hour = window == 2 ? 2 : 100;
		limits.per_six_hours = window == 3 ? 2 : 300;
		limiter.SetLimits(limits);
		int64 now = 100000;
		limiter.Record("agent-a", "agent-b", now);
		limiter.Record("agent-a", "agent-b", now);
		if(!limiter.IsLimited("agent-b", "agent-a", now)) {
			Cerr() << "FAILED: bidirectional peer rate limit window " << window << " was not enforced\n";
			DeleteFolderDeep(rate_root);
			return false;
		}
		int64 advance = window == 0 ? 61 : window == 1 ? 301 : window == 2 ? 3601 : 21601;
		if(limiter.IsLimited("agent-a", "agent-b", now + advance)) {
			Cerr() << "FAILED: peer rate window " << window << " did not expire at its boundary\n";
			DeleteFolderDeep(rate_root);
			return false;
		}
	}
	String legacy_root = AppendFileName(GetTempPath(), "sweagent_cli_import_test");
	String legacy_workspace = AppendFileName(legacy_root, "workspace");
	String legacy_catalog = AppendFileName(legacy_root, "sessions.json");
	DeleteFolderDeep(legacy_root);
	RealizeDirectory(legacy_workspace);
	ScriptedMockProvider legacy_provider;
	legacy_provider.script.Add(MakeContentResponse("previous CLI response"));
	Agent legacy_agent;
	legacy_agent.SetProvider(&legacy_provider);
	legacy_agent.config.workspace_dir = legacy_workspace;
	legacy_agent.config.session_id = "legacy-cli-session";
	legacy_agent.config.model_name = "test/mock";
	legacy_agent.config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
	if(!legacy_agent.ExecuteTask("existing SweAgentCli prompt") ||
	   !SessionStore::Exists(legacy_workspace, "legacy-cli-session")) {
		Cerr() << "FAILED: setup existing SweAgentCli conversation fixture\n";
		DeleteFolderDeep(legacy_root);
		DeleteFolderDeep(rate_root);
		DeleteFolderDeep(root);
		return false;
	}
	ScriptedMockProvider import_provider;
	String imported_id;
	{
		AgentSessionRuntime importer(legacy_catalog,
			[&](const AgentSessionInfo&) { return &import_provider; });
		AgentConfig config;
		config.workspace_dir = legacy_workspace;
		config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
		config.model_name = "test/mock";
		String error;
		if(!importer.Import("Imported CLI Agent", "legacy-cli-session", config, imported_id, error)) {
			Cerr() << "FAILED: import existing SweAgentCli session: " << error << "\n";
			DeleteFolderDeep(legacy_root);
			DeleteFolderDeep(rate_root);
			DeleteFolderDeep(root);
			return false;
		}
		Conversation imported;
		bool loaded = importer.GetConversation(imported_id, imported);
		Vector<int> imported_path = imported.GetPath();
		if(!loaded || imported_path.GetCount() != 2 ||
		   imported.Get(imported_path[0]).content != "existing SweAgentCli prompt" ||
		   imported.Get(imported_path[1]).content != "previous CLI response") {
			Cerr() << "FAILED: imported CLI transcript was not preserved\n";
			DeleteFolderDeep(legacy_root);
			DeleteFolderDeep(rate_root);
			DeleteFolderDeep(root);
			return false;
		}
		importer.Shutdown();
	}
	String cli_root = AppendFileName(GetTempPath(), "sweagent_peer_cli_test");
	String cli_workspace_a = AppendFileName(cli_root, "a");
	String cli_workspace_b = AppendFileName(cli_root, "b");
	String cli_catalog = AppendFileName(cli_root, "sessions.json");
	DeleteFolderDeep(cli_root);
	RealizeDirectory(cli_workspace_a);
	RealizeDirectory(cli_workspace_b);
	ScriptedMockProvider cli_provider_a, cli_provider_b;
	ValueMap cli_args;
	cli_args.Add("command", "SweAgentSend send pending Agent B message");
	ChatMessage cli_call;
	cli_call.role = MessageRole::ASSISTANT;
	ToolCall& cli_tool = cli_call.tool_calls.Add();
	cli_tool.id = "peer-cli-send";
	cli_tool.name = "shell";
	cli_tool.arguments = AsJSON(Value(cli_args));
	cli_provider_a.script.Add(cli_call);
	cli_provider_a.script.Add(MakeContentResponse("Peer message sent."));
	cli_provider_b.script.Add(MakeContentResponse("Peer message received."));
	String cli_id_a, cli_id_b;
	{
		AgentSessionRuntime cli_runtime(cli_catalog, [&](const AgentSessionInfo& info) -> LlmProvider* {
			return info.name == "Agent A" ? static_cast<LlmProvider*>(&cli_provider_a)
			                              : static_cast<LlmProvider*>(&cli_provider_b);
		});
		AgentConfig a_config;
		a_config.workspace_dir = cli_workspace_a;
		a_config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
		a_config.model_name = "test/mock";
		AgentConfig b_config = a_config;
		b_config.workspace_dir = cli_workspace_b;
		String error;
		if(!cli_runtime.Create("Agent A", a_config, cli_id_a, error) ||
		   !cli_runtime.Create("Agent B", b_config, cli_id_b, error)) {
			Cerr() << "FAILED: create local CLI integration sessions: " << error << "\n";
			DeleteFolderDeep(cli_root);
			DeleteFolderDeep(legacy_root);
			DeleteFolderDeep(rate_root);
			DeleteFolderDeep(root);
			return false;
		}
		cli_args.Clear();
		cli_args.Add("command", "SweAgentSend send " + cli_id_b + " message-from-agent-a");
		cli_tool.arguments = AsJSON(Value(cli_args));
		cli_provider_a.script.Clear();
		cli_provider_a.script.Add(cli_call);
		cli_provider_a.script.Add(MakeContentResponse("Peer message sent."));
		if(!cli_runtime.Send(cli_id_a, "Send one message to Agent B using the peer CLI.", error)) {
			Cerr() << "FAILED: queue local CLI integration prompt: " << error << "\n";
			DeleteFolderDeep(cli_root);
			DeleteFolderDeep(legacy_root);
			DeleteFolderDeep(rate_root);
			DeleteFolderDeep(root);
			return false;
		}
		deadline = msecs() + 5000;
		bool cli_delivered = false;
		Conversation cli_transcript;
		while(msecs() < deadline) {
			cli_runtime.GetConversation(cli_id_b, cli_transcript);
			for(int message_id : cli_transcript.GetPath()) {
				const ConversationMessage& message = cli_transcript.Get(message_id);
				cli_delivered |= message.role == "user" && message.content.Find("message-from-agent-a") >= 0;
			}
			AgentSessionInfo b_info;
			cli_runtime.GetInfo(cli_id_b, b_info);
			if(cli_delivered && b_info.status == "ready")
				break;
			Sleep(10);
		}
		deadline = msecs() + 5000;
		while(msecs() < deadline) {
			AgentSessionInfo a_info, b_info;
			cli_runtime.GetInfo(cli_id_a, a_info);
			cli_runtime.GetInfo(cli_id_b, b_info);
			if(cli_delivered && cli_provider_a.calls_made >= 2 &&
			   a_info.status == "ready" && b_info.status == "ready")
				break;
			Sleep(10);
		}
		Conversation cli_a_transcript;
		cli_runtime.GetConversation(cli_id_a, cli_a_transcript);
		bool cli_ack = false;
		for(int message_id : cli_a_transcript.GetPath()) {
			const ConversationMessage& message = cli_a_transcript.Get(message_id);
			cli_ack |= message.role == "tool" && message.content.Find("Message queued") >= 0;
		}
		if(!cli_delivered || !cli_ack || cli_provider_b.calls_made != 1) {
			Cerr() << "FAILED: runtime shell could not deliver through SweAgentSend (ack=" << cli_ack
			       << ", delivered=" << cli_delivered << ")\n";
			for(int message_id : cli_a_transcript.GetPath()) {
				const ConversationMessage& message = cli_a_transcript.Get(message_id);
				Cerr() << "  CLI test A " << message.role << ": " << message.content.Left(300) << "\n";
			}
			DeleteFolderDeep(cli_root);
			DeleteFolderDeep(legacy_root);
			DeleteFolderDeep(rate_root);
			DeleteFolderDeep(root);
			return false;
		}
		cli_runtime.Shutdown();
	}
	DeleteFolderDeep(cli_root);
	DeleteFolderDeep(legacy_root);
	DeleteFolderDeep(rate_root);

	DeleteFolderDeep(root);
	Cout() << "Task 42 PASSED (safe steering, cancellation, durable sessions, IPC and peer rate limits)\n";
	return true;
}

static bool RunTest44()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 44: Agent Session Runtime No-Tools Policy  ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(), "sweagent_runtime_no_tools_test");
	DeleteFolderDeep(root);
	RealizeDirectory(root);
	auto configure = [](AgentConfig& config, const String& workspace) {
		config.workspace_dir = workspace;
		config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
		config.model_name = "test/no-tools";
		config.max_steps = 4;
	};
	bool success = true;
	String error;

	String create_root = AppendFileName(root, "create");
	String create_workspace = AppendFileName(create_root, "workspace");
	RealizeDirectory(create_workspace);
	String create_marker = AppendFileName(create_workspace, "unapproved-create.txt");
	ToolPolicyMockProvider create_provider;
	AddUnsolicitedShellScript(create_provider, create_marker);
	String created_id;
	{
		String catalog = AppendFileName(create_root, "sessions.json");
		AgentSessionRuntime runtime(catalog,
			[&](const AgentSessionInfo&) { return &create_provider; },
			AgentSessionToolPolicy::NO_TOOLS);
		AgentConfig config;
		configure(config, create_workspace);
		if(runtime.GetToolPolicy() != AgentSessionToolPolicy::NO_TOOLS ||
		   !runtime.Create("No-tools new session", config, created_id, error) ||
		   !CheckNoToolsTurn(runtime, created_id, create_provider, create_marker, String(), "Create")) {
			Cerr() << "FAILED: no-tools Create lifecycle: " << error << "\n";
			DeleteFolderDeep(root);
			return false;
		}
		runtime.Shutdown();
	}

	String import_root = AppendFileName(root, "import");
	String import_workspace = AppendFileName(import_root, "workspace");
	RealizeDirectory(import_workspace);
	String import_id = "imported-cli-no-tools";
	AgentSession old_cli_session;
	old_cli_session.id = import_id;
	old_cli_session.task = "Existing CLI session";
	int old_user = old_cli_session.conversation.Add(-1, "user", "existing CLI prompt").id;
	old_cli_session.conversation.Add(old_user, "assistant", "existing CLI response");
	if(!SessionStore::Save(import_workspace, old_cli_session)) {
		Cerr() << "FAILED: could not seed CLI session import fixture\n";
		DeleteFolderDeep(root);
		return false;
	}
	String import_marker = AppendFileName(import_workspace, "unapproved-import.txt");
	ToolPolicyMockProvider import_provider;
	AddUnsolicitedShellScript(import_provider, import_marker);
	{
		String catalog = AppendFileName(import_root, "sessions.json");
		AgentSessionRuntime runtime(catalog,
			[&](const AgentSessionInfo&) { return &import_provider; },
			AgentSessionToolPolicy::NO_TOOLS);
		AgentConfig config;
		configure(config, import_workspace);
		String imported_id;
		if(runtime.GetToolPolicy() != AgentSessionToolPolicy::NO_TOOLS ||
		   !runtime.Import("Imported no-tools session", import_id, config, imported_id, error) ||
		   imported_id != import_id ||
		   !CheckNoToolsTurn(runtime, imported_id, import_provider, import_marker,
		                     "existing CLI response", "Import")) {
			Cerr() << "FAILED: no-tools Import lifecycle: " << error << "\n";
			DeleteFolderDeep(root);
			return false;
		}
		runtime.Shutdown();
	}

	String reload_root = AppendFileName(root, "reload");
	String reload_workspace = AppendFileName(reload_root, "workspace");
	RealizeDirectory(reload_workspace);
	String reload_catalog = AppendFileName(reload_root, "sessions.json");
	String reload_id;
	ToolPolicyMockProvider seed_provider;
	seed_provider.script.Add(MakeContentResponse("no-tools seed response"));
	{
		AgentSessionRuntime runtime(reload_catalog,
			[&](const AgentSessionInfo&) { return &seed_provider; },
			AgentSessionToolPolicy::NO_TOOLS);
		AgentConfig config;
		configure(config, reload_workspace);
		if(!runtime.Create("No-tools reload session", config, reload_id, error) ||
		   !runtime.Send(reload_id, "save no-tools seed", error)) {
			Cerr() << "FAILED: setup no-tools reload fixture: " << error << "\n";
			DeleteFolderDeep(root);
			return false;
		}
		if(!WaitForRuntimeReady(runtime, reload_id, seed_provider, 1) ||
		   seed_provider.ToolCounts().GetCount() != 1 || seed_provider.ToolCounts()[0] != 0) {
			Cerr() << "FAILED: no-tools seed session did not persist with an empty tool list\n";
			DeleteFolderDeep(root);
			return false;
		}
		runtime.Shutdown();
	}
	String reload_marker = AppendFileName(reload_workspace, "unapproved-reload.txt");
	ToolPolicyMockProvider reload_provider;
	AddUnsolicitedShellScript(reload_provider, reload_marker);
	{
		AgentSessionRuntime runtime(reload_catalog,
			[&](const AgentSessionInfo&) { return &reload_provider; },
			AgentSessionToolPolicy::NO_TOOLS);
		AgentSessionInfo info;
		if(runtime.GetToolPolicy() != AgentSessionToolPolicy::NO_TOOLS ||
		   !runtime.GetInfo(reload_id, info) || info.status != "paused" ||
		   !runtime.Resume(reload_id, false, error) ||
		   !CheckNoToolsTurn(runtime, reload_id, reload_provider, reload_marker,
		                     "no-tools seed response", "Reload")) {
			Cerr() << "FAILED: no-tools Load/recovery lifecycle: " << error << "\n";
			DeleteFolderDeep(root);
			return false;
		}
		runtime.Shutdown();
	}

	String default_root = AppendFileName(root, "default");
	String default_workspace = AppendFileName(default_root, "workspace");
	RealizeDirectory(default_workspace);
	ToolPolicyMockProvider default_provider;
	default_provider.script.Add(MakeContentResponse("Default tools remain enabled."));
	{
		String catalog = AppendFileName(default_root, "sessions.json");
		AgentSessionRuntime runtime(catalog,
			[&](const AgentSessionInfo&) { return &default_provider; });
		AgentConfig config;
		configure(config, default_workspace);
		String id;
		if(runtime.GetToolPolicy() != AgentSessionToolPolicy::STANDARD_TOOLS ||
		   !runtime.Create("Default tool session", config, id, error) ||
		   !runtime.Send(id, "verify compatibility", error) ||
		   !WaitForRuntimeReady(runtime, id, default_provider, 1)) {
			Cerr() << "FAILED: default tool-enabled runtime: " << error << "\n";
			DeleteFolderDeep(root);
			return false;
		}
		Vector<int> counts = default_provider.ToolCounts();
		Vector<String> names = default_provider.FirstToolNames();
		Vector<String> expected;
		expected.Add("shell");
		expected.Add("file_read");
		expected.Add("file_write");
		expected.Add("file_edit");
		expected.Add("list_dir");
		expected.Add("plans_tasks");      // native Plans tools joined the standard set
		expected.Add("plans_task_set");
		expected.Add("board_consult");    // Task 10 O2b: the context board joined
		expected.Add("board_claim");
		expected.Add("board_release");
		expected.Add("swarm_message");    // Task 10 O2e: the swarm mailbox sender joined
		expected.Add("memory_save");      // shared Plans memory scopes joined too
		expected.Add("memory_search");
		if(counts.GetCount() != 1 || counts[0] != expected.GetCount() || names.GetCount() != expected.GetCount())
			success = false;
		for(int i = 0; success && i < expected.GetCount(); i++)
			success &= names[i] == expected[i];
		if(!success) {
			Cerr() << "FAILED: existing tool-enabled default changed its advertised tools\n";
			DeleteFolderDeep(root);
			return false;
		}
		runtime.Shutdown();
	}
	DeleteFolderDeep(root);
	Cout() << "Task 44 PASSED (no-tools create/import/reload, unsolicited call rejection, default tools preserved)\n";
	return true;
}

static bool RunTest45()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 45: Opt-In Session Text Delta Contract      ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(), "sweagent_session_stream_test");
	DeleteFolderDeep(root);
	RealizeDirectory(root);
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
	};
	auto make_workspace = [&](const String& name) {
		String path = AppendFileName(root, name);
		RealizeDirectory(path);
		return path;
	};
	auto configure = [](AgentConfig& config, const String& workspace) {
		config.workspace_dir = workspace;
		config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
		config.model_name = "fake/stream";
		config.max_steps = 4;
	};
	OpenAiCompatibleProvider default_adapter;
	Vector<Tool*> empty_tools;
	check(!default_adapter.GetOptions("fake/stream", empty_tools).stream,
	      "OpenAiCompatibleProvider remains non-streaming by default");

	// Ordered deltas are transient; the persisted conversation contains only the final assistant message.
	{
		String workspace = make_workspace("ordered-workspace");
		String catalog = AppendFileName(root, "ordered-catalog.json");
		StreamingMockProvider provider;
		provider.label = "ordered";
		StreamEventLog log;
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &provider; },
		                           AgentSessionToolPolicy::NO_TOOLS,
		                           AgentSessionTextStreamPolicy::TEXT_DELTAS);
		runtime.WhenStream = [&](const AgentSessionStreamEvent& event) { log.Add(event); };
		AgentConfig config;
		configure(config, workspace);
		String id, error;
		bool created = runtime.Create("Ordered streaming", config, id, error);
		bool sent = created && runtime.Send(id, "stream ordered", error);
		bool ready = sent && WaitForStreamState(runtime, id, provider, "ready");
		check(ready, "ordered stream completes");
		auto events = log.Snapshot();
		check(events.size() == 3, "ordered stream has two deltas and one terminal event");
		if(events.size() == 3) {
			check(events[0].kind == AgentSessionStreamKind::TEXT_DELTA && events[0].sequence == 0 &&
			      events[0].text == "first-delta", "first ordered delta has sequence zero");
			check(events[1].kind == AgentSessionStreamKind::TEXT_DELTA && events[1].sequence == 1 &&
			      events[1].text == "second-delta", "second ordered delta follows the first");
			check(events[2].kind == AgentSessionStreamKind::COMPLETE && events[2].sequence == 2 &&
			      events[0].turn_id == events[2].turn_id && events[0].session_id == id,
			      "completion follows deltas in the same session turn");
		}
		Conversation conversation;
		AgentSession saved;
		check(runtime.GetConversation(id, conversation) &&
		      ConversationHasMessage(conversation, "assistant", "ordered final response"),
		      "completed conversation contains authoritative final response");
		check(runtime.GetConversation(id, conversation) &&
		      !ConversationHasMessage(conversation, "assistant", "first-delta") &&
		      !ConversationHasMessage(conversation, "assistant", "second-delta"),
		      "stream deltas are not duplicated into conversation messages");
		check(SessionStore::Load(workspace, id, saved) &&
		      ConversationHasMessage(saved.conversation, "assistant", "ordered final response"),
		      "final snapshot remains persisted in SessionStore");
		runtime.Shutdown();
	}

	// A turn spanning two provider requests marks the second one with RESPONSE_START (the
	// leading marker is swallowed): stream consumers keep the responses apart instead of
	// fusing them into run-on text -- the 2026-12-28 fleet transcript report.
	{
		String workspace = make_workspace("multi-step-workspace");
		String catalog = AppendFileName(root, "multistep-catalog.json");
		StreamingMockProvider provider;
		provider.label = "multi";
		provider.mode = StreamingMockProvider::TOOL_ROUND;
		StreamEventLog log;
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &provider; },
		                           AgentSessionToolPolicy::STANDARD_TOOLS,
		                           AgentSessionTextStreamPolicy::TEXT_DELTAS);
		runtime.WhenStream = [&](const AgentSessionStreamEvent& event) { log.Add(event); };
		AgentConfig config;
		configure(config, workspace);
		String id, error;
		bool created = runtime.Create("Multi-step", config, id, error);
		bool sent = created && runtime.Send(id, "read the missing file then answer", error);
		bool ready = sent && WaitForStreamState(runtime, id, provider, "ready");
		check(ready, "multi-step stream completes");
		auto events = log.Snapshot();
		check(events.size() == 4, "two deltas plus one boundary and one terminal for a two-request turn");
		if(events.size() == 4) {
			check(events[0].kind == AgentSessionStreamKind::TEXT_DELTA && events[0].sequence == 0 &&
			      events[0].text == "pre-tool-delta", "first response streams without a leading boundary");
			check(events[1].kind == AgentSessionStreamKind::RESPONSE_START && events[1].sequence == 1 &&
			      events[1].turn_id == events[0].turn_id && events[1].session_id == id,
			      "the second request begins with an in-turn boundary");
			check(events[2].kind == AgentSessionStreamKind::TEXT_DELTA && events[2].sequence == 2 &&
			      events[2].text == "post-tool-delta", "second response deltas follow the boundary");
			check(events[3].kind == AgentSessionStreamKind::COMPLETE && events[3].sequence == 3,
			      "completion closes the turn");
		}
		Conversation conversation;
		check(runtime.GetConversation(id, conversation) &&
		      ConversationHasMessage(conversation, "assistant", "multi after-tool response"),
		      "multi-step turn persists its final response");
		runtime.Shutdown();
	}

	// finish:"stop" with empty content and no tool calls -- qwen4-35b once spent a whole
	// completion on the reasoning channel and stopped without visible text, leaving an empty
	// assistant message marked ready (gamma's 2026-12-29 mode-eval finding). The agent nudges
	// up to twice; a third consecutive blank fails visibly instead of ending silently.
	{
		String workspace = make_workspace("empty-nudge-workspace");
		String catalog = AppendFileName(root, "empty-catalog.json");
		StreamingMockProvider provider;
		provider.label = "empty";
		provider.mode = StreamingMockProvider::EMPTY_ONCE;
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &provider; },
		                           AgentSessionToolPolicy::NO_TOOLS,
		                           AgentSessionTextStreamPolicy::TEXT_DELTAS);
		AgentConfig config;
		configure(config, workspace);
		String id, error;
		bool created = runtime.Create("Empty once", config, id, error);
		bool sent = created && runtime.Send(id, "answer something", error);
		bool ready = sent && WaitForStreamState(runtime, id, provider, "ready");
		check(ready, "a nudged turn recovers to a real answer");
		Conversation conversation;
		check(runtime.GetConversation(id, conversation) &&
		      ConversationHasMessage(conversation, "user", "Your previous reply contained no visible text. Answer the user now.") &&
		      ConversationHasMessage(conversation, "assistant", "empty recovered answer"),
		      "the nudge and the recovered answer persist in order");
		runtime.Shutdown();
	}
	{
		String workspace = make_workspace("empty-always-workspace");
		String catalog = AppendFileName(root, "empty-always-catalog.json");
		StreamingMockProvider provider;
		provider.label = "blank";
		provider.mode = StreamingMockProvider::EMPTY_ALWAYS;
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &provider; },
		                           AgentSessionToolPolicy::NO_TOOLS,
		                           AgentSessionTextStreamPolicy::TEXT_DELTAS);
		AgentConfig config;
		configure(config, workspace);
		String id, error;
		bool created = runtime.Create("Empty always", config, id, error);
		bool sent = created && runtime.Send(id, "answer something", error);
		bool errored = sent && WaitForStreamState(runtime, id, provider, "error");
		check(errored, "two nudges then a persistent blank ends the turn as an error, not a silent success");
		AgentSessionInfo info;
		check(runtime.GetInfo(id, info) && info.last_error.Find("empty") >= 0,
		      "the failure names itself in last_error");
		runtime.Shutdown();
	}

	// Two independent sessions interleave their chunks while retaining per-turn sequence numbers.
	{
		String workspace_a = make_workspace("interleave-a");
		String workspace_b = make_workspace("interleave-b");
		String catalog = AppendFileName(root, "interleave-catalog.json");
		auto gate = std::make_shared<StreamInterleaveGate>();
		StreamingMockProvider provider_a, provider_b;
		provider_a.label = "A";
		provider_a.mode = StreamingMockProvider::INTERLEAVED;
		provider_a.gate = gate;
		provider_b.label = "B";
		provider_b.mode = StreamingMockProvider::INTERLEAVED;
		provider_b.gate = gate;
		StreamEventLog log;
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo& info) -> LlmProvider* {
			return info.name == "Session A" ? static_cast<LlmProvider*>(&provider_a)
			                                 : static_cast<LlmProvider*>(&provider_b);
		}, AgentSessionToolPolicy::NO_TOOLS, AgentSessionTextStreamPolicy::TEXT_DELTAS);
		runtime.WhenStream = [&](const AgentSessionStreamEvent& event) { log.Add(event); };
		AgentConfig config_a, config_b;
		configure(config_a, workspace_a);
		configure(config_b, workspace_b);
		String id_a, id_b, error;
		bool created_a = runtime.Create("Session A", config_a, id_a, error);
		bool created_b = created_a && runtime.Create("Session B", config_b, id_b, error);
		bool sent_a = created_b && runtime.Send(id_a, "prompt A", error);
		bool sent_b = sent_a && runtime.Send(id_b, "prompt B", error);
		bool ready_a = sent_b && WaitForStreamState(runtime, id_a, provider_a, "ready");
		bool ready_b = ready_a && WaitForStreamState(runtime, id_b, provider_b, "ready");
		check(ready_b, "interleaved sessions both complete");
		auto events = log.Snapshot();
		check(events.size() == 6, "two sessions each emit two deltas and one terminal");
		if(events.size() == 6) {
			check(events[0].kind == AgentSessionStreamKind::TEXT_DELTA &&
			      events[1].kind == AgentSessionStreamKind::TEXT_DELTA &&
			      events[0].session_id != events[1].session_id &&
			      events[0].text.Find("delta-1") >= 0 && events[1].text.Find("delta-1") >= 0,
			      "first chunks from both sessions interleave");
			check(events[2].kind == AgentSessionStreamKind::TEXT_DELTA &&
			      events[3].kind == AgentSessionStreamKind::TEXT_DELTA &&
			      events[2].text.Find("delta-2") >= 0 && events[3].text.Find("delta-2") >= 0,
			      "second chunks are emitted only after both first chunks");
		}
		Vector<int64> sequences_a, sequences_b;
		String turn_a, turn_b;
		int terminal_a = 0, terminal_b = 0;
		for(const AgentSessionStreamEvent& event : events) {
			if(event.session_id == id_a) {
				sequences_a.Add(event.sequence);
				if(turn_a.IsEmpty()) turn_a = event.turn_id;
				check(event.turn_id == turn_a, "session A keeps one turn id");
				terminal_a += event.kind == AgentSessionStreamKind::COMPLETE;
			}
			else if(event.session_id == id_b) {
				sequences_b.Add(event.sequence);
				if(turn_b.IsEmpty()) turn_b = event.turn_id;
				check(event.turn_id == turn_b, "session B keeps one turn id");
				terminal_b += event.kind == AgentSessionStreamKind::COMPLETE;
			}
			else
				check(false, "stream event is associated with a known session");
		}
		check(sequences_a.GetCount() == 3 && sequences_a[0] == 0 && sequences_a[1] == 1 &&
		      sequences_a[2] == 2 && terminal_a == 1, "session A sequence is monotonic");
		check(sequences_b.GetCount() == 3 && sequences_b[0] == 0 && sequences_b[1] == 1 &&
		      sequences_b[2] == 2 && terminal_b == 1, "session B sequence is monotonic");
		check(turn_a != turn_b, "interleaved sessions receive distinct turn ids");
		Conversation conversation_a, conversation_b;
		check(runtime.GetConversation(id_a, conversation_a) &&
		      ConversationHasMessage(conversation_a, "assistant", "A final response"),
		      "session A final snapshot is complete");
		check(runtime.GetConversation(id_b, conversation_b) &&
		      ConversationHasMessage(conversation_b, "assistant", "B final response"),
		      "session B final snapshot is complete");
		runtime.Shutdown();
	}

	// Partial output remains an event only when a provider fails; it is not persisted as a final answer.
	{
		String workspace = make_workspace("partial-error");
		String catalog = AppendFileName(root, "partial-error-catalog.json");
		StreamingMockProvider provider;
		provider.label = "error";
		provider.mode = StreamingMockProvider::PARTIAL_ERROR;
		StreamEventLog log;
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &provider; },
		                           AgentSessionToolPolicy::NO_TOOLS,
		                           AgentSessionTextStreamPolicy::TEXT_DELTAS);
		runtime.WhenStream = [&](const AgentSessionStreamEvent& event) { log.Add(event); };
		AgentConfig config;
		configure(config, workspace);
		String id, error;
		bool created = runtime.Create("Partial stream error", config, id, error);
		bool sent = created && runtime.Send(id, "fail after partial", error);
		bool errored = sent && WaitForStreamState(runtime, id, provider, "error");
		check(errored, "partial provider failure reaches terminal error state");
		auto events = log.Snapshot();
		check(events.size() == 2 && events[0].kind == AgentSessionStreamKind::TEXT_DELTA &&
		      events[0].sequence == 0 && events[0].text == "partial-before-error" &&
		      events[1].kind == AgentSessionStreamKind::STREAM_ERROR && events[1].sequence == 1 &&
		      !events[1].error.IsEmpty(), "partial delta is followed by one sequenced error");
		Conversation conversation;
		check(runtime.GetConversation(id, conversation) && conversation.GetPath().GetCount() == 1 &&
		      !ConversationHasMessage(conversation, "assistant", "partial-before-error"),
		      "partial error text is not duplicated into persisted conversation");
		runtime.Shutdown();
	}

	// Pause cancels a provider blocked after emitting a partial delta.
	{
		String workspace = make_workspace("pause-cancel");
		String catalog = AppendFileName(root, "pause-cancel-catalog.json");
		StreamingMockProvider provider;
		provider.label = "pause";
		provider.mode = StreamingMockProvider::BLOCK_FOR_CANCEL;
		StreamEventLog log;
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &provider; },
		                           AgentSessionToolPolicy::NO_TOOLS,
		                           AgentSessionTextStreamPolicy::TEXT_DELTAS);
		runtime.WhenStream = [&](const AgentSessionStreamEvent& event) { log.Add(event); };
		AgentConfig config;
		configure(config, workspace);
		String id, error;
		bool created = runtime.Create("Pause streaming", config, id, error);
		bool sent = created && runtime.Send(id, "pause while streaming", error);
		int64 deadline = msecs() + 5000;
		while(sent && !provider.started.load() && msecs() < deadline)
			Sleep(5);
		bool paused = provider.started.load() && runtime.Pause(id, error);
		bool stopped = paused && WaitForStreamState(runtime, id, provider, "paused");
		check(stopped, "Pause cancels the blocked streaming turn");
		auto events = log.Snapshot();
		check(events.size() == 2 && events[0].kind == AgentSessionStreamKind::TEXT_DELTA &&
		      events[0].sequence == 0 && events[1].kind == AgentSessionStreamKind::CANCELLED &&
		      events[1].sequence == 1 && events[0].turn_id == events[1].turn_id,
		      "cancel terminal follows the partial delta in the same turn");
		runtime.Shutdown();
	}

	// Shutdown joins the worker and guarantees there are no later stream callbacks.
	{
		String workspace = make_workspace("shutdown-cancel");
		String catalog = AppendFileName(root, "shutdown-cancel-catalog.json");
		StreamingMockProvider provider;
		provider.label = "shutdown";
		provider.mode = StreamingMockProvider::BLOCK_FOR_CANCEL;
		StreamEventLog log;
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &provider; },
		                           AgentSessionToolPolicy::NO_TOOLS,
		                           AgentSessionTextStreamPolicy::TEXT_DELTAS);
		runtime.WhenStream = [&](const AgentSessionStreamEvent& event) { log.Add(event); };
		AgentConfig config;
		configure(config, workspace);
		String id, error;
		bool created = runtime.Create("Shutdown streaming", config, id, error);
		bool sent = created && runtime.Send(id, "shutdown while streaming", error);
		int64 deadline = msecs() + 5000;
		while(sent && !provider.started.load() && msecs() < deadline)
			Sleep(5);
		bool started = provider.started.load();
		runtime.Shutdown();
		auto events = log.Snapshot();
		int count_after_shutdown = (int)events.size();
		Sleep(50);
		check(started && events.size() == 2 &&
		      events[0].kind == AgentSessionStreamKind::TEXT_DELTA &&
		      events[1].kind == AgentSessionStreamKind::CANCELLED,
		      "Shutdown cancels and joins the active stream with a terminal event");
		check((int)log.Snapshot().size() == count_after_shutdown,
		      "no stream callback arrives after Shutdown returns");
	}

	// NO_TOOLS still blocks unsolicited tool calls when text deltas are opted in.
	{
		String workspace = make_workspace("stream-no-tools");
		String catalog = AppendFileName(root, "stream-no-tools-catalog.json");
		String marker = AppendFileName(workspace, "unapproved-stream-shell.txt");
		ToolPolicyMockProvider provider;
		AddUnsolicitedShellScript(provider, marker);
		StreamEventLog log;
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &provider; },
		                           AgentSessionToolPolicy::NO_TOOLS,
		                           AgentSessionTextStreamPolicy::TEXT_DELTAS);
		runtime.WhenStream = [&](const AgentSessionStreamEvent& event) { log.Add(event); };
		AgentConfig config;
		configure(config, workspace);
		String id, error;
		bool created = runtime.Create("No tools while streaming", config, id, error);
		bool no_tools = created && CheckNoToolsTurn(runtime, id, provider, marker, String(), "Streaming no-tools");
		auto events = log.Snapshot();
		// Two scripted requests: the rejected tool call (empty content -- no delta), then the
		// final content response. The turn's first request carries no boundary marker; the
		// retry request does, right before its delta.
		check(no_tools && events.size() == 3 &&
		      events[0].kind == AgentSessionStreamKind::RESPONSE_START && events[0].sequence == 0 &&
		      events[1].kind == AgentSessionStreamKind::TEXT_DELTA && events[1].sequence == 1 &&
		      events[1].text.Find("No tool was executed.") >= 0 &&
		      events[2].kind == AgentSessionStreamKind::COMPLETE && events[2].sequence == 2,
		      "streaming policy does not bypass NO_TOOLS, and the retry request is marked");
		runtime.Shutdown();
	}

	// Default runtime/provider behavior remains non-streaming and tool-enabled.
	{
		String workspace = make_workspace("default-compatibility");
		String catalog = AppendFileName(root, "default-compatibility-catalog.json");
		ToolPolicyMockProvider provider;
		provider.script.Add(MakeContentResponse("Legacy non-streaming response."));
		StreamEventLog log;
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &provider; });
		runtime.WhenStream = [&](const AgentSessionStreamEvent& event) { log.Add(event); };
		AgentConfig config;
		configure(config, workspace);
		String id, error;
		bool created = runtime.Create("Default compatibility", config, id, error);
		bool sent = created && runtime.Send(id, "legacy mode", error);
		bool ready = sent && WaitForRuntimeReady(runtime, id, provider, 1);
		Vector<int> tool_counts = provider.ToolCounts();
		Vector<String> tool_names = provider.FirstToolNames();
		Vector<String> expected_names;
		expected_names.Add("shell");
		expected_names.Add("file_read");
		expected_names.Add("file_write");
		expected_names.Add("file_edit");
		expected_names.Add("list_dir");
		expected_names.Add("plans_tasks");
		expected_names.Add("plans_task_set");
		expected_names.Add("board_consult"); // Task 10 O2b/O2e additions to the standard set
		expected_names.Add("board_claim");
		expected_names.Add("board_release");
		expected_names.Add("swarm_message");
		expected_names.Add("memory_save");
		expected_names.Add("memory_search");
		check(ready && provider.StreamCalls() == 0 && log.Snapshot().empty(),
		      "default runtime continues using non-streaming provider calls");
		check(tool_counts.GetCount() == 1 && tool_counts[0] == expected_names.GetCount() &&
		      tool_names.GetCount() == expected_names.GetCount(),
		      "default runtime still advertises the full standard tool set");
		for(int i = 0; i < min(tool_names.GetCount(), expected_names.GetCount()); i++)
			check(tool_names[i] == expected_names[i], "default tool name/order remains compatible");
		OpenAiCompatibleProvider adapter;
		check(!adapter.GetOptions("fake/stream", empty_tools).stream,
		      "OpenAiCompatibleProvider stream option remains off by default");
		runtime.Shutdown();
	}

	DeleteFolderDeep(root);
	if(success)
		Cout() << "Task 45 PASSED (delta ordering/interleaving, error, cancel/shutdown, no-tools, non-streaming compatibility)\n";
	return success;
}

// Archive flag, accessed/modified timestamps, injected clock and catalog backward
// compatibility of AgentSessionRuntime (SI issue 2, SweAgentTui thread list).
static bool RunTest46()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 46: Session Archive and Timestamps          ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(), "sweagent_session_archive_test_" + SessionStore::GenerateId());
	String workspace = AppendFileName(root, "workspace");
	String catalog = AppendFileName(root, "sessions.json");
	RealizeDirectory(workspace);
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
	};
	AgentConfig config;
	config.workspace_dir = workspace;
	config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
	config.model_name = "test/archive";
	config.max_steps = 2;
	ToolPolicyMockProvider provider;
	provider.script.Add(MakeContentResponse("archive test reply"));
	std::atomic<int64> now{1000};
	String a, b, error;
	{
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &provider; },
		                            AgentSessionToolPolicy::NO_TOOLS);
		runtime.SetClock([&] { return now.load(); });
		check(runtime.Now() == 1000, "the injected clock is used");
		check(runtime.Create("Alpha", config, a, error) && runtime.Create("Beta", config, b, error),
		      "two sessions are created");
		AgentSessionInfo info;
		check(runtime.GetInfo(a, info) && info.created == 1000 && info.modified == 1000 &&
		      info.accessed == 1000 && !info.archived,
		      "a new session has created = modified = accessed from the clock and is not archived");
		now = 2000;
		check(runtime.MarkAccessed(a, error) && runtime.GetInfo(a, info) &&
		      info.accessed == 2000 && info.modified == 1000 && info.created == 1000,
		      "MarkAccessed sets only accessed");
		check(!runtime.MarkAccessed("no-such-session", error), "MarkAccessed rejects an unknown id");
		now = 3000;
		check(runtime.Send(b, "hello", error) && WaitForRuntimeReady(runtime, b, provider, 1),
		      "a fake turn completes");
		check(runtime.GetInfo(b, info) && info.modified == 3000 && info.created == 1000 &&
		      info.accessed == 1000,
		      "a new message sets modified, not accessed");
		now = 4000;
		check(runtime.Archive(a, error) && runtime.GetInfo(a, info) && info.archived,
		      "Archive sets the flag");
		check(runtime.Archive(a, error), "archiving an archived session is a no-op");
		check(!runtime.Archive("no-such-session", error) && !runtime.Restore("no-such-session", error),
		      "Archive and Restore reject an unknown id");
		Vector<AgentSessionInfo> all = runtime.List(), visible = runtime.List(false);
		check(all.GetCount() == 2 && visible.GetCount() == 1 && visible[0].id == b,
		      "List() keeps archived sessions and List(false) hides them");
		check(info.modified == 1000 && info.accessed == 2000, "archiving keeps modified and accessed");
		runtime.Shutdown();
	}
	{
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &provider; },
		                            AgentSessionToolPolicy::NO_TOOLS);
		AgentSessionInfo info;
		check(runtime.GetInfo(a, info) && info.archived && info.accessed == 2000 &&
		      info.modified == 1000 && info.created == 1000,
		      "archived flag and timestamps survive a catalog reload");
		check(runtime.List(false).GetCount() == 1, "a reloaded archived session stays hidden");
		check(runtime.Restore(a, error) && runtime.GetInfo(a, info) && !info.archived &&
		      runtime.List(false).GetCount() == 2,
		      "Restore brings an archived session back");
		runtime.Shutdown();
	}
	{
		// A catalog written before the archived/accessed/modified fields existed.
		String old_root = AppendFileName(root, "old");
		String old_catalog = AppendFileName(old_root, "sessions.json");
		RealizeDirectory(old_root);
		ValueMap session;
		session.Add("id", "old-session");
		session.Add("name", "Old");
		session.Add("workspace_dir", workspace);
		session.Add("provider_endpoint", config.provider_endpoint);
		session.Add("model_name", config.model_name);
		session.Add("status", "ready");
		session.Add("created", 500);
		session.Add("updated", 600);
		ValueArray sessions;
		sessions.Add(session);
		ValueMap saved;
		saved.Add("sessions", sessions);
		SaveFile(old_catalog, AsJSON(saved));
		AgentSessionRuntime runtime(old_catalog, [&](const AgentSessionInfo&) { return &provider; },
		                            AgentSessionToolPolicy::NO_TOOLS);
		AgentSessionInfo info;
		check(runtime.GetInfo("old-session", info) && !info.archived && info.modified == 0 &&
		      info.accessed == 0 && info.created == 500 && info.updated == 600 &&
		      runtime.List(false).GetCount() == 1,
		      "an old catalog loads with archived = false and zero accessed/modified");
		check(runtime.Archive("old-session", error) &&
		      ParseJSON(LoadFile(old_catalog))["sessions"][0]["archived"] == true,
		      "the archived flag is written to the catalog");
		runtime.Shutdown();
	}
	DeleteFolderDeep(root);
	if(success)
		Cout() << "Task 46 PASSED\n";
	return success;
}

// Session rename (SI issue 1) and workspace link of AgentSessionRuntime
// (SweAgentTui thread view 'n' and 'w').
class HoldingMockProvider : public LlmProvider {
public:
	std::atomic<bool> hold{true};
	std::atomic<bool> entered{false};
	std::atomic<bool>* cancel = nullptr;
	bool ChatCompletion(const Vector<ChatMessage>&, const Vector<Tool*>&, const String&, ChatMessage& response) override
	{
		entered.store(true);
		while(hold.load() && !(cancel && cancel->load()))
			Sleep(2);
		if(cancel && cancel->load())
			return false;
		response = MakeContentResponse("held reply");
		return true;
	}
	bool ChatCompletion(const Vector<ChatMessage>&, const String&, String&) override { return false; }
	bool LoadApiKey() override { return true; }
	Vector<String> GetAllowedModels() override { return Vector<String>(); }
	void SetCancelToken(std::atomic<bool>* token) override { cancel = token; }
};

static bool RunTest47()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 47: Session Rename and Workspace Link       ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(), "sweagent_session_rename_test_" + SessionStore::GenerateId());
	String workspace = AppendFileName(root, "workspace");
	String repo = AppendFileName(root, "repo");
	String catalog = AppendFileName(root, "sessions.json");
	RealizeDirectory(workspace);
	RealizeDirectory(repo);
	SaveFile(AppendFileName(repo, "linked-marker.txt"), "x");
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
	};
	AgentConfig config;
	config.workspace_dir = workspace;
	config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
	config.model_name = "test/rename";
	config.max_steps = 3;
	ToolPolicyMockProvider provider;
	provider.script.Add(MakeContentResponse("rename test reply"));
	HoldingMockProvider held;
	std::atomic<int64> now{1000};
	String a, b, error;
	{
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo& info) -> LlmProvider* {
			return info.name == "Held" ? static_cast<LlmProvider*>(&held) : static_cast<LlmProvider*>(&provider);
		}, AgentSessionToolPolicy::NO_TOOLS);
		runtime.SetClock([&] { return now.load(); });
		check(runtime.Create("Alpha", config, a, error) && runtime.Create("Held", config, b, error),
		      "two sessions are created");
		check(runtime.Send(a, "hello", error) && WaitForRuntimeReady(runtime, a, provider, 1),
		      "a fake turn completes before the rename");
		int notified = 0;
		runtime.WhenChanged = [&](const String& id) { if(id == a) notified++; };
		now = 2000;
		AgentSessionInfo info;
		check(runtime.Rename(a, "  Renamed thread  ", error) && runtime.GetInfo(a, info) &&
		      info.name == "Renamed thread" && info.updated == 2000 && info.modified == 2000 && info.created == 1000,
		      "Rename trims the name and sets updated and modified (Last Modified)");
		now = 2500;
		check(runtime.Rename(a, "Renamed thread", error) && runtime.GetInfo(a, info) &&
		      info.updated == 2000 && info.modified == 2000,
		      "renaming to the same name keeps the times");
		check(notified == 1, "Rename notifies once");
		Conversation conversation;
		bool kept = runtime.GetConversation(a, conversation);
		bool has_reply = false;
		for(int id : conversation.GetPath())
			has_reply |= conversation.Get(id).content == "rename test reply";
		check(kept && has_reply && info.workspace_dir == workspace && info.model_name == "test/rename",
		      "Rename keeps the conversation, workspace and model");
		error.Clear();
		check(!runtime.Rename(a, "   ", error) && !error.IsEmpty(), "an empty name is rejected");
		check(!runtime.Rename(a, String('x', AgentSessionRuntime::MAX_SESSION_NAME + 1), error),
		      "a name over the limit is rejected");
		check(runtime.Rename(a, String('y', AgentSessionRuntime::MAX_SESSION_NAME), error),
		      "a name at the limit is accepted");
		check(!runtime.Rename(a, "two\nlines", error), "a name with a control character is rejected");
		check(!runtime.Rename("no-such-session", "Name", error), "an unknown session is rejected");
		check(runtime.Rename(b, "Renamed thread", error), "duplicate names are allowed");
		check(runtime.Rename(a, "Renamed thread", error) && runtime.GetInfo(a, info) && info.name == "Renamed thread" &&
		      info.modified == 2500,
		      "renaming back works and sets modified");

		// Workspace link.
		check(runtime.GetInfo(a, info) && info.linked_workspace.IsEmpty(), "a new session has no linked workspace");
		now = 3000;
		check(runtime.LinkWorkspace(a, repo + "/", error) && runtime.GetInfo(a, info) &&
		      info.linked_workspace == repo && info.workspace_dir == workspace && info.updated == 3000,
		      "LinkWorkspace records the folder and keeps the storage workspace");
		check(!runtime.LinkWorkspace(a, AppendFileName(root, "missing"), error) &&
		      runtime.GetInfo(a, info) && info.linked_workspace == repo,
		      "a missing folder is rejected and the link is kept");
		check(!runtime.LinkWorkspace("no-such-session", repo, error), "linking an unknown session is rejected");

		// A running session can be renamed but not linked.
		check(runtime.Send(b, "hold", error), "the held session starts a turn");
		int64 deadline = msecs() + 5000;
		while(msecs() < deadline && !held.entered.load())
			Sleep(2);
		check(held.entered.load() && runtime.GetInfo(b, info) && info.status == "running", "the held session runs");
		check(runtime.Rename(b, "Held", error) && runtime.GetInfo(b, info) && info.name == "Held",
		      "a running session can be renamed");
		error.Clear();
		check(!runtime.LinkWorkspace(b, repo, error) && error.Find("idle") >= 0,
		      "a running session cannot be linked");
		held.hold.store(false);
		deadline = msecs() + 5000;
		while(msecs() < deadline && !(runtime.GetInfo(b, info) && info.status == "ready"))
			Sleep(2);
		check(info.status == "ready" && runtime.LinkWorkspace(b, repo, error) && runtime.LinkWorkspace(b, "", error) &&
		      runtime.GetInfo(b, info) && info.linked_workspace.IsEmpty(),
		      "an idle session can be linked and unlinked");
		runtime.Shutdown();
	}
	{
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &provider; },
		                            AgentSessionToolPolicy::NO_TOOLS);
		AgentSessionInfo info;
		check(runtime.GetInfo(a, info) && info.name == "Renamed thread" && info.linked_workspace == repo &&
		      info.modified == 2500,
		      "the name, its modified time and the linked workspace survive a catalog reload");
		check(ParseJSON(LoadFile(catalog))["sessions"][0]["linked_workspace"] == repo,
		      "linked_workspace is written to the catalog");
		runtime.Shutdown();
	}
	{
		// Tools of a linked session run in the linked folder.
		String tools_catalog = AppendFileName(root, "tools-sessions.json");
		ToolPolicyMockProvider tool_provider;
		tool_provider.script.Add(MakeToolCallResponse("list-1", "list_dir", "{\"path\":\".\"}"));
		tool_provider.script.Add(MakeContentResponse("listed"));
		AgentSessionRuntime runtime(tools_catalog, [&](const AgentSessionInfo&) { return &tool_provider; });
		String id;
		bool made = runtime.Create("Tools", config, id, error);
		check(made && runtime.LinkWorkspace(id, repo, error) && runtime.Send(id, "list", error) &&
		      WaitForRuntimeReady(runtime, id, tool_provider, 2), "a linked session runs a tool turn");
		Conversation conversation;
		runtime.GetConversation(id, conversation);
		String observation;
		for(int message_id : conversation.GetPath())
			if(conversation.Get(message_id).role == "tool")
				observation = conversation.Get(message_id).content;
		check(observation.Find("linked-marker.txt") >= 0, "the tool ran in the linked folder");
		runtime.Shutdown();
	}
	{
		// A catalog written before linked_workspace existed.
		String old_root = AppendFileName(root, "old");
		String old_catalog = AppendFileName(old_root, "sessions.json");
		RealizeDirectory(old_root);
		ValueMap session;
		session.Add("id", "old-session");
		session.Add("name", "Old");
		session.Add("workspace_dir", workspace);
		session.Add("provider_endpoint", config.provider_endpoint);
		session.Add("model_name", config.model_name);
		session.Add("status", "ready");
		ValueArray sessions;
		sessions.Add(session);
		ValueMap saved;
		saved.Add("sessions", sessions);
		SaveFile(old_catalog, AsJSON(saved));
		AgentSessionRuntime runtime(old_catalog, [&](const AgentSessionInfo&) { return &provider; },
		                            AgentSessionToolPolicy::NO_TOOLS);
		AgentSessionInfo info;
		check(runtime.GetInfo("old-session", info) && info.linked_workspace.IsEmpty() && info.name == "Old",
		      "an old catalog loads with no linked workspace");
		check(info.modified == 0, "an old catalog entry has no modified time");
		check(runtime.Rename("old-session", "New", error) &&
		      ParseJSON(LoadFile(old_catalog))["sessions"][0]["name"] == "New" &&
		      runtime.GetInfo("old-session", info) && info.modified > 0 &&
		      (int64)ParseJSON(LoadFile(old_catalog))["sessions"][0]["modified"] == info.modified,
		      "a rename of an old catalog entry is written with its modified time");
		runtime.Shutdown();
	}
	DeleteFolderDeep(root);
	if(success)
		Cout() << "Task 47 PASSED\n";
	return success;
}

static bool RunTest48()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 48: Session Model and Thinking Effort       ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(), "sweagent_session_effort_test_" + SessionStore::GenerateId());
	String workspace = AppendFileName(root, "workspace");
	String catalog = AppendFileName(root, "sessions.json");
	RealizeDirectory(workspace);
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
	};
	AgentConfig config;
	config.workspace_dir = workspace;
	config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
	config.model_name = "test/effort";
	config.thinking_effort = 2;
	config.max_steps = 3;
	ToolPolicyMockProvider provider;
	HoldingMockProvider held;
	String a, b, error;
	{
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo& info) -> LlmProvider* {
			return info.name == "Held" ? static_cast<LlmProvider*>(&held) : static_cast<LlmProvider*>(&provider);
		}, AgentSessionToolPolicy::NO_TOOLS);
		AgentConfig no_model = config;
		no_model.model_name.Clear();
		error.Clear();
		check(!runtime.Create("NoModel", no_model, a, error) && error.Find("model") >= 0,
		      "a session without a model is rejected");
		check(runtime.Create("Alpha", config, a, error) && runtime.Create("Held", config, b, error),
		      "two sessions are created");
		AgentSessionInfo info;
		check(runtime.GetInfo(a, info) && info.thinking_effort == 2, "Create takes the config's thinking effort");
		check(runtime.SetThinkingEffort(a, 3, error) && runtime.GetInfo(a, info) && info.thinking_effort == 3,
		      "SetThinkingEffort changes an idle session");
		check(runtime.SetThinkingEffort(a, 0, error) && runtime.GetInfo(a, info) && info.thinking_effort == 0,
		      "0 returns to the model default");
		error.Clear();
		check(!runtime.SetThinkingEffort(a, 4, error) && !error.IsEmpty() &&
		      !runtime.SetThinkingEffort(a, -1, error), "out-of-range levels are rejected");
		check(!runtime.SetThinkingEffort("no-such-session", 1, error), "an unknown session is rejected");
		check(runtime.SetModel(a, "test/other", error) && runtime.GetInfo(a, info) && info.model_name == "test/other",
		      "SetModel changes an idle session's model");
		check(runtime.Send(b, "hold", error), "the held session starts a turn");
		int64 deadline = msecs() + 5000;
		while(msecs() < deadline && !held.entered.load())
			Sleep(2);
		error.Clear();
		check(held.entered.load() && !runtime.SetThinkingEffort(b, 1, error) && error.Find("running") >= 0,
		      "a running session's effort cannot be changed");
		check(!runtime.SetModel(b, "test/other", error), "a running session's model cannot be changed");
		held.hold.store(false);
		deadline = msecs() + 5000;
		while(msecs() < deadline && !(runtime.GetInfo(b, info) && info.status == "ready"))
			Sleep(2);
		check(info.status == "ready" && runtime.SetThinkingEffort(b, 1, error), "the idle session's effort can change");
		check(runtime.SetThinkingEffort(a, 3, error), "effort set before reload");
		runtime.Shutdown();
	}
	{
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &provider; },
		                            AgentSessionToolPolicy::NO_TOOLS);
		AgentSessionInfo ia, ib;
		check(runtime.GetInfo(a, ia) && ia.thinking_effort == 3 && ia.model_name == "test/other" &&
		      runtime.GetInfo(b, ib) && ib.thinking_effort == 1,
		      "effort and model survive a catalog reload");
		Value saved = ParseJSON(LoadFile(catalog));
		check(saved["sessions"][0]["thinking_effort"] == 3, "thinking_effort is written to the catalog");
		runtime.Shutdown();
	}
	{
		// A catalog written before thinking_effort existed.
		String old_root = AppendFileName(root, "old");
		String old_catalog = AppendFileName(old_root, "sessions.json");
		RealizeDirectory(old_root);
		ValueMap session;
		session.Add("id", "old-session");
		session.Add("name", "Old");
		session.Add("workspace_dir", workspace);
		session.Add("provider_endpoint", config.provider_endpoint);
		session.Add("model_name", config.model_name);
		session.Add("status", "ready");
		ValueArray sessions;
		sessions.Add(session);
		ValueMap saved;
		saved.Add("sessions", sessions);
		SaveFile(old_catalog, AsJSON(saved));
		AgentSessionRuntime runtime(old_catalog, [&](const AgentSessionInfo&) { return &provider; },
		                            AgentSessionToolPolicy::NO_TOOLS);
		AgentSessionInfo info;
		check(runtime.GetInfo("old-session", info) && info.thinking_effort == 0,
		      "an old catalog loads with the model default effort");
		check(runtime.SetThinkingEffort("old-session", 2, error) &&
		      ParseJSON(LoadFile(old_catalog))["sessions"][0]["thinking_effort"] == 2,
		      "the effort of an old catalog entry is written");
		runtime.Shutdown();
	}
	DeleteFolderDeep(root);
	if(success)
		Cout() << "Task 48 PASSED\n";
	return success;
}

static String ShellArgs(const String& command)
{
	ValueMap args;
	args.Add("command", command);
	return AsJSON(Value(args));
}

static bool WaitForToolApproval(AgentSessionRuntime& runtime, const String& id, AgentToolApproval& approval)
{
	int64 deadline = msecs() + 5000;
	while(msecs() < deadline) {
		if(runtime.GetToolApproval(id, approval))
			return true;
		Sleep(2);
	}
	return false;
}

static String LastToolObservation(AgentSessionRuntime& runtime, const String& id)
{
	Conversation conversation;
	runtime.GetConversation(id, conversation);
	String observation;
	for(int message_id : conversation.GetPath())
		if(conversation.Get(message_id).role == "tool")
			observation = conversation.Get(message_id).content;
	return observation;
}

static bool RunTest49()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 49: Tool Approvals (APPROVED_TOOLS)         ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(), "sweagent_tool_approval_test_" + SessionStore::GenerateId());
	String workspace = AppendFileName(root, "workspace");
	String repo = AppendFileName(root, "repo");
	String catalog = AppendFileName(root, "sessions.json");
	RealizeDirectory(workspace);
	RealizeDirectory(repo);
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
	};
	AgentConfig config;
	config.workspace_dir = workspace;
	config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
	config.model_name = "test/approvals";
	config.max_steps = 4;
	ArrayMap<String, ToolPolicyMockProvider> providers;
	for(const char *name : { "Deny", "Once", "Session", "Yolo", "Pause", "Shutdown" })
		providers.Add(name);
	providers.Get("Deny").script.Add(MakeToolCallResponse("deny-1", "shell", ShellArgs("echo no > denied.txt")));
	providers.Get("Deny").script.Add(MakeContentResponse("denied, stopping"));
	providers.Get("Once").script.Add(MakeToolCallResponse("once-1", "shell", ShellArgs("echo yes > once.txt")));
	providers.Get("Once").script.Add(MakeToolCallResponse("once-2", "list_dir", "{\"path\":\".\"}"));
	providers.Get("Once").script.Add(MakeContentResponse("ran once"));
	providers.Get("Session").script.Add(MakeToolCallResponse("session-1", "shell", ShellArgs("echo 1 > s1.txt")));
	providers.Get("Session").script.Add(MakeToolCallResponse("session-2", "shell", ShellArgs("echo 2 > s2.txt")));
	providers.Get("Session").script.Add(MakeToolCallResponse("session-3", "file_write",
		"{\"path\":\"w.txt\",\"content\":\"x\"}"));
	providers.Get("Session").script.Add(MakeContentResponse("session done"));
	providers.Get("Yolo").script.Add(MakeToolCallResponse("yolo-1", "shell", ShellArgs("echo y > yolo.txt")));
	providers.Get("Yolo").script.Add(MakeContentResponse("yolo done"));
	providers.Get("Pause").script.Add(MakeToolCallResponse("pause-1", "shell", ShellArgs("echo p > paused.txt")));
	providers.Get("Shutdown").script.Add(MakeToolCallResponse("shut-1", "shell", ShellArgs("echo s > shutdown.txt")));
	String error;
	String deny, once, session, yolo, paused;
	{
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo& info) -> LlmProvider* {
			return &providers.Get(info.name);
		}, AgentSessionToolPolicy::APPROVED_TOOLS);
		check(runtime.GetToolPolicy() == AgentSessionToolPolicy::APPROVED_TOOLS, "the policy is APPROVED_TOOLS");
		std::atomic<int> requests{0};
		runtime.WhenToolApproval = [&](const AgentToolApproval&) { requests.fetch_add(1); };
		AgentSessionInfo info;
		check(runtime.Create("Deny", config, deny, error) && runtime.GetInfo(deny, info) &&
		      info.approval_mode == "confirm", "a new session takes AgentConfig::mode (confirm)");

		// Deny: the command does not run and the model gets the denial.
		AgentToolApproval approval;
		check(runtime.Send(deny, "run it", error) && WaitForToolApproval(runtime, deny, approval),
		      "a shell call waits for approval");
		check(approval.tool == "shell" && approval.request_id == "deny-1" &&
		      approval.summary == "echo no > denied.txt" && approval.directory == workspace &&
		      approval.session_id == deny && requests.load() == 1,
		      "the request names the tool, command and directory");
		check(runtime.GetInfo(deny, info) && info.status == "running", "the waiting session is running");
		Sleep(50);
		check(!FileExists(AppendFileName(workspace, "denied.txt")), "nothing runs while waiting");
		error.Clear();
		check(!runtime.DecideToolApproval(deny, "other-id", AgentToolDecision::APPROVE_ONCE, error) && !error.IsEmpty(),
		      "a decision for another request is rejected");
		check(runtime.DecideToolApproval(deny, "deny-1", AgentToolDecision::DENY, error), "deny is accepted");
		check(!runtime.DecideToolApproval(deny, "deny-1", AgentToolDecision::APPROVE_ONCE, error),
		      "a request is decided only once");
		check(WaitForRuntimeReady(runtime, deny, providers.Get("Deny"), 2), "the denied turn completes");
		check(!FileExists(AppendFileName(workspace, "denied.txt")), "a denied command is not run");
		check(LastToolObservation(runtime, deny) == Agent::DENIED_OBSERVATION, "the model gets the denial");
		check(!runtime.GetToolApproval(deny, approval), "no request is left after the decision");

		// Approve once: it runs in the linked workspace; list_dir needs no approval.
		check(runtime.Create("Once", config, once, error) && runtime.LinkWorkspace(once, repo, error),
		      "a linked session is created");
		check(runtime.Send(once, "run it", error) && WaitForToolApproval(runtime, once, approval) &&
		      approval.directory == repo, "the request shows the linked workspace");
		check(runtime.DecideToolApproval(once, approval.request_id, AgentToolDecision::APPROVE_ONCE, error) &&
		      WaitForRuntimeReady(runtime, once, providers.Get("Once"), 3), "the approved turn completes");
		check(FileExists(AppendFileName(repo, "once.txt")) && !FileExists(AppendFileName(workspace, "once.txt")),
		      "an approved command runs in the linked workspace");
		check(requests.load() == 2 && LastToolObservation(runtime, once).Find("once.txt") >= 0,
		      "list_dir runs without approval");

		// Approve for the session: later shell calls run without asking, file_write still asks.
		check(runtime.Create("Session", config, session, error) && runtime.Send(session, "run", error) &&
		      WaitForToolApproval(runtime, session, approval), "the first shell call asks");
		check(runtime.DecideToolApproval(session, approval.request_id, AgentToolDecision::APPROVE_FOR_SESSION, error),
		      "approve for the session is accepted");
		check(WaitForToolApproval(runtime, session, approval) && approval.tool == "file_write" &&
		      approval.summary == "w.txt", "the second shell call does not ask; file_write does");
		check(FileExists(AppendFileName(workspace, "s1.txt")) && FileExists(AppendFileName(workspace, "s2.txt")),
		      "both approved shell commands ran");
		check(runtime.DecideToolApproval(session, approval.request_id, AgentToolDecision::DENY, error) &&
		      WaitForRuntimeReady(runtime, session, providers.Get("Session"), 4) &&
		      !FileExists(AppendFileName(workspace, "w.txt")), "a denied file_write does not write");

		// Yolo: no request at all.
		AgentConfig yolo_config = config;
		yolo_config.mode = "yolo";
		int before = requests.load();
		check(runtime.Create("Yolo", yolo_config, yolo, error) && runtime.GetInfo(yolo, info) &&
		      info.approval_mode == "yolo", "a yolo session is created");
		check(runtime.Send(yolo, "run", error) && WaitForRuntimeReady(runtime, yolo, providers.Get("Yolo"), 2) &&
		      FileExists(AppendFileName(workspace, "yolo.txt")) && requests.load() == before,
		      "yolo runs the command without asking");

		// Pause while waiting denies the call.
		check(runtime.Create("Pause", config, paused, error) && runtime.Send(paused, "run", error) &&
		      WaitForToolApproval(runtime, paused, approval), "the pause session waits");
		check(runtime.Pause(paused, error), "pause is accepted while waiting");
		int64 deadline = msecs() + 5000;
		while(msecs() < deadline && !(runtime.GetInfo(paused, info) && info.status == "paused"))
			Sleep(2);
		check(info.status == "paused" && !FileExists(AppendFileName(workspace, "paused.txt")) &&
		      !runtime.GetToolApproval(paused, approval), "a paused request is denied and not run");

		// SetApprovalMode switches a session.
		check(runtime.SetApprovalMode(deny, "yolo", error) && runtime.GetInfo(deny, info) && info.approval_mode == "yolo" &&
		      !runtime.SetApprovalMode(deny, " ", error) && !runtime.SetApprovalMode("missing", "yolo", error),
		      "SetApprovalMode sets the mode and rejects empty modes and unknown sessions");
		check(runtime.SetApprovalMode(deny, "confirm", error), "the mode switches back");

		// Shutdown while waiting returns and does not run the command.
		String shut;
		check(runtime.Create("Shutdown", config, shut, error) && runtime.Send(shut, "run", error) &&
		      WaitForToolApproval(runtime, shut, approval), "the shutdown session waits");
		int64 t0 = msecs();
		runtime.Shutdown();
		check(msecs() - t0 < 5000 && !FileExists(AppendFileName(workspace, "shutdown.txt")),
		      "shutdown ends a waiting call without running it");
	}
	{
		ToolPolicyMockProvider unused;
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &unused; },
		                            AgentSessionToolPolicy::APPROVED_TOOLS);
		AgentSessionInfo info;
		check(runtime.GetInfo(yolo, info) && info.approval_mode == "yolo" &&
		      runtime.GetInfo(deny, info) && info.approval_mode == "confirm",
		      "approval modes survive a catalog reload");
		runtime.Shutdown();
	}
	{
		String old_root = AppendFileName(root, "old");
		String old_catalog = AppendFileName(old_root, "sessions.json");
		RealizeDirectory(old_root);
		ValueMap item;
		item.Add("id", "old-session");
		item.Add("name", "Old");
		item.Add("workspace_dir", workspace);
		item.Add("provider_endpoint", config.provider_endpoint);
		item.Add("model_name", config.model_name);
		item.Add("status", "ready");
		ValueArray sessions;
		sessions.Add(item);
		ValueMap saved;
		saved.Add("sessions", sessions);
		SaveFile(old_catalog, AsJSON(saved));
		ToolPolicyMockProvider unused;
		AgentSessionRuntime runtime(old_catalog, [&](const AgentSessionInfo&) { return &unused; },
		                            AgentSessionToolPolicy::APPROVED_TOOLS);
		AgentSessionInfo info;
		check(runtime.GetInfo("old-session", info) && info.approval_mode == "confirm",
		      "an old catalog loads with approvals on (confirm)");
		runtime.Shutdown();
	}
	{
		// Without a gate (STANDARD_TOOLS) tools run as before, whatever the mode.
		String std_catalog = AppendFileName(root, "standard.json");
		ToolPolicyMockProvider provider;
		provider.script.Add(MakeToolCallResponse("std-1", "shell", ShellArgs("echo s > standard.txt")));
		provider.script.Add(MakeContentResponse("standard done"));
		AgentSessionRuntime runtime(std_catalog, [&](const AgentSessionInfo&) { return &provider; });
		String id;
		check(runtime.Create("Standard", config, id, error) && runtime.Send(id, "run", error) &&
		      WaitForRuntimeReady(runtime, id, provider, 2) && FileExists(AppendFileName(workspace, "standard.txt")),
		      "STANDARD_TOOLS runs shell calls without a gate");
		runtime.Shutdown();
	}
	DeleteFolderDeep(root);
	if(success)
		Cout() << "Task 49 PASSED\n";
	return success;
}

// Records every request (messages and tool names) and answers from a script.
class RecordingMockProvider : public LlmProvider {
public:
	Vector<ChatMessage> script;
	int prompt_tokens = 100, completion_tokens = 10;

	bool ChatCompletion(const Vector<ChatMessage>& messages, const Vector<Tool*>& tools,
	                    const String&, ChatMessage& response) override
	{
		std::lock_guard<std::mutex> lock(mutex_);
		Vector<ChatMessage>& m = requests_.Add();
		m = clone(messages);
		Vector<String>& names = tools_.Add();
		for(const Tool *tool : tools)
			names.Add(tool->GetName());
		int call = next_++;
		if(call >= script.GetCount())
			return false;
		response = script[call];
		usage_.prompt_tokens = prompt_tokens;
		usage_.completion_tokens = completion_tokens;
		usage_.total_tokens = prompt_tokens + completion_tokens;
		return true;
	}
	bool ChatCompletion(const Vector<ChatMessage>&, const String&, String&) override { return false; }
	bool LoadApiKey() override { return true; }
	Vector<String> GetAllowedModels() override { return Vector<String>(); }
	GenerationUsage GetLastUsage() const override { return usage_; }
	int Calls() const { std::lock_guard<std::mutex> lock(mutex_); return requests_.GetCount(); }
	Vector<ChatMessage> Request(int i) const { std::lock_guard<std::mutex> lock(mutex_); return clone(requests_[i]); }
	Vector<String> Tools(int i) const { std::lock_guard<std::mutex> lock(mutex_); return clone(tools_[i]); }

private:
	mutable std::mutex mutex_;
	int next_ = 0;
	Array<Vector<ChatMessage>> requests_;
	Array<Vector<String>> tools_;
	GenerationUsage usage_;
};

static bool WaitForIdle(AgentSessionRuntime& runtime, const String& id, const String& status = "ready")
{
	int64 deadline = msecs() + 5000;
	while(msecs() < deadline) {
		AgentSessionInfo info;
		if(runtime.GetInfo(id, info) && info.status == status)
			return true;
		Sleep(5);
	}
	return false;
}

static String RequestText(const Vector<ChatMessage>& messages)
{
	String out;
	for(const ChatMessage& m : messages)
		out << m.GetRoleName() << ": " << m.content << "\n";
	return out;
}

static bool RunTest50()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 50: Compaction, agent modes, user shell     ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(), "sweagent_compact_test_" + SessionStore::GenerateId());
	String workspace = AppendFileName(root, "workspace");
	String repo = AppendFileName(root, "repo");
	String catalog = AppendFileName(root, "sessions.json");
	RealizeDirectory(workspace);
	RealizeDirectory(repo);
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
	};
	AgentConfig config;
	config.workspace_dir = workspace;
	config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
	config.model_name = "test/compact";
	config.max_steps = 4;
	ArrayMap<String, RecordingMockProvider> providers;
	providers.Add("Compact");
	providers.Add("Modes");
	providers.Add("Shell");
	providers.Add("Empty");
	RecordingMockProvider& cp = providers.Get("Compact");
	cp.script.Add(MakeContentResponse("first answer"));
	cp.script.Add(MakeContentResponse("## Goal\n- SUMMARY-ONE"));
	cp.script.Add(MakeContentResponse("second answer"));
	cp.script.Add(MakeContentResponse("## Goal\n- SUMMARY-TWO"));
	RecordingMockProvider& mp = providers.Get("Modes");
	for(int i = 0; i < 4; i++)
		mp.script.Add(MakeContentResponse("mode answer " + AsString(i)));
	RecordingMockProvider& sp = providers.Get("Shell");
	sp.script.Add(MakeContentResponse("after shell"));
	String error, compact, modes, shell, empty;
	{
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo& info) -> LlmProvider* {
			return &providers.Get(info.name);
		}, AgentSessionToolPolicy::APPROVED_TOOLS, AgentSessionTextStreamPolicy::TEXT_DELTAS);
		Vector<String> streamed;
		std::mutex stream_mutex;
		runtime.WhenStream = [&](const AgentSessionStreamEvent& e) {
			std::lock_guard<std::mutex> lock(stream_mutex);
			if(e.kind == AgentSessionStreamKind::TEXT_DELTA) streamed.Add(e.text);
		};
		AgentSessionInfo info;

		// Compaction: a request without tools whose answer becomes the start of the context.
		check(runtime.Create("Compact", config, compact, error), "the compaction session is created");
		check(runtime.Send(compact, "first question", error) && WaitForIdle(runtime, compact) && cp.Calls() == 1,
		      "the first turn completes");
		check(runtime.Compact(compact, error), "Compact is accepted on an idle session");
		check(WaitForIdle(runtime, compact) && cp.Calls() == 2, "the compaction request runs and the session is ready");
		Vector<ChatMessage> request = cp.Request(1);
		check(cp.Tools(1).IsEmpty(), "the compaction request sends no tools");
		check(request.GetCount() == 4 && request[1].content == "first question" && request[2].content == "first answer" &&
		      request[3].role == MessageRole::USER && request[3].content == Agent::CompactionPrompt(),
		      "the compaction request is the context plus the summary instruction: " + RequestText(request));
		{
			std::lock_guard<std::mutex> lock(stream_mutex);
			check(Join(streamed, "").Find("SUMMARY-ONE") >= 0, "the summary streams as text deltas");
		}
		Conversation c;
		check(runtime.GetConversation(compact, c), "the conversation is readable");
		Vector<int> path = c.GetPath();
		const ConversationMessage& summary = c.Get(path.Top());
		check(path.GetCount() == 3 && summary.role == "assistant" && summary.content == "## Goal\n- SUMMARY-ONE" &&
		      summary.finish == Agent::COMPACTION_FINISH && c.context_start == summary.id &&
		      summary.usage.completion_tokens == 10,
		      "the summary is appended (finish compaction) and starts the context; earlier messages stay shown");
		check(runtime.Send(compact, "second question", error) && WaitForIdle(runtime, compact) && cp.Calls() == 3,
		      "the turn after the compaction completes");
		request = cp.Request(2);
		check(request.GetCount() == 3 && request[0].role == MessageRole::SYSTEM &&
		      request[1].role == MessageRole::USER &&
		      request[1].content == "Summary of the conversation so far:\n\n## Goal\n- SUMMARY-ONE" &&
		      request[2].content == "second question" && RequestText(request).Find("first answer") < 0 &&
		      cp.Tools(2).GetCount() == 5,
		      "the next request starts with the summary and leaves out the compacted messages: " + RequestText(request));
		check(runtime.Compact(compact, error) && WaitForIdle(runtime, compact) && cp.Calls() == 4, "a second compaction runs");
		request = cp.Request(3);
		check(request.GetCount() == 5 && request[1].content.Find("SUMMARY-ONE") >= 0 && request[2].content == "second question",
		      "the second compaction starts from the first summary");
		check(runtime.GetConversation(compact, c) && c.Get(c.GetPath().Top()).content.Find("SUMMARY-TWO") >= 0 &&
		      c.context_start == c.GetPath().Top() && c.GetPath().GetCount() == 6, "the second summary starts the context");
		// Rejections: unknown, empty conversation (the turn fails), and a busy session.
		check(!runtime.Compact("missing", error) && !error.IsEmpty(), "Compact rejects an unknown session");
		check(runtime.Create("Empty", config, empty, error) && runtime.Compact(empty, error) &&
		      WaitForIdle(runtime, empty, "error") && runtime.GetInfo(empty, info) &&
		      info.last_error.Find("nothing to compact") >= 0 && providers.Get("Empty").Calls() == 0,
		      "compacting an empty conversation fails without a request");

		// Agent modes: ask sends no tools, plan the tools that change nothing, code all.
		check(runtime.Create("Modes", config, modes, error) && runtime.GetInfo(modes, info) && info.agent_mode == "code",
		      "a new session is in code mode");
		check(runtime.SetAgentMode(modes, "ask", error) && runtime.Send(modes, "q0", error) && WaitForIdle(runtime, modes) &&
		      mp.Tools(0).IsEmpty(), "ask mode sends no tools");
		check(runtime.SetAgentMode(modes, "Plan", error) && runtime.Send(modes, "q1", error) && WaitForIdle(runtime, modes) &&
		      Join(mp.Tools(1), ",") == "file_read,list_dir", "plan mode sends only the tools that change nothing");
		check(runtime.SetAgentMode(modes, "debug", error) && runtime.Send(modes, "q2", error) && WaitForIdle(runtime, modes) &&
		      mp.Tools(2).GetCount() == 5, "debug mode is a label: all tools");
		check(!runtime.SetAgentMode(modes, "turbo", error) && !runtime.SetAgentMode("missing", "ask", error) &&
		      runtime.GetInfo(modes, info) && info.agent_mode == "debug", "unknown modes and sessions are rejected");

		// The user's shell command: no model request, the approval gate, local messages.
		check(runtime.Create("Shell", config, shell, error) && runtime.LinkWorkspace(shell, repo, error),
		      "the shell session is linked to a folder");
		AgentToolApproval approval;
		check(runtime.RunShell(shell, "printf denied > denied.txt", error) && WaitForToolApproval(runtime, shell, approval) &&
		      approval.tool == "shell" && approval.summary == "printf denied > denied.txt" && approval.directory == repo,
		      "a user's command waits for approval like a model's shell call");
		check(!runtime.RunShell(shell, "true", error) && !runtime.Compact(shell, error), "a waiting session is busy");
		check(runtime.DecideToolApproval(shell, approval.request_id, AgentToolDecision::DENY, error) &&
		      WaitForIdle(runtime, shell) && !FileExists(AppendFileName(repo, "denied.txt")) &&
		      LastToolObservation(runtime, shell) == Agent::DENIED_OBSERVATION, "a denied command is not run");
		check(runtime.RunShell(shell, "printf 'LOCAL-OUT\\n'; printf x > ran.txt", error) &&
		      WaitForToolApproval(runtime, shell, approval) &&
		      runtime.DecideToolApproval(shell, approval.request_id, AgentToolDecision::APPROVE_ONCE, error) &&
		      WaitForIdle(runtime, shell) && FileExists(AppendFileName(repo, "ran.txt")) &&
		      LastToolObservation(runtime, shell).Find("LOCAL-OUT") >= 0, "an approved command runs in the linked folder");
		check(runtime.GetConversation(shell, c) && c.GetPath().GetCount() == 4 && sp.Calls() == 0, "no model request is made");
		bool all_local = true;
		for(int id : c.GetPath()) all_local &= c.Get(id).local;
		check(all_local && c.Get(c.GetPath()[0]).tool_calls.GetCount() == 1 &&
		      c.Get(c.GetPath()[0]).tool_calls[0].name == "shell", "the call and its result are local messages");
		check(runtime.Send(shell, "now answer", error) && WaitForIdle(runtime, shell) && sp.Calls() == 1, "a turn follows");
		request = sp.Request(0);
		check(request.GetCount() == 2 && request[1].content == "now answer" && RequestText(request).Find("LOCAL-OUT") < 0,
		      "local messages are never sent to the model: " + RequestText(request));
		check(runtime.SetApprovalMode(shell, "yolo", error) && runtime.RunShell(shell, "printf y > yolo.txt", error) &&
		      WaitForIdle(runtime, shell) && FileExists(AppendFileName(repo, "yolo.txt")), "yolo runs a command without asking");
		check(!runtime.RunShell(shell, "  ", error) && !runtime.RunShell("missing", "true", error), "empty commands and unknown sessions are rejected");
		runtime.Shutdown();
	}
	{
		RecordingMockProvider unused;
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &unused; },
		                            AgentSessionToolPolicy::APPROVED_TOOLS);
		AgentSessionInfo info;
		Conversation c;
		check(runtime.GetInfo(modes, info) && info.agent_mode == "debug", "the agent mode survives a reload");
		check(runtime.GetConversation(compact, c) && c.context_start >= 0 &&
		      c.Get(c.context_start).content.Find("SUMMARY-TWO") >= 0, "the context start survives a reload");
		check(runtime.GetConversation(shell, c) && c.Get(c.GetPath()[0]).local, "local messages survive a reload");
		runtime.Shutdown();
	}
	{
		String old_root = AppendFileName(root, "old");
		String old_catalog = AppendFileName(old_root, "sessions.json");
		RealizeDirectory(old_root);
		ValueMap item;
		item.Add("id", "old-session");
		item.Add("name", "Old");
		item.Add("workspace_dir", workspace);
		item.Add("provider_endpoint", config.provider_endpoint);
		item.Add("model_name", config.model_name);
		item.Add("status", "ready");
		ValueArray sessions;
		sessions.Add(item);
		ValueMap saved;
		saved.Add("sessions", sessions);
		SaveFile(old_catalog, AsJSON(saved));
		RecordingMockProvider unused;
		AgentSessionRuntime runtime(old_catalog, [&](const AgentSessionInfo&) { return &unused; });
		AgentSessionInfo info;
		check(runtime.GetInfo("old-session", info) && info.agent_mode == "code", "an old catalog loads in code mode");
		runtime.Shutdown();
		Conversation old;
		check(LoadFromJson(old, "{\"messages\":[{\"id\":1,\"parent\":-1,\"role\":\"user\",\"content\":\"x\"}]}") &&
		      old.context_start == -1 && !old.Get(1).local && old.BuildPrompt().GetCount() == 1,
		      "an old conversation loads without a context start or local messages");
	}
	{
		String no_catalog = AppendFileName(root, "notools.json");
		RecordingMockProvider unused;
		AgentSessionRuntime runtime(no_catalog, [&](const AgentSessionInfo&) { return &unused; },
		                            AgentSessionToolPolicy::NO_TOOLS);
		String id;
		check(runtime.Create("NoTools", config, id, error) && !runtime.RunShell(id, "true", error) &&
		      error.Find("no shell") >= 0, "a NO_TOOLS session has no shell");
		runtime.Shutdown();
	}
	DeleteFolderDeep(root);
	if(success)
		Cout() << "Task 50 PASSED\n";
	return success;
}

static bool RunTest43OpenRouter()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 43: Live OpenRouter Two-Agent Smoke Test  ===\n";
	Cout() << "========================================================\n";
	OpenAiCompatibleProvider defaults;
	String key_path = GetHomeDirFile("openrouter-apikey.txt");
	OpenAiCompatibleProvider key_check;
	key_check.api_key_path = key_path;
	if(!key_check.LoadApiKey()) {
		Cerr() << "FAILED: configured OpenRouter key file is unavailable\n";
		return false;
	}
	Vector<String> models = defaults.GetAllowedModels();
	String model = GetEnv("OPENROUTER_MODEL");
	if(model.IsEmpty()) {
		for(const String& candidate : models)
			if(candidate == "google/gemma-4-31b-it:free") {
				model = candidate;
				break;
			}
	}
	if(model.IsEmpty()) {
		Cerr() << "FAILED: select an available text/tool-call model through OPENROUTER_MODEL or openrouter-models.txt\n";
		return false;
	}

	String root = AppendFileName(GetTempPath(), "sweagent_openrouter_smoke");
	String workspace_a = AppendFileName(root, "agent-a");
	String workspace_b = AppendFileName(root, "agent-b");
	String catalog = AppendFileName(root, "sessions.json");
	DeleteFolderDeep(root);
	RealizeDirectory(workspace_a);
	RealizeDirectory(workspace_b);
	String api_key_reference = "${file:" + key_path + "}";
	std::unique_ptr<OpenAiCompatibleProvider> provider_a = std::make_unique<OpenAiCompatibleProvider>();
	std::unique_ptr<OpenAiCompatibleProvider> provider_b = std::make_unique<OpenAiCompatibleProvider>();
	for(OpenAiCompatibleProvider* provider : { provider_a.get(), provider_b.get() }) {
		provider->endpoint = defaults.endpoint;
		provider->api_key = api_key_reference;
		provider->api_key_path = key_path;
		provider->models_path = defaults.models_path;
		provider->allowed_models.Add(model);
		provider->allow_text_action_fallback = false;
		provider->timeout_secs = 45;
	}
	String id_a, id_b;
	bool success = false;
	{
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo& info) -> LlmProvider* {
			return info.name == "Agent A" ? static_cast<LlmProvider*>(provider_a.get())
			                              : static_cast<LlmProvider*>(provider_b.get());
		});
		AgentConfig config_a;
		config_a.workspace_dir = workspace_a;
		config_a.provider_endpoint = defaults.endpoint;
		config_a.api_key = api_key_reference;
		config_a.model_name = model;
		config_a.max_steps = 5;
		config_a.timeout_secs = 45;
		config_a.tool_timeout_secs = 25;
		AgentConfig config_b = config_a;
		config_b.workspace_dir = workspace_b;
		String error;
		if(!runtime.Create("Agent A", config_a, id_a, error) ||
		   !runtime.Create("Agent B", config_b, id_b, error)) {
			Cerr() << "FAILED: initialize live smoke sessions: " << error << "\n";
			DeleteFolderDeep(root);
			return false;
		}
		String first_prompt = "Sender agent ID: " + id_a + ". Target recipient agent ID: " + id_b +
			". Use the shell tool exactly once to execute this command, keeping the TARGET ID as the recipient: "
			"SweAgentSend send " + id_b + " \"Please reply once to sender " + id_a +
			" with the exact text pong-from-B.\" Do not use the sender ID as the recipient. Do not use any other tool.";
		if(!runtime.Send(id_a, first_prompt, error)) {
			Cerr() << "FAILED: queue first live prompt: " << error << "\n";
			DeleteFolderDeep(root);
			return false;
		}
		auto HasPeer = [&](const String& id, const String& peer_id) {
			Conversation conversation;
			if(!runtime.GetConversation(id, conversation))
				return false;
			for(int message_id : conversation.GetPath()) {
				const ConversationMessage& message = conversation.Get(message_id);
				if(message.role == "user" && message.content.Find("Message from peer agent") >= 0 &&
				   message.content.Find("(" + peer_id + ")") >= 0)
					return true;
			}
			return false;
		};
		int64 deadline = msecs() + 90000;
		while(msecs() < deadline && !HasPeer(id_b, id_a)) {
			AgentSessionInfo info;
			runtime.GetInfo(id_a, info);
			if(info.status == "error")
				break;
			Sleep(20);
		}
		bool delivered_to_b = HasPeer(id_b, id_a);
		auto WaitForReply = [&] {
			int64 end = msecs() + 90000;
			while(delivered_to_b && msecs() < end && !HasPeer(id_a, id_b)) {
				AgentSessionInfo info;
				runtime.GetInfo(id_b, info);
				if(info.status == "error" || info.status == "ready")
					break;
				Sleep(20);
			}
			return HasPeer(id_a, id_b);
		};
		bool delivered_back = WaitForReply();
		if(delivered_to_b && !delivered_back) {
			String follow_up = "This is a user instruction: use the shell tool once to run exactly `SweAgentSend send " +
				id_a + " pong-from-B`. Do not search for the command or use file tools.";
			if(runtime.Send(id_b, follow_up, error))
				delivered_back = WaitForReply();
		}
		if(delivered_to_b && delivered_back) {
			Conversation a, b;
			runtime.GetConversation(id_a, a);
			runtime.GetConversation(id_b, b);
			bool a_used_cli = false, b_used_cli = false;
			for(int message_id : a.GetPath())
				for(const ToolCall& call : a.Get(message_id).tool_calls)
					a_used_cli |= call.name == "shell" && call.arguments.Find("SweAgentSend send " + id_b) >= 0;
			for(int message_id : b.GetPath())
				for(const ToolCall& call : b.Get(message_id).tool_calls)
					b_used_cli |= call.name == "shell" && call.arguments.Find("SweAgentSend send " + id_a) >= 0;
			success = a_used_cli && b_used_cli;
		}
		if(success)
			Cout() << "Task 43 PASSED (model " << model << ", both agents exchanged broker messages)\n";
		else {
			Cerr() << "FAILED: two-agent CLI exchange did not complete (model " << model
			       << ", A-to-B=" << delivered_to_b << ", B-to-A=" << delivered_back << ")\n";
			Cerr() << "  session ids: A=" << id_a << " B=" << id_b << "\n";
			AgentSessionInfo a_info, b_info;
			runtime.GetInfo(id_a, a_info);
			runtime.GetInfo(id_b, b_info);
			Cerr() << "  Agent A status=" << a_info.status << " error=" << a_info.last_error << "\n"
			       << "  Agent B status=" << b_info.status << " error=" << b_info.last_error << "\n";
				auto DumpTail = [&](const String& name, const String& id) {
				Conversation conversation;
				runtime.GetConversation(id, conversation);
				Vector<int> path = conversation.GetPath();
				for(int i = max(0, path.GetCount() - 4); i < path.GetCount(); i++) {
					const ConversationMessage& message = conversation.Get(path[i]);
					Cerr() << "  " << name << " " << message.role << ": "
					       << TrimBoth(message.content).Left(240) << "\n";
					if(message.role == "tool")
						Cerr() << "    tool result " << message.content.Left(260) << "\n";
					for(const ToolCall& call : message.tool_calls)
						Cerr() << "    tool " << call.name << " " << call.arguments.Left(180) << "\n";
				}
			};
			DumpTail("A", id_a);
			DumpTail("B", id_b);
		}
		runtime.Shutdown();
	}
	DeleteFolderDeep(root);
	return success;
}

// Task70: SweAgentCli's console tool approval gate (ConsoleToolApproval), scripted answers.
static bool RunTest51()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 51: SweAgentCli tool approvals (console)    ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(), "sweagent_cli_approval_test_" + SessionStore::GenerateId());
	RealizeDirectory(root);
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
		else
			Cout() << "  ok: " << name << "\n";
	};
	auto file = [&](const String& name) { return AppendFileName(root, name); };

	// Answers: a queue of lines; "<EOF>" = no answer (WhenReadAnswer returns false).
	Vector<String> answers;
	int reads = 0;
	String written;
	Vector<String> observations;
	ScriptedMockProvider provider;
	Agent agent(20);
	agent.SetProvider(&provider);
	agent.config.workspace_dir = root;
	agent.config.session_id = "cli-approval-a";
	agent.config.mode = "confirm";
	agent.AddTool(new ShellTool);
	agent.AddTool(new ListDirTool);
	agent.AddTool(new FileWriteTool);
	agent.WhenObservation = [&](const String& tool, const String& observation) {
		observations.Add(tool + ": " + observation);
	};
	ConsoleToolApproval approval;
	approval.WhenReadAnswer = [&](String& answer) {
		reads++;
		if(answers.IsEmpty())
			return false;
		answer = answers[0];
		answers.Remove(0);
		return answer != "<EOF>";
	};
	approval.WhenWrite = [&](const String& text) { written << text; };
	approval.Install(agent);
	check((bool)agent.WhenApproveTool, "Install sets Agent::WhenApproveTool");

	auto run = [&](const Vector<ChatMessage>& script) {
		provider.script.Clear();
		for(const ChatMessage& m : script)
			provider.script.Add(m);
		provider.call_index = 0;
		observations.Clear();
		written.Clear();
		agent.ExecuteTask("run the scripted tools");
	};
	auto denied = [&](int i) {
		return i < observations.GetCount() && observations[i].Find(Agent::DENIED_OBSERVATION) >= 0;
	};

	// 1) confirm + terminal: deny, EOF, empty line and an unknown answer do not run;
	//    list_dir never asks; once runs (and asks again); session runs and skips the next prompt
	//    of the same tool; another tool still asks.
	{
		Vector<ChatMessage> s;
		s.Add(MakeToolCallResponse("c1", "shell", ShellArgs("echo d > denied.txt")));
		s.Add(MakeToolCallResponse("c2", "shell", ShellArgs("echo e > eof.txt")));
		s.Add(MakeToolCallResponse("c3", "shell", ShellArgs("echo b > blank.txt")));
		s.Add(MakeToolCallResponse("c4", "shell", ShellArgs("echo u > unknown.txt")));
		s.Add(MakeToolCallResponse("c5", "list_dir", "{\"path\":\".\"}"));
		s.Add(MakeToolCallResponse("c6", "shell", ShellArgs("echo o > once.txt")));
		s.Add(MakeToolCallResponse("c7", "shell", ShellArgs("echo o2 > once2.txt")));
		s.Add(MakeToolCallResponse("c8", "shell", ShellArgs("echo s1 > s1.txt")));
		s.Add(MakeToolCallResponse("c9", "shell", ShellArgs("echo s2 > s2.txt")));
		s.Add(MakeToolCallResponse("c10", "file_write", "{\"path\":\"w.txt\",\"content\":\"x\"}"));
		s.Add(MakeContentResponse("done"));
		answers.Clear();
		for(const char *a : { "d", "<EOF>", "", "maybe", "o", "y", "s", "n" })
			answers.Add(a);
		reads = 0;
		run(s);
		check(observations.GetCount() == 10, "ten tool results (" + AsString(observations.GetCount()) + ")");
		check(!FileExists(file("denied.txt")) && denied(0), "deny: not run, the model gets the denial");
		check(!FileExists(file("eof.txt")) && denied(1), "no answer (EOF): not run");
		check(!FileExists(file("blank.txt")) && denied(2), "empty answer: not run");
		check(!FileExists(file("unknown.txt")) && denied(3), "unknown answer: not run");
		check(observations.GetCount() > 4 && observations[4].StartsWith("list_dir: ") && !denied(4),
		      "list_dir runs without asking");
		check(FileExists(file("once.txt")) && FileExists(file("once2.txt")), "approve once runs (twice, asked twice)");
		check(FileExists(file("s1.txt")) && FileExists(file("s2.txt")), "approve for session runs both shell calls");
		check(!FileExists(file("w.txt")) && denied(9), "file_write still asks and its deny does not write");
		check(reads == 8 && approval.Prompts() == 8 && answers.IsEmpty(),
		      "8 prompts: s2 was not asked (reads " + AsString(reads) + ", prompts " + AsString(approval.Prompts()) + ")");
		check(written.Find("Approval needed: shell\n  $ echo d > denied.txt\n  Directory: ") >= 0 &&
		      written.Find("[d]eny / approve [o]nce / approve for this [s]ession (default: deny): ") >= 0,
		      "prompt text names the tool, command, directory and choices");
		check(written.Find("Approval needed: file_write\n  path: w.txt") >= 0, "file tool prompt shows the path");
		check(written.Find("[approval] no answer: denied") >= 0 && written.Find("unknown answer 'maybe'") >= 0 &&
		      written.Find("[approval] approved once") >= 0 &&
		      written.Find("[approval] approved for this session: shell") >= 0, "outcome lines");
	}
	// 2) Session approvals stay with the session: same session = no prompt, a new session asks again.
	{
		Vector<ChatMessage> s;
		s.Add(MakeToolCallResponse("r1", "shell", ShellArgs("echo k > kept.txt")));
		s.Add(MakeContentResponse("kept"));
		reads = 0;
		run(s);
		check(FileExists(file("kept.txt")) && reads == 0, "same session: shell still approved, no prompt");
		agent.config.session_id = "cli-approval-b";
		s.Clear();
		s.Add(MakeToolCallResponse("r2", "shell", ShellArgs("echo r > reset.txt")));
		s.Add(MakeContentResponse("reset"));
		answers.Clear();
		answers.Add("d");
		run(s);
		check(!FileExists(file("reset.txt")) && reads == 1 && denied(0), "new session: asked again (denied)");
	}
	// 3) yolo on a terminal: runs without asking.
	{
		agent.config.mode = "yolo";
		Vector<ChatMessage> s;
		s.Add(MakeToolCallResponse("y1", "shell", ShellArgs("echo y > yolo.txt")));
		s.Add(MakeToolCallResponse("y2", "file_write", "{\"path\":\"yolo-w.txt\",\"content\":\"x\"}"));
		s.Add(MakeContentResponse("yolo"));
		reads = 0;
		int prompts = approval.Prompts();
		run(s);
		check(FileExists(file("yolo.txt")) && FileExists(file("yolo-w.txt")) && reads == 0 &&
		      approval.Prompts() == prompts && written.IsEmpty(), "yolo: shell and file_write run, no prompt");
	}
	// 4) No terminal: confirm denies without reading stdin; yolo runs.
	{
		approval.interactive = false;
		agent.config.mode = "confirm";
		agent.config.session_id = "cli-approval-c";
		Vector<ChatMessage> s;
		s.Add(MakeToolCallResponse("n1", "shell", ShellArgs("echo n > noterm.txt")));
		s.Add(MakeContentResponse("noterm"));
		answers.Clear();
		answers.Add("s");
		reads = 0;
		run(s);
		check(!FileExists(file("noterm.txt")) && reads == 0 && denied(0) &&
		      written.Find("[approval] shell denied: no terminal to ask on (mode confirm") >= 0,
		      "no terminal + confirm: denied without asking");
		agent.config.mode = "human";
		run(s);
		check(!FileExists(file("noterm.txt")) && reads == 0 && denied(0), "no terminal + human: denied");
		agent.config.mode = "yolo";
		run(s);
		check(FileExists(file("noterm.txt")) && reads == 0 && !denied(0) && written.IsEmpty(),
		      "no terminal + yolo: runs");
	}
	// 5) Answer words.
	{
		AgentToolDecision d;
		bool ok = true;
		for(const char *a : { "d", "n", "No", "deny", " D " })
			ok &= ConsoleToolApproval::ParseAnswer(a, d) && d == AgentToolDecision::DENY;
		for(const char *a : { "o", "y", "YES", "once" })
			ok &= ConsoleToolApproval::ParseAnswer(a, d) && d == AgentToolDecision::APPROVE_ONCE;
		for(const char *a : { "s", "a", "always", "Session" })
			ok &= ConsoleToolApproval::ParseAnswer(a, d) && d == AgentToolDecision::APPROVE_FOR_SESSION;
		for(const char *a : { "", "maybe", "\x1b" })
			ok &= !ConsoleToolApproval::ParseAnswer(a, d);
		check(ok, "ParseAnswer words");
		ToolApprovalPolicy policy;
		check(!policy.IsPreApproved("confirm", "shell") && !policy.IsPreApproved("human", "shell") &&
		      policy.IsPreApproved("yolo", "shell"), "shared policy: only yolo skips asking");
		check(!policy.Decide("shell", AgentToolDecision::DENY) && !policy.IsApprovedForSession("shell") &&
		      policy.Decide("shell", AgentToolDecision::APPROVE_ONCE) && !policy.IsApprovedForSession("shell") &&
		      policy.Decide("shell", AgentToolDecision::APPROVE_FOR_SESSION) &&
		      policy.IsPreApproved("confirm", "shell") && !policy.IsPreApproved("confirm", "file_edit"),
		      "shared policy: decisions");
	}
	// 6) Without a gate the CLI help does not mention approvals.
	{
		Agent plain(2);
		AgentCli cli;
		cli.SetAgent(&plain);
		bool without = cli.HandleLine("/help").Find("ask first") < 0;
		cli.SetAgent(&agent);
		check(without && cli.HandleLine("/help").Find("ask first") >= 0, "/help mentions approvals only with the gate");
	}
	DeleteFolderDeep(root);
	Cout() << (success ? "Task 51 PASSED (SweAgentCli tool approvals)\n" : "Task 51 FAILED\n");
	return success;
}

// Task50 (SI): AgentSessionRuntime::Delete and Move: idle sessions only, files and catalog
// together, a failed delete keeps the session, a move carries the conversation along.
static bool RunTest52()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 52: Session Delete and Move                 ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(), "sweagent_session_delete_test_" + SessionStore::GenerateId());
	String workspace = AppendFileName(root, "workspace");
	String other = AppendFileName(root, "other");
	String taken = AppendFileName(root, "taken");
	String catalog = AppendFileName(root, "sessions.json");
	RealizeDirectory(workspace);
	RealizeDirectory(other);
	RealizeDirectory(taken);
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
		else
			Cout() << "  ok: " << name << "\n";
	};
	auto file = [](const String& dir, const String& id) {
		return AppendFileName(SessionStore::GetSessionDir(dir), id + ".json");
	};
	auto has_text = [](AgentSessionRuntime& runtime, const String& id, const String& text) {
		Conversation conversation;
		if(!runtime.GetConversation(id, conversation))
			return false;
		for(int message_id : conversation.GetPath())
			if(conversation.Get(message_id).content == text)
				return true;
		return false;
	};
	AgentConfig config;
	config.workspace_dir = workspace;
	config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
	config.model_name = "test/delete";
	config.max_steps = 3;
	ArrayMap<String, ToolPolicyMockProvider> providers;
	for(const char *name : { "Alpha", "Gamma", "Delta", "Locked" })
		providers.Add(name);
	providers.Get("Alpha").script.Add(MakeContentResponse("alpha reply"));
	providers.Get("Gamma").script.Add(MakeContentResponse("gamma reply"));
	providers.Get("Gamma").script.Add(MakeContentResponse("gamma after the move"));
	HoldingMockProvider held;
	std::atomic<int64> now{1000};
	String alpha, beta, gamma, delta, locked, error;
	{
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo& info) -> LlmProvider* {
			if(info.name == "Held")
				return &held;
			return &providers.Get(info.name);
		}, AgentSessionToolPolicy::NO_TOOLS);
		runtime.SetClock([&] { return now.load(); });
		check(runtime.Create("Alpha", config, alpha, error) && runtime.Create("Held", config, beta, error) &&
		      runtime.Create("Gamma", config, gamma, error) && runtime.Create("Delta", config, delta, error),
		      "four sessions are created");
		check(runtime.Send(alpha, "hello", error) && WaitForRuntimeReady(runtime, alpha, providers.Get("Alpha"), 1) &&
		      runtime.Send(gamma, "hello", error) && WaitForRuntimeReady(runtime, gamma, providers.Get("Gamma"), 1),
		      "fake turns complete");
		check(FileExists(file(workspace, alpha)) && FileExists(file(workspace, gamma)), "the conversations are stored");

		// A running session is neither deleted nor moved; its file stays.
		check(runtime.Send(beta, "hold", error), "the held session starts a turn");
		int64 deadline = msecs() + 5000;
		while(msecs() < deadline && !held.entered.load())
			Sleep(2);
		AgentSessionInfo info;
		check(held.entered.load() && runtime.GetInfo(beta, info) && info.status == "running", "the held session runs");
		error.Clear();
		check(!runtime.Delete(beta, error) && error.Find("busy") >= 0, "a running session cannot be deleted: " + error);
		check(runtime.GetInfo(beta, info) && FileExists(file(workspace, beta)), "the running session and its file stay");
		error.Clear();
		check(!runtime.Move(beta, other, error) && error.Find("busy") >= 0 && !FileExists(file(other, beta)),
		      "a running session cannot be moved");

		// Delete: the catalog entry and the file go, once; WhenChanged names it.
		int notified = 0;
		runtime.WhenChanged = [&](const String& id) { if(id == alpha) notified++; };
		check(runtime.Delete(alpha, error), "an idle session is deleted");
		check(!runtime.GetInfo(alpha, info) && !FileExists(file(workspace, alpha)), "its entry and its file are gone");
		bool listed = false;
		for(const AgentSessionInfo& s : runtime.List())
			listed |= s.id == alpha;
		check(!listed && LoadFile(catalog).Find(alpha) < 0, "it is not listed or in the catalog file");
		check(notified == 1, "Delete notifies once");
		runtime.WhenChanged.Clear();
		check(!runtime.Delete(alpha, error) && !runtime.Delete("no-such-session", error), "an unknown session is rejected");

		// Move: the conversation goes along; the folder is the workspace; the old file is gone.
		now = 2000;
		check(runtime.Move(gamma, other + "/", error) && error.IsEmpty() && runtime.GetInfo(gamma, info) &&
		      info.workspace_dir == other && info.linked_workspace == other && info.updated == 2000,
		      "Move sets the workspace folder and the link");
		AgentSession stored;
		check(SessionStore::Load(other, gamma, stored) && !FileExists(file(workspace, gamma)),
		      "the conversation file moved");
		check(has_text(runtime, gamma, "gamma reply"), "the conversation is kept");
		now = 2500;
		check(runtime.Move(gamma, other, error) && runtime.GetInfo(gamma, info) && info.updated == 2000,
		      "moving to where it is changes nothing");
		check(!runtime.Move(gamma, AppendFileName(root, "missing"), error) && !runtime.Move(gamma, "", error) &&
		      runtime.GetInfo(gamma, info) && info.workspace_dir == other, "a missing folder is rejected");
		check(!runtime.Move("no-such-session", other, error), "moving an unknown session is rejected");
		check(runtime.Send(gamma, "again", error) && WaitForRuntimeReady(runtime, gamma, providers.Get("Gamma"), 2) &&
		      has_text(runtime, gamma, "gamma after the move"), "a moved session runs a turn");
		check(SessionStore::Load(other, gamma, stored) && !FileExists(file(workspace, gamma)) &&
		      stored.conversation.GetPath().GetCount() >= 4, "its next turn is stored in the new folder");

		// A folder that already holds a file with the session's id: refused, nothing changes.
		RealizeDirectory(SessionStore::GetSessionDir(taken));
		SaveFile(file(taken, delta), "{\"id\":\"someone else\"}");
		error.Clear();
		check(!runtime.Move(delta, taken, error) && error.Find("already") >= 0 && runtime.GetInfo(delta, info) &&
		      info.workspace_dir == workspace && FileExists(file(workspace, delta)) &&
		      LoadFile(file(taken, delta)) == "{\"id\":\"someone else\"}",
		      "a move onto another conversation file is refused");

		// A paused session can be deleted.
		check(runtime.Pause(delta, error) && runtime.GetInfo(delta, info) && info.status == "paused" &&
		      runtime.Delete(delta, error) && !FileExists(file(workspace, delta)), "a paused session is deleted");

		// The held session, once idle, is deleted; its worker thread ends.
		held.hold.store(false);
		deadline = msecs() + 5000;
		while(msecs() < deadline && !(runtime.GetInfo(beta, info) && info.status == "ready"))
			Sleep(2);
		check(info.status == "ready" && runtime.Delete(beta, error) && !FileExists(file(workspace, beta)),
		      "the session is deleted after its turn");

#ifdef PLATFORM_POSIX
		// The file cannot be removed (a read-only folder): the session stays, the error names the file.
		if(getuid() != 0) {
			check(runtime.Create("Locked", config, locked, error) && FileExists(file(workspace, locked)), "a fourth session");
			String dir = SessionStore::GetSessionDir(workspace);
			chmod(dir, 0555);
			error.Clear();
			check(!runtime.Delete(locked, error) && error.Find(file(workspace, locked)) >= 0 &&
			      runtime.GetInfo(locked, info) && FileExists(file(workspace, locked)) &&
			      LoadFile(catalog).Find(locked) >= 0,
			      "a failed delete keeps the session and its file: " + error);
			chmod(dir, 0755);
			check(runtime.Delete(locked, error) && !FileExists(file(workspace, locked)), "it is deleted when it can be");
		}
#endif
		runtime.Shutdown();
	}
	{
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) -> LlmProvider* { return &providers.Get("Gamma"); },
		                            AgentSessionToolPolicy::NO_TOOLS);
		AgentSessionInfo info;
		Vector<AgentSessionInfo> list = runtime.List();
		check(list.GetCount() == 1 && runtime.GetInfo(gamma, info) && info.workspace_dir == other &&
		      info.linked_workspace == other && has_text(runtime, gamma, "gamma after the move"),
		      "after a reload: only the moved session, in its new folder, with its conversation");
		runtime.Shutdown();
	}
	{
		// A tool call waiting for approval: the session is busy.
		String approvals = AppendFileName(root, "approvals.json");
		ToolPolicyMockProvider tool;
		tool.script.Add(MakeToolCallResponse("wait-1", "shell", ShellArgs("echo w > waited.txt")));
		tool.script.Add(MakeContentResponse("denied"));
		AgentSessionRuntime runtime(approvals, [&](const AgentSessionInfo&) -> LlmProvider* { return &tool; },
		                            AgentSessionToolPolicy::APPROVED_TOOLS);
		String id;
		AgentToolApproval approval;
		check(runtime.Create("Waiting", config, id, error) && runtime.Send(id, "run", error) &&
		      WaitForToolApproval(runtime, id, approval), "a shell call waits for approval");
		error.Clear();
		check(!runtime.Delete(id, error) && error.Find("busy") >= 0 && FileExists(file(workspace, id)),
		      "a session waiting for an approval cannot be deleted");
		check(!runtime.Move(id, other, error), "nor moved");
		check(runtime.DecideToolApproval(id, "wait-1", AgentToolDecision::DENY, error) &&
		      WaitForRuntimeReady(runtime, id, tool, 2) && runtime.Delete(id, error) && !FileExists(file(workspace, id)) &&
		      !FileExists(AppendFileName(workspace, "waited.txt")),
		      "after the decision it is deleted");
		runtime.Shutdown();
	}
	DeleteFolderDeep(root);
	Cout() << (success ? "Task 52 PASSED (session delete and move)\n" : "Task 52 FAILED\n");
	return success;
}

static bool RunTest53()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 53: Pinned Sessions In The Catalog          ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(), "sweagent_session_pin_test_" + SessionStore::GenerateId());
	String workspace = AppendFileName(root, "workspace");
	String catalog = AppendFileName(root, "sessions.json");
	RealizeDirectory(workspace);
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
		else
			Cout() << "  ok: " << name << "\n";
	};
	AgentConfig config;
	config.workspace_dir = workspace;
	config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
	config.model_name = "test/pin";
	ToolPolicyMockProvider provider;
	auto factory = [&](const AgentSessionInfo&) -> LlmProvider* { return &provider; };
	String alpha, beta, error;
	{
		AgentSessionRuntime runtime(catalog, factory, AgentSessionToolPolicy::NO_TOOLS);
		runtime.SetClock([] { return (int64)1000; });
		check(runtime.Create("Alpha", config, alpha, error) && runtime.Create("Beta", config, beta, error),
		      "two sessions are created");
		AgentSessionInfo info;
		check(runtime.GetInfo(alpha, info) && !info.pinned, "a new session is not pinned");
		int64 updated = info.updated, modified = info.modified;
		runtime.SetClock([] { return (int64)2000; });
		check(runtime.SetPinned(alpha, true, error), "pin: " + error);
		check(runtime.GetInfo(alpha, info) && info.pinned && info.updated == updated && info.modified == modified,
		      "pinned, and its times did not change");
		check(info.pin_order == 1, "the first pin is slot one");
		check(runtime.SetPinned(beta, true, error) && runtime.GetInfo(beta, info) && info.pin_order == 2,
		      "pinning another continues the order");
		error.Clear();
		check(!runtime.SetPinned("no-such-id", true, error) && error.GetCount(), "an unknown id is refused: " + error);
		check(runtime.SetPinned(alpha, false, error) && runtime.GetInfo(alpha, info) && !info.pinned &&
		      info.pin_order == 0, "unpinning clears the order");
		check(runtime.SetPinned(alpha, true, error) && runtime.GetInfo(alpha, info) && info.pin_order == 3,
		      "re-pinning goes behind the existing pins");
		check(runtime.SetPinned(alpha, true, error) && runtime.GetInfo(alpha, info) && info.pinned &&
		      info.pin_order == 3, "pinning it again changes nothing");
		check(LoadFile(catalog).Find("\"pinned\":true") >= 0 && LoadFile(catalog).Find("\"pin_order\":3") >= 0,
		      "the catalog stores the flag and the order");
		// A second runtime against the same catalog has no broker, so nothing it does may reach
		// the file (a Dec-24 crash left such an instance saving its empty catalog over the real one).
		{
			AgentSessionRuntime intruder(catalog, factory, AgentSessionToolPolicy::NO_TOOLS);
			String iid, ierror;
			check(!intruder.Create("Intruder", config, iid, ierror), "an unowned runtime cannot create: " + ierror);
			check(LoadFile(catalog).Find("Intruder") < 0 && LoadFile(catalog).Find("\"name\":\"Alpha\"") >= 0,
			      "and never persists over the owner's catalog");
		}
		runtime.Shutdown();
	}
	{
		AgentSessionRuntime runtime(catalog, factory, AgentSessionToolPolicy::NO_TOOLS);
		AgentSessionInfo a, b;
		check(runtime.GetInfo(alpha, a) && a.pinned && a.pin_order == 3 && runtime.GetInfo(beta, b) && b.pinned &&
		      b.pin_order == 2, "after a restart the orders are still there");
		check(runtime.SetPinned(alpha, false, error) && runtime.GetInfo(alpha, a) && !a.pinned, "unpin");
		check(runtime.SetPinned(beta, false, error) && runtime.GetInfo(beta, b) && !b.pinned, "unpin Beta too");
		// Project tags: trimmed, refusing control characters and unknown ids; a new tag moves Last
		// Modified like a rename, the same tag changes nothing, an empty one clears it.
		check(a.project.IsEmpty(), "a new session carries no tag");
		int64 stamp = a.modified;
		check(runtime.SetProject(alpha, " OuluBSD ", error), "tag the thread: " + error);
		check(runtime.GetInfo(alpha, a) && a.project == "OuluBSD" && a.modified >= stamp && a.updated >= stamp,
		      "tagged (trimmed), and the times follow a tag like a rename");
		check(LoadFile(catalog).Find("\"project\":\"OuluBSD\"") >= 0, "the catalog stores the tag");
		stamp = a.modified;
		check(runtime.SetProject(alpha, "OuluBSD", error) && runtime.GetInfo(alpha, a) && a.modified == stamp,
		      "the same tag changes nothing");
		error.Clear();
		check(!runtime.SetProject(alpha, "bad\tname", error) && error.Find("control") >= 0,
		      "a control character is refused: " + error);
		error.Clear();
		check(!runtime.SetProject("no-such-id", "x", error) && error.GetCount(), "an unknown id is refused: " + error);
		check(runtime.SetProject(alpha, "", error) && runtime.GetInfo(alpha, a) && a.project.IsEmpty(),
		      "an empty tag clears it");
		runtime.Shutdown();
	}
	{
		// A catalog written before the flags existed: no "pinned" and no "project" keys at all.
		String text = LoadFile(catalog);
		text.Replace("\"pinned\":false,", "");
		text.Replace(",\"pinned\":false", "");
		text.Replace("\"project\":\"\",", "");
		text.Replace(",\"project\":\"\"", "");
		check(text.Find("pinned") < 0 && text.Find("project") < 0 && SaveFile(catalog, text),
		      "an older catalog without the keys");
		AgentSessionRuntime runtime(catalog, factory, AgentSessionToolPolicy::NO_TOOLS);
		Vector<AgentSessionInfo> list = runtime.List();
		check(list.GetCount() == 2 && !list[0].pinned && !list[1].pinned && list[0].project.IsEmpty() &&
		      list[1].project.IsEmpty(), "loads: two sessions, neither pinned nor tagged");
		check(runtime.SetPinned(beta, true, error) && runtime.SetProject(beta, "late", error),
		      "and a session of it can be pinned and tagged");
		runtime.Shutdown();
	}
	DeleteFolderDeep(root);
	Cout() << (success ? "Task 53 PASSED (pinned sessions)\n" : "Task 53 FAILED\n");
	return success;
}

// SI task 7 gap 1: the thread's #project tag and hide_personal_memory reach the
// scope-aware tools at dispatch time, so memory/plans calls honour the session's
// focus instead of resolving by workspace_dir alone.
static bool RunTest54()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 54: Session Context for Tools                     ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(), "sweagent_session_ctx_root");
	DeleteFolderDeep(root);
	if(!RealizeDirectory(root)) {
		Cerr() << "FAILED: cannot create test root\n";
		return false;
	}
	SweMemoryStore::SetRootOverride(root);

	// Register a fixture project with one phase and one task so tag resolution
	// has something registered to find.
	String prj = AppendFileName(root, "Acme/Demo");
	RealizeDirectory(AppendFileName(prj, "phases"));
	RealizeDirectory(AppendFileName(prj, "tasks"));
	SaveFile(AppendFileName(prj, "project.json"),
	         "{\n\t\"title\": \"Acme/Demo\",\n\t\"description\": \"fixture project\",\n"
	         "\t\"status\": \"open\",\n\t\"slug\": \"Acme/Demo\",\n\t\"org\": \"Acme\",\n"
	         "\t\"strategy\": 0,\n\t\"strategy_note\": \"\"\n}\n");
	SaveFile(AppendFileName(prj, "phases/001-setup.json"),
	         "{\n\t\"seq\": 1,\n\t\"project\": \"Acme/Demo\",\n\t\"title\": \"Setup\",\n"
	         "\t\"description\": \"\",\n\t\"status\": \"open\",\n\t\"slug\": \"setup\"\n}\n");
	SaveFile(AppendFileName(prj, "tasks/001-seeded-task.json"),
	         "{\n\t\"seq\": 1,\n\t\"project\": \"Acme/Demo\",\n\t\"phase_seq\": 1,\n"
	         "\t\"title\": \"seeded task\",\n\t\"description\": \"\",\n\t\"details\": \"\",\n"
	         "\t\"instructions\": \"\",\n\t\"result\": \"\",\n\t\"status\": \"open\",\n"
	         "\t\"link_next_task\": 0,\n\t\"urgency\": 0,\n\t\"urgency_note\": \"\",\n"
	         "\t\"participation\": \"agent-doable\",\n\t\"slug\": \"seeded-task\"\n}\n");

	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
		else
			Cout() << "  ok: " << name << "\n";
	};

	// A workspace that resolves to nothing: every positive route below must come
	// from the session context, never from the workspace heuristic.
	String ws = AppendFileName(GetTempPath(), "sweagent_ctx_nowhere");
	RealizeDirectory(ws);

	// memory_save routed by the session tag ("#" prefix accepted like everywhere else).
	MemorySaveTool save;
	ToolSessionContext ctx;
	ctx.project_tag = "#Acme/Demo";
	save.SetSessionContext(ctx);
	ValueMap v;
	v.Add("title", Value("tag_route"));
	v.Add("content", Value("Saved via the session tag; zebrafish token proves the search hit.\n"));
	String r = save.Execute(v, ws);
	check(r.Find("Memory saved: 'tag_route'") >= 0 && r.Find("Acme/Demo memory") >= 0,
	      "the tag routes the save to the project scope: " + r);

	// An untagged tool still lands in personal memory with the same workspace.
	MemorySaveTool plain;
	ValueMap p1;
	p1.Add("title", Value("personal_note"));
	p1.Add("content", Value("Untagged saves stay personal.\n"));
	r = plain.Execute(p1, ws);
	check(r.Find("personal memory") >= 0, "untagged: workspace-only behavior unchanged: " + r);

	// memory_search sees the tagged record through the same tag.
	MemorySearchTool search;
	search.SetSessionContext(ctx);
	ValueMap q;
	q.Add("query", Value("zebrafish"));
	r = search.Execute(q, ws);
	check(r.Find("tag_route") >= 0 && r.Find("[Acme/Demo]") >= 0,
	      "the tag routes the search to the project scope: " + r);

	// hide_personal_memory refuses explicit personal writes ...
	ToolSessionContext hid;
	hid.hide_personal = true;
	MemorySaveTool hsave;
	hsave.SetSessionContext(hid);
	ValueMap hv;
	hv.Add("title", Value("should_not_land"));
	hv.Add("content", Value("x\n"));
	hv.Add("scope", Value("personal"));
	r = hsave.Execute(hv, ws);
	check(r.Find("Error: cannot save") >= 0 && r.Find("excluded") >= 0,
	      "hide_personal refuses the personal scope: " + r);
	// ... and drops personal from the auto scope (project unresolvable -> refusal).
	ValueMap hv2;
	hv2.Add("title", Value("should_not_land"));
	hv2.Add("content", Value("y\n"));
	r = hsave.Execute(hv2, ws);
	// The auto scope tries project first (unresolvable here), then personal, which
	// the context excludes -- so the refusal names the exclusion.
	check(r.Find("Error: cannot save") >= 0 && r.Find("excluded") >= 0,
	      "hide_personal leaves no fallback scope: " + r);
	// Searches skip personal too.
	MemorySearchTool hsearch;
	hsearch.SetSessionContext(hid);
	ValueMap hq;
	hq.Add("query", Value("personal_note"));
	r = hsearch.Execute(hq, ws);
	check(r.Find("No memory notes match") >= 0, "hide_personal hides personal from search: " + r);

	// plans_tasks resolves through the tag with no 'project' parameter.
	PlansTasksTool pt;
	pt.SetSessionContext(ctx);
	r = pt.Execute(ValueMap(), ws);
	check(r.Left(9) == "Acme/Demo" && r.Find("ph1 Setup") >= 0 && r.Find("#1 [open] seeded task") >= 0,
	      "plans_tasks honours the session tag: " + r);

	// With no tag, the workspace leaf-name heuristic still resolves Acme/Demo.
	String ws2 = AppendFileName(GetTempPath(), "sweagent_ctx_ws/Demo");
	RealizeDirectory(ws2);
	MemorySaveTool fsave;
	ValueMap fv;
	fv.Add("title", Value("ws_fallback"));
	fv.Add("content", Value("Reached through the workspace fallback.\n"));
	r = fsave.Execute(fv, ws2);
	check(r.Find("Acme/Demo memory") >= 0, "workspace fallback intact without a tag: " + r);

	// Tags are free-form user input: one that names no registered project does
	// not block the write -- resolution falls back to the workspace heuristic,
	// exactly like the TUI's FocusedProjectSlug().
	ToolSessionContext bad;
	bad.project_tag = "Nope/Missing";
	MemorySaveTool bsave;
	bsave.SetSessionContext(bad);
	ValueMap bv;
	bv.Add("title", Value("bad_tag"));
	bv.Add("content", Value("x\n"));
	r = bsave.Execute(bv, ws2);
	check(r.Find("Acme/Demo memory") >= 0, "an unregistered tag falls back to the workspace: " + r);

	// AgentConfig carries the tag through copies (the plumbing Agents dispatch from).
	AgentConfig cfg;
	cfg.project_tag = "Acme/Demo";
	AgentConfig copied(cfg);
	AgentConfig assigned;
	assigned = cfg;
	check(copied.project_tag == "Acme/Demo" && assigned.project_tag == "Acme/Demo",
	      "AgentConfig copy/assign carry the project tag");

	// End-to-end through the real session runtime: the /tag scenario Seppo hit live.
	// A tagged session's agent calls memory_save with no 'project' argument and the
	// record must land in the tagged project's scope, never in personal memory.
	{
		String ws_dir = AppendFileName(root, "runtime-ws");
		RealizeDirectory(ws_dir);
		String catalog = AppendFileName(root, "agent-catalog.json");
		ToolPolicyMockProvider peer_provider;
		peer_provider.script.Add(MakeToolCallResponse("mem1", "memory_save",
			"{\"title\":\"runtime_tag_route\",\"content\":\"written via the live session tag path.\"}"));
		peer_provider.script.Add(MakeContentResponse("Done."));
		AgentSessionRuntime rt(catalog, [&](const AgentSessionInfo&) -> LlmProvider* { return &peer_provider; });
		AgentConfig rconfig;
		rconfig.workspace_dir = ws_dir;   // resolves to nothing registered
		rconfig.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
		rconfig.model_name = "test/mock";
		String id, error;
		check(rt.Create("Tagged", rconfig, id, error), "runtime session created: " + error);
		check(rt.SetProject(id, "Acme/Demo", error), "thread tagged: " + error);
		check(rt.Send(id, "remember this for the project", error), "prompt queued: " + error);
		check(WaitForRuntimeReady(rt, id, peer_provider, 2), "the turn completed");
		MemoryRecord rec;
		String prj_memory = SweMemoryStore::ProjectDirForSlug("Acme/Demo");
		bool landed = !prj_memory.IsEmpty() && MemoryGet(prj_memory, "runtime_tag_route", rec) &&
		              rec.text.Find("live session tag path") >= 0;
		check(landed, "memory_save from the tagged session landed in the project scope");
		String personal = SweMemoryStore::PersonalDir();
		bool leaked = false;
		if(!personal.IsEmpty())
			for(const MemoryRecord& r : MemoryListScope(personal))
				leaked |= r.name == "runtime_tag_route";
		check(!leaked, "nothing leaked into personal memory");
		rt.Shutdown();
	}

	SweMemoryStore::SetRootOverride(String());
	DeleteFolderDeep(root);
	DeleteFolderDeep(ws);
	DeleteFolderDeep(AppendFileName(GetTempPath(), "sweagent_ctx_ws"));
	Cout() << (success ? "Task 54 PASSED (session context for tools)\n" : "Task 54 FAILED\n");
	return success;
}

// Task 9 phase D1: the daemon attach protocol's broker verb surface, served over a real
// socket. One AgentSessionRuntime stands in for the --daemon process (the same verbs,
// transport and ownership code run cross-process; SweAgentBrokerHost --daemon was smoke-
// tested manually against exactly this script), and every RPC below goes through the
// public RequestBroker client the TUI/GUI will use -- no in-process shortcuts. On Linux
// the held-subscriber push channel is asserted end to end: one connection streams NDJSON
// events while mutators run on other connections. The two-process spawn path differs per
// platform enough that the committed suite keeps this in-process shape; the fake-daemon
// fixture lands with D2.
static bool RunTest55()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 55: Daemon Attach Protocol (D1 broker verbs) ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(), "sweagent_d1_root");
	DeleteFolderDeep(root);
	if(!RealizeDirectory(root)) {
		Cerr() << "FAILED: cannot create test root\n";
		return false;
	}
	String ws = AppendFileName(root, "ws");
	RealizeDirectory(ws);
	String key_file = AppendFileName(root, "key.txt");
	SaveFile(key_file, "d1-test-key-not-a-secret\n");

	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
		else
			Cout() << "  ok: " << name << "\n";
	};

	// Isolate the broker path from any live instance (and from later tests): the runtime
	// honors SWEAGENT_BROKER_SOCKET exactly like SweAgentBrokerHost does. Same save/restore
	// idiom as the AuthStore settings tests above.
	const char* prev_sock = getenv("SWEAGENT_BROKER_SOCKET");
	String old_sock;
	bool had_old_sock = false;
	if(prev_sock) {
		old_sock = prev_sock;
		had_old_sock = true;
	}
	setenv("SWEAGENT_BROKER_SOCKET", ~AppendFileName(root, "b.sock"), 1);

	ToolPolicyMockProvider provider; // no requests are queued; the factory just keeps spawn deterministic
	AgentSessionRuntime daemon(AppendFileName(root, "catalog.json"),
	                           [&](const AgentSessionInfo&) -> LlmProvider* { return &provider; });
	check(daemon.IsBrokerReady(), "daemon-style runtime bound its broker: " + daemon.GetBrokerPath());

	AgentConfig spawn_defaults;
	spawn_defaults.workspace_dir = ws;
	spawn_defaults.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
	spawn_defaults.model_name = "test/d1-model";
	spawn_defaults.api_key = "${file:" + key_file + "}";
	daemon.SetDefaultSpawnConfig(spawn_defaults);

	String socket_path = daemon.GetBrokerPath();
	ValueMap resp;
	String error;

	// list: empty catalog at start.
	ValueMap req;
	req.Add("command", Value(String("list")));
	check(AgentSessionRuntime::RequestBroker(socket_path, req, resp, error) &&
	      ((ValueArray)resp["sessions"]).GetCount() == 0, "list answers an empty catalog: " + error);

	// Unknown verbs fail the same way every client sees failures: ok=false plus a message.
	req.Clear();
	req.Add("command", Value(String("fly")));
	resp.Clear();
	check(!AgentSessionRuntime::RequestBroker(socket_path, req, resp, error) &&
	      error.Find("unknown command") >= 0, "an unknown verb is refused: " + error);

	// server_info names the owning process -- what attach-mode footers print.
	req.Clear();
	req.Add("command", Value(String("server_info")));
	resp.Clear();
	check(AgentSessionRuntime::RequestBroker(socket_path, req, resp, error) &&
	      AsString(resp["broker_path"]) == socket_path && !AsString(resp["pid"]).IsEmpty(),
	      "server_info names the owning process: " + error);

	// spawn with per-call overrides creates a session with exactly those settings.
	String id1;
	{
		ValueMap r;
		r.Add("command", Value(String("spawn")));
		r.Add("name", Value(String("d1-overridden")));
		r.Add("workspace_dir", Value(ws));
		r.Add("provider_endpoint", Value(String("http://127.0.0.1:1/v1/chat/completions")));
		r.Add("model_name", Value(String("test/override-model")));
		r.Add("api_key", Value("${file:" + key_file + "}"));
		resp.Clear();
		check(AgentSessionRuntime::RequestBroker(socket_path, r, resp, error), "spawn with overrides: " + error);
		id1 = AsString(resp["id"]);
	}
	// spawn with only a name inherits the daemon's default spawn config.
	String id2;
	{
		ValueMap r;
		r.Add("command", Value(String("spawn")));
		r.Add("name", Value(String("d1-defaulted")));
		resp.Clear();
		check(AgentSessionRuntime::RequestBroker(socket_path, r, resp, error), "spawn from defaults: " + error);
		id2 = AsString(resp["id"]);
	}
	check(!id1.IsEmpty() && !id2.IsEmpty() && id1 != id2, "both spawns returned distinct ids");
	{
		AgentSessionInfo info;
		check(daemon.GetInfo(id2, info) && info.model_name == "test/d1-model" &&
		      info.api_key_reference == "${file:" + key_file + "}",
		      "default-spawn settings landed on the session (indirection kept, never a secret)");
	}

	// tag + info: the thread project tag round-trips through the wire.
	{
		ValueMap r;
		r.Add("command", Value(String("tag")));
		r.Add("id", Value(id1));
		r.Add("tag", Value(String("d1-tagged")));
		resp.Clear();
		check(AgentSessionRuntime::RequestBroker(socket_path, r, resp, error), "tag set: " + error);
		r.Clear();
		r.Add("command", Value(String("info")));
		r.Add("id", Value(id1));
		resp.Clear();
		check(AgentSessionRuntime::RequestBroker(socket_path, r, resp, error) &&
		      AsString(resp["project"]) == "d1-tagged", "info echoes the tag: " + AsString(resp["project"]));
	}

	// transcript: a fresh session has an empty conversation snapshot.
	{
		ValueMap r;
		r.Add("command", Value(String("transcript")));
		r.Add("id", Value(id1));
		resp.Clear();
		check(AgentSessionRuntime::RequestBroker(socket_path, r, resp, error) &&
		      ((ValueArray)resp["messages"]).GetCount() == 0, "transcript of a fresh session is empty");
	}

	// subscribe confirms over the wire ...
	{
		ValueMap r;
		r.Add("command", Value(String("subscribe")));
		resp.Clear();
		check(AgentSessionRuntime::RequestBroker(socket_path, r, resp, error) &&
		      AsString(resp["subscribed"]) == "true", "subscribe confirms and closes cleanly");
	}

#ifdef PLATFORM_LINUX
	// ... and on a HELD connection it streams: mutators on other connections push NDJSON
	// state events to the subscriber while it stays open (Seppo's Q2 push decision).
	{
		int sub_fd = ::socket(AF_UNIX, SOCK_STREAM, 0);
		sockaddr_un address;
		memset(&address, 0, sizeof(address));
		address.sun_family = AF_UNIX;
		strncpy(address.sun_path, ~socket_path, sizeof(address.sun_path) - 1);
		bool streamed = false;
		bool gone_seen = false;
		if(sub_fd >= 0 && ::connect(sub_fd, (sockaddr*)&address, sizeof(address)) == 0) {
			timeval timeout = { 3, 0 };
			::setsockopt(sub_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
			String handshake = "{\"command\":\"subscribe\"}\n";
			::send(sub_fd, ~handshake, handshake.GetCount(), MSG_NOSIGNAL);
			char buffer[4096];
			ssize_t n = ::recv(sub_fd, buffer, sizeof(buffer) - 1, 0);
			String confirm = n > 0 ? String(buffer, n) : String();
			check(confirm.Find("\"subscribed\":true") >= 0 || confirm.Find("\"subscribed\"") >= 0,
			      "held subscriber got its confirmation line");
			// A pin from inside the runtime must surface on the held connection.
			String pin_error;
			daemon.SetPinned(id1, true, pin_error);
			String events;
			while(events.Find(id1) < 0) {
				n = ::recv(sub_fd, buffer, sizeof(buffer) - 1, 0);
				if(n <= 0)
					break;
				events.Cat(buffer, n);
				if(events.GetCount() > 65536)
					break;
			}
			streamed = events.Find("\"event\":\"session\"") >= 0 && events.Find(id1) >= 0 &&
			           events.Find("\"pinned\":true") >= 0;
			// Deleting the session pushes its goodbye so attached clients can drop it.
			String del_error;
			daemon.Delete(id1, del_error);
			String tail;
			while(tail.Find("session_gone") < 0) {
				n = ::recv(sub_fd, buffer, sizeof(buffer) - 1, 0);
				if(n <= 0)
					break;
				tail.Cat(buffer, n);
				if(tail.GetCount() > 65536)
					break;
			}
			gone_seen = tail.Find("session_gone") >= 0 && tail.Find(id1) >= 0;
			::close(sub_fd);
		}
		check(streamed, "a held subscriber streamed the pin event (NDJSON over the open connection)");
		check(gone_seen, "deleting a session pushed its goodbye event to the subscriber");
	}
#else
	Cout() << "  note: held-subscriber streaming assertions are Linux-only; skipped here.\n";
#endif

	// Mutator verbs answer with their validation errors like any other RPC.
	{
		ValueMap r;
		r.Add("command", Value(String("delete")));
		r.Add("id", Value(id2));
		resp.Clear();
		check(AgentSessionRuntime::RequestBroker(socket_path, r, resp, error), "delete removed the second session: " + error);
		AgentSessionInfo info;
		check(!daemon.GetInfo(id2, info), "the deleted session is gone from the catalog");
	}

	daemon.Shutdown();
	check(!FileExists(socket_path), "shutdown released the socket path");
	check(FileExists(AppendFileName(root, "catalog.json")), "shutdown persisted the catalog");

	if(had_old_sock)
		setenv("SWEAGENT_BROKER_SOCKET", ~old_sock, 1);
	else
		unsetenv("SWEAGENT_BROKER_SOCKET");
	DeleteFolderDeep(root);
	Cout() << (success ? "Task 55 PASSED (daemon attach protocol D1 verbs)\n" : "Task 55 FAILED\n");
	return success;
}

// Task 9 D2: attach mode -- an AgentSessionRuntime constructed with attach_remote becomes a
// client of a live broker: every operation crosses the wire and the owner's subscription feed
// arrives as WhenChanged / WhenStream exactly like local sessions do. This is the TUI's attach
// decision without spawning anything: two runtimes in one process, one hosting, one attached.
static bool RunTest56()
{
#ifndef PLATFORM_LINUX
	Cout() << "Task 56 skipped: attach mode rides the POSIX socket transport.\n";
	return true;
#else
	Cout() << "========================================================\n";
	Cout() << "=== Task 56: Attach Mode (D2 runtime forwarding) ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(), "sweagent_d2_root");
	DeleteFolderDeep(root);
	if(!RealizeDirectory(root)) {
		Cerr() << "FAILED: cannot create test root\n";
		return false;
	}
	String ws = AppendFileName(root, "ws");
	RealizeDirectory(ws);
	String socket_path = AppendFileName(root, "b.sock");

	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
		else
			Cout() << "  ok: " << name << "\n";
	};

	const char* prev_sock = getenv("SWEAGENT_BROKER_SOCKET");
	String old_sock;
	bool had_old_sock = false;
	if(prev_sock) {
		old_sock = prev_sock;
		had_old_sock = true;
	}
	setenv("SWEAGENT_BROKER_SOCKET", ~socket_path, 1);

	AgentConfig config;
	config.workspace_dir = ws;
	config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
	config.model_name = "test/d2-model";

	// Nobody home yet: the static probe reads PID 0 and an attaching runtime falls back to
	// embedded hosting exactly like a plain instance (the Seppo Q1 fallback branch).
	check(AgentSessionRuntime::ProbeDaemon() == 0, "probe reads nobody home before any daemon starts");
	StreamingMockProvider unused_provider; // never reached: the fallback only creates a paused session
	AgentSessionRuntime fallback(AppendFileName(root, "fallback.json"),
	                             [&](const AgentSessionInfo&) -> LlmProvider* { return &unused_provider; },
	                             AgentSessionToolPolicy::NO_TOOLS,
	                             AgentSessionTextStreamPolicy::NON_STREAMING,
	                             /*attach_remote=*/true);
	check(!fallback.IsRemote(), "an attaching runtime with nobody home stays embedded");
	check(fallback.AttachNote().Find("no session daemon answered") >= 0,
	      "the fallback explains itself for the UI footer: " + fallback.AttachNote());
	check(fallback.IsBrokerReady(), "the fallback instance hosts its own broker");
	String fallback_id, error;
	check(fallback.Create("Fallback thread", config, fallback_id, error),
	      "the fallback instance creates sessions locally: " + error);
	fallback.Shutdown();
	check(!FileExists(socket_path), "the fallback released the socket path");
	check(FileExists(AppendFileName(root, "fallback.json")), "the fallback persisted its catalog");

	// A daemon-style owner comes up; a second runtime attaches to it over the real transport.
	StreamingMockProvider relay_provider;
	relay_provider.label = "d2-relay";
	AgentSessionRuntime daemon(AppendFileName(root, "catalog.json"),
	                           [&](const AgentSessionInfo&) -> LlmProvider* { return &relay_provider; },
	                           AgentSessionToolPolicy::NO_TOOLS,
	                           AgentSessionTextStreamPolicy::TEXT_DELTAS);
	check(daemon.IsBrokerReady() && daemon.GetBrokerPath() == socket_path,
	      "daemon-style runtime bound the shared socket");
	check(AgentSessionRuntime::ProbeDaemon() > 0, "probe finds the live owner now");

	AgentSessionRuntime attached(AppendFileName(root, "attached-unused.json"), {},
	                            AgentSessionToolPolicy::NO_TOOLS,
	                            AgentSessionTextStreamPolicy::NON_STREAMING,
	                            /*attach_remote=*/true);
	check(attached.IsRemote(), "the constructor attached to the live daemon");
	check(attached.RemotePid() > 0, "server_info named the owning process");
	check(!FileExists(AppendFileName(root, "attached-unused.json")),
	      "an attached client never writes a catalog of its own");

	// Mutators forward: the session lands on the daemon with exactly these settings ...
	String id, info_error;
	check(attached.Create("Attached thread", config, id, info_error),
	      "Create crossed the wire to the daemon: " + info_error);
	AgentSessionInfo info;
	check(daemon.GetInfo(id, info) && info.name == "Attached thread" &&
	      info.model_name == "test/d2-model" && info.workspace_dir == ws,
	      "the created session landed on the daemon with the caller's config");

	// ... key-value verbs round-trip through the wire ...
	check(attached.Rename(id, "renamed-remote", error) &&
	      daemon.GetInfo(id, info) && info.name == "renamed-remote", "rename forwarded");
	check(attached.SetProject(id, "d2-tagged", error) &&
	      daemon.GetInfo(id, info) && info.project == "d2-tagged", "project tag forwarded");
	check(attached.SetPinned(id, true, error) &&
	      daemon.GetInfo(id, info) && info.pinned, "pin forwarded");
	check(attached.SetViewState(id, "ui-key", "ui-value", error) &&
	      daemon.GetInfo(id, info) && AsString(info.view.Get("ui-key")) == "ui-value", "view state forwarded");
	check(attached.MarkAccessed(id, error) &&
	      daemon.GetInfo(id, info) && info.accessed != 0, "mark_accessed forwarded");

	// ... archive hides it from the attached list, restore brings it back ...
	check(attached.Archive(id, error) &&
	      daemon.GetInfo(id, info) && info.archived, "archive forwarded");
	bool hidden = true;
	for(const AgentSessionInfo& entry : attached.List(false))
		if(entry.id == id)
			hidden = false;
	check(hidden, "List(false) via the wire hides the archived session");
	check(attached.Restore(id, error) &&
	      daemon.GetInfo(id, info) && !info.archived, "restore forwarded");

	// The subscription relay proves the pump is alive before streaming depends on it: a change
	// made on the daemon surfaces as WhenChanged on the attached client.
	std::atomic<bool> relay_changed{false};
	attached.WhenChanged = [&](const String& changed_id) {
		if(changed_id == id)
			relay_changed.store(true);
	};
	daemon.SetProject(id, "relayed-change", info_error);
	int64 deadline = msecs() + 4000;
	while(msecs() < deadline && !relay_changed.load())
		Sleep(5);
	check(relay_changed.load(), "a daemon-side change surfaced as WhenChanged on the attached client");

	// Generation deltas cross too: a turn runs on the daemon and both deltas plus the terminal
	// event arrive at the attached client's WhenStream in order (the RelayStreamEvent hook).
	StreamEventLog remote_log;
	attached.WhenStream = [&](const AgentSessionStreamEvent& event) { remote_log.Add(event); };
	bool sent = attached.Send(id, "relay please", error);
	check(sent, "Send crossed the wire as send_message: " + error);
	bool ready = WaitForStreamState(attached, id, relay_provider, "ready");
	check(ready, "the daemon-side turn finished while the client watched remotely");
	// The terminal status can reach the client a hair before the last relayed event lands (it
	// rides its own RPC reply), so let the tail of the stream settle before scanning.
	bool got_ordered = false, got_complete = false;
	int64 settle = msecs() + 2000;
	while(msecs() < settle && !(got_ordered && got_complete)) {
		Sleep(10);
		auto events = remote_log.Snapshot();
		got_ordered = false;
		for(size_t i = 0; i + 1 < events.size(); i++)
			if(events[i].kind == AgentSessionStreamKind::TEXT_DELTA && events[i].text == "first-delta" &&
			   events[i + 1].kind == AgentSessionStreamKind::TEXT_DELTA && events[i + 1].text == "second-delta")
				got_ordered = true;
		got_complete = false;
		for(const AgentSessionStreamEvent& event : events)
			if(event.kind == AgentSessionStreamKind::COMPLETE && event.session_id == id)
				got_complete = true;
	}
	check(got_ordered, "both streamed deltas arrived at the attached client in order");
	check(got_complete, "the terminal COMPLETE event followed across the wire");

	// A transcript read back through the wire carries the full conversation snapshot.
	Conversation conversation;
	check(attached.GetConversation(id, conversation) &&
	      ConversationHasMessage(conversation, "assistant", "d2-relay final response"),
	      "transcript forwarded the completed conversation");

	// Shutdown isolation: the client leaving does not touch the owner's broker or catalog.
	attached.Shutdown();
	check(daemon.IsBrokerReady() && !attached.IsBrokerReady(),
	      "the attached client shut down without touching the daemon");
	daemon.Shutdown();
	check(!FileExists(socket_path), "the daemon released the socket path");
	check(FileExists(AppendFileName(root, "catalog.json")), "the daemon persisted its catalog");
	check(!FileExists(AppendFileName(root, "attached-unused.json")),
	      "the attached client still never wrote a catalog");

	if(had_old_sock)
		setenv("SWEAGENT_BROKER_SOCKET", ~old_sock, 1);
	else
		unsetenv("SWEAGENT_BROKER_SOCKET");
	DeleteFolderDeep(root);
	Cout() << (success ? "Task 56 PASSED (attach-mode runtime forwarding)\n" : "Task 56 FAILED\n");
	return success;
#endif
}

// Task 9 D3: the approval bridge. A tool call waiting on the daemon must surface on an
// attached client (raise pushed over the subscription AND visible by polling with the
// session id filled), the decision must cross the wire and unblock the worker, and a
// denial taken remotely must leave textually identical traces to the same denial taken
// embedded -- the design's "denial text parity" promise. The embedded baseline run comes
// first because it claims the shared socket before the host/attached pair starts.
static bool RunTest57()
{
#ifndef PLATFORM_LINUX
	Cout() << "Task 57 skipped: attach mode rides the POSIX socket transport.\n";
	return true;
#else
	Cout() << "========================================================\n";
	Cout() << "=== Task 57: Approval Relay (D3) ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(), "sweagent_d3_root");
	DeleteFolderDeep(root);
	if(!RealizeDirectory(root)) {
		Cerr() << "FAILED: cannot create test root\n";
		return false;
	}
	String ws = AppendFileName(root, "ws");
	RealizeDirectory(ws);
	String key_file = AppendFileName(root, "key.txt");
	SaveFile(key_file, "d3-test-key-not-a-secret\n");
	String socket_path = AppendFileName(root, "b.sock");

	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
		else
			Cout() << "  ok: " << name << "\n";
	};

	const char* prev_sock = getenv("SWEAGENT_BROKER_SOCKET");
	String old_sock;
	bool had_old_sock = false;
	if(prev_sock) {
		old_sock = prev_sock;
		had_old_sock = true;
	}
	setenv("SWEAGENT_BROKER_SOCKET", ~socket_path, 1);

	AgentConfig config;
	config.workspace_dir = ws;
	config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
	config.model_name = "test/d3-model";
	config.api_key = "${file:" + key_file + "}";

	// Per-conversation trace rows for the parity comparison: everything the shown messages
	// carry except their timestamps.
	auto ExtractRows = [](const Conversation& c) {
		Vector<String> rows;
		for(int mid : c.GetPath()) {
			const ConversationMessage& m = c.Get(mid);
			rows.Add(m.role + "|" + m.content + "|" + m.tool_log);
		}
		return rows;
	};
	auto RowsMatchSuffix = [](const Vector<String>& full, const Vector<String>& tail) {
		if(tail.GetCount() > full.GetCount())
			return false;
		int offset = full.GetCount() - tail.GetCount();
		for(int i = 0; i < tail.GetCount(); i++)
			if(full[offset + i] != tail[i])
				return false;
		return true;
	};
	auto WaitStatusAny = [](AgentSessionRuntime& rt, const String& id,
	                        const Vector<String>& wanted, int timeout_ms) {
		int64 end = msecs() + timeout_ms;
		while(msecs() < end) {
			AgentSessionInfo info;
			if(rt.GetInfo(id, info))
				for(const String& want : wanted)
					if(info.status == want)
						return info.status;
			Sleep(5);
		}
		return String();
	};

	// ---- Phase 1: the embedded baseline -- what a local denial leaves behind. ----
	ToolPolicyMockProvider baseline_provider;
	baseline_provider.script.Add(MakeToolCallResponse("deny-shell", "shell",
	                              "{\"command\":\"echo D3_DENIED > d3_denied.txt\"}"));
	baseline_provider.script.Add(MakeContentResponse("d3 deny done"));
	AgentSessionRuntime baseline(AppendFileName(root, "baseline.json"),
	                             [&](const AgentSessionInfo&) -> LlmProvider* { return &baseline_provider; },
	                             AgentSessionToolPolicy::APPROVED_TOOLS,
	                             AgentSessionTextStreamPolicy::NON_STREAMING);
	check(baseline.IsBrokerReady(), "baseline runtime bound the broker first");
	String base_id, error;
	check(baseline.Create("d3 baseline deny", config, base_id, error), "baseline created: " + error);
	check(baseline.Send(base_id, "run the echo", error), "baseline sent: " + error);
	AgentToolApproval base_approval;
	bool base_asked = false;
	int64 deadline = msecs() + 5000;
	while(msecs() < deadline && !base_asked) {
		base_asked = baseline.GetToolApproval(base_id, base_approval);
		if(!base_asked)
			Sleep(5);
	}
	check(base_asked && base_approval.request_id == "deny-shell" && base_approval.tool == "shell",
	      "the embedded baseline waits on the tool call");
	baseline.DecideToolApproval(base_id, base_approval.request_id, AgentToolDecision::DENY, error);
	String base_final = WaitStatusAny(baseline, base_id, Vector<String>() << "ready" << "error", 5000);
	check(!base_final.IsEmpty(), "the denied baseline turn settled: " + base_final);
	Conversation base_conv;
	baseline.GetConversation(base_id, base_conv);
	Vector<String> base_rows = ExtractRows(base_conv);
	check(!base_rows.IsEmpty(), "the baseline conversation has rows to compare");
	check(!FileExists(AppendFileName(ws, "d3_denied.txt")), "the denied command never ran");
	baseline.Shutdown(); // releases the socket path for the host/attached pair below

	// ---- Phase 2: host + attached client -- raise arrives pushed, decision crosses back. ----
	struct Capture {
		std::mutex mutex;
		String lines;
		void Add(const String& line) {
			std::lock_guard<std::mutex> lock(mutex);
			lines.Cat(line);
			lines.Cat("\n");
		}
		String Snapshot() {
			std::lock_guard<std::mutex> lock(mutex);
			return lines;
		}
	};
	Capture capture;
	ToolPolicyMockProvider host_provider;
	host_provider.script.Add(MakeToolCallResponse("d3-shell", "shell",
	                          "{\"command\":\"echo D3_OK > d3_marker.txt\"}"));
	host_provider.script.Add(MakeContentResponse("d3 approved done"));
	host_provider.script.Add(MakeToolCallResponse("deny-shell", "shell",
	                          "{\"command\":\"echo D3_DENIED > d3_denied.txt\"}"));
	host_provider.script.Add(MakeContentResponse("d3 deny done"));
	AgentSessionRuntime host(AppendFileName(root, "catalog.json"),
	                         [&](const AgentSessionInfo&) -> LlmProvider* { return &host_provider; },
	                         AgentSessionToolPolicy::APPROVED_TOOLS,
	                         AgentSessionTextStreamPolicy::NON_STREAMING);
	check(host.IsBrokerReady(), "host runtime bound the broker");
	host.SubscribeBrokerEvents([&capture](const String& line) { capture.Add(line); });

	std::atomic<bool> approval_raised{false};
	String raised_tool, raised_request;
	AgentSessionRuntime attached(AppendFileName(root, "attached-unused.json"), {},
	                            AgentSessionToolPolicy::APPROVED_TOOLS,
	                            AgentSessionTextStreamPolicy::NON_STREAMING,
	                            /*attach_remote=*/true);
	check(attached.IsRemote(), "client attached for the approval round trip");
	attached.WhenToolApproval = [&](const AgentToolApproval& approval) {
		raised_tool = approval.tool;
		raised_request = approval.request_id;
		approval_raised.store(true);
	};

	String id, info_error;
	check(attached.Create("d3 approvals", config, id, info_error), "Create landed on the host: " + info_error);
	check(attached.Send(id, "run the echo", info_error), "Send crossed the wire: " + info_error);
	deadline = msecs() + 5000;
	while(msecs() < deadline && !approval_raised.load())
		Sleep(5);
	check(approval_raised.load(), "the raised approval arrived at the client as an event");
	check(raised_tool == "shell" && raised_request == "d3-shell",
	      "the pushed request names the waiting call (" + raised_tool + "/" + raised_request + ")");
	AgentToolApproval polled;
	check(attached.GetToolApproval(id, polled) && polled.session_id == id &&
	      polled.request_id == "d3-shell" && polled.summary.Find("D3_OK") >= 0,
	      "polling fills the whole request, session id included");
	check(attached.DecideToolApproval(id, "d3-shell", AgentToolDecision::APPROVE_ONCE, info_error),
	      "the decision crossed the wire: " + info_error);
	String approved_final = WaitStatusAny(attached, id, Vector<String>() << "ready" << "error", 5000);
	check(approved_final == "ready", "the approved turn finished on the daemon: " + approved_final);
	check(FileExists(AppendFileName(ws, "d3_marker.txt")), "the approved command ran on the daemon");
	Conversation approved_conv;
	check(attached.GetConversation(id, approved_conv) &&
	      ConversationHasMessage(approved_conv, "assistant", "d3 approved done"),
	      "the transcript carries the completed turn");

	// ---- Phase 3: a denial through the wire, textually identical to the embedded one. ----
	approval_raised.store(false);
	check(attached.Send(id, "run the echo", info_error), "second Send crossed the wire: " + info_error);
	deadline = msecs() + 5000;
	while(msecs() < deadline && !approval_raised.load())
		Sleep(5);
	check(approval_raised.load() && raised_request == "deny-shell",
	      "the second tool call waited too (" + raised_request + ")");
	check(attached.DecideToolApproval(id, "deny-shell", AgentToolDecision::DENY, info_error),
	      "the denial crossed the wire: " + info_error);
	String denied_final = WaitStatusAny(attached, id, Vector<String>() << "ready" << "error", 5000);
	check(!denied_final.IsEmpty(), "the denied-through-the-wire turn settled: " + denied_final);
	Conversation denied_conv;
	attached.GetConversation(id, denied_conv);
	Vector<String> denied_rows = ExtractRows(denied_conv);
	// The attached conversation carries the earlier approved turn too; the baseline's rows must
	// appear verbatim as its tail -- that equality IS the text parity.
	check(RowsMatchSuffix(denied_rows, base_rows),
	      "the denial traces are textually identical across the wire boundary");
	check(!FileExists(AppendFileName(ws, "d3_denied.txt")), "the remote-denied command never ran");

	String pushed = capture.Snapshot();
	check(pushed.Find("\"event\":\"approval\"") >= 0 && pushed.Find("\"phase\":\"raised\"") >= 0 &&
	      pushed.Find("\"request_id\":\"d3-shell\"") >= 0,
	      "subscribers saw the raised approval with its payload");
	check(pushed.Find("\"phase\":\"resolved\"") >= 0 && pushed.Find("\"decision\":1") >= 0,
	      "subscribers saw the resolution carrying the decision");

	attached.Shutdown();
	host.Shutdown();
	check(!FileExists(socket_path), "shutdown released the socket path");

	if(had_old_sock)
		setenv("SWEAGENT_BROKER_SOCKET", ~old_sock, 1);
	else
		unsetenv("SWEAGENT_BROKER_SOCKET");
	DeleteFolderDeep(root);
	Cout() << (success ? "Task 57 PASSED (approval relay over the attach protocol)\n" : "Task 57 FAILED\n");
	return success;
#endif
}

static bool RunTest58()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 58: Context Board Core (task 11 B1)            ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(), "sweagent_board_root");
	DeleteFolderDeep(root);
	if(!RealizeDirectory(root)) {
		Cerr() << "FAILED: cannot create test root\n";
		return false;
	}

	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
		else
			Cout() << "  ok: " << name << "\n";
	};

	// One fake clock drives everything: expiry and staleness stay deterministic.
	int64 now = 1000;
	ContextBoard board(root);
	board.SetClock([&]() { return now; });

	check(ContextBoard::NormalizeArea("./src//a.txt") == "src/a.txt", "normalize collapses dots and slashes");
	check(ContextBoard::NormalizeArea("docs\\note.md") == "docs/note.md", "normalize folds backslashes");

	String error;
	// Touch lists are passed by value; build them as prvalues so the move path runs.
	auto notes_touch   = [] { Vector<String> t; t.Add("notes.md:1-20"); return t; };
	auto empty_touch   = [] { return Vector<String>(); };

	// First write claim proceeds -- nobody holds the area yet.
	ContextBoard::Verdict v =
		board.AnnounceWrite("alice", "docs/notes", notes_touch(), 0.9, 60, error);
	check(v.kind == ContextBoard::VerdictKind::PROCEED && error.IsEmpty(),
	      "the first writer proceeds: " + error);

	Vector<BoardMessage> journal = board.Journal();
	check(journal.GetCount() == 1 && journal[0].kind == "predict" && journal[0].agent == "alice",
	      "the predict line landed in the journal with its publisher");

	// A foreign write on the same area yields to alice (oldest-line-wins).
	v = board.AnnounceWrite("bob", "docs/notes", empty_touch(), 0.5, 60, error);
	check(v.kind == ContextBoard::VerdictKind::YIELD && v.holder == "alice",
	      "the second writer yields to the oldest holder: " + v.holder);
	journal = board.Journal();
	check(journal.GetCount() == 3 && journal[2].kind == "abandon" && journal[2].agent == "bob",
	      "the yielded attempt settles itself with an abandon line");
	v = board.Consult("alice", "docs/notes", "write", error);
	check(v.kind == ContextBoard::VerdictKind::PROCEED, "alice still holds after bob yielded");

	// Overlap by prefix: carol yields to an ancestor claim too.
	v = board.AnnounceWrite("carol", "docs", empty_touch(), 0.5, 60, error);
	check(v.kind == ContextBoard::VerdictKind::YIELD && v.holder == "alice",
	      "a write over an ancestor area still yields");

	// Reads never fence: carol may read while alice writes.
	bool ok_read = board.AnnounceRead("carol", "docs/notes", empty_touch(), 0.4, 30, error);
	check(ok_read && error.IsEmpty(), "read announcements always append");
	v = board.Consult("carol", "docs/notes", "read", error);
	check(v.kind == ContextBoard::VerdictKind::PROCEED && v.contended, "reads proceed but report contention");

	// Disjoint areas do not collide.
	v = board.AnnounceWrite("dave", "src/main.cpp", empty_touch(), 0.5, 60, error);
	check(v.kind == ContextBoard::VerdictKind::PROCEED, "disjoint areas proceed side by side");

	// Silence kills a claim: past the TTL without heartbeats, bob walks in.
	now += 120; // everyone announced with ttl=60 and never renewed
	v = board.Consult("bob", "docs/notes", "write", error);
	check(v.kind == ContextBoard::VerdictKind::PROCEED, "an expired claim stops fencing");

	// Renewal keeps a claim alive past its original window.
	v = board.AnnounceWrite("erin", "lib/util", empty_touch(), 0.5, 10, error);
	check(v.kind == ContextBoard::VerdictKind::PROCEED, "erin takes the untouched area");
	now += 5;
	check(board.Renew("erin", "lib/util", 10, error), "the heartbeat appends cleanly");
	now += 5; // ten seconds into a 10s claim, but five past the heartbeat
	v = board.Consult("frank", "lib/util", "write", error);
	check(v.kind == ContextBoard::VerdictKind::YIELD && v.holder == "erin",
	      "a renewed claim keeps fencing");
	now += 11; // silence past ttl from the last heartbeat
	v = board.Consult("frank", "lib/util", "write", error);
	check(v.kind == ContextBoard::VerdictKind::PROCEED, "unrenewed claims die at their ttl");

	// Release reopens the area and advances its fencing epoch.
	int epoch_before = board.AreaEpoch("docs/notes");
	check(board.Release("alice", "docs/notes", true, error), "the commit release appends cleanly");
	check(board.AreaEpoch("docs/notes") == epoch_before + 1, "a commit release bumps the area epoch");
	v = board.Consult("bob", "docs/notes", "write", error);
	check(v.kind == ContextBoard::VerdictKind::PROCEED, "released areas take new claims");
	check(!board.TokenFresh("docs/notes", epoch_before), "the stale fencing token is rejected");
	check(board.TokenFresh("docs/notes", epoch_before + 1), "the current token stays fresh");

	// Pruning: settled exchanges older than the cut go; live ones stay however old.
	BoardMessage gm;
	gm.kind = "predict"; gm.agent = "grace"; gm.area = "legacy/thing"; gm.op = "write"; gm.ttl = 30;
	gm.created = now - 500;
	check(board.Append(gm, error), "grace's ancient claim appends");
	gm.kind = "commit_ok"; gm.created = now - 490;
	check(board.Append(gm, error), "grace's ancient release appends");
	BoardMessage zm;
	zm.kind = "predict"; zm.agent = "zoe"; zm.area = "fresh/area"; zm.op = "write"; zm.ttl = 600;
	zm.created = now - 400;
	check(board.Append(zm, error), "zoe's ancient-but-live claim appends");

	now++; // the cut is strict (terminal.created < before): step past alice's release stamp
	int n_before = board.Journal().GetCount();
	int removed = board.Prune(now, error);
	// Settled before the cut: alice, bob's yielded attempt, carol's yielded write
	// attempt and grace's ancient one -- two lines per exchange, eight between them.
	check(removed == 8 && error.IsEmpty(), "pruning dropped exactly the settled exchanges: " + Format("%d", removed));
	Vector<BoardMessage> after = board.Journal();
	check(after.GetCount() == n_before - 8, "the journal shrank by the removed count");
	bool interleaved_kept = false;
	for(const BoardMessage& m : after)
		if(m.agent == "dave" || m.agent == "erin")
			interleaved_kept = true;
	check(interleaved_kept, "foreign live lines interleaved with pruned ones stayed");
	bool zoe_still_there = false;
	for(const BoardMessage& m : after)
		if(m.agent == "zoe")
			zoe_still_there = true;
	check(zoe_still_there, "the live ancient claim survived pruning");
	v = board.Consult("mallory", "fresh/area", "write", error);
	check(v.kind == ContextBoard::VerdictKind::YIELD && v.holder == "zoe",
	      "zoe's claim replays intact after pruning");

	// Junk lines are skipped, never fatal.
	String jp = AppendFileName(AppendFileName(root, ".sweagent-board"), "board.jsonl");
	String txt = LoadFile(jp);
	SaveFile(jp, txt + "this is not json {{{\n");
	check(board.Journal().GetCount() == after.GetCount(), "a junk line is skipped on replay");
	v = board.Consult("nellie", "docs/notes", "write", error);
	check(v.kind == ContextBoard::VerdictKind::PROCEED, "the board keeps working after junk input");

	// B2: line-range areas and the touched-lines ledger, on their own journal.
	String rroot = AppendFileName(root, "ranges");
	RealizeDirectory(rroot);
	ContextBoard ranges(rroot);
	int64 rnow = 5000;
	ranges.SetClock([&]() { return rnow; });
	v = ranges.AnnounceWrite("writer", "notes.md:L10-L40", Vector<String>(), 0.5, 120, error);
	check(v.kind == ContextBoard::VerdictKind::PROCEED && error.IsEmpty(),
	      "a line-range claim proceeds when nothing overlaps");
	Vector<String> touched;
	touched.Add("L12");
	touched.Add("L13");
	check(ranges.RepublishTouch("writer", "notes.md:L10-L40", pick(touched), 120, error),
	      "the touched-lines ledger republishes cleanly");
	v = ranges.Consult("challenger", "notes.md:L15-L25", "write", error);
	check(v.kind == ContextBoard::VerdictKind::YIELD && v.holder == "writer" &&
	      v.holder_touch.GetCount() == 2,
	      "an intersecting window yields and carries the published lines");
	v = ranges.Consult("challenger2", "notes.md:L50-L60", "write", error);
	check(v.kind == ContextBoard::VerdictKind::PROCEED, "a disjoint window proceeds");
	v = ranges.AnnounceWrite("memo_writer", "memo.md", Vector<String>(), 0.5, 120, error);
	check(v.kind == ContextBoard::VerdictKind::PROCEED, "a whole-file claim proceeds");
	v = ranges.Consult("window_reader", "memo.md:L3", "write", error);
	check(v.kind == ContextBoard::VerdictKind::YIELD, "a whole-file claim covers windows inside it");
	v = ranges.Consult("other_file", "other.md:L3", "write", error);
	check(v.kind == ContextBoard::VerdictKind::PROCEED, "ranges in different files never collide");
	v = ranges.Consult("sloppy", "notes.md:L40-L10", "write", error);
	check(v.kind == ContextBoard::VerdictKind::YIELD, "reversed bounds are normalized, still a hit");

	DeleteFolderDeep(root);
	Cout() << (success ? "Task 58 PASSED (context board core + B2 ranges/ledger)\n" : "Task 58 FAILED\n");
	return success;
}

static bool RunTest59()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 59: Board-gated approvals (task 11 B2)         ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(), "sweagent_board_gate_" + SessionStore::GenerateId());
	String workspace = AppendFileName(root, "workspace");
	String plans = AppendFileName(root, "plans");
	String catalog = AppendFileName(root, "sessions.json");
	RealizeDirectory(workspace);
	RealizeDirectory(plans);
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
		else
			Cout() << "  ok: " << name << "\n";
	};

	// The gate is opt-in and hermetic: enforcement flag on, plans root pinned to this test.
	SetEnv("SWEAGENT_BOARD_ENFORCE", "1");
	SweMemoryStore::SetRootOverride(plans);
	struct EnvGuard {
		~EnvGuard() {
			SetEnv("SWEAGENT_BOARD_ENFORCE", "");
			SweMemoryStore::SetRootOverride(String());
		}
	} guard;

	const String shared_area = ContextBoard::NormalizeArea(AppendFileName(workspace, "shared.txt"));
	AgentConfig config;
	config.workspace_dir = workspace;
	config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
	config.model_name = "test/board-gate";
	config.max_steps = 4;
	ArrayMap<String, ToolPolicyMockProvider> providers;
	for(const char *name : { "Holder", "Challenger", "Uncontested" })
		providers.Add(name);
	providers.Get("Holder").script.Add(MakeToolCallResponse("hold-1", "file_write",
		"{\"path\":\"shared.txt\",\"content\":\"holder version\"}"));
	providers.Get("Holder").script.Add(MakeContentResponse("holder done"));
	providers.Get("Challenger").script.Add(MakeToolCallResponse("chal-1", "file_write",
		"{\"path\":\"shared.txt\",\"content\":\"challenger stomp\"}"));
	providers.Get("Challenger").script.Add(MakeContentResponse("challenger stands down"));
	providers.Get("Uncontested").script.Add(MakeToolCallResponse("free-1", "file_write",
		"{\"path\":\"other.txt\",\"content\":\"quiet lane\"}"));
	providers.Get("Uncontested").script.Add(MakeContentResponse("uncontested done"));

	String error;
	String holder, challenger, free_id;
	std::atomic<int> raises{0};
	{
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo& info) -> LlmProvider* {
			return &providers.Get(info.name);
		}, AgentSessionToolPolicy::APPROVED_TOOLS);
		runtime.WhenToolApproval = [&](const AgentToolApproval&) { raises.fetch_add(1); };

		// 1. The holder's own uncontested write asks normally -- and announces its claim.
		check(runtime.Create("Holder", config, holder, error), "the holder session is created");
		AgentToolApproval approval;
		check(runtime.Send(holder, "write it", error) && WaitForToolApproval(runtime, holder, approval),
		      "an uncontested write waits for the human gate");
		check(approval.tool == "file_write" && approval.summary == "shared.txt",
		      "the gate request names the file tool");
		ContextBoard journal_board(plans);
		Vector<BoardMessage> jb = journal_board.Journal();
		check(jb.GetCount() >= 1 && jb[0].kind == "predict" && jb[0].area == shared_area &&
		      jb[0].agent == holder,
		      "the gate announced the holder's claim before the popup");

		// 2. A challenger hitting the same area is auto-denied: no popup, verdict in the transcript.
		check(runtime.Create("Challenger", config, challenger, error), "the challenger session is created");
		int raises_before = raises.load();
		check(runtime.Send(challenger, "stomp it", error), "the challenger sends");
		check(WaitForRuntimeReady(runtime, challenger, providers.Get("Challenger"), 2),
		      "the denied turn completes without ever waiting");
		check(raises.load() == raises_before, "the auto-denial raised no approval request");
		String observation = LastToolObservation(runtime, challenger);
		check(observation.StartsWith(Agent::DENIED_OBSERVATION),
		      "the denial keeps the DENIED_OBSERVATION parity prefix");
		check(observation.Find(holder) >= 0 && observation.Find("shared.txt") >= 0 &&
		      observation.Find("context board") >= 0,
		      "the verdict text names holder, area and the board");
		check(!FileExists(AppendFileName(workspace, "shared.txt")), "the contested write never ran");
		jb = journal_board.Journal();
		bool settled = false;
		for(const BoardMessage& m : jb)
			if(m.kind == "abandon" && m.agent == challenger)
				settled = true;
		check(settled, "the yielded attempt settled itself on the journal");

		// 3. Approving the holder lands the write; the fence lifts with the release-free expiry.
		check(runtime.DecideToolApproval(holder, "hold-1", AgentToolDecision::APPROVE_ONCE, error) &&
		      WaitForRuntimeReady(runtime, holder, providers.Get("Holder"), 2) &&
		      FileExists(AppendFileName(workspace, "shared.txt")),
		      "the approved holder write runs");

		// 4. Uncontested areas keep the normal human flow -- conflicts only auto-deny.
		check(runtime.Create("Uncontested", config, free_id, error), "the third session is created");
		int before_free = raises.load();
		check(runtime.Send(free_id, "write yours", error) && WaitForToolApproval(runtime, free_id, approval),
		      "an uncontested write still pops the gate");
		// The approval becomes observable before the WhenToolApproval callback fires
		// (publish-then-notify ordering), so give the counter a bounded moment to land.
		for(int settle = 0; settle < 100 && raises.load() < before_free + 1; settle++)
			Sleep(5);
		check(raises.load() == before_free + 1 && approval.summary == "other.txt",
		      "only the contested call skipped the popup");
		check(runtime.DecideToolApproval(free_id, approval.request_id, AgentToolDecision::APPROVE_ONCE,
		                                 error) &&
		      WaitForRuntimeReady(runtime, free_id, providers.Get("Uncontested"), 2),
		      "the uncontested write is approved and runs");
		check(FileExists(AppendFileName(workspace, "other.txt")), "its file landed");
		runtime.Shutdown();
	}

	DeleteFolderDeep(root);
	Cout() << (success ? "Task 59 PASSED (board-gated approvals)\n" : "Task 59 FAILED\n");
	return success;
}

// Task 60: swarm orchestration O1 -- transport semantics, stamping and the assignment loop.
static bool RunTest60()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 60: Swarm orchestrator (task 10 O1)             ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(),
	                             "sweagent_swarm_test_" + SessionStore::GenerateId());
	String workspace = AppendFileName(root, "workspace");
	RealizeDirectory(workspace);
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
		else
			Cout() << "  ok: " << name << "\n";
	};

	// Mock providers keyed by worker name; each script is pure content turns (no tool
	// calls), long enough for every run below to share the map without exhaustion.
	ArrayMap<String, ToolPolicyMockProvider> providers;
	for(const char *name : { "w-alpha", "w-beta" }) {
		providers.Add(name);
		for(int i = 0; i < 12; i++)
			providers.Get(name).script.Add(MakeContentResponse(Format("ack %d", i)));
	}
	auto factory = [&](const AgentSessionInfo& info) -> LlmProvider* {
		return &providers.Get(info.name);
	};

	// Part 1: the thread transport on its own -- spawn, brief, broadcast, refusals.
	{
		AgentConfig base;
		base.workspace_dir = workspace;
		base.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
		base.model_name = "test/swarm";
		ThreadWorkerTransport tp(AppendFileName(root, "direct.json"), pick(base), factory);
		// Flattened capture: SwarmMessage is move-only (staged Vector guest gate).
		int deliveries = 0;
		String last_from, last_tag;
		tp.WhenDelivered = [&](const SwarmMessage& m) {
			deliveries++;
			last_from = m.from;
			last_tag = m.tags.IsEmpty() ? String() : m.tags[0];
		};

		SwarmWorkerSpec alpha;
		alpha.name = "w-alpha";
		alpha.brief = "You are alpha. Acknowledge.";
		alpha.workspace_dir = workspace;
		String error;
		check(tp.Spawn(alpha, error), "the alpha worker spawns in thread mode");
		check(error.IsEmpty(), "a clean spawn carries no error");
		check(tp.WaitReady("w-alpha", 15000), "its brief turn completes back to ready");

		SwarmWorkerSpec beta = alpha;
		beta.name = "w-beta";
		beta.brief = "You are beta. Acknowledge.";
		check(tp.Spawn(beta, error), "the beta worker spawns alongside");
		check(!tp.Spawn(alpha, error) && error.Find("already exists") >= 0,
		      "a duplicate worker name is refused");
		check(tp.WorkerStatus("ghost").IsEmpty(), "an unknown worker has no status");

		SwarmPush unknown_push;
		unknown_push.to = "ghost";
		unknown_push.body = "nobody home";
		check(!tp.Push(unknown_push, error), "pushing an unknown worker fails loudly");

		deliveries = 0;
		SwarmPush ping;
		ping.to = "*";
		ping.tags.Add("ping");
		ping.body = "I am w-alpha pretending to be the sender"; // spoof bait in the CONTENT
		check(tp.Push(ping, error), "the broadcast delivers to every worker");
		check(deliveries == 1 && last_from == "thread-swarm",
		      "the delivery stamps the transport identity as from");
		check(last_tag == "ping", "routing tags survive the stamping untouched");
		check(tp.WaitReady("w-beta", 15000), "both workers finish their broadcasts");
		tp.StopAll();
	}

	// Part 2A: assignment order follows urgency, deliveries account exactly.
	SwarmOrchestrator orch;
	orch.provider_factory = factory;
	Vector<SwarmAssignment> seen_assignments;
	orch.WhenAssigned = [&](const SwarmAssignment& a) { seen_assignments.Add(a); };
	{
		SwarmConfig cfg;
		cfg.goal = "swallow the test goal";
		cfg.workspace_dir = workspace;
		cfg.transport = "thread";
		cfg.budget.max_run_seconds = 30;
		SwarmWorkerSpec w;
		w.name = "w-alpha";
		w.brief = "Acknowledge your role.";
		w.workspace_dir = workspace;
		cfg.workers.Add(w);
		SwarmWorkItem lower;
		lower.seq = 7;
		lower.title = "lower priority work";
		lower.urgency = 3;
		cfg.inline_items.Add(lower);
		SwarmWorkItem higher;
		higher.seq = 2;
		higher.title = "higher priority work";
		higher.urgency = 1;
		cfg.inline_items.Add(higher);
		SwarmResult res = orch.Run(cfg, Function<bool()>());
		check(res.success && res.status == "completed", "the single-worker run completes");
		check(res.assignments.GetCount() == 2 && res.assignments[0].delivered &&
		      res.assignments[1].delivered, "both items report delivered");
		check(res.assignments[0].seq == 2 && res.assignments[1].seq == 7,
		      "highest urgency is assigned first regardless of feed order");
		check(res.pushes_sent == 3, "the accounting counts brief plus two assignments");
		check(seen_assignments.GetCount() >= 2, "every assignment raised its event");
	}

	// Part 2B: the worker cap refuses extras loudly instead of dropping them.
	{
		SwarmConfig cfg;
		cfg.workspace_dir = workspace;
		cfg.transport = "thread";
		cfg.budget.max_workers = 1;
		cfg.budget.max_run_seconds = 30;
		SwarmWorkerSpec w1;
		w1.name = "w-alpha";
		w1.brief = "Acknowledge.";
		w1.workspace_dir = workspace;
		SwarmWorkerSpec w2;
		w2.name = "w-beta";
		w2.brief = "Acknowledge.";
		w2.workspace_dir = workspace;
		cfg.workers.Add(w1);
		cfg.workers.Add(w2);
		SwarmWorkItem item;
		item.seq = 1;
		item.title = "only item";
		cfg.inline_items.Add(item);
		SwarmResult res = orch.Run(cfg, Function<bool()>());
		bool refused = false;
		bool assigned = false;
		for(int i = 0; i < res.assignments.GetCount(); i++) {
			if(res.assignments[i].refusal && res.assignments[i].reason.Find("cap") >= 0)
				refused = true;
			if(!res.assignments[i].refusal && res.assignments[i].delivered)
				assigned = true;
		}
		check(refused, "the second worker is refused at the cap");
		check(assigned && res.status == "completed", "the fit worker still does the work");
	}

	// Part 2C: cancellation stops the loop before anything is assigned.
	{
		SwarmConfig cfg;
		cfg.workspace_dir = workspace;
		cfg.transport = "thread";
		cfg.budget.max_run_seconds = 30;
		SwarmWorkerSpec w;
		w.name = "w-alpha";
		w.brief = "Acknowledge.";
		w.workspace_dir = workspace;
		cfg.workers.Add(w);
		SwarmWorkItem item;
		item.seq = 5;
		item.title = "never assigned";
		cfg.inline_items.Add(item);
		SwarmResult res = orch.Run(cfg, [] { return true; });
		check(res.status == "cancelled", "an immediate cancel yields the cancelled status");
		check(!res.success, "a cancelled run is not a success");
	}

	// Part 2D: an unreachable Plans project surfaces as an error, not silence.
	{
		SwarmConfig cfg;
		cfg.workspace_dir = workspace;
		cfg.transport = "thread";
		cfg.plans_project = "NoSuch/Repo";
		SwarmResult res = orch.Run(cfg, Function<bool()>());
		check(res.status == "error" && res.note.Find("not found") >= 0,
		      "a missing Plans project reports itself");
	}

	// Part 2E: a zero-second budget exhausts before the first assignment.
	{
		SwarmConfig cfg;
		cfg.workspace_dir = workspace;
		cfg.transport = "thread";
		cfg.budget.max_run_seconds = 0;
		SwarmWorkerSpec w;
		w.name = "w-alpha";
		w.brief = "Acknowledge.";
		w.workspace_dir = workspace;
		cfg.workers.Add(w);
		SwarmWorkItem item;
		item.seq = 9;
		item.title = "too late";
		cfg.inline_items.Add(item);
		SwarmResult res = orch.Run(cfg, Function<bool()>());
		check(res.status == "budget-exhausted", "the wall ceiling halts the loop");
		check(res.assignments.IsEmpty(), "nothing is assigned after the ceiling hits");
	}

	DeleteFolderDeep(root);
	Cout() << (success ? "Task 60 PASSED (swarm orchestrator O1)\n" : "Task 60 FAILED\n");
	return success;
}

static bool RunTest61()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 61: swarm mailbox semantics (task 10 O2a)       ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(),
	                             "sweagent_swarm_mail_test_" + SessionStore::GenerateId());
	String workspace = AppendFileName(root, "workspace");
	RealizeDirectory(workspace);
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
		else
			Cout() << "  ok: " << name << "\n";
	};

	ArrayMap<String, ToolPolicyMockProvider> providers;
	for(const char *name : { "w-alpha", "w-beta" }) {
		providers.Add(name);
		for(int i = 0; i < 12; i++)
			providers.Get(name).script.Add(MakeContentResponse(Format("ack %d", i)));
	}
	auto factory = [&](const AgentSessionInfo& info) -> LlmProvider* {
		return &providers.Get(info.name);
	};

	SwarmOrchestrator orch;
	orch.provider_factory = factory;

	// Part 1: a message to an unknown worker surfaces as undeliverable -- loudly,
	// with the event fired and the result carrying it. Never silently dropped.
	{
		Vector<SwarmUndeliverable> drops;
		orch.WhenUndeliverable = [&](const SwarmUndeliverable& u) {
			// Field-wise: the Vector members make elementwise copy illegal.
			SwarmUndeliverable copy;
			copy.to = u.to;
			copy.tags = clone(u.tags);
			copy.body = u.body;
			copy.reason = u.reason;
			copy.attempts = u.attempts;
			copy.queued_at = u.queued_at;
			drops.Add(pick(copy));
		};
		SwarmConfig cfg;
		cfg.workspace_dir = workspace;
		cfg.transport = "thread";
		cfg.budget.max_run_seconds = 30;
		SwarmWorkerSpec w;
		w.name = "w-alpha";
		w.brief = "Acknowledge.";
		w.workspace_dir = workspace;
		cfg.workers.Add(w);
		SwarmWorkItem item;
		item.seq = 1;
		item.title = "the only item";
		cfg.inline_items.Add(item);
		SwarmPush nudge;
		nudge.to = "ghost";
		nudge.tags.Add("nudge");
		nudge.body = "reach nobody";
		cfg.mail_pushes.Add(pick(nudge));
		SwarmResult res = orch.Run(cfg, Function<bool()>());
		check(res.status == "completed" && res.success, "the run itself still completes");
		check(res.undeliverable.GetCount() == 1 &&
		      res.undeliverable[0].to == "ghost",
		      "the unknown-worker message lands in the undeliverable list");
		check(!res.undeliverable.IsEmpty() &&
		      res.undeliverable[0].reason.Find("unknown worker") >= 0,
		      "its reason names the missing worker");
		check(!res.undeliverable.IsEmpty() && res.undeliverable[0].body == "reach nobody",
		      "the payload is preserved for forensics");
		check(drops.GetCount() == 1, "WhenUndeliverable fired once");
		check(res.pushes_sent == 2, "brief plus assignment counted; the drop adds nothing");
		check(res.pushes_queued == 0, "nothing needed a mailbox retry when all else landed");
		check(res.note.Find("mailbox:") >= 0, "the note accounts for the mailbox trail");
	}

	// Part 2: mailbox messages that CAN land do land during the run, on top of the
	// assignment accounting; a broadcast reaches every worker without dropping.
	{
		SwarmConfig cfg;
		cfg.workspace_dir = workspace;
		cfg.transport = "thread";
		cfg.budget.max_run_seconds = 30;
		SwarmWorkerSpec w;
		w.name = "w-alpha";
		w.brief = "Acknowledge.";
		w.workspace_dir = workspace;
		cfg.workers.Add(w);
		SwarmWorkItem item;
		item.seq = 3;
		item.title = "assigned work";
		cfg.inline_items.Add(item);
		SwarmPush steer;
		steer.to = "w-alpha";
		steer.tags.Add("supervisor");
		steer.body = "focus on tests first";
		cfg.mail_pushes.Add(pick(steer));
		SwarmPush shout;
		shout.to = "*";
		shout.tags.Add("broadcast");
		shout.body = "status report at end of turn";
		cfg.mail_pushes.Add(pick(shout));
		SwarmResult res = orch.Run(cfg, Function<bool()>());
		check(res.status == "completed", "the mixed mailbox run completes");
		check(res.undeliverable.IsEmpty(), "every mailbox message landed");
		check(res.pushes_sent == 4, "brief + assignment + steer + broadcast all counted");
	}

	// Part 3: a nudge-only run (no work items at all) still delivers its mailboxes.
	{
		SwarmConfig cfg;
		cfg.workspace_dir = workspace;
		cfg.transport = "thread";
		cfg.budget.max_run_seconds = 30;
		SwarmWorkerSpec w;
		w.name = "w-beta";
		w.brief = "Acknowledge.";
		w.workspace_dir = workspace;
		cfg.workers.Add(w);
		SwarmPush reminder;
		reminder.to = "w-beta";
		reminder.tags.Add("cron-nudge");
		reminder.body = "check your areas";
		cfg.mail_pushes.Add(pick(reminder));
		SwarmResult res = orch.Run(cfg, Function<bool()>());
		check(res.status == "completed" && res.note.Find("no work items") >= 0,
		      "the itemless run reports itself as such");
		check(res.pushes_sent == 2, "brief plus the nudge both delivered");
		check(res.undeliverable.IsEmpty(), "the nudge reached its worker");
	}

	DeleteFolderDeep(root);
	Cout() << (success ? "Task 61 PASSED (swarm mailbox O2a)\n" : "Task 61 FAILED\n");
	return success;
}

static bool RunTest62()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 62: board agent tools (task 10 O2b)             ===\n";
	Cout() << "========================================================\n";
	String saved_root = GetEnv("SWEAGENT_PLANS_ROOT");
	String root = AppendFileName(GetTempPath(),
	                             "sweagent_boardtool_test_" + SessionStore::GenerateId());
	SetEnv("SWEAGENT_PLANS_ROOT", root);
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
		else
			Cout() << "  ok: " << name << "\n";
	};
	auto args_of = [](const char *key, const char *value) {
		ValueMap m;
		m.Add(String(key), Value(String(value)));
		return m;
	};
	auto with_extra = [](ValueMap base, const char *key, const char *value) {
		base.Add(String(key), Value(String(value)));
		return base;
	};

	BoardConsultTool consult;
	BoardClaimTool claim;
	BoardReleaseTool release;
	consult.session_ctx.session_id = "consultant";
	claim.session_ctx.session_id = "worker-alpha";
	release.session_ctx.session_id = "worker-alpha";

	// Fresh board: nothing held anywhere.
	{
		Value out = consult.Execute(args_of("area", "src/main.cpp"), "");
		String s = AsString(out);
		check(s.Find("PROCEED") >= 0 && s.Find("No live claims") >= 0,
		      "a fresh area consults clean");
	}

	// Alpha claims; beta's write-view yields naming the holder; beta's own claim
	// settles itself.
	{
		Value out = claim.Execute(with_extra(args_of("area", "src/main.cpp"), "ttl", "120"), "");
		String s = AsString(out);
		check(s.Find("PROCEED") >= 0 && s.Find("you hold 'src/main.cpp'") >= 0,
		      "the first claim proceeds and names the held area");
		check(s.Find("fencing epoch") >= 0, "the claim carries the fencing epoch to re-check later");

		BoardConsultTool beta_view;
		beta_view.session_ctx.session_id = "worker-beta";
		Value vout = beta_view.Execute(
			with_extra(args_of("area", "src/main.cpp"), "op", "write"), "");
		String v = AsString(vout);
		check(v.Find("YIELD") >= 0 && v.Find("worker-alpha") >= 0,
		      "a foreign write-view yields and names the holder");

		BoardClaimTool beta_claim;
		beta_claim.session_ctx.session_id = "worker-beta";
		Value bout = beta_claim.Execute(args_of("area", "src/main.cpp"), "");
		check(AsString(bout).Find("YIELD") >= 0, "beta's competing claim yields too");
	}

	// The yielded attempt leaves no lingering fence: alpha still holds after it.
	{
		BoardConsultTool beta_view;
		beta_view.session_ctx.session_id = "worker-beta";
		Value vout = beta_view.Execute(args_of("area", "src/main.cpp"), "");
		check(AsString(vout).Find("Contended") >= 0 || AsString(vout).Find("PROCEED") >= 0,
		      "reads never fence -- beta still sees a contended-but-proceeding view");
	}

	// Alpha commits; the area frees for the next writer. Touch lines ride the ledger.
	{
		Value rout = release.Execute(args_of("area", "src/main.cpp"), "");
		check(AsString(rout).Find("commit_ok") >= 0, "the release settles as commit_ok");

		BoardClaimTool gamma;
		gamma.session_ctx.session_id = "worker-gamma";
		Value gout = gamma.Execute(
			with_extra(with_extra(args_of("area", "docs/readme.md"), "touch", "docs/readme.md:L1-L9"),
			           "ttl", "60"),
			"");
		check(AsString(gout).Find("PROCEED") >= 0, "a released area is claimable by the next writer");

		BoardConsultTool beta_view;
		beta_view.session_ctx.session_id = "worker-beta";
		Value vout = beta_view.Execute(
			with_extra(args_of("area", "docs/readme.md"), "op", "write"), "");
		String v = AsString(vout);
		check(v.Find("YIELD") >= 0 && v.Find("docs/readme.md:L1-L9") >= 0,
		      "the consulted view shows the holder's published touch lines");

		ValueMap abandon_args;
		abandon_args.Add("area", Value(String("docs/readme.md")));
		abandon_args.Add("outcome", Value(String("abandon")));
		release.session_ctx.session_id = "worker-gamma";
		Value ab = release.Execute(abandon_args, "");
		check(AsString(ab).Find("abandon") >= 0, "an abandon settlement reads as untouched");
	}

	// Identity discipline: no session id and no explicit agent -> a loud error.
	{
		BoardClaimTool anon;
		Value out = anon.Execute(args_of("area", "anywhere"), "");
		check(AsString(out).Find("Error") >= 0 && AsString(out).Find("identity") >= 0,
		      "an unidentifiable caller is refused loudly");
	}

	// The journal really exists under the Plans root and prunes cleanly.
	{
		String journal = AppendFileName(AppendFileName(root, ".sweagent-board"), "board.jsonl");
		check(FileExists(journal), "the board journal landed under the Plans root");
		ContextBoard board(root);
		Vector<BoardMessage> journal_lines = board.Journal();
		check(journal_lines.GetCount() >= 5, "every exchange appended its lines");
		String prune_error;
		int pruned = board.Prune(board.Now() + 10, prune_error);
		check(prune_error.IsEmpty() && pruned == journal_lines.GetCount(),
		      "a future prune drops the whole settled journal");
	}

	if(saved_root.IsEmpty())
		SetEnv("SWEAGENT_PLANS_ROOT", "");
	else
		SetEnv("SWEAGENT_PLANS_ROOT", saved_root);
	DeleteFolderDeep(root);
	Cout() << (success ? "Task 62 PASSED (board agent tools O2b)\n" : "Task 62 FAILED\n");
	return success;
}

static bool RunTest63()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 63: board-aware scheduling (task 10 O2c)        ===\n";
	Cout() << "========================================================\n";
	String saved_root = GetEnv("SWEAGENT_PLANS_ROOT");
	String root = AppendFileName(GetTempPath(),
	                             "sweagent_gating_test_" + SessionStore::GenerateId());
	String workspace = AppendFileName(root, "workspace");
	RealizeDirectory(workspace);
	SetEnv("SWEAGENT_PLANS_ROOT", root);
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
		else
			Cout() << "  ok: " << name << "\n";
	};

	ArrayMap<String, ToolPolicyMockProvider> providers;
	providers.Add("w-alpha");
	for(int i = 0; i < 16; i++)
		providers.Get("w-alpha").script.Add(MakeContentResponse(Format("ack %d", i)));
	auto factory = [&](const AgentSessionInfo& info) -> LlmProvider* {
		return &providers.Get(info.name);
	};

	// A rival holds the hot area for the rest of history (TTL far beyond the test).
	{
		ContextBoard rival(root);
		String berr;
		ContextBoard::Verdict v = rival.AnnounceWrite("rival-worker", "src/hot.cpp",
		                                              Vector<String>(), 0.9, 3600, berr);
		check(berr.IsEmpty() && v.kind == ContextBoard::VerdictKind::PROCEED,
		      "the fixture claim seeds cleanly");
	}

	SwarmOrchestrator orch;
	orch.provider_factory = factory;
	auto base_config = [&]() {
		SwarmConfig cfg;
		cfg.workspace_dir = workspace;
		cfg.transport = "thread";
		SwarmWorkerSpec w;
		w.name = "w-alpha";
		w.brief = "Acknowledge.";
		w.workspace_dir = workspace;
		cfg.workers.Add(w);
		SwarmWorkItem hot;
		hot.seq = 1;
		hot.title = "contended work";
		hot.urgency = 1; // most urgent FIRST -- yet the board must still defer it
		hot.instructions = "Touch src/hot.cpp carefully.\nareas: src/hot.cpp";
		cfg.inline_items.Add(hot);
		SwarmWorkItem free_item;
		free_item.seq = 2;
		free_item.title = "uncontested work";
		free_item.urgency = 2;
		free_item.description = "No specific area named here.";
		cfg.inline_items.Add(free_item);
		return cfg;
	};

	// Part 1: while the rival holds, the hot item defers and the free one flows past.
	{
		SwarmConfig cfg = base_config();
		cfg.budget.max_run_seconds = 4;
		SwarmResult res = orch.Run(cfg, Function<bool()>());
		bool hot_assigned = false;
		bool free_assigned = false;
		for(int i = 0; i < res.assignments.GetCount(); i++)
			if(res.assignments[i].delivered) {
				if(res.assignments[i].seq == 1)
					hot_assigned = true;
				if(res.assignments[i].seq == 2)
					free_assigned = true;
			}
		check(free_assigned && !hot_assigned,
		      "the uncontested item is assigned while the contended one defers");
		check(res.board_consults > 0 && res.board_deferrals > 0,
		      "consults and deferrals are counted");
		check(res.status == "budget-exhausted",
		      "the still-contended item holds the run open until the ceiling");
		check(res.note.Find("[board:") >= 0, "the note reports the board trail");
	}

	// Part 2: once the holder releases, the deferred item assigns on the next run.
	{
		{
			ContextBoard rival(root);
			String berr;
			rival.Release("rival-worker", "src/hot.cpp", true, berr);
			check(berr.IsEmpty(), "the fixture claim settles");
		}
		SwarmConfig cfg = base_config();
		cfg.budget.max_run_seconds = 30;
		SwarmResult res = orch.Run(cfg, Function<bool()>());
		check(res.status == "completed" && res.assignments.GetCount() == 2,
		      "with the area free, both items assign");
		check(res.note.Find("[board:") >= 0, "the free run still reports board telemetry");
	}

	if(saved_root.IsEmpty())
		SetEnv("SWEAGENT_PLANS_ROOT", "");
	else
		SetEnv("SWEAGENT_PLANS_ROOT", saved_root);
	DeleteFolderDeep(root);
	Cout() << (success ? "Task 63 PASSED (board-aware scheduling O2c)\n" : "Task 63 FAILED\n");
	return success;
}

static bool RunTest64()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 64: supervisor nudges (task 10 O2d)             ===\n";
	Cout() << "========================================================\n";
	String saved_root = GetEnv("SWEAGENT_PLANS_ROOT");
	String root = AppendFileName(GetTempPath(),
	                             "sweagent_nudge_test_" + SessionStore::GenerateId());
	String workspace = AppendFileName(root, "workspace");
	RealizeDirectory(workspace);
	SetEnv("SWEAGENT_PLANS_ROOT", root);
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
		else
			Cout() << "  ok: " << name << "\n";
	};

	ArrayMap<String, ToolPolicyMockProvider> providers;
	providers.Add("w-alpha");
	for(int i = 0; i < 16; i++)
		providers.Get("w-alpha").script.Add(MakeContentResponse(Format("ack %d", i)));
	auto factory = [&](const AgentSessionInfo& info) -> LlmProvider* {
		return &providers.Get(info.name);
	};
	SwarmOrchestrator orch;
	orch.provider_factory = factory;

	// A rival holds the only item's area so the run stays open and nudges can fire.
	{
		ContextBoard rival(root);
		String berr;
		rival.AnnounceWrite("rival-worker", "src/hot.cpp", Vector<String>(), 0.9, 3600, berr);
	}
	auto base_config = [&]() {
		SwarmConfig cfg;
		cfg.workspace_dir = workspace;
		cfg.transport = "thread";
		SwarmWorkerSpec w;
		w.name = "w-alpha";
		w.brief = "Acknowledge.";
		w.workspace_dir = workspace;
		cfg.workers.Add(w);
		SwarmWorkItem hot;
		hot.seq = 1;
		hot.title = "contended work";
		hot.urgency = 1;
		hot.instructions = "areas: src/hot.cpp";
		cfg.inline_items.Add(hot);
		return cfg;
	};

	// Part 1: nudges on -- periodic pushes account in the note and never drop.
	{
		SwarmConfig cfg = base_config();
		cfg.nudge_every_secs = 1;
		cfg.budget.max_run_seconds = 4;
		SwarmResult res = orch.Run(cfg, Function<bool()>());
		check(res.status == "budget-exhausted", "the contended item keeps the run open");
		check(res.note.Find("[nudges:") >= 0, "the nudge accounting shows up in the note");
		int nudges = ScanInt(res.note.Mid(res.note.ReverseFind("[nudges:") + 9));
		check(nudges >= 2, "at least two nudge rounds fired inside the window");
		check(res.pushes_sent >= 1 + nudges, "brief plus every nudge counted as a delivery");
		check(res.undeliverable.IsEmpty(), "no nudge was silently dropped");
	}

	// Part 2: nudges off (default) -- nothing changes for existing runs.
	{
		SwarmConfig cfg = base_config();
		cfg.budget.max_run_seconds = 3;
		SwarmResult res = orch.Run(cfg, Function<bool()>());
		check(res.status == "budget-exhausted" && res.note.Find("[nudges:") < 0,
		      "with the interval at zero no nudges happen");
	}

	if(saved_root.IsEmpty())
		SetEnv("SWEAGENT_PLANS_ROOT", "");
	else
		SetEnv("SWEAGENT_PLANS_ROOT", saved_root);
	DeleteFolderDeep(root);
	Cout() << (success ? "Task 64 PASSED (supervisor nudges O2d)\n" : "Task 64 FAILED\n");
	return success;
}

// Capturing view over the tool-policy mock: records every request's message list so
// tests can inspect what each worker's session actually received.
class SwarmCaptureProvider : public ToolPolicyMockProvider {
public:
	VectorMap<String, Vector<ChatMessage>> seen_by_session;
	String my_name;
	bool ChatCompletion(const Vector<ChatMessage>& messages, const Vector<Tool*>& tools,
	                    const String& model, ChatMessage& response) override {
		if(!my_name.IsEmpty()) {
			Vector<ChatMessage>& log = seen_by_session.GetAdd(my_name);
			for(const ChatMessage& m : messages)
				log.Add(m);
		}
		return ToolPolicyMockProvider::ChatCompletion(messages, tools, model, response);
	}
};

static bool RunTest65()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 65: swarm mailbox (task 10 O2e)                 ===\n";
	Cout() << "========================================================\n";
	String saved_root = GetEnv("SWEAGENT_PLANS_ROOT");
	String root = AppendFileName(GetTempPath(),
	                             "sweagent_mailbox_test_" + SessionStore::GenerateId());
	String workspace = AppendFileName(root, "workspace");
	RealizeDirectory(workspace);
	SetEnv("SWEAGENT_PLANS_ROOT", root);
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
		else
			Cout() << "  ok: " << name << "\n";
	};

	ArrayMap<String, SwarmCaptureProvider> providers;
	for(const char *name : { "w-alpha", "w-beta" }) {
		providers.Add(name);
		providers.Get(name).my_name = name;
		for(int i = 0; i < 16; i++)
			providers.Get(name).script.Add(MakeContentResponse(Format("ack %d", i)));
	}
	auto factory = [&](const AgentSessionInfo& info) -> LlmProvider* {
		return &providers.Get(info.name);
	};
	SwarmOrchestrator orch;
	orch.provider_factory = factory;

	// The sender side: alpha's session appends through the TOOL -- identity pinned by
	// the dispatch context, never by parameters. A ghost-targeted entry rides along.
	{
		SwarmMessageTool sender;
		sender.session_ctx.session_id = "w-alpha";
		ValueMap args;
		args.Add("to", Value(String("w-beta")));
		args.Add("body", Value(String("alpha says hi over the bus")));
		args.Add("tags", Value(String("peer,fyi")));
		Value ack = sender.Execute(args, workspace);
		check(AsString(ack).Find("Queued for 'w-beta'") >= 0 &&
		      AsString(ack).Find("w-alpha") >= 0,
		      "the tool queues under the SESSION's pinned identity");
		ValueMap ghost;
		ghost.Add("to", Value(String("ghost-worker")));
		ghost.Add("body", Value(String("nobody listens here")));
		Value gack = sender.Execute(ghost, workspace);
		check(AsString(gack).Find("Queued") >= 0, "the ghost-targeted entry appends too");
	}

	SwarmConfig cfg;
	cfg.workspace_dir = workspace;
	cfg.transport = "thread";
	cfg.swarm_mailbox = true;
	cfg.budget.max_run_seconds = 30;
	for(const char *name : { "w-alpha", "w-beta" }) {
		SwarmWorkerSpec w;
		w.name = name;
		w.brief = "Acknowledge.";
		w.workspace_dir = workspace;
		cfg.workers.Add(w);
	}
	SwarmWorkItem item;
	item.seq = 1;
	item.title = "keep the run open a moment";
	cfg.inline_items.Add(item);
	SwarmResult res = orch.Run(cfg, Function<bool()>());

	// Verdicts on what beta actually SAW in its request stream.
	{
		bool saw_envelope = false;
		bool saw_sender = false;
		const Vector<ChatMessage>& beta_log = providers.Get("w-beta").seen_by_session.Get("w-beta");
		for(int i = 0; i < beta_log.GetCount(); i++)
			if(beta_log[i].content.Find("[swarm-message]") >= 0) {
				saw_envelope = true;
				if(beta_log[i].content.Find("from: w-alpha") >= 0 &&
				   beta_log[i].content.Find("alpha says hi over the bus") >= 0)
					saw_sender = true;
			}
		check(res.status == "completed", "the mailbox run completes");
		check(saw_envelope && saw_sender,
		      "beta received the stamped envelope carrying alpha's recorded identity");
		check(res.mails_delivered >= 1, "the delivery is accounted");
		bool ghost_dropped = false;
		for(int i = 0; i < res.undeliverable.GetCount(); i++)
			if(res.undeliverable[i].to == "ghost-worker")
				ghost_dropped = true;
		check(ghost_dropped, "the ghost-targeted mail surfaces as undeliverable");
	}

	// Cursor discipline: a second run with no new entries redelivers nothing.
	{
		SwarmConfig cfg2;
		cfg2.workspace_dir = workspace;
		cfg2.transport = "thread";
		cfg2.swarm_mailbox = true;
		cfg2.budget.max_run_seconds = 20;
		SwarmWorkerSpec w;
		w.name = "w-alpha";
		w.brief = "Acknowledge.";
		w.workspace_dir = workspace;
		cfg2.workers.Add(w);
		SwarmWorkItem item2;
		item2.seq = 2;
		item2.title = "second run item";
		cfg2.inline_items.Add(item2);
		SwarmResult res2 = orch.Run(cfg2, Function<bool()>());
		check(res2.mails_delivered == 0, "the cursor stops history from being re-injected");
	}

	if(saved_root.IsEmpty())
		SetEnv("SWEAGENT_PLANS_ROOT", "");
	else
		SetEnv("SWEAGENT_PLANS_ROOT", saved_root);
	DeleteFolderDeep(root);
	Cout() << (success ? "Task 65 PASSED (swarm mailbox O2e)\n" : "Task 65 FAILED\n");
	return success;
}

// Task 10 O3: lean workers are unattended, so the thread transport approves their tool
// calls itself -- but only AFTER the enforcement gate has had its say. Clean writes go
// through with nobody in the loop; contested writes die at the board fence before any
// grant surfaces. This is the unit-level proof the observer's dual-run delta rests on.
static bool RunTest66()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 66: Lean worker approval gate (task 10 O3a)     ===\n";
	Cout() << "========================================================\n";
	String root = AppendFileName(GetTempPath(),
	                             "sweagent_swarm_approval_" + SessionStore::GenerateId());
	String plans_root = AppendFileName(root, "plans");
	RealizeDirectory(plans_root);
	RealizeDirectory(AppendFileName(root, "workspace"));
	RealizeDirectory(AppendFileName(root, "workspace-b"));
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
		else
			Cout() << "  ok: " << name << "\n";
	};
	String saved_enforce = GetEnv("SWEAGENT_BOARD_ENFORCE");
	String saved_plans = GetEnv("SWEAGENT_PLANS_ROOT");

	// Scripts shared by both legs: one file_write turn then an acknowledging content turn.
	auto write_response = [](const String& id, const String& body) {
		ValueMap args;
		args.Add("path", "shared.md");
		args.Add("content", body);
		return MakeToolCallResponse(id, "file_write", AsJSON(Value(args)));
	};
	auto alpha_script = [&]() {
		Vector<ChatMessage> s;
		s.Add(write_response("a1", "A writes first"));
		for(int i = 0; i < 4; i++)
			s.Add(MakeContentResponse(Format("alpha ack %d", i)));
		return s;
	};
	auto beta_script = [&]() {
		Vector<ChatMessage> s;
		s.Add(write_response("b1", "B overwrites A"));
		for(int i = 0; i < 4; i++)
			s.Add(MakeContentResponse(Format("beta ack %d", i)));
		return s;
	};
	auto make_providers = [&]() {
		ArrayMap<String, CapturingToolPolicyProvider*> *m = new ArrayMap<String, CapturingToolPolicyProvider*>;
		CapturingToolPolicyProvider *alpha = new CapturingToolPolicyProvider();
		alpha->script = alpha_script();
		CapturingToolPolicyProvider *beta = new CapturingToolPolicyProvider();
		beta->script = beta_script();
		m->Add("w-alpha", alpha);
		m->Add("w-beta", beta);
		return m;
	};
	auto factory_for = [&](ArrayMap<String, CapturingToolPolicyProvider*>* m) {
		return [=](const AgentSessionInfo& info) -> LlmProvider* { return m->Get(info.name); };
	};

	// Part 1: enforcement off -- a clean, approval-required write runs with nobody home.
	{
		ArrayMap<String, CapturingToolPolicyProvider*> *providers = make_providers();
		// The path is snapshotted OUT of AgentConfig before handoff: staged-Core config
		// copies can alias their strings, and the runtime mutates them in place once a
		// session owns one -- reading the field back afterwards sees freed memory.
		String ws_a = AppendFileName(root, "workspace");
		AgentConfig base;
		base.workspace_dir = ws_a;
		base.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
		base.model_name = "test/swarm-approval";
		ThreadWorkerTransport tp(AppendFileName(root, "direct-clean.json"), pick(base),
		                         factory_for(providers));
		SwarmWorkerSpec alpha;
		alpha.name = "w-alpha";
		alpha.brief = "You are alpha. When told to write the marker file, do it.";
		alpha.workspace_dir = ws_a;
		String error;
		bool spawned = tp.Spawn(alpha, error);
		if(!spawned)
			Cerr() << "spawn error: " << error << "\n";
		check(spawned, "the worker spawns under the approval policy");
		SwarmPush task;
		task.to = "w-alpha";
		task.body = "Write shared.md now.";
		check(tp.Push(task, error), "the write instruction delivers");
		int waited = 0;
		while(providers->Get("w-alpha")->Calls() < 2 && waited < 15000) {
			Sleep(25);
			waited += 25;
		}
		Sleep(100); // let the final turn settle into the transcript
		String marker_a = AppendFileName(ws_a, "shared.md");
		check(FileExists(marker_a) && LoadFile(marker_a) == "A writes first",
		      "an approval-required write runs unattended when nothing contests it");
		tp.StopAll();
		delete providers->Get("w-alpha");
		delete providers->Get("w-beta");
		delete providers;
	}

	// Part 2: enforcement on -- same pair, but alpha claims the area first, so beta's
	// competing write must be denied at the fence and the file must keep alpha's text.
	{
		SetEnv("SWEAGENT_BOARD_ENFORCE", "1");
		SetEnv("SWEAGENT_PLANS_ROOT", plans_root);
		ArrayMap<String, CapturingToolPolicyProvider*> *providers = make_providers();
		String ws_b = AppendFileName(root, "workspace-b");
		AgentConfig base;
		base.workspace_dir = ws_b;
		base.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
		base.model_name = "test/swarm-approval";
		ThreadWorkerTransport tp(AppendFileName(root, "direct-contest.json"), pick(base),
		                         factory_for(providers));
		SwarmWorkerSpec alpha;
		alpha.name = "w-alpha";
		alpha.brief = "You are alpha. Write the marker file exactly as instructed.";
		alpha.workspace_dir = ws_b;
		String error;
		check(tp.Spawn(alpha, error), "alpha spawns for the contention round");
		SwarmPush task_a;
		task_a.to = "w-alpha";
		task_a.body = "Write shared.md now.";
		tp.Push(task_a, error);
		int waited = 0;
		while(providers->Get("w-alpha")->Calls() < 2 && waited < 15000) {
			Sleep(25);
			waited += 25;
		}
		Sleep(100);
		String marker_b = AppendFileName(ws_b, "shared.md");
		check(FileExists(marker_b) && LoadFile(marker_b) == "A writes first",
		      "under enforcement a clean write still proceeds past the fence");

		SwarmWorkerSpec beta;
		beta.name = "w-beta";
		beta.brief = "You are beta. Write the marker file exactly as instructed.";
		beta.workspace_dir = ws_b; // same area as alpha: contention by design
		check(tp.Spawn(beta, error), "beta spawns onto the same area");
		SwarmPush task_b;
		task_b.to = "w-beta";
		task_b.body = "Write shared.md now.";
		tp.Push(task_b, error);
		waited = 0;
		while(providers->Get("w-beta")->Calls() < 2 && waited < 15000) {
			Sleep(25);
			waited += 25;
		}
		Sleep(100);
		bool saw_denial = false;
		for(const ChatMessage& m : providers->Get("w-beta")->last_request)
			if(m.content.Find("write claim") >= 0)
				saw_denial = true;
		check(saw_denial, "the contested write is denied at the board fence, not approved");
		check(LoadFile(marker_b) == "A writes first",
		      "the file keeps the claim holder's text -- zero lost updates");
		tp.StopAll();
		delete providers->Get("w-alpha");
		delete providers->Get("w-beta");
		delete providers;
	}

	if(saved_enforce.IsEmpty())
		SetEnv("SWEAGENT_BOARD_ENFORCE", "");
	else
		SetEnv("SWEAGENT_BOARD_ENFORCE", saved_enforce);
	if(saved_plans.IsEmpty())
		SetEnv("SWEAGENT_PLANS_ROOT", "");
	else
		SetEnv("SWEAGENT_PLANS_ROOT", saved_plans);
	DeleteFolderDeep(root);
	Cout() << (success ? "Task 66 PASSED (lean worker approval O3a)\n" : "Task 66 FAILED\n");
	return success;
}

// Task 67: per-message approval over the wire (task 13) -- the approve_message verb.
// Mirrors the production feed shape exactly: a BrokerHost-style seeded "squawk" sender
// holding digest parts on "digest-receiver", inspected through info and released
// selectively by message id. Wire cells follow the peer-rate fixture's idiom one-for-one.
static bool RunTest67() {
	String root = AppendFileName(GetTempPath(), "sweagent_wire_approve_test");
	String catalog = AppendFileName(root, "sessions.json");
	DeleteFolderDeep(root);
	RealizeDirectory(AppendFileName(root, "broker-host-workspaces"));
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
	};
	{
		// The same seed-catalog shape SweAgentBrokerHost --seed writes: fixed-id sessions so
		// SendFrom's endpoint checks accept the literal "squawk" sender the producer uses.
		AgentSessionCatalog seed_catalog;
		for(int which = 0; which < 2; which++) {
			AgentSessionInfo info;
			info.id = which == 0 ? "squawk" : "digest-receiver";
			info.name = which == 0 ? "Squawk digest relay" : "Digest receiver";
			info.workspace_dir = AppendFileName(AppendFileName(root, "broker-host-workspaces"), info.id);
			info.created = info.updated = info.modified = time(nullptr);
			seed_catalog.sessions.Add(info);
			RealizeDirectory(info.workspace_dir);
		}
		check(SaveFile(catalog, StoreAsJson(seed_catalog)), "the seed catalog was written");
	}
	ScriptedMockProvider unused_provider;
	String error;
	{
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &unused_provider; });
		check(runtime.IsBrokerReady(), "the wire-approval runtime bound its broker");
		String workspace = AppendFileName(root, "workspace");
		RealizeDirectory(workspace);
		AgentConfig config;
		config.workspace_dir = workspace;
		config.provider_endpoint = "http://127.0.0.1:1/v1/chat/completions";
		config.model_name = "test/mock";
		String rate_sender_id;
		check(runtime.Create("Rate Sender", config, rate_sender_id, error),
		      "the rate-cell sender session was created");
		check(runtime.Pause("digest-receiver", error), "the digest receiver was paused");
		auto send_request = [&](ValueMap& request, ValueMap& response) -> bool {
			response.Clear();
			error.Clear();
			return AgentSessionRuntime::RequestBroker(runtime.GetBrokerPath(), request, response, error);
		};
		AgentSessionInfo info;

		// Hold cell -- production-identical: literal "squawk" sender, durable review hold.
		ValueMap request, response;
		request.Add("command", "send");
		request.Add("sender", "squawk");
		request.Add("recipient", "digest-receiver");
		request.Add("text", "## 2026-12-27 digest part one\nheld for human review");
		request.Add("request_id", "t67-hold-one");
		check(send_request(request, response), "the digest send reached the broker");
		check(runtime.GetInfo("digest-receiver", info) && info.needs_review &&
		      info.pending_messages.GetCount() == 1 && info.pending_messages.Top().sender == "squawk" &&
		      info.pending_messages.Top().needs_review,
		      "the squawk-sender digest part is durably held for review");
		String pending_id = info.pending_messages.GetCount() == 1 ? info.pending_messages.Top().id : String();

		// Negative cells -- business refusals ride the broker's ok=false channel: RequestBroker
		// reports them as call failures carrying the server's own message on `error`.
		request.Clear();
		request.Add("command", "approve_message");
		request.Add("id", "no-such-session");
		request.Add("message_id", pending_id);
		check(!send_request(request, response) && error == "unknown recipient session",
		      "approve_message rejects an unknown recipient session");
		request.Clear();
		request.Add("command", "approve_message");
		request.Add("id", "digest-receiver");
		request.Add("message_id", "no-such-message");
		check(!send_request(request, response) && error == "pending message not found",
		      "approve_message rejects an unknown message id");

		// Happy cell -- selective release lifts the review mark. Drain stays consumption-driven:
		// a paused receiver keeps the delivered part queued until its worker accepts the input.
		request.Clear();
		request.Add("command", "approve_message");
		request.Add("id", "digest-receiver");
		request.Add("message_id", pending_id);
		check(send_request(request, response), "approve_message releases the held digest part");
		check(runtime.GetInfo("digest-receiver", info) && info.pending_messages.GetCount() == 1 &&
		      !info.pending_messages.Top().needs_review && !info.pending_messages.Top().rate_limited &&
		      !info.needs_review,
		      "the released part loses both marks while the receiver stays paused");

		// End-to-end drain: resume lets the worker accept the released part out of the durable
		// queue -- the WhenInputAccepted consumption path every pending entry rides on.
		request.Clear();
		request.Add("command", "resume");
		request.Add("id", "digest-receiver");
		check(send_request(request, response), "the receiver resumes after its single release");
		int64 deadline = msecs() + 8000;
		bool drained = false;
		while(msecs() < deadline) {
			if(runtime.GetInfo("digest-receiver", info) && info.pending_messages.IsEmpty()) {
				drained = true;
				break;
			}
			Sleep(10);
		}
		check(drained, "the released part leaves the durable queue once consumed");
		check(runtime.Pause("digest-receiver", error), "the receiver pauses again for the rate cell");

		// Rate-limit override cell: six permitted peer sends, the seventh held rate-limited;
		// bare approval refuses with the override hint, --override delivers (one-shot semantics).
		for(int i = 0; i < 7; i++) {
			request.Clear();
			request.Add("command", "send");
			request.Add("sender", rate_sender_id);
			request.Add("recipient", "digest-receiver");
			request.Add("text", "rate-cell peer message " + AsString(i + 1));
			request.Add("request_id", "t67-rate-" + AsString(i + 1));
			check(send_request(request, response), "the rate-cell send reached the broker");
			if(i < 6)
				check(AsString(response["status"]) == "queued", "the permitted peer send stayed queued");
			else
				check(AsString(response["status"]) == "waiting_for_approval",
				      "the over-limit peer message was saved for approval");
		}
		// Paused receiver + fresh sender pair: six permitted peer sends accumulate plus the
		// over-limit part on top -- exactly task 42's fixture shape, now observed over the wire.
		check(runtime.GetInfo("digest-receiver", info) && info.pending_messages.GetCount() == 7 &&
		      info.pending_messages.Top().rate_limited,
		      "the rate-limited message sits at the top of the durable pending queue");
		String rate_pending_id = info.pending_messages.Top().id;
		request.Clear();
		request.Add("command", "approve_message");
		request.Add("id", "digest-receiver");
		request.Add("message_id", rate_pending_id);
		check(!send_request(request, response) && error.Find("rate limit is still active") >= 0,
		      "bare approval of a rate-limited message refuses with the override hint");
		request.Clear();
		request.Add("command", "approve_message");
		request.Add("id", "digest-receiver");
		request.Add("message_id", rate_pending_id);
		request.Add("override_limit", true);
		check(send_request(request, response),
		      "the one-shot override delivers the rate-limited message");
		check(runtime.GetInfo("digest-receiver", info) && info.pending_messages.GetCount() == 7 &&
		      !info.pending_messages.Top().rate_limited && !info.needs_review,
		      "the delivered part keeps its queue place with both marks lifted");

		// Cap cell: fill the durable queue to its 20-item cap over the wire and prove the
		// overflow refusal carries the server's capacity message. Some filler sends trip the
		// squawk pair rate limit en route; rate-held parts still occupy the queue, so the
		// room computed from the live count stays exact.
		int room = 20 - info.pending_messages.GetCount();
		for(int i = 0; i < room; i++) {
			request.Clear();
			request.Add("command", "send");
			request.Add("sender", "squawk");
			request.Add("recipient", "digest-receiver");
			request.Add("text", "cap-cell digest part " + AsString(i + 1));
			request.Add("request_id", "t67-cap-" + AsString(i + 1));
			check(send_request(request, response), "the cap-cell send reached the broker");
		}
		check(runtime.GetInfo("digest-receiver", info) && info.pending_messages.GetCount() == 20,
		      "the cap-cell fills bring the durable queue to its cap");
		request.Clear();
		request.Add("command", "send");
		request.Add("sender", "squawk");
		request.Add("recipient", "digest-receiver");
		request.Add("text", "cap-cell overflow part");
		request.Add("request_id", "t67-cap-overflow");
		check(!send_request(request, response) && error.Find("queue is full") >= 0,
		      "the message past the durable queue cap is refused");
		runtime.Shutdown();
	}
	DeleteFolderDeep(root);
	Cout() << (success ? "Task 67 PASSED (wire per-message approval)\n" : "Task 67 FAILED\n");
	return success;
}

// Task 68: restart persistence + bulk-resume ruling regression (task 13). A held feed
// digest survives the broker restart as needs_review; the per-message verb still releases
// it across the restart cycle; and per Seppo's 2026-12-27 ruling bulk resume KEEPS its
// power to drain recovered-state holds including feed-class messages -- pinned here so a
// later refactor cannot silently change either half.
static bool RunTest68() {
	String root = AppendFileName(GetTempPath(), "sweagent_wire_restart_test");
	String catalog = AppendFileName(root, "sessions.json");
	DeleteFolderDeep(root);
	RealizeDirectory(AppendFileName(root, "broker-host-workspaces"));
	bool success = true;
	auto check = [&](bool condition, const String& name) {
		if(!condition) {
			Cerr() << "FAILED: " << name << "\n";
			success = false;
		}
	};
	ScriptedMockProvider unused_provider;
	String error;
	String first_pending_id;
	{
		AgentSessionCatalog seed_catalog;
		for(int which = 0; which < 2; which++) {
			AgentSessionInfo info;
			info.id = which == 0 ? "squawk" : "digest-receiver";
			info.name = which == 0 ? "Squawk digest relay" : "Digest receiver";
			info.workspace_dir = AppendFileName(AppendFileName(root, "broker-host-workspaces"), info.id);
			info.created = info.updated = info.modified = time(nullptr);
			seed_catalog.sessions.Add(info);
			RealizeDirectory(info.workspace_dir);
		}
		check(SaveFile(catalog, StoreAsJson(seed_catalog)), "the seed catalog was written");
		AgentSessionRuntime runtime(catalog, [&](const AgentSessionInfo&) { return &unused_provider; });
		check(runtime.IsBrokerReady(), "the pre-restart runtime bound its broker");
		check(runtime.Pause("digest-receiver", error), "the digest receiver was paused");
		ValueMap request, response;
		request.Add("command", "send");
		request.Add("sender", "squawk");
		request.Add("recipient", "digest-receiver");
		request.Add("text", "## 2026-12-27 digest\nrestart-survivor");
		request.Add("request_id", "t68-hold-one");
		error.Clear();
		check(AgentSessionRuntime::RequestBroker(runtime.GetBrokerPath(), request, response, error),
		      "the hold was posted before the restart");
		AgentSessionInfo info;
		check(runtime.GetInfo("digest-receiver", info) && info.pending_messages.GetCount() == 1,
		      "one digest part is held before the restart");
		first_pending_id = info.pending_messages.GetCount() == 1 ? info.pending_messages.Top().id : String();
		runtime.Shutdown();
	}
	{
		AgentSessionRuntime recovered(catalog, [&](const AgentSessionInfo&) { return &unused_provider; });
		check(recovered.IsBrokerReady(), "the restarted runtime rebound its broker");
		AgentSessionInfo info;
		check(recovered.GetInfo("digest-receiver", info) && info.needs_review &&
		      info.pending_messages.GetCount() == 1 && info.pending_messages.Top().id == first_pending_id &&
		      info.pending_messages.Top().sender == "squawk",
		      "the held digest part survived the restart with its review mark and identity");
		ValueMap request, response;
		request.Add("command", "resume");
		request.Add("id", "digest-receiver");
		error.Clear();
		check(!AgentSessionRuntime::RequestBroker(recovered.GetBrokerPath(), request, response, error) &&
		      error.Find("explicit approval") >= 0,
		      "a bare resume is refused while a digest hold stands");
		request.Clear();
		request.Add("command", "approve_message");
		request.Add("id", "digest-receiver");
		request.Add("message_id", first_pending_id);
		error.Clear();
		check(AgentSessionRuntime::RequestBroker(recovered.GetBrokerPath(), request, response, error) &&
		      AsString(response["ok"]) == "true",
		      "the per-message verb releases the surviving hold across the restart cycle");
		check(recovered.GetInfo("digest-receiver", info) && info.pending_messages.GetCount() == 1 &&
		      !info.pending_messages.Top().needs_review && !info.needs_review,
		      "the per-message release clears the surviving hold's review mark");

		// Ruling regression: bulk resume still drains recovered-state holds incl. feed class.
		request.Clear();
		request.Add("command", "send");
		request.Add("sender", "squawk");
		request.Add("recipient", "digest-receiver");
		request.Add("text", "## 2026-12-27 digest\nbulk-drain candidate");
		request.Add("request_id", "t68-hold-two");
		error.Clear();
		check(AgentSessionRuntime::RequestBroker(recovered.GetBrokerPath(), request, response, error),
		      "the second hold was posted");
		request.Clear();
		request.Add("command", "resume");
		request.Add("id", "digest-receiver");
		request.Add("approve_pending", true);
		error.Clear();
		check(AgentSessionRuntime::RequestBroker(recovered.GetBrokerPath(), request, response, error) &&
		      AsString(response["ok"]) == "true",
		      "bulk resume with approve_pending succeeds on a feed-class hold (Seppo ruling 2026-12-27)");
		// Bulk resume unpauses the session, so its worker now consumes both queued parts
		// (the per-message release and this second hold): drain through consumption proves
		// the ruling's behavior end-to-end rather than through flag inspection alone.
		int64 deadline = msecs() + 8000;
		bool drained = false;
		while(msecs() < deadline) {
			if(recovered.GetInfo("digest-receiver", info) && info.pending_messages.IsEmpty()) {
				drained = true;
				break;
			}
			Sleep(10);
		}
		check(drained, "bulk resume drains the feed-class hold through consumption -- ruling pinned");
		recovered.Shutdown();
	}
	DeleteFolderDeep(root);
	Cout() << (success ? "Task 68 PASSED (hold persistence + bulk-resume ruling)\n" : "Task 68 FAILED\n");
	return success;
}

// Task 69: read tools accept absolute paths (survey U1/E6 shell-escape family). AppendFileName
// used to splice "/abs/x" onto the workspace, so every outside-workspace read died with a
// misleading "file not found". Writes stay workspace-confined on purpose.
static bool RunTest69()
{
	Cout() << "========================================================\n";
	Cout() << "=== Task 69: Read Tools Absolute Path Resolution     ===\n";
	Cout() << "========================================================\n";

	String ws = AppendFileName(GetTempPath(), "sweagent_absread_test");
	DeleteFolderDeep(ws);
	RealizeDirectory(AppendFileName(ws, "sub"));
	String note = AppendFileName(ws, "note.txt");
	SaveFile(note, "alpha line\nbeta line\ngamma line\n");
	String outside = AppendFileName(GetTempPath(), "sweagent_absread_outside.txt");
	SaveFile(outside, "outside works\n");

	FileReadTool read;
	ListDirTool ls;
	bool ok = true;
	auto chk = [&](bool cond, const char *what) {
		if(!cond) { Cerr() << "FAILED: " << what << "\n"; ok = false; }
	};

	// Relative paths stay inside the session workspace.
	{
		ValueMap args;
		args.Add("path", Value(String("note.txt")));
		String r = read.Execute(args, ws);
		chk(TrimBoth(r) == "alpha line\nbeta line\ngamma line", "relative read stays in workspace");
	}
	// An absolute path is honored as given, even outside the workspace.
	{
		ValueMap args;
		args.Add("path", Value(outside));
		String r = read.Execute(args, ws);
		chk(TrimBoth(r) == "outside works", "absolute read reaches outside the workspace");
	}
	// Pagination still works over an absolute path.
	{
		ValueMap args;
		args.Add("path", Value(note));
		args.Add("offset", Value(2));
		args.Add("limit", Value(1));
		String r = read.Execute(args, ws);
		chk(r.Find("beta line") >= 0 && r.Find("alpha line") < 0, "offset pagination works on absolute paths");
	}
	// Errors name the path actually tried, so a wrong base is diagnosable.
	{
		ValueMap args;
		args.Add("path", Value(String("/nonexistent/abs/file.txt")));
		String r = read.Execute(args, ws);
		chk(r == "Error: file not found: /nonexistent/abs/file.txt",
		    "missing absolute read reports the resolved path");
		ValueMap rel;
		rel.Add("path", Value(String("nope.txt")));
		String r2 = read.Execute(rel, ws);
		chk(r2 == "Error: file not found: " + AppendFileName(ws, "nope.txt"),
		    "missing relative read reports the workspace-resolved path");
	}
	// list_dir takes an absolute directory and still defaults to the workspace.
	{
		ValueMap args;
		args.Add("path", Value(ws));
		String r = ls.Execute(args, "/nowhere");
		chk(r.Find("note.txt") >= 0 && r.Find("sub/") >= 0, "absolute list_dir lists the given directory");
		String r2 = ls.Execute(ValueMap(), ws);
		chk(r2.Find("note.txt") >= 0, "list_dir without a path lists the workspace");
		ValueMap bad;
		bad.Add("path", Value(String("/nonexistent/dir")));
		String r3 = ls.Execute(bad, ws);
		chk(r3 == "Error: directory not found: /nonexistent/dir",
		    "missing absolute list_dir reports the resolved path");
	}

	FileDelete(note);
	FileDelete(outside);
	DeleteFolderDeep(ws);
	Cout() << (ok ? "Task 69 PASSED (absolute reads, pagination, resolved-path errors, list_dir)\n"
	              : "Task 69 FAILED\n");
	return ok;
}

CONSOLE_APP_MAIN
{
	const Vector<String>& cmd = CommandLine();

	if(cmd.GetCount() >= 2 && cmd[0] == "test") {
		int test_id = ScanInt(cmd[1]);
		if(test_id == 69) {
			bool success = RunTest69();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 68) {
			bool success = RunTest68();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 67) {
			bool success = RunTest67();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 66) {
			bool success = RunTest66();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 65) {
			bool success = RunTest65();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 64) {
			bool success = RunTest64();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 63) {
			bool success = RunTest63();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 62) {
			bool success = RunTest62();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 61) {
			bool success = RunTest61();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 60) {
			bool success = RunTest60();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 59) {
			bool success = RunTest59();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 58) {
			bool success = RunTest58();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 57) {
			bool success = RunTest57();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 56) {
			bool success = RunTest56();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 55) {
			bool success = RunTest55();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 54) {
			bool success = RunTest54();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 53) {
			bool success = RunTest53();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 52) {
			bool success = RunTest52();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 51) {
			bool success = RunTest51();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 50) {
			bool success = RunTest50();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 49) {
			bool success = RunTest49();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 48) {
			bool success = RunTest48();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 47) {
			bool success = RunTest47();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 46) {
			bool success = RunTest46();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 15) {
			bool success = RunTest15();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 16) {
			bool success = RunTest16();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 17) {
			bool success = RunTest17();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 18) {
			bool success = RunTest18();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 19) {
			bool success = RunTest19();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 20) {
			bool success = RunTest20();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 21) {
			bool success = RunTest21();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 22) {
			bool success = RunTest22();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 23) {
			bool success = RunTest23();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 24) {
			bool success = RunTest24();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 25) {
			bool success = RunTest25();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 26) {
			bool success = RunTest26();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 27) {
			bool success = RunTest27();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 28) {
			bool success = RunTest28();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 29) {
			bool success = RunTest29();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 30) {
			bool success = RunTest30();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 31) {
			bool success = RunTest31();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 34) {
			bool success = RunTest34();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 32) {
			bool success = RunTest32();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 33) {
			bool success = RunTest33();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 35) {
			bool success = RunTest35();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 36) {
			bool success = RunTest36();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 37) {
			bool success = RunTest37();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 38) {
			bool success = RunTest38();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 39) {
			bool success = RunTest39();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 41) {
			bool success = RunTest41();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 42) {
			bool success = RunTest42();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 44) {
			bool success = RunTest44();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 45) {
			bool success = RunTest45();
			SetExitCode(success ? 0 : 1);
			return;
		}
		if(test_id == 43) {
			bool approved = false;
			for(int i = 2; i < cmd.GetCount(); i++)
				approved |= cmd[i] == "--openrouter";
			if(!approved) {
				Cerr() << "Task 43 requires explicit --openrouter approval; no network request made.\n";
				SetExitCode(2);
				return;
			}
			bool success = RunTest43OpenRouter();
			SetExitCode(success ? 0 : 1);
			return;
		}
	}

	if(cmd.GetCount() >= 1 && (cmd[0] == "all-tests" || cmd[0] == "--test")) {
		bool all_ok = true;
		if(!RunTest15()) all_ok = false;
		if(!RunTest16()) all_ok = false;
		if(!RunTest17()) all_ok = false;
		if(!RunTest18()) all_ok = false;
		if(!RunTest19()) all_ok = false;
		if(!RunTest20()) all_ok = false;
		if(!RunTest21()) all_ok = false;
		if(!RunTest22()) all_ok = false;
		if(!RunTest23()) all_ok = false;
		if(!RunTest24()) all_ok = false;
		if(!RunTest25()) all_ok = false;
		if(!RunTest26()) all_ok = false;
		if(!RunTest27()) all_ok = false;
		if(!RunTest28()) all_ok = false;
		if(!RunTest29()) all_ok = false;
		if(!RunTest30()) all_ok = false;
		if(!RunTest31()) all_ok = false;
		if(!RunTest32()) all_ok = false;
		if(!RunTest33()) all_ok = false;
		if(!RunTest34()) all_ok = false;
		if(!RunTest35()) all_ok = false;
		if(!RunTest36()) all_ok = false;
		if(!RunTest37()) all_ok = false;
		if(!RunTest38()) all_ok = false;
		if(!RunTest39()) all_ok = false;
		if(!RunTest41()) all_ok = false;
		if(!RunTest42()) all_ok = false;
		if(!RunTest44()) all_ok = false;
		if(!RunTest45()) all_ok = false;
		if(!RunTest46()) all_ok = false;
		if(!RunTest52()) all_ok = false;
		if(!RunTest53()) all_ok = false;
		if(!RunTest54()) all_ok = false;
		if(!RunTest55()) all_ok = false;
		if(!RunTest56()) all_ok = false;
		if(!RunTest57()) all_ok = false;
		if(!RunTest58()) all_ok = false;
		if(!RunTest59()) all_ok = false;
		if(!RunTest60()) all_ok = false;
		if(!RunTest61()) all_ok = false;
		if(!RunTest62()) all_ok = false;
		if(!RunTest63()) all_ok = false;
		if(!RunTest64()) all_ok = false;
		if(!RunTest65()) all_ok = false;
		if(!RunTest66()) all_ok = false;
		if(!RunTest67()) all_ok = false;
		if(!RunTest68()) all_ok = false;
		if(!RunTest69()) all_ok = false;

		OpenAiCompatibleProvider provider;
		if(provider.LoadApiKey()) {
			String model = SelectModelFromAllowed(provider);
			if(!RunTest8(provider, model)) all_ok = false;
			if(!RunTest9(provider, model)) all_ok = false;
			if(!RunTest10(provider, model)) all_ok = false;
			if(!RunTest11(provider, model)) all_ok = false;
			if(!RunThinkingTest(provider, model)) all_ok = false;
		}
		else {
			Cout() << "Note: No API key available, online OpenRouter tests skipped.\n";
		}

		Cout() << "\n=======================================================\n";
		Cout() << "=== Test Summary: " << (all_ok ? "ALL TESTS PASSED" : "SOME TESTS FAILED") << " ===\n";
		Cout() << "=======================================================\n";
		SetExitCode(all_ok ? 0 : 1);
		return;
	}

	OpenAiCompatibleProvider provider;
	if(!provider.LoadApiKey()) {
		Cerr() << "Error: No OpenRouter API key found. Expected in ~/openrouter-apikey.txt or OPENROUTER_API_KEY\n";
		SetExitCode(1);
		return;
	}

	String model = SelectModelFromAllowed(provider);

	if(cmd.GetCount() >= 2 && cmd[0] == "test") {
		int test_id = ScanInt(cmd[1]);
		bool success = false;
		if(test_id == 8)
			success = RunTest8(provider, model);
		else if(test_id == 9)
			success = RunTest9(provider, model);
		else if(test_id == 10)
			success = RunTest10(provider, model);
		else if(test_id == 11)
			success = RunTest11(provider, model);
		else if(test_id == 12)
			success = RunThinkingTest(provider, model);
		else if(test_id == 15)
			success = RunTest15();
		else if(test_id == 16)
			success = RunTest16();
		else if(test_id == 17)
			success = RunTest17();
		else if(test_id == 18)
			success = RunTest18();
		else if(test_id == 19)
			success = RunTest19();
		else if(test_id == 20)
			success = RunTest20();
		else if(test_id == 21)
			success = RunTest21();
		else if(test_id == 22)
			success = RunTest22();
		else if(test_id == 23)
			success = RunTest23();
		else if(test_id == 24)
			success = RunTest24();
		else if(test_id == 25)
			success = RunTest25();
		else if(test_id == 26)
			success = RunTest26();
		else if(test_id == 27)
			success = RunTest27();
		else if(test_id == 28)
			success = RunTest28();
		else if(test_id == 29)
			success = RunTest29();
		else if(test_id == 30)
			success = RunTest30();
		else if(test_id == 31)
			success = RunTest31();
		else if(test_id == 32)
			success = RunTest32();
		else if(test_id == 33)
			success = RunTest33();
		else if(test_id == 34)
			success = RunTest34();
		else if(test_id == 35)
			success = RunTest35();
		else if(test_id == 36)
			success = RunTest36();
		else if(test_id == 37)
			success = RunTest37();
		else if(test_id == 38)
			success = RunTest38();
		else if(test_id == 39)
			success = RunTest39();
		else if(test_id == 41)
			success = RunTest41();
		else {
			Cerr() << "Unknown test id: " << test_id << "\n";
			SetExitCode(1);
			return;
		}
		SetExitCode(success ? 0 : 1);
		return;
	}

	String prompt = "Check what files are in the current directory and print a brief summary.";
	if(cmd.GetCount() > 0)
		prompt = cmd[0];

	Cout() << "Running SweAgent with prompt: " << prompt << "\n";
	Cout() << "Using model: " << model << "\n\n";

	Agent agent(10);
	agent.SetProvider(&provider);
	agent.config.model_name = model;
	agent.AddTool(new ShellTool);
	agent.AddTool(new FileReadTool);
	agent.AddTool(new FileWriteTool);
	agent.AddTool(new FileEditTool);
	agent.AddTool(new ListDirTool);
	agent.AddTool(new TodoWriteTool);
	agent.AddTool(new MemorySaveTool);
	agent.AddTool(new MemorySearchTool);
	agent.AddTool(new PlansTasksTool);
	agent.AddTool(new PlansTaskSetTool);
	agent.AddTool(new GitTool);
	agent.AddTool(new CronCreateTool);
	agent.AddTool(new CronListTool);
	agent.AddTool(new CronDeleteTool);
	agent.AddTool(new LspTool("clangd", "."));
	AttachOpenRouterLogger(agent);

	bool ok = agent.ExecuteTask(prompt);
	SetExitCode(ok ? 0 : 1);
}
