#!/usr/bin/env python3
"""server/signal_server.py, over real HTTP on 127.0.0.1 (no browser):  python tests/signal_server_test.py

Room codes (open, look up, full at 4, another build, close), the mailboxes (the dev server's protocol:
numbering, since, a box that keeps its newest 256, the host's token for a new session's offer, a cap
on joiner boxes), the limits (request size, requests per address, rooms per address), CORS and its
preflight, and expiry on an injected clock.
"""
import json
import os
import sys
import threading
import urllib.error
import urllib.request

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "server"))
import signal_server as S  # noqa: E402

failed = 0


def ok(m):
    print("  ok - " + m)


def bad(m):
    global failed
    failed += 1
    print("  FAIL - " + m)


def check(cond, m):
    (ok if cond else bad)(m)


class Clock:
    def __init__(self):
        self.t = 1000.0

    def __call__(self):
        return self.t


clock = Clock()
httpd, sig = S.make_server(port=0, clock=clock, allow_origin="https://game.example.test,https://example.test")
threading.Thread(target=httpd.serve_forever, daemon=True).start()
BASE = "http://127.0.0.1:%d/api/signal" % httpd.server_address[1]


def call(path, body=None, method=None, headers=None, raw=None):
    data = raw if raw is not None else (json.dumps(body).encode() if body is not None else None)
    req = urllib.request.Request(BASE + path, data=data, method=method or ("POST" if data is not None else "GET"),
                                 headers=dict({"Content-Type": "application/json"}, **(headers or {})))
    try:
        with urllib.request.urlopen(req, timeout=5) as r:
            return r.status, json.loads(r.read() or b"null"), dict(r.headers)
    except urllib.error.HTTPError as e:
        txt = e.read()
        return e.code, (json.loads(txt) if txt else None), dict(e.headers)


# ---- health, open, look up ----
st, b, _ = call("/health")
check(st == 200 and b["ok"] and b["protocol"] == S.PROTOCOL, "health answers, protocol %d" % S.PROTOCOL)
st, b, _ = call("/open", {"build": "abc123"})
code, token = b.get("code", ""), b.get("token", "")
check(st == 200 and S.CODE_RE.match(code) and len(token) >= 20 and b["max_players"] == 4,
      "open: a room code %s (6 of %s), a host token" % (code, S.CODE_ALPHABET))
def look(c, build="abc123"):
    st, b, _ = call("/room?code=%s&build=%s" % (c, build))
    return st, b


# an answer a player can cause is a 200 with ok false (a browser logs every 4xx as a console error)
check(look(code) == (200, {"ok": True, "code": code}), "the code looks up (the same build)")
check(look(code.lower())[1]["ok"], "a code typed in lower case looks up")
check(look("ZZZZZZ") == (200, {"ok": False, "error": "no such room"}), "a code nobody opened: ok false, no such room (a 200)")
check(look("Z0Z")[1]["error"] == "no such room", "a malformed code: no such room")
st, b = look(code, "other")
check(st == 200 and b["error"] == "version" and b["host_build"] == "abc123", "another build: ok false, version, with the host's")
check(call("/open", {"build": "bad build!"})[0] == 400, "open with a bad build string: 400 (misuse)")

# ---- full at 4 (the host says how many are in) ----
check(call("/state", {"code": code, "token": "wrong", "players": 4})[0] == 403, "state without the host's token: 403")
check(call("/state", {"code": code, "token": token, "players": 4})[0] == 200, "the host: 4 in")
st, b = look(code)
check(st == 200 and b["error"] == "full", "a 5th player: ok false, full")
call("/state", {"code": code, "token": token, "players": 2})
check(look(code)[1]["ok"], "someone left: the code looks up again")

# ---- the mailboxes (the dev server's protocol) ----
st, b, _ = call("", {"room": code, "msg": {"t": "hello", "cid": "abc"}})
check(st == 200 and b["n"] == 1, "a hello on the main box: n 1")
st, b, _ = call("?room=%s&since=0" % code)
check(st == 200 and b["n"] == 1 and b["msgs"] == [{"t": "hello", "cid": "abc"}], "read back from since=0")
check(call("", {"room": code, "msg": {"t": "offer", "open": 1}})[0] == 403, "an offer on the main box without the token: 403")
st, b, _ = call("", {"room": code, "msg": {"t": "offer", "open": 1}, "token": token})
st2, b2, _ = call("?room=%s&since=1" % code)
check(st == 200 and b["n"] == 2 and b2["msgs"] == [{"t": "offer", "open": 1}], "the host's offer wipes the box, the numbers go on (n 2)")
sub = code + "-abc"
check(call("", {"room": sub, "msg": {"t": "offer", "sdp": "x"}})[0] == 200, "a joiner's box <code>-<cid>")
check(call("", {"room": sub, "msg": {"t": "answer", "sdp": "y"}})[1]["n"] == 2, "its answer: n 2")
check(call("?room=%s&since=1" % sub)[1]["msgs"] == [{"t": "answer", "sdp": "y"}], "since=1 reads only the answer")
check(call("?room=%s-nobody&since=0" % code)[1] == {"msgs": [], "n": 0}, "an empty joiner box reads empty")
check(call("", {"room": "ZZZZZZ-abc", "msg": {"t": "x"}})[1] == {"ok": False, "gone": True}, "posting to a room nobody opened: gone")
check(call("?room=ZZZZZZ&since=0")[1] == {"msgs": [], "n": 0, "gone": True}, "reading a room nobody opened: empty, gone")
check(call("", {"room": code + "-b@d", "msg": {"t": "x"}})[1].get("gone"), "a malformed joiner id: gone")
check(call("", {"room": code, "msg": "not an object"})[0] == 400, "a message that is not an object: 400")
for i in range(S.BOX_KEEP + 40):
    clock.t += 0.03                                   # under the rate limit
    call("", {"room": sub, "msg": {"t": "ice", "i": i}})
st, b, _ = call("?room=%s&since=0" % sub)
check(b["n"] == 2 + S.BOX_KEEP + 40 and len(b["msgs"]) == S.BOX_KEEP and b["msgs"][-1]["i"] == S.BOX_KEEP + 39,
      "a box keeps its newest %d, numbered from its start (n %d)" % (S.BOX_KEEP, b["n"]))
codes = []
for i in range(S.MAX_SUBS + 2):
    clock.t += 0.03
    codes.append(call("", {"room": "%s-j%d" % (code, i), "msg": {"t": "x"}})[0])
check(codes.count(429) >= 1 and codes[0] == 200, "joiner boxes past %d: 429" % S.MAX_SUBS)

# ---- limits ----
st, _, _ = call("", raw=b"{" + b" " * (S.MAX_BODY + 10) + b"}")
check(st == 413, "a request over 16 KB: 413")
clock.t += 100
statuses = [call("/health")[0] for _ in range(int(S.RATE_BURST) + 5)]
st, b, h = call("/health")
check(statuses.count(429) >= 1 and st == 429 and int(h.get("Retry-After", "0")) >= 1,
      "past %d requests at once from one address: 429 with Retry-After" % int(S.RATE_BURST))
clock.t += 10                                         # the bucket refills
check(call("/health")[0] == 200, "after a wait, answered again")
opens = []
for i in range(int(S.OPEN_BURST) + 2):
    clock.t += 0.05
    opens.append(call("/open", {"build": "abc123"})[0])
check(opens.count(429) >= 1, "more than %d new rooms a minute from one address: 429" % int(S.OPEN_BURST))

# ---- CORS ----
st, _, h = call("/health", headers={"Origin": "https://game.example.test"})
check(h.get("Access-Control-Allow-Origin") == "https://game.example.test", "an allowed origin is echoed")
st, _, h = call("/health", headers={"Origin": "https://evil.test"})
check("Access-Control-Allow-Origin" not in h, "another origin gets no CORS grant")
req = urllib.request.Request(BASE, method="OPTIONS", headers={"Origin": "https://example.test",
                             "Access-Control-Request-Method": "POST", "Access-Control-Request-Headers": "content-type"})
with urllib.request.urlopen(req, timeout=5) as r:
    check(r.status == 204 and "POST" in r.headers.get("Access-Control-Allow-Methods", "") and
          r.headers.get("Access-Control-Allow-Origin") == "https://example.test", "a preflight passes")
check(call("/../etc/passwd")[0] == 404 and call("/nothing")[0] == 404, "unknown routes: 404")

# ---- close, expiry ----
check(call("/close", {"code": code, "token": "nope"})[0] == 403, "close without the token: 403")
check(call("/close", {"code": code, "token": token})[1] == {"ok": True} and look(code)[1]["error"] == "no such room",
      "the host closes the room: the code is gone")
clock.t += 100
st, b, _ = call("/open", {"build": "abc123"})
c2 = b["code"]
clock.t += S.ROOM_IDLE_S + 20
call("/health")                                       # a sweep runs on any request
check(c2 not in sig.rooms and look(c2)[1]["error"] == "no such room", "a room idle 30 minutes expires")
st, b, _ = call("/open", {"build": "abc123"})
c3, t3 = b["code"], b["token"]
for _ in range(int(S.ROOM_MAX_S / (S.ROOM_IDLE_S / 2)) + 2):
    clock.t += S.ROOM_IDLE_S / 2
    call("/state", {"code": c3, "token": t3, "players": 2})
check(look(c3)[1]["error"] == "no such room", "a busy room still ends after 8 hours")

check("ice_servers" not in call("/open", {"build": "abc123"})[1], "no --ice-servers: /open names none (the page keeps its own)")

# ICE servers for every peer (--ice-servers): in /open's and /room's answers, nowhere else
ICE = [{"urls": ["stun:stun.example.org:3478"]}, {"urls": "turn:turn.example.org:3478", "username": "u", "credential": "c"}]
isig = S.Signal(clock, ICE)
st, b = isig.open({"build": "abc123"}, clock())
check(st == 200 and b["ice_servers"] == ICE, "--ice-servers: /open hands them to the host")
st, b2 = isig.room({"code": b["code"], "build": "abc123"}, clock())
check(st == 200 and b2["ok"] and b2["ice_servers"] == ICE, "...and /room to a joiner")
st, b3 = isig.room({"code": b["code"], "build": "other"}, clock())
check(b3.get("error") == "version" and "ice_servers" not in b3, "...but not to a joiner who cannot join")
st, b4 = isig.state({"code": b["code"], "token": b["token"], "players": 2}, clock())
check(st == 200 and b4["ice_servers"] == ICE, "...and again to the host on every /state (fresh credentials for the next joiner)")

httpd.shutdown()
print("SIGNAL SERVER: %s" % ("%d FAILED" % failed if failed else "ALL PASS"))
sys.exit(1 if failed else 0)
