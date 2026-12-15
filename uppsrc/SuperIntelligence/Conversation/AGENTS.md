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

## Rules
- Files are `*.chat.json`; keep the JSON format loadable (users have existing conversations).
- The store takes a root directory from the application; it has no default location of its own.
- Checks: `tests/ChatCheck`.

Origin: PersonalIntelligence `PersonalCore/Conversation.*` (commit 8e54344), without its application-only tools.
