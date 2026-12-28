#!/usr/bin/env bash
# Task 14 G0/G1: boot one SweAgentBrokerHost daemon per agent account, in shared-group
# mode so supervisor monitoring (TUI attach, log reads, socket probes) works without
# root. Logs rotate per launch under the sandbox logs tree -- keep them all; the
# observation mission reads every one. Run from Seppo's account (wheel sudo).
set -eu
JAM_ROOT="/home/sblo/swarmjam"
# G2 finding: this dead assignment killed the script under `set -u`; keep only the override.
BIN="${SWEAGENT_BROKER_HOST:-$HOME/OuluBSD/SuperIntelligence/bin/SweAgentBrokerHost}"

for a in swarm-alpha swarm-beta swarm-gamma; do
	# Each daemon writes its catalog + socket into that agent's own runtime dir;
	# SWEAGENT_BROKER_GROUP_ACCESS=1 makes the wire group-readable for supervision.
	# G3 finding F5: without SWEAGENT_PLANS_ROOT the daemon-hosted sessions silently use
	# <passwd-home>/Plans as the memory store -- cross-agent coordination breaks invisibly.
	# The log redirect lives INSIDE the sudo'd shell: the logs tree is agent-owned setgid
	# (27750), so a redirect written by Seppo's account dies with EACCES ("Lupa evätty")
	# and the whole script exits before starting anyone (found 2026-12-28 night).
	sudo -u "$a" sh -c "SWEAGENT_BROKER_GROUP_ACCESS=1 SWEAGENT_PLANS_ROOT='$JAM_ROOT/runtime/shared-plans' nohup '$BIN' '$JAM_ROOT/runtime/$a/sessions.json' --daemon >> '$JAM_ROOT/logs/$a/daemon.'\$(date +%s).log 2>&1 &"
	echo "daemon for $a started"
done
sleep 2
for a in swarm-alpha swarm-beta swarm-gamma; do
	sock="$JAM_ROOT/runtime/$a/agent-runtime/sessions.sock"
	if sg swarm-coders -c "test -S $sock"; then
		echo "OK: $a socket present and group-visible"
	else
		echo "MISSING: $a did not create $sock (check $JAM_ROOT/logs/$a/)" >&2
	fi
done