# Single-memory-repo swarm orchestration over the context board

Task: OuluBSD/SuperIntelligence phase 3 task 10 (roadmap stub, Seppo vision 2026-12-26). Builds
directly on task 11 (context board, complete 2026-12-27 — see `docs/task-10-board-handoff.md`)
and the task 9 daemon/attach layer; coordinates with BazaarCore task 87 (ManagerApp views) the
way task 12 will. Status: PROPOSED — awaiting Seppo's answers to the open questions below.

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
- **The observation methodology is proven.** Phase A's dual-run (guards ON vs BYPASSED, `--mock`
  zero-cost legs, JSONL traces, behavior-ledger deltas) scored the board contention scenario
  cleanly; the same shape scores a swarm. Live proofs ride the task-9 daemon (`subscribe` stream,
  `approve` verb) with a scripted driver like `live-board-proof.py`.

## Goal

An orchestrator that keeps N agent sessions working the MOST IMPORTANT tasks of a shared Plans
repo concurrently, inside resource budgets, on ONE workspace and ONE memory repo, with collisions
pre-empted by board consultation instead of isolation. Safety story: the orchestrator schedules
with board knowledge, the gate fences what slips through, git stays the durability layer.

Non-goals: multi-host or multi-repo coordination; container or VM isolation; replacing the
approval gate or the board semantics (task 11 owns those); new persistence formats (swarm state
lives in the Plans repo and the board journal); frontend surfaces (ManagerApp watching views are
task 12's lane); planning quality itself (a weak planner still gets fenced, counted and budgeted
correctly here).

## Concepts

- **Swarm** — one orchestrator plus N worker sessions sharing: the workspace checkout (one tree),
  the Plans repo (task queue + memory scopes), and the board journal (`<root>/.sweagent-board`).
- **Work item** — a Plans task (or todo entry) with priority/status; claiming and completing are
  ordinary `plans_task_set` operations, so external viewers (mgr, ManagerApp) see live progress.
- **Assignment round** — the orchestrator's tick: pick the highest-priority unclaimed item whose
  area set is uncontended (board `Consult` scan, never mutating), hand it to an idle worker, mark
  it claimed with the worker's id.
- **Budget envelope** — the hard-disk/resource story: wall-clock ceiling, per-worker step ceilings,
  a global token/cost accumulator (usage tracking already exists per session), and an explicit
  refusal to spawn beyond the worker cap. Nothing in the design allocates per-worker repos, so
  disk growth is one checkout + one journal.
- **Contended-item deferral** — an item whose area is held gets skipped this tick and retried
  later; the board's `holder_touch` tells the orchestrator whether the holder is progressing
  (wait) or lapsed (reassign once expiry passes). No polling storms: ticks are bounded and the
  hold TTLs are short.

## Architecture sketch

```text
SwarmOrchestrator (uppsrc/SweAgent, beside TeamRunner)
  ├─ inputs:  goal/goal-file, Plans root (already routable), workspace dir,
  │           worker cap, budgets (secs/steps/tokens), model name(s)
  ├─ loop:    assignment rounds over the Plans task queue, bounded ticks
  │     ├─ scans queue: priority desc, skips claimed/done/held items
  │     ├─ Consult(agent="orchestrator", area) per candidate item  [read-only]
  │     ├─ hands item + area hints to an idle worker session (Send)
  │     └─ watches completion events -> Release/mark-done -> next round
  ├─ workers: AgentSessionRuntime sessions (APPROVED_TOOLS policy),
  │           SWEAGENT_BOARD_ENFORCE=1 gate fences their writes
  └─ outputs: result struct (done/deferred/failed items, token totals, wall time),
              events mirroring AgentTeamRunner's shape (WhenPlan/WhenTodo/WhenStatus)
```

Deliberate reuse, not reinvention: sessions come from `AgentSessionRuntime` (cancellation,
approvals, relay-ready); the queue comes from the Plans store; fencing comes from the board and
its gate hook; cancellation propagates through the runtime's existing flags. The orchestrator adds
only the scheduling loop, budgets, and the item<->area mapping.

Item-to-area mapping: v1 derives areas mechanically from the task text/attachments (explicit
`areas:` field on the task if present, else the workspace paths named in the description, else
none — an item without areas is always assignable). Symbol-level inference is out of scope.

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

- **O1 — core loop**: SwarmOrchestrator with the assignment round over the Plans queue, worker
  cap, budgets, result struct + events; Demo tests with mocked providers. No board reads yet.
- **O2 — board-aware scheduling**: Consult scans gate assignments, deferral/expiry handling,
  token re-checks at item completion; dual-run observer scenario lands.
- **O3 — live proof + numbers**: scripted daemon proof with the real model; measured budget
  report (wall/token/disk deltas enforcement ON vs OFF) folded into the bench corpus for the
  research writeup.

Each phase lands on main separately; no container dependency anywhere; git remains the durability
layer throughout.

## Open questions (for Seppo)

- **Q1 — Worker transport.** In-process sessions on one `AgentSessionRuntime` (cheapest, one
  process, the Test59 scale-up) vs sessions served by the existing `--daemon` broker (survives
  client death, attachable mid-run, slightly heavier) vs an orchestrator that works on either via
  the runtime facade?
- **Q2 — Assignment model.** Pull (workers self-select items from the queue; orchestrator only
  spawns/monitors/budgets) vs push (orchestrator assigns every item to a chosen idle worker —
  deterministic, centrally schedulable) vs hybrid (planner sets priorities, orchestrator assigns)?
- **Q3 — Workspace sharing.** One shared checkout for all workers with the board fencing file
  collisions (literal "same repo", maximum yield traffic) vs path-disjoint scratch subdirectories
  inside one checkout (fewer yields, weaker "same repo" literalness)?