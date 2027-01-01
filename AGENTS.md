# AGENTS - SuperIntelligence

**Repository**: `OuluBSD/SuperIntelligence`  
**Purpose**: Professional LLM runtime, SweAgent, prompting chains, and AI Playground GUI workbench.

---

## Architectural Principles

1. **Headless / GUI Dual Purpose (`ai/rules/headless-gui-dual-purpose.md`)**:
   - `SweAgent` and `SuperIntelligence/Provider` are strictly headless and rely only on `BazaarCore` (`Core`, `Core/SSL`). They have ZERO GUI dependencies so that `OuluBSD/IDE` and command-line runners can link them directly.
   - `SuperIntelligence/Ctrl` contains the GUI presentation layer (`CompletionCtrl`, `ChatAiCtrl`, `AiSetupDlg`, `AgentTeamCtrl`, `PlaygroundWindow`). The Playground uses a `DockWindow` shell, embeds `VfsTreeApp` from `Vfs/Ctrl` as its Workspace dock, and keeps the reusable agent dashboard and chat in main tabs.

2. **AI Playground Reusable Workbench (`OuluBSD/VFS`)**:
   - Uses `OuluBSD/VFS` as the virtual filesystem and dynamic workbench tree template.
   - `CompletionThread` and `ChatThread` derive from `VfsValueExt`.
   - `ChatThread` keeps one `Conversation` (stored as its JSON; old `messages` arrays are converted on load); `ChatAiCtrl` shows it in a `ConversationCtrl` (SWE mode appends the agent's steps, Agent trace layout) and `AiSetupDlg` is an `AiProviderEditor` over `AiManager()`.
   - `CompletionCtrl` and `ChatAiCtrl` derive from `VfsValueExtCtrl`.
   - The tree on the left dynamically routes node selection to the appropriate controller via `VfsValueExtFactory`.
   - Workspaces serialize cleanly via JSON round-trip (`VfsTreeApp::SaveTree` / `LoadTree`).

---

## Package Map

| Package | Path | Type | Purpose |
|---|---|---|---|
| `SweAgent` | `uppsrc/SweAgent` | Library (Headless) | Core autonomous coding agent framework |
| `MCP` | `uppsrc/MCP` | Library (Headless) | Model Context Protocol and JSON-RPC 2.0 server core |
| `SuperIntelligence/Provider` | `uppsrc/SuperIntelligence/Provider` | Library (Headless) | Chat client: messages, `AiProvider`/`AiManager()`, `ChatCompletion()`, SSE, models |
| `SuperIntelligence/Conversation` | `uppsrc/SuperIntelligence/Conversation` | Library (Headless) | Branching chat transcripts and their folder store |
| `SuperIntelligence/ConversationCtrl` | `uppsrc/SuperIntelligence/ConversationCtrl` | Library (GUI) | The one chat GUI: conversation view (Pages, Bubbles, Log, Trace x Classic, Flat, Dark), chat ctrl, provider editor |
| `SuperIntelligence/Ctrl` | `uppsrc/SuperIntelligence/Ctrl` | Library (GUI) | DockWindow Playground, VFS agent-team workflow, dashboard, chat, and provider setup views |
| `examples/SweAgentDemo` | `examples/SweAgentDemo` | Console App | SWE-agent test suite and runner |
| `examples/Playground` | `examples/Playground` | GUI App | Standalone AI Playground workbench |
| `AgentSessionManager` | `uppsrc/AgentSessionManager` | Console App | AI agent CLI session inspector and converter (Claude, Kilo, Antigravity) |
| `SweAgentBrokerHost` | `uppsrc/SweAgentBrokerHost` | Console App | Headless session/message broker host for ops and ingestion tests (`--seed` plants the squawk/digest-receiver sessions); works on Linux and FreeBSD (AF_UNIX) and Windows (loopback TCP descriptor) |
| `Analysis/CorpusScore` | `uppsrc/Analysis/CorpusScore` | Console App / Lib | Headless personal-corpus scoring CLI (unigram, bigram, chargram, cooccurrence) |
| `tests/ChatCheck` | `tests/ChatCheck` | Test Suite | Chat client and conversation checks (`--openrouter` for a live run) |
| `tests/ChatCtrlCheck` | `tests/ChatCtrlCheck` | Test Suite (GUI) | Chat GUI checks; run under Xvfb with a scratch HOME (`--shots=DIR` saves each layout x style) |
| `tests/CorpusScoreCheck` | `tests/CorpusScoreCheck` | Test Suite | Automated model, tokenization, table generation, and scoring unit tests |

---

## Fleet Zones and Unix-User Agents (`docs/zone-fleet.md`)

This repo runs as a shared clone inside per-machine **zones**: unix-user worker
agents (emily/amelia on .57, ada/alice on .105, grace/edith on .106) each drive
a SweAgentTui seat against the same checkout, with one serialized compile queue
and one shared U++ output cache. Full architecture, lifecycle, sync rails and
the traps catalogue live in `docs/zone-fleet.md`; per-box operational detail in
each box's `/srv/zone/README.md`.

Conventions that matter when working inside a zone clone:

- Build through the zone toolchain (`uppb` / profile-pinned `uppbuilder`,
  shared `umk`) so outputs land in `/srv/zone/cache/upp.out`; builds serialize
  through the queue shim — wait your turn, it journals to `builds.log`.
- Clones are `core.sharedRepository=group` and group-writable for everyone in
  the `zone` group; never tighten ownership or permissions you find there, and
  keep new files group-writable.
- Commit small and push early: inter-zone sync (`zonsync`, 5-min cadence)
  fast-forwards clean trees from GitHub only — a long-lived dirty tree blocks
  propagation for every other machine.
- Commits land directly on `main` (Seppo's standing directive); commit identity
  is Seppo Pakonen's — agents get no GitHub identity of their own.

---

## Building and Testing

```bash
# SweAgent tests
uppbuilder examples/SweAgentDemo -m CLANG
./bin/SweAgentDemo test 15

# Chat client and conversation checks
uppbuilder tests/ChatCheck -m CLANG
./bin/ChatCheck

# MCP unit tests
uppbuilder tests/McpCheck -m CLANG
./bin/McpCheck

# CorpusScore build and test suite
uppbuilder Analysis/CorpusScore -m CLANG
uppbuilder tests/CorpusScoreCheck -m CLANG
./bin/CorpusScoreCheck

# Playground build and automated self-test
uppbuilder examples/Playground -m CLANG
./bin/Playground --test

# AgentSessionManager build and verification suites (live data + synthetic fixtures)
uppbuilder AgentSessionManager -m CLANG
./bin/AgentSessionManager --man
uppsrc/AgentSessionManager/tests/parity.sh     # parity + conversion (live data, read-only)
uppsrc/AgentSessionManager/tests/fixtures.sh   # fixture-based, self-contained, CI-safe
```
