# Swarm Game Jam — agents build an Amiga 500 flight sim together

Status: **APPROVED — Seppo rulings folded in 2026-12-28** (all four questions answered; see
Rulings). Created 2026-12-27 from Seppo's directive: "try big thing and fall back to small
things… a new amiga 500 game in sandbox which is tested in fs-uae… create linux accounts in this
system and they are treated like other people… different ranks and roles… handbook and code of
conduct first."

## Vision

The swarm lane's capstone: real Linux-account-wearing agent colleagues collaboratively write, test
and ship one genuinely playable original game for the Amiga 500 — culture first (handbook + code of
conduct authored by the agents themselves), then mechanics rehearsal on a cheap native target, then
the Amiga build with emulator-verified runs. Everything rides machinery that already shipped:
transports + adopt mode (O1), mailbox/board tools/scheduling/nudges (O2), enforcement fence with
proven collision avoidance (O3). "Large and clunky first" stays true: tmux panes per agent, real
accounts, real git branches, no bespoke orchestration surface invented for this.

## The game: F/A-18 Interceptor-style flight sim

Seppo's Q4 ruling names the concept — a low-budget-pseudo-3D flight simulator in the spirit of
F/A-18 Interceptor, aiming to fix what that game got wrong:

- **Military HUD/panel font** — fixed-width tactical look, drawn from sprites/chars, not fonts-as-assets.
- **High-tension soundtrack**: slow, deep, nerve-causing; audio budget matters more than melody.
- **Pseudo-3D under a tight CPU budget** — our known advantage is hacks: sprites and cheats instead
  of line/polygon rendering (no real 3D pipeline on a 68000 with chip RAM constraints).
- **Fixes to the original's weaknesses**: the loneliness feeling (give the pilot a voice — radio
  chatter, wingman contact, base comms) and the tempo drag (keep tension curves tighter; short
  escalating sorties rather than long flat stretches — "not too bad" tempo acknowledged as a
  tuning target, not a rejection).

The concept doc seeded here is a guardrail, not a cage: agents flesh out mechanics, mission design
and module split during G1/G4 as usual.

## Rulings (Seppo, 2026-12-28)

- **Q1 ROM — resolved.** `/home/sblo/Lataukset/Amiga BIOS.zip` holds Kickstarts 1.2/1.3/2.0/3.0/
  3.1/4.0 (verified by listing, nothing extracted yet). A500 authenticity = **Kickstart 1.2 or
  1.3**. Handling rule: extract only what the runner needs into the sandbox tooling area OUTSIDE
  any repo; the ROM bytes never enter git history and never get published when Seppo clones the
  repo up to GitHub.
- **Q2 GitHub — no GitHub for agents.** Agents work against **local git origins only** (bare repos
  inside the sandbox). Seppo clones and pushes to GitHub himself after the fact. gh wiring, tokens
  and identities drop out of G0 entirely; branch discipline lives locally.
- **Q3 Ranks — light bureaucracy, prediction-horizon hierarchy.** No merge gating and no approval
  bureaucracy: fast progress wins, "if it breaks it can be fixed", and anyone may fix what others
  break. Collision avoidance stays pre-emptive via chat/messageboard; the swarm mostly
  self-organizes. Worries and tensions escalate to superiors, who arbitrate disputes AND own
  planning: a superior predicts the next steps, and **the higher the rank, the further the
  prediction reaches (slower timeframes)** — juniors think in frames, mid-ranks in missions,
  top-rank in release arcs. Rank therefore shapes ASSIGNMENT and PLANNING duties, not permissions.
- **Q4 Concept — fixed:** the flight sim above. Swarm still writes HANDBOOK/CODE_OF_CONDUCT at G1;
  the game concept itself arrives handed-down with these notes as the pitch baseline.

## Fallback ladder (Seppo's directive: try big, degrade deliberately)

| Tier | Target | Test path | Fails when → fallback |
|------|--------|-----------|----------------------|
| S (smoke) | native Linux x86_64 console sim core | direct execution + gdb | never fails; always done as G2 rehearsal |
| M (ship-shape) | m68k Amiga binary (cross-built) | static verification: symbol/disasm checks, ADW/DFX image assembly | cross-toolchain wall on hardened Gentoo |
| B (the big thing) | bootable ADF run in **fs-uae 3.2.35** (in Portage, verified available) with Kickstart 1.2/1.3 from the local zip | headless scripted emulation run + screenshot/pulse evidence captured by tester role | hardened-SELinux confinement bites (ROM sourcing no longer a risk) |

Per Seppo's exact fallback wording: if full-emulator testing proves too hard, the game targets
"amiga500 + wrapper for linux" — the sim core keeps its Amiga structure but gains a native twin
build that runs here under gdb for interactive debugging, while the real m68k artifact stays the
shippable one. Debugging ergonomics never depend on the emulator tier succeeding.

## Milestones

**G0 — Provisioning (supervised, human hands).** Dedicated accounts `swarm-a`, `swarm-b`, …
created with `useradd` and treated exactly like other people on the system (no special daemon
hooks). Groups define capability tiers (`swarm-coders`, `swarm-testers`, `swarm-superiors`);
special access policy = sudo drop-in snippets scoped to those groups only (port install, account
management stays human-only initially). Each agent gets: own tmux window pattern, hermetic scratch
root, and a clone of the jam repo whose origin is a LOCAL bare repo (no GitHub, per Q2). ROMs
extracted once by hand into the sandbox tooling area outside repos (per Q1 rule). SweAgent daemons
attach to each account's sessions broker the same way O1 proved; TUI monitors mirror every pane live.

**G1 — Culture first.** First assignment to the swarm: author `HANDBOOK.md` (roles, escalation
paths for disputes, how the board and mailbox get used, prediction-horizon duties per rank) and
`CODE_OF_CONDUCT.md` (the "break it, fix it" contract explicitly written down). Landed via branch
→ review → merge through the very machinery being exercised, straight into the local origin. This
doubles as the onboarding proof that assigned work, board consults and mail replies all behave
under real use.

**G2 — Small warm-up (S tier).** Trivial-but-complete pipeline exercise: each agent ships a tiny
native program (HUD-glyph or panel-stub candidates), committed, branched, merged without gating.
Proves the collaboration loop end-to-end at near-zero risk before any cross-compilation exists.

**G3 — Amiga target (M tier, then B tier attempted).** Toolchain decision recorded here after a
spike (options: crossdev m68k portage tree entry vs vendored amiga-gcc/DevPam toolchain vs docker
side-step — hardened+SELinux host tilts toward the least-confinement option). Sim skeleton boots
to a clearable screen (pitch attitude + horizon + speed tape = minimum viable frame); tester role
runs the verification harness; B-tier fs-uae run wired as a scripted headless session using
Kickstart 1.2/1.3, evidence captured, ROM path kept outside the repo.

**G4 — The jam.** Agents iterate on the actual sim: proposals land on the board, area claims
coordinate module work (HUD/sound/physics/missions split via contexts), nudges keep stalled workers
moving, disputes escalate to superior ranks per the handbook. Ship = shippable ADF artifact +
source repo + a short post-mortem written by the agents. Publishing to GitHub remains Seppo's act.

## Reuse map (what ships today vs what G-tiers add)

Reuse untouched: IWorkerTransport (process/thread), ContextBoard fencing, swarm_message bus,
board-aware scheduling, supervisor nudges (they now double as superior-to-subordinate concern
channels), observer dual-run harness pattern for acceptance checklists, Demo test approach for
provisioning scripts.
New (small): account/group provisioning script, sudo policy drop-ins, local bare-origin repo
bootstrap, ROM extraction rule for the tooling area, headless fs-uae runner.
Deliberately NOT built: merge-authority tooling (ranks shape planning, not gates — Q3), GitHub
integration (Q2), custom sandbox kernel features, orchestrator GUI, anything ManagerApp-adjacent
(stays task-87/BazaarCore lane per Seppo's earlier ruling).