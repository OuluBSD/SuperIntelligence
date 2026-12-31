# SweAgentMCPHost — U5 external-frontend door (task 15)

Status: FIRST WORKING DOOR, committed 2026-12-29 (SI 2f3875d + hardening increment); LAN token
auth layer shipped 2026-12-30 (R9–R12 of the ratified u5-lan-profile.md). Built on
`uppsrc/MCP` (McpServerCore), delegates every operation to existing surfaces — BazaarCore
Manager's single guarded write path for memory, `AgentSessionRuntime::RequestBroker` for the
mailbox. No business logic duplicated (red line honored; survey candidate A accepted by Seppo
2026-12-29: "go with A, commission the companion pass too").

Ground truth for what this door must satisfy: `~/swarmjam/runtime/shared-plans/channels/
u5-interface-requirements.md` (R1–R8, RATIFIED), `u5-lan-profile.md` (R9–R12, RATIFIED) and
`u5-transport-survey.md` (ACCEPTED header).

## Build & run

```sh
cd ~/OuluBSD/SuperIntelligence
uppbuilder uppsrc/SweAgentMCPHost --bazaarcore ../BazaarCore      # -> bin/SweAgentMCPHost

# TCP mode (default): loopback-only JSON-RPC over newline-delimited messages
bin/SweAgentMCPHost [--port 7327] [--bind IP] [--read-only] [--root DIR]
                    [--tokens FILE] [--allow-unauthenticated]

# stdio mode: same protocol on stdin/stdout — any MCP client that speaks
# newline-delimited JSON-RPC (qwen-code, claude-code, ...) can spawn it directly
bin/SweAgentMCPHost --stdio [--read-only] [--root DIR] [--tokens FILE]
```

- `--root DIR` pins a hermetic Plans root (skips config org-bindings; used by the probes).
  Default resolution is identical to the mgr CLI (`ManagerLoadRoot` + org bindings).
- Binding defaults to **127.0.0.1**. A non-loopback `--bind` is REFUSED at startup unless the
  process runs in token mode (`--tokens`) or carries the explicit `--allow-unauthenticated`
  lab flag (R9/R10 posture is now enforced in code, not just documented).

## LAN token auth (R9–R12, RATIFIED 2026-12-30)

`--tokens FILE` engages token mode. File format (chmod **600** enforced — a group/world-readable
file is refused at startup): one `<token> <identity>` per line; `#` full-line comments and blank
lines allowed; trailing junk after the identity is rejected. Tokens are operator-issued static
per-lane secrets (Seppo Q1); rotation = edit file + restart (no reload watcher in v1).

- **Clients pass the token as `_u5_token`** — either at the top level of the `tools/call` params
  or inside `arguments`. One request turn binds the thread-local lane identity; it never leaks
  into the next request.
- **Mutating tools** (`memory.save`, `memory.delete`, `mailbox.send`) refuse with coded
  `AUTH_REQUIRED` without one. **Discovery and reads stay open** (R1 cold-start), and
  `host.info` reports `auth_mode: tokens:N-identities` plus an in-band `auth_note`.
- **Author stamps derive from the token** (`lane:<identity>`); a client-supplied `author`
  argument is IGNORED in token mode (R11 provenance under the wire). Local no-token doors keep
  the old door-tag convention.
- **Audit parity** (R12): refusals and failed authentications land in
  `~/swarmjam/logs/u5-audit.jsonl` (`AUTH_REQUIRED_REFUSED`, `AUTH_FAILED` with a truncated
  token hint — never the secret itself) alongside the R7 collector stream.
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

1. **Identity binding: token-bound lanes yes, uid/session-keyed no.** In token mode stamps are
   server-assigned `lane:<identity>` (trustworthy per lane). On local no-token doors the stamp
   defaults to the door tag `SweAgentMCP`; a client-supplied `author` argument is stored but
   flagged `author_verified:false` until uid/session-keyed stamps land.
2. **Mailbox v1 = send + list.** The broker exposes no inbox-read verb today; received
   messages ride the recipient's transcript. Board claims/task queues stay deferred per Q2.
3. **No transport encryption.** Plaintext JSON-RPC on a trusted swarm LAN is ratified for v1
   (Seppo Q2); anything beyond the swarm subnet forces a transport-security decision first.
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
- Token-mode probe: **17/17** (`/tmp/u5-host-tokenmode.py` — R10 startup bind guard, token-file
  permission gate, open discovery/reads in token mode, AUTH_REQUIRED on mutations, bad-token
  AUTH_FAILED audit, valid-token save with server-assigned `lane:<identity>` stamp overriding a
  forged client author, per-lane identity separation, mailbox auth gate). Audit stream verified
  to APPEND (FileAppend; an early FileOut truncation bug was caught and fixed here).

Copy both probe scripts into `tests/` as a permanent check target when Seppo wants them in
CI-shaped form; they currently live in /tmp by choice (hermetic roots under /tmp).

## Naming note

SweAgent's stdio subprocess MCP client was renamed `McpClient` → `McpProcessClient` in the
same increment (hard collision with McpServerCore's connection struct; the new name describes
what it is: spawns and talks to an external command).