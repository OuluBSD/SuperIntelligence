# AGENTS - SuperIntelligence/ConversationCtrl

**Package**: `SuperIntelligence/ConversationCtrl`  
**Type**: Library (GUI)  
**Dependencies**: `CtrlLib`, `SuperIntelligence/Provider`, `SuperIntelligence/Conversation` (no VFS, no SweAgent)

## Purpose
The one chat GUI of OuluBSD, used by the Playground, agent views and PersonalIntelligence. Do not write another
message list or provider editor elsewhere: add a layout, a style or a hook here.

## Files
- `ChatStyle.h/.cpp`: `ChatLayout` (Pages, Bubbles, Log, Trace), `ChatStyle` presets (Classic = the
  PersonalIntelligence look, Flat, Dark), `ChatMessageQtf`, `ChatMessageHeader`, `EditTextDlg`.
- `ConversationView.h/.cpp`: `ChatMessageView`, `ChatPages` (Pages), `ChatFlow` (Bubbles, Log, Trace),
  `ConversationView` (one `Conversation`, not owned; `Rebuild`, `UpdateMessage` while streaming,
  `WhenBar` message menu, collapsed parts toggled by `toggle:<id>` links).
- `ConvCtrl.h`, `ConversationCtrl.cpp`: `ConversationCtrl` - store tree (or one in-memory conversation),
  provider/model/"model sees"/layout/style bar, view, composer; generation with `ChatCompletion` on
  `BackgroundJobs`; branch- and visual-versions. Host hooks: `WhenProviders`, `WhenSecrets`, `WhenTools`,
  `WhenToolCall`, `WhenGenerate`, `WhenMessageBar`, `WhenOpen`, `WhenChange`, `WhenLook`; host work with
  `BeginWork` / `EndWork` / `Jobs()`.
- `ProviderEditor.h/.cpp`: `AiProviderEditor` (list of `AiProvider`, Add OpenRouter, Set secret, Test).

## Rules
- GUI tests run under Xvfb with a scratch HOME (`tests/ChatCtrlCheck`).
- Keys stay references where the host has a secret store (`WhenSetSecret`).

Origin: `ChatPanel` and the AI-providers settings page of PersonalIntelligence (commit f554c9c), generalized;
replaces the Playground's `ChatThread::Message` table and `AiSetupDlg` fields.
