# SweAgentMCPHost — U5 external-frontend door (task 15)

Status: FIRST WORKING DOOR, committed 2026-12-29 (SI 2f3875d + hardening increment). Built on
`uppsrc/MCP` (McpServerCore), delegates every operation to existing surfaces — BazaarCore
Manager's single guarded write path for memory, `AgentSessionRuntime::RequestBroker` for the
mailbox. No business logic duplicated (red line honored; survey candidate A accepted by Seppo
2026-12-29: "go with A, commission the companion pass too").

Ground truth for what this door must satisfy: `~/swarmjam/runtime/shared-plans/channels/
u5-interface-requirements.md` (R1–R8, RATIFIED) and `u5-transport-survey.md` (ACCEPTED header).

## Build & run

```sh
cd ~/OuluBSD/SuperIntelligence
uppbuilder uppsrc/SweAgentMCPHost --bazaarcore ../BazaarCore      # -> bin/SweAgentMCPHost

# TCP mode (default): loopback-only JSON-RPC over newline-delimited messages
bin/SweAgentMCPHost [--port 7327] [--bind IP] [--read-only] [--root DIR]

# stdio mode: same protocol on stdin/stdout — any MCP client that speaks
# newline-delimited JSON-RPC (qwen-code, claude-code, ...) can spawn it directly
bin/SweAgentMCPHost --stdio [--read-only] [--root DIR]
```

- `--root DIR` pins a hermetic Plans root (skips config org-bindings; used by the probes).
  Default resolution is identical to the mgr CLI (`ManagerLoadRoot` + org bindings).
- Binding defaults to **127.0.0.1**. `--bind 0.0.0.0` opts in to all interfaces with a loud
  stderr warning — the surface is unauthenticated, so treat that as a firewall decision, not
  a convenience flag. (The old McpServerCore default was INADDR_ANY; the host changed the
  posture, the core kept backward compatibility.)
- Port default 7327 sits beside the IDE MCP core's 7326; distinct process, distinct door.
  Process lifecycle is operator-owned like every other swarm process (standing rule).

## qwen-code registration (stdio)

```jsonc
// ~/.qwen/settings.json (or project .qwen settings) — mcpServers entry shape:
{
  "mcpServers": {
    "swarm-u5": {
      "command": "/home/sblo/OuluBSD/SuperIntelligence/bin/SweAgentMCPHost",
      "args": ["--stdio"]          // add "--read-only" or "--root ..." as needed
    }
  }
}
```

Discovery needs no briefing: `tools/list` returns the inventory with descriptions and input
schemas; `host.info` states store root, org bindings, declared mode, and the identity-binding
caveat in-band. That satisfies R1 cold-start.

## Tools

| Tool | Guarded? | Notes |
|------|----------|-------|
| `host.info` | – | self-description incl. provenance caveat (R1/R2 transparency) |
| `memory.list` | read | always reports `root`, `scope_exists`, `empty` |
| `memory.get` | read | missing record = `found:false` against a stated root (honest empty) |
| `memory.topics` | read | pure listing; never touches the record (post-e8040aa semantics) |
| `memory.search` | read | optional topic filter; `empty:true` when zero hits |
| `memory.save` | **guarded** | interval/penalty/questionnaire enforced identically to mgr/SweAgentTui doors |
| `memory.delete` | unguarded | by design (fast antidote); git history is the audit trail |
| `mailbox.send` | broker-side | stamped send via RequestBroker; approval-gated delivery surfaces `waiting_for_approval` |
| `mailbox.list` | – | session catalog of a lane broker |

Failure taxonomy (R5) — every refusal is a structured payload with a stable `code`:
`BAD_ARGS`, `SCOPE_NOT_FOUND`, `RECORD_NOT_FOUND`, `QUESTIONS_REQUIRED` (carries the questions
verbatim + retry-with-`answers[]` instruction — relay-as-data, no stdin blocking ever),
`GUARD_WAIT`, `GUARD_PENALTY` (with `wait_secs`), `WRITE_REFUSED`, `MISSING_SENDER`,
`BROKER_ERROR`, `READ_ONLY_DECLINED` (R8), `UNKNOWN_TOOL`, `INTERNAL_ERROR`.
Tool results arrive both as MCP `content[0].text` (JSON) and `structuredContent` — pick either.

## Known limits (deliberate, documented in-band too)

1. **Identity binding NOT implemented.** Author stamp defaults to the door tag `SweAgentMCP`;
   a client-supplied `author` argument is stored but flagged `author_verified:false` in every
   response until uid/session-keyed stamps land (prerequisite flagged in the survey, not yet
   commissioned by Seppo).
2. **Mailbox v1 = send + list.** The broker exposes no inbox-read verb today; received
   messages ride the recipient's transcript. Board claims/task queues stay deferred per Q2.
3. **No auth on the wire.** Loopback-only by default compensates; anything wider is Seppo's
   policy call (loopback-only/no-auth question from the survey remains open).
4. Single shared Plans store per process instance; multi-lane frontends point at one instance
   per store root.

## Verification status

- Cold acceptance-trio smoke: **23/23** (`/tmp/u5-host-smoke.py` pattern — enumerate, save
  stamped+topicked note, scoped search incl. honest-empty; full failure taxonomy; dead-broker
  fails coded and fast).
- Hardening probe: **17/17** (`/tmp/u5-host-hardening.py` — seeded protected record:
  QUESTIONS_REQUIRED verbatim relay → wrong-answer GUARD_PENALTY → correct answer (case/space
  tolerant) succeeds; hot interval → GUARD_WAIT; fake AF_UNIX broker exercises the real
  one-line NDJSON envelope both ways; read-only instance refuses mutations while reads work;
  stdio mode serves clean JSON-RPC with zero stdout pollution and silent notifications).
- McpCheck suite 3/3 after the core patch (bind-address parameter + `AdvertisedMethods()`
  virtual + `Handle` now protected for non-TCP transports).

Copy both probe scripts into `tests/` as a permanent check target when Seppo wants them in
CI-shaped form; they currently live in /tmp by choice (hermetic roots under /tmp).

## Naming note

SweAgent's stdio subprocess MCP client was renamed `McpClient` → `McpProcessClient` in the
same increment (hard collision with McpServerCore's connection struct; the new name describes
what it is: spawns and talks to an external command).