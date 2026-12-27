# Swarm Jam observation log (task 14 mission)

Standing deliverable: every friction point, bug and improvement idea found while running the
game-jam use case gets recorded here with its disposition (found → fixed / flagged / accepted).
The mission per Seppo 2026-12-28: use the jam as a means to test new features, find bugs, fix
them, observe how swarm agents use memory etc., read all logs, filter them, write down ideas.

## G0 provisioning day (2026-12-28)

### Fixed in code this session

1. **Broker socket locked supervisors out of agent wires** (`AgentSessionRuntime.cpp`). The
   daemon hardcoded private modes: runtime dir 0700, socket 0600 — right for single-user
   desktops, wrong when agents wear real accounts and their overseer must watch live. Added
   opt-in `SWEAGENT_BROKER_GROUP_ACCESS=1` (dir 0770, socket 0660); default unchanged/private.
   Verified both directions live: private default blocks even traversal; shared mode lets the
   supervisor account connect. Demo Tests 55/56 green after the change.

2. **fchown-on-fd silently no-ops on pre-listen AF_UNIX sockets** (kernel quirk, measured).
   The group-alignment fix first used `fchown(fd, -1, gid)` — returned success, left the inode
   group untouched, twice, including a pure-Python reproduction. By-path `chown()` applies
   correctly. Code now uses by-path chown with a comment recording the measurement. This one
   would have haunted anyone debugging "why didn't my chown work".

3. **git dubious-ownership guard vs shared bare origins**: agents cloning from a bare repo
   owned by a different agent account abort with "detected dubious ownership". Standard fix
   applied at provisioning: per-account `safe.directory` exceptions (exact path + wildcard).

### Provisioning-script fixes (script-level, same day)

4. Gentoo `usermod` takes one login per invocation (multi-user form prints usage and fails).
5. Controller can't unzip into a group-owned dir it isn't member of → stage via mktemp +
   `install -g swarm-coders -m 640` for the Kickstarts.
6. Supervisor account (sblo) must join swarm groups too — "treated like other people" cuts
   both ways; without it the overseer cannot traverse agent-owned runtime dirs at all.
7. Log-append into an old agent-owned log file fails for the controller → rotate log filenames
   per launch (`daemon.<epoch>.log`), which also suits the read-every-log mission better.
8. Process-matching traps while operating daemons: `pkill -f <pattern>` matched the operator's
   own shell command line twice (self-kill mid-run), and `pkill -x` truncates comm at 15 chars
   ("SweAgentBrokerHost" is 17). Safe pattern that emerged: anchored `^/full/path/binary`.

### Known friction carried forward (not yet fixed, not blocking)

9. Empty-bare-repo clone prints git's "cloned an empty repository" warning to every agent —
   cosmetic; the first commit (G1 handbook) makes it vanish. Could be silenced in provisioning.
10. U++ ConfigFile()/home resolution ignores $HOME (passwd entry decides) — already known from
    task 9; matters if we ever want agents to share one catalog under different homes.

## G1 culture-first day (2026-12-28)

First real agent work: alpha authored HANDBOOK.md, beta CODE_OF_CONDUCT.md, gamma reviewed both
(surgical edits to each), then wrote PREDICTIONS.md at three horizons. Origin history now five
commits across three authors; docs embody the rulings verbatim ("rank buys perspective, not
authority over others' work").

Telemetry per agent (from `<clone>/.sweagent/sessions/*.json`):

| run | gens | tokens | tools |
|-----|------|--------|-------|
| alpha handbook | 5 | 23.4k | file_write×1, shell×3 |
| beta conduct (attempt 1) | 5 | 22.2k | file_write×1, shell×3 |
| beta conduct (parallel rerun) | 4 | 17.9k | file_read×1, shell×3 — **read-only** |
| gamma review+plan | 12 | 97.4k | file_edit×3, file_write×1, shell×7, todo_write×2, file_read×2 |

Findings from this round:

9. **API-key fallback resolves per passwd-home**: the CLI looks for `<home>/openrouter-apikey.txt`
   when settings.yaml has an empty api_key. Agent accounts therefore need their own staged copy
   (done, owner-only 600). Provisioning-script gap — fold the staging in.
10. **Session catalogs pollute working trees**: `.sweagent/sessions/` lands in CWD-relative form
    inside every clone. Beta noticed unprompted, left them untracked, and correctly assigned
    `.gitignore` ownership to alpha (handbook/build side). Improvement candidate: bootstrap a
    .gitignore at clone time OR let agents decide — leaning toward letting them decide, since the
    decision itself is culture-building. Logged as idea, not action.
11. **Parallel-agent idempotency worked by accident**: two beta instances raced one clone; the
    loser read the remote state, reasoned that re-committing would be an empty-diff no-op, and
    stood down with an explicit note. Git index locks plus the model's own end-state checking
    prevented corruption. Worth deliberately reproducing in G2 rather than avoiding.
12. **Memory tool usage: zero.** No agent called memory_save/search at all — clean isolation from
    Seppo's Plans scopes (also enforced structurally: no write access), but nothing yet builds
    team memory either. Decision needed before G2: prompt-shape agents to record durable findings,
    or keep jam memory repo-local only? Repo-local seems right for a jam; note it and move on.
13. **Cost accounting shows zeros**: price_input/output_per_million default 0, so cost columns are
    empty while token counts are real. Fill prices (or a fixed estimator) when numbers feed the
    budget report; token totals above are the usable currency for now.
14. Gamma spontaneously used `todo_write`×2 to structure its own review — the planning role shaped
    its tool behavior without being told. Small evidence that rank-prompting changes agent shape.

## Observability upgrade (2026-12-28, mid-G2, on Seppo's request)

New unified signal paths so "what's happening" is one filtered stream instead of scattered files:

1. **git post-receive hook** on origin/jam.git → `logs/pushes.jsonl` (author/ref/SHA per push).
2. **swarm-jam-events.py** (`uppsrc/SweAgentBrokerHost/`) merges four sources into
   `logs/events.jsonl` with a cursor (incremental, rerunnable): session catalogs from every
   agent clone (gens/tokens/tool-histogram), shared-Plans memory record changes (claims/status —
   the cross-agent signals), plus board journal + swarm mailbox tails once agents start writing
   them. Read side filters: `show --tail N --kind K --agent A --since E`.
3. **Already available, unused yet**: the broker's `subscribe <ids|all>` NDJSON channel streams
   live transcript/approval/usage events — but only for DAEMON-hosted sessions. One-shot CLI runs
   are embedded, so their catalogs are the source until we move agent work onto daemons+TUIs
   (natural for G3/G4, and the ManagerApp realtime monitor lane consumes this same feed).

Mid-G2 evidence the streams catch immediately: **finding #12 overturned** — with SWEAGENT_PLANS_ROOT
shared, agents DID use memory: beta saved "beta-claim-verify-harness", alpha ran memory_search and
found it. Cross-agent claim coordination via shared Plans root works unassisted. And both G2
sessions show 39 gens (~630k / ~495k tokens) despite max_steps=20 settings — either the cap isn't
enforced in one-shot flows or the agents loop productively; needs verification as finding #15.

### Observation plan going forward

- Read every `logs/<agent>/daemon.*.log` after each agent work phase; grep FAILED/TODO/refusals.
- Watch memory-tool usage in transcripts (session catalogs under runtime/<agent>/): are agents
  saving/recalling Plans records unprompted, or does the system prompt need strengthening?
- Track board_consults/deferrals and mail delivery outcomes per run into
  docs/swarm-o3-telemetry-report style numbers (aggregator exists).
- Improvement ideas get implemented when they are small and testable; bigger ones become
  flagged follow-ups in the tracker.