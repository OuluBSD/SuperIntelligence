#ifndef _SweAgent_WebSearch_h_
#define _SweAgent_WebSearch_h_

class WebSearchClient {
public:
	static String GetEndpoint(const String& workspace_dir);
	static bool SetEndpoint(const String& workspace_dir, const String& url, String& error);
	static String Search(const String& endpoint, const String& query, int max_results, String& error);
};

class WebSearchTool : public Tool {
public:
	virtual String GetName() const override { return "web_search"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};

#endif
