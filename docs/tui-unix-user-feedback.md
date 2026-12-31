# SweAgentTui / ManagerApp feedback ledger (unix-user agents as the test fleet)

Standing deliverable per Seppo 2026-12-28: agents work THROUGH SweAgentTui as unix users (tmux
send-keys / capture-pane); every friction they hit gets recorded here with a human-usability
verdict, then fixed fast. No "AI understands only" solutions — if a workaround is agent-only,
the underlying UX still gets fixed or explicitly justified.

Entry format: F# — symptom / evidence / agent workaround / human impact / disposition.

## Pilot smoke 2026-12-28 (operator-driven, swarm-beta account, daemon-backed)

Baseline proof FIRST: composer -> Enter -> thread -> broker daemon -> provider -> rendered
answer ("PONG", 591ms, token counter live). The whole chain works under tmux automation with
plain `send-keys -l` + Enter and `capture-pane` reads. Positive ergonomics noted: typed text
reaches everything; Enter activates defaults.

F1 — **Thread workspace shows "(not configured)"** even though the TUI was launched from
`/home/swarm-beta/jam` and settings carry `workspace_dir: "."`. Relative workspace paths do not
survive into threads. Workaround: launch with `SWEAGENT_WORKSPACE=<absolute>` (the designed
caller-supplied override, AgentSessionRuntime.cpp). Human impact: HIGH — a person who opens the
TUI inside their project reasonably expects threads to work there; silent fallback to nowhere
means the agent edits files outside the repo. Fix candidate: resolve config/CWD workspace to an
absolute path at thread creation, show the resolved path in the thread header either way.
Disposition: OPEN (workaround shipped for G3; code fix next).

F2 — **Three sequential onboarding popups on first use** (welcome -> shortcuts cheat sheet ->
"Thread started"), each requiring its own keypress, and the dismissal key is inconsistent:
Enter worked for two, only Escape cleared the third; Down+Enter picker navigation misbehaved
(known Execute()-modal tmux-injection quirk). Human impact: MEDIUM — mildly annoying for people,
but the inconsistency (sometimes Enter, sometimes Esc) will burn every scripted driver. Fix
candidate: unify dismiss keys for these info boxes; pre-seed dismissed_help entries for
provisioned accounts. Disposition: OPEN.

F3 — **Response content hidden behind persistent overlay**: the assistant answer existed
(tokens out:21) but was invisible until the popup was dismissed; a driver that does not know
the Esc rule concludes "agent did not answer". Overlaps F2. Disposition: OPEN (same fix family).

F4 — Environment note (not a bug): drive agent TUIs via per-agent tmux servers on world-write
sockets under /tmp/jam-tui/, each pane pinned to its account with
SWEAGENT_BROKER_SOCKET=runtime/<agent>/agent-runtime/sessions.sock; daemons already run
shared-group mode. Workspace via SWEAGENT_WORKSPACE absolute path (see F1).

## First TUI work lanes 2026-12-28 (three agents as unix users + ManagerApp proof attempt)

All three review-lane assignments ran THROUGH SweAgentTui panes driven by send-keys/capture-pane:
beta VERIFY 2/2 + claim saved; alpha VERIFY 2/2 (make test + verify.sh) + claim saved; gamma saw
integrate-merge history + claim saved. Tool calls and results render inline in-thread (good
transparency for human watchers too). Live status line ([time/req/tools counters], F6 interrupt
hint) gives the driver observable state.

F5 — **Daemon-hosted sessions silently lose the shared Plans root.** Agent claims saved as
scope=personal landed in <passwd-home>/Plans/user-memory (per-account silos), NOT the team's
shared-plans root: swarm-jam-start-daemons.sh never exported SWEAGENT_PLANS_ROOT to the daemon.
Fix applied to the launcher (export added); requires daemon restart cycle to take effect. Human
impact: HIGH-class silent failure -- coordination features appear to work ("Memory saved") while
being invisible to everyone else. Disposition: FIX SHIPPED (script), verification pending restart.

F6 — Thread header still reads "workspace: (not configured)" even with SWEAGENT_WORKSPACE set at
launch; tools then ran somewhere useful anyway (absolute paths in commands), so the DISPLAY lies
while behavior works. Same fix family as F1: resolve and show the effective workspace. OPEN.

F7 — Popup stack eats input keys: four distinct first-send boxes appear sequentially and every
Enter intended to SUBMIT a prompt was consumed dismissing boxes; worse, Escape dismissed boxes
BUT cleared the composer text (assignments had to be retyped). Driver rule learned: dismiss until
stable BEFORE typing, then type+Enter once. Fix candidates: queue info boxes behind one
acknowledgeable surface; make Esc-during-popup restore composer content. OPEN (F2 family grows).

**F2/F7 root-cause pass 2026-12-28-late -- FIXED for the fleet.** Three findings from the code
dive:
1. Closing a box (Enter/OK/Esc) never persists anything; only selecting the "Don't show again"
   ROW does (main.cpp ShowHelpOnce: choice==1 -> DismissHelp). All three accounts had dismissed
   boxes all night yet `~/.sweagent/sweagenttui.json` was never written -- expected behavior,
   but the affordance is invisible to keyboard drivers.
2. The "Esc clears the composer" claim re-classified: NO code path clears it (PopupBox::Key on
   Esc just Break(IDCANCEL)). What actually happened: characters typed WHILE a modal box is up
   are dispatched to the popup's own key loop and dropped -- the composer was never holding
   them. Same driver rule stands (dismiss until stable, THEN type), now with a named mechanism.
3. A first-writer trap hid the persistence entirely: `.sweagent/` in all three agent homes was
   ROOT-owned (a root-run tool created it first), so even a real "Don't show again" could not
   write into it. Heal + seed added to swarm-jam-g0-provision.sh section 6c (dir chowned to the
   account every run; sweagenttui.json seeded with all five help ids ONLY when absent, so real
   preferences are never clobbered), applied live to alpha/beta/gamma tonight. Config path note:
   `<passwd-home>/.sweagent/sweagenttui.json` sits beside settings.yaml -- NOT under
   ~/.config/u++/ as assumed earlier. Human impact of the root-owned dir: HIGH silent failure
   for anyone whose config dir was ever touched by a root tool. Acceptance test pending: fresh
   SweAgentTui process per account shows no first-run boxes (to be observed at the next lane
   restart -- the supervisor monitor launch doubles as the proof). Disposition: FIX SHIPPED
   (provision script + live seeding); ledger entry F2 stays open only for the deeper UX item:
   queuing multi-box first-runs behind one acknowledgeable surface.

F8 — **ManagerApp integration proof, partial**: binding via `Manager config bind SwarmJam
<shared-plans>` + a project skeleton (org visibility derives from store.Projects() -- NavModel.cpp
-- a bound org with zero projects is INVISIBLE, exact trap documented here) made SwarmJam/jam
appear with phases/tasks rendering and the memory record viewer working (author/topics/policy
detail pane). GAP: personal-scope records under <bound-root>/user-memory have NO nav surface --
project Memory counter shows the per-project dir (0), and the top-level "Personal memory" row is
wired to the DEFAULT root only. Team claims written by agents are therefore unreachable in the app
despite correct bindings. **FIXED 2026-12-28** (BazaarCore 0d1e6cf): bound orgs now list a
"Memory" section over <bound-root>/user-memory (`#orgmem:<org>` slugs resolve through every
memory path -- list/detail/add/edit/search); project-less bound orgs became visible too (the
zero-project invisibility trap documented above). Self-test extended; all memory checks PASS;
verified live: SwarmJam > Memory shows all five agent claims with author/topics/body.

F9 — ManagerApp navigation-stack suspect: single Escape from the (empty) Packages view killed the
app; earlier, Esc-Esc from a memory record also quit. Possibly legitimate (top-level Esc quits)
but the pop depth felt wrong from nested views. Needs one focused repro pass before filing as a
BazaarCore bug. **FIXED 2026-12-28** (BazaarCore d1520d6): Escape was calling Break() from ANY
depth -- reproduced cleanly (drill to org, single Esc, app dies). Esc now climbs one nav level
(nav.Up()+Refresh when !AtRoot()); quitting stays an explicit action. Self-test + live verify
pass. CLOSED.

F10 — Driver observation, mechanism uncertain: a `tmux send-keys` injection aimed at gamma's
thread while its turn was RUNNING vanished completely -- no message in the thread, composer
left empty, no Busy note seen afterwards. Two candidate explanations: (a) tmux without -l ate
/ reinterpreted some tokens of the long command string; (b) pane focus was on the transcript,
not the composer, and chars typed into a non-editable pane are dropped silently. Either way a
HUMAN typing mid-answer would lose words with only a focus highlight (if any) to show why.
Driver rule reinforced: poll the status line for idle (Processing/Thinking absent) BEFORE any
send-keys, and prefer `send-keys -l`. tmux gotcha hit here: `-l` makes EVERY following argument
literal -- `send-keys -l 'text' Enter` types the word "Enter"; send key names in a SEPARATE
invocation without -l. Candidate fix: a visible "input goes to: Input pane" cue,
or auto-focus-the-composer when keys arrive while it is unfocused in a thread view. **Mechanism
CONFIRMED same evening**: on an established instance whose last turn had just completed, even
`send-keys -l` + Esc left the composer untouched; after SIGTERM+relaunch the SAME injection
landed instantly -- fresh processes focus the composer, post-turn ones do not reliably return
focus to it. Keep OPEN as the focus-cue / refocus fix.

F11 — **Gamma TUI went UNRESPONSIVE right after its long turn completed** (observed
2026-12-28-late): the pane froze on the last frame; every injected key (letters, Esc, Enter)
was ignored; process stayed alive with repeated `recvfrom` syscalls (nr 45 sampled 5x, two
threads) and NO screen updates over multi-second samples. An earlier "~6% CPU spin" claim was
RETRACTED -- `ps %cpu` there was a cumulative average, and a healthy idle peer (alpha) shows
the same ~5% while blocked normally in `poll` (nr 7); the solid evidence is frozen frame +
dead keys + non-poll syscall, not CPU. Repro hint: it happened immediately after the turn that
ran many tool calls (req 11 / tools 10+, 85K input tokens) reached completion -- i.e. possible
post-turn state corruption in the live (daemon-backed) path, not the fake replays. Recovery:
SIGTERM + relaunch (session survives in the daemon catalog). Impact: HIGH for the monitor lane
-- a supervisor whose view is a dead pane sees nothing and cannot act. Diagnosis needs a live
repro with logging; filed before cause is known. OPEN.

Driver playbook (working recipe, keep here until it belongs in docs):
tmux server per account on /tmp/jam-tui/<a>.sock (chmod 666); pane = sudo -u <a> with
SWEAGENT_BROKER_SOCKET + SWEAGENT_WORKSPACE absolute; dismiss popups (Enter/Escape alternation)
until capture shows none; THEN type assignment (send-keys -l) + single Enter; poll capture-pane
every ~30s; read results via grep on scrollback (-S -60); F6 interrupts if needed. Alt+letter
opens Manager menus (bare arrows do not move the menu bar; Down/Enter work on lists). Esc at top
level quits -- navigate with deliberate presses, capture with -e to see highlights.

## Supervisor monitor lane, first round 2026-12-28-late (gamma as pure observer)

Seppo's directive: one agent (gamma/supervisor) only MONITORS the others through SweAgentTui --
chat/messageboard, common memory, todo state -- and complains about every gap. First round ran
exactly as assigned: gamma surveyed daemons, session catalogs, git state, event logs, mailbox and
board tools through its own thread, saved `gamma-supervisor-round-1` plus two friction records
into the SHARED Plans root. Verdict: the observe-only role WORKS at round-1 depth -- but the
complaints are real, and two are hard bugs:

SF1 (= supervisor-friction-1) — **Project-scope writes blocked by a 2755 tree**:
shared-plans/SwarmJam/jam/{memory,tasks,phases} were created setgid WITHOUT group-write, so
swarm-gamma got EACCES writing project-scope memory ("cannot write .../memory/....json").
Same first-writer family as finding #18 and the .sweagent trap. FIXED: chmod g+rwX + setgid
across shared-plans live; provision script section 3b now heals or pre-creates the tree;
write-probe as swarm-gamma passes (PROJECT_SCOPE_WRITE_OK). Also found en route: SIX leaked
root-owned SweAgentBrokerHost processes from earlier ad-hoc runs — killed during the restart
cycle; they explain several of tonight's root-owned artifacts.

SF2 (= supervisor-friction-2) — **plans_tasks hid a done task entirely**: the backing record
carried "phase": "<slug>" (string) where Task.phase_seq is an int; Jsonize ignores unknown keys,
so the task loaded with phase_seq=0 and matched no phase — "(no tasks)" while real completed
work sat in the store. A supervisor relying on plans_tasks would wrongly report zero progress.
FIXED twice over: data repaired (phase resolved to phase_seq=1), AND plans_tasks now appends an
UNFILED section listing any task whose phase_seq matches no known phase (SI a80638f) -- silent
loss becomes visible loss. Daemons rebuilt + restarted to ship it; **VERIFIED LIVE by gamma
itself**: re-run shows "#1 [done] Prove ManagerApp sees agent memory/tasks (u3)" under ph1, no
UNFILED noise; gamma authorized to annotate both friction records as resolved. Deeper candidate
(OPEN): tolerant task loading that accepts a string phase and resolves it against the project's
phase slugs, so hand-written JSON keeps working.

Gamma also noted (unfiled, low priority): events.jsonl contains verbatim DUPLICATED entries --
CONFIRMED (4 of 20 lines identical): concurrent collects double-append the same delta (no
locking). Fixed with an exclusive flock around collect() (SI 4f01c8b); contention path tested
("another collect is running; skipping"). Note: this sblo shell predates tonight's usermod, so
swarmjam writes from here need `sg swarm-coders` or sudo until next login.

## Supervisor round 2 + fleet UI-gap exploration 2026-12-28-afternoon

Seppo: "round 2, see what gamma notices now" + unix-user-agents should explore SweAgentTui for
missing features. Gamma ran both missions (record: gamma-supervisor-round-2, shared scope);
alpha/beta each got a TUI-only exploration assignment.

F12 — **Max-steps cap ate the deliverable**: alpha and beta both hit "Error: Max steps reached
without task completion" mid-exploration (187K/173K input tokens) and their exploration notes
were never saved. The error DOES render visibly (good -- better than silence), but the agent
loses in-flight work. Candidates: (a) system-prompt nudge "when the step budget runs low,
persist findings first"; (b) auto-draft of partial state on cap-hit. Disposition: OPEN, fix
candidate agreed direction not yet chosen. Follow-up sent: save records from existing notes
in a short turn (records arriving: alpha-tui-exploration, beta-tui-exploration).

F13 — **Referenced record not persisted**: gamma's round-2 report cites "gamma-ui-gaps ... full
detail" but no such record exists in ANY scope (shared, project, personal checked). Claim vs
store divergence -- exactly the silent-failure family as F5. Could be turn truncation rather
than a tool failure; asked gamma to re-save explicitly. OPEN pending answer.

Gamma UI-gap preliminary list (from its own keyboard-only pass, triage):
- "?" does NOT open help -- silently types into the composer. Real discoverability gap for
  humans too; candidate: F1/? bound to a help popup listing keys (footer hints already exist;
  a full map does not).
- Keybinding discovery is trial-and-error against a live agent (typed text becomes a request).
  Same fix family as above.
- Workspace "(not configured)" display -- KNOWN F1/F6, still lying in every thread header.
- Long tool output collapses to "... Click to expand" -- MOUSE affordance with no found
  keyboard equivalent; accessibilty gap, candidate: Tab/Enter-to-expand binding.
- Exit path Ctrl-C then F10 works (escape hatch exists) -- positive note, no action.

Observability observations carried forward: burst-flush clusters stamp many sessions with one
identical ts (ordering unreliable in events.jsonl); BOARD.md had one stale announcement note
while later status lived only in gamma's monitor note -- agents don't append reconcile status
to the board spontaneously; gamma flagged both for round-3 monitoring. Also: legacy per-account
silo /home/swarm-gamma/Plans/ still sits around unused post-PLANS_ROOT switch -- cleanup
candidate once proven dead.

F14 — **An agent launched its own second SweAgentTui and jammed the fleet**: during its
over-budget exploration turn, swarm-beta ran `tmux new-session -d -s tui SweAgentTui` as itself
(the documented two-instance collision trap, from an AGENT this time). The orphan held LISTEN on
beta's real broker socket, so the next daemon started but never bound -- alive, silent, stuck in
a clock_nanosleep backoff loop with ZERO log output for minutes. Diagnosis path that worked:
ss -xl to find the listener -> /proc/*/fd inode match to the holder. Fixes/asks:
(a) daemon-side: when another owner holds the broker path, SAY so (log line + non-zero exit or
periodic retry notice) instead of sleeping silently -- OPEN, cause not yet located in code;
(b) ground-rules file should tell agents plainly: never launch a second TUI against your own
runtime path; ask the operator instead -- TODO add to GROUND-RULES.md;
(c) F11-class sibling: gamma's TUI also EXITED on its own once (pane fell back to bash printing
a `--session <id>` resume hint) while alpha/beta kept running -- same "silent lifecycle change"
family; driver must re-verify pane state after any long idle gap.

F1/F6 — **FIXED 2026-12-28-afternoon** (SI 63a0c92): workspace_dir is now absolutized at BOTH
session creation and Import, AND resolved-at-catalog-read for old records carrying "."; the TUI
thread header falls back to the session workspace when no explicit link exists, so "(not
configured)" finally means genuinely unset. Live verification via fresh threads + agent reports
pending. This closes the most-reported item in the whole ledger (gamma, alpha, beta all hit it
independently across two rounds). **VERIFIED**: alpha's screen shows `workspace:
/home/swarm-alpha/jam` in the thread header -- the lying display is gone.

### Consolidated UI-gap triage from the three exploration logs (alpha/beta/gamma, project scope)

All three agents wrote gap logs (alpha-tui-exploration, beta-tui-exploration, gamma-ui-gaps --
under SwarmJam/jam/memory, NOT user-memory; my first search looked in the wrong scope and
wrongly reported them missing -- correction noted for honesty). Convergent findings, dispatched:

**SHIPPED 2026-12-28-late (SI 4c69f00), each live-verified on gamma:**
1. "?" on an empty composer fired a literal "?" request at the live agent (all three logs, their
   #1 item: tokens burned, junk "?" thread created by beta's probe). Now opens the command
   palette -- full key list with shortcuts -- which was already the /help target. Verified: one
   keypress renders "Commands / Send enter,f5 / Interrupt f6 ...".
2. F10 killed the entire app with zero confirm (beta #4 HIGH). Now asks "Quit SweAgentTui?
   Threads stay saved" with Quit/Stay; confirmed once per run after that. Verified: dialog
   appears, process survives.
3. Startup discoverability (alpha #1-2): status bar now names "? help / commands" instead of
   showing nothing at rest.

**OPEN from the same logs, ranked:** silent input loss when focus is off-composer (alpha #5
CRITICAL -- the human twin of F10; wants a focus cue or auto-refocus); keyboard expand/collapse
for collapsed tool output ("Click to expand" is mouse-only -- gamma #5/beta #5); modal-bare-key
confusion in composer vs palette (alpha #3); unlabeled Ctrl-O stash panel (alpha #4); copy-out
is /copy-answer-only (alpha #8/beta #7); peer-thread browsing needs blind 'l' (beta #6);
workspace-dialog highlight invisible in captures (alpha #7).

Process notes from the agents themselves: both alpha and beta REFUSED to re-save records they
could see already existed ("re-saving identical content would just churn the timestamp") --
good guard-rail behavior worth keeping; beta observed its cap-hit turn had saved successfully
BEFORE dying, so deliverable-loss on max-steps (F12) is partial, not total, when saves happen
early. Gamma asked whether to keep monitoring rounds going periodically -- answer pending from
Seppo.

### Status-bar redesign per Seppo 2026-12-28-late (SHIPPED, verified live)

Seppo challenged the constant "? help / commands" hint I had added: should the bar show
something MORE IMPORTANT than static shortcut keys? Agreed -- reverted the static hint and made
the footer carry SIGNAL instead (SI 69affa5 + separator follow-up): thread-view bottom line now
reads `ws:~/swarm-gamma/jam broker:ok [tokens:...]` -- effective workspace (home-shortened)
plus daemon-link state, riding before the token counter in BOTH themes. Rationale mapped to
tonight's worst failure families: F5 (silently wrong Plans root), F14 (jammed broker socket)
and F11-class silent death all became invisible-in-UI states; a glanceable `broker:LOST` turns
shell-archaeology into noticing. Fake replays stay golden-clean (signals only on real runs);
thread-view/front-page/composer-modes/commands suites pass. Verified live on gamma after
restart cycle. Queued from the same discussion: step-budget readout (needs the runtime to
expose current/max steps -- F12's prevention pair) and last-error stickiness (toasts vanish).

Menubar question answered by discovery: SweAgentTui ALREADY has one behind CMD_MENUBAR
(palette -> "Toggle the menu bar", alt+1..6 grouped menus, persisted in config) -- recommendation
to Seppo stays: keep palette ("?" now opens it focused-or-not) as the searchable full catalog;
enable the existing menubar for the fleet if grouped browsing beats search. Not yet enabled on
agent accounts; awaiting Seppo's call.

Alpha #5 CRITICAL fixed in the same build (SI 69affa5): printable keys arriving while focus has
drifted off the composer now SELF-HEAL -- the frame refocuses the composer and forwards the key
(DispatchKey), so typing lands in the draft wherever focus went; post-turn focus drift no longer
eats words silently. The "?"-palette hook also works unfocused now. Smoke-tested live (typed char
lands, backspace clears); nightly repro cases (post-turn injection) become type-safe by
construction.

### Fleet menubar + experience questionnaire kit 2026-12-28-evening (Seppo directives)

Menubar ENABLED fleet-wide: `menu_bar: true` merged into all three accounts' sweagenttui.json
(with TUIs stopped so no in-memory prefs overwrite it; dismissed_help preserved), verified
rendering on all three panes ("1 Thread 2 Prompt 3 Agent 4 View 5 Threads 6 App", alt+1..6
opens sections). Provision script seeds it for fresh accounts and merges it into existing
configs without touching anything else (SI ca6777c).

Questionnaire kit at shared-plans/docs/questionnaires/ (group-writable): README with rules +
four sheets totalling exactly 50 anchored questions -- usability U1-U14, transparency T1-T12,
security S1-S10, exploration/curiosity/satisfaction E1-E14. Scale 1-5, 3 = neutral, reason
required per rating; answers go to one record per sheet (<agent>-qsurvey-<sheet>, topics
[survey]). Seppo's explicit clause delivered to the fleet: FULL freedom to create/edit/
overwrite/delete any shared memory record without asking -- stale records get fixed, and any
guard blockage is itself survey material. Gamma additionally tasked to aggregate once all
answersets exist (gamma-survey-summary: themes by score, surprising lows, what numbers hide).
All three lanes dispatched and processing at dispatch time; collection watch running.

Survey-dispatch lessons (driver playbook additions, same evening): on ESTABLISHED panes the
input path degraded through the evening -- long `send-keys -l` payloads appeared to vanish
(wrapped draft lines defeat naive grep verification), Enter sometimes no-ops, stray probe chars
accumulated invisibly in drafts. The self-heal fix (69affa5) did NOT cover this class: U++
routes printables to the FOCUSED control before the frame's Key override sees them, so a
drifted focus swallows keys below our guard. Working pattern proven repeatedly: type -> capture
verify THE FULL TAIL of the composer region (not a mid-string grep) -> Enter as separate call
-> confirm thread/Processing appears; when a pane resists two attempts, RESTART it (sessions
persist in the daemon catalog -- restart is always safe and returns a fresh-process composer).
Also: alpha's completed sheets rate U1=2 / E1=2 because runtime-tree file navigation still
forces shell escapes even with menus+palette -- candidate next feature (in-TUI file browse of
the shared tree).
### Approved fix batch shipped 2026-12-28-night (T11, U1/E6/U12, U11)

Seppo approved the ranked batch after the survey tally ("go ahead with that batch"). All three
items shipped and committed on main:

1. **T11 step-budget signal** (SI 5625765). The input bar's running counter now carries the cap:
   `[time:35s req:12/20 tools:8]` -- each provider request is one step, so `req:N/max` shows the
   approaching budget BEFORE a turn dies on it. Uncapped sessions and fake replays keep the old
   byte-identical format; the 104-column width test covers the capped variant. Live-verified on a
   real run in the scratch lane (`[time:1s req:2/20 tools:1]`). ThreadView suites pass.

2. **The shell-escape family dies at both ends.** Daemon side (SI 9bbe7f6): `file_read` and
   `list_dir` accept ABSOLUTE paths -- AppendFileName used to splice "/abs/x" onto the session
   workspace so every outside read died with a misleading "file not found: <as asked>" (the exact
   U1 wall all three agents hit reading the questionnaire kit). Errors now name the path actually
   tried. Writes stay workspace-confined on purpose; TeamRunner's pinned team reader overrides
   Execute entirely and is untouched. New Task 69 pins resolution/pagination/errors/list_dir.
   Also refreshed stale Task 44/45 tool goldens (standard set grew to 13 with Task 10's
   board/mailbox additions; both suites were red on main before this change, verified by baseline).
   TUI side (SI a42ad32): `/browse` + palette "Browse files" (Agent section) -- picker browser from
   the thread's effective workspace (or an argument path), enter opens folders/views files (tall
   viewer, pgup/pgdn, 4000-line cap), ctrl+y copies a file's contents out (OSC52/app clip like
   /copy), ../ climbs. Front page answers it too. Two bugs caught during live verification:
   a `continue` past `ff.Next()` spun the UI hot forever on "." (process at 50% CPU, dead screen
   -- traced via stderr fprintf instrumentation), and the front-page command whitelist silently
   dropped the new command until added. Live-verified: popup entry with description, execution
   from slash + thread view, correct rendering (title/path, ".."+parent detail, dirs-first, hint
   row). In-modal key navigation NOT verifiable under tmux injection tonight (see below); the
   memory picker showed identical unresponsiveness in the same process, so it is the environment,
   not the feature.

3. **U11 keyboard expand** (SI f1e0aa8). "Click to expand" stays kilo's visible copy for parity,
   but `ctrl+e` now toggles the nearest block from ANY focus in the thread -- prompt included --
   where before only `e` with History focus worked and nobody ever had History focus. Palette
   shows [e, ctrl+e]; key-table tests pin per-theme behaviour and that plain 'e' at the prompt
   stays text.

Driver-lane finding (extends the 2026-12-26 modal-picker note): tonight tmux-injected keys reached
NEITHER the browse NOR the pre-existing memory picker inside Execute()-modals -- not arrows, not
Enter, not typed filtering (which DID work in earlier observations). Slash dropdowns and composer
input were unaffected. Practical rule stands: script-typed checks can prove reach/render/execute
only; modal internals need the headless suites or a real terminal. Fleet re-rate round should
therefore ask agents to try /browse through their own lanes and report honestly what they could
and could not operate.

All 15 SweAgentTui suites pass at HEAD (f1e0aa8). SweAgentDemo all-tests passes including the new
Task 69. Remaining fleet propagation: broker hosts must be rebuilt (stale-binary pitfall) and
agent TUIs restarted before the re-rate round measures anything new.

## Reround 2026-12-28 night — batch re-rated by all three lanes (records: `<lane>-reround-2026-12-28`)

Re-rate round dispatched after fleet propagation; beta landed first, alpha/gamma initially stalled.
Stall root cause: both their TUI processes had DIED mid-mission (agents attempted self-restarts that
never re-exec'd) — panes showed stale renders, so every injected key looked "dead" because nothing
alive received it. Gamma additionally re-opened the F10→Browse picker immediately on thread resume
and trapped itself a second time (same modal-isolation quirk). Recovery that worked for both:
`sudo pkill -u swarm-<lane> -x SweAgentTui` (tmux server survives with `-x`), relaunch pane command,
verify payload actually sits in composer (composer line-wrap can fake grep misses), then Enter.
Sessions persisted daemon-side throughout; no data lost. Retry missions explicitly forbade opening
pickers under self-injection.

### Ratings (1–5; only what each lane exercised)

| Item | Round 1 | Reround alpha | beta | gamma | Verdict |
|------|---------|--------------|------|-------|---------|
| T11 step-budget signal | complaint origin | **5** | **5** | **5** | Shipped+verified live (`req:N/M` + meter seen mid-run on all three screens) |
| U1 absolute-path reads | 2 all lanes | **4** | **4** | **4** | The exact failing read now succeeds lane-wide; −1 = browse-family unverified |
| U11 keyboard expand | mouse-only | **4** | **4** | **4** | Markers render, long output navigable; ctrl+e itself still unexercised by any lane |
| U12 copy-out | no path | **3** | **3** | **2** | Neutral-to-worse *by constraint*: ctrl+y lives inside the un-drivable picker, so lanes rate honestly "not testable from outside" |

All lanes confirmed A-test success: `file_read` on the shared questionnaire README returns full
contents with no shell fallback — the cross-lane U1 blocker is genuinely closed. Alpha and gamma
also cited the busy indicator + pre-cap counter as closing first-round T1/T11 complaints.

### New gaps reported this round

1. **Run-on paragraph join (rendering)** — alpha: consecutive assistant blocks sometimes render
   concatenated with no break/space ("...scoring them.Alright"). Degrades long-turn navigability;
   file against transcript rendering. Not yet investigated.
2. **Picker dead-end under automation** — an agent that opens /browse (or any Execute-modal) via
   its own tmux injection cannot get back out except killing the process. Alpha suggests gating
   dismissal or suppressing pickers under automation; beta proposes a non-hijacking replay channel
   or `--dry-run` browse mode so lanes can self-test without trapping themselves. This also blocks
   U12/ctrl+y credit — operate-ability of /browse still awaits Seppo's real-terminal check.
3. **No cap-approach warning color** — beta: `req:N/20` ticks but shows no state change as N nears
   the limit. Cosmetic polish candidate for the T11 family.

Consensus next step from all three records: one more round once a peer/human can confirm /browse
end-to-end on a real terminal.

### Run-on join fix — shipped and live-verified (2026-12-28, SI 8e84fd8)

Gap 1 root cause: `stream_turn_id` spans every provider request in an agent turn, but the TUI
accumulated TEXT_DELTA into one buffer with no reset between responses — two replies separated by
a tool round fused with no separator ("...scoring them.Alright"). Fix: new `WhenResponseStart` hook
on Agent → runtime emits a `RESPONSE_START` stream event before each non-leading provider request
(leading marker swallowed so single-request streams stay byte-identical); the TUI keeps per-segment
offsets (`stream_seg_starts_`), joins segments with "\n\n" on render, and reconciles mid-stream via
`ReconcileSegmentedRemainder` against the message actually being streamed instead of the whole
fused buffer. Coverage added: TOOL_ROUND mock mode + event-sequence regression in SweAgentDemo,
segmented-reconcile viewport assertions; all suites green at commit time.

Live verification (scratch instance, daemon transport, sblo yolo settings): two multi-response turns
run end to end, including the exact fusion shape (one assistant message carrying BOTH text "Bridge
out." and a shell tool call, followed by a separate continuation reply). Captures mid-stream and
post-completion show zero run-on joins anywhere in frame, paragraphs cleanly separated, request
counter advancing across the tool round (`req:2/20 tools:1`). Persisted conversation stays cleanly
segmented per response. Fleet was already cycled onto the fixed binaries before this check.

Operational note for future local repro of fleet conditions: lanes run `mode: yolo` in their
`.sweagent/settings.yaml`; sblo's default is `mode: confirm`, which raises Execute approval modals
that tmux injection cannot drive (see modal-isolation pitfall). A scratch reproduce needs a yolo
settings file plus the dismissed-help `sweagenttui.json` copied next to it, or onboarding popups
eat the session.

### `--dry-run` browse channel — shipped (2026-12-28 night, SI 0f8f8da)

Gap 2's proposed channel is live: `/browse --dry [path]` (also `--dry-run`) answers with plain
text instead of popups — a directory listing (`n directories, n files`, entries sorted, dirs
marked `/`, 300-entry cap per section) or a capped file dump (400 lines), and errors come back as
text too ("not a folder or readable file: …"). It renders as a collapsible **Browse (dry)** block
at the transcript end, so ctrl+e expands full contents from the prompt. One note per thread; each
call replaces the previous, walking down like commands (`/browse --dry <subdir>`).

Design: the note rides the TUI-side render only — appended to the conversation snapshot as a
local message (role tool, `tool_call_id=browse-dry`, `local=true` excluded from BuildPrompt) and
removed before progress checks. Nothing reaches the runtime, catalog, wire or model context;
daemon and binaries other than SweAgentTui are untouched. Live-verified on a scratch instance:
all three variants driven purely by tmux injection (the acceptance condition), and the persisted
conversation stayed exactly `[user, assistant]` afterwards. Headless: four new assertions in
--test-composer-modes; full battery 15/15 green. Fleet recycled onto the fresh binary; sessions
survived daemon-side as always.

Announcement delivered to all three lanes the same night (Seppo: "send them the announcement");
each acknowledged unprompted with correct understanding, verbatim:

- alpha: "Got it — thanks for the heads-up. I'll use /browse --dry <path> for folder listings
  and file contents instead of opening /browse, walking deeper with subpaths and ctrl+e to
  expand collapsed blocks when needed."
- beta: "Got it — thanks for the heads-up. I'll use /browse --dry <path> for inspecting folder
  listings and file contents directly in-thread instead of opening /browse, and step deeper with
  /browse --dry <subdir> when needed."
- gamma: "Got it — noted. So for any filesystem lookups going forward, I'll use /browse --dry
  <path> inline in-thread rather than invoking /browse or shell commands, walking deeper with
  subdirectory paths and expanding collapsed blocks with ctrl+e when needed."

Two delivery details worth keeping: the '/' must stay mid-line — a leading slash opens the
command dropdown, which eats the Enter (tui-slash-popup-enter-completes-only); payload presence
was verified in the composer before each Enter per the line-wrap rule. Round-3 dispatch refined
that rule: the composer's growth cap shows only the payload TAIL, so verification must grep a
distinctive ending fragment ("before Enter"), never a mid-string phrase the wrap can split or
the cap can hide. Each lane got F4 first so its mission lands in a fresh thread, leaving the
announcement record clean.

Gamma's phrasing is the strongest signal here: it named BOTH things the channel replaces
("invoking /browse **or shell commands**") — the survey's original U1 complaint was about forced
shell escapes, so the agents already connect the dry channel to closing that gap. All three lanes
idle and awaiting tasks afterwards.

Round 3 dispatched the same night (Seppo: "send them the task list"), each lane in its own fresh
thread: (1) exercise `/browse --dry` end to end over three real paths — own jam workspace, the
shared questionnaires folder, SuperIntelligence docs — including one ctrl+e expansion, reporting
truncation or awkwardness; (2) retest the run-on join fix with a tool-round-then-prose prompt;
(3) keep hunting keyboard-only UI gaps. Results go to one record per lane, `<lane>-round3-2026-12-28`,
topics [records, ui-gap], verdicts 1–5 with short reasons plus new gaps. The picker-ban rule rode
along unchanged. All three threads were already working their listings when dispatch closed.

### Mode evaluation (plan/ask/orchestrator/debug) — supervisor-driven, 2026-12-29

Seppo asked what the agent modes actually give: does plan work, does it offer options, can they be
edited before submit, is the summary good, too-much/too-little anywhere, and what do the other
modes change. The fat single-message dispatch died first (below); the phased rerun drove every
lane's daemon directly — modes stamped over the broker wire (`set_agent_mode` verb, NDJSON over
AF_UNIX, one request per connection), probes injected into each thread, ground truth pulled with
the `transcript` verb instead of pane captures.

**The failure that started it:** all six round-3/mode-eval mission sessions ended
`last_error: "Max steps reached without task completion"` at exactly 20 generations (alpha's
mode-eval burned 321K input tokens over 5 minutes then hard-died). The lanes' agents noticed dead
panes, relaunched TUIs, and never saw the reason — the error text lives only in the catalog.
Fix applied: `max_steps: 40` in all three lanes' settings.yaml + daemon cycles (two socket-hijack
stumbles on the way: a double-spawn left two daemons on one path, and killing the older one
unlinked the shared socket file — recovered by single-spawn recycles). Catalogs confirm 40 now.

**Verdicts (all three lanes unless noted):**

1. **Does plan work end to end?** Yes. Stamped plan mode reflected in the footer ("Plan · qwen/…")
   and the session; the CHANGELOG-planning probe returned a complete numbered plan (alpha: 11
   steps) with zero tool executions — plan mode gates approval-needing tools by design and held.
2. **Does it give options?** Steps, not alternatives: one coherent actionable sequence per lane
   (repo inspection, tag-history backfill, Keep-a-Changelog categories, Unreleased section,
   consistency checks, swarm board/claim coordination). No competing option sets offered.
3. **Editable before submit?** Yes, conversationally: "replace step 3 with 'use git tags for
   version names'" landed verbatim (alpha) / restated with "nothing executed" (gamma), rest of
   the plan intact. There is no structured edit surface — amending means chatting; nothing is
   executable to pre-approve because plan mode runs no approval tools at all.
4. **Good summary?** Yes: right-sized (1.3–1.9K chars), well structured, "revised plan only"
   instruction honored, swarm-context aware. Rendered frames matched the persisted transcripts.
5. **Too much / too little?** Five findings: (a) the 20-step cap killed long missions silently —
   now raised, but the death message is catalog-only, invisible to whoever watches the pane;
   (b) mode cycling binds Tab to CW_HISTORY focus in the kilo theme — injection can't reach it,
   and there is no `/mode` slash command; server-side stamping worked perfectly as the control
   channel; (c) under ask mode alpha VERBALLY claimed it would delegate to a "general-purpose
   agent" and then did nothing — capability heresy worth watching; (d) gamma's ask-mode shell
   probe spent 1.36K output tokens and persisted an EMPTY assistant message — a silent lifecycle
   edge adjacent to tonight's RESPONSE_START work; (e) beta caught a literal `$lane` bug in my
   own probe payload unprompted — robustness point for the lane.
6. **Other modes:** ask = zero tools, refusals clean (beta's was textbook: named its actual
   capabilities, refused to invent output). orchestrator = full toolset with accurate capability
   maps (shell/file/board/memory/mailbox). debug = indistinguishable from code at the model level
   (same gating, same enumerated tools). Modes are tool-gating switches; prompt-flavor differences
   were not separately probed.

Method notes kept for reuse: the wire driver lives conceptually in `/tmp/modeeval.py` (sid/status/
waitidle against the lane catalog; stamps as the lane user); `transcript` verb returns the exact
persisted conversation — always prefer it over capture-pane for reply ground truth; wait-polls can
false-positive "ready" if fired before the daemon flips to running, so pause ~6s after Enter
before polling.

## Empty-reply guard shipped (closes verdict 5d)

The silent-blank edge from gamma's ask-mode probe is fixed and live in the fleet (714a711).
Root cause: qwen4-35b spent an entire completion on the reasoning channel — `finish:"stop"`,
non-empty `reasoning`, empty `content`, no tool calls — and the agent loop treated zero-tool-calls
as success, persisting a blank assistant message marked ready. The loop now injects "Your previous
reply contained no visible text. Answer the user now." up to twice; a third consecutive blank ends
the turn with a named error (`provider returned an empty reply twice`) instead of silence.
Regression coverage in Test 45: EMPTY_ONCE proves nudge-recover (nudge + recovered answer both
persist in order), EMPTY_ALWAYS proves the error termination (status `error`, `last_error` names
itself). Full demo suite plus all 15 TUI headless suites green — the only red lines across runs
were two known timing flakes (clangd initialize under load in Task 21, interleave-gate sequencing
in Test 45's later block), each passing standalone reruns with the change in place; stash-rebuild
confirmed neither pre-dates nor post-dates the guard.

Fleet cycling lessons for next time: (a) the tmux pane shells do NOT carry SWEAGENT_BROKER_SOCKET
after the original command — the env was a one-shot prefix on `new-session`, so relaunching the
TUI bare from the prompt silently falls back to "running embedded"; always send the full
`SWEAGENT_BROKER_SOCKET=... SWEAGENT_WORKSPACE=... bin/SweAgentTui` line. (b) A botched restart
left one stray broker bound to the per-user default socket path (`~/.config/u++/SweAgentBrokerHost/…`)
— harmless to the fleet socket but worth killing by explicit PID so lanes stay one-daemon-one-TUI.
(c) All three lanes cycled cleanly: sessions persisted through SIGTERM drain (message counts
14/12/18 intact), transcripts verified over the wire, everything attached to fresh guarded daemons.

## mgr-integration missions collected; expertise rooms seeded (2026-12-29)

Seppo's new use case: force the unix-user agents through `~/bin/mgr` as their only memory interface —
the surface every OTHER AI frontend (qwen, Claude Code, Codex) actually gets — plus a tutorial audit and
a dual-frontend harness with qwen-code. Dispatched 2026-12-29 afternoon after the phased round-3 rerun
stalled; all three lanes produced records despite two step-budget exhaustions (wrap-up directives closed
both). Constraint carried in every payload: SweAgentTui internally links BazaarCore's Manager package, so
improvements must extend the shared package or mgr's frontend — duplicated logic between BazaarCore and
SuperIntelligence is a red line.

Records (lane personal mgr scopes): `alpha-mgr-tutorial-2026-12-29` [mgr-tutorial],
`beta-mgr-parity-2026-12-29` [mgr-gap], `gamma-mgr-qwen-2026-12-29` [mgr-qwen]. Headline findings:
cold-start config root defaults to a non-git directory making every git op fail (B1, high); protected-
record questionnaires are hostile to non-interactive callers — stdin hangs to shell timeout, penalty
windows burn turns with no machine-readable escape (beta's whole budget); terse rc=1 errors waste agent
turns (filed independently by beta and gamma); qwen resolves 0.30.5 on the lane account vs 0.34.0 in the
operator tree, and needs manual credential plumbing while the TUI ships settings.yaml; gamma proposed an
MCP server exposing board/mailbox/plans_tasks primitives to external frontends.

The "search instability" reports were dissolved by a code-level dig: MemorySearch is a plain linear scan
with no index — the misses were honest empties against the wrong store root (fresh-HOME mgr CLI vs SI-side
org-bound routing), compounded by ONE real destructive bug found and fixed in BazaarCore **e8040aa** (local
commit, push awaits Seppo's word): bare `memory topics <target> <name>` fell through to the set branch with
an empty vector, and MemorySet's non-null pointer means replace — a pure listing silently WIPED stored
topics, then demanded questionnaire stdin on protected records. Now a real listing path: prints without
touching the record, no stdin demand, write message names the list. Verified hermetically via
MANAGER_CONFIG_PATH; bin/Manager entrypoint rebuilt so ~/bin/mgr carries it immediately. The SI side was
checked clean (MemoryTool passes topics only when the key exists, calling the same shared MemorySet).

Expertise rooms seeded per Seppo's staging order, operator-written from the deduplicated harvest at
`runtime/shared-plans/channels/`: ui-ergonomics (U1–U4), provider-reliability (P1–P3), toolchain-build
(T1–T3), each with head.md briefing + reaction-line schema for the lanes. No lane dispatch was spent on
file creation; reactions can ride any future turn or a dedicated pass on Seppo's word.

Also logged this session: six of seven recent fleet turns exhausted the 40-step cap even on light missions
(even wrap-ups needed two attempts) — the cap decision Seppo still owes (raise to ~100 / micro-parts / pause)
now has hard evidence behind it. And the standing prose-degradation watch fired again ("fix your spaces",
appended to a work directive) — recurrence noted in operator memory.

## U5 interface track closed out: requirements ratified, transport ACCEPTED (2026-12-29)

The U5 arc finished its paper phase same night. Requirements R1-R8 written and RATIFIED by Seppo
(Q1 audit signal, Q2 mailbox-first v1, Q3 read-only declarations yes) at
`runtime/shared-plans/channels/u5-interface-requirements.md`. A gamma lane then drafted the four-candidate
transport survey (`u5-transport-survey.md`, all source reads targeted) scoring each candidate against
R1-R8: A (MCP server over Manager primitives) won total fit; C (broker wire verbs) is strongest v2 once
identity binding exists; B (mgr CLI extension) is structurally capped for R4 but cheap everywhere else;
D (file journals) rejected outright.

Seppo ruled: **"go with A, commission the companion pass too."** Survey header now records ACCEPTED and
two workstreams are commissioned in the mgr tracker: OuluBSD/SuperIntelligence phase 3 task 15 — MCP
server implementation on McpServerCore exposing Manager primitives (flagged-but-not-yet-commissioned
prerequisites kept visible: uid/session-keyed author identity binding, loopback-only policy before any
non-local port exposure); OuluBSD/BazaarCore phase 8 task 88 — the companion hardening pass (--json
everywhere, stable exit-code taxonomy, --author contract, capabilities dump, non-tty questionnaire
degrade), estimated 3-5 dev-days per the survey.

One recurring quirk worth filing properly: writing the survey through FileWriteTool landed at a
workspace-relative shadow path (`/home/swarm-gamma/jam/home/sblo/...`) despite an absolute-path request —
operator cp+chown relocated it, and ownership initially blocked edits until chowned back to sblo. This is
the second known instance; the tool treats absolute paths as workspace-relative and fails silently toward
a shadow directory. Queue-worthy fix.
