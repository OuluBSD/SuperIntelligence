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

## G2 native-smoke day (2026-12-28)

15. **RESOLVED — max_steps cap silently ignored after config load** (`Agent.cpp`). The jam runs
    showed 39-40 generations despite `max_steps: 20` in every agent's settings.yaml. Root cause
    traced end-to-end: `SweAgentCli` constructs `Agent agent(40)` (ctor sets BOTH the loop-bound
    member AND `config.max_steps`); `AuthStore::LoadSettings` then does `config = sc.agent`,
    replacing config wholesale with the YAML's 20 — but the while-loop bound reads the **member**,
    which stayed at 40. Exactly double the configured cap; beta terminated on "Max steps reached"
    at gen 40, confirming the wall existed, just at the wrong height. Same divergence would affect
    any daemon-hosted agent whose runtime rewrites `config.max_steps` post-construction. Fix:
    ExecuteTask resolves `step_limit = config.max_steps > 0 ? config.max_steps : member` — config
    wins, ctor value stays as fallback; all existing constructions (demo Tests, TeamRunner,
    AgentSessionRuntime) keep identical behavior since they write both fields together. Binary
    rebuild deferred until alpha's run exited (relinking a mapped shared lib under a live process
    risks SIGBUS). Verification: next one-shot must stop at 20 gens.

16. **Cross-agent verification raced past a self-imposed deferral.** Beta's shared-Plans claim
    record explicitly said "Verification of alpha pieces deferred to gamma round, as assigned" —
    then beta pulled alpha's `feature/hud-stub`, built it in `/tmp/hud-smoke` and ran
    `scripts/verify.sh` green against hud goldens anyway, mid-round. The break-it-fix-it culture
    did its job unassisted, but the claim record was never updated when plans changed, so any
    reader of shared memory gets a STALE picture. Improvement candidate: when an agent changes
    course, update (or retire) its claim record — memory_save already supports overwrite-by-name;
    the system prompt could say "your claims are other agents' map; correct them when you move".

17. **Both G2 runs completed their artifacts long before the wall — then kept polishing until
    forced to stop.** Beta's harness passed its own goldens around gen ~25 yet spent 15 more
    generations re-checking; combined burn ≈1.15M tokens across the two runs with price fields at
    zero (finding #13) so the budget report shows nothing. Two levers: assignment text needs an
    explicit stop rule ("once X is committed+pushed, reply with the summary and call no further
    tools"), and real prices (or a token-price estimator) should land in settings so overrun is
    visible in reports, not only in catalogs.

18b. **Group memberships don't reach already-running sessions.** `usermod -aG` updates the passwd
    DB, but every process tree started before it (including the supervisor's own agent session!)
    keeps the old group set — the events collector suddenly hit PermissionError on the group-owned
    logs dir even though `id sblo` shows all three swarm groups. Workaround used: wrap commands in
    `sg swarm-coders -c ...`. Provisioning note: after adding memberships, either restart the
    supervising session or always operate through sg/newgrp.

18. **First-ref-wins umask trap locked beta out of the shared origin** (provisioning bug, FIXED).
    Beta finished its harness (verify.sh green vs hud goldens) but every push died with
    "cannot lock ref 'refs/heads/feature/verify-harness': Unable to create ...". Cause: alpha's
    earlier push had created `refs/heads/feature/` with umask 0755 (no group-write), so no other
    account could create sibling refs — and `refs/heads` itself lacked g+w too, blocking even
    main updates from beta. Compounding effect with #15/#17: the un-capped loop let beta retry
    the structurally-impossible push across dozens of generations. Fix applied live:
    `core.sharedRepository=group` + `chmod -R g+rwX` + setgid on all dirs under origin; beta's
    dry-run push then succeeded. Folded into swarm-jam-g0-provision.sh (idempotent heal block).
    Beta's stranded commit will be pushed by beta itself in a recovery one-shot — agency kept,
    and the post-receive hook gets its first real fire.

19. **One-shot agents can wedge forever on a runaway shell call** (`Agent.cpp`, FIXED). Alpha
    finished its deliverable (pushed d71db91, wrote the completion report) but appended one more
    shell call running `./bin/hud` — an ANIMATING demo ("runs until Ctrl-C"). Direct-Agent path
    assigned `shell->timeout_seconds = config.tool_timeout_secs` raw; with settings' 0 meaning
    "no timeout" the session sat deadlocked in nanosleep while hud looped. The daemon/TeamRunner
    paths already normalize to a 45s fallback (`max(1, >0?:45)`); only the CLI one-shot path
    lacked it — same post-construction-divergence family as #15. Both Agent.cpp sites now apply
    the house 45s default. Unblocked live by sending the human-equivalent SIGINT to the child.
    Culture-side note: alpha's own Makefile had a `make test` 5-frame smoke it never used —
    agents should prefer bounded modes when demoing their own binaries.

20. **Project-scope memory silently downgrades in unregistered workspaces.** Gamma's first
    memory_save aimed at project scope and got "the workspace does not resolve to a registered
    project", falling back to personal — coordination still works (shared Plans root puts
    personal records where everyone can search them) but the claim map has no per-project walls.
    Improvement idea (flagged, not done): register the jam repo/clone as a project in the Plans
    store so agents' claims scope per-repo automatically; or soften the tool message to say
    "falling back to personal" instead of making the agent guess.

21. **Two agents independently wedged on the same infinite demo (#19 family), proven fixed after
    rebuild.** Gamma, an hour into its review, ran alpha's `./bin/hud` bare -- the animating
    binary again -- and sat deadlocked ~90 minutes until the supervisor spotted `SweAgentCli ->
    bash -> hud` in the process tree and sent the human-equivalent SIGINT. It resumed, then ran
    the SAME bare command again. Lesson for the fleet: bounded runs only (`-n N`, `timeout 10`)
    -- now written into every continuation brief. Rebuilt the CLI with both Agent.cpp fixes and
    proved them functionally with a throwaway settings override (SWEAGENT_SETTINGS, max_steps: 2,
    tool_timeout_secs: 2): two `sleep 8` calls each returned "timed out after 2 seconds" and the
    loop stopped at exactly step 2 -- total wall 5.7s where the old binary would have hung
    forever under a 40-step wall. Gamma's step budget raised 20->30 for the review round (house
    infrastructure decision: integration legitimately needs more steps than authoring; logged here
    because it edits an agent-owned settings file). All three daemons restarted onto the new
    binaries; swarm-jam-start-daemons.sh itself carried a `set -u` landmine (dead REPO_DIR
    assignment killed it before spawning anything) -- removed.

22. **Wall-before-publish is systematic, not accidental.** Beta AND gamma both finished their
    substantive artifact (beta: harness verified green; gamma: full integration merged locally,
    verify 2/2, harness fix published on g2-int) and then burned every remaining generation on
    polish/re-checks until the step wall killed them ONE STEP BEFORE pushing. Two recovery
    one-shots (6 and ~10 gens) published the stranded work. The rule now written into every
    brief: PUBLISH FIRST -- push completed work before any further verification or polish, then
    polish freely with whatever steps remain. With bounded runs and stop rules this class should
    disappear; until then, recovery rounds are cheap insurance (~23k tokens each).

23. **The first-writer umask trap recurs in EVERY shared-writable location** -- generalized from
    #18. Same root cause hit three subsystems in one evening: git refs (alpha's feature dir locked
    beta out), the shared Plans root (beta-owned user-memory dir rejected gamma's claim writes),
    and the push event log (beta-created pushes.jsonl had no g+w, so gamma's main/g2-int pushes
    fired the hook but died silently on append -- observable only because a manual probe reproduced
    'Lupa evätty'). All healed live with group-write + setgid. Provisioning takeaway: after ANY
    first real write by one agent, re-run the perms heal block; better, make the post-receive hook
    append-tolerant (or per-pusher files) so observability never depends on who wrote first.
    Data gap consequence: gamma's two G2 pushes are missing from pushes.jsonl history.

## G2 outcome (2026-12-28, phase closed)

Origin final state: main 5784120 (gamma's integrate merge of hud-stub + verify-harness via
g2-int, plus near-horizon PREDICTIONS scorecard), feature branches d71db91 / 24f9420 / 1435667
all live. Verify stands 2/2 green natively (sortie_stub + hud goldens). Gamma's honest scorecard:
process predictions right in kind ("wrong ordering, right kinds" -- Makefile collision broke
first exactly as predicted) but wrong on ordering; its biggest miss came from tooling friction,
not engine tech -- the same lesson this mission exists to harvest.

Telemetry (gens / total tokens):

| run | gens | tokens | note |
|-----|------|--------|------|
| alpha G2 hud-stub | 40 | 787k | wedged once on bare ./bin/hud (#19), SIGINT-unblocked |
| beta G2 harness | 40 | 514k | stranded branch via #18 push wall |
| beta recovery | 6 | 23k | pushed + refreshed claim, stopped clean |
| gamma review attempt 1 | 32* | 432k* | *terminated by supervisor at wedge #2 |
| gamma review continuation | 30 | 419k | integration done, died pre-push (#22) |
| gamma final-step recovery | ~10 | ~small | pushed everything, scored predictions |

G1 baseline for comparison: 5 gens / 23k (alpha docs), 12 / 97k (gamma review+plan). Real code
work costs an order of magnitude more than docs work under the old unbounded-loop settings; with
the fixed caps (#15) and stop rules these numbers should compress hard in G3 -- treat the next
phase's telemetry as the A/B proof.

### Observation plan going forward

- Read every `logs/<agent>/daemon.*.log` after each agent work phase; grep FAILED/TODO/refusals.
- Watch memory-tool usage in transcripts (session catalogs under runtime/<agent>/): are agents
  saving/recalling Plans records unprompted, or does the system prompt need strengthening?
- Track board_consults/deferrals and mail delivery outcomes per run into
  docs/swarm-o3-telemetry-report style numbers (aggregator exists).
- Improvement ideas get implemented when they are small and testable; bigger ones become
  flagged follow-ups in the tracker.