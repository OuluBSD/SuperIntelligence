#include "SweAgent.h"

NAMESPACE_UPP

#include "LspClient.h"
#include "LspTool.h"

static ValueMap LspToolJsonSchema(const ValueMap& properties, const ValueArray& required) {
	ValueMap schema;
	schema.Add("type", "object");
	schema.Add("properties", properties);
	schema.Add("required", required);
	return schema;
}

static ValueMap LspStringParam(const String& description) {
	ValueMap p;
	p.Add("type", "string");
	p.Add("description", description);
	return p;
}

static ValueMap LspNumberParam(const String& description) {
	ValueMap p;
	p.Add("type", "number");
	p.Add("description", description);
	return p;
}

static String LspLanguageForPath(const String& path) {
	String ext = ToLower(GetFileExt(path));
	if(ext == ".h" || ext == ".hpp" || ext == ".hh" || ext == ".hxx"
	|| ext == ".cpp" || ext == ".cc" || ext == ".cxx" || ext == ".c")
		return "cpp";
	return "plaintext";
}

static String LspAsText(const Value& v) {
	return v.IsVoid() || IsNull(v) ? String() : AsString(v);
}

LspTool::LspTool(const String& server_command, const String& root_path)
	: server_command(server_command), root_path(root_path)
{
}

Vector<String> LspTool::GetAliases() const {
	Vector<String> a;
	a.Add("lsp_tool");
	return a;
}

String LspTool::GetDescription() const {
	return "Language-server queries over the workspace source code (clangd). Operations: hover, "
	       "goToDefinition, findReferences, documentSymbol, workspaceSymbol, goToImplementation, "
	       "incomingCalls, outgoingCalls, diagnostics, codeActions. Line and character are 1-based. "
	       "Requires 'path' for most operations; 'query' is required for workspaceSymbol.";
}

ValueMap LspTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("operation", LspStringParam("One of: hover, goToDefinition, findReferences, "
		"documentSymbol, workspaceSymbol, goToImplementation, incomingCalls, outgoingCalls, "
		"diagnostics, codeActions."));
	properties.Add("path", LspStringParam("File path relative to the workspace (required except for workspaceSymbol)."));
	properties.Add("line", LspNumberParam("1-based line in the file."));
	properties.Add("character", LspNumberParam("1-based character on the line."));
	properties.Add("query", LspStringParam("Symbol query for workspaceSymbol."));
	ValueArray required;
	required.Add("operation");
	return LspToolJsonSchema(properties, required);
}

Value LspTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	static const char *known_operations[] = {
		"hover", "goToDefinition", "findReferences", "documentSymbol",
		"workspaceSymbol", "goToImplementation", "incomingCalls",
		"outgoingCalls", "diagnostics", "codeActions"
	};
	String operation = AsString(args["operation"]);
	if(operation.IsEmpty())
		return "Error: missing required parameter 'operation'.";
	bool known = false;
	for(int i = 0; i < (int)(sizeof(known_operations) / sizeof(known_operations[0])); i++)
		if(operation == known_operations[i])
			known = true;
	if(!known)
		return "Error: unknown operation '" + operation + "'.";

	if(!client) {
		client.Create();
		if(!client->Start(server_command))
			return "Error: " + client->GetError();		String root = root_path.IsEmpty()
			? (workspace_dir.IsEmpty() ? String(".") : workspace_dir)
			: root_path;
		if(!client->Initialize(root, 30000))
			return "Error: " + client->GetError();
	}

	String path;
	String full_path;
	if(operation != "workspaceSymbol") {
		path = AsString(args["path"]);
		if(path.IsEmpty())
			return "Error: missing required parameter 'path' for operation '" + operation + "'.";
		full_path = workspace_dir.IsEmpty() ? path : AppendFileName(workspace_dir, path);
		if(!FileExists(full_path))
			return "Error: file not found: " + path;
		if(!client->IsOpen(full_path)) {
			String text = LoadFile(full_path);
			if(text.IsVoid())
				return "Error: could not read file: " + path;
			client->DidOpen(full_path, text, LspLanguageForPath(path));
		}
	}

	int line0 = 0;
	int char0 = 0;
	if(!IsNull(args["line"]))
		line0 = max(0, (int)args["line"] - 1);
	if(!IsNull(args["character"]))
		char0 = max(0, (int)args["character"] - 1);
	ValueMap position;
	position.Add("line", line0);
	position.Add("character", char0);
	ValueMap td;
	td.Add("uri", "file://" + full_path);

	Value result;
	if(operation == "hover") {
		ValueMap params;
		params.Add("textDocument", Value(td));
		params.Add("position", Value(position));
		result = client->Request("textDocument/hover", Value(params), 30000);
		if(result.IsVoid())
			return "Error: " + client->GetError();
		if(result.IsNull())
			return "No hover information.";
		return ExtractHoverText(result["contents"]);
	}
	if(operation == "goToDefinition") {
		ValueMap params;
		params.Add("textDocument", Value(td));
		params.Add("position", Value(position));
		result = client->Request("textDocument/definition", Value(params), 30000);
		if(result.IsVoid())
			return "Error: " + client->GetError();
		if(result.IsNull() || result.GetCount() == 0)
			return "No definition found.";
		if(result.Is<ValueArray>()) {
			Vector<String> lines;
			for(int i = 0; i < result.GetCount(); i++)
				lines.Add(FormatLocation(result[i]));
			return Join(lines, "\n");
		}
		return FormatLocation(result);
	}
	if(operation == "goToImplementation") {
		ValueMap params;
		params.Add("textDocument", Value(td));
		params.Add("position", Value(position));
		result = client->Request("textDocument/implementation", Value(params), 30000);
		if(result.IsVoid())
			return "Error: " + client->GetError();
		if(result.IsNull() || result.GetCount() == 0)
			return "No implementation found.";
		if(result.Is<ValueArray>()) {
			Vector<String> lines;
			for(int i = 0; i < result.GetCount(); i++)
				lines.Add(FormatLocation(result[i]));
			return Join(lines, "\n");
		}
		return FormatLocation(result);
	}
	if(operation == "findReferences") {
		ValueMap context;
		context.Add("includeDeclaration", true);
		ValueMap params;
		params.Add("textDocument", Value(td));
		params.Add("position", Value(position));
		params.Add("context", Value(context));
		result = client->Request("textDocument/references", Value(params), 30000);
		if(result.IsVoid())
			return "Error: " + client->GetError();
		if(result.IsNull() || result.GetCount() == 0)
			return "No references found.";
		Vector<String> lines;
		for(int i = 0; i < result.GetCount(); i++)
			lines.Add(FormatLocation(result[i]));
		return Join(lines, "\n");
	}
	if(operation == "documentSymbol") {
		ValueMap params;
		params.Add("textDocument", Value(td));
		result = client->Request("textDocument/documentSymbol", Value(params), 30000);
		if(result.IsVoid())
			return "Error: " + client->GetError();
		if(result.IsNull() || result.GetCount() == 0)
			return "No symbols.";
		Vector<String> lines;
		for(int i = 0; i < result.GetCount(); i++)
			CollectSymbols(result[i], lines, 0);
		if(lines.GetCount() == 0)
			return "No symbols.";
		return Join(lines, "\n");
	}
	if(operation == "workspaceSymbol") {
		String query = AsString(args["query"]);
		if(query.IsEmpty())
			return "Error: missing required parameter 'query' for workspaceSymbol.";
		ValueMap params;
		params.Add("query", query);
		result = client->Request("workspace/symbol", Value(params), 30000);
		if(result.IsVoid())
			return "Error: " + client->GetError();
		if(result.IsNull() || result.GetCount() == 0)
			return "No symbols matching query.";
		Vector<String> lines;
		for(int i = 0; i < result.GetCount(); i++) {
			Value sym = result[i];
			int kind = IsNull(sym["kind"]) ? 0 : (int)sym["kind"];
			lines.Add(LspAsText(sym["name"]) + " [kind " + Format("%d", kind) + "] at "
				+ FormatLocation(sym["location"]));
		}
		return Join(lines, "\n");
	}
	if(operation == "incomingCalls" || operation == "outgoingCalls") {
		bool incoming = operation == "incomingCalls";
		ValueMap prep;
		prep.Add("textDocument", Value(td));
		prep.Add("position", Value(position));
		result = client->Request("textDocument/prepareCallHierarchy", Value(prep), 30000);
		if(result.IsVoid())
			return "Error: " + client->GetError();
		if(result.IsNull() || result.GetCount() == 0)
			return "No call hierarchy item at position.";
		Value item = result.Is<ValueArray>() ? result[0] : result;
		ValueMap step;
		step.Add("item", item);
		result = client->Request(incoming ? "callHierarchy/incomingCalls" : "callHierarchy/outgoingCalls",
			Value(step), 30000);
		if(result.IsVoid())
			return "Error: " + client->GetError();
		if(result.IsNull() || result.GetCount() == 0)
			return incoming ? "No incoming calls." : "No outgoing calls.";
		Vector<String> lines;
		for(int i = 0; i < result.GetCount(); i++)
			lines.Add(FormatCallItem(result[i], incoming));
		return Join(lines, "\n");
	}
	if(operation == "diagnostics") {
		Vector<Value> notifications = client->DrainNotifications();
		String target = "file://" + full_path;
		Vector<String> lines;
		for(int i = 0; i < notifications.GetCount(); i++) {
			Value n = notifications[i];
			if(LspAsText(n["method"]) != "textDocument/publishDiagnostics")
				continue;
			Value params = n["params"];
			String uri = LspAsText(params["uri"]);
			if(!path.IsEmpty() && uri != target)
				continue;
			String shown = path.IsEmpty() ? UriToPath(uri) : path;
			Value diags = params["diagnostics"];
			for(int j = 0; j < diags.GetCount(); j++) {
				Value d = diags[j];
				int line = 0;
				int ch = 0;
				Value start = d["range"]["start"];
				if(!IsNull(start)) {
					if(!IsNull(start["line"]))
						line = (int)start["line"];
					if(!IsNull(start["character"]))
						ch = (int)start["character"];
				}
				int severity = IsNull(d["severity"]) ? 0 : (int)d["severity"];
				lines.Add(shown + ":" + Format("%d", line + 1) + ":" + Format("%d", ch + 1)
					+ ": " + SeverityLabel(severity) + " " + LspAsText(d["message"]));
			}
		}
		if(lines.GetCount() == 0)
			return path.IsEmpty() ? "No diagnostics reported."
				: "No diagnostics reported for " + path + ".";
		return Join(lines, "\n");
	}
	if(operation == "codeActions") {
		ValueMap range;
		range.Add("start", Value(position));
		range.Add("end", Value(position));
		ValueMap context;
		ValueArray diagnostics;
		context.Add("diagnostics", Value(diagnostics));
		ValueMap params;
		params.Add("textDocument", Value(td));
		params.Add("range", Value(range));
		params.Add("context", Value(context));
		result = client->Request("textDocument/codeAction", Value(params), 30000);
		if(result.IsVoid())
			return "Error: " + client->GetError();
		if(result.IsNull() || result.GetCount() == 0)
			return "No code actions.";
		Vector<String> lines;
		for(int i = 0; i < result.GetCount(); i++)
			lines.Add(LspAsText(result[i]["title"]));
		return Join(lines, "\n");
	}
	return String();
}

String LspTool::UriToPath(const String& uri) {
	return uri.StartsWith("file://") ? uri.Mid(7) : uri;
}

String LspTool::FormatLocation(const Value& location) {
	String uri = LspAsText(location["uri"]);
	int line = 0;
	int ch = 0;
	Value start = location["range"]["start"];
	if(!IsNull(start)) {
		if(!IsNull(start["line"]))
			line = (int)start["line"];
		if(!IsNull(start["character"]))
			ch = (int)start["character"];
	}
	return UriToPath(uri) + ":" + Format("%d", line + 1) + ":" + Format("%d", ch + 1);
}

String LspTool::SeverityLabel(int severity) {
	switch(severity) {
	case 1:
		return "error";
	case 2:
		return "warning";
	case 3:
		return "information";
	case 4:
		return "hint";
	}
	return "severity " + Format("%d", severity);
}

String LspTool::ExtractHoverText(const Value& contents) {
	if(contents.Is<ValueArray>()) {
		Vector<String> parts;
		for(int i = 0; i < contents.GetCount(); i++) {
			String s = ExtractHoverText(contents[i]);
			if(!s.IsEmpty())
				parts.Add(s);
		}
		return Join(parts, "\n");
	}
	if(contents.Is<ValueMap>())
		return LspAsText(contents["value"]);
	return LspAsText(contents);
}

String LspTool::FormatCallItem(const Value& call, bool incoming) {
	Value side = call[incoming ? "from" : "to"];
	Value loc = side;
	Value location = side["location"];
	if(!location.IsVoid() && !IsNull(location))
		loc = location;
	return LspAsText(side["name"]) + " at " + FormatLocation(loc);
}

void LspTool::CollectSymbols(const Value& node, Vector<String>& out, int depth) {
	int kind = IsNull(node["kind"]) ? 0 : (int)node["kind"];
	out.Add(String(' ', 2 * depth) + "[" + Format("%d", kind) + "] " + LspAsText(node["name"]));
	Value children = node["children"];
	if(!children.IsVoid() && !IsNull(children)) {
		for(int i = 0; i < children.GetCount(); i++)
			CollectSymbols(children[i], out, depth + 1);
	}
}

END_UPP_NAMESPACE
