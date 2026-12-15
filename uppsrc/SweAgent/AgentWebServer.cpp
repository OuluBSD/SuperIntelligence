#include "SweAgent.h"
#include "AgentWebServer.h"

NAMESPACE_UPP

static String WebJsonEscape(const Value& v) {
	return AsJSON(v);
}

AgentWebServer::AgentWebServer(Agent& a, int port_)
	: agent(&a)
	, port(port_)
	, running(false)
{
	cli.Create();
	cli->SetAgent(&a);
}

bool AgentWebServer::Start() {
	if(!listener.Listen(port, 5))
		return false;
	running = true;
	return true;
}

void AgentWebServer::Stop() {
	running = false;
	listener.Close();
}

bool AgentWebServer::IsRunning() const {
	return running;
}

bool AgentWebServer::PollRequest(int timeout_ms) {
	if(!running)
		return false;
	listener.Timeout(timeout_ms);
	TcpSocket client;
	client.Timeout(5000);
	if(!client.Accept(listener))
		return false;

	String request_line = client.GetLine();
	String headers;
	for(;;) {
		String line = client.GetLine();
		if(line.IsEmpty())
			break;
		headers << line << "\n";
	}
	int content_length = 0;
	Vector<String> header_lines = Split(headers, '\n', true);
	for(int i = 0; i < header_lines.GetCount(); i++) {
		String h = header_lines[i];
		int colon = h.Find(":");
		if(colon <= 0)
			continue;
		String name = TrimBoth(h.Left(colon));
		if(name == "Content-Length" || name == "content-length")
			content_length = ScanInt(TrimBoth(h.Mid(colon + 1)));
	}

	Vector<String> rl = Split(request_line, ' ', true);
	String method = rl.GetCount() > 0 ? rl[0] : String();
	String full_path = rl.GetCount() > 1 ? rl[1] : String();
	String path = full_path;
	int qmark = path.Find("?");
	if(qmark >= 0)
		path = path.Left(qmark);
	String body = content_length > 0 ? client.GetAll(content_length) : String();

	int status_code = 200;
	String response_body = HandleRequest(method, path, body, status_code);

	String type = path == "/" ? "text/html; charset=utf-8" : "application/json";
	StringBuffer resp;
	resp << "HTTP/1.1 " << (status_code == 200 ? "200 OK" : (status_code == 400 ? "400 Bad Request" : "404 Not Found"))
		<< "\r\nContent-Type: " << type << "\r\nContent-Length: "
		<< response_body.GetCount() << "\r\nConnection: close\r\n\r\n" << response_body;
	client.PutAll(String(resp));
	client.Close();
	return true;
}

void AgentWebServer::RunLoop() {
	while(running)
		PollRequest(500);
}

String AgentWebServer::GetChatPage() {
	return
		"<!DOCTYPE html>\n"
		"<html>\n"
		"<head><meta charset=\"utf-8\"><title>SweAgent Web</title>\n"
		"<style>\n"
		"body{font-family:sans-serif;max-width:820px;margin:24px auto;padding:0 12px;}\n"
		"#log{border:1px solid #ccc;height:360px;overflow-y:auto;padding:8px;white-space:pre-wrap;font-size:14px;}\n"
		"#task{width:70%;}button{padding:4px 12px;}\n"
		".sessions{font-size:13px;color:#555;margin:6px 0;}\n"
		"</style></head>\n"
		"<body>\n"
		"<h2>SweAgent Web UI</h2>\n"
		"<div class=\"sessions\">Sessions: <span id=\"sessions\"></span></div>\n"
		"<div id=\"log\"></div>\n"
		"<p><input id=\"task\" placeholder=\"Describe a task...\"><button onclick=\"runTask()\">Run</button></p>\n"
		"<p><input id=\"newid\" placeholder=\"session id\"><button onclick=\"newSession()\">New session</button>\n"
		"<button onclick=\"loadSessions()\">Refresh sessions</button></p>\n"
		"<script>\n"
		"function addLog(t){var d=document.getElementById('log');d.textContent+=t+'\\n';d.scrollTop=d.scrollHeight;}\n"
		"function runTask(){var t=document.getElementById('task').value;if(!t)return;addLog('> '+t);\n"
		"fetch('/api/task',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({task:t})})\n"
		".then(function(r){return r.json();}).then(function(j){addLog(j.output||('error: '+(j.error||'')));}).catch(function(e){addLog('request failed: '+e);});}\n"
		"function newSession(){var i=document.getElementById('newid').value;if(!i)return;\n"
		"fetch('/api/session',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({id:i})})\n"
		".then(function(r){return r.json();}).then(function(j){addLog(j.output||('error: '+(j.error||'')));loadSessions();});}\n"
		"function loadSessions(){fetch('/api/sessions').then(function(r){return r.json();})\n"
		".then(function(j){document.getElementById('sessions').textContent=(j.sessions||[]).join(', ')||'(none)';});}\n"
		"loadSessions();\n"
		"</script></body></html>\n";
}

String AgentWebServer::HandleRequest(const String& method, const String& path, const String& body, int& status_code) {
	if(method == "GET" && path == "/") {
		status_code = 200;
		return GetChatPage();
	}
	if(method == "GET" && path == "/api/sessions") {
		Vector<String> ids = SessionStore::List(agent->config.workspace_dir);
		ValueArray arr;
		for(int i = 0; i < ids.GetCount(); i++)
			arr.Add(ids[i]);
		ValueMap out;
		out.Add("sessions", arr);
		out.Add("current", agent->config.session_id);
		status_code = 200;
		return WebJsonEscape(Value(out));
	}
	if(method == "GET" && path == "/api/stats") {
		ValueMap out;
		out.Add("ok", true);
		out.Add("report", agent->UsageReport());
		status_code = 200;
		return WebJsonEscape(Value(out));
	}
	if(method == "POST" && path == "/api/task") {
		Value parsed;
		try {
			parsed = ParseJSON(body);
		}
		catch(...) {
			status_code = 400;
			ValueMap err;
			err.Add("error", "invalid JSON body");
			return WebJsonEscape(Value(err));
		}
		String task = parsed.Is<ValueMap>() ? AsString(ValueMap(parsed)["task"]) : String();
		if(task.IsEmpty()) {
			status_code = 400;
			ValueMap err;
			err.Add("error", "missing 'task'");
			return WebJsonEscape(Value(err));
		}
		String output = cli->RunTask(task);
		ValueMap out;
		out.Add("ok", agent->step > 0);
		out.Add("output", output);
		out.Add("session", agent->config.session_id);
		status_code = 200;
		return WebJsonEscape(Value(out));
	}
	if(method == "POST" && path == "/api/session") {
		Value parsed;
		try {
			parsed = ParseJSON(body);
		}
		catch(...) {
			status_code = 400;
			ValueMap err;
			err.Add("error", "invalid JSON body");
			return WebJsonEscape(Value(err));
		}
		String id = parsed.Is<ValueMap>() ? AsString(ValueMap(parsed)["id"]) : String();
		if(id.IsEmpty()) {
			status_code = 400;
			ValueMap err;
			err.Add("error", "missing 'id'");
			return WebJsonEscape(Value(err));
		}
		ValueMap out;
		if(agent->ResumeSession(id))
			out.Add("output", "Resumed session " + id + ".");
		else {
			agent->config.session_id = id;
			out.Add("output", "Session set to " + id + ".");
		}
		out.Add("ok", true);
		status_code = 200;
		return WebJsonEscape(Value(out));
	}
	ValueMap err;
	err.Add("error", "unknown endpoint: " + path);
	status_code = 404;
	return WebJsonEscape(Value(err));
}

END_UPP_NAMESPACE
