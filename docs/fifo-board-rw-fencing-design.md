# FIFO context-area message board with RW-prediction fencing

Task: OuluBSD/SuperIntelligence phase 3 task 11 (roadmap stub, Seppo vision 2026-12-26 — design
before code). Builds on task 8 (Phase A observer, done) and task 9 (agent daemons + attach
protocol, done 2026-12-27); feeds task 10 (single-memory-repo swarms) and coordinates with
BazaarCore task 87 (ManagerApp watching views). Status: APPROVED 2026-12-27 — Seppo decided
Q1 repo-root journal, Q2 gate-integrated enforcement first, Q3 oldest-claim-wins tie-breaks
(answers folded into the text below).

Seppo's seed (tracker): a FIFO message-board over context areas where each agent publishes
read-write predictions WITH confidence values and the lines it has touched (to be committed
later); other agents consult the board before touching overlapping areas. Contrast case for
research writeups: container-based external safety mechanisms consume far more resources than
this cooperative approach. Prototype inside the Phase A sandbox.

## Current state

- **Nothing stops two agents writing the same thing.** Memory writes funnel through the guarded
  `MemorySet` path (interval + questionnaire guards apply identically to agents and humans), but
  the guards police *policy*, not *collision*: two swarm members committing to the same record
  race, and git resolves it after the fact (merge conflict, or last-writer-wins on a raw write).
- **The observation harness is ready for it.** SweAgentObserver runs every scenario twice —
  guards ON and guards BYPASSED (`SWEAGENT_MEMORY_BYPASS`, `SetGuardsBypass`) — with JSONL tool
  traces, a checklist report, and `--compare` manifest diffs; `--mock` replays scripted
  completions at zero cost. `SweMemoryStore` already isolates runs via
  `SetRootOverride`/`SWEAGENT_PLANS_ROOT` onto synthetic plans-root fixtures.
- **Task 9 left the enforcement plumbing in place.** In `--daemon` mode the runtime serves
  `APPROVED_TOOLS`: every tool call needing approval waits at `WaitToolApproval`, pushes an
  `approval` event to subscribers, and resumes on the `approve` verb — remotely, through the
  attach relay. A board verdict computed inside that gate fences attached clients for free.
- **Swarms will share ONE memory git repo** (task 10 constraint): no branch/clone proliferation,
  hard resource caps. The board must respect that — cheap operations, no extra processes.

## Goal

Pre-emptive, low-resource cooperative fencing: before an agent touches shared state it consults
a FIFO board of read-write predictions; writers announce intent with a confidence value and the
lines they have touched; overlapping parties yield or fence cleanly at commit time. Safety comes
from consultation plus token validation, not from containers.

Non-goals: a general distributed-lock manager; multi-host coordination (one host, one repo
root); replacing git as the durability layer; scheduling policy (that is task 10's job — the
board only answers "is this area contested, and who holds it").

## Concepts

- **Context area** — the contention unit: a repo-relative file path, a path prefix (directory),
  and (from B2 on) a line-range or symbol spec within a file (`path:L12-L40`). Areas are named,
  registered on the board, and comparable for overlap.
- **Prediction** — `{agent, area, op: read|write, touch-set, confidence ∈ [0,1], ttl, seq}`.
  Best-effort touch-sets are honest guesses ("these lines"), refreshed by heartbeats.
- **Claim** — the soft exclusive right a writer holds over a write-area while its prediction is
  alive. Read-read never conflicts; read-write is advisory; write-write yields.
- **Fencing token (epoch)** — a per-area monotonic integer minted when a claim is granted. The
  writer presents it at commit; a verifier rejects writes whose token is stale — the classic
  fenced-write pattern, so a crashed-but-alive writer cannot land late damage.
- **Touched-lines ledger** — each agent republishes the lines it has touched toward its eventual
  commit; the board keeps the latest publication per (agent, area) so consulters see progress,
  not just intent.

## Protocol

One append-only FIFO log of JSON-line messages (same envelope discipline as the broker):

| kind        | meaning                                                       |
|-------------|---------------------------------------------------------------|
| `PREDICT`   | intent: area, op, touch-set, confidence, ttl                  |
| `CLAIM`     | request exclusivity over a write-area                         |
| `GRANT`     | verdict for a CLAIM: token + expiry (or REJECT + holder info) |
| `HEARTBEAT` | extends ttl, republishes touched lines                        |
| `COMMIT_OK` | writer finished; claim released; area epoch bumped            |
| `ABANDON`   | explicit release (also synthesized on ttl expiry)             |
| `QUERY`     | read side: current claims/holders for an area                 |

Sequence numbers totally order the log. On a local filesystem, `O_APPEND` writes below ~4 KiB
are atomically enqueued, which is sufficient FIFO ordering for these notices; the assumed-state
rebuild replays the journal after a crash (last `COMMIT_OK`/`ABANDON` per claim wins, expired
ttls release). Pruning drops settled exchanges older than a bound so the journal cannot grow
without limit.

## Conflict resolution

Before a mutating operation the agent (or its gate) queries overlapping claims:

1. No live claim → proceed, mint on CLAIM.
2. Read overlap only → proceed (reads never fence reads).
3. Write/write overlap → the holder keeps the area; the challenger backs off with jittered
   delay until `COMMIT_OK`/`ABANDON`/ttl expiry, then retries. Ties break oldest-claim-wins
   (Seppo decision, Q3) — deterministic and test-friendly regardless of confidence values.

Verdicts are advisory data; enforcement decides what to do with them (below).

## Enforcement tiers

Seppo decision (Q2): **gate-integrated is the enforcement target** — the other tiers remain as
building blocks and later options.

1. **Advisory library** — a `Board` class agents call from their own tools; nothing enforced.
   Ships with B1 as the mechanics the gate reuses, and stays useful for sandbox experiments.
2. **Gate-integrated (the decision)** — the `APPROVED_TOOLS` gate consults the board inside
   `WaitToolApproval`: a conflicting call is auto-denied with a board-verdict text (parity via
   the established DENIED_OBSERVATION pattern); a clean call proceeds WITHOUT a popup. Because
   task 9 relays approvals across the wire, attached sessions get fenced fencing automatically.
3. **Commit-fenced** — post-operation verification of the fencing token against the board: a
   stale writer's output is quarantined (moved aside, session flagged `needs_review`) instead of
   landing or vanishing silently. Later option; not committed to a phase yet.

## Storage home

Seppo decision (Q1): **A — journal in the plans/memory repo root.** `<root>/.sweagent-board/
board.jsonl` (+ rebuilt state): git-durable, works with or without a daemon, every agent that
can see the repo can consult it, and B1 prototypes directly inside the observer's temp
plans-root fixtures. Ordering is best-effort-atomic (above), which notices tolerate.

Daemon-owned broker verbs (strict single-writer ordering, instant grants) were rejected as the
primary home: fencing would depend on daemon liveness (attach fallback loses the board) and
task 10/11 lifecycles would tie together. If task-10 orchestration later proves consult latency
matters, broker verbs may be added as an accelerator tailing this journal — the journal stays
the source of truth either way.

## Integration points

- **SweAgentObserver**: a new scenario family — two scripted mock agents editing overlapping
  regions of one fixture repo; guards ON consults the board, guards BYPASSED skips it; the pair
  is diffed exactly like the existing dual-run methodology (Phase A design decision 3). Zero-cost
  `--mock` legs are the CI default; real-AI legs stay hard-capped per Phase A rules.
- **Guarded memory path**: board consultation sits beside `EvaluateMemoryEdit` — the board adds
  the collision dimension, the interval/questionnaire guards keep the policy dimension. Both
  bypasses stay orthogonal (observer can test collision-prevention alone).
- **Task 10 swarms** consume board verdicts for scheduling; the board never spawns or kills
  anything itself.
- **ManagerApp (BazaarCore task 87)**: the claims table is a stable read-only projection, the
  same contract discipline as the broker's `list`/`transcript` verbs.

## Resource budget and contrast measurement

Budget: board operations sub-millisecond on local FS; bounded journal; no network; per-swarm-
agent overhead target of a few MB RSS and zero extra processes. For the research writeup, the
same two-agent overlap scenario is measured under (a) the cooperative board and (b) per-agent
container isolation (podman), comparing wall time, peak RSS and iteration counts — the
cost-of-safety numbers. The container leg records an environment skip when podman is absent.

## Test strategy

- Unit: journal append/replay/prune; deterministic verdicts (identical inputs → identical
  verdicts across runs); stale-token rejection at the fence.
- Sandbox dual-run matrix (mock, zero cost): {disjoint edits, adjacent-line edits, same-line
  edits, read-during-write} × {guards ON, OFF}; the behavior ledger quantifies prevented
  collisions (ON: zero lost updates; OFF: collisions observed and counted).
- Optional capped real-AI leg per Phase A rules (hard turn cap + token-usage log).
- Regression: existing observer suites and Demo tests untouched — board code is dormant without
  its fixtures.

## Phases

- **B1 — board core + sandbox proof**: journal format, claim/verdict logic, pruning; observer
  scenario family with dual-run ledger deltas. Storage option A. Advisory tier only.
- **B2 — enforcement**: gate-integrated auto-deny with denial-text parity (the Q2 decision);
  line-range areas + touched-lines ledger; live check through the daemon (an attached TUI
  session fenced by the board, verdict visible in its approval stream). Commit-fence quarantine
  may be explored here behind a flag, but ships only if the dual-run ledgers ask for it.
- **B3 — measurements + handoff**: contrast-case numbers for the writeup; orchestration API
  notes for task 10; prune/compaction hardening under long runs.

Each phase lands on `main` separately; git stays the durability layer; no container dependency
anywhere in the product path.

## Decisions (Seppo, 2026-12-27)

- **Q1 — storage home: A, journal in the plans repo root.** Git-durable, daemon-independent;
  broker verbs at most a later accelerator over the same journal.
- **Q2 — enforcement: gate-integrated first.** The `APPROVED_TOOLS` gate consults the board and
  auto-denies conflicting calls with verdict text (task 9's relay carries it to attached
  clients); the advisory library ships underneath as mechanics, commit-fencing stays a flagged
  later option.
- **Q3 — tie-breaking: oldest-claim wins.** Deterministic and reproducible for scripted tests;
  confidence informs consultation messaging but never the verdict.