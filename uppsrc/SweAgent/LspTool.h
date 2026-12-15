#ifndef _SweAgent_LspTool_h_
#define _SweAgent_LspTool_h_

class LspTool : public Tool {
public:
	LspTool(const String& server_command, const String& root_path);
	virtual String GetName() const override { return "lsp"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;

private:
	static String UriToPath(const String& uri);
	static String FormatLocation(const Value& location);
	static String SeverityLabel(int severity);
	static String ExtractHoverText(const Value& contents);
	static String FormatCallItem(const Value& call, bool incoming);
	static void CollectSymbols(const Value& node, Vector<String>& out, int depth);

	mutable One<LspClient> client;
	String server_command;
	String root_path;
};

#endif
