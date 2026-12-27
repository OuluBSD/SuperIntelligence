# Task 10 handoff: the context board as a swarm coordination primitive

Status: task 11 shipped in three phases (commits `b40bb52`+`2ad20e7` board core,
`d4b980f`+`5c1cb7c` gate enforcement, `ad5990d` bench + replay cache). This note is
what a task-10 swarm orchestrator needs to build on it: the API surface, how verdicts
should drive scheduling, what it costs, and how to touch the journal directly. Design
authority remains `docs/fifo-board-rw-fencing-design.md` (approved 2026-12-27).

## What the board is

One append-only JSON-line journal per shared plans repo root:
`<root>/.sweagent-board/board.jsonl`. Agents announce intent (predict), maintain it
(heartbeat/touch ledger), settle it (commit_ok/abandon), and consult it before acting.
No daemon, no locks beyond atomic O_APPEND of sub-4KiB lines, git-durable, crash
recovery is a plain replay. Line order in the journal is the ordering authority; there
are no sequence numbers. Writes that overlap yield to the **oldest** live claim
(Seppo Q3 — deterministic for scripted tests); confidence informs messaging only and
never changes a verdict. Reads never fence anything.

## The orchestrator-facing API (`uppsrc/SweAgent/ContextBoard.h`)

Construct per agent-process against the shared root: `ContextBoard board(plansRoot)`.
Instances are single-threaded by design; do not share one instance across threads.

- `AnnounceWrite(agent, area, touch, confidence, ttl, err) -> Verdict`
  The primary call. `PROCEED` means you now hold the area until you release it or the
  TTL lapses. `YIELD` means someone older holds it — and the attempt **settles itself**
  (an immediate abandon is appended), so a yielded writer leaves no lingering fence.
  Verdict carries `holder`, `holder_area`, `holder_since`, `expires`, and
  `holder_touch` (their latest published touched lines).
- `Consult(agent, area, op, err)` — check without claiming. `op == "read"` always
  returns PROCEED (with `contended` set when writers hold); `"write"` yields like
  AnnounceWrite's inner check but appends nothing. Use for scheduling scans that must
  not perturb the board.
- `Renew(agent, area, ttl, err)` / `RepublishTouch(agent, area, lines, ttl, err)` —
  heartbeats. A claim dies at *last activity line + ttl*; republishing touch lines
  feeds the ledger so consulters see progress, not just intent. Empty `lines` keeps
  the previous publication.
- `Release(agent, area, committed, err)` — settles the exchange (`commit_ok` or
  `abandon`). Every settlement bumps the covered areas' fencing epoch.
- `AreaEpoch(area)` / `TokenFresh(area, token_at_claim)` — commit-time verification.
  Take the epoch when you claim; before landing work, re-check. If it moved, someone
  released inside your area while you worked and your write is stale (quarantine or
  redo — the enforcement policy above the library is the caller's choice).
- Areas: repo-relative paths or prefixes, normalized (`./` and duplicate slashes
  folded, backslashes converted). Line ranges `path:L12-L40` (tolerant `L` prefixes,
  reversed bounds swapped, malformed specs degrade to whole-area so junk can never
  widen a claim silently). Whole-file claims cover every window inside them; ranges in
  different files never collide.

## How verdicts inform scheduling

- **YIELD** → the challenger stands down. Two legal responses: retry later with
  jitter (same area), or reschedule the agent onto an uncontested area. The `holder`
  field gives the orchestrator a dependency edge for free: "chal may run after holder
  releases." Poll cheaply with `Consult` instead of re-announcing while waiting.
- **PROCEED + contended** (reads) → concurrency is fine; reads stack freely.
- **holder_touch** → progress visibility for dashboards and for deciding whether a
  holder is actually stuck (no touch updates near `expires` ⇒ its claim will lapse on
  its own; no release machinery needed).
- **Expiry is the liveness guarantee**: a crashed agent's claim stops fencing at
  `last activity + ttl`. Gate-issued claims use ~60s (Seppo decision); orchestrator
  claims should pick TTLs from expected work length and heartbeat longer ones.

Recommended worker loop:

```text
loop:
  v = board.AnnounceWrite(me, area, touches_so_far, conf, ttl)
  if v.YIELD: jitter-wait or pick another area; continue
  token = board.AreaEpoch(area)
  ... do the work ...
  if !board.TokenFresh(area, token): quarantine / rebase; Release(false); continue
  board.RepublishTouch(me, area, lines_touched, ttl)   // during long work
  board.Release(me, area, true)
```

## Enforcement tier available today

With `SWEAGENT_BOARD_ENFORCE=1`, the tool-approval gate consults the board for
every `file_write`/`file_edit`/`memory_save`: contested writes are auto-denied with a
verdict text (DENIED_OBSERVATION parity) naming holder, area and the board; clean
calls pop the human gate as usual. Attached clients fence for free because approvals
relay carries the verdicts. Note the boundary: this fences **tool-mediated** writes.
An orchestrator doing raw filesystem I/O outside the agent tools must use the advisory
API itself — the board cannot see behind the tool layer. (Publish-after-announce
ordering is guaranteed since `ad5990d`: a pending approval never exists before its
journal footprint does.)

## Resource budgets (measured, `examples/SweAgentBoardBench`)

Host: this dev box, debug build, tmpfs-backed temp roots. Rerun with
`bin/SweAgentBoardBench --mode all`.

| leg | measurement | number |
|---|---|---|
| base | uncoordinated accounting floor, 1000 ops | 3 ms wall, ~10 MB RSS |
| board | cooperative fencing, 1000 announce+release pairs | 0.5 µs/op mean, ~12 MB peak |
| stress | 6000-line journal consult | ~2 ms cold; **45 µs after prune** |
| stress | prune correctness | 5997/6000 settled lines dropped, 3 live kept, verdict digests identical |
| podman | per-agent containers | environment skip on this host (no runtime) — rerun where podman exists for the isolation-cost column |

Two properties matter for hard-disk-constrained swarms (task 10's constraint):
coordination overhead is **sub-microsecond per operation** once warm, and journal
growth is **bounded by pruning**, not by uptime. The replay cache makes the
append-then-consult cycle linear (unchanged journals cost one read + byte-compare;
grown journals parse only the new tail). Cold replays of very large journals are still
O(n) parses — prune before they accumulate, or tail via the broker accelerator below.

## Journal access patterns for the orchestrator

- Reading the journal directly is legitimate: it is plain JSONL, one `BoardMessage`
  per line (`kind/agent/area/op/touch/confidence/ttl/created`). A ManagerApp projection
  or an external auditor can tail it without linking the SweAgent package.
- Multiple processes may consult the same root concurrently through their own
  `ContextBoard` instances; only *appends* rely on O_APPEND atomicity, replays are
  read-only. Never rewrite journal lines in place; the only sanctioned rewrite is
  `Prune`.
- `Prune(before)` drops lines of exchanges that **settled** before `before`, keeping
  every live/unsettled line whatever its age, and only a releasing key's own lines
  inside its window (foreign interleavings stay). Call it periodically from whichever
  process owns housekeeping.
- If consult latency ever matters at scale, a broker service may tail the same journal
  and serve verdicts as an accelerator (design doc's stated option). It must remain a
  cache: the journal stays the source of truth so fencing survives attach fallback.

## Boundaries and known gaps

- Advisory library underneath, gate enforcement on top; commit-fence quarantine
  (stale-token writes quarantined + needs_review) remains a flagged later option,
  shipped only if dual-run ledgers demand it.
- Pre-existing tool quirk worth knowing when writing gate areas: FileWriteTool treats
  absolute paths as workspace-relative (filed nowhere yet).
- Test coverage to imitate or extend: Demo **Test58** (core semantics, 38 checks),
  **Test59** (three-session gate test, publish-order sensitive), the observer
  `board-contention` scenario (dual-run ON-vs-bypassed deltas), and
  `uppsrc/SweAgentBrokerHost/live-board-proof.py` (scripted daemon proof).