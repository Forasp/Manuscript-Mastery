#!/usr/bin/env python3
"""Bliss co-op signaling server: room codes and WebRTC offer/answer/ICE mailboxes.

A game exported as a static page (tools/export_static.js: a CDN, a file server) has no dev server, so
its peers need somewhere to swap the few messages that set up a WebRTC DataChannel. This is that
somewhere, and nothing more: once the channel is open the game flows peer to peer and this server
never sees it. docs/signaling.md is the design and the deploy note.

    python server/signal_server.py [--bind 127.0.0.1] [--port 8787] [--allow-origin *]

* Python's standard library only, one file, one process. Nothing is written to disk, there are
  no accounts, and no message is logged: rooms live in memory and expire (30 minutes idle, 8 hours
  at most). A restart forgets every room, which costs a session that has not connected yet a retry.
* A ROOM is a short code (6 letters and digits, no 0/O/1/I/L), made by the host's POST /open with
  its build fingerprint; only the host holds the room's token. A joiner checks a code first
  (GET /room): no such room, the room is full (4 players), or another build answer at once, before
  any WebRTC.
* MAILBOXES are the dev server's /api/signal protocol (shell/bliss_net.js speaks both): the main
  box is the code (joiners post hellos, the host's "offer" with its token wipes it), and one box
  per joiner, <code>-<cid>, carries that pair's offer, answer and ICE. Messages are numbered from
  the box's start; a box keeps its newest 256 (older ones drop, the numbers do not change).
* LIMITS: 16 KB a request, 16 joiner boxes a room, 1000 rooms; per client address, 40 requests a
  second (bursts of 120) and 6 new rooms a minute. Over a limit: 429, with Retry-After.
* CORS: a static page is on another origin, so every answer carries Access-Control-Allow-Origin
  (--allow-origin: * by default, or a comma-separated list of origins) and OPTIONS preflights pass.

Protocol 1, under --prefix (default /api/signal; the project's export.signal_url is the prefix's URL).
An answer a PLAYER can cause (a mistyped code, a full room, another build, a room that has gone) is
a 200 with ok false and the reason: a browser logs every 4xx a page fetches as a console error, and
those are not errors of the page. 4xx is for misuse (400 malformed, 403 not the host, 413 too large,
429 too many) and 503 for a server at its room limit.
    GET  {p}/health                         {ok, protocol, rooms}
    POST {p}/open    {build}                {ok, code, token, protocol, max_players[, ice_servers]}
    GET  {p}/room?code=&build=              {ok, code[, ice_servers]} | {ok: false, error: "no such room" | "full" | "version", ...}
ice_servers (--ice-servers, a JSON list of RTCIceServer objects) is handed to every host and joiner, whose
connections then use it in place of the page's own list: STUN for players on different networks, a TURN relay.
A host gets it again with every /state (as each joiner comes or goes), so a relay's credentials need to outlive one
join, not a whole room.
    POST {p}/state   {code, token, players} {ok[, ice_servers]}  (the host: how many are in, for "full")
    POST {p}/close   {code, token}          {ok}           (the host leaving)
    GET  {p}?room=&since=                   {msgs, n}      (a mailbox; + gone: true when its room is not there)
    POST {p}         {room, msg, token?}    {ok, n}        (ok false, gone true: no such room)
"""
import argparse
import json
import re
import secrets
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlsplit

PROTOCOL = 1
MAX_PLAYERS = 4
CODE_ALPHABET = "ABCDEFGHJKMNPQRSTUVWXYZ23456789"
CODE_LEN = 6
CODE_RE = re.compile(r"^[%s]{%d}$" % (CODE_ALPHABET, CODE_LEN))
CID_RE = re.compile(r"^[A-Za-z0-9]{1,16}$")
BUILD_RE = re.compile(r"^[A-Za-z0-9._:-]{1,64}$")
MAX_BODY = 16 * 1024
BOX_KEEP = 256
MAX_SUBS = 16
MAX_ROOMS = 1000
ROOM_IDLE_S = 30 * 60
ROOM_MAX_S = 8 * 3600
RATE_PER_S, RATE_BURST = 40.0, 120.0
OPEN_PER_S, OPEN_BURST = 6.0 / 60.0, 6.0


class Box:
    """A mailbox: messages numbered from its start; the newest BOX_KEEP kept."""
    __slots__ = ("base", "msgs")

    def __init__(self):
        self.base, self.msgs = 0, []

    def post(self, msg):
        self.msgs.append(msg)
        if len(self.msgs) > BOX_KEEP:
            drop = len(self.msgs) - BOX_KEEP
            del self.msgs[:drop]
            self.base += drop
        return self.base + len(self.msgs)

    def read(self, since):
        start = max(0, since - self.base)
        return self.msgs[start:], self.base + len(self.msgs)

    def wipe(self):
        self.base += len(self.msgs)
        self.msgs = []


class Room:
    __slots__ = ("code", "token", "build", "created", "touched", "players", "boxes")

    def __init__(self, code, token, build, now):
        self.code, self.token, self.build = code, token, build
        self.created = self.touched = now
        self.players = 1
        self.boxes = {code: Box()}


class Bucket:
    __slots__ = ("level", "at")

    def __init__(self, burst, now):
        self.level, self.at = burst, now

    def take(self, rate, burst, now):
        self.level = min(burst, self.level + (now - self.at) * rate)
        self.at = now
        if self.level >= 1.0:
            self.level -= 1.0
            return 0.0
        return (1.0 - self.level) / rate          # seconds until one is free


class Signal:
    """All state, behind one lock. `clock` is injectable (tests)."""

    def __init__(self, clock=time.monotonic, ice_servers=None):
        self.clock = clock
        self.ice = list(ice_servers) if ice_servers else None
        self.lock = threading.Lock()
        self.rooms = {}
        self.rate = {}
        self.open_rate = {}
        self.swept = clock()

    def sweep(self, now):
        if now - self.swept < 10:
            return
        self.swept = now
        for code in [c for c, r in self.rooms.items()
                     if now - r.touched > ROOM_IDLE_S or now - r.created > ROOM_MAX_S]:
            del self.rooms[code]
        for table in (self.rate, self.open_rate):
            for k in [k for k, b in table.items() if now - b.at > 120]:
                del table[k]

    def limited(self, table, who, rate, burst, now):
        b = table.get(who)
        if b is None:
            b = table[who] = Bucket(burst, now)
        return b.take(rate, burst, now)

    def new_code(self):
        for _ in range(64):
            code = "".join(secrets.choice(CODE_ALPHABET) for _ in range(CODE_LEN))
            if code not in self.rooms:
                return code
        return None

    # ---- the routes: (status, body) ----
    def health(self):
        return 200, {"ok": True, "protocol": PROTOCOL, "rooms": len(self.rooms)}

    def open(self, req, now):
        build = str(req.get("build", ""))
        if not BUILD_RE.match(build):
            return 400, {"error": "bad build"}
        if len(self.rooms) >= MAX_ROOMS:
            return 503, {"error": "busy"}
        code = self.new_code()
        if not code:
            return 503, {"error": "busy"}
        token = secrets.token_urlsafe(18)
        self.rooms[code] = Room(code, token, build, now)
        body = {"ok": True, "code": code, "token": token, "protocol": PROTOCOL, "max_players": MAX_PLAYERS}
        if self.ice:
            body["ice_servers"] = self.ice
        return 200, body

    def room(self, q, now):
        code = q.get("code", "").upper()
        r = self.rooms.get(code) if CODE_RE.match(code) else None
        if r is None:
            return 200, {"ok": False, "error": "no such room"}
        if q.get("build", "") != r.build:
            return 200, {"ok": False, "error": "version", "host_build": r.build}
        if r.players >= MAX_PLAYERS:
            return 200, {"ok": False, "error": "full", "max_players": MAX_PLAYERS}
        r.touched = now
        return 200, {"ok": True, "code": code, **({"ice_servers": self.ice} if self.ice else {})}

    def host_room(self, req):
        r = self.rooms.get(str(req.get("code", "")).upper())
        if r is None:
            return None, (200, {"ok": False, "error": "no such room"})
        if not secrets.compare_digest(str(req.get("token", "")), r.token):
            return None, (403, {"error": "not the host"})
        return r, None

    def state(self, req, now):
        r, err = self.host_room(req)
        if err:
            return err
        try:
            r.players = max(1, min(MAX_PLAYERS, int(req.get("players", 1))))
        except (TypeError, ValueError):
            return 400, {"error": "bad players"}
        r.touched = now
        return 200, {"ok": True, **({"ice_servers": self.ice} if self.ice else {})}

    def close(self, req):
        r, err = self.host_room(req)
        if err:
            return err
        del self.rooms[r.code]
        return 200, {"ok": True}

    def box_of(self, name, create):
        code, _, cid = name.partition("-")
        r = self.rooms.get(code)
        if r is None or (cid and not CID_RE.match(cid)):
            return None, None
        box = r.boxes.get(name)
        if box is None and create:
            if len(r.boxes) > MAX_SUBS:
                return r, "too many"
            box = r.boxes[name] = Box()
        return r, box

    def read(self, q, now):
        try:
            since = int(q.get("since", "0"))
        except ValueError:
            return 400, {"error": "bad since"}
        r, box = self.box_of(q.get("room", ""), False)
        if r is None:
            return 200, {"msgs": [], "n": 0, "gone": True}
        r.touched = now
        if box is None:
            return 200, {"msgs": [], "n": 0}
        msgs, n = box.read(since)
        return 200, {"msgs": msgs, "n": n}

    def post(self, req, now):
        name, msg = req.get("room"), req.get("msg")
        if not isinstance(name, str) or not isinstance(msg, dict):
            return 400, {"error": "bad message"}
        r, box = self.box_of(name, True)
        if r is None:
            return 200, {"ok": False, "gone": True}
        if box == "too many":
            return 429, {"error": "too many joiners"}
        if name == r.code and msg.get("t") == "offer":
            # the host's "a new session" on the main box: the host's alone
            if not secrets.compare_digest(str(req.get("token", "")), r.token):
                return 403, {"error": "not the host"}
            box.wipe()
        r.touched = now
        return 200, {"ok": True, "n": box.post(msg)}


def make_handler(sig, prefix, origins, trust_proxy, quiet):
    class Handler(BaseHTTPRequestHandler):
        server_version = "BlissSignal/%d" % PROTOCOL
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt, *args):          # no request lines: nothing about anyone
            pass

        def client(self):
            if trust_proxy:
                fwd = self.headers.get("X-Forwarded-For", "")
                if fwd:
                    return fwd.split(",")[0].strip()
            return self.client_address[0]

        def cors(self):
            origin = self.headers.get("Origin", "")
            if "*" in origins:
                self.send_header("Access-Control-Allow-Origin", "*")
            elif origin in origins:
                self.send_header("Access-Control-Allow-Origin", origin)
                self.send_header("Vary", "Origin")

        def reply(self, status, body, retry=None):
            data = json.dumps(body).encode()
            self.send_response(status)
            self.cors()
            self.send_header("Content-Type", "application/json")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(data)))
            if retry is not None:
                self.send_header("Retry-After", str(max(1, int(retry + 0.999))))
            self.end_headers()
            self.wfile.write(data)

        def do_OPTIONS(self):
            self.send_response(204)
            self.cors()
            self.send_header("Access-Control-Allow-Methods", "GET, POST, OPTIONS")
            self.send_header("Access-Control-Allow-Headers", "Content-Type")
            self.send_header("Access-Control-Max-Age", "600")
            self.send_header("Content-Length", "0")
            self.end_headers()

        def route(self):
            u = urlsplit(self.path)
            if not (u.path == prefix or u.path.startswith(prefix + "/")):
                return None, None
            q = {k: v[0] for k, v in parse_qs(u.query).items()}
            return u.path[len(prefix):].strip("/"), q

        def gate(self, now):
            wait = sig.limited(sig.rate, self.client(), RATE_PER_S, RATE_BURST, now)
            if wait:
                self.reply(429, {"error": "slow down"}, wait)
                return False
            return True

        def do_GET(self):
            sub, q = self.route()
            if sub is None:
                return self.reply(404, {"error": "not here"})
            with sig.lock:
                now = sig.clock()
                sig.sweep(now)
                if not self.gate(now):
                    return
                if sub == "health":
                    st, body = sig.health()
                elif sub == "room":
                    st, body = sig.room(q, now)
                elif sub == "":
                    st, body = sig.read(q, now)
                else:
                    st, body = 404, {"error": "not here"}
            self.reply(st, body)

        def do_POST(self):
            sub, _ = self.route()
            try:
                n = int(self.headers.get("Content-Length", "0"))
            except ValueError:
                n = -1
            if n < 0 or n > MAX_BODY:
                self.close_connection = True
                return self.reply(413, {"error": "too large"})
            raw = self.rfile.read(n)
            if sub is None:
                return self.reply(404, {"error": "not here"})
            try:
                req = json.loads(raw or b"{}")
                if not isinstance(req, dict):
                    raise ValueError
            except ValueError:
                return self.reply(400, {"error": "bad json"})
            with sig.lock:
                now = sig.clock()
                sig.sweep(now)
                if not self.gate(now):
                    return
                if sub == "open":
                    wait = sig.limited(sig.open_rate, self.client(), OPEN_PER_S, OPEN_BURST, now)
                    if wait:
                        return self.reply(429, {"error": "too many rooms"}, wait)
                    st, body = sig.open(req, now)
                    if st == 200 and not quiet:
                        print("room opened (%d open)" % len(sig.rooms), flush=True)
                elif sub == "state":
                    st, body = sig.state(req, now)
                elif sub == "close":
                    st, body = sig.close(req)
                elif sub == "":
                    st, body = sig.post(req, now)
                else:
                    st, body = 404, {"error": "not here"}
            self.reply(st, body)

    return Handler


def make_server(bind="127.0.0.1", port=8787, prefix="/api/signal", allow_origin="*",
                trust_proxy=False, quiet=True, clock=time.monotonic, ice_servers=None):
    sig = Signal(clock, ice_servers)
    origins = {o.strip() for o in allow_origin.split(",") if o.strip()} or {"*"}
    httpd = ThreadingHTTPServer((bind, port), make_handler(sig, "/" + prefix.strip("/"), origins, trust_proxy, quiet))
    httpd.daemon_threads = True
    return httpd, sig


def main():
    ap = argparse.ArgumentParser(description="Bliss co-op signaling server (room codes, WebRTC mailboxes)")
    ap.add_argument("--bind", default="127.0.0.1", help="address to listen on (0.0.0.0 on a public host)")
    ap.add_argument("--port", type=int, default=8787)
    ap.add_argument("--prefix", default="/api/signal", help="the URL path the game's export.signal_url names")
    ap.add_argument("--allow-origin", default="*", help="comma-separated origins allowed by CORS, or *")
    ap.add_argument("--trust-proxy", action="store_true", help="rate-limit by X-Forwarded-For (behind a reverse proxy)")
    ap.add_argument("--quiet", action="store_true")
    ap.add_argument("--ice-servers", default="", help='a JSON list of RTCIceServer objects for every peer, e.g. [{"urls": "stun:stun.example.org:3478"}]')
    a = ap.parse_args()
    ice = None
    if a.ice_servers:
        ice = json.loads(a.ice_servers)
        if not isinstance(ice, list) or not all(isinstance(x, dict) and "urls" in x for x in ice):
            ap.error("--ice-servers: a JSON list of objects, each with urls")
    httpd, _ = make_server(a.bind, a.port, a.prefix, a.allow_origin, a.trust_proxy, a.quiet, ice_servers=ice)
    print("bliss signal server: http://%s:%d%s (protocol %d)" % (a.bind, httpd.server_address[1], "/" + a.prefix.strip("/"), PROTOCOL),
          flush=True)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
