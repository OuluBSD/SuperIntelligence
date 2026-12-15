#include "SweAgent.h"

NAMESPACE_UPP

#include "WebSearch.h"

static const char *WebSearchDefaultEndpoint = "https://lite.duckduckgo.com/lite/";

struct WebSearchEndpointFile {
	String endpoint;

	void Jsonize(JsonIO& json) {
		json("endpoint", endpoint);
	}
};

static ValueMap WebSearchJsonSchema(const ValueMap& properties, const ValueArray& required) {
	ValueMap schema;
	schema.Add("type", "object");
	schema.Add("properties", properties);
	schema.Add("required", required);
	return schema;
}

static ValueMap WebSearchStringParam(const String& description) {
	ValueMap p;
	p.Add("type", "string");
	p.Add("description", description);
	return p;
}

static ValueMap WebSearchNumberParam(const String& description) {
	ValueMap p;
	p.Add("type", "number");
	p.Add("description", description);
	return p;
}

static String WebSearchStorePath(const String& workspace_dir) {
	String base = workspace_dir.IsEmpty() ? String(".") : workspace_dir;
	return AppendFileName(base, AppendFileName(".sweagent", "websearch.json"));
}

static String WebSearchAsText(const Value& v) {
	return v.IsVoid() || IsNull(v) ? String() : AsString(v);
}

static String WebSearchStripTags(const String& s) {
	String out;
	bool in_tag = false;
	for(int i = 0; i < s.GetCount(); i++) {
		char c = s[i];
		if(c == '<') {
			in_tag = true;
			continue;
		}
		if(c == '>') {
			in_tag = false;
			continue;
		}
		if(!in_tag)
			out.Cat(c);
	}
	return out;
}

static void WebSearchAddEntry(Vector<String>& entries, Vector<String>& seen, int& remaining,
	const String& title, const String& url, const String& snippet) {
	if(remaining <= 0)
		return;
	if(url.IsEmpty())
		return;
	for(int i = 0; i < seen.GetCount(); i++)
		if(seen[i] == url)
			return;
	seen.Add(url);
	String entry = Format("%d. %s", seen.GetCount(), title) + "\n    " + url;
	if(!snippet.IsEmpty())
		entry << "\n    " << snippet;
	entries.Add(entry);
	remaining--;
}

static void WebSearchParseHtml(const String& resp, Vector<String>& entries, Vector<String>& seen,
	int& remaining) {
	Vector<String> lines = Split(resp, '\n', false);
	for(int i = 0; i < lines.GetCount() && remaining > 0; i++) {
		String line = lines[i];
		int href_pos = line.Find("href=\"");
		if(href_pos < 0)
			continue;
		int url_start = href_pos + 6;
		int url_end = line.Find("\"", url_start);
		if(url_end < 0)
			continue;
		String url = line.Mid(url_start, url_end - url_start);
		if(url.IsEmpty() || url.StartsWith("#"))
			continue;
		int end_a = line.Find("</a>", url_end);
		String title;
		if(end_a >= 0) {
			String seg = line.Mid(url_end, end_a - url_end);
			int gt = seg.ReverseFind('>');
			if(gt >= 0)
				title = WebSearchStripTags(seg.Mid(gt + 1));
		}
		String snippet;
		for(int j = i + 1; j < lines.GetCount(); j++) {
			if(lines[j].Find("href=") >= 0)
				break;
			String text = TrimBoth(WebSearchStripTags(lines[j]));
			if(text.IsEmpty())
				continue;
			snippet = text;
			break;
		}
		if(snippet.GetCount() > 200)
			snippet = snippet.Left(200);
		WebSearchAddEntry(entries, seen, remaining, title, url, snippet);
	}
}

static void WebSearchParseJson(const String& resp, Vector<String>& entries, Vector<String>& seen,
	int& remaining) {
	Value root;
	bool ok = true;
	try {
		root = ParseJSON(resp);
	}
	catch(...) {
		ok = false;
	}
	if(!ok || !root.Is<ValueMap>())
		return;
	ValueMap m = root;
	Value results = m["results"];
	if(!results.Is<ValueArray>())
		return;
	for(int i = 0; i < results.GetCount() && remaining > 0; i++) {
		Value item = results[i];
		WebSearchAddEntry(entries, seen, remaining,
			WebSearchAsText(item["title"]),
			WebSearchAsText(item["url"]),
			WebSearchAsText(item["snippet"]));
	}
}

String WebSearchClient::GetEndpoint(const String& workspace_dir) {
	String path = WebSearchStorePath(workspace_dir);
	if(!FileExists(path))
		return String();
	String content = LoadFile(path);
	if(content.IsVoid())
		return String();
	WebSearchEndpointFile f;
	if(!LoadFromJson(f, ~content))
		return String();
	return f.endpoint;
}

bool WebSearchClient::SetEndpoint(const String& workspace_dir, const String& url, String& error) {
	error.Clear();
	if(!url.IsEmpty() && !url.StartsWith("http://") && !url.StartsWith("https://")) {
		error = "Web search endpoint must be an http(s) URL";
		return false;
	}
	String path = WebSearchStorePath(workspace_dir);
	if(url.IsEmpty()) {
		FileDelete(path);
		return true;
	}
	RealizeDirectory(GetFileFolder(path));
	WebSearchEndpointFile f;
	f.endpoint = url;
	if(!SaveFile(path, StoreAsJson(f))) {
		error = "Failed to save web search endpoint";
		return false;
	}
	return true;
}

String WebSearchClient::Search(const String& endpoint, const String& query, int max_results,
	String& error) {
	error.Clear();
	String q = TrimBoth(query);
	if(q.IsEmpty()) {
		error = "Web search query is empty";
		return String();
	}
	String url = endpoint.IsEmpty() ? String(WebSearchDefaultEndpoint) : endpoint;
	url << (url.Find('?') < 0 ? "?" : "&") << "q=" << UrlEncode(q);
	HttpRequest req(url);
	req.RequestTimeout(30000);
	String resp = req.Execute();
	if(!req.IsSuccess()) {
		if(req.IsError())
			error = "Web search request failed: " + req.GetErrorDesc();
		else
			error = Format("Web search returned HTTP %d", req.GetStatusCode());
		return String();
	}

	Vector<String> entries;
	Vector<String> seen;
	int remaining = max_results;

	if(resp.GetCount() > 0 && resp[0] == '{')
		WebSearchParseJson(resp, entries, seen, remaining);
	if(entries.IsEmpty())
		WebSearchParseHtml(resp, entries, seen, remaining);

	if(entries.IsEmpty()) {
		error = "No search results.";
		return String();
	}
	return Join(entries, "\n\n");
}

Vector<String> WebSearchTool::GetAliases() const {
	Vector<String> a;
	a.Add("search_web");
	return a;
}

String WebSearchTool::GetDescription() const {
	return "Web search via a configurable HTTP endpoint (default DuckDuckGo lite, or a JSON results API). "
	       "Parameters: query (string, required), max_results (number, optional, default 5), "
	       "operation (string, optional: 'search' or 'set_endpoint'). For operation 'set_endpoint' "
	       "the parameter 'endpoint' (string) is stored persistently; empty endpoint restores the default.";
}

ValueMap WebSearchTool::GetParametersSchema() const {
	ValueMap properties;
	properties.Add("operation", WebSearchStringParam("'search' (default) or 'set_endpoint'."));
	properties.Add("query", WebSearchStringParam("Search query text."));
	properties.Add("max_results", WebSearchNumberParam("Maximum number of results (default 5)."));
	properties.Add("endpoint", WebSearchStringParam("Web search endpoint URL for set_endpoint; empty restores the default."));
	ValueArray required;
	return WebSearchJsonSchema(properties, required);
}

Value WebSearchTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	String operation = AsString(args["operation"]);
	if(operation.IsEmpty())
		operation = "search";
	if(operation == "set_endpoint") {
		String url = AsString(args["endpoint"]);
		String error;
		if(!WebSearchClient::SetEndpoint(workspace_dir, url, error))
			return "Error: " + error;
		return url.IsEmpty() ? Value("Web search endpoint reset to default.")
			: Value("Web search endpoint set: " + url);
	}
	if(operation == "search") {
		String query = AsString(args["query"]);
		if(query.IsEmpty())
			return "Error: missing required parameter 'query'.";
		int max_results = 5;
		if(!IsNull(args["max_results"]))
			max_results = max(1, (int)args["max_results"]);
		String error;
		String result = WebSearchClient::Search(WebSearchClient::GetEndpoint(workspace_dir),
			query, max_results, error);
		if(!error.IsEmpty())
			return "Error: " + error;
		return result;
	}
	return "Error: unknown operation '" + operation + "'.";
}

END_UPP_NAMESPACE
