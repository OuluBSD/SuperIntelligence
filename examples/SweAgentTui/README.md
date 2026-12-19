# SweAgentTui deterministic replay

The package keeps the agent, provider and session implementation in SweAgent. The `--test` and `--smoke` paths use a scripted provider and fake tool; they do not contact a provider or start a subprocess.

Example build from the SuperIntelligence checkout using the current BazaarCore staged tree:

```sh
~/OuluBSD/UppBootstrap/bin/umk "$PWD/examples,$PWD/uppsrc,/home/sblo/OuluBSD/BazaarCore/staged/uppsrc,/home/sblo/OuluBSD/BazaarCore/uppsrc" SweAgentTui CLANG -brs +GUI,TUI /tmp/kilo/SweAgentTui-tui-owned
TERM=xterm-256color script -q -e -c '/tmp/kilo/SweAgentTui-tui-owned --test' /tmp/kilo/SweAgentTui-test.log
TERM=xterm-256color script -q -e -c '/tmp/kilo/SweAgentTui-tui-owned --smoke' /tmp/kilo/SweAgentTui-smoke.log
examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned
python3 examples/SweAgentTui/pointer-replay.py /tmp/kilo/SweAgentTui-tui-owned
```

The pointer replay requires `Xvfb`, `xterm`, `xdotool` and a free display `:107`; it starts and stops its own isolated display and tmux servers. It checks delivered down/motion/up events and thumb movement at 80×25 and 40×15, then compares the two artifact trees.

The `--replay` mode uses the same fake provider and a temporary session workspace. F5 starts the fake task, and F10 exits once it has completed. The replay script creates private tmux servers at 80×25, waits for stable ready and completed states, and captures pane text, ANSI and CtrlCore text/attribute dumps. It checks the exit code and requires all nine artifacts per run to be byte-identical across two runs. Results are saved under a newly created `/tmp/sweagent-tui-replay-*` directory printed by the script.

On 2026-12-17, the build and both fake tests passed; two 80×25 replay trees contained nine byte-identical files each. The replay asserts the full initial prompt and, after completion, visible `Thinking:`, tool-result label, fake observation, `Assistant:` and `Fake run completed.` lines. A package-local DocEdit subclass restores the first character on each visible visual line after the one-pixel border is painted; transcript updates place the caret at the end so the newest answer is visible. The adapter does not change CtrlCore. Selection highlighting and wide or combining characters at line starts are not covered by this replay. `--test` checks the complete conversation including tool-call pairing, persistence, error and cancellation.

## Session list (Task25)

The normal UI uses `AgentSessionRuntime` with `AgentSessionToolPolicy::NO_TOOLS`. It uses the runtime catalog and the configured workspace; it does not add a separate conversation store. F2 creates a session, F7/F8 select one, F3 opens or resumes it, F4 returns to the list, F5 sends the composer text, F6 stops the running session, and F10 exits. F9 imports the existing `SWEAGENT_SESSION` ID from the selected workspace. A recovered session with pending messages requiring approval is not automatically approved. If the runtime broker is already owned by another process, the UI reports that it is unavailable.

The list shows runtime states; a queued item is shown as waiting, and a paused session with pending messages shows their count. A `completed` label is set only when this running UI observes a transition from `running` to `ready`. It is not reconstructed as a historical success after reopening the runtime. An `error` state appears as `failed`.

```sh
TERM=xterm-256color script -q -e -c '/tmp/kilo/SweAgentTui-tui-owned --test-sessions' /tmp/kilo/SweAgentTui-sessions-test.log
examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --sessions
```

The fake session test uses two independent fake providers and a temporary catalog/workspace. It checks creation, separate transcript snapshots, empty tool vectors, stopping and resuming a running turn, a failed turn, catalog recovery, explicit resume and importing an existing SessionStore history with its original ID. The 80×25 session replay also switches focus, restores a multiline draft and caret after returning from the list, verifies that input typed during a running turn is visibly rejected and preserved, then submits it after completion. It switches while sessions are running/paused, exercises completed and failed states, and checks that transcripts do not leak across sessions. Its fake-only F6, F9 and F11 keys release a held provider, trigger a failure and enqueue a paused message respectively; they are not enabled for live sessions. Two replays produced 33 states and 133 byte-identical text, ANSI, CtrlCore text/attrs and exit artifacts per tree.

## Composer and keyboard workflow (Task27)

The session composer is multiline: Enter inserts a line, Tab inserts a literal tab, Ctrl-D or F5 submits, and F6 stops/interrupts the active turn. Esc moves focus from input to the read-only transcript; `i` returns to the composer, and Esc from the transcript returns to the session list. Shift+Tab also returns focus to the composer. Text can still be edited while a turn is running; a send visibly fails and leaves the draft in place, so input is never silently discarded. F4 also returns to the session list; reopening a session restores its draft, caret position and prior composer/transcript focus. Resizing keeps the live editor state.

`--test-sessions` includes deterministic composer key-sequence checks for character/newline insertion, backspace/delete, submit and stop routing, focus changes, visible busy-input rejection and draft/cursor restoration.

## Transcript viewport (Task26 bounded snapshot slice)

The runtime-backed transcript renders the selected `Conversation` branch, including reasoning, tool-call IDs and arguments, paired tool-result IDs, finish/error information and token usage. Runtime change notifications are marshalled to the UI thread, which reads the current structured snapshot. When new snapshot content arrives, the viewport follows the end only if it was already at the bottom. Otherwise it restores the prior scroll offset; that offset is also remembered when returning to the session list and reopening a session. In a session, F7 scrolls up a page and F8 returns to the end. F6 stops a live session.

```sh
TERM=xterm-256color UPP_TUI_DUMP=0 script -q -e -c '/tmp/kilo/SweAgentTui-tui-owned --test-viewport' /tmp/kilo/SweAgentTui-viewport-format.log
examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --viewport
```

The 80×25 fake-provider replay creates a session and a 40-line history. It verifies that scrolling away holds the same visible rows and offset across list/return and another asynchronous snapshot, then verifies following after returning to the bottom. It exits while a fake request is held, exercising cancellation and teardown. Two runs produced 14 states and 58 byte-identical artifacts each; a deliberately queued control-bound callback was verified not to run after close. In the recorded run, the away position remained 249 as the scroll maximum grew from 466 to 1138; after returning to the bottom, it followed 1138 → 1154 → 1810. The structured-format test checks branch selection, reasoning, tool call ID/arguments and matching tool-result ID, finish, usage and an error. Existing fake-agent, fake-session and smoke tests also pass.

Session turns now request `TEXT_DELTAS` from `AgentSessionRuntime`. `WhenStream` copies the worker-thread event fields before posting to the UI thread, applies only the expected sequence for the active turn, and renders the accumulated delta beside the current snapshot. When a snapshot already contains streamed text, rendering suppresses the matching prefix; `COMPLETE`, `ERROR` and `CANCELLED` clear the overlay and refresh from the authoritative Conversation. The fake session provider streams deterministic chunks. `--test-sessions` checks ordered deltas and all three terminal outcomes; `--test-viewport` checks partial/full snapshot reconciliation; the session and viewport replays compare two 80×25 runs byte-for-byte and check final text for duplication. Teardown continues to guard queued UI callbacks after close. SI Task37 owns the runtime/provider implementation and remains outside this TUI package.

## Markdown presentation (Task28)

The session transcript presents assistant Markdown literally, matching the inspected Noctium thread view: headings, emphasis, links and code fences remain in the text, and fenced-code lines use a distinct italic color. Partial fences remain visible as text. The final conversation snapshot replaces the streaming overlay without duplication. The package also retains a separate experimental `RenderTuiMarkdown` formatter and its golden tests; it is not the session transcript presentation.

Links are displayed, not opened, and code is never executed. Other structured conversation entries, including tool call/result pairing, retain their existing formatting. Transcript presentation carries role and fenced-code style metadata separately from displayed text, so user text that imitates a source label cannot become an assistant label.

```sh
TERM=xterm-256color UPP_TUI_DUMP=0 script -q -e -c '/tmp/kilo/SweAgentTui-tui-owned --test-markdown' /tmp/kilo/SweAgentTui-markdown.log
python3 examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --markdown
python3 examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --negative
```

The golden test reads `examples/SweAgentTui/markdown-goldens` relative to the checkout root; `SWEAGENT_MARKDOWN_GOLDENS` can specify another directory. Twelve package fixtures cover the experimental formatter. The session replay holds an unclosed streamed fence, releases its closing chunk, checks that the final answer occurs once, exercises Ctrl-D, Esc, `i`, selection and resizes, and compares two complete artifact trees.

## Themes (Task40)

`Theme.h` holds the whole theme layer: one `Theme` table of semantic roles (`text`, `user_label`, `assistant_label`, `assistant_text`, `code_text`, `header_bg`, `header_text`, `status_bg`, `status_text`, `nav_bg`, `nav_text`, `nav_key`). Each role is a color plus bold, underline and italic flags; a Null color inherits the widget's Chameleon ink or paper. A theme is only the values of that table in `Theme.cpp`; painting code looks up roles and never tests the theme name, so the same table serves GUI and TUI builds. Colors may be `Color::Special(n)` ANSI slots or RGB, which the TUI backend maps to the terminal's color capability.

`--theme noctium` (default) reproduces the earlier palette-slot look exactly; `--theme kilo` uses the truecolor values from the kilo 7.9.0 captures. An unknown or missing name prints the available themes and exits with code 2. With the default theme, all replay variants are byte-identical to the pre-theme build.
