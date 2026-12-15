#ifndef _SweAgent_GitTool_h_
#define _SweAgent_GitTool_h_

class GitTool : public Tool {
public:
	virtual String GetName() const override { return "git"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};

#endif
