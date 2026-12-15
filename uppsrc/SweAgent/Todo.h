#ifndef _SweAgent_Todo_h_
#define _SweAgent_Todo_h_

struct TodoItem : Moveable<TodoItem> {
	String content;
	String status;
	String priority;

	void Jsonize(JsonIO& json) {
		json("content", content)
			("status", status)
			("priority", priority);
	}
	bool IsValid(String& error) const;
	String ToString() const;
};

class TodoStore {
public:
	static String GetStorePath(const String& workspace_dir);
	static bool Load(const String& workspace_dir, Vector<TodoItem>& todos);
	static bool Save(const String& workspace_dir, const Vector<TodoItem>& todos);
	static String Format(const Vector<TodoItem>& todos);
	static bool Validate(const Value& todos_value, Vector<TodoItem>& parsed, String& error);
};

class TodoWriteTool : public Tool {
public:
	virtual String GetName() const override { return "todo_write"; }
	virtual Vector<String> GetAliases() const override;
	virtual String GetDescription() const override;
	virtual ValueMap GetParametersSchema() const override;
	virtual Value Execute(const ValueMap& args, const String& workspace_dir) const override;
};

#endif
