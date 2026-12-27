# Swarm Game Jam — agents build an Amiga 500 game together (design DRAFT)

Status: **DRAFT — awaiting Seppo's answers** (open questions at the bottom). Created 2026-12-27
from Seppo's directive: "try big thing and fall back to small things… a new amiga 500 game in
sandbox which is tested in fs-uae… create linux accounts in this system and they are treated like
other people… different ranks and roles… handbook and code of conduct first."

## Vision

The swarm lane's capstone: real Linux-account-wearing agent colleagues collaboratively write, test
and ship one genuinely playable original game for the Amiga 500 — culture first (handbook + code of
conduct authored by the agents themselves), then mechanics rehearsal on a cheap native target, then
the Amiga build with emulator-verified runs. Everything rides machinery that already shipped:
transports + adopt mode (O1), mailbox/board tools/scheduling/nudges (O2), enforcement fence with
proven collision avoidance (O3). "Large and clunky first" stays true: tmux panes per agent, real
accounts, real git branches, no bespoke orchestration surface invented for this.

## Fallback ladder (Seppo's directive: try big, degrade deliberately)

| Tier | Target | Test path | Fails when → fallback |
|------|--------|-----------|----------------------|
| S (smoke) | native Linux x86_64 console game | direct execution + gdb | never fails; always done as G2 rehearsal |
| M (ship-shape) | m68k Amiga binary (cross-built) | static verification: symbol/disasm checks, ADW/DFX image assembly | cross-toolchain wall on hardened Gentoo |
| B (the big thing) | bootable ADF/DMS run in **fs-uae 3.2.35** (in Portage, verified available) | headless scripted emulation run + screenshot/pulse evidence captured by tester role | Kickstart ROM sourcing (Q1) or hardened-SELinux confinement bites |

Per Seppo's exact fallback wording: if full-emulator testing proves too hard, the game targets
"amiga500 + wrapper for linux" — the game core keeps its Amiga structure but gains a native twin
build that runs here under gdb for interactive debugging, while the real m68k artifact stays the
shippable one. Debugging ergonomics never depend on the emulator tier succeeding.

## Milestones

**G0 — Provisioning (supervised, human hands).** Dedicated accounts `swarm-a`, `swarm-b`, …
created with `useradd` and treated exactly like other people on the system (no special daemon
hooks). Groups define capability tiers (`swarm-coders`, `swarm-testers`, `swarm-maintainers`);
special access policy = sudo drop-in snippets scoped to those groups only (port install, account
management stays human-only initially). Each agent gets: own tmux window pattern, hermetic scratch
root, a clone of the jam repo, and its gh identity per Q2. SweAgent daemons attach to each
account's sessions broker the same way O1 proved; TUI monitors mirror every pane live.

**G1 — Culture first.** First assignment to the swarm: author `HANDBOOK.md` (roles, review flow,
commit/branch conventions, how the board and mailbox get used) and `CODE_OF_CONDUCT.md`. Landed
via branch → review → merge through the very machinery being exercised. This doubles as the
onboarding proof that assigned work, board consults and mail replies all behave under real use.

**G2 — Small warm-up (S tier).** Trivial-but-complete pipeline exercise: each agent ships a tiny
native program (title-screen stub candidates), committed, branched, merged via PR. Proves the
collaboration loop end-to-end at near-zero risk before any cross-compilation exists.

**G3 — Amiga target (M tier, then B tier attempted).** Toolchain decision recorded here after a
spike (options: crossdev m68k portage tree entry vs vendored amiga-gcc/DevPam toolchain vs docker
side-step — hardened+SELinux host tilts toward the least-confinement option). Game skeleton boots
to a clearable screen; tester role runs the verification harness; B-tier fs-uae run wired as a
scripted headless session with captured evidence, once Q1 resolves.

**G4 — The jam.** Agents iterate on the actual game: proposals land on the board, area claims
coordinate module work (graphics/sound/logic split via contexts), ranks gate merge authority per
Q3, nudges keep stalled workers moving. Ship = shippable image artifact + source repo + a short
post-mortem written by the agents.

## Reuse map (what ships today vs what G-tiers add)

Reuse untouched: IWorkerTransport (process/thread), ContextBoard fencing, swarm_message bus,
board-aware scheduling, supervisor nudges, observer dual-run harness pattern for acceptance
checklists, Demo test approach for provisioning scripts.
New (small): account/group provisioning script, sudo policy drop-ins, gh identity wiring,
headless fs-uae runner, rank→merge-authority convention (repo config + CODE_OF_CONDUCT, not code).
Deliberately NOT built: custom sandbox kernel features, orchestrator GUI, anything ManagerApp-
adjacent (stays task-87/BazaarCore lane per Seppo's earlier ruling).

## Open questions for Seppo (blocking approval)

- **Q1 ROM:** Do you have Amiga 500 Kickstart ROMs from your own machines (old Windows data is
  read-only-archived — they might be in there), or should the plan route around copyrighted ROMs
  entirely (e.g. demoscene homebrew that self-loads, or staying M-tier with static verification)?
- **Q2 GitHub identities:** separate gh accounts/tokens per agent (true "treated like other
  people"), or one shared repo with Co-authored-by trailers? Tokens change what G0 provisions.
- **Q3 Ranks:** do ranks gate merges (maintainer-only merge) or is everyone self-merging with
  reviewer sign-off recorded? Affects whether G4 needs any tooling at all.
- **Q4 Scope ask:** should the swarm itself propose the game concept at G1 (culture-first pitch
  document voted on by agents), or do we hand them a genre guardrail ("something small and
  charming, one screen at a time")?