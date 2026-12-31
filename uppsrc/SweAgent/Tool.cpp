#include "SweAgent.h"
#ifdef PLATFORM_LINUX
#include <signal.h>
#endif

NAMESPACE_UPP

static ValueMap SweAgentToolJsonSchema(const ValueMap& properties, const ValueArray& required) {
	ValueMap schema;
	schema.Add("type", "object");
	schema.Add("properties", properties);
	schema.Add("required", required);
	return schema;
}

static ValueMap SweAgentStringParam(const String& description) {
	ValueMap p;
	p.Add("type", "string");
	p.Add("description", description);
	return p;
}

static ValueMap SweAgentNumberParam(const String& description) {
	ValueMap p;
	p.Add("type", "number");
	p.Add("description", description);
	return p;
}

// Read tools take absolute paths as given; relative ones stay under the session workspace.
// AppendFileName would splice "/abs/path" onto the workspace ("ws" + "/x" -> "ws/x"), which made
// every outside-workspace read fail with a misleading "file not found: <as asked>" (survey U1).
static String ResolveReadPath(const String& workspace_dir, const String& path) {
	if(IsFullPath(path))
		return path;
	return workspace_dir.IsEmpty() ? path : AppendFileName(workspace_dir, path);
}

// -----------------------------------------------------------------------------
// TtyTool
// -----------------------------------------------------------------------------
Vector<String> TtyTool::GetAliases() const {
	Vector<String> a;
	a.Add("serial");
	a.Add("console");
	return a;
}

String TtyTool::GetDescription() const {
	return "Read from and write to the serial console (tty) attached to this thread -- a unix socket "
	       "or a serial device. Send text verbatim (include \\n when the console needs Enter), then "
	       "the output received during the wait window comes back as the result. Read-only polls: "
	       "omit \"send\". The attachment is managed by the user (ctrl+p -> TTY attach); while no "
	       "tty is attached every call reports that.";
}

ValueMap TtyTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("send", SweAgentStringParam("Text to write to the tty, verbatim; include \\n if Enter is needed."));
	properties.Add("wait_ms", SweAgentNumberParam("Milliseconds to wait for console output before returning (default 1500, max 15000)."));
	ValueArray required;
	return SweAgentToolJsonSchema(properties, required);
}

Value TtyTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	if(!channel || channel->GetEndpoint().IsEmpty())
		return String("Error: no tty is attached to this thread. Attach one with ctrl+p -> \"TTY attach\" "
		              "(or launch SweAgentTui with --tty <endpoint>).");
	String send = AsString(args["send"]);
	// Absent-or-null must not depend on one null idiom: anything unparsable keeps the default.
	int wait_ms = 1500;
	Value wait_arg = args["wait_ms"];
	if(!wait_arg.Is<void>()) {
		int parsed = ScanInt(AsString(wait_arg));
		if(parsed > 0)
			wait_ms = Clamp(parsed, 0, 15000);
	}
	String error;
	if(!send.IsEmpty() && !channel->Write(send, error))
		return "Error: tty write failed: " + error;
	String out = channel->Drain(wait_ms);
	if(out.IsEmpty())
		out = "(no tty output)";
	if(send.IsEmpty())
		out = "tty output: " + out; // a poll reads better labeled than bare
	return out;
}

// -----------------------------------------------------------------------------
// AskQuestionTool
// -----------------------------------------------------------------------------
Vector<String> AskQuestionTool::GetAliases() const {
	Vector<String> a;
	a.Add("ask");
	a.Add("question");
	return a;
}

String AskQuestionTool::GetDescription() const {
	return "Ask the operator questions and receive their answers as this tool's result. Whenever you "
	       "need a decision, a confirmation or any input from the human, call this tool INSTEAD of "
	       "writing choices into your reply text. For ONE question put it in \"question\" (phrased as "
	       "it should appear to the operator) and, when there are discrete choices, one option per line "
	       "in \"options\" (short values, up to 12; omit it for a purely free-form question). When you "
	       "have SEVERAL related decisions, batch them in ONE call through \"questions\": a JSON array "
	       "like [{\"question\":\"...\",\"options\":[\"a\",\"b\"]}, ...] -- the operator then switches "
	       "between the questions and reviews an overview before submitting, and each answer comes back "
	       "numbered under its question. The operator picks options, types custom answers, or defers; "
	       "answers arrive verbatim. One batch can wait at a time.";
}

ValueMap AskQuestionTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("question", SweAgentStringParam("The question for the operator, phrased as it should appear in the questionnaire."));
	properties.Add("options", SweAgentStringParam("Selectable answers, one per line (2-12 short values). Omit for free-form input only."));
	properties.Add("questions", SweAgentStringParam("For several related questions in one ask: a JSON array of {\"question\": string, \"options\": array-or-newline-string} objects. Use this instead of question/options when batching."));
	// Neither field is schema-required: a batch carries its questions inside "questions" and
	// Execute() validates that exactly one of the two forms arrived.
	ValueArray required;
	return SweAgentToolJsonSchema(properties, required);
}

// The staged Core Split silently yields empty vectors in this tree -- hand-roll the line scan.
static Vector<String> OptionLines(const String& text) {
	Vector<String> lines;
	int start = 0;
	for(int i = 0; i <= text.GetCount(); i++) {
		if(i == text.GetCount() || text[i] == '\n') {
			String line = TrimBoth(text.Mid(start, i - start));
			if(!line.IsEmpty() && lines.GetCount() < 12)
				lines.Add(line);
			start = i + 1;
		}
	}
	return lines;
}

// One entry of the "questions" batch back to its newline-joined option text: arrays join with
// newlines, a plain string passes through for the OptionLines cleanup downstream.
static String QuestionOptionText(const Value& v) {
	if(v.Is<void>())
		return String();
	if(IsValueArray(v)) {
		ValueArray a = v;
		StringBuffer joined;
		for(int i = 0; i < a.GetCount(); i++) {
			if(i)
				joined << "\n";
			joined << AsString(a[i]);
		}
		return String(joined);
	}
	return AsString(v);
}

static Value sArgsValue(const ValueMap& m, const char* key, const char* fallback_key) {
	Value v = m[key];
	if(v.Is<void>() && fallback_key)
		v = m[fallback_key];
	return v;
}

Value AskQuestionTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	// Parameter validation FIRST: an unattached tool must report the bad call, not the missing
	// channel (the misordered variant sent users chasing a phantom operator problem).
	Vector<String> texts, options;
	if(!IsNull(args["questions"])) {
		Value parsed = ParseJSON(AsString(args["questions"]));
		if(!IsValueArray(parsed))
			return String("Error: 'questions' must be a JSON array of {\"question\", \"options\"} objects.");
		ValueArray batch = parsed;
		for(int i = 0; i < batch.GetCount() && texts.GetCount() < 12; i++) {
			if(!IsValueMap(batch[i]))
				return String("Error: every 'questions' entry must be an object with a \"question\" string.");
			ValueMap item(batch[i]);
			Value q = sArgsValue(item, "question", "text");
			if(q.Is<void>() || TrimBoth(AsString(q)).IsEmpty())
				return String("Error: every 'questions' entry needs a non-empty \"question\" string.");
			texts.Add(TrimBoth(AsString(q)));
			// Same cleanup as the single form: trim, drop empties, cap at 12 options.
			Vector<String> lines = OptionLines(QuestionOptionText(item["options"]));
			String option_text;
			for(int k = 0; k < lines.GetCount(); k++) {
				if(k)
					option_text << "\n";
				option_text << lines[k];
			}
			options.Add(option_text);
		}
		if(texts.IsEmpty())
			return String("Error: 'questions' is empty -- give it at least one {question, options} object.");
	}
	else { // single-question form
		String text = args["question"];
		if(text.IsEmpty())
			text = args["text"];
		if(TrimBoth(text).IsEmpty())
			return String("Error: missing required parameter 'question' (or a 'questions' batch).");
		texts.Add(TrimBoth(text));
		Vector<String> lines = OptionLines(IsNull(args["options"]) ? String() : AsString(args["options"]));
		String option_text;
		for(int k = 0; k < lines.GetCount(); k++) {
			if(k)
				option_text << "\n";
			option_text << lines[k];
		}
		options.Add(option_text);
	}
	// Copied out of the member so the const Execute may invoke it -- once the call is valid.
	Function<String(const Vector<String>&, const Vector<String>&)> raise = on_ask;
	if(!raise)
		return String("Error: this session has no operator channel for questions.");
	return raise(texts, options);
}

// -----------------------------------------------------------------------------
// ShellTool
// -----------------------------------------------------------------------------
Vector<String> ShellTool::GetAliases() const {
	Vector<String> a;
	a.Add("bash");
	return a;
}

String ShellTool::GetDescription() const {
	return "Execute a shell command with the selected workspace as the working directory. "
	       "Host access is unrestricted and not sandboxed.";
}

ValueMap ShellTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("command", SweAgentStringParam("Shell command to execute; the selected workspace is only the working directory, "
	                                             "with unrestricted host access and no sandbox."));
	ValueArray required;
	required.Add("command");
	return SweAgentToolJsonSchema(properties, required);
}

static void AppendShellOutput(String& output, const String& chunk, bool& truncated)
{
	const int max_output = 256 * 1024;
	int room = max_output - output.GetCount();
	if(room <= 0) {
		truncated = true;
		return;
	}
	int take = min(room, chunk.GetCount());
	if(take)
		output.Cat(~chunk, take);
	if(take < chunk.GetCount())
		truncated = true;
}

static void TerminateShell(LocalProcess& process, int pid)
{
#ifdef PLATFORM_LINUX
	if(pid > 0) {
		if(::kill(-pid, SIGTERM) < 0) {
			process.Kill();
			return;
		}
		int64 grace_end = msecs() + 500;
		while(process.IsRunning() && msecs() < grace_end)
			Sleep(10);
		if(process.IsRunning() && ::kill(-pid, SIGKILL) < 0)
			process.Kill();
		return;
	}
#endif
	process.Kill();
}

static String ShellQuote(const String& value)
{
	String quoted = "'";
	for(int i = 0; i < value.GetCount(); i++) {
		if(value[i] == '\'')
			quoted << "'\\''";
		else
			quoted.Cat(value[i]);
	}
	quoted << "'";
	return quoted;
}

void ShellTool::SetEnvironment(const String& name, const String& value)
{
	if(name.IsEmpty())
		return;
	for(int i = 0; i < name.GetCount(); i++)
		if(!IsAlNum(name[i]) && name[i] != '_')
			return;
	environment.Add(name + "=" + value);
}

Value ShellTool::Execute(const ValueMap& args, const String& workspace_dir) const
{
	return ExecuteCancellable(args, workspace_dir, nullptr);
}

Value ShellTool::ExecuteCancellable(const ValueMap& args, const String& workspace_dir,
	                                std::atomic<bool>* cancel) const {
	String command = args["command"];
	if(command.IsEmpty())
		command = args["cmd"];
	if(command.IsEmpty())
		return "Error: missing required parameter 'command'.";
	if(!environment.IsEmpty()) {
		String prefixed;
		for(const String& entry : environment) {
			int eq = entry.Find('=');
			if(eq > 0)
				prefixed << "export " << entry.Left(eq) << "=" << ShellQuote(entry.Mid(eq + 1)) << "; ";
		}
		command = prefixed + command;
	}

	LocalProcess process;
	Vector<String> shell_args;
	const char* shell = "bash";
#ifdef PLATFORM_LINUX
	Vector<String> args2;
	args2.Add("bash");
	args2.Add("-c");
	args2.Add(command);
	shell = "setsid";
	shell_args = pick(args2);
#else
	shell_args.Add("-c");
	shell_args.Add(command);
#endif
	const char* cd = workspace_dir.IsEmpty() ? NULL : ~workspace_dir;
	if(!process.Start2(shell, shell_args, NULL, cd))
		return "Error: failed to start shell.";

	int pid = 0;
#ifdef PLATFORM_LINUX
	pid = process.GetPid();
#endif
	int64 started = msecs();
	String out;
	bool truncated = false;
	while(process.IsRunning()) {
		String stdout_chunk, stderr_chunk;
		process.Read2(stdout_chunk, stderr_chunk);
		AppendShellOutput(out, stdout_chunk, truncated);
		AppendShellOutput(out, stderr_chunk, truncated);
		bool timed_out = timeout_seconds > 0 && msecs() - started >= (int64)timeout_seconds * 1000;
		if((cancel && cancel->load()) || timed_out) {
			TerminateShell(process, pid);
			String tail;
			process.Finish(tail);
			AppendShellOutput(out, tail, truncated);
			if(truncated)
				out << "\n[command output truncated]";
			return (timed_out ? "Error: shell command timed out after " + Format("%d", timeout_seconds) + " seconds.\n"
			                  : "Error: shell command cancelled.\n") + out;
		}
		Sleep(10);
	}
	String tail;
	int exit_code = process.Finish(tail);
	AppendShellOutput(out, tail, truncated);
	if(truncated)
		out << "\n[command output truncated]";
	if(exit_code != 0)
		return "Exit code " + Format("%d", exit_code) + ":\n" + out;
	return out.IsEmpty() ? "(command completed with no output)" : out;
}

// -----------------------------------------------------------------------------
// FileReadTool
// -----------------------------------------------------------------------------
Vector<String> FileReadTool::GetAliases() const {
	Vector<String> a;
	a.Add("view");
	return a;
}

String FileReadTool::GetDescription() const {
	return "Read the contents of a file with optional line offset and limit pagination.";
}

ValueMap FileReadTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("path", SweAgentStringParam("File path: relative to the workspace, or absolute."));
	properties.Add("offset", SweAgentNumberParam("Line to start reading from (1-indexed)."));
	properties.Add("limit", SweAgentNumberParam("Maximum number of lines to return (default 2000)."));
	ValueArray required;
	required.Add("path");
	return SweAgentToolJsonSchema(properties, required);
}

Value FileReadTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String path = args["path"];
	if(path.IsEmpty())
		path = args["file"];
	if(path.IsEmpty())
		return "Error: missing required parameter 'path'.";

	String full_path = ResolveReadPath(workspace_dir, path);
	if(!FileExists(full_path))
		return "Error: file not found: " + full_path;

	String content = LoadFile(full_path);
	if(content.IsVoid())
		return "Error: could not read file: " + full_path;

	Vector<String> lines = Split(content, '\n', false);
	int offset = 1;
	if(!IsNull(args["offset"]))
		offset = max(1, (int)args["offset"]);
	int limit = 2000;
	if(!IsNull(args["limit"]))
		limit = max(1, (int)args["limit"]);

	int start_idx = offset - 1;
	int end_idx = min(start_idx + limit, lines.GetCount());

	StringBuffer sb;
	int long_lines = 0;
	for(int i = start_idx; i < end_idx; i++) {
		String line = lines[i];
		if(line.GetCount() > 2000) {
			long_lines++;
			line = line.Mid(0, 2000) + "… [line truncated]";
		}
		sb << line << "\n";
	}

	String result = String(sb);
	if(end_idx < lines.GetCount() || long_lines > 0) {
		result << "\n[Hint: Showing lines " << offset << "-" << end_idx
		       << " of " << lines.GetCount() << ". Use offset=" << (end_idx + 1) << " to continue.]";
	}
	return result;
}

// -----------------------------------------------------------------------------
// FileWriteTool
// -----------------------------------------------------------------------------
Vector<String> FileWriteTool::GetAliases() const {
	Vector<String> a;
	a.Add("write");
	return a;
}

String FileWriteTool::GetDescription() const {
	return "Write content to a file, creating parent directories automatically if needed.";
}

ValueMap FileWriteTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("path", SweAgentStringParam("File path to write."));
	properties.Add("content", SweAgentStringParam("Content to write into the file."));
	ValueArray required;
	required.Add("path");
	required.Add("content");
	return SweAgentToolJsonSchema(properties, required);
}

Value FileWriteTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String path = args["path"];
	if(path.IsEmpty())
		return "Error: missing required parameter 'path'.";
	String content = args["content"];

	String full_path = workspace_dir.IsEmpty() ? path : AppendFileName(workspace_dir, path);
	RealizeDirectory(GetFileFolder(full_path));

	if(!SaveFile(full_path, content))
		return "Error: failed to write file: " + path;

	return "File written successfully: " + path;
}

// -----------------------------------------------------------------------------
// FileEditTool
// -----------------------------------------------------------------------------
Vector<String> FileEditTool::GetAliases() const {
	Vector<String> a;
	a.Add("edit");
	return a;
}

String FileEditTool::GetDescription() const {
	return "Replace text in an existing file or update its contents.";
}

ValueMap FileEditTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("path", SweAgentStringParam("File path to edit."));
	properties.Add("old_string", SweAgentStringParam("Exact text to find and replace."));
	properties.Add("new_string", SweAgentStringParam("Replacement text."));
	properties.Add("content", SweAgentStringParam("Full content if replacing entire file."));
	ValueArray required;
	required.Add("path");
	return SweAgentToolJsonSchema(properties, required);
}

Value FileEditTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String path = args["path"];
	if(path.IsEmpty())
		path = args["file"];
	if(path.IsEmpty())
		return "Error: missing required parameter 'path'.";

	String full_path = workspace_dir.IsEmpty() ? path : AppendFileName(workspace_dir, path);

	if(!IsNull(args["content"])) {
		RealizeDirectory(GetFileFolder(full_path));
		if(!SaveFile(full_path, String(args["content"])))
			return "Error: failed to write file: " + path;
		return "File written successfully: " + path;
	}

	String old_text = args["old_string"];
	String new_text = args["new_string"];
	if(old_text.IsEmpty()) {
		RealizeDirectory(GetFileFolder(full_path));
		if(!SaveFile(full_path, new_text))
			return "Error: failed to create file: " + path;
		return "File created successfully: " + path;
	}

	if(!FileExists(full_path))
		return "Error: file not found: " + path;

	String content = LoadFile(full_path);
	if(content.IsVoid())
		return "Error: could not read file: " + path;

	int pos = content.Find(old_text);
	if(pos < 0)
		return "Error: old_string not found in file: " + path;

	content = content.Left(pos) + new_text + content.Mid(pos + old_text.GetLength());
	if(!SaveFile(full_path, content))
		return "Error: failed to save modified file: " + path;

	return "File edited successfully: " + path;
}

// -----------------------------------------------------------------------------
// ListDirTool
// -----------------------------------------------------------------------------
Vector<String> ListDirTool::GetAliases() const {
	Vector<String> a;
	a.Add("ls");
	return a;
}

String ListDirTool::GetDescription() const {
	return "List directory contents with directories ending in '/'.";
}

ValueMap ListDirTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("path", SweAgentStringParam("Directory to list: relative to the workspace, or absolute (default: the workspace)."));
	ValueArray required;
	return SweAgentToolJsonSchema(properties, required);
}

Value ListDirTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String path = args["path"];
	if(path.IsEmpty())
		path = workspace_dir.IsEmpty() ? "." : workspace_dir;

	String full_path = ResolveReadPath(workspace_dir, path);
	if(!DirectoryExists(full_path))
		return "Error: directory not found: " + full_path;

	FindFile ff(AppendFileName(full_path, "*"));
	Vector<String> entries;
	while(ff) {
		String name = ff.GetName();
		if(name != "." && name != "..") {
			entries.Add(name + (ff.IsFolder() ? "/" : ""));
		}
		ff.Next();
	}
	Sort(entries);

	StringBuffer sb;
	for(int i = 0; i < entries.GetCount(); i++)
		sb << entries[i] << "\n";

	return String(sb);
}

END_UPP_NAMESPACE
