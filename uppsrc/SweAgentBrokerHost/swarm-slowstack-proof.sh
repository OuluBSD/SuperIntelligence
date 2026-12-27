#!/usr/bin/env bash
# Task 10 O1 slow-stack proof: the tmux-monitor shape Seppo ordered first. Two
# worker backends (SweAgentBrokerHost --daemon) are booted BY HAND at the
# conventional catalog locations, each fronted by a generic SweAgentTui in its
# own tmux window over SWEAGENT_BROKER_SOCKET -- then SweAgentSwarm ADOPTS the
# daemons and drives assigned work over the wire. Pass = both assignments
# delivered by the real model with both TUI frontends alive throughout.
#
# Usage: swarm-slowstack-proof.sh [session-name]     (default: swarm-proof)
set -u
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
BIN="$REPO/bin"
SESSION="${1:-swarm-proof}"
ROOT="/tmp/sweagent_slowstack_$$"
WS="$ROOT/workspace"
GOALS="$ROOT/goals.tsv"
RESULT="$ROOT/result.json"

fail() { echo "PROOF FAILED: $*" >&2; exit 1; }
note() { echo "== $*"; }

[ -x "$BIN/SweAgentBrokerHost" ] || fail "build SweAgentBrokerHost first"
[ -x "$BIN/SweAgentTui" ]         || fail "build SweAgentTui first"
[ -x "$BIN/SweAgentSwarm" ]       || fail "build SweAgentSwarm first"
command -v tmux >/dev/null        || fail "tmux is required for the slow-stack proof"

mkdir -p "$WS" "$ROOT/workers/alpha" "$ROOT/workers/beta"
echo "shared checkout fixture" > "$WS/notes.txt"
printf 'alpha\tYou are alpha, a swarm worker. Answer briefly; avoid tool calls unless asked.\n' > "$GOALS"
printf 'beta\tYou are beta, a swarm worker. Answer briefly; avoid tool calls unless asked.\n' >> "$GOALS"

cleanup() {
	tmux kill-session -t "$SESSION" 2>/dev/null || true
	for w in alpha beta; do
		[ -f "$ROOT/workers/$w/daemon.pid" ] && kill "$(cat "$ROOT/workers/$w/daemon.pid")" 2>/dev/null || true
	done
}
trap cleanup EXIT

# A daemon's stdout is block-buffered once redirected, so its READY line proves
# nothing mid-run; readiness is the derived socket answering a raw connect.
socket_ready() { # $1 = socket path
	python3 -c "
import socket, sys
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.settimeout(1)
try:
	s.connect(sys.argv[1])
except OSError:
	sys.exit(1)
" "$1" 2>/dev/null
}

# 1. Boot one daemon per worker at the conventional location; wait for the socket.
for w in alpha beta; do
	"$BIN/SweAgentBrokerHost" "$ROOT/workers/$w/sessions.json" --daemon \
		> "$ROOT/workers/$w/daemon.log" 2>&1 &
	echo $! > "$ROOT/workers/$w/daemon.pid"
done
for w in alpha beta; do
	sock="$ROOT/workers/$w/agent-runtime/sessions.sock"
	deadline=$((SECONDS + 30))
	until socket_ready "$sock"; do
		[ $SECONDS -lt $deadline ] || fail "daemon '$w' never took up $sock (see $ROOT/workers/$w/daemon.log)"
		sleep 0.5
	done
	note "daemon $w ready on $sock"
done

# 2. One generic TUI frontend per daemon, attached over the socket env.
tmux new-session -d -s "$SESSION" -n alpha \
	"SWEAGENT_BROKER_SOCKET=$ROOT/workers/alpha/agent-runtime/sessions.sock $BIN/SweAgentTui"
tmux new-window -t "$SESSION" -n beta \
	"SWEAGENT_BROKER_SOCKET=$ROOT/workers/beta/agent-runtime/sessions.sock $BIN/SweAgentTui"
sleep 4 # let both frontends attach and render
for w in alpha beta; do
	tmux list-panes -t "$SESSION:$w" >/dev/null 2>&1 || fail "tmux window '$w' vanished"
done
note "both TUI frontends alive in session '$SESSION'"

# 3. The swarm driver adopts the hand-booted stack and assigns inline items.
"$BIN/SweAgentSwarm" --transport process --adopt --process-root "$ROOT" \
	--workspace "$WS" --goals "$GOALS" --secs 90 \
	--task "Reply ACK-alpha to the coordinator" \
	--task "Reply ACK-beta to the coordinator" \
	--out "$RESULT"
rc=$?
[ $rc -eq 0 ] || fail "SweAgentSwarm exited $rc (see $RESULT and daemon logs)"

# 4. Verdicts: deliveries accounted, frontends still standing. (Envelope stamping
# itself is unit-proven by Demo Test60; here we assert the wire-level outcomes.)
status=$(sed -n 's/.*"status": *"\([a-z-]*\)".*/\1/p' "$RESULT" | head -1)
[ "$status" = "completed" ] || fail "run did not complete (status='$status'): $(cat "$RESULT")"
delivered=$(grep -c '"delivered": *true' "$RESULT")
[ "$delivered" -ge 2 ] || fail "expected >=2 delivered assignments, got $delivered"
pushes=$(sed -n 's/.*"pushes_sent": *\([0-9]*\).*/\1/p' "$RESULT")
[ "${pushes:-0}" -ge 4 ] || fail "expected >=4 pushes (2 briefs + 2 assignments), got ${pushes:-0}"
for w in alpha beta; do
	tmux list-panes -t "$SESSION:$w" >/dev/null 2>&1 || fail "frontend '$w' died during the run"
done
note "captured pane heads:"
for w in alpha beta; do tmux capture-pane -t "$SESSION:$w" -p | head -6; done
echo "PROOF PASSED: adopted slow stack delivered attributed work to both workers"
echo "artifacts kept under $ROOT"
trap - EXIT