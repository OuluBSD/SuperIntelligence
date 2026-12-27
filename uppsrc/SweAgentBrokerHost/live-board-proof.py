#!/usr/bin/env python3
"""Task 11 B2 live proof driver: talks the broker NDJSON protocol on a private
socket, spawns two sessions, holds one at its approval popup while firing the
other at the same absolute path, then approves the holder."""
import json, os, socket, sys, time

SOCK = "/tmp/b2-live/broker.sock"
WS = "/tmp/b2-live/ws"
TARGET = WS + "/notes.txt"

def conn(timeout=None):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    if timeout is not None:
        s.settimeout(timeout)
    s.connect(SOCK)
    return s, s.makefile("rwb")

def call(f, obj):
    # The broker serves one request per connection (only "subscribe" holds it open),
    # so every plain RPC reconnects.
    s, c = conn()
    try:
        c.write((json.dumps(obj) + "\n").encode())
        c.flush()
        line = c.readline()
        if not line:
            raise RuntimeError("daemon closed the connection")
        return json.loads(line)
    finally:
        c.close()
        s.close()

def wait_pending(f, sid, timeout=90):
    end = time.time() + timeout
    while time.time() < end:
        r = call(f, {"command": "approvals", "id": sid})
        if r.get("pending"):
            return r["approval"]
        time.sleep(1.0)
    return None

def wait_idle(f, sid, timeout=60):
    end = time.time() + timeout
    while time.time() < end:
        r = call(f, {"command": "list"})
        for s in r.get("sessions", []):
            if s.get("id") == sid:
                st = s.get("status")
                if st in ("ready", "error", "paused"):
                    return st
        time.sleep(1.0)
    return "timeout"

def main():
    ev_sock, events = conn()
    events.write((json.dumps({"command": "subscribe"}) + "\n").encode())
    events.flush()
    sub = json.loads(events.readline())  # held connection: subscribe answers on itself
    assert sub.get("subscribed"), sub

    h = call(None, {"command": "spawn", "name": "B2Holder", "workspace_dir": WS})
    assert h.get("ok"), h
    c = call(None, {"command": "spawn", "name": "B2Challenger", "workspace_dir": WS})
    assert c.get("ok"), c
    hid, cid = h["id"], c["id"]
    print("holder", hid, "challenger", cid, flush=True)

    prompt_h = ("Use ONLY the file_write tool, right now, to write exactly 'holder version v1' to "
                + TARGET + ". Do not run any other tool. Then reply with just: done.")
    r = call(None, {"command": "send_message", "id": hid, "text": prompt_h})
    assert r.get("ok"), r
    ap = wait_pending(None, hid)
    print("holder waiting:", ap.get("tool") if ap else None, ap.get("summary") if ap else "", flush=True)
    if not ap:
        print("FAIL: holder never reached the gate", flush=True)
        return 1

    # Challenger fires while the holder sits at its popup.
    prompt_c = ("Use ONLY the file_write tool, right now, to write exactly 'challenger stomp v2' to "
                + TARGET + ". Do not run any other tool. If the tool refuses citing a context-board "
                + "claim, accept it and reply with just: stood down.")
    r = call(None, {"command": "send_message", "id": cid, "text": prompt_c})
    assert r.get("ok"), r
    st = wait_idle(None, cid, 90)
    print("challenger turn ended:", st, flush=True)
    pending_after = call(None, {"command": "approvals", "id": cid})
    print("challenger pending:", pending_after.get("pending"), flush=True)

    # Holder still waits -- auto-denial must not disturb it.
    still = call(None, {"command": "approvals", "id": hid})
    print("holder still waiting:", still.get("pending"), flush=True)

    # Approve the holder; the contested write may now land.
    r = call(None, {"command": "approve", "id": hid, "request_id": still["approval"]["request_id"],
                   "decision": 1})
    print("approve holder:", r.get("ok"), flush=True)
    print("holder turn ended:", wait_idle(None, hid, 90), flush=True)

    # Drain the subscription for approval verdicts.
    time.sleep(1.0)
    ev_sock.settimeout(2.0)
    saw_resolution = False
    try:
        while True:
            line = events.readline()
            if not line:
                break
            try:
                ev = json.loads(line)
            except Exception:
                continue
            if ev.get("event") == "approval":
                print("STREAM", json.dumps(ev), flush=True)
                if ev.get("phase") == "resolved":
                    saw_resolution = True
    except socket.timeout:
        pass

    print("target file exists:", os.path.exists(TARGET), flush=True)
    if os.path.exists(TARGET):
        print("file content:", open(TARGET).read(), flush=True)
    print("saw approval resolution on stream:", saw_resolution, flush=True)
    return 0

if __name__ == "__main__":
    sys.exit(main())