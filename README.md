# SuperIntelligence

Professional LLM runtime, SweAgent, prompting chains, and agent architectures for U++.

## Architecture & Separation of Concerns

- **`OuluBSD/SuperIntelligence`**: Professional LLM systems, prompting engines, tool execution loops, reasoning streams, and autonomous coding agents (`SweAgent`).
- **`OuluBSD/ArtificialIntelligence`**: Classical AI systems (A*, action planner, decision trees, heuristic search, `AICtrl`).
- **`OuluLinux/ConvNetCpp`**: Early neural networks and experimental local models.

## Packages

- **`uppsrc/SweAgent`**: Headless SWE-agent framework supporting OpenRouter, Anthropic, OpenAI, DeepSeek, and custom LLM endpoints with in-process C++ event callbacks (`WhenReasoning`, `WhenAction`, `WhenObservation`, `WhenFinished`). Strictly headless (zero GUI dependencies) for direct inclusion in headless pipelines and IDEs.
- **`uppsrc/MCP`**: Headless Model Context Protocol (MCP) and JSON-RPC 2.0 server core (`McpServerCore`, `Protocol`, `Log`) supporting discovery, tool invocations, and circular in-memory logging. Zero GUI dependencies.
- **`uppsrc/SuperIntelligence/Provider`**: Headless chat client shared by SweAgent, the Playground and PersonalIntelligence: `ChatMessage`, `AiProvider` / `AiManager()`, `ChatCompletion()` (streaming, tool calls, reasoning, model fallbacks), SSE and model lists.
- **`uppsrc/SuperIntelligence/Conversation`**: Headless branching chat transcripts and their folder store.
- **`uppsrc/SuperIntelligence/ConversationCtrl`**: The chat GUI (conversation view in several layouts and styles, chat ctrl, provider editor).
- **`uppsrc/SuperIntelligence/Ctrl`**: AI Playground workbench controls (`CompletionCtrl`, `ChatAiCtrl`, `AiSetupDlg`, `PlaygroundWindow`) inheriting the `VfsTreeAppWindow` template from `OuluBSD/VFS`.
- **`examples/Playground`**: Standalone AI Playground application featuring tree-driven multi-session text completion and chat workbench.
- **`tests/McpCheck`**: Automated unit test suite verifying MCP protocol parsing, log buffering, and live TCP loopback server lifecycle.

## Building with UppBuilder

```bash
# Build headless SweAgentDemo
uppbuilder examples/SweAgentDemo --bazaarcore ../BazaarCore -v

# Build MCP verification suite
uppbuilder tests/McpCheck --bazaarcore ../BazaarCore -v

# Build standalone AI Playground workbench
uppbuilder examples/Playground --bazaarcore ../BazaarCore --vfs ../VFS -v
```

## Running

```bash
# Run headless SweAgent tests
./bin/SweAgentDemo test 15
./bin/SweAgentDemo test 16

# Run chat client checks
./bin/ChatCheck

# Run MCP test suite
./bin/McpCheck

# Run Playground automated self-test
./bin/Playground --test
```
