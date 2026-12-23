# AGENTS - SuperIntelligence/Conversation

**Package**: `SuperIntelligence/Conversation`  
**Type**: Library (Headless)  
**Dependencies**: `Core`, `SuperIntelligence/Provider`

## Purpose
Branching chat transcripts and their folder store: `Conversation` (messages with alternative versions, visual
versions, a per-conversation model and system prompt), `ConversationMessage`, `VisualVersion`, `ConversationEntry`,
and `LoadConversation` / `SaveConversation` / `NewConversation` / `ListConversationTree` /
`CreateConversationFolder` / `RenameConversationFolder` / `DeleteConversationEntry` / `MoveConversation`.
`Conversation::BuildPrompt()` gives the `ChatMessage` list for `ChatCompletion()`.
Agent steps are messages too: an assistant message keeps `reasoning`, `tool_calls` and `usage`
(`AddResult` / `SetResult` from a `ChatResult`), a `"tool"` message answers a call (`AddToolResult`);
`BuildPrompt()` keeps tool calls, results and reasoning on the messages; `ChatRequestJson` does not send reasoning.
`ConversationMessage::local` messages are shown but never sent; `Conversation::context_start` (a compaction summary)
makes `BuildPrompt()` start there while the earlier messages stay shown. Older files load as -1 / false.

## Rules
- Files are `*.chat.json`; keep the JSON format loadable (users have existing conversations).
- The store takes a root directory from the application; it has no default location of its own.
- Checks: `tests/ChatCheck`.

Origin: PersonalIntelligence `PersonalCore/Conversation.*` (commit 8e54344), without its application-only tools.
