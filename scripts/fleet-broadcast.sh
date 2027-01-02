#!/usr/bin/env bash
# fleet-broadcast.sh -- sync, rebuild and restart the whole SweAgent fleet.
#
# Phases (--only <phase>, default runs all three per box):
#   sync     pull this repo's main into every box's personal tree, then into
#            each box's zone clone (via its local `origin` -- LAN only, no
#            GitHub push involved). Dirty or diverged trees are skipped, never
#            forced: workers mid-edit are sacred.
#   build    rebuild SweAgentTui + SweAgentBrokerHost. Personal trees build
#            with each box's own builder (-m CLANG); zone clones build through
#            the compile queue as a zone member (shared /srv/zone/cache).
#   restart  zonectl stop/start per box (worker seats only), then cycle
#            sblo's personal daemon from the NEW binary and relay "restart"
#            to his attached seats over the admin control bus (scripts/
#            sweagent-admin); pre-bus seats fall back to tmux /restart keys.
#            Boxes with a RUNNING turn are skipped unless --force -- a daemon
#            TERM mid-turn writes "tool call cancelled before execution".
#
# Source of truth: the checkout on macmini-gentoo (192.168.1.57), which must be
# clean. Usage: scripts/fleet-broadcast.sh [--dry-run] [--force] [--only sync|build|restart]
set -uo pipefail

REPO=/home/sblo/OuluBSD/SuperIntelligence
SRC="sblo@192.168.1.57"
# A git remote needs user@host:/path/to/repo -- a bare host with just a refspec
# is treated as a LOCAL path and dies with "does not appear to be a git
# repository"; that silent SKIP cost a whole broadcast round (2027-01-02).
SRC_REPO="$SRC:$REPO"
BOXES=(192.168.1.57 192.168.1.105 192.168.1.106)
declare -A WORKERS=( [192.168.1.57]="emily amelia" [192.168.1.105]="ada alice" [192.168.1.106]="grace edith" )
DRY=0 FORCE=0 PHASE=all
while [[ $# -gt 0 ]]; do case "$1" in
  --dry-run) DRY=1;; --force) FORCE=1;;
  --only) PHASE="${2:?--only needs a phase}"; shift;;
  *) echo "unknown arg: $1" >&2; exit 2;;
esac; shift; done

say()  { printf '[%(%H:%M:%S)T] %s\n' -1 "$*"; }
warn() { printf '[%(%H:%M:%S)T] WARN %s\n' -1 "$*" >&2; }
# Run a bash program on a box. Script via $2, or via stdin when $2 is omitted
# (login shells there may be tcsh -- always remote bash).
on_box() {
  if [[ $# -ge 2 ]]; then
    printf '%s\n' "$2" | ssh -o BatchMode=yes -o ConnectTimeout=5 "sblo@$1" bash -s
  else
    ssh -o BatchMode=yes -o ConnectTimeout=5 "sblo@$1" bash -s
  fi
}

cd "$REPO" || exit 1
if [[ -n "$(git status --porcelain --untracked-files=no)" ]]; then
  warn "source-of-truth tree has UNCOMMITTED TRACKED changes -- commit first, then broadcast"
  exit 1
fi
REV=$(git rev-parse --short HEAD)
say "broadcasting $REPO @ $REV  (dry=$DRY force=$FORCE phase=$PHASE)"

# Personal-tree builder resolution: repo-built UppBuilder FIRST -- the ~\/bin
# and ~/.local copies have burned us before (stale pillar resolution on 105).
pick_builder() { # $1=box -> prints a builder path or nothing
  on_box "$1" 'for c in "$HOME/OuluBSD/UppBuilder/uppbuilder" "$(command -v uppbuilder 2>/dev/null)"; do
                 [[ -n $c && -x $c ]] && { echo "$c"; break; }
               done'
}

do_sync() { # $1=box
  local BOX=$1
  # The source-of-truth box needs NO personal pull (its tree IS the source) but
  # its ZONE clone still lags behind otherwise -- 57's /srv/zone sat at fa4d0d4
  # while everything else caught up (2027-01-02). Running the same program here
  # makes the personal fetch a self no-op and keeps the zone clone current.
  [[ $BOX == "${SRC#*@}" ]] && say "sync   $BOX: personal is the source itself; refreshing its zone clone"
  if ((DRY)); then say "sync   $BOX (dry: would ff-merge main into personal + zone clones)"; return; fi
  ((DRY)) || say "sync   $BOX"
  on_box "$BOX" <<'EOF'
P=$HOME/OuluBSD/SuperIntelligence
Z=/srv/zone/OuluBSD/SuperIntelligence
# Untracked files never block an ff-merge unless upstream starts tracking the
# same paths (then merge aborts cleanly by itself), so only TRACKED dirtiness
# counts as "sacred" -- runtime dirs like .sweagent/ used to fake-dirty trees.
if [[ -n $(git -C $P status --porcelain --untracked-files=no) ]]; then
  echo "         personal SKIP (dirty tree)"
elif git -C $P fetch sblo@192.168.1.57:/home/sblo/OuluBSD/SuperIntelligence main >/dev/null 2>&1 &&
     git -C $P merge --ff-only FETCH_HEAD >/dev/null 2>&1; then
  echo "         personal -> $(git -C $P rev-parse --short HEAD)"
else
  echo "         personal SKIP (fetch/diverged)"
fi
if [[ ! -e $Z ]]; then
  echo "         zone     SKIP (no clone)"
elif [[ -n $(git -C $Z status --porcelain --untracked-files=no 2>/dev/null) ]]; then
  echo "         zone     SKIP (dirty tree -- workers mid-edit are sacred)"
elif git -C $Z fetch origin main >/dev/null 2>&1 &&
     git -C $Z merge --ff-only origin/main >/dev/null 2>&1; then
  echo "         zone     -> $(git -C $Z rev-parse --short HEAD)"
else
  echo "         zone     SKIP (diverged; zonsync logs will show DIVERGED)"
fi
EOF
}

do_build() { # $1=box
  local BOX=$1 W=${WORKERS[$1]%% *} B
  B=$(pick_builder "$1")
  if [[ -z $B ]]; then
    warn "$BOX: no usable personal builder -- skipping its personal build"
  else
    say "build  $BOX personal ($B)"
    ((DRY)) || on_box "$BOX" "cd \$HOME/OuluBSD/SuperIntelligence && '$B' examples/SweAgentTui -m CLANG && '$B' uppsrc/SweAgentBrokerHost -m CLANG" \
      | sed 's/^/         /' | grep -E "Entrypoint|error|Error" | tail -3
  fi
  say "build  $BOX zone (as $W through the queue shim)"
  ((DRY)) || on_box "$BOX" "sudo -n -u $W bash -lc 'cd /srv/zone/OuluBSD/SuperIntelligence && uppbuilder examples/SweAgentTui && uppbuilder uppsrc/SweAgentBrokerHost'" \
    | sed 's/^/         /' | grep -E "Entrypoint|error|Error" | tail -3
}

busy_of() { # $1=box -> "BUSY n" / "IDLE" / "NO_SOCK"
  on_box "$1" <<'PY' 2>/dev/null || echo NO_SOCK
import socket, json, os
p = os.path.expanduser("~/.config/u++/SweAgentTui/agent-runtime/sessions.sock")
if not os.path.exists(p):
    print("NO_SOCK"); raise SystemExit
s = socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect(p)
s.sendall(b'{"command":"list"}\n')
buf = b""
while not buf.endswith(b"\n"):
    d = s.recv(65536)
    if not d: break
    buf += d
n = sum(1 for x in json.loads(buf).get("sessions", []) if x.get("status") == "running")
print("BUSY %d" % n if n else "IDLE")
PY
}

do_restart() { # $1=box
  local BOX=$1 BUSY WTOTAL=0
  BUSY=$(busy_of "$1")
  # Workers' catalogs are equally sacred: any running turn anywhere on this box
  # holds the whole restart back (zonectl stop would cancel it mid-tool-call).
  for W in ${WORKERS[$1]}; do
    local NB
    NB=$(on_box "$BOX" "sudo -n -u $W python3 - <<'PYW' 2>/dev/null || echo 0
import socket, json, os
p = os.path.expanduser('~/.config/u++/SweAgentTui/agent-runtime/sessions.sock')
if not os.path.exists(p): raise SystemExit
s = socket.socket(socket.AF_UNIX); s.settimeout(5); s.connect(p)
s.sendall(b'{\"command\":\"list\"}\n')
buf = b''
while not buf.endswith(b'\n'):
    d = s.recv(65536)
    if not d: break
    buf += d
print(sum(1 for x in json.loads(buf).get('sessions', []) if x.get('status') == 'running'))
PYW")
    WTOTAL=$((WTOTAL + ${NB:-0}))
  done
  if [[ ${BUSY#BUSY } != "${BUSY}" || $WTOTAL -gt 0 ]] && [[ $FORCE -eq 0 ]]; then
    warn "$BOX: turns running (personal=${BUSY#BUSY }, workers=$WTOTAL) -- restart SKIPPED (re-run with --force when quiet)"
  else
    say "restart $BOX: zone seats via zonectl"
    ((DRY)) || on_box "$BOX" 'sudo -n /srv/zone/bin/zonectl stop && sleep 2 && sudo -n /srv/zone/bin/zonectl start'
    say "restart $BOX: personal daemon + frontends"
    ((DRY)) || on_box "$BOX" <<'EOF'
# Only sblo-owned brokers die here (other users' processes are unreachable
# without sudo anyway); the pattern anchors on HIS home so lane/zone daemons
# with similar names elsewhere can never match.
pkill -f "SweAgentBrokerHost.*/home/sblo/" 2>/dev/null; sleep 1
cd ~/OuluBSD/SuperIntelligence
# setsid is Linux-only -- FreeBSD (106) lacks it and the launch used to die
# silently there ("setsid: command not found", daemon never came back). nohup
# alone survives the ssh hangup; use setsid when present for full detachment.
command -v setsid >/dev/null 2>&1 && DETACH=setsid || DETACH=
$DETACH nohup ./bin/SweAgentBrokerHost "$HOME/.config/u++/SweAgentTui/neutral_agent_sessions.json" \
  --daemon </dev/null >/tmp/broker-cycle.log 2>&1 &
sleep 3   # attached seats re-subscribe within ~2 s of the new daemon binding
# Frontend restart rides the ADMIN CONTROL BUS (Seppo, 2027-01-02): the daemon
# relays {"event":"control","action":"restart"} to every attached seat, which
# re-execs itself in place -- no tmux keystrokes, no confirmation modals. Only
# seats still running a pre-bus binary miss it, so the tmux /restart loop stays
# as a fallback when zero subscribers answered. /restart via tmux: slash popup
# completes on Enter #1, executes on #2, confirmation modal takes Enter #3.
SUBS=$(~/OuluBSD/SuperIntelligence/scripts/sweagent-admin restart 2>/dev/null \
       | sed -n 's/.*to \([0-9][0-9]*\) subscriber.*/\1/p')
if [[ ${SUBS:-0} -ge 1 ]]; then
  echo "         control bus restarted $SUBS seat(s)"
else
  echo "         no seats listening on the bus -- tmux /restart fallback"
  for S in $(tmux list-sessions -F '#{session_name}' 2>/dev/null); do
    for P in $(tmux list-panes -t "$S" -F '#{pane_id}' 2>/dev/null); do
      [[ $(tmux display-message -t "$P" -p '#{pane_current_command}' 2>/dev/null) == SweAgentTui ]] || continue
      tmux send-keys -t "$P" "/restart"; sleep 1
      tmux send-keys -t "$P" Enter;      sleep 2
      tmux send-keys -t "$P" Enter
    done
  done
fi
EOF
  fi
  say "verify $BOX"
  on_box "$BOX" <<'EOF'
P=$HOME/OuluBSD/SuperIntelligence; Z=/srv/zone/OuluBSD/SuperIntelligence
D=$(pgrep -u "$USER" -f "SweAgentBrokerHost.*$HOME" | head -1)
printf '         rev personal=%s zone=%s | tui bin %s | broker %s since %s\n' \
  "$(git -C $P rev-parse --short HEAD 2>/dev/null)" \
  "$(git -C $Z rev-parse --short HEAD 2>/dev/null)" \
  "$(stat -c %y "$P/bin/SweAgentTui" 2>/dev/null | cut -d. -f1)" \
  "${D:-none}" "$(ps -o lstart= -p "${D:-0}" 2>/dev/null | sed 's/  */ /g')"
EOF
}

for BOX in "${BOXES[@]}"; do
  say "===== box $BOX ====="
  case $PHASE in
    all)     do_sync "$BOX"; do_build "$BOX"; do_restart "$BOX";;
    sync)    do_sync "$BOX";;
    build)   do_build "$BOX";;
    restart) do_restart "$BOX";;
    *) warn "unknown phase: $PHASE (skipping all boxes)"; exit 2;;
  esac
done
say "broadcast complete (rev $REV)"