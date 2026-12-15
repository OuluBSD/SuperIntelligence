# AGENTS - SuperIntelligence/Provider

**Package**: `SuperIntelligence/Provider`  
**Type**: Library (Headless)  
**Dependencies**: `Core`, `Core/SSL` (Zero GUI dependencies)

## Purpose
The one chat client of OuluBSD: provider accounts, messages, OpenAI-compatible chat completions (streaming, tool
calls, reasoning, model fallbacks), model lists, legacy `/v1/completions` with logprobs, and server-sent events.
SweAgent, the Playground and PersonalIntelligence all use it; do not add a second copy of any of this elsewhere.

## Files
- `Messages.h`: `MessageRole`, `ToolCall`, `ChatMessage` (role, content, reasoning, tool calls), `GenerationUsage`.
- `Provider.h/.cpp`: `AiProvider` (account: `base_url`, `api_key`, model, models file, proxy, priority, timeout;
  endpoint helpers; legacy completion payload/parser/logprobs and `ExecuteCompletion`; `AddCompletionDelta` for one
  streamed event) and `AiProviderManager` / `AiManager()` (`ai_providers.json`). Old `url`/`token` keys still load.
- `Chat.h/.cpp`: `ChatCompletion()` with `ChatOptions` / `ChatResult` / `ChatAttempt`; `ChatRequestJson`,
  `ParseChatReply`, `ParseSseEvents` (buffers partial lines), `AddToolCallDeltas`, `ParseModelList`,
  `ChatCandidates`, `ListModels`, `OpenRouterPreset`, `CheckOpenRouterKey`, `ExpandValueRefs` / `ExpandHomePath`.

## Rules
- `api_key` may be a reference: `${ENV}`, `${file:path}`, or `${secret:name}` through the caller's `SecretLookup`.
  Keep keys out of config files when a reference will do; never log them.
- No identifying headers (no `HTTP-Referer` / `X-Title`).
- A `:free` model never falls back to its paid variant.
- `Jobs.h`: `BackgroundJobs`, worker threads whose results are posted to the GUI thread (cancel, shutdown).
- Checks: `tests/ChatCheck` (`--openrouter` also talks to OpenRouter with free models).

Origin: `Chat.*` and `Messages.h` merge PersonalIntelligence's `PersonalCore/AiChat.*` (commit 8e54344) with the
SweAgent message types and OpenAiCompatibleProvider request code.
