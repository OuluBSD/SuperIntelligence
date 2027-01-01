# Zone Fleet — Shared Workspaces and Unix-User Agents

Status 2027-01-01: three pilot boxes live and inter-syncing. This document is the
fleet-wide reference; each box keeps its own operational detail in
`/srv/zone/README.md` (traps observed there are recorded beside the facts).

## Vision

Seppo's union notes (`sweagent-union.txt`, 2026-12-31) define the target: several
LAN machines, each hosting several unix users who act as autonomous worker-agents
("employees") running SweAgentTui seats, sharing one managed workspace per machine
a **zone**. Pillars:

- Model a real workplace, not one operator doing everything — work splits across
  unix accounts with their own homes, credentials and seats.
- Minimize disk usage — no per-user repo clones, no per-user U++ build cache;
  clones, builder binaries and the technical-output cache are shared once per zone.
- A scheduler serializes overlapping builds so workers never collide.
- Zones survive reboots and resume unprompted; zones talk to each other so a push
  anywhere propagates to every machine.

## The pilots

| Box | Hostname | OS | Workers (uid) | Queue variant | Autostart |
|---|---|---|---|---|---|
| 192.168.1.57 | macmini-gentoo | Gentoo | emily (1004), amelia (1005) | flock(1) | systemd `zone-pilot.service` |
| 192.168.1.105 | mediacenter-gentoo | Gentoo | ada (1002), alice (1002→renamed) | flock(1) | systemd `zone-pilot.service` |
| 192.168.1.106 | tykki-bsd | FreeBSD 15.2 | grace (1002), edith (1003) | heartbeat/mtime | rc.d `zone_pilot` |

`sblo` is the operator on every box: builds his own trees outside the queue,
drives seats through `sudo -u <worker> tmux ...`, and owns fleet process
lifecycle (missions must never kill or respawn operator-owned sessions).
Worker names are British/American women, distinct per machine. `zone` is group
**gid 2001** everywhere and the workers' PRIMARY group.

## Zone layout (identical shape on all three boxes)

```
/srv/zone/OuluBSD/{SuperIntelligence,UppBuilder,BazaarCore[,UppOverlay]}   clones
/srv/zone/OuluBSD/BazaarCore/staged                     foundation assembly (untracked derived artifact)
/srv/zone/OuluBSD/bin/{uppbuilder,umk,uppb}             queue shim, shared umk, profile wrapper
/srv/zone/OuluBSD/UppOverlay/profiles/base/make.conf    OUTPUT_CACHE=/srv/zone/cache/upp.out
/srv/zone/cache/upp.out                                 shared U++ technical-output cache
/srv/zone/{run,log,state}                               lock/journal dir, journals, state marker
/srv/zone/conf/autostart/<user>.sh                      per-seat start hooks
/srv/zone/bin/zonectl                                   {status|start|stop|enable|disable}
/srv/zone/bin/zonsync                                    inter-zone sync (see below)
```

Shared roots are `setgid root:zone 2775`; `run`/`log` carry default group ACLs;
`/etc/profile.d/zz-zone-queue.sh` sets `umask 002` for zone members only, so
worker artifacts stay group-writable. Worker homes hold symlinks
(`~/OuluBSD`, `~/cache-zone`) instead of real copies.

### Clone remotes

Each zone clone has two remotes: `origin` = the operator's local tree
(`/home/sblo/OuluBSD/...`, seeding/pull source) and `github` = the upstream
(`git@github.com:OuluBSD/<repo>.git`). Automation refers to the remote by name
`github` — there is no remote called `upstream`.

### Shared-repo rule

Every zone clone carries `core.sharedRepository=group` plus group-writable
`.git` trees (`chmod -R g+rwX`). Without it, loose-object prefix dirs created by
one user block another user's commits with "insufficient permission for adding
an object" — observed live 2027-01-01 when an operator-side staging test created
`.git/objects/d7` owner-only and broke subsequent worker commits. Apply the same
two measures to any new clone. Every user who operates on a clone also needs a
`safe.directory` entry for it.

On FreeBSD boxes (106) the clones additionally carry `core.fileMode=false`:
copy-seeding onto BSD drops exec bits, which alone dirtied 24 mode-only files
(755→644, identical blobs) and blocked zonsync indefinitely. Accepted tradeoff:
accidental `chmod -x` goes unnoticed there too.

## Build chain

- Shared UppOverlay at `/srv/zone/OuluBSD/UppOverlay`; base profile pins
  `OUTPUT_CACHE=/srv/zone/cache/upp.out`. All technical outputs land in the one
  cache; worker homes stay clean (aside from a harmless empty `~/.cache/upp.out`
  mkdir by umk).
- Wrapper `/srv/zone/OuluBSD/bin/uppb` execs the zone builder with
  `--profile NativeClang` — explicitness matters because a bare invocation
  historically ignored the profile and silently fell back to `$HOME/.cache`.
  Workers additionally pin `active_profile = NativeClang` in
  `~/.config/uppbuilder/active_profile`, so even a bare `uppbuilder <target>`
  resolves to the zone cache (UppBuilder 339b79f made profile-default the norm).
- System-wide CLANG/GCC build methods live in `/etc/u++/theide/`
  (CollectMethods candidate — no per-user config needed).
- Shared `umk` at `/srv/zone/OuluBSD/bin/umk`, auto-resolved via cwd-parent
  candidates from any repo under `/srv/zone/OuluBSD/*`.
- Stale-binary trap: always check builder binary mtime vs source when behavior
  contradicts code — a shipped ELF predating the shared-cache commits cost two
  debug rounds on 105 before the cause was found.

## Compile queue

One build at a time per zone, journaled to `/srv/zone/log/builds.log`
(user/cwd/args/rc). Injected transparently via PATH: workers get the shim
`/srv/zone/OuluBSD/bin/uppbuilder`; sblo is excluded (his own trees build
uncapped).

- **Linux (57, 105)**: `flock(1)` on `/srv/zone/run/build.lock`.
- **FreeBSD (106)**: heartbeat/mtime protocol — the holder touches the lock
  every 10 s, waiters poll every 3 s and steal past 45 s stale; liveness comes
  from a `/proc/<pid>` check, never `ps`. Reason: tykki-bsd hides other users'
  processes from non-root `ps`, so any pid-liveness check based on ps judges a
  live cross-user holder dead and steals its lock (observed: concurrent cleans
  collided rc=1). Corollary for operators: **always `sudo ps` for a truthful
  process census on 106**.

## Lifecycle and seats

- `zonectl {status|start|stop|enable|disable}` + state marker
  `/srv/zone/state/zone.state`. Enabled units/rc.d scripts restore the zone on
  boot: `zone-pilot.service` (57, 105), `zone_pilot` rc.d script (106). Reboot
  autostart verified on 105 and 106 (2026-12-31); 57 pending its first natural
  restart.
- Per-user hooks `/srv/zone/conf/autostart/<user>.sh` run detached as that user
  on `zonectl start` and idempotently create the `seat` tmux session (plain
  shell window + SweAgentTui window on the zone clone). Seat tmux sockets are
  0600 worker-owned — the operator reaches them via `sudo -u <worker> tmux ...`.
- Stop TERMs/KILLs worker-account processes only, never sblo-owned sessions.
- Fresh-clone chicken-and-egg: `bin/SweAgentTui` does not exist until the first
  build populates the cache, and the seat hook exits silently without it — build
  once as any worker before expecting seats at zone start.

## Session brokers

SweAgentTui seats attach to a per-worker `SweAgentBrokerHost` daemon over
AF_UNIX; the transport runs on Linux and FreeBSD (commit 84083f4 widened the
guards; BSD uses `getpeereid()` for the ownership probe with a cooperative
takeover ladder minus pid-signal escalation). Catalogs are isolated per HOME, so
one worker's daemon never collides with another's. The historical grace-on-106
embedded fallback was the Linux-only spawn guard (traps/open items below), fixed
2027-01-01.

## Inter-zone sync (zonsync)

`/srv/zone/bin/zonsync` (installed identically on all boxes) walks every git
clone under `/srv/zone/OuluBSD/*` and conservatively propagates the GitHub
upstream into the zone:

- fetches the `github` remote's `main`;
- fast-forward merges **only** when the working tree is clean — dirty trees are
  skipped untouched (workers mid-edit are sacred);
- never pushes, never force-updates, logs `DIVERGED` instead of merging;
- journals one line per repo to `/srv/zone/log/sync.log`
  (`OK(up-to-date)` / `SYNCED(old -> new)` / `SKIP(...)` / `FAIL(...)`).

Schedulers: systemd `zone-sync.timer` (oneshot service, `User=sblo`, every 5
min) on 57 and 105; a `*/5` entry in `/etc/crontab` running as sblo on 106.
GitHub is the propagation hub: a push from any box reaches every other zone on
the next tick (proven 2027-01-01 — SI pulled 6da8d95 through this path).

Requirements baked into deployment: the syncing user must be in the `zone`
group (journal writes) and every clone must be group-writable (fetch/merge
writes `.git`), hence the shared-repo rule above.

## Credentials and identity

Per worker home, seeded from the proven 105 set:

- `.sweagent/{settings.yaml,sweagenttui.json}` (yolo mode),
- `openrouter-apikey.txt` — the `${file:~/...}` api_key reference resolves per
  user, so the key file must physically exist in each home or the TUI stalls on
  the vendor-setup wizard,
- `id_ed25519` + `known_hosts` for GitHub-over-SSH (verified `ls-remote` for
  every worker),
- git identity `Seppo Pakonen <seppo.pakonen@gmail.com>` globally — standing
  rule: agents get no GitHub identity of their own; zone commits are attributed
  to Seppo.

## Traps catalogue (fleet-wide unless noted)

1. Root-run `mkdir -p` of worker dot-dirs leaves them root:root — ssh and the
   broker/TUI then fail with EACCES from inside. Always `chown -R <user>:zone`
   after seeding and verify with `ls -ld`.
2. No private groups in the zone-primary layout — `install -g <username>`
   fails; use `-g zone`.
3. FreeBSD account renames: `pw usermod -n` flags are unreliable (silent
   no-ops), and hand-edited `master.passwd` + `cap_mkdb` does NOT refresh the
   hashed `pwd.db`/`spwd.db` pair. Reliable path: `pw userdel` + `pw useradd`
   with identical uid/gid/home/shell.
4. Non-root `ps` on tykki-bsd sees only the caller's processes — misread as
   "brokers dead" more than once. `sudo ps -axo` for truth.
5. procfs must be fstab-mounted on 106 (U++ reads `/proc/<pid>/file`); without
   it every U++ binary aborts on an AMap assertion.
6. `sed -i` needs `''` on BSD; `bootstrap.sh` loses its +x bit on pull; login
   shells on 106 may be tcsh — run remote admin through `bash -s`.
7. Shared clones need `core.sharedRepository=group` + group-writable `.git`
   (see above) and per-user `safe.directory` entries.
8. When two humans-or-agents share a checkout, prefer committing small and
   early; the sync rails skip dirty trees by design, so long-lived dirt blocks
   propagation for everyone.
9. Non-GUI builds on the BSD box need explicit third-party include paths: base
   clang does not search `/usr/local/include`, and UppBuilder injects system
   include flags only into GUI configurations — so a GUI target (TUI) builds
   while its non-GUI sibling dies on `<pcre2.h>` from Core.h. The method files
   must carry `INCLUDE = "/usr/local/include;/usr/local/include/freetype2";`
   and `LIB = "/usr/local/lib";` (semicolon path lists, not `-I` flag strings).
   Note the lookup order: the invoking user's `~/.config/u++/theide/*.bm` wins
   over `/etc/u++/theide/*.bm`, so every effective copy needs the fix; env
   `CPPFLAGS`/`CXXFLAGS` are ignored by the builder. Cache hits can mask the
   defect until a source change forces fresh compiles — diagnose by shimming
   `clang++` on PATH to log argv and diffing flags between a working and a
   failing target. Fixed fleet-side on 106 on 2027-01-01 (Gentoo boxes are
   immune: pcre2 lives in `/usr/include` there).

## Open items (2027-01-01)

- ~~Grace embedded-mode quirk on 106~~ RESOLVED same day (SI 2410f7c): the whole
  broker auto-spawn path in SweAgentTui was guarded `#ifdef PLATFORM_LINUX`, so
  on FreeBSD the TUI never probed nor spawned a daemon and always fell back to
  embedded. Guards widened to `PLATFORM_LINUX || PLATFORM_FREEBSD` (the runtime
  side already compiled for both); all 106 seats attach to auto-spawned daemons
  after the fix.
- 57 reboot-autostart test (unit enabled; pattern inherited from verified
  105/106).
- Deeper pillars still unbuilt: cross-zone communication, mailbox, pre-emptive
  workspace declaration — current sync is pull-only ff-propagation.
- Worker credential spreading (same OpenRouter key in six homes) — Seppo to
  revisit before widening.
