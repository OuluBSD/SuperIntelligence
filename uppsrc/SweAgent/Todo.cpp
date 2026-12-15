#include "SweAgent.h"

NAMESPACE_UPP

struct TodoFile {
	Vector<TodoItem> todos;

	void Jsonize(JsonIO& json) {
		json("todos", todos);
	}
};

static ValueMap TodoStringParam(const String& description) {
	ValueMap p;
	p.Add("type", "string");
	p.Add("description", description);
	return p;
}

static ValueMap TodoToolJsonSchema(const ValueMap& properties, const ValueArray& required) {
	ValueMap schema;
	schema.Add("type", "object");
	schema.Add("properties", properties);
	schema.Add("required", required);
	return schema;
}

static String TodoIndexPrefix(int index) {
	return Format("%d. ", index);
}

bool TodoItem::IsValid(String& error) const {
	if(content.IsEmpty()) {
		error = "Todo item has empty content";
		return false;
	}
	if(status != "pending" && status != "in_progress" && status != "completed") {
		error = "Todo item has invalid status: " + status;
		return false;
	}
	if(priority != "high" && priority != "medium" && priority != "low") {
		error = "Todo item has invalid priority: " + priority;
		return false;
	}
	return true;
}

String TodoItem::ToString() const {
	return "[" + status + "] (" + priority + ") " + content;
}

String TodoStore::GetStorePath(const String& workspace_dir) {
	String base = workspace_dir.IsEmpty() ? String(".") : workspace_dir;
	return AppendFileName(base, AppendFileName(".sweagent", "todos.json"));
}

bool TodoStore::Load(const String& workspace_dir, Vector<TodoItem>& todos) {
	todos.Clear();
	String path = GetStorePath(workspace_dir);
	if(!FileExists(path))
		return true;
	String content = LoadFile(path);
	if(content.IsVoid())
		return false;
	TodoFile file;
	if(!LoadFromJson(file, content))
		return false;
	todos = clone(file.todos);
	return true;
}

bool TodoStore::Save(const String& workspace_dir, const Vector<TodoItem>& todos) {
	String path = GetStorePath(workspace_dir);
	RealizeDirectory(GetFileFolder(path));
	TodoFile f;
	f.todos = clone(todos);
	return SaveFile(path, StoreAsJson(f));
}

String TodoStore::Format(const Vector<TodoItem>& todos) {
	if(todos.IsEmpty())
		return "No todos. All tasks completed or list cleared.";
	StringBuffer sb;
	for(int i = 0; i < todos.GetCount(); i++)
		sb << TodoIndexPrefix(i + 1) << todos[i].ToString() << "\n";
	return String(sb);
}

bool TodoStore::Validate(const Value& todos_value, Vector<TodoItem>& parsed, String& error) {
	parsed.Clear();
	error.Clear();
	if(!todos_value.Is<ValueArray>()) {
		error = "Error: 'todos' must be an array of todo objects.";
		return false;
	}
	ValueArray arr = todos_value;
	if(arr.GetCount() > 100) {
		error = "Error: too many todos (max 100).";
		return false;
	}
	for(int i = 0; i < arr.GetCount(); i++) {
		Value item = arr[i];
		if(!item.Is<ValueMap>()) {
			error = Upp::Format("Error: todo item %d is not an object.", i + 1);
			return false;
		}
		ValueMap m = item;
		TodoItem ti;
		ti.content = AsString(m["content"]);
		ti.status = AsString(m["status"]);
		ti.priority = AsString(m["priority"]);
		String item_error;
		if(!ti.IsValid(item_error)) {
			error = Upp::Format("Error: todo item %d: ", i + 1) + item_error;
			return false;
		}
		parsed.Add(ti);
	}
	return true;
}

Vector<String> TodoWriteTool::GetAliases() const {
	Vector<String> a;
	a.Add("todoWrite");
	a.Add("todos");
	return a;
}

String TodoWriteTool::GetDescription() const {
	return "Persist the full task todo list state. Pass the complete list every time: items with content, status (pending, in_progress, completed) and priority (high, medium, low). Returns the stored list.";
}

ValueMap TodoWriteTool::GetParametersSchema() const {
	ValueMap item_properties;
	item_properties.Add("content", TodoStringParam("Task description, non-empty."));
	item_properties.Add("status", TodoStringParam("One of: pending, in_progress, completed."));
	item_properties.Add("priority", TodoStringParam("One of: high, medium, low."));
	ValueArray item_required;
	item_required.Add("content");
	item_required.Add("status");
	item_required.Add("priority");

	ValueMap item_schema;
	item_schema.Add("type", "object");
	item_schema.Add("properties", item_properties);
	item_schema.Add("required", item_required);

	ValueMap todos_param;
	todos_param.Add("type", "array");
	todos_param.Add("description", "Complete todo list state to persist.");
	todos_param.Add("items", item_schema);

	ValueMap properties;
	properties.Add("todos", todos_param);
	ValueArray required;
	required.Add("todos");
	return TodoToolJsonSchema(properties, required);
}

Value TodoWriteTool::Execute(const ValueMap& args, const String& workspace_dir) const {
	Value todos_v = args["todos"];
	if(todos_v.IsVoid())
		return "Error: missing required parameter 'todos'.";
	Vector<TodoItem> parsed;
	String error;
	if(!TodoStore::Validate(todos_v, parsed, error))
		return error;
	if(!TodoStore::Save(workspace_dir, parsed))
		return "Error: failed to save todo state.";
	return "Todo list updated:\n" + TodoStore::Format(parsed);
}

END_UPP_NAMESPACE
