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
  The transcript is `Agent::conversation`, a `Conversation` (SuperIntelligence/Conversation): `config.system_prompt`
  as its system prompt, then one branch of user, assistant (reasoning, tool calls, model, usage) and tool messages;
  requests are built with `GetMessages()` (= `BuildPrompt()`), so the shared chat view can show it as is.
- `SessionStore.h/.cpp`: `AgentSession` keeps that `conversation`; session files written before it have a
  `history` array, which still loads (converted).
