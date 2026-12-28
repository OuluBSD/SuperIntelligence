#!/usr/bin/env bash
# Task 14 G0 provisioning: the agent colleagues get real accounts, treated like other
# people. Idempotent — reruns only fill gaps. Everything lives under one shared sandbox
# root with setgid dirs so agent-created files stay group-accessible for review tooling.
# Rulings baked in: local bare origins ONLY (no GitHub for agents), Kickstart 1.2/1.3
# extracted OUTSIDE any repo into tooling/, per-agent git identities, logs collected
# centrally for the observation mission.
set -eu

JAM_ROOT="/home/sblo/swarmjam"
ROM_ZIP="/home/sblo/Lataukset/Amiga BIOS.zip"
AGENTS=(swarm-alpha swarm-beta swarm-gamma)   # alpha/beta: coders+testers; gamma: superior

say() { echo "== $*"; }

# --- 1. Capability groups (rank = prediction horizon, not permission; see design doc) ---
for g in swarm-coders swarm-testers swarm-superiors; do
	getent group "$g" >/dev/null || { sudo groupadd "$g"; say "group $g created"; }
done

# --- 2. Accounts ---
for a in "${AGENTS[@]}"; do
	id "$a" &>/dev/null || { sudo useradd -m -c "$a (swarm jam worker)" "$a"; say "account $a created"; }
done
# Gentoo's usermod takes one login per invocation.
for a in "${AGENTS[@]}"; do sudo usermod -aG swarm-coders "$a"; done
sudo usermod -aG swarm-testers swarm-beta
sudo usermod -aG swarm-superiors swarm-gamma
# G0 finding #3: "treated like other people" cuts both ways -- the SUPERVISOR account must
# join the same groups or it cannot read agent-owned sockets, catalogs and logs at all.
sudo usermod -aG swarm-coders sblo
sudo usermod -aG swarm-testers sblo
sudo usermod -aG swarm-superiors sblo
say "group memberships refreshed (agents + supervisor oversight)"

# --- 3. Shared sandbox root: setgid so group ownership survives creation ---
sudo mkdir -p "$JAM_ROOT"/{runtime,origin,tooling/roms,logs}
for d in runtime origin tooling logs; do
	sudo chgrp swarm-coders "$JAM_ROOT/$d"
	sudo chmod 2775 "$JAM_ROOT/$d"
done
for a in "${AGENTS[@]}"; do
	sudo mkdir -p "$JAM_ROOT/runtime/$a" "$JAM_ROOT/logs/$a"
	sudo chown "$a:swarm-coders" "$JAM_ROOT/runtime/$a" "$JAM_ROOT/logs/$a"
	sudo chmod 2770 "$JAM_ROOT/runtime/$a" "$JAM_ROOT/logs/$a"
done
say "sandbox root $JAM_ROOT ready (runtime/origin/tooling/logs)"

# --- 3b. Shared Plans tree: supervisor-friction-1 (G3) -- the SwarmJam project dirs were
# created by a single account's tool run and kept 2755 (setgid, NO group-write), so every
# OTHER agent got EACCES on project-scope memory/task writes. Heal whatever exists; also
# pre-create the tree correctly so future bindings never hit the trap.
if [ -d "$JAM_ROOT/runtime/shared-plans" ]; then
	sudo chmod -R g+rwX "$JAM_ROOT/runtime/shared-plans"
	sudo find "$JAM_ROOT/runtime/shared-plans" -type d -exec sudo chmod g+s {} +
	say "shared-plans healed (group-write + setgid throughout)"
else
	sudo install -d -g swarm-coders -m 2775 "$JAM_ROOT/runtime/shared-plans"
	say "shared-plans pre-created group-writable"
fi

# --- 4. Local bare origin per agent design ruling Q2 (NO GitHub for agents) ---
if [ ! -d "$JAM_ROOT/origin/jam.git" ]; then
	sudo -u swarm-alpha git init --bare -b main "$JAM_ROOT/origin/jam.git"
	say "bare origin jam.git initialised by swarm-alpha (first colleague)"
fi
sudo chgrp -R swarm-coders "$JAM_ROOT/origin"
sudo chmod -R g+rwX "$JAM_ROOT/origin"
# G2 finding #18: whoever creates the FIRST refs/heads/<subdir> wins with umask 0755 and
# locks every other account out of sibling refs ("cannot lock ref"). Standard shared-bare
# remedy: core.sharedRepository=group + group-write everywhere + setgid so later subdirs
# inherit the group and write bit. This block also heals repos provisioned before the fix.
sudo -u swarm-alpha git -C "$JAM_ROOT/origin/jam.git" config core.sharedRepository group
sudo chmod -R g+rwX "$JAM_ROOT/origin"
sudo find "$JAM_ROOT/origin" -type d -exec chmod g+s {} +
# G0 finding #1: git's dubious-ownership guard rejects clones from a shared bare origin
# whose owner differs from the cloner. The standard fix for a legitimate shared repo is a
# per-account safe.directory exception (exact path + wildcard so future repos just work).
for a in "${AGENTS[@]}"; do
	sudo -u "$a" git config --global --add safe.directory "$JAM_ROOT/origin/jam.git"
	sudo -u "$a" git config --global --add safe.directory "$JAM_ROOT/origin/*"
done
say "safe.directory exceptions registered for all agents"

# --- 5. Working clones + per-agent git identities ("treated like other people") ---
for a in "${AGENTS[@]}"; do
	home=$(getent passwd "$a" | cut -d: -f6)
	if [ ! -d "$home/jam/.git" ]; then
		sudo -u "$a" git clone "$JAM_ROOT/origin/jam.git" "$home/jam" 2>&1 | sed 's/^/   /' || true
		sudo -u "$a" git -C "$home/jam" config user.name "$a"
		sudo -u "$a" git -C "$home/jam" config user.email "$a@swarmjam.local"
		say "clone + identity ready for $a"
	else
		say "clone already present for $a"
	fi
done

# --- 6. Kickstarts for A500 authenticity, OUTSIDE any repo (Q1 handling rule) ---
if [ ! -f "$JAM_ROOT/tooling/roms/Kickstart_1.3.rom" ] && [ -r "$ROM_ZIP" ]; then
	# G0 finding #2: unzip-as-controller can't write into a group-owned dir the controller
	# isn't a member of; stage in /tmp and install with explicit group/mode instead.
	stage=$(mktemp -d)
	unzip -j -o "$ROM_ZIP" "Amiga Bios/Kickstart 1.2.rom" "Amiga Bios/Kickstart 1.3.rom" -d "$stage" >/dev/null
	sudo install -g swarm-coders -m 640 "$stage/Kickstart 1.2.rom" "$JAM_ROOT/tooling/roms/Kickstart_1.2.rom"
	sudo install -g swarm-coders -m 640 "$stage/Kickstart 1.3.rom" "$JAM_ROOT/tooling/roms/Kickstart_1.3.rom"
	rm -rf "$stage"
	say "Kickstart 1.2/1.3 extracted into tooling/roms (group-read, never repo-bound)"
fi

# --- 6b. G1 finding #9: the CLI resolves the API key from <passwd-home>/openrouter-apikey.txt
# when settings.yaml carries an empty api_key -- each account needs its own owner-only copy.
if [ -r "$HOME/openrouter-apikey.txt" ]; then
	for a in "${AGENTS[@]}"; do
		home=$(getent passwd "$a" | cut -d: -f6)
		if [ ! -f "$home/openrouter-apikey.txt" ]; then
			sudo cp "$HOME/openrouter-apikey.txt" "$home/openrouter-apikey.txt"
			sudo chown "$a:$a" "$home/openrouter-apikey.txt"
			sudo chmod 600 "$home/openrouter-apikey.txt"
			say "API key staged for $a (owner-only)"
		fi
	done
fi

# --- 6c. G3 F2/F7: pre-dismiss the SweAgentTui first-run info boxes so a fresh account
# arrives on a clean surface. Dismissal normally needs selecting "Don't show again"
# (Enter alone only closes), which scripted drivers and tired humans both miss; the boxes
# eat Enter/Esc meant for the composer while they are up. Seeds sweagenttui.json ONLY when
# none exists yet -- an existing file carries real preferences and stays untouched.
for a in "${AGENTS[@]}"; do
	home=$(getent passwd "$a" | cut -d: -f6)
	cfg="$home/.sweagent/sweagenttui.json"
	sudo mkdir -p "$home/.sweagent"
	# First-writer trap again (cf. finding #18): a root-run tool that created .sweagent
	# leaves it root-owned and the account can never persist its TUI config into it.
	sudo chown "$a:$a" "$home/.sweagent"
	if [ ! -f "$cfg" ]; then
		printf '%s\n' '{' '	"dismissed_help": [' \
			'		"threads", "thread-view", "thread-started",' \
			'		"running-commands", "workspace-intro"],' \
			'	"menu_bar": true' '}' \
			| sudo -u "$a" tee "$cfg" >/dev/null
		sudo chown "$a:$a" "$cfg"
		sudo chmod 600 "$cfg"
		say "first-run popups pre-dismissed for $a (F2/F7)"
	else
		# Existing configs keep everything they carry; only the fleet decisions get merged in
		# (Seppo 2026-12-28: menubar on for every account). Dismissals/preferences never touched.
		if command -v python3 >/dev/null 2>&1; then
			sudo python3 -c "
import json
d = json.load(open('$cfg'))
if not d.get('menu_bar'):
    d['menu_bar'] = True
    json.dump(d, open('$cfg', 'w'), indent=1)
    print('merged menu_bar into existing $a config')
"
		fi
		say "sweagenttui.json present for $a; fleet keys merged, rest untouched"
	fi
done

# --- 7. Ground rules file at the root (the agents read this first, humans too) ---
cat <<'EOF' | sudo tee "$JAM_ROOT/README.md" >/dev/null
# Swarm Jam sandbox root

Layout: runtime/ (session catalogs + sockets, per agent), origin/ (LOCAL bare git repos --
no GitHub remotes exist here; publishing is Seppo's act), tooling/roms/ (Amiga Kickstarts --
NEVER copy these bytes into any repo or push them anywhere), logs/ (per-agent daemon logs and
everything the observation pass wants to read), <agent-home>/jam (each agent's working clone).

House rules (full versions authored by the agents themselves at G1):
- anyone may fix what anyone else breaks; disputes escalate to swarm-gamma (superior);
- coordinate over shared context areas before writing where others write (board/chat);
- talk to your teammates through mail/board, not through silent overwrite.
EOF
say "ground rules seeded"

say "G0 provisioning complete"