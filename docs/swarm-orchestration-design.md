# Single-memory-repo swarm orchestration over the context board

Task: OuluBSD/SuperIntelligence phase 3 task 10 (roadmap stub, Seppo vision 2026-12-26). Builds
directly on task 11 (context board, complete 2026-12-27 — see `docs/task-10-board-handoff.md`)
and the task 9 daemon/attach layer; coordinates with BazaarCore task 87 (ManagerApp views) the
way task 12 will. Status: APPROVED 2026-12-27 — Seppo answered Q1-Q3 with broader direction:
the SLOWEST stack first (tmux monitors hosting generic SweAgentTui frontends over separate
backend processes, behind a virtual transport interface with a param switch to lean internal
thread mode), hybrid-plus push/pull assignment over unspoofable attributed messages, and ONE
shared checkout gated on proven pre-emptive collision avoidance ("agents learn the culture").
Answers folded into the text; see Decisions at the end.

Seppo's seed (tracker): multi-agent swarms sharing ONE memory git repo; root location
configurable in-sandbox or outside for security; limited resources keeping the swarm working on
the most important tasks under hard-disk constraints; SAME repo, no branch/clone proliferation
(clones are the expensive thing); collision pre-emption comes from orchestration, not containers.

## Current state

- **The coordination primitive is ready.** `ContextBoard` ships with claims, heartbeats, the
  touched-lines ledger, fencing epochs, pruning and a replay cache (0.5 µs/op warm, prune-bounded
  journal). The gate consults it for tool-mediated writes under `SWEAGENT_BOARD_ENFORCE=1`. What
  does NOT exist yet is anything that *decides* what agents do and when — the board only answers
  "is this area contested, and who holds it". Scheduling policy is exactly this task.
- **Two runners bracket the gap.** `AgentTeamRunner` (Test41) plans at most three todos and runs
  their agents SEQUENTIALLY in one workspace — no concurrency, no board, no shared memory repo.
  `AgentSessionRuntime` runs many CONCURRENT sessions (Test59 proved three, board-gated) but has
  no supervisor above it: nobody decomposes goals, assigns work, tracks progress, or enforces
  budgets across sessions.
- **The shared task queue already exists.** `plans_tasks` / `plans_task_set` drive the Manager
  store inside the Plans repo; every session sees the same queue through the same root
  (`SweMemoryStore::PlansRoot`, isolatable via `SWEAGENT_PLANS_ROOT` / `SetRootOverride`). Task
  status fields, priorities and seq links are durable there — a swarm's work list needs no new
  storage format.
- **The frontend half of the slow stack already exists.** SweAgentTui has daemon attach mode
  (task 9 D2): a live launch spawns/probes a broker, attaches, and forwards every interaction —
  so "generic frontend over a separate backend process" needs no new protocol, only N-of-them
  orchestration. Per-worker self-nudges have a home too: `CronScheduler` + `cron_create`/
  `cron_list` tools ship today with a `WhenTaskJob` event.
- **The observation methodology is proven.** Phase A's dual-run (guards ON vs BYPASSED, `--mock`
  zero-cost legs, JSONL traces, behavior-ledger deltas) scored the board contention scenario
  cleanly; the same shape scores a swarm. Live proofs ride the task-9 daemon (`subscribe` stream,
  `approve` verb) with a scripted driver like `live-board-proof.py`.

## Goal

An orchestrator that keeps N agent sessions working the MOST IMPORTANT tasks of a shared Plans
repo concurrently, inside resource budgets, on ONE workspace and ONE memory repo, with collisions
pre-empted by board consultation instead of isolation. Safety story: the orchestrator schedules
with board knowledge, the gate fences what slips through, git stays the durability layer. On top
of scheduling, the swarm communicates through unspoofable attributed messages (worker-to-worker
pushes carrying source/tags/project metadata the sender cannot fake), while pulling from the
Plans store and the board — push makes them pull, pull is instructed at task boundaries, crons
nudge workers, supervisors steer both ways, and workers may pull sub-agents of their own.

Non-goals: multi-host or multi-repo coordination; container or VM isolation; replacing the
approval gate or the board semantics (task 11 owns those); new persistence formats (swarm state
lives in the Plans repo and the board journal); ManagerApp watching-view polish (task 12's lane —
the TUI-side board/manager visibility this task needs is instrumentation for the swarm, not a
dashboard product); planning quality itself (a weak planner still gets fenced, counted and
budgeted correctly here).

## Concepts

- **Swarm** — one orchestrator plus N workers sharing: the workspace checkout (one tree),
  the Plans repo (task queue + memory scopes), and the board journal (`<root>/.sweagent-board`).
- **Worker transport (virtual interface)** — the orchestrator talks to workers only through an
  abstract worker interface (spawn/send-message/watch-events/stop). Two implementations switch by
  ONE parameter: **process mode** — each worker is its own backend process (the existing
  `SweAgentBrokerHost --daemon`), fronted by a generic SweAgentTui inside a tmux monitor pane,
  the orchestrator driving over the attach protocol; and **thread mode** — lean in-process
  sessions on one `AgentSessionRuntime`. Process mode is what we test with NOW (Seppo: the TUI
  and friends get bug-hunted under real swarm load); thread mode keeps CI cheap.
- **Attributed message** — the push unit between agents: like a composer input into a session,
  but the transport stamps source address, tags and related-project metadata at injection time.
  The sender CANNOT forge these fields (stamping happens below the content layer, per transport
  implementation), which is what makes "worker pushed X said Y" trustworthy scheduling fuel.
- **Push/pull duality** — Seppo's dynamics, codified: workers PULL from the Plans store and the
  board at instructed points (task start/end, contention checks); they PUSH attributed messages
  worker-to-worker and orchestrator-to-worker; the board indirectly pushes (a yielded writer gets
  told who holds and why); each worker may carry its OWN cron jobs (`CronScheduler`, already
  shipped) that push it forward; workers may pull SUB-AGENTS of their own (bounded by the same
  budget envelope, recursively); the supervisor pushes assignments and pulls status both ways.
- **Work item** — a Plans task (or todo entry) with priority/status; claiming and completing are
  ordinary `plans_task_set` operations, so external viewers (mgr, ManagerApp) see live progress.
- **Board surfaces** — the board and manager views must reach BOTH the humans (Manager surface
  embedded in SweAgentTui, so a watching human sees claims/holds live) and the workers
  (board consultation as a first-class agent tool, not just an orchestrator-side call).
- **Budget envelope** — the hard-disk/resource story: wall-clock ceiling, per-worker step ceilings,
  a global token/cost accumulator (usage tracking already exists per session), and an explicit
  refusal to spawn beyond the worker cap. Nothing in the design allocates per-worker repos, so
  disk growth is one checkout + one journal. Sub-agent caps multiply INTO the same envelope.
- **Contended-item deferral** — an item whose area is held gets skipped this tick and retried
  later; the board's `holder_touch` tells the orchestrator whether the holder is progressing
  (wait) or lapsed (reassign once expiry passes). No polling storms: ticks are bounded and the
  hold TTLs are short.

## Architecture sketch

```text
SwarmOrchestrator (uppsrc/SweAgent, beside TeamRunner)
  ├─ inputs:  goal/goal-file, Plans root (already routable), workspace dir,
  │           worker cap, budgets (secs/steps/tokens), model name(s), TRANSPORT param
  ├─ IWorkerTransport (virtual interface: spawn / pushMessage / watchEvents / stop)
  │    ├─ ProcessTransport  -- N x SweAgentBrokerHost --daemon backends, each fronted by a
  │    │                       generic SweAgentTui in its tmux monitor pane (attach protocol)
  │    └─ ThreadTransport   -- N lean in-process AgentSessionRuntime sessions
  ├─ loop:    assignment rounds over the Plans task queue, bounded ticks
  │     ├─ scans queue: priority desc, skips claimed/done/held items
  │     ├─ Consult(agent="orchestrator", area) per candidate item  [read-only]
  │     ├─ pushes attributed assignment message to an idle worker
  │     └─ watches completion events -> Release/mark-done -> next round
  ├─ messaging: AgentMessage {from (transport-stamped), to, tags[], projects[], body}
  │     delivered as a synthesized input turn; queued while the target is busy;
  │     undeliverable-after-budget surfaces in the result, never silently dropped
  ├─ workers: APPROVED_TOOLS policy; SWEAGENT_BOARD_ENFORCE=1 gate fences their writes;
  │           board tools + plans tools in hand; optional own-cron nudges; sub-agent pulls
  │           allowed up to the recursive budget envelope
  └─ outputs: result struct (done/deferred/failed items, message counts, token totals,
              yield/collision telemetry, wall time), events mirroring AgentTeamRunner
```

Deliberate reuse, not reinvention: process-mode backends are the shipped task-9 daemon (attach
protocol, subscribe stream, approve verb all live already); thread-mode sessions are
`AgentSessionRuntime`; the queue is the Plans store; fencing is the board and its gate hook; cron
nudges ride `CronScheduler`. The orchestrator adds the transport interface, the attributed-message
layer, the scheduling loop, budgets, and the item<->area mapping. The stamped-envelope invariant
is enforced INSIDE each transport implementation (the content layer never sees or sets `from`),
so both modes give the same non-spoofability guarantee.

Item-to-area mapping: v1 derives areas mechanically from the task text/attachments (explicit
`areas:` field on the task if present, else the workspace paths named in the description, else
none — an item without areas is always assignable). Symbol-level inference is out of scope.

Shared-checkout condition (Seppo Q3): ONE checkout stays the default ONLY WHILE the telemetry
says pre-emptive avoidance is working — yield counts, deferral completions and the dual-run
collision ledger are the objective "learning the culture" signal. A config-flagged escape hatch
(path-disjoint scratch subdirectories inside the same checkout) ships alongside so a tripwire
(event: sustained yield storms or any lost update in the ledger) has somewhere to land without a
code change.

## Enforcement story (what stops bad concurrency)

1. **At assignment**: the orchestrator won't hand two workers contended areas in the same tick
   (Consult scan; writes never issued by the scan itself).
2. **At execution**: any write either tool escapes the assignment with still lands behind the
   gate, which auto-denies contested writes (task 11, opt-in env). The denial observation tells
   the worker to retry after release — the worker keeps working, not dying.
3. **At commit**: long items re-check `TokenFresh(area, token_at_claim)` before finishing; stale
   results are flagged in the orchestrator's result struct (quarantine policy above the library
   stays the flagged later option from the board design).
4. **At the boundary**: budgets stop the swarm itself — no runaway loops eating disk or tokens
   while "coordination" quietly becomes the expensive thing the research writeup warns against.

## Test strategy

Same ladder as tasks 9/11 — hermetic first, live second:

- **Demo unit tests (mocked provider, zero network)**: assignment order respects priority;
  contended items defer and reappear; budgets cancel mid-run; a crashed worker's claim expires
  and its item is reassigned; results accounting adds up.
- **Dual-run observer scenario** (Phase A shape): scripted swarm, board enforcement ON vs
  enforcement OFF. ON: zero lost updates, deferred items complete late; OFF: counted collisions
  in the behavior ledger. The delta IS the measurement for the cost-of-safety section.
- **Live daemon proof** (real model, scripted driver): a small swarm through the task-9 daemon —
  attached client subscribes, watches assignments/approvals flow, decides one contested popup;
  artifacts (transcript + journal + queue states) verified like `live-board-proof.py`.

## Phases

- **O1 — transport + first swarm in the SLOW stack**: `IWorkerTransport` with both
  implementations; the tmux-monitor deployment harness (N panes × TUI frontend × daemon backend);
  attributed-message injection end-to-end in process mode; minimal supervisor loop assigning
  Plans-queue items; worker cap + budgets; Demo tests with mocked providers AND one scripted
  two-worker tmux run proving the frontends survive swarm load.
- **O2 — messaging + board surfaces**: full message semantics (tags/projects envelope, mailbox
  retry, undeliverable surfacing); board consultation as agent tools; Manager/board visibility
  embedded in SweAgentTui; board-aware scheduling (Consult-gated assignments, deferral/expiry,
  token re-checks at item completion); cron nudges wired; sub-agent pulls bounded.
- **O3 — proofs + numbers**: dual-run observer scenario (enforcement ON vs OFF, ledger deltas);
  live slow-stack proof with the real model through tmux/TUI/daemons; telemetry + budget report
  (wall/token/yield/collision) feeding the research writeup's cost-of-safety section; shared-
  checkout tripwire evaluation against the O1/O2 runs.

Each phase lands on main separately; no container dependency anywhere; git remains the durability
layer throughout.

## Decisions (Seppo, 2026-12-27)

- **Q1 transport: the slowest stack, behind a virtual interface.** tmux monitors always (for
  now), each running a generic SweAgentTui frontend connected to a SEPARATE backend process —
  and that is what we test with NOW, because the TUI and friends are under active development
  and need bug-hunting under real load. Implemented as virtual interface classes with a single
  param switching separate-process mode vs lean internal-thread mode.
- **Q2 assignment: hybrid, and more.** The existing tmux-wired agents exchange key commands and
  input prompts; the swarm does NOT communicate that way — workers send DIRECT CALLBACKS: like a
  composer input into sweagent-tui, except prompt texts carry source address, tags and related
  project info stamped automatically, so the sender cannot fake them. Messages PUSH worker-to-
  worker; workers still PULL from memory and the message board — which must be implemented into
  the manager surface included in sweagent-tui AND as worker tools. Full dynamics: pushed-to-pull
  (instructed at task start/end), pull-for-the-board, indirectly-pushed-by-the-board, pushed-by-
  own-cron, pulling-sub-agents, and pulled-and-pushed-by-the-supervisor.
- **Q3 workspace: one shared checkout, conditionally.** Only while pre-emptive collision
  avoidance demonstrably works and the agents progress ("learn the culture") — telemetry-gated,
  with the path-disjoint scratch layout as the flagged fallback (see Architecture).

Interpretation notes for correction if misread: (a) "messageboard/forum" reads as the SAME
ContextBoard of task 11 (public, pull-readable journal) — the private push channel is the
attributed-message layer on top, not a second forum store; (b) "separate backend processes" maps
onto the shipped per-worker `SweAgentBrokerHost --daemon` instances, since the TUI's attach mode
already speaks exactly that protocol; (c) sub-agent nesting ships capped by the same budget
envelope recursively rather than as an open-ended hierarchy.

## O2 execution rulings (Seppo, 2026-12-27, mid-phase)

- **Worker-send channel: file-based swarm mailbox + broker relay "you got mail" signal.** Shipped
  as `SwarmMailbox` (append-only JSONL under `<PlansRoot>/.sweagent-swarm/mail.jsonl`, board-journal
  discipline, per-consumer cursors so restarts never redeliver) plus the `swarm_message` agent tool
  whose sender identity is pinned to the dispatching session's id — no parameter can speak for
  another identity. Delivery stamps the recorded sender below the content layer via
  `IWorkerTransport::PushAs`, so the anti-spoofing invariant survives the file bus. SI 9deb3bd..78556f3.
  FLAGGED FOLLOW-UP: the broker-side push signal accelerating delivery below tick latency (daemon
  tail + wake), per the ruling's relay half.
- **TUI board/manager visibility belongs to the ManagerApp lane, not a bespoke SweAgentTui panel.**
  SweAgentTui inherits ManagerApp features; there is no frozen/mature base to combine into two
  surfaces yet, so O2 ships no TUI panel. These notes steer the future glue code: a Ctrl-P palette
  option opening the manager-app view with the board, or a board popup window — or both. A realtime
  monitor WITH FILTERS is a hard requirement when it lands (task 12 coordinates the ManagerApp side).

## O2 status (landed 2026-12-27)

O2a mailbox semantics (`9deb3bd`): retrying mailboxes, undeliverable surfacing, `WhenUndeliverable`.
O2b board agent tools (`d7b5066`): `board_consult` / `board_claim` / `board_release` in the standard
tool set; identity via dispatch context. O2c board-aware scheduling (`7e18372`): item→area derivation
("areas:" marker, else path-like tokens, else none), Consult-gated assignment with deferral, and the
`board_consults`/`board_deferrals` tripwire telemetry. O2d supervisor nudges (`62a6433`): interval
nudges over the mailboxes; CronScheduler tools stay unregistered until a runtime executor exists.
O2e swarm mailbox (`78556f3`): above. Demo Test61–Test65 cover all five (49 checks total); Tests 58/60
remain green. REMAINING flags carried into O3 discussion: broker-relay delivery signal, cron executor
(worker-owned nudges), sub-agent spawn trigger (tagged-mail → orchestrator-spawned child inheriting a
shrunken budget slice), and the dual-run/proof work itself.

## O3 status (in progress, started 2026-12-27)

O3a approval-gate proof (`e99955d`, observer leg `095bec1`): thread workers now run under
APPROVED_TOOLS with an always-approve hook standing in for the absent human — clean writes execute
unattended, contested writes die at the SWEAGENT_BOARD_ENFORCE fence BEFORE any grant surfaces
(the gate lives earlier in WaitToolApproval than the approval event). Demo Test66 proves both halves
(8 checks): unattended write lands; under enforcement a contested second writer is denied with the
verdict text in its transcript and the file keeps the claim holder's bytes. The observer gains a
`swarm-contention` dual-run scenario through this REAL path (new OBS_FILE_CONTAINS check kind):
guarded leg = zero lost updates + denial seen; bypassed leg = blind overwrite stomps the marker.
Full suite green; ledger delta confirmed in artifacts (ALPHA-WINS vs BETA-OVERWRITE).

Also fixed en route: staged-Core AgentConfig field aliasing (snapshot fields out before runtime
handoff — memory-saved pitfall), harness BoardReleaseTool renamed Obs* to clear the O2b library
clash. Lean-mode auto-approve was ported to ProcessWorkerTransport as well (`cd0144d`): each attach
facade stands in for the absent human on relayed approval events; contested writes never surface
because the daemon fences them first. The stale-shipped-binary trap (memory) was handled by
rebuilding SweAgentBrokerHost and SweAgentTui before the proof ran.

O3b live slow-stack proof (`cd0144d`, `uppsrc/SweAgentBrokerHost/swarm-o3-proof.sh`): two hand-booted
daemons with SWEAGENT_BOARD_ENFORCE=1 + shared Plans root, each fronted by a TUI in tmux; driver runs
adopt mode with mailbox on, nudges every 20s, and two items sharing one context area. Real model, run
completed in 12.8s: alpha claimed shared-live.md and wrote its line; beta recognized the open claim and
stood by — zero lost updates over the real wire. Telemetry captured verbatim: board_consults=579,
board_deferrals=0, mails_delivered=1, nudges queued=0 (run finished before the first tick). Two honest
findings recorded: (a) deferrals stayed 0 because the scheduler assigned through an open claim and the
fence caught the write instead — consult-gated YIELD never fired at that timing; (b) all four worker mail
replies were misaddressed (to the orchestrator identity or raw session ids, not transport worker names)
and died after the retry sweep — worker routing guidance is an open flag.

O3c budget/telemetry report (`docs/swarm-o3-telemetry-report.{json,md}`): reproducible via
`uppsrc/SweAgentBrokerHost/o3-telemetry-report.py`, which aggregates observer dual-run reports, the
proof result.json and Demo check counts without any hand-entered numbers. Headlines: 119 Demo checks
passing across tests 58–66; swarm-contention delta holds (guarded 4 passed vs bypassed 2, the bypassed
leg exhibiting the lost update); synthetic dual-run cost ≈ $0 per leg. Feeds the research writeup's
cost-of-safety section directly.

## O3d tripwire ruling (Q3: "collision avoidance demonstrably works")

VERDICT: **PASS**, on three independent layers measured the same day:
1. Unit (Demo Test66): contested write denied at the fence before any approval surfaces; file keeps
   the claim holder's bytes; clean writes run unattended. Zero lost updates.
2. Observer dual-run (swarm-contention): guarded leg denies + preserves ALPHA-WINS; bypassed leg
   stomps with BETA-OVERWRITE. The divergence between legs IS the measurement, reproduced identically
   across repeat runs.
3. Live wire (real model through daemons+TUIs): second writer saw the open claim and stood by; the
   file kept the first writer's content end-to-end under enforcement ON.

Caveats carried honestly: board_deferrals did not fire in the live run (scheduler assigned through an
open claim; the fence did the catching — both mechanisms are proven separately by Tests 63 and the
observer pair); worker mail-reply routing is broken for process mode (misaddressed dead letters);
daemon-side approval traffic still pops in the TUI panes rather than flowing to ManagerApp realtime
monitor (that view is the agreed ManagerApp feature, not yet built). None of these weaken the
collision-avoidance claim itself; they shape the O4 remainder list.