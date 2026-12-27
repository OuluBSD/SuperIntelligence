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

### Observation plan going forward

- Read every `logs/<agent>/daemon.*.log` after each agent work phase; grep FAILED/TODO/refusals.
- Watch memory-tool usage in transcripts (session catalogs under runtime/<agent>/): are agents
  saving/recalling Plans records unprompted, or does the system prompt need strengthening?
- Track board_consults/deferrals and mail delivery outcomes per run into
  docs/swarm-o3-telemetry-report style numbers (aggregator exists).
- Improvement ideas get implemented when they are small and testable; bigger ones become
  flagged follow-ups in the tracker.