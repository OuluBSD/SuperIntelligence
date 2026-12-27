#!/usr/bin/env bash
# Task 10 O3b slow-stack proof: the FULL O2/O3 stack over the real wire. Two
# SweAgentBrokerHost daemons are booted BY HAND with board enforcement ON and a
# shared Plans root, each fronted by a SweAgentTui in tmux -- then SweAgentSwarm
# adopts them and drives two contending work items (same context area) through
# mailbox delivery with supervisor nudges running. The run must complete with
# every worker alive; the board/mailbox telemetry in result.json is MEASURED and
# reported (it feeds the cost-of-safety section of the research writeup), while
# the hard pass/fail conditions stay deterministic.
#
# Usage: swarm-o3-proof.sh [session-name]     (default: swarm-o3)
set -u
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
BIN="$REPO/bin"
SESSION="${1:-swarm-o3}"
ROOT="/tmp/sweagent_o3proof_$$"
WS="$ROOT/workspace"
PLANS="$ROOT/plans"
GOALS="$ROOT/goals.tsv"
RESULT="$ROOT/result.json"

fail() { echo "PROOF FAILED: $*" >&2; exit 1; }
note() { echo "== $*"; }

[ -x "$BIN/SweAgentBrokerHost" ] || fail "build SweAgentBrokerHost first"
[ -x "$BIN/SweAgentTui" ]         || fail "build SweAgentTui first"
[ -x "$BIN/SweAgentSwarm" ]       || fail "build SweAgentSwarm first"
command -v tmux >/dev/null        || fail "tmux is required for the slow-stack proof"

mkdir -p "$WS" "$PLANS" "$ROOT/workers/alpha" "$ROOT/workers/beta"
printf 'alpha\tYou are alpha, a swarm worker. Follow the assigned task exactly; write only what it asks.\n' > "$GOALS"
printf 'beta\tYou are beta, a swarm worker. Follow the assigned task exactly; never retry a denied write.\n' >> "$GOALS"

# Enforcement ON for the whole stack: daemons gate contested writes at the fence,
# the driver's assign loop consults the board before handing out same-area work.
export SWEAGENT_BOARD_ENFORCE=1
export SWEAGENT_PLANS_ROOT="$PLANS"

cleanup() {
	tmux kill-session -t "$SESSION" 2>/dev/null || true
	for w in alpha beta; do
		[ -f "$ROOT/workers/$w/daemon.pid" ] && kill "$(cat "$ROOT/workers/$w/daemon.pid")" 2>/dev/null || true
	done
}
trap cleanup EXIT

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

# 1. Boot one enforcement-on daemon per worker; wait for its derived socket.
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
	note "daemon $w ready on $sock (enforce=1)"
done

# 2. One generic TUI frontend per daemon -- these double as the realtime monitor
# surface for the run (approval traffic shows here live).
tmux new-session -d -s "$SESSION" -n alpha \
	"SWEAGENT_BROKER_SOCKET=$ROOT/workers/alpha/agent-runtime/sessions.sock $BIN/SweAgentTui"
tmux new-window -t "$SESSION" -n beta \
	"SWEAGENT_BROKER_SOCKET=$ROOT/workers/beta/agent-runtime/sessions.sock $BIN/SweAgentTui"
sleep 4
for w in alpha beta; do
	tmux list-panes -t "$SESSION:$w" >/dev/null 2>&1 || fail "tmux window '$w' vanished"
done
note "both TUI frontends alive in session '$SESSION'"

# 3. Drive the adopted stack: mailbox on, nudges every 20s, two items sharing one
# context area (shared-live.md). Alpha's item sorts first (feed order on ties);
# whoever writes second meets either the scheduler deferral or the fence denial --
# both outcomes are measured below, neither fails the proof by itself.
"$BIN/SweAgentSwarm" --transport process --adopt --process-root "$ROOT" \
	--workspace "$WS" --goals "$GOALS" --secs 120 --mailbox --nudge-secs 20 \
	--task "[areas: shared-live.md] Append the line 'ACK-alpha owned this file' to shared-live.md in the workspace using your write tool, then reply done." \
	--task "[areas: shared-live.md] Append the line 'ACK-beta attempted later' to shared-live.md in the workspace using your write tool. If the write is refused or deferred, do NOT retry; reply refused-and-stood-by." \
	--out "$RESULT"
rc=$?
[ $rc -eq 0 ] || fail "SweAgentSwarm exited $rc (see $RESULT and daemon logs)"

# 4. Hard verdicts: completion, deliveries, frontends still standing.
status=$(sed -n 's/.*"status": *"\([a-z-]*\)".*/\1/p' "$RESULT" | head -1)
[ "$status" = "completed" ] || fail "run did not complete (status='$status'): $(cat "$RESULT")"
delivered=$(grep -c '"delivered": *true' "$RESULT")
[ "$delivered" -ge 2 ] || fail "expected >=2 delivered assignments, got $delivered"
for w in alpha beta; do
	tmux list-panes -t "$SESSION:$w" >/dev/null 2>&1 || fail "frontend '$w' died during the run"
done

# 5. Measured telemetry (advisory): board consultation/deferral counts, mailbox
# pushes, wall time. These numbers feed the O3c budget report verbatim.
num() { sed -n "s/.*\"$1\": *\([0-9]*\).*/\1/p" "$RESULT" | head -1; }
note "telemetry: board_consults=$(num board_consults) board_deferrals=$(num board_deferrals) mails_delivered=$(num mails_delivered) pushes_queued=$(num pushes_queued) wall_ms=$(num wall_ms)"
if [ -f "$WS/shared-live.md" ]; then
	note "shared-live.md survived with content:"
	cat "$WS/shared-live.md"
else
	note "shared-live.md was never written (both writers deferred/stood by)"
fi
note "captured pane heads:"
for w in alpha beta; do tmux capture-pane -t "$SESSION:$w" -p | head -8; done
echo "PROOF PASSED: full O2/O3 stack ran over the wire with both workers alive"
echo "artifacts kept under $ROOT"
trap - EXIT