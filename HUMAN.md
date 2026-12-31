# HUMAN.md — building the latest SweAgentTui

Short, copy-paste instructions for a human unix user. Everything below was verified working
on this machine on 2026-12-30.

## 1. Get the latest code

Everything lives directly on `main` (no feature branches):

```sh
cd ~/OuluBSD/SuperIntelligence
git pull --rebase origin main
```

The TUI source is `examples/SweAgentTui/`. The U++ foundation comes from the sibling repo
`../BazaarCore` (its `staged/uppsrc` assembly + `patches/`); you normally do not touch it.

## 2. Build

One command:

```sh
cd ~/OuluBSD/SuperIntelligence
uppbuilder examples/SweAgentTui -m CLANG
```

- Output binary: `bin/SweAgentTui` (a symlink into `~/.cache/upp.out/...`; the real file is
  replaced in place on every successful build).
- Add `-r` for a release-mode build (default is debug).
- "Build succeeded" + an `Entrypoint created:` line means you're done. If it says
  "There were errors", scroll up for the first `error:` line — cascades after the first
  error are noise.
- Full rebuild if something smells stale: `uppbuilder examples/SweAgentTui -m CLANG -c`
  (`-c` = clean). ~4 s per translation unit for the TUI; the whole thing is usually under
  a minute warm.

## 3. Sanity-test before running

Deterministic suites (each exits 0 and prints a PASS line):

```sh
bin/SweAgentTui --test            # the umbrella suite ("deterministic tests passed")
bin/SweAgentTui --test-front-page
bin/SweAgentTui --test-thread-view
bin/SweAgentTui --test-blocks     # plus: commands composer-modes config picker recall
                                   # sessions start-flow tools viewport markdown
```

Warning: there are exactly these `--test-*` names. A typo'd flag does NOT error out — it
falls through to a full TUI launch and hangs waiting for a terminal. Copy names from the
list above; never invent one.

## 4. Run it

```sh
bin/SweAgentTui
```

Normal use needs nothing else: on first run it starts its own embedded session daemon, then
opens the front page (type a prompt, Ctrl-D sends). To attach an instance to a specific
daemon instead (how the swarm lanes run), set:

```sh
SWEAGENT_BROKER_SOCKET=/path/to/agent-runtime/sessions.sock \
SWEAGENT_WORKSPACE=/path/to/workspace \
bin/SweAgentTui
```

Notes worth knowing:

- A fresh instance takes over the broker socket from any older instance automatically —
  you don't need to hunt down processes first.
- Config resolution follows the executable's folder chain, not `$HOME`; running the binary
  from a scratch copy is how you isolate settings/history for experiments.
- Idle CPU is deliberately near-zero now: status/scanner timers only poll while a session is
  actively producing events, and periodic screen dumps are opt-in (`--tui-dump`) since
  2026-12-30. Don't be surprised that nothing ticks when nobody is typing.
- If a long-running instance ever stops accepting keys entirely (frozen last frame), that is
  the known wedge: close it and relaunch — sessions live in the daemon catalog and reappear.

## 5. Committing

Work goes straight to `main`, commit messages in the existing style (`git log --oneline`
shows the shape). Push with `git push origin main` when the increment is verified.