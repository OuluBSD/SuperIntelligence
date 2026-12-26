# Agent daemons + attach protocol over sessions-broker takeover semantics

Task: OuluBSD/SuperIntelligence phase 3 task 9 (roadmap stub, Seppo vision 2026-12-26 — design
before code). Depends on task 8 (Phase A observer, done 2026-12-26); coordinates with BazaarCore
task 87 (ManagerApp watching view). Status: APPROVED 2026-12-27 — Seppo decided Q1 auto-spawn,
Q2 push channel now, Q3 extend SweAgentBrokerHost (answers folded into the text below).

## Current state

- **Sessions live inside the UI process.** SweAgentTui builds an `AgentSessionRuntime` locally;
  the broker socket belongs to whichever instance took the path last (the ad75da0 takeover
  ladder: bounded connect → cooperative `takeover` RPC → SIGTERM → SIGKILL, with SO_PEERCRED on
  Linux and a loopback-TCP pid probe on Windows). Closing the TUI kills in-flight agent loops;
  sessions survive only as catalog + transcript files and resume through `MakeSession`.
- **A daemon seed already exists.** `SweAgentBrokerHost` materializes one headless
  `AgentSessionRuntime` (default `STANDARD_TOOLS` policy) on a catalog and idles until stopped.
  What it lacks: AuthStore settings loading for new sessions and any client-facing ergonomics.
- **Broker RPC surface today:** `list`, `send` (JSON lines), plus the internal ownership/takeover
  plumbing. Every connect is bounded so an overflowed queue cannot park a launch.

## Goal

Agents become long-lived daemons instead of in-process loops. SweAgentTui and the GUI *attach*
to them over the existing sessions-broker socket, reusing the ad75da0 cooperative-takeover
semantics verbatim as the ownership layer: exactly one daemon owns the socket path; a newcomer
takes it over from a wedged owner through the same bounded → cooperative-release → signal-escalation
ladder, and announces what it did (front-page footer / log line).

## Architecture

### 1. The daemon

Extend `SweAgentBrokerHost` into the daemon (new `--daemon` mode; plain host mode stays for ops
and ingestion tests):

- Loads `AuthStore::LoadSettings` defaults (endpoint, `${file:...}` api-key indirection, model)
  and applies them to sessions created through the daemon, so catalog entries stay indirection-only
  and never embed secrets.
- Runs the runtime with the standard nine-tool set (shell/file/list-dir/plans/memory, as of a39e182).
- Owns the socket via the untouched ad75da0 ladder. SIGTERM handling: finish-or-checkpoint the
  in-flight turn, mark interrupted sessions `paused`/`needs_review` exactly as today's recovery
  does, persist the catalog, exit.
- One daemon per catalog/socket path; multiple workspaces are just sessions in one catalog.

### 2. Client attach mode

SweAgentTui (then the GUI) probes the socket first with the existing bounded connect:

- **Alive → ATTACH**: no local runtime is built. Thread list, transcripts, send, tag, rename,
  pin, move, workspace-link all become broker RPCs. The footer shows the owning PID (it already
  prints takeover notices; attach prints "attached to the session broker of PID n").
- **Dead → fallback decision** (open question Q1 below).
- Escape hatches: `SWEAGENT_NO_DAEMON=1` / `--embedded` forces the current in-process behavior,
  which remains the reference implementation and keeps every existing test suite meaningful.

### 3. New RPC verbs (JSON lines, same envelope as list/send)

Ownership-safe mutators, so attached clients stop calling in-process APIs:

- `create`, `rename`, `delete`, `pin`, `tag`, `move`, `link_workspace` — thin wrappers over the
  existing `AgentSessionRuntime` methods with the same validation errors surfaced as responses.
- `transcript <id>` — conversation snapshot (paged if large).
- `approvals <id>` — pending tool-approval requests (see §4).
- `approve <call-id> yes|no` — resolves a blocked `WhenApproveTool`; denial produces today's
  DENIED_OBSERVATION text verbatim.
- `spawn` — daemon-local session creation using its loaded settings (replaces client-side
  `Create` with provider factories).

### 4. Approvals and events across the process boundary

`WhenApproveTool` blocks inside the *owning* process today. In the daemon:

- A pending approval is recorded on the RuntimeSession (`pending_approval`: call name, args
  digest, timestamp); the blocking callback waits (bounded, with the existing timeout/deny policy)
  until the `approve` RPC arrives or times out. Denial yields today's DENIED_OBSERVATION verbatim.
- **Push channel (Seppo decision, Q2):** a `subscribe <ids|all>` verb holds the connection open
  and streams NDJSON events from the daemon: session status changes, appended transcript messages,
  pending approvals resolved/raised, usage/token updates. Clients drop their polling loops for
  anything a subscription covers; `list`/`transcript`/`approvals` remain for initial state and
  resync after a reconnect. Reconnect = re-subscribe + full snapshot; the wire stays line-oriented
  so the takeover ladder's bounded connects are unaffected (a wedged subscriber simply stops being
  read and its socket closes).

### 5. Crash and restart story

Unchanged from today's recovery: the catalog survives; on daemon restart sessions come back
`paused`/`needs_review` with their transcripts; a turn that was mid-flight is lost (identical to
closing the TUI now). Checkpoint/resume of interrupted turns is a later refinement, not in scope.

### 6. Coordination with BazaarCore task 87

ManagerApp's watching view should consume only the read-only verbs (`list`, `transcript`,
status fields). Their JSON shapes are treated as stable contracts from D1 onward.

## Test strategy

- Demo harness gains a two-process section: daemon subprocess (scripted mock provider via a test
  endpoint or env-scripted responses) + a client exercising create/send/approve/watch RPCs and
  asserting scoped side effects — zero network, mirroring Test42's runtime-shell pattern but
  cross-process.
- All 15 TUI `--test-*` suites must pass in `--embedded` mode (unchanged) and the attach path gets
  a fake-daemon fixture (broker socket owned by a test binary) rather than tmux luck.
- Takeover ladder regression: kill -9 the daemon mid-run, launch a client, assert it takes over
  and reports it, and the catalog is intact.

## Phases

- **D1 — daemon core**: `--daemon` mode (AuthStore loading, SIGTERM drain), RPC-ify the session
  mutators, Demo two-process test. No client changes yet.
- **D2 — TUI attach**: probe→attach flow, footer ownership line, `--embedded`/env escape, fake-daemon
  suite additions. GUI attach follows on the same verbs.
- **D3 — approval relay**: `approvals`/`approve` verbs, blocking-callback bridge, timeouts and
  denial text parity, live verification in tmux.

Each phase lands on `main` separately; the socket-layer takeover ladder is never modified.

## Decisions (Seppo, 2026-12-27)

- **Q1 — daemon lifecycle: auto-spawn.** The TUI spawns a detached daemon on first use when no
  live one answers the bounded probe; `SWEAGENT_NO_DAEMON=1` / `--embedded` force in-process mode.
- **Q2 — event delivery: push channel now.** `subscribe` streams NDJSON events over a held
  connection (§4); snapshot verbs remain for initial state and resync.
- **Q3 — binary: extend `SweAgentBrokerHost`** with `--daemon`; plain host mode unchanged.