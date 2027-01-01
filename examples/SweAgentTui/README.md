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

> Historical: the list view is gone (see the note under Thread list, Task42). The runtime facts
> below still hold; the key aliases described here no longer do.

The normal UI uses `AgentSessionRuntime` (with `AgentSessionToolPolicy::NO_TOOLS` until Task45; since then `APPROVED_TOOLS`, see below). It uses the runtime catalog and the configured workspace; it does not add a separate conversation store. F2 creates a session, F7/F8 select one, F3 opens or resumes it, F4 returns to the list, F5 sends the composer text, F6 stops the running session, and F10 exits. Since Task42 the list is the noctium thread table described below, and these keys are aliases there. F9 imports the existing `SWEAGENT_SESSION` ID from the selected workspace. A recovered session with pending messages requiring approval is not automatically approved. One SweAgentTui window owns the runtime broker at a time: when the path is still held by a previous instance (a rebuild left one running), the newcomer takes it over -- a cooperative release request first, then SIGTERM and SIGKILL for owners that do not answer -- and the front-page footer says so ("took over the session broker from PID n"); an owner too wedged to even identify is orphaned by unlinking the path. Only a bind that still fails leaves the UI reporting the broker as unavailable.

The list shows runtime states; a queued item is shown as waiting, and a paused session with pending messages shows their count. A `completed` label is set only when this running UI observes a transition from `running` to `ready`. It is not reconstructed as a historical success after reopening the runtime. An `error` state appears as `failed`.

```sh
TERM=xterm-256color script -q -e -c '/tmp/kilo/SweAgentTui-tui-owned --test-sessions' /tmp/kilo/SweAgentTui-sessions-test.log
examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --sessions
```

The fake session test uses two independent fake providers and a temporary catalog/workspace. It checks creation, separate transcript snapshots, empty tool vectors, stopping and resuming a running turn, a failed turn, catalog recovery, explicit resume and importing an existing SessionStore history with its original ID. The 80×25 session replay also switches focus, restores a multiline draft and caret after returning from the list, verifies that input typed during a running turn is visibly rejected and preserved, then submits it after completion. It switches while sessions are running/paused, exercises completed and failed states, and checks that transcripts do not leak across sessions. Its fake-only F6, F9 and F11 keys release a held provider, trigger a failure and enqueue a paused message respectively; they are not enabled for live sessions. Two replays produced 33 states and 133 byte-identical text, ANSI, CtrlCore text/attrs and exit artifacts per tree.

## Composer and keyboard workflow (Task27)

The session composer is multiline: Enter inserts a line, Tab inserts a literal tab, Ctrl-D or F5 submits, and F6 stops/interrupts the active turn. Esc moves focus from input to the read-only transcript; `i` returns to the composer, and Esc from the transcript stays there (the session list is the sessions picker now). Shift+Tab also returns focus to the composer. The composer-panel themes differ (Seppo, 2026-12-25): they use kilo's exact bindings -- Enter submits and Ctrl-J / Ctrl-Enter insert the line (Ctrl-D stopped being send there). An empty prompt stays put on Enter; quitting is f10. The history remains focusable but the prompt starts every thread focused: alt+h moves the focus into the conversation and ESC brings it back (noctium keeps its 'i'/shift+tab/esc walk). From the prompt the history still scrolls with PgUp/PgDn, and Ctrl+End follows the newest message. The pane grows with the prompt's lines up to the theme's `composer_max_lines` (kilo: 3; the front page's centred box uses `front_composer_max_lines`, kilo: 5), pushing the input bar up as it grows. Text can still be edited while a turn is running; a send visibly fails and leaves the draft in place, so input is never silently discarded. The input bar shows `Busy: draft preserved; wait or stop with F6 before sending.` in place of `Thinking(…)`/`Processing(…)` (the right part keeps counting) for 5 s, until the turn ends or the thread is left; `/compact` and a `!` command are refused the same way (SI-TEST C6, `BusyNote` in `ThreadView.h`, checked by `--test-thread-view`). The note keeps the input bar's own roles. The older 80×25 replays show the same text in their diagnostic bar. F4 (or the palette's "Front page") returns to the front page; reopening a session restores its draft, caret position and prior composer/transcript focus. Resizing keeps the live editor state.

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

Since Task47 this literal presentation applies only to themes whose role table sets `markdown_literal` (the noctium theme); a theme without it (kilo) uses the styled transcript described under Task47. With `markdown_literal`, the session transcript presents assistant Markdown literally, matching the inspected Noctium thread view: headings, emphasis, links and code fences remain in the text, and fenced-code lines use a distinct italic color. Partial fences remain visible as text. The final conversation snapshot replaces the streaming overlay without duplication. The package also retains a separate experimental `RenderTuiMarkdown` formatter and its golden tests; it is not the session transcript presentation.

Links are displayed, not opened, and code is never executed. Other structured conversation entries, including tool call/result pairing, retain their existing formatting. Transcript presentation carries role and fenced-code style metadata separately from displayed text, so user text that imitates a source label cannot become an assistant label.

```sh
TERM=xterm-256color UPP_TUI_DUMP=0 script -q -e -c '/tmp/kilo/SweAgentTui-tui-owned --test-markdown' /tmp/kilo/SweAgentTui-markdown.log
python3 examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --markdown
python3 examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --negative
```

The golden test reads `examples/SweAgentTui/markdown-goldens` relative to the checkout root; `SWEAGENT_MARKDOWN_GOLDENS` can specify another directory. Twelve package fixtures cover the experimental formatter. The session replay holds an unclosed streamed fence, releases its closing chunk, checks that the final answer occurs once, exercises Ctrl-D, Esc, `i`, selection and resizes, and compares two complete artifact trees.

## Themes (Task40)

`Theme.h` holds the whole theme layer: one `Theme` table of semantic roles (`text`, `user_label`, `assistant_label`, `assistant_text`, `code_text`, `header_bg`, `header_text`, `status_bg`, `status_text`, `nav_bg`, `nav_text`, `nav_key`). Each role is a color plus bold, underline and italic flags; a Null color inherits the widget's Chameleon ink or paper. A theme is only the values of that table in `Theme.cpp`; painting code looks up roles and never tests the theme name, so the same table serves GUI and TUI builds. Colors may be `Color::Special(n)` ANSI slots or RGB, which the TUI backend maps to the terminal's color capability.

`--dump-theme <name>` prints one theme's role table as JSON (`{"theme": ..., "roles": {role: {"color": null | "slot:<n>" | "#rrggbb", "bold", "underline", "italic"}}}`) and exits; the replays read their expected colors from it, so `replay.py` holds no colors per theme.

The **kilo** theme is the default frontend: the app starts with the truecolor values from the kilo 7.9.0 captures and the kilo widget set (message panels, picker panels, composer panel). `--theme noctium` reproduces the earlier palette-slot look exactly. An unknown or missing name prints the available themes and exits with code 2. Every replay variant names its theme explicitly, so no run depends on the binary's default; the noctium captures stay the reference only for noctium runs.

## Front page (kilo's home)

There are two states left — the front page and a conversation; the thread list is gone (it lives on as the sessions picker, see below). Every launch, replay included, opens on the front page (`FrontPage.h/.cpp`, `--test-front-page` covers its name helper): a conversation without a session yet. A theme whose table sets `front_page` (kilo and its stubs) draws the BZR block-letter logo (the exit-summary logo, in `exit_logo`) centered above the composer and the working directory along the bottom, as kilo shows its project path there; other themes show the same state without the decoration. The composer box insets one seventh of the width per side and centres itself both ways while the history is empty, and floats on the screen colour between its walls (no paper strips). The idle hint is the theme's `ask_hint`. Typing appends to the prompt (Backspace edits; Enter or Ctrl-D accepts, never while empty); Ctrl-D creates the thread named after the first line of the prompt (trimmed, at most 32 cells with an ellipsis), opens it and sends the text like a typed Ctrl-D would — Send's own checks stay (a missing key still pops up). A failed create keeps the front page and puts the error in its footer, next to the startup warnings (broker, settings). Esc stays put in both states; `f4` (or the palette's "Front page", `/new`) returns from a conversation to it. `--session <id>` opens its thread over the front page. The order on a fresh HOME is: the start flow's first-run popups, then the front page.

## Start flow (Task41)

The normal UI starts with the noctium start flow before the session list. Each step is one `PopupBox` (`Popup.h`): a modal, frameless TopWindow with a bordered box, message lines and either a list of rows or one input row. ESC cancels, Up/Down move between rows, and Enter picks a row or accepts the input. All colors come from the theme roles `popup_bg`, `popup_border`, `popup_text`, `focus_bg`, `focus_text` and `input_text`; with a Null color, the TUI uses the terminal's default ink and paper.

1. Welcome: Continue / Quit (ESC quits).
2. Vendor: Anthropic, Google, OpenAI, OpenRouter. A `*` marks the vendor of the configured endpoint, and ESC returns to the welcome popup.
3. API key: the vendor's key page and "Enter your <vendor> API key (ESC to cancel):". The field is masked.
4. If the user presses ESC or enters an empty key: "An API key is required to continue." with Enter API key / Change vendor / Quit.
5. Model (since Task44): when no model is configured, noctium's tall model chooser for the vendor (see Configuration below). ESC skips it; `c` sets the model later. Without a model, creating a thread fails with a hint to press `c`.
6. Help: "Threads are saved conversations." with OK / "Don't show again". Since Task42 its text names the thread list keys (`n`, Enter, `c`, ESC) and matches the capture.

When a key is already configured, steps 1 to 4 are skipped. The key is written to the vendor's key file (`~/openrouter-apikey.txt`, the provider's default, or `~/anthropic-apikey.txt`, `~/google-apikey.txt`, `~/openai-apikey.txt`) with mode 0600. Only the reference `${file:~/<vendor>-apikey.txt}` and the vendor's OpenAI-compatible endpoint are saved through `AuthStore::SaveSettings` (`~/.sweagent/settings.yaml`, or `SWEAGENT_SETTINGS`), so no key text enters the settings file. "Don't show again" is saved in `sweagenttui.json` in the same folder. `--no-start-flow` skips the flow.

```sh
TERM=xterm-256color UPP_TUI_DUMP=0 script -q -e -c '/tmp/kilo/SweAgentTui-tui-owned --test-start-flow' /tmp/kilo/SweAgentTui-start-flow.log
python3 examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --start-flow
```

`--test-start-flow` runs in a temporary HOME with a fake key and scripted answers. It checks the step order with the ESC, empty-key and vendor-change detours, the key file and its mode, the settings reference, skipping the flow once a key exists, the saved help flag, Quit, and the box sizes against the 104×54 captures. The replay uses `--start-flow-replay`, which runs the same flow and then the fake-provider session list. At 104×54 it walks welcome, vendor, key prompt, ESC, the key-required dialog, the typed fake key, help and the session list. It then relaunches twice: the second start shows only help ("Don't show again"), and the third goes straight to the list. It fails if the fake key appears in any text, ANSI, dump or attribute capture. It compares the popup rows, cell by cell (text and SGR colors), with the noctium captures in `~/noctium-captures` and writes `capture-compare.txt`. The vendor (except the default-vendor `*` row), key prompt and key-required boxes must match exactly. The welcome and help boxes are only reported, because their text names SweAgent and this list's keys.

The replay scripts set `UPP_TUI_STRICT_FONTS=0` for the app. TUI cell-buffer code is compiled only under `PLATFORM_TUI`, so a `+GUI,DEBUG` build also links and uses the same theme table.

## Thread list (Task42)

> **Removed from the UI.** The list is no longer a state of the window: the front page and the
> conversation are the only two. The list lives on as the sessions picker popup ("Switch thread" —
> `l`, the ctrl+x l leader chord, or the palette), which opened, renamed, pinned, scoped and
> deleted threads all along and since gained archive/unarchive (ctrl+e) and typing-as-search (the
> archived threads appear under "Archived" while a query is typed). The sections below describe
> the old table and its keys; their pure helpers, popups and unit checks stay.

The session list is the noctium thread table: `ThreadTable` (`ThreadList.h`), an ArrayCtrl with the columns Thread#, State, Last Accessed, Last Modified, Created and Name, one cell per character, under a `ThreadHeader` row and above the footer. Thread# is the position in the runtime catalog. State is the list's status label in short words: idle (ready, also after a completed turn, as in noctium 150412.713), running, paused, waiting (queued, or paused with pending messages), failed, review and archived. The times use noctium's form, `Today 02:54pm`, then `Yesterday 02:54pm`, `Dec 17 02:54pm` and `2025-12-17 02:54pm`; a timer refreshes the table every second. Created, Last Modified (the conversation, its queue or its name changed) and Last Accessed (a thread was opened or left) come from the runtime catalog. Below 100 columns, Last Accessed and Created are left out so that the name stays visible (for example at 80×25). The header and the cursor row use the theme roles `table_header_bg/text` and `table_cursor_bg/text` (noctium: 30/42 and 30/46); as in noctium, their paper ends with the text.

Keys: `n` asks for a name ("Enter new thread name (ESC to cancel):") and creates a thread; after the first one, a "You've made your first thread." tips popup appears (OK / "Don't show again", saved like the start-flow help). Enter opens the selected thread. `/` asks for a search text ("Search threads (case-sensitive, ESC to cancel):"); Enter shows the threads whose name contains it, archived ones included, and ESC leaves search mode. `a` archives the selected thread (hidden from the normal list) and `u` unarchives an archived one from the search results. There is no confirmation popup, because noctium's captures show none and `u` undoes it. `c` opens noctium's Configuration menu (Task44, below). ESC quits. F2 (quick create as "Session N"), F3, F7/F8, F9 and F10 remain aliases. The footer shows the hints for the state: Archive:a (or Unarchive:u) only when a thread is selected, and in search mode `... Archive:a Config:c Exit Search:ESC`. Its right end shows "SweAgent" or the last error.

Archiving needs SI runtime support (issue 2): `AgentSessionInfo` has `archived`, `accessed` and `modified`, which older catalogs lack (they load as false and 0, and the list falls back to `updated`). `AgentSessionRuntime::Archive`/`Restore` set the flag (a running or queued session cannot be archived), `List(false)` hides archived sessions, `MarkAccessed` records an access and `SetClock` replaces `time(nullptr)` for tests. `SweAgentDemo test 46` covers these, a reload and an old-format catalog. `--test-sessions` runs the thread list unit checks (header, footer and row strings of the captures, time formats, filtering, popup boxes) and checks that a running session cannot be archived.

```sh
TERM=xterm-256color UPP_TUI_DUMP=0 script -q -e -c '/tmp/kilo/SweAgentTui-tui-owned --test-sessions' /tmp/kilo/SweAgentTui-sessions-test.log
python3 examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --thread-list
```

Fake-provider replays use a fixed clock that starts at 2026-12-19 14:53 UTC and advances one minute per key outside popups, and the replay script runs the app with `TZ=UTC`, so the times are byte-identical across runs. The `--thread-list` replay (104×54) walks the empty list, `n`, a typed name, the tips popup, a second thread, `/` with "test", the filtered list, ESC, `a`, a search that shows the archived thread, `u`, ESC, `c`, and opening and leaving a thread (Last Accessed moves to 03:04pm), then quits with ESC. It checks the cursor row by its SGR 46 paper and writes `capture-compare.txt`. The header, the thread row, the footer hints, and the name, search, tips and configuration popups match the noctium captures cell for cell (text and colors). The only differences are the footer's right end ("SweAgent" instead of "octium-v0.devbuild") and, in the filtered list, the Last Accessed/Modified times of the captured session. The other replays now wait for thread rows (state and name) and for the cursor row instead of the old list text.

## Thread view (Task43)

Opening a thread shows noctium's thread view (`ThreadView.h`): the title bar `Thread: <name> | workspace: <linked folder or (not configured)>` on row 0 (theme roles `header_bg/header_text`, noctium 30/42), the History pane below it, the input bar `What can I help with?` with `O₂` at the right end seven rows from the bottom (`status_bg/status_text`, 30/46), the Input pane below it and the footer on the last row. At 104×54 this is History rows 1–46, input bar 47, Input 48–52 and footer 53, as captured; the layout follows the window size. While a turn runs, the input bar shows `Thinking(0s)...` (no answer yet) or `Processing(2s)...` and, right-aligned before `O₂`, `[time:2s req:1 tools:0]`: the seconds of the turn, its provider requests and tool results. A request counts as in progress only while no tool call of the last answer waits or runs (noctium 145803.858 shows `req:1` under the Running commands popup).

The footer hints depend on the focus: `Nav:↑/↓/→/←/PgUp/PgDn/Home/End Send:Ctrl-d FocusHistory:ESC` in the Input pane and `... FocusInput:i Workspace:w Rename:n Back:ESC` in History. After them comes the token counter `[tokens:{in:2.23K out:12}]`, the sum of the usage of the assistant messages on the conversation branch in noctium's form (below 1000 as is, then two decimals with K or M). As in noctium, a turn's usage counts when the turn ends (145803.858). It replaces the old `Usage:` lines in the history. "SweAgent" is right-aligned when it fits; like noctium, the hints are clipped at the right edge otherwise.

First-time popups use the start-flow popup box with OK / "Don't show again" (saved in `sweagenttui.json` like the other help flags). Each shows at most once per run:

- `This is the thread view:` tips when a thread is opened (noctium's text).
- `Thread started.` on the first Ctrl-D (noctium's text). It shows before the message is sent, as in the capture (145706.421): the text is still in the Input pane, the History has not got it and the input bar is idle; OK sends it.
- `Running commands:` when a tool call first appears in the open thread. Noctium's text describes its sandbox; ours says that commands run directly as the user, in the linked workspace, without a sandbox. Since Task45 the live UI's sessions have tools, so it shows before the first real command (and before its approval popup); the thread view replay still triggers it with a fake tool call.

In History focus, `n` renames the thread with the thread list's name box, filled with the current name (selected, so typing replaces it). `AgentSessionRuntime::Rename` (SI issue 1) trims the name, rejects an empty name, more than 128 characters, control characters and unknown sessions, and allows a running session to be renamed. A new name updates the thread's Last Modified time in the list (SI-TEST C5; also for catalog entries written before `modified` existed). `w` links the thread to a git repository: the `Workspace intro:` popup (first time), then `A git repository was detected in your current working directory:` with the repository root of the current directory and `Yes, use it` / `No, choose another` / `No, I will configure the workspace later if needed`. "Choose another" asks for a path and links its repository root. Without a repository in the current directory the popup says so and offers to choose one. A linked thread's `w` shows the link with OK / Unlink. There is no clone and no sandbox: `AgentSessionRuntime::LinkWorkspace` records the folder in the catalog (`linked_workspace`), and the session's tools run there (`AgentConfig::tool_dir`) from the next turn on. The conversation stays in the session's own workspace. Linking is refused while the thread runs ("the workspace can be changed only while the thread is idle") and the error is shown in a popup. The title bar shows the linked folder. `SweAgentDemo test 47` covers rename, link, the idle rule, tools running in the linked folder, reload and an old catalog.

```sh
TERM=xterm-256color UPP_TUI_DUMP=0 script -q -e -c '/tmp/kilo/SweAgentTui-tui-owned --test-thread-view' /tmp/kilo/SweAgentTui-thread-view.log
python3 examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --thread-view
```

`--test-thread-view` checks the title, footer and token strings of the captures, the token sums and turn counters, the popup sizes and `FindGitRoot`. The `--thread-view` replay (104×54, `--thread-view-replay`) starts in a fresh git repository that both runs share. It creates `testi`, opens it (tips), types `hello world!`, sends it (`Thread started.`), releases the held fake provider with F6 (answer and `[tokens:{in:2.23K out:12}]`), sends `Please run ls in shell` (a fake `shell` call that fails without tools, then `Running commands:`), presses Esc (History footer), renames the thread with `n`, links the repository with `w`, and returns to the list. It writes `capture-compare.txt`, which compares the title, history, input bar, input, footer and popups with the noctium captures cell by cell (text and colors). The older replays keep their diagnostic input bar (`SESSION <name> <state>`) and start with the thread view's popups dismissed. Two runs produced 22 states and 90 byte-identical files each. Of 144 compared rows, 131 match cell for cell (text and colors): the title, the empty and answered history, the input bar (idle and busy), the typed input, the footer hints and token counter, the tips, `Thread started.` and chooser popups, and the borders, blank rows and buttons of the reworded popups (they use noctium's box widths). The 13 differences are all text: the footer's right end ("SweAgent" instead of "octium-v0.devbuild"; with History focus both are clipped at the same cell, ours showing `in:6.70K` for the fake usage instead of `in:7.08K`), the reworded lines of `Running commands:` and `Workspace intro:` (no sandbox, no clone), the detected repository path, and the History row behind the intro popup.

Since this task the Input pane's typed text and the history's plain and `You:` lines use the terminal's default ink (SGR 39, as captured) for a Null role; the new role `composer_text` (noctium Null, kilo the kilo text color) sets the Input pane's ink. The DocEdit end-of-document line is off (noctium has none), and the input bar's spaces carry the bar's text color, so its whole row is 30/46. The replay decoder reads truecolor SGR (`38;2;r;g;b`) as one color and treats a trailing tab in a capture row as trimmed cells.

Builds for this task used `umk` directly with BazaarCore's `staged/uppsrc` and `uppsrc` as read-only package paths, for example `umk "$S/examples,$S/uppsrc,$BC/staged/uppsrc,$BC/uppsrc" SweAgentTui ~/.config/u++/theide/CLANG.bm -bsuH4 +GUI,TUI,DEBUG <out>` (`+GUI,DEBUG` for the GUI build).

## Configuration (Task44)

`c` in the thread list opens noctium's configuration menus (`ConfigMenu.h`, captures 150456 .. 150843), all built from the start-flow `PopupBox`. Each submenu returns to its first row after an action and Back (or ESC) goes up one level, as captured. Up/Down move between the rows (wrapping) and Home/End jump to the first and the last row in every menu and list popup (SI-TEST C4; `--test-config` checks it on Preferences). Every change is saved at once.

- **Configuration**: LLM config, Preferences, Security, Back.
- **LLM config**: `Vendor [openrouter]`, `Model [<id>]`, `API key [set]` (or `[not set]`; the key is never shown), Back.
  - Vendor reuses the start flow's vendor popup. Picking another vendor sets its endpoint; if its key file (`~/<vendor>-apikey.txt`) is empty, the masked key prompt follows (ESC keeps the old vendor), then the model chooser for the new vendor (ESC keeps the old model id).
  - Model: noctium's tall chooser, `Choose a <Vendor> model:` with the vendor's model ids, a `*` on the current one and the first row focused. It is centered and at most the screen height minus two (at 104×54: 43×52 at (30,1), 48 rows). Up on the first row wraps to the end; PgUp/PgDn/Home/End page. Typing filters the list (case-insensitive substring) and shows `Search: <text>` in the blank row below the title; Backspace edits it and ESC clears it before cancelling. The ids come from the vendor's models file through `OpenAiCompatibleProvider::GetAllowedModels` (`~/openrouter-models.txt` is the provider's default; the others use `~/<vendor>-models.txt`). If the file is missing, the live UI asks the vendor's `/models` list (`AuthStore::FetchModelsJson`/`ParseModelsList`, a blocking request of at most 30 s); tests and fake-provider replays never use the network. Without any list, an input box asks for a model id.
  - API key: the masked key prompt; the key goes to the key file as in the start flow.
- **Preferences** (noctium's rows and order):
  - `Summarize dialogue when continuing threads [off]`: noctium's yes/no question box (the whole screen less two cells on each side, text hard-wrapped as captured, Yes/No at the bottom, the current value focused). Stored as `summarize_on_continue` in `sweagenttui.json`; nothing reads it yet, since the runtime has no summarizing.
  - `Reasoning effort (low/medium/high) [default]`: Low / Medium (default) / High, first row focused. Written to `AgentConfig::thinking_effort` (1, 2, 3; ProfileStore's low/medium/high levels) through AuthStore. `[default]` is SweAgent's 0, which sends no reasoning field (noctium shows `[medium]`). New threads take it (`AgentSessionInfo::thinking_effort`, applied to the session's provider) and idle threads that still have the previous effort get it through `AgentSessionRuntime::SetThinkingEffort`.
  - `Show reasoning in input pane while running [off]`: yes/no; when on, the busy input bar shows the first line of the turn's latest reasoning after `Thinking(…)`/`Processing(…)` (from the conversation snapshot, so it appears once an assistant message with reasoning has arrived).
  - `Auto-prompt workspace setup when entering a thread [off]`: yes/no; when on, opening a thread without a linked workspace starts the `w` flow (after the tips popup).
  - `Thread view default focus (input/history) [input]`: Input / History; the focus when a thread is opened without a saved draft focus.
  - `Text wrapping in frames [word]`: Word / Character. Stored only: DocEdit always wraps at words (`DocEdit::Format` is not virtual), so Character has no effect yet.
  - `New user experience (help modals)`: yes/no "Show the help popups (new user experience) again?"; Yes clears all "Don't show again" flags.
- **Security** (Enter toggles):
  - `Require approvals for running shell commands [on]`: `AgentConfig::mode`, mini-swe-agent's tool approval mode: on = `confirm` (SweAgent's default), off = `yolo`. Since Task45 the live UI enforces it (Tools and approvals, below); a change applies to every thread from its next tool call.
  - `Enable audit logging (logs prompts/tool use) [on]`: stored as `audit_logging` in `sweagenttui.json` (default on, as in noctium). SweAgent has no audit or trace log to switch yet.

The model, endpoint, key reference, effort and mode are in `~/.sweagent/settings.yaml` (AuthStore); the rest is in `~/.sweagent/sweagenttui.json` next to it. A new model or effort applies to new threads and, through `AgentSessionRuntime::SetModel`/`SetThinkingEffort`, to idle threads that still follow the previous setting (same endpoint and the previous model, or the previous effort). Running threads and threads of another vendor keep theirs. `SweAgentDemo test 48` covers the runtime part.

```sh
TERM=xterm-256color UPP_TUI_DUMP=0 script -q -e -c '/tmp/kilo/SweAgentTui-tui-owned --test-config' /tmp/kilo/SweAgentTui-config.log
python3 examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --config
```

`--test-config` runs in a temporary HOME with fake keys and the captured model list as `~/openrouter-models.txt`. It checks the defaults, an old `sweagenttui.json` and a partial `settings.yaml`, the rows and box geometry of every captured popup at 104×54, the search filter, a walk that changes every setting (and reads them back from `settings.yaml` and `sweagenttui.json`), a vendor change with and without a stored key, ESC at the key prompt, re-entering the key (0600, never in the settings or the trace) and applying a model and effort to idle sessions. The `--config` replay (104×54, fake provider) seeds the captured state (OpenRouter, a fake key, `openai/gpt-6.1-terra`, the captured model ids), creates `testi` and walks `c`, LLM config, the model chooser (Up wraps to the end, typing `luna`, Down, Enter: `Model [openai/gpt-6-luna]`), Back, Preferences, the summarize question (No), the effort popup (Medium), Back, Security, toggling approvals, Back and Back. Two runs produce 33 states and 134 byte-identical files each, and `capture-compare.txt` compares 356 popup rows with the noctium captures cell by cell (text and colors): 352 match. The four differences are SweAgent's defaults: `Reasoning effort … [default]` instead of `[medium]` in the three Preferences screens before Medium is picked, and `Require approvals … [on]` before the toggle (after it, the Security box matches 150843 exactly). The start-flow replay now also passes the model step (fake models file, first model).

## Tools and approvals (Task45)

The live UI (not the fake replays) starts its sessions with the configured provider: SweAgent's `OpenAiCompatibleProvider` with the endpoint, key reference (`${file:~/<vendor>-apikey.txt}`), model and reasoning effort from `~/.sweagent/settings.yaml` (Task41/44). It uses `AgentSessionToolPolicy::APPROVED_TOOLS`: SweAgent's standard tools (`shell`, `file_read`, `file_write`, `file_edit`, `list_dir`), run in the thread's linked workspace (`w`, `AgentConfig::tool_dir`) or else in the session workspace (the current directory, or `SWEAGENT_WORKSPACE`). There is no sandbox.

Approvals come from SweAgent, not from the TUI. `Tool::NeedsApproval()` is true for `shell`, `file_write` and `file_edit`. The agent calls `Agent::WhenApproveTool` before each such call; under `APPROVED_TOOLS` the runtime's gate applies the session's `approval_mode` (`AgentConfig::mode`, saved in the catalog; `Agent::ApprovalRequired`: everything except `yolo` asks) and lets the agent thread wait on a condition variable until `AgentSessionRuntime::DecideToolApproval` is called. `GetToolApproval` returns the waiting call (tool, command or file path, folder). Pause (F6) and Shutdown deny a waiting call. A denied call is not run; the model gets `Error: the user denied this tool call; it was not run.` as the tool result and the turn goes on. `file_read` and `list_dir` never ask.

Security `Require approvals for running shell commands`:

- `[on]` (`confirm`, the default): the UI thread sees the waiting call through `WhenChanged` and shows the approval popup (the start-flow `PopupBox`; noctium has no captured approval box): `Run this shell command?` (or `Write this file?` / `Edit this file?`), the command (at most 8 lines, control characters replaced, long lines clipped), `Thread:` and `Directory:`, then `Yes, run it` / `Yes, and don't ask again for shell in this thread` / `No, don't run it (ESC)`. "Don't ask again" approves later calls of that tool in that thread until SweAgentTui exits (it is not saved). One popup shows at a time; a request that arrives while another popup is open waits for it. Requests of threads that are not open are shown too, with their thread name.
- `[off]` (`yolo`): tools run without asking. A change in the menu goes to every thread (`SetApprovalMode`), running ones from their next tool call.

The first real tool call in the open thread shows the first-time `Running commands:` popup, always before that call's approval popup. Tool calls and results stay in the transcript form of Task26 (`Tool call shell [id]`, the arguments, `Tool result [id]: …`); a result longer than 30 lines is clipped to 30 lines and `... (N more lines)`. Distinct tool blocks are Task 29/47 work.

Errors: before sending, a thread whose key reference (or the provider's default key file) gives no key shows `No API key is set for <vendor>.` and points to `c`, LLM config, API key; the draft stays. A failed turn (HTTP error, unknown model, unreachable endpoint) ends the history with `Error: <runtime error>` and a hint (`Check the API key` for 401/403, `Check the model` for 404 or model errors). The key is never shown.

```sh
TERM=xterm-256color UPP_TUI_DUMP=0 script -q -e -c '/tmp/kilo/SweAgentTui-tui-owned --test-tools' /tmp/kilo/SweAgentTui-tools.log
python3 examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --tools
```

`--test-tools` runs in a temporary HOME with a fake key. It checks the popup text and choices, clipping, the error hints and the missing-key text; then a runtime with `APPROVED_TOOLS` and a scripted provider: No and ESC do not run the command and tell the model, Yes runs it and its output is the result, "don't ask again" runs the next shell call without a popup, and `yolo` runs without any request. It then runs the real `OpenAiCompatibleProvider` against a local fake OpenAI-compatible endpoint on 127.0.0.1 (a thread in the test answering canned JSON or, for streamed requests, SSE): the streamed shell tool call waits for approval, runs, and the streamed answer arrives; the fake key from `~/openrouter-apikey.txt` is the bearer token; the requests carry the model, the tools and the tool result; an HTTP 401 ends the turn with a readable error that does not contain the key. `SweAgentDemo test 49` covers the runtime gate (deny, approve once, approve for the session, `file_write`, `list_dir`, yolo, pause and shutdown while waiting, reload, old catalogs, STANDARD_TOOLS unchanged).

The `--tools` replay (104×54, `--tools-replay`: fake provider, but its shell calls really run under `APPROVED_TOOLS` in a workspace both runs share) creates `tools`, sends `Please run a shell command` (`Running commands:`, then the approval popup with `$ printf 'hello from shell 1\n'`), approves it (tool result and answer `Command output: hello from shell 1`), sends `Please run it again` and denies it with ESC (`The command was denied.`), turns Security approvals off with `c`, reopens the thread and sends a third prompt, whose command runs without a popup. It checks that `settings.yaml` holds `mode: yolo`. Two runs produce 27 states and 109 byte-identical files each.

### Live run (not part of the tests)

A live run talks to the vendor and costs money, so it needs the user's permission. With a key and model configured (start flow or `c`):

```sh
cd ~/some/git/repo   # the session workspace; or link one with w
TERM=xterm-256color SweAgentTui      # the TUI build, for example $OUT/SweAgentTui-tui
```

Create a thread (`n`), open it, link the repository (`w`) if wanted, type `Please run "ls" in shell` and press Ctrl-D. With approvals on, approve the command in the popup. To keep the key out of screen captures, do not open LLM config, API key while recording; the menu shows only `[set]`.

## Noctium flow (Task46)

`replay.py <binary> --noctium-flow [--theme noctium|kilo]` walks the whole noctium flow in one run of the app at 104×54, in the order of the captures in `~/noctium-captures`: welcome, vendor (OpenRouter), a fake key (masked), the model step (search `6.1-terra`), help, the empty list, `n`, the name `testi`, the first-thread tips, opening the thread (tips), `hello world!`, Ctrl-D (`Thread started.`), OK (Thinking), F6 (the answer and `[tokens:{in:2.23K out:12}]`), `Please run "ls" in shell`, Ctrl-D (Running commands), OK (the approval popup), Yes (a real `ls` of the session workspace and the answer with it), Esc (History focus), `w` (workspace intro, the repository chooser, linked), Esc (list), `c` (the `--config` walk: LLM config, the model chooser with search, Preferences, Security), `/` `test` Enter, ESC (search left) and ESC (quit): 63 states. The app runs with `--noctium-flow-replay`: the normal start flow in the replay's empty HOME (with the fake models file), then the thread view's fake provider (held until F6) under `APPROVED_TOOLS` with approvals on. The clock is the fake clock and `TZ=UTC`; the walk shares its steps with `--thread-view` (`thread_view_steps`) and `--config` (`config_walk`).

With `--theme noctium`, every state with a capture (48 screens) is compared cell by cell, text and SGR colors, normalized as the other modes do. `capture-compare.txt` holds a summary table (matching rows per screen) and every differing row with its reason: `deliberate` (a SweAgent choice), `reference` (the capture shows another moment or dialogue) or `gap`. A row without a reason fails the replay. A named theme runs in truecolor (`UPP_TUI_COLORS=truecolor`), so RGB roles reach the capture as given; with both themes the replay checks 36 cells (header, input bar, footer and keys, table header and cursor, popup text, border and masked key, You/assistant labels and texts, typed input) against the roles of `--dump-theme`, and that no screen uses a color that is not a theme role. There is no kilo capture of these screens; the kilo run records its text, ANSI and attribute dumps and checks the roles. Both themes' runs are byte-identical across the two runs.

```sh
python3 examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --noctium-flow
python3 examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --noctium-flow --theme kilo
```

`--theme` also works with the other modes: they then run in truecolor with that theme, their color assertions (`--markdown`, `--negative`, the cursor row of the thread table) read the theme's roles, and the capture comparisons of `--start-flow`, `--thread-list`, `--thread-view` and `--config` are skipped for themes other than noctium.

Parity on 2026-12-20 (noctium theme): 2451 of 2592 rows match in 48 screens. Key prompt and help match fully. Every other list, popup and thread view screen differs only in the footer's program name (`SweAgent` against `octium-v0.devbuild`, 53/54), plus the fake clock's Last Accessed and Last Modified times on the list screens (52/54) and SweAgent's defaults before the walk changes them (`[default]` effort, approvals `[on]`, 51/54). Welcome 46/54 (the SweAgent name widens the box), vendor 52/54 (SweAgent's default vendor has the `*`), typed key 53/54 (masked). Thinking 49/54: the only Thinking capture is of the second turn. Running commands 46/54: SweAgent shows the tool call in the history, has no sandbox texts and the fake provider answers at once. The tool answer, History focus and workspace screens (38–42/54) follow another dialogue: noctium's sandbox runner was missing and a third exchange followed. The fixes made for this replay: `Thread started.` before the message is sent, no request in progress while a tool call waits, the token counter counting a turn when it ends, and State `idle` after a completed turn (was `done`).

## Kilo transcript look (Task47)

The role table also carries four presentation flags, set per theme in the same table as the colors (`--dump-theme` exports them under `"flags"`): `markdown_literal`, `collapsible_blocks`, `message_panels` and `scanner`. The noctium theme keeps the defaults (`markdown_literal` on, the rest off), so its screens stay byte-identical to the build before Task47. The kilo theme turns them over. No painting code tests the theme name.

With `message_panels` the transcript is built by `TranscriptBuilder` (`Transcript.{h,cpp}`) as styled rows: a user message is a panel (the `user_bar` "┃" at cell 2, `panel_bg` from cell 3, the text at cell 5, optionally the message time under it); assistant Markdown is rendered by `RenderTuiMarkdownStyled` (`Markdown.cpp`): headings, bold, italic, inline code, lists, quotes, links (`text (url)`), box-drawn tables with a bold header, horizontal rules, code fences (hidden fence lines, `code_text`) and diff fences (red and green line papers, `diff_marker` signs). Each turn ends with a footer `▣  <mode> · <model> · <duration>` or `interrupted`. Every color comes from a role (`md_*`, `diff_*`, `thought_*`, `footer_*`, `panel_bg`, `user_bar`, `tool_bar`, `transcript_bg`, `muted`).

With `collapsible_blocks`, Thought and tool blocks are one shared collapsible block (`BlockStates`, keyed by session and block). A Thought block (`+ Thought: 1.2s` closed and `- Thought: 1.2s` open; `Thinking` while it streams) can be opened while the reasoning streams. New reasoning deltas append while it is open, and it stays open when the turn ends. A tool block shows its command (`$ cmd`, or `⚙ name [k=v]`) and the first 10 output lines, then `…` and `Click to expand`. A `file_edit`/`file_write` call whose result has arrived shows kilo's diff instead of the one-line success text (`FileEditDiff`, `Transcript.cpp`): the arguments plus the edited file on disk rebuild the changed region, so the block carries three context lines above and below, `-` deletes on the `diff_del_bg` paper and `+` adds on the `diff_add_bg` paper, each row with its line number in the gutter (deletes and context keep the old-file number, adds the new-file one; a replace pair shares its position). A full write or a creation shows every line as an addition; when the target cannot be read or the replacement left no trace in the file, the block falls back to the plain output, and the header narrows to `⚙ file_edit [path]` because the body says the rest. A mouse click on the toggle rows (TUI SGR mouse, or the GUI mouse), `e` with History focus, or `ctrl+e` from anywhere in the thread (survey U11: the visible copy stays kilo's mouse wording; the keyboard path reaches the prompt too) — always the nearest block at or above the transcript cursor — opens and closes it. Reasoning reaches the UI through the new `AgentSessionTextStreamPolicy::TEXT_AND_REASONING_DELTAS`: `REASONING_DELTA` events share the per-turn sequence with the text deltas (`Agent::WhenReasoningDelta`, `LlmProvider::ChatCompletionStreamWithReasoning`, the `on_reasoning` callback of `Upp::ChatCompletion`). Existing callers keep `TEXT_DELTAS` unchanged.

With `scanner`, the input bar starts with an 8-cell scanner (`⬝⬝⬝■` with a head and a four-cell fading tail, roles `scanner_head`, `scanner_tail1..4`, `scanner_idle`) and `F6 interrupt` while a turn runs. A 120 ms UI timer moves it live; with the fake clock (replays) each key moves it one step, so captures are deterministic. Task57/K9 replaces it with the fuller spinner.

Preferences shows `Show message times` (`show_message_times` in `sweagenttui.json`) only for themes with `message_panels`.

On quit, after the terminal has left the alternate screen, the app prints an exit summary for the last thread it opened, with both themes: a BZR block-letter logo (roles `exit_logo`, `exit_text`, `exit_muted`; plain text without a color terminal or with `NO_COLOR`), the thread name, `Session <id>` and the exact command that reopens it. `--session <id>` opens that thread directly after the start flow (an unknown id leaves the list with a message). It opens once the window is open, so the thread starts with a real keyboard focus (Input, or History with that default): keys reach it at once, and Esc moves to History and then to the list, as for a thread opened from the list.

The fake replays keep their session catalog beside the session workspace, never in it (with the broker's `agent-runtime` folder: `sessions/catalog.json` in the parent of a workspace given in `SWEAGENT_WORKSPACE`, which keeps the broker socket path as short as before; `<workspace>-sessions/catalog.json` for a temporary one), so the agent's tools (`ls` in the noctium flow) see only the workspace. A replay that was given its workspace (`SWEAGENT_WORKSPACE` with `--tools-replay`, `--noctium-flow-replay`, `--kilo-transcript-replay` or `--kilo-composer-replay`) keeps it and the catalog, and its exit summary command names the replay switch, its fake `HOME` and the workspace, so it reopens the thread with the same fake provider and never touches the real HOME. A replay with a temporary workspace removes both on exit, and its summary says that the thread cannot be reopened instead of printing a command.

The styled transcript's view state is kept with the session, so a thread reopened in a later run shows it as it was: Thought and turn durations, compaction durations, `interrupted`, the footer's mode word, open/closed blocks and (fake clock) message times. `AgentSessionInfo::view` (a string map in the catalog; missing in older catalogs = empty) holds them, written with `AgentSessionRuntime::SetViewState` (it changes neither the conversation nor the session's times). Only themes with `message_panels` show or store them, so noctium screens are unchanged. `--test-sessions` checks that the entries survive a new runtime on the same catalog and that a catalog without `view` loads; the `--kilo-transcript` replay checks the reopened turn's `· 0ms` footer.

```sh
TERM=xterm-256color UPP_TUI_DUMP=0 script -q -e -c '/tmp/kilo/SweAgentTui-tui-owned --test-blocks' /tmp/kilo/SweAgentTui-blocks.log
python3 examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --kilo-transcript --theme kilo
```

`--test-blocks` checks the block states, the 10-line cut and its toggle rows, open and short blocks, the non-collapsible form, a Thought block closed, open while streaming, appended while open and still open after the turn, narrow wrapping, the user panel, the footer, durations, the scanner frames and the exit summary (logo, rows, roles, quoting). `--test-markdown` also checks the `kilo-*.txt` goldens of the styled renderer (`{style:text}` spans); the literal goldens are unchanged. `--test-tools` streams reasoning and text from the local fake endpoint and checks their order and the stored reasoning.

The `--kilo-transcript` replay (104×54, kilo theme, `--kilo-transcript-replay`) creates `kilo`, sends `please show some markdown styling` (reasoning streams; the closed `Thinking` block and the scanner, which moves one frame per key with F8), presses Esc and `e` (the block opens while streaming), F12 (more reasoning arrives in the open block), F6 (the Markdown answer: heading, inline styles, list, quote, code, link, table and diff; the Thought keeps its open state), then `Please run seq 1 14` (a shell call with approvals off: 10 lines, `…`, `Click to expand`), clicks `Click to expand` (SGR mouse), closes it with `e` and quits. It then reads the exit summary from the pane, checks its rows and roles, runs the printed command (the thread opens directly), quits again and checks that the same summary is printed. It checks the element roles against `--dump-theme kilo` and writes `capture-compare.txt`, which compares the corresponding blocks with the kilo captures cell by cell. Every block is anchored at a text row, because kilo anchors the conversation at the bottom. Differing rows are listed with their reasons. The other replays read the flags, so they pass with `--theme kilo` too: they check the styled equivalents of the literal markers.

## Kilo composer, pickers, shell mode and /compact (Task48)

Task48 was narrowed to the shared picker panel, the slash popup, composer modes, `!` shell mode, `/compact`, the toast and copy on select. The rest of the kilo TUI work is in phase 6, tasks 49-61: the command palette, session list actions, prompt history, the model and variant switch, the status dialog, notifications, the retry dialog, the sidebar, the fuller spinner, the theme switch, the keymap, the changed-files dialog and the skills and MCP dialogs.

The role table carries five more presentation values: `picker_panels`, `composer_panel`, `toasts` and `copy_on_select` (under `"flags"` in `--dump-theme`) and `backdrop_alpha` (top level, kilo 150). Noctium keeps them off, so its popups, composer and screens are byte-identical to the build before Task48. Kilo turns them on. New roles: `picker_*`, `composer_bg`, `composer_screen`, `composer_variant`, `mode_code`, `mode_ask`, `mode_debug`, `mode_orchestrator`, `mode_plan`, `mode_shell`, `divider`, `toast_*` and `selection_*`. No code tests the theme name.

**Picker** (`Picker.{h,cpp}`) is one panel for every list chooser. A `PickerSpec` gives the title, the search row, items with sections, a detail column, a shortcut, `current` (●) and `ok` (✓) marks, the hint row, the size (60 or 88 cells) and an optional focus. `PickerRows` applies the fuzzy subsequence filter (a match on the name ranks above one on the detail or keywords; sections are ordered by their best item). The panel's height follows the rows, up to half the screen. The selection is the amber bar. In TUI, `RunPicker` opens a full-screen window that repaints the screen it covered, dimmed to black at `backdrop_alpha`. In the GUI, the backdrop is a dimmed paper. `PopupAsPicker` and `RunPopupOrPicker` turn the vendor and model popups into pickers when `picker_panels` is set ("Connect a provider", with ✓ for a vendor that has a key and ● for the current one; "Select model", which starts on the current model). Other popups stay as they are. The `dropdown` form is the slash popup. Later phase 6 dialogs need only a `PickerSpec`.

**Composer** (`composer_panel`). The input is a panel with the mode's bar (`┃` at cell 2), the panel paper, a mode line `<Mode>  · <model> <provider>` and the `╹▀▀` edge. The input bar stays on the row above, so the panel is rows 48-52 at 104×54 (one row lower than kilo's). Tab cycles Code → Ask → Debug → Orchestrator → Plan, coloured gray, yellow (255,221,0), dark yellow (204,167,0), light blue (55,148,255) and gray. The mode is kept per thread (`AgentSessionInfo::agent_mode`, `AgentSessionRuntime::SetAgentMode`) and applies from the next request:

- Ask sends no tools.
- Plan sends only the read-only tools (`file_read`, `list_dir`).
- Code, Debug and Orchestrator send every tool; Debug and Orchestrator are labels only.

The footer of a turn names the mode it ran in.

**Slash popup.** `/` at the start of the composer opens the commands above it: `/compact`, `/copy`, `/config`, `/new`, `/help`, `/rename <name>`, `/workspace`, `/tag <project>`, `/unstash`, `/stashes` and `/menubar`, with name and description columns, filtered by name as you type. Enter or Tab runs a command, or pre-fills one that takes an argument. Esc closes the popup. `/name args` with Enter or Ctrl-D runs the same commands. `/help` opens the command palette (Task49).

**Shell mode.** `!` on an empty composer enters shell mode: an amber bar, `Shell` and `esc exit shell mode` (Esc, or Backspace on an empty input, leaves it). Enter runs the line through `AgentSessionRuntime::RunShell` in the thread's workspace. The runtime uses the agent's `shell` tool, so the Task45 approval setting and popup apply. The command and its output are stored as local messages (`ConversationMessage::local`). They show as the tool block (`$ cmd`, 10 lines, `Click to expand`) with a footer without a duration. Local messages are never sent to the model, and the counter does not change.

**/compact** runs `AgentSessionRuntime::Compact`. The agent sends the conversation with `Agent::CompactionPrompt()`, without tools. The answer becomes the summary message (finish `compaction`), and `Conversation::context_start` moves to it, so later requests start from the summary. The thread shows a `── Compaction ──` divider, the summary and a footer `▣  Compaction · <model> · <duration>`. The token counter then counts from the summary (`[tokens:{in:2.00K out:0}]` in the replay). A failed compaction shows a toast.

**Toast and copy on select.** With `toasts`, a toast is a panel in the top right corner with blue side bars. It closes after 5 s, and replays end it at the next key. With `copy_on_select`, a mouse drag over the transcript shows the selection inverted, and on release the text is copied and "Copied to clipboard" is shown. Ctrl-A still selects everything. The copy uses OSC 52 when `TuiCapabilities::osc52_write` is set (`UPP_TUI_OSC52=1`), otherwise the platform clipboard. In the GUI, it uses the platform clipboard. `/copy` copies the last answer.

```sh
TERM=xterm-256color UPP_TUI_DUMP=0 script -q -e -c '/tmp/kilo/SweAgentTui-tui-owned --test-picker' /tmp/kilo/picker.log
TERM=xterm-256color UPP_TUI_DUMP=0 script -q -e -c '/tmp/kilo/SweAgentTui-tui-owned --test-composer-modes' /tmp/kilo/modes.log
python3 examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --kilo-composer --theme kilo
```

`--test-picker` checks the fuzzy match, the regrouping of sections, the geometry of the provider, model and session pickers and of the dropdown, "No matches", the text rows, the selection bar, the ✓ and ● gutter, the dimming, the cursor (wrap, paging), typing into the search and the vendor and model conversions under both themes. `--test-composer-modes` checks:

- the flags, the mode cycle and its roles;
- the slash filter and popup geometry, the copied text and `/help` as the command palette;
- on the runtime: a turn's counter; a shell command in Plan mode that stays local, is not sent and leaves the counter as it was; a gated shell command that waits for approval and is denied; `/compact` moving the context start and resetting the counter.

`SweAgentDemo test 50` checks the runtime API with a recording provider:

- `Compact` sends the conversation with the compaction prompt and no tools, and the next request starts from the summary;
- Ask sends no tools and Plan sends only the read-only ones;
- `RunShell` runs locally and is never in a request.

The `--kilo-composer` replay (104×54, kilo theme, `--kilo-composer-replay`, `UPP_TUI_OSC52=1` outside tmux's passthrough, tmux `set-clipboard on`) takes these steps:

1. Creates `kilo` and sends `hello` (21.40K in).
2. Types `/` (all commands) and `com`.
3. Presses Enter (`/compact`: the divider and the running footer while the fake provider holds), then F6 (the summary, `Compaction · 1m 0s`, 2.00K).
4. Presses Tab four times (Ask, Debug, Orchestrator, Plan).
5. Types `!` and `seq 1 12`, presses Enter (the approval popup) and Yes (the block, the counter unchanged).
6. Presses Tab (Code).
7. Drags the mouse over the answer (inverted, the toast, `tmux show-buffer` is the text), then presses F8 (the toast closes).
8. Opens the model picker from LLM config (searches `luna`), then the provider picker.
9. Task49: ctrl+p in the thread list (the list's commands), then in the thread (its commands), types `mode` and runs "Cycle the agent mode" (Ask), opens `/help` (the same palette), and quits.

It checks the roles of the popup, divider, mode bars and words, panel paper and edge, shell hint, selection, toast and pickers, and the dimmed backdrop. It writes `capture-compare.txt` against kilo captures 153839.186, 153914.387, 153933.786, 154533.375, 154603.313, 155503.338, 151718.272 and 151642.004. On 2026-12-20, 32 of 58 compared rows matched cell by cell: the divider, the toast, the selection colors, the picker titles and search rows, the shell block frame and the composer edges and margins. Every other row differs in fake data (the model name, the commands, `seq` instead of `ls`) or in the documented layout (the input bar above the panel, and the shell hint in the input bar).

## Command palette (Task49)

`Commands.h`/`Commands.cpp` hold the command table. It lists every command once, with:

- its title, section and description;
- up to two keys, each with the places where it works (the thread list, or the thread view with the Input pane, the History pane or neither focused);
- its slash name;
- the theme flags it needs (`picker_panels`, `composer_panel`, `collapsible_blocks`).

`SessionWindow::HandleKey` looks keys up in this table (`FindKeyCommand`) and runs them through `RunCommand`. The slash popup (`SlashSpec`) and the palette (`CommandPaletteSpec`) are built from the same table. Some keys stay outside it: the slash popup's own keys, shell-mode editing, `/name args` lines, text keys of the composer and the test hooks of the fake replays (F9 failure, F11, F12).

**ctrl+p** (themes with `picker_panels`; kilo-151500.563, 151535.730, 154117.281) opens the palette, and so does `/help`. It is the shared Picker panel (Task48), titled "Commands", and shows the commands of the current view:

- the one view (the front page reports its panes too): Thread, Prompt, Agent, View, Threads (Switch thread, Move the thread), App. The list-only commands (new/open/search/archive/delete/prev/next/import) are gone with the list; what they did lives in the sessions picker or the front page.

Each row has the title, the slash name as a muted detail, and the keys that work in this view, right-aligned ("ctrl+d, f5"). The first command is selected (the amber bar). Typing filters with the fuzzy subsequence match; the description is searched too. Enter runs the command where the focus was, and Esc closes the palette. When the list is taller than the viewport, the panel scrolls windowed like kilo's does (kilo-151535.730): Page up/Page down move by whole pages and wrap at the ends, Up/Down step one row (also wrapping), and a muted "▲"/"▼" cue at the inner right edge shows that rows are above or below the window. A filtered list shortens to its matches, anchored at the top. In noctium, ctrl+p does nothing, as before, and the noctium screens are unchanged.

**Menu bar.** Hidden by default, like kilo (Seppo, 2026-12-25): alt+m, `/menubar` or the palette's "Toggle the menu bar" shows a strip under the title listing the palette's sections with their numbers (` 1 Thread   2 Prompt   …   6 App`), and the choice persists in `sweagenttui.json` (`menu_bar`; the Preferences menu has its own row). While the bar shows, alt+1..6 opens the numbered section as a picker of its commands — the same shared Picker as the palette, filtered to the section — and Enter runs the picked one where the focus was; Esc closes it. The panes slide down one row while it shows.

`--test-commands` checks the table (no key bound twice in one place), every key the window used to hard-code (in both themes), the slash order, both palettes, the filter and the panel rows at 104×54. The `--kilo-composer` replay (step 9 above) checks the palette's roles, its keys and that it runs a command.

## Session list actions (Task50)

Next to `a`/`u` (archive, Task42) and `n`/`/rename` (rename, Task43), the thread list can delete and move threads. All three keys are in the command table, so the palette lists them.

- **`d`** (thread list, both themes) asks `Delete thread "<name>"?` ("Its conversation is deleted for good.") with "Yes, delete it" and "No, keep it (ESC)". No is focused, so Enter right after `d` keeps the thread. Yes calls `AgentSessionRuntime::Delete`, which removes the catalog entry and the conversation file (`<workspace>/.sweagent/sessions/<id>.json`) and ends the session's worker. A busy thread (running, queued, stopping, waiting for a tool approval, or with a job or input about to run) is refused. If the file cannot be removed, the thread stays in the catalog. Either way a "Delete failed: ..." popup gives the reason.
- **`m`** (thread list, and the History pane of a thread) moves the thread to another workspace folder. This is SweAgent's form of kilo's "Move session" (dialog-move-session). Kilo moves a session to another directory of its project. SweAgent has one global catalog and no project directories, so the closest safe version is to move the thread's storage and workspace. The chooser lists the thread's own folder first (`*`, or the dot under "Current" in the kilo picker), then every other existing workspace of the catalog, the git root and the current directory, and finally "Another folder..." to type a path. `AgentSessionRuntime::Move` copies the conversation file to `<folder>/.sweagent/sessions`, reads it back, and makes the folder the thread's `workspace_dir` and `linked_workspace`, so its tools run there and the title shows it. Only then does it remove the old file. Like delete, it is refused while the thread is busy. It is also refused if the folder already holds a conversation file with the same id. Per-workspace data of the old folder (memory notes, cron, profiles) stays where it is.
- **`l`** (themes with `picker_panels`; kilo's ctrl+x l, capture kilo-154008.419) shows the threads as a picker titled "Threads". Threads that are not archived are listed newest first under their day ("Today", "Yesterday", "Dec 17"). The open thread has the dot, and a busy one shows "running". The hint row reads "delete ctrl+d  rename ctrl+r". Enter opens a thread. The first ctrl+d replaces the row with "Press ctrl+d again to confirm" on the `picker_danger` bar (a new role: kilo's error red; noctium has no pickers). A second ctrl+d deletes the thread; a cursor move or any other key cancels. ctrl+r renames at once. After an action the picker comes back. These keys are `PickerAction`s of the shared Picker (Task48). Since then the picker also pins/unpins (ctrl+f), switches the workspace scope (ctrl+a), archives or unarchives (ctrl+e), sets or clears the thread's project tag (ctrl+t) and filters as you type (the archived threads appear under "Archived"); it is opened by `l`, the ctrl+x l leader chord (whose 1-9 quick-switch and m model switch came with it) and the palette's "Switch thread" — and since the list was removed it is the only list there is.
- **Project tags.** Every thread carries at most one project (`AgentSessionInfo::project`, set by `AgentSessionRuntime::SetProject`: trimmed, control characters and over-long names refused, an empty value clears it; a new tag moves Last Modified like a rename does, and older catalogs load without one). In the picker, ctrl+t opens `Project tag for "<name>" (empty clears it, ESC cancels):` pre-filled with the current tag; a tagged row shows `#project` as its detail. Typing `#name` into the search filters the list to the threads whose project starts with it (case-insensitive; text after the token still searches the names, `#` alone lists every tagged thread, and untagged threads never match); while it is active the title names the filter ("Threads (all workspaces) #ou"). In a conversation `/tag <project>` sets the tag directly and a bare `/tag` opens the same box; both are in the command table ("Tag the project"), so the palette lists them. The hint row keeps five pairs at the 88-cell panel ("delete ctrl+d  rename ctrl+r  pin ctrl+f  archive ctrl+e  tag ctrl+t"); when the scope pair would no longer fit (its unscoped label "this workspace" is long) the renderer drops it — the title always names the scope — and with the scope set the short "all ctrl+a" fits again. `SweAgentDemo test 53` covers the runtime side (trim, refusals, times, clear, catalog round trip, older catalogs without the key), `--test-sessions` the picker rows and the `#` filter, `--test-picker` the filter and the titled suffix, and `--test-commands` the table entry.

`SweAgentDemo test 52` covers the runtime side: refusals while running or waiting for an approval, the file and catalog after delete and move, a failed delete (read-only folder), a move onto an existing file, and a reload. `--test-session-actions` checks the popups, the move targets, the picker rows and actions, and the kilo move picker. `--test-picker` checks the confirm mark, and `--test-commands` checks the new keys and palettes. The replay below uses `--session-actions-replay`: the fake provider in the workspace named by `SWEAGENT_WORKSPACE`, so that the move chooser lists the same folders in both runs.

```
python3 examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --session-actions
python3 examples/SweAgentTui/replay.py /tmp/kilo/SweAgentTui-tui-owned --session-actions --theme kilo
```

The replay creates alpha, beta and gamma, then runs beta (held). It then checks the following:

- `d` and `m` on beta are refused while it runs;
- ESC and No keep gamma, and Yes deletes it;
- alpha moves to the repository and then to a typed folder;
- in noctium `l` does nothing;
- in kilo, `l`, ctrl+d twice (alpha deleted), ctrl+d twice on the running beta (refused), ctrl+r (renamed), Enter (opened), `l` in its History pane;
- after F6, `d` deletes the last thread.

After the run it checks the catalog and the conversation files of every folder, the picker title and the confirm bar roles, and the screens for colors that are not theme roles. The rename box is left out of that last check: its selected name uses EditString's own highlight, which is not yet a theme role (as in the thread view's rename). The noctium screens of the other replays are unchanged, and the noctium footer hints still name only Archive (the hint row is Task63).

## GUI parity (Task72-78)

The `+GUI` build paints the same roles at the same places as the TUI. Where the two backends differ, the difference is in one shared place:

- Palette slots: a role color `Color::Special(n)` goes through `ThemeColor` (`ThemeRole::Ink`). TUI builds keep the slot, so the terminal's palette applies; GUI builds paint `SlotRgb(n)`, xterm's default palette (the TUI's ANSI16 table). `--dump-theme` still shows `slot:<n>`.
- Default paper: a Null paper shows the terminal's default paper in TUI builds and the `screen_bg` role in GUI builds (`PaintDefaultPaper`, the GUI picker backdrop). Noctium leaves it Null (the Chameleon paper); kilo sets its screen color, so the kilo thread list and the start-flow backdrop are dark in the GUI as in the TUI.
- Styled transcript width: the rows are built for at most two more columns than fit in the History pane (`TuiDocEdit::TextColumns`), so no row wraps where a scroll bar is wider than a cell.
- Scroll indicator: the History pane's scroll bar is one cell wide in both builds; the scroll overlay covers it (in the GUI with the `transcript_bg` paper and the `text` ink), and the mouse still drags the bar under it.
- Bars and blocks: `DrawCellText` draws `┃ ╹ ▀ ▄ █` as filled rectangles of their cells in GUI builds, so panel bars, the composer edge, toast bars and the scroll thumb join as in a terminal.
- The first character of a plain transcript line is restored after DocEdit's left border only in TUI builds, where that border is a whole cell.
- A transcript line in a role (the noctium `Octium:`/assistant text, `You:`, the styled rows) is drawn over DocEdit's own text. A TUI cell drawn again replaces the old one; GUI builds paint the row's paper again first (`TuiDocEdit::ClearForRedraw`) and draw the base ink only outside the spans, so each glyph is drawn once (follow-up of Task77).
- The fake replay clock ignores pure modifier keys (`IsModifierKey`), which the GUI sends as keys of their own, so a GUI walk shows the same times as the TUI.

Checks: `--test-picker` (slot mapping, `screen_bg`), `--test-sessions` (modifier keys), and an on-screen walk of both builds on a private Xvnc display (`~/tmp/sweagent-build-logs/task71/walk-gui.sh`).

## Serial tty bridge (2026-12-30)

A thread can carry a serial console as its `tty` tool: a unix socket
(`/home/sblo/freebsd-serial.sock`) or a character device (`/dev/ttyUSB0`, raw 8N1 at
115200). The agent writes with `send` and gets back whatever the console produced during
the `wait_ms` window (default 1500) as the tool result; calls are approval-gated like
shell. Bytes arriving between two calls are buffered daemon-side (`TtyChannel`), never lost.

- Launch: `sweagenttui --tty <endpoint>` attaches to the `--session` thread and seeds new
  threads; the catalog remembers the endpoint per thread afterwards.
- While running: ctrl+p -> "TTY attach" (or `/tty [endpoint]`); clearing the path detaches.
  After attaching, a popup reminds the command that reaches the same tty by hand from
  another terminal: `socat UNIX-CONNECT:<sock> STDIO` for sockets, `screen <dev> 115200`
  (or picocom/minicom) for devices.
- Wire level: `AgentSessionRuntime::SetTty` and the `set_tty` broker verb; the runtime owns
  one channel per attached session and reconnects on the next call if the peer restarts.

## Peek notes and the MyAgentInputs backup (2027-01-01)

Peek notes are speculative steering threads (Seppo's design, `uppsrc/SweAgent/PeekNotes.{h,cpp}`):
an append-only JSONL journal beside the shared session catalog (`peeks.jsonl` in the same config
package dir), folded by id -- every line carries a full revision, the last one wins, junk lines skip.
A note carries id, created, author, title, body, scope ("local" | "zone" | "network"; only local and
zone exist so far -- zone appends best-effort mirror to `/srv/zone/shared/peeks.jsonl`, network waits
for the cross-zone transport pillar) and its event history (answers, promotes).

- Drop one: `/peek-new [text]` or the palette; its first line becomes the title. The author is the
  operator; scope starts local.
- Review: `/peeks` or ctrl+x p lists them with their folded status (`pending`/`answered`/`promoted`);
  Enter reads one in a read-only popup.
- Answering is a worker tool: `list_peeks` (the default prompt tells agents to check pendings at turn
  start) and `peek_answer(id, text)` -- the answering identity is pinned from the dispatch context,
  the mailbox invariant, and an answer never enters any transcript while it waits.
- Promote: at a turn end an answered-but-not-promoted note is offered on the SELECTED thread ("Make
  '<title>' the next move?"); elsewhere it only toasts once. Accepting creates a new thread seeded
  with the steering and the answer as a draft (Enter sends after review) and links both ends with a
  promote event.

MyAgentInputs (`examples/SweAgentTui/InputArchive.{h,cpp}`) is the operator-side mirror: every prompt
sent through the composer (and every `!` shell command) queues into `~/Documents/MyAgentInputs/`. At
the moment the reply-suggestion ghost rises -- the same transition that ends a turn -- the entries
write to `YYYY-MM-DD.md` (`## HH:MM -- <thread>`, the verbatim prompt as a blockquote, then
`**Between turns:** tools/errors/finish/tokens/duration`, all pulled deterministically from the
conversation metadata, never from a model call) plus a `YYYY-MM-DD.jsonl` mining sidecar. The dedup
keys persist in `archived.keys`, so repeated flush hooks and restarts never double-write; feeders and
peers never pass the composer and stay out by construction. A write failure toasts once and keeps
the entries pending for the next turn end.

`--test-input-archive` covers the archive headlessly in a temporary HOME (writes, the digest line,
dedup, entry isolation between threads, an unwritable directory), and `--test-tools` carries the peek
store's fold units (revision folding, pinned answerer, promote link, junk-line skip).
