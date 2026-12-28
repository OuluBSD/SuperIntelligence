#!/usr/bin/env python3
"""Task 14 mission: one filtered view over everything the swarm does.

Signal paths merged into a single normalized JSONL stream
(/home/sblo/swarmjam/logs/events.jsonl):
  push      <- origin post-receive hook (logs/pushes.jsonl, consumed here)
  session   <- new/updated <clone>/.sweagent/sessions/*.json catalogs
               (generations, tokens, tool-call histogram per run)
  memory    <- record files appearing under the shared Plans root
               (the agents' claims/status notes; cross-agent signals)
  mail/board<- journal + mailbox JSONL under the shared root when present

Incremental via a cursor file; rerun any time, it only emits what changed.
Read modes for filtering: --tail N, --kind X, --agent Y, --since epoch.

Usage:
  swarm-jam-events.py collect            # scan and append new events
  swarm-jam-events.py show [--tail N] [--kind K] [--agent A] [--since E]
"""
import json, os, glob, sys, time

JAM = "/home/sblo/swarmjam"
EVENTS = f"{JAM}/logs/events.jsonl"
CURSOR = f"{JAM}/logs/.events-cursor.json"
AGENTS = ["swarm-alpha", "swarm-beta", "swarm-gamma"]
SHARED_PLANS = f"{JAM}/runtime/shared-plans"

def load_cursor():
    try:
        with open(CURSOR) as f: return json.load(f)
    except OSError: return {}

def save_cursor(c):
    tmp = CURSOR + ".tmp"
    with open(tmp, "w") as f: json.dump(c, f)
    os.replace(tmp, CURSOR)

def emit(events, line):
    events.append(line)

def scan_pushes(cur):
    out = []
    path = f"{JAM}/logs/pushes.jsonl"
    pos = cur.get("push_pos", 0)
    if not os.path.exists(path): return out, pos
    size = os.path.getsize(path)
    if size < pos: pos = 0
    with open(path) as f:
        f.seek(pos)
        for ln in f:
            ln = ln.strip()
            if not ln: continue
            try: out.append(json.loads(ln))
            except ValueError: pass
        pos = f.tell()
    return out, pos

def scan_sessions(cur):
    out = []
    seen = cur.get("sessions", {})
    for a in AGENTS:
        for p in glob.glob(f"/home/{a}/jam/.sweagent/sessions/*.json"):
            try: st = os.stat(p)
            except OSError: continue
            prev = seen.get(p)
            if prev is None or prev[0] != st.st_size or prev[1] != int(st.st_mtime):
                try:
                    with open(p) as f: d = json.load(f)
                except (OSError, ValueError): continue
                calls = {}
                msgs = (d.get("conversation") or {}).get("messages", []) \
                    if isinstance(d.get("conversation"), dict) else []
                for m in msgs:
                    for c in (m.get("tool_calls") or []):
                        n = c.get("name") or (c.get("function") or {}).get("name")
                        calls[n] = calls.get(n, 0) + 1
                out.append({"ts": int(st.st_mtime), "kind": "session", "agent": a,
                            "id": d.get("id"), "gens": d.get("generation_count"),
                            "tokens": (d.get("usage") or {}).get("total_tokens"),
                            "tools": calls, "first_pass": prev is None})
                seen[p] = [st.st_size, int(st.st_mtime)]
    cur["sessions"] = seen
    return out

def scan_memory(cur):
    out = []
    seen = cur.get("memory", {})
    base = SHARED_PLANS
    if not os.path.isdir(base): return out
    for root, _, files in os.walk(base):
        for name in files:
            p = os.path.join(root, name)
            try: st = os.stat(p)
            except OSError: continue
            if seen.get(p, 0) == int(st.st_mtime): continue
            first = p not in seen
            title = ""
            try:
                with open(p) as f:
                    d = json.load(f)
                    title = d.get("title") or d.get("name") or ""
            except Exception: pass
            out.append({"ts": int(st.st_mtime), "kind": "memory",
                        "agent": os.path.relpath(root, base).split(os.sep)[0],
                        "record": name, "title": title, "first_pass": first})
            seen[p] = int(st.st_mtime)
    cur["memory"] = seen
    return out

def scan_buses(cur):
    """Board journal + swarm mailbox when the agents start using them."""
    out = []
    pos_key = "bus_pos"
    positions = cur.setdefault(pos_key, {})
    patterns = [f"{SHARED_PLANS}/.sweagent-board/journal*.jsonl",
                f"{SHARED_PLANS}/.sweagent-swarm/mail.jsonl"]
    for pat in patterns:
        for p in glob.glob(pat):
            start = positions.get(p, 0)
            size = os.path.getsize(p)
            if size < start: start = 0
            with open(p) as f:
                f.seek(start)
                for ln in f:
                    ln = ln.strip()
                    if not ln: continue
                    try:
                        d = json.loads(ln)
                        kind = d.get("type") or d.get("kind") or os.path.basename(p)
                        out.append({"ts": int(time.time()), "kind": str(kind),
                                    "bus": os.path.basename(p),
                                    "detail": {k: v for k, v in d.items()
                                               if k in ("from", "to", "area", "verdict", "body")}})
                    except ValueError: pass
                positions[p] = f.tell()
    return out

def collect():
    # Two overlapping collects would both scan the same delta and append verbatim
    # duplicates (gamma's supervisor round 1 spotted four in events.jsonl) -- hold an
    # exclusive lock for the whole scan+append+cursor cycle.
    import fcntl
    lock = open(CURSOR + ".lock", "w")
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        print("another collect is running; skipping", file=sys.stderr)
        return
    cur = load_cursor()
    all_events = []
    pushes, cur["push_pos"] = scan_pushes(cur)
    all_events += pushes
    all_events += scan_sessions(cur)
    all_events += scan_memory(cur)
    all_events += scan_buses(cur)
    all_events.sort(key=lambda e: e.get("ts", 0))
    with open(EVENTS, "a") as f:
        for e in all_events:
            f.write(json.dumps(e) + "\n")
    save_cursor(cur)
    print(f"collected {len(all_events)} new event(s) -> {EVENTS}")

def show(argv):
    tail, kind, agent, since = 50, None, None, 0
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--tail": tail = int(argv[i+1]); i += 2
        elif a == "--kind": kind = argv[i+1]; i += 2
        elif a == "--agent": agent = argv[i+1]; i += 2
        elif a == "--since": since = int(argv[i+1]); i += 2
        else: i += 1
    lines = []
    try:
        with open(EVENTS) as f:
            for ln in f:
                try: e = json.loads(ln)
                except ValueError: continue
                if kind and e.get("kind") != kind: continue
                if agent and agent not in json.dumps(e): continue
                if since and e.get("ts", 0) < since: continue
                lines.append(ln.rstrip())
    except OSError:
        print("(no events yet -- run 'collect' first)", file=sys.stderr)
    for ln in lines[-tail:]:
        print(ln)

if __name__ == "__main__":
    args = sys.argv[1:]
    if args and args[0] == "show": show(args[1:])
    else: collect()