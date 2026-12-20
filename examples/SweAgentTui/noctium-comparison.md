# Noctium comparison: 80×25 thread view

On 2026-12-17, the local Noctium executable and the SweAgentTui Task28 fake-provider replay were captured in private 80×25 tmux panes with `TERM=xterm-256color`. Noctium used an isolated temporary HOME, a dummy API key and a locally seeded dialogue; no model request was made. Both message captures contain `Prompt Session 1` followed by the same assistant text with a heading, emphasis, link and fenced shell code. The empty view states have different session names and SweAgentTui initially contains a draft, so they are geometry comparisons, not pixel-identical states. Captures for this run are in `/tmp/tui-task38-compare/` as `noctium-{empty,message}.{txt,ansi}` and `sweagent-{empty,message}.{txt,ansi}`.

| Area | Noctium capture | SweAgentTui capture |
| --- | --- | --- |
| Header | Row 0: `Thread: Parity | workspace: (not configured)` | No equivalent header; history starts at row 0 with a one-column left inset. |
| History | Rows 1–17; content starts at column 0. | Content starts at column 1; status is on row 15 and the history area above it is framed/inset by the control. |
| Input | Row 18 is the input label; rows 19–23 are input; full width. | Status row 15, with composer below it starting at column 1; row 24 has no bottom navigation. |
| Navigation | Row 24 contains navigation and `Send:Ctrl-d`, focus and version hints. | Function-key hints occupy row 15; no bottom navigation. |
| Assistant | Separate underlined `Octium:` label; assistant text ANSI SGR 34 (blue). | `Assistant:` shares the first content row; text uses RGB #FFFFFF. |
| Code | `echo hello` uses italic SGR 3 and bright blue SGR 94; the fenced markers also appear in this capture. | `| echo hello` uses the same RGB #FFFFFF as other transcript text; no italic. |

ANSI palette indexes describe terminal colors, not fixed RGB values. Noctium's capture preserves the Markdown heading, emphasis and link markup as literal text; SweAgentTui's Task28 renderer converts these to textual presentation markers. This comparison establishes observed differences, not overall parity or an exact RGB mapping. Further work needs a matched replay that checks layout, state, cell attributes and resize behavior before changing the frontend.

## Task38 implementation

The session detail view places a thread/workspace header at row 0, unframed history from row 1, the status/input label at row 18, five editor rows at 19–23, and navigation at row 24 in an 80×25 pane. Assistant output requests ANSI palette slot 4 (SGR 34), and fenced-code content requests italic and slot 12 (SGR 3 and 94). These are palette indices and follow the user's terminal palette, as in Noctium. The follow-up below records subsequent label, background, Markdown and keyboard improvements and the remaining differences.

The `--markdown` replay captures text, ANSI and cell attributes and explicitly asserts the 80×25 rows and assistant/code SGR sequences, then compares both complete replay trees byte for byte. The original Noctium capture above remains the reference; this is a targeted improvement rather than a claim of full application parity.

## Follow-up

The session transcript now uses separate underlined `You:` and `Octium:` labels and preserves Markdown and fenced code literally. Header and status/navigation rows use palette background indices 2 and 6 respectively, matching the captured SGR 42 and 46. History and input use terminal-default background, matching Noctium's SGR 49; the TUI cell dump records the background as `.`. A package-local TUI cell-buffer clear is used because `DrawRect(Null)` is transparent rather than an erase operation; it honors the paint clip. Tab inserts a literal tab in the composer, Ctrl-D sends, Esc moves input focus to history and then returns to the list, and `i` returns focus to the input. Existing F-key and Shift-Tab alternatives remain available. Noctium workspace and rename actions are not implemented.

The fake-provider replay verifies a literal tab in the composer, Ctrl-D, Esc and `i`, selects the transcript with Ctrl-A, clears the selection, and resizes from 80×25 to 40×15 and 100×30. It captures text, ANSI and cell attributes and compares two complete trees byte-for-byte. `/tmp/sweagent-tui-replay-9ttjqys3/replay-1/step12` and `step14` are unselected, bottom-following 40×15 and 100×30 captures; the corresponding Noctium captures are `noctium-40x15` and `noctium-100x30` under `/tmp/tui-task38-compare`. Both place input/navigation on rows 8/14 and 23/29. After adding the reference blank line before fenced code, both display the assistant paragraph on row 1 and the opening fence on row 3 at 40×15; at 100×30 both show the opening fence on row 9. Scrollbar glyphs, focus and status text still differ. The 80×25 replay checks selected attributes separately; it does not claim an equivalent Noctium selection interaction.

Message role and code-block presentation are now carried in per-paragraph frontend metadata rather than reconstructed from displayed role-label text. The `--negative` replay puts `Octium:`, a code fence and `USER_SENTINEL` in a user message; the user lines remain normal while the real assistant label and code retain their SGR 34 and italic SGR 94. Two six-state, 25-file trees matched byte-for-byte in `/tmp/sweagent-tui-replay-ao8o6z18`. The runtime API inspected for this pass exposes workspace information but no session-rename operation; workspace and rename UI remain outside this pass.

## Scrollbar, focus and selection comparison

At 80×25, both fitting histories hide the scrollbar. At 40×15, the package-local overlay draws `▲`, `│`, one `█`, and `▼`: top position is `▲█││││▼`, bottom position is `▲││││█▼`, matching the Noctium capture's bottom column. The overlay delegates pointer input to the underlying ScrollBar; this replay covers scripted keyboard scrolling, not pointer dragging. Its thumb is one cell and reflects the scroll offset as history grows.

The status begins `What can I help with?` and ends `O₂` as in the Noctium capture. Between them SweAgentTui retains session/focus information, which Noctium does not show in the same form. The bottom navigation changes from `FocusHistory:ESC` to `FocusInput:i Back:ESC` as focus moves; unsupported workspace and rename shortcuts are omitted. As in Noctium, shortcut-key cells use SGR 31 and the surrounding text uses SGR 30 on SGR 46 cyan. The replay compares the common 42-cell prefix at 80×25 and its 40-cell clipped version at 40×15 against normalized reference cells; `navigation-cells.txt` records every compared coordinate. The raw `.attrs` dump represents these special palette colors as `000000`, so the color comparison uses the ANSI indices rather than treating those RGB-like tokens as actual RGB.

At 80×25 and 40×15 the Noctium history captures before and after Ctrl-A are byte-identical in both text and ANSI (`noctium-{80,40}-history` and `noctium-{80,40}-ctrl-a` in `/tmp/tui-task38-compare`). Ctrl-A selection in SweAgentTui is a retained DocEdit extension: replay captures selected and unselected states at both sizes and verifies the highlight changes and clears. Thus selection behavior is explicitly different, rather than a claim of Noctium parity. The 17-state replay trees at `/tmp/sweagent-tui-replay-lsfwzol8` contain the focus, scrollbar and selection captures.

SI's assessed rename contract is recorded as Manager issue OuluBSD/SuperIntelligence/1, linked to SI/4/38. It requires an SI-owned runtime API and tests before any rename control is exposed.

## Pointer drag

Run `python3 examples/SweAgentTui/pointer-replay.py /tmp/kilo/SweAgentTui-tui-owned` from the checkout root. The test checks that display `:107` is free, starts its own Xvfb, attaches an xterm with a 9×15 font to a private tmux server, and stops only the processes it started. It waits for the application to report each mouse-down, motion and mouse-up event before sending the next one. An initial run without event acknowledgements missed a drag, so it is not considered deterministic evidence.

In `/tmp/sweagent-pointer-qhyor305`, the 80×25 drag sent down at `(79,16)`, motion and up at `(79,2)`; the displayed thumb moved from row 16 to row 2. At 40×15, down was `(39,6)`, motion and up were `(39,2)`, and the thumb moved from row 6 to row 2. Each pair of runs produced 18 byte-identical text, ANSI, cell-attribute and event-summary files; a second independent pair also matched. The comparison verifies the SweAgentTui drag path, not Noctium mouse-drag behavior. No screenshot pixels or active terminal-palette RGB values are inferred from the indexed ANSI comparison.

## Task43

Rename (`n`) and workspace (`w`) in History focus, the title bar with the linked workspace, the busy input bar, the token counter and the first-time popups now exist; see the Thread view section of README.md. The footer hints are clipped at the right edge as in noctium, which at 80 columns cuts `Back:ESC` after `Back:`.

## Task46: current parity at 104×54

The `--noctium-flow` replay (README, Noctium flow) walks the user's whole path through the 2026-12-19 captures in `~/noctium-captures` in one run and compares the 48 states that have a capture over all 54 rows, text and SGR colors. On 2026-12-20, 2451 of 2592 rows matched. Every remaining difference carries a reason in the replay's `capture-compare.txt`:

| Screens | Rows | Differences |
| --- | --- | --- |
| Key prompt, help | 54/54 | none |
| Lists, popups and thread view screens up to the answer (11) | 53/54 | the footer's program name, `SweAgent` instead of `octium-v0.devbuild` |
| Welcome | 46/54 | the SweAgent name widens the box by two cells |
| Vendor | 52/54 | SweAgent's default vendor OpenRouter has the `*` (noctium: OpenAI) |
| Typed key | 53/54 | the key is masked (noctium echoes it) |
| Thinking | 49/54 | the only Thinking capture is of the second turn |
| Running commands | 46/54 | the tool call shows in the history, no sandbox texts, fake clock |
| Tool answer, History focus, workspace intro and chooser | 38–42/54 | another dialogue (noctium's sandbox runner was missing, then a third exchange), the tool call and result in the history, no clone/sandbox texts, the replay's repository path |
| List after the thread, configuration, model chooser, search (26) | 51–53/54 | footer name, fake clock times, SweAgent's defaults before the walk changes them (`[default]` effort, approvals `[on]`) |

Fixed for this replay: `Thread started.` shows before the message is sent (145706.421); the input bar counts no request in progress while a tool call waits (`req:1`, 145803.858); the token counter adds a turn's usage when the turn ends (145803.858); the thread State after a completed turn is `idle` (150412.713), not `done`. Not compared, because noctium has no such screen: SweAgent's model step in the start flow and the approval popup (noctium runs commands in its sandbox unasked). With `--theme kilo` the same walk runs to completion; its colors are checked against the kilo roles of `--dump-theme kilo`, and no screen uses a color outside the role table.

## Task47 note

The literal Markdown decision of Task28 applies only to themes whose role table sets `markdown_literal` (the noctium theme, the default). The kilo theme uses the styled transcript (see README, Task47). The noctium replays stay byte-identical to the build before Task47.
