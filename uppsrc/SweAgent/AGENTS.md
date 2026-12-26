# AGENTS - SweAgent Package

## Scope
- Applies to `uppsrc/SweAgent` and references (`reference/SweAgent1`).

## Purpose
- Headless autonomous software engineering agent framework in U++.
- Strictly relies on `Core/Core.h` without any GUI dependencies.
- Extensible ReAct inner loop with LLM provider abstraction, tool interfaces, and event notifications.

## Components
- `SweAgent.h`: Package umbrella header aggregating types, tools, provider, and agent classes within `namespace Upp`.
- `Types.h`: `AgentConfig`. Messages (`ChatMessage`, `ToolCall`, `MessageRole`) come from `SuperIntelligence/Provider`.
- `Tool.h`, `Tool.cpp`: Tool base class and standard built-in tools (`BashTool`, `ViewFileTool`, `EditFileTool`).
- `Provider.h`, `Provider.cpp`: `LlmProvider` interface and `OpenAiCompatibleProvider`, an adapter over `ChatCompletion()` (SuperIntelligence/Provider) adding the agent policy: key/model files, reasoning effort, `drop_params`, the text-action fallback.
- `Agent.h`, `Agent.cpp`: `Agent` ReAct loop with event callbacks (`WhenThought`, `WhenAction`, `WhenObservation`, `WhenFinished`, `WhenError`).
  `WhenApproveTool` is the tool approval gate: called before each call of a tool whose `Tool::NeedsApproval()` is true
  (shell, file_write, file_edit); false denies it. `AgentSessionRuntime` with `AgentSessionToolPolicy::APPROVED_TOOLS`
  applies the session's `approval_mode` (`AgentConfig::mode`; `Agent::ApprovalRequired`) and waits for `DecideToolApproval`.
  Every gate applies the same `ToolApprovalPolicy` (`ApprovalPolicy.h`): `yolo` runs without asking, a tool approved
  for the session runs without asking again, and only `AgentToolDecision::APPROVE_ONCE` / `APPROVE_FOR_SESSION` run
  the call. `ConsoleToolApproval` (`AgentCli.h`) is SweAgentCli's gate: a console prompt (deny / approve once /
  approve for this session); no answer (EOF, Ctrl+C, empty line) or an unknown answer denies, and without a
  terminal (stdin not a tty) a call is denied without asking unless the mode is `yolo`. Its session approvals end
  when `AgentConfig::session_id` changes. `SweAgentDemo test 51` covers it.
  The transcript is `Agent::conversation`, a `Conversation` (SuperIntelligence/Conversation): `config.system_prompt`
  as its system prompt, then one branch of user, assistant (reasoning, tool calls, model, usage) and tool messages;
  requests are built with `GetMessages()` (= `BuildPrompt()`), so the shared chat view can show it as is.
  Session prompts come from `PromptStore::Load`: local override `~/.sweagent/system-prompt.txt` beats the repository
  default `<plans-root>/agent/system-prompt.md`, which beats the compiled fallback (`SweAgentDemo test 25` covers the
  store side). `MemoryTool.h` wires `memory_save` / `memory_search` into the BazaarCore Manager Plans store: personal
  (`<root>/user-memory`) plus focused-project scopes resolved from scan roots, guarded writes via `MemorySet`, legacy
  `.sweagent/memory/*.md` notes imported once per workspace. Isolate tests with `SweMemoryStore::SetRootOverride` or
  `SWEAGENT_PLANS_ROOT`; exclude the personal scope with `SWEAGENT_MEMORY_NO_PERSONAL=1`.
  `Agent::tool_mode` filters the tools of a request ("ask": none, "plan": tools without `NeedsApproval()`, else all;
  `AgentSessionRuntime::SetAgentMode`, catalog field `agent_mode`). `Agent::Compact` summarizes the context in one
  request without tools; the summary (finish `compaction`) becomes `Conversation::context_start` and leads later
  requests as a user message. `Agent::RunLocalCommand` runs a user's command through the approval gate and stores it
  as local messages (shown, never sent). The runtime runs both on the session worker (`Compact`, `RunShell`).
- `SessionStore.h/.cpp`: `AgentSession` keeps that `conversation`; session files written before it have a
  `history` array, which still loads (converted).
