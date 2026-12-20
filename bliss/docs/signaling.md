# Bliss Engine — co-op by room code (signaling for a static page)

A game exported as a static bundle (`tools/export_static.js`, docs/shipping.md) plays from
any static web server (a CDN, object storage, a file server). It has no dev server, so its players need somewhere else to
exchange the few messages that open a WebRTC DataChannel. That somewhere is
**`server/signal_server.py`**: a small server someone on the players' network runs (the dev server
has one built in), named in project.json:

```json
"export": { "signal_url": "http://192.0.2.10:8787/api/signal" }
```

The engine's server is a generic LAN or self-host tool. A project may instead run its own server
that speaks the same protocol (any host that can answer these routes), and, for players on different
networks, hand out STUN and TURN servers with it (`ice_servers`, below).

Once the channel is open the game runs peer to peer (docs/networking.md). The signaling server
never sees the game, and nothing it holds outlives the room.

## For the player (and the game's "Join co-op" screen)

* **Host:** `world_net_request_host("")`. The shell asks the server for a **room code**: six
  letters and digits, never 0/O or 1/I/L. Once `world_net_status()` is `NET_HOSTING`,
  `world_net_room_code()` is the code to show.
* **Join:** the other players type the code in, and the game calls `world_net_request_join(code)`.
  Case, spaces and dashes don't matter, so `k7q-w2m` is `K7QW2M`. The status goes `NET_JOINING`
  (looking up, connecting, loading the host's world, catching up), then `NET_PLAYING`.
* **Errors:** `NET_FAILED`, with `world_net_error()` saying why and `world_net_error_text()` giving
  the shell's English line. The error stays until the next request.

| `NetError` | when | shell's line |
|---|---|---|
| `NET_ERR_NO_SERVER` | the server can't be reached (and the page is not on a dev server) | The co-op server can't be reached — check the connection and try again |
| `NET_ERR_BAD_CODE` | not a code, or no room has it | No game has the code K7QW2M — check it, or ask the host for a new one |
| `NET_ERR_FULL` | the room has its 4 players | That game is full (4 players) |
| `NET_ERR_VERSION` | the host runs another build | That game runs a different version — both players need the same one |
| `NET_ERR_NO_ANSWER` | the room exists but its host never answers (30 s), or it closed while we waited | The host didn't answer — is their game still open? |
| `NET_ERR_LOST` | the connection to the host dropped | Lost the host — playing on alone |
| `NET_ERR_REFUSED` | the host's world could not be loaded here | Couldn't load the host's world: … |
| `NET_ERR_HOST_LEFT` | the host ended the session (left, or closed its game) | The host ended the session — playing on alone |

**Most errors come before any WebRTC.** A joiner looks its code up first (`/room`, with its
build), so a bad code, a full room or another build is known within one round trip.

**This is the network's state, not the simulation's.** It differs on every peer, so a game never
branches its simulation on these calls. The roster calls (`world_net_slot_present`, …) are the
deterministic ones.

**URL forms:**
- `game.html?host` or `?host=new` hosts with a fresh code, and `?join=<code>` joins.
- `?host=<room>` still names a room on the dev server.
- `netInfo()` has `status`, `errorCode`, `code` and `signal` (`"server"` or `"dev"`).

## Where the shell signals (`shell/bliss_net.js`)

1. **`export.signal_url`** (`window.BLISS_SIGNAL_URL` in an exported page; `opts.signalUrl`): the
   project's server. Every call goes to another origin, so every call is a CORS one. They are all
   simple requests (GET, or POST with a text body), so none needs a preflight.
2. **Otherwise the page's own `/api/signal`**: the dev server's mailbox, as before. A named room
   works, and `host("")` makes a code up on the page.
3. **Fallback:** a configured server that doesn't answer `/health` falls back to (2) when the page
   is on a dev server, with a log line. It never falls back from a static bundle (`BLISS_STATIC`),
   which has no `/api`. That bundle reports `NET_ERR_NO_SERVER`.

**The build, as a join package judges it.** `bliss_build_fingerprint()` hashes the snapshot and
package versions plus every component type's name, size and hashed flag: exactly what
`snapshot_check` refuses on. An exported page appends `BLISS_BUILD_ID`, a hash of its wasm, so two
exports with the same schema but different code are told apart too. The host's `/open` records
it, a joiner's `/room` compares, and each hello carries it as well (the dev-server path).

**A room that goes away** (the server restarted, or the room expired):
- A joiner still waiting for its host is told at once (`NET_ERR_NO_ANSWER`, "That game has closed").
- A host opens a new room by itself and shows the new code; the players already in notice nothing.
- If the host can't get a new room: `NET_FAILED` / `NET_ERR_NO_SERVER`, and the session plays on
  for those already in.

**ICE.** `iceServers` is `[]` by default (project.json `export.ice_servers`, an array of
RTCIceServer objects such as `[{"urls": "stun:stun.example.org:3478"}]`, written into the page as
`BLISS_ICE_SERVERS`; or `opts.iceServers`):
host candidates only, so with nothing else **players must be on the same LAN**. The page can come from
anywhere; only the peers must share a network.

**ICE servers from the signaling server.** A server may name its own in `/open`'s and `/room`'s answers
(`ice_servers`, the same RTCIceServer objects; `server/signal_server.py --ice-servers '<json list>'`). The
shell then uses that list, in place of the page's, for every connection it makes after the answer: the
host's from `/open` (again when it reopens a room, and on every `/state`, which it posts as each joiner
comes or goes), a joiner's from `/room`. So a server can hand out STUN for players on different networks
and a TURN relay whose short-lived credentials are renewed without a new build: they need to outlive one join,
not a whole room. A server that names none leaves the page's own list, and a list the caller passed
(`opts.iceServers`) is never replaced (`tests/net_signal_client.js`).

## The server (`server/signal_server.py`)

- **Python 3 standard library only:** one file, one process.
- **Nothing written to disk:** no accounts, and no message or request logged. With `--quiet`
  off, it prints one line per room opened, with a count.
- **Rooms live in memory:** they expire after 30 minutes idle and 8 hours at most, and a restart
  forgets them.

```
python server/signal_server.py --bind 127.0.0.1 --port 8787 [--prefix /api/signal]
       [--allow-origin https://game.example.org] [--trust-proxy] [--quiet]
```

Protocol 1. An answer a player can cause is a 200 with `ok: false` and the reason, because a
browser logs every 4xx a page fetches as a console error. 4xx is for misuse.

| route | body / query | answer |
|---|---|---|
| `GET /health` | | `{ok, protocol, rooms}` |
| `POST /open` | `{build}` | `{ok, code, token, protocol, max_players[, ice_servers]}`: the token is the host's alone |
| `GET /room` | `?code=&build=` | `{ok, code[, ice_servers]}` or `{ok: false, error: "no such room" \| "full" \| "version"}` |
| `POST /state` | `{code, token, players}` | `{ok[, ice_servers]}`: the host saying how many are in (for "full") |
| `POST /close` | `{code, token}` | the host leaving: the room is gone at once |
| `GET /` | `?room=&since=` | a mailbox `{msgs, n}` (`gone: true` when its room isn't there) |
| `POST /` | `{room, msg, token?}` | `{ok, n}`. On the main box, an `offer` (a new session) needs the token |

**Mailboxes** are the dev server's protocol:
- The main box is the code: joiners' hellos go there.
- Each joiner has a box `<code>-<cid>` for its offer, answer and ICE.
- Messages are numbered from the box's start, and a box keeps its newest 256.

**Limits:**
- 16 KB a request, 16 joiner boxes a room, 1,000 rooms.
- Per client address: 40 requests a second (bursts of 120) and 6 new rooms a minute. Over a limit:
  429 with `Retry-After`.
- Polling is a host's main box plus one box per joiner being connected, about 3 requests a second
  each, and joiners stop once their channel is open. So a LAN of four behind one address stays
  well under the limit. **A host waiting alone** (no joiner being connected) reads its main box only
  every 1.2 s (`IDLE_POLL_MS`, shell/bliss_net.js): that box brings only hellos, which a joiner repeats
  every 1.5 s, and a project's server pays for every read of a room kept open for hours.

Tests:
- `tests/signal_server_test.py` (python): the routes, mailboxes, limits, CORS and expiry, on an
  injected clock.
- `tests/net_signal_client.js` (node): the shell against the real server, covering every error, a
  restart, the dev-server fallback and the named rooms.
- `tests/net_signal_faults.js` (node): lost and failed posts (the answer, the offer, ICE, every post's first
  tries, a createAnswer that throws, the joiner's own stall past its no-answer time) against a mailbox that
  behaves as the dev server's; every join completes
  within its stated bound (one lost message: one repeat, `HANDSHAKE_MS` = 6 s).
- `tests/e2e_signal_static.js` (Edge): a host and two joiners from a static bundle; the second joiner's
  answer is lost on the way and the handshake repeats it.

One lost signaling message must never hang a join (2026-12-07). `bliss_net.js` checks and retries every post,
and each side repeats what it said until a channel opens: the host re-offers (`reoffer`, which no mailbox wipes on),
the joiner re-answers and, failing that, starts over under a new client id. Either side's ICE goes out only after
its own description, and repeats are ignored. Tests drop posts with `window.__sigFault`. A joiner says "the host didn't
answer" only once it has read its mailbox after the deadline: its own boot stall is not the host's silence. The dev server keeps idle
connections past the browser's own idle limit (serve.py `timeout = 330`), so a request is never sent on a socket
the server has just closed.

## Running it on a LAN or self-hosting

On any machine on the players' network:

```
python server/signal_server.py --bind <that machine's LAN address> --port 8787
```

and, for a page served over http on the LAN, `export.signal_url` is
`http://<that machine>:8787/api/signal`. Re-export; `GET http://<that machine>:8787/api/signal/health`
should answer `{"ok": true, "protocol": 1, ...}`. Bind the LAN address (or 127.0.0.1 for one machine),
not every interface. The dev server needs none of this: it has the mailbox built in.

- **`--allow-origin`:** list the origins the game's page really runs on (`http://<the page's host>:<port>`
  on a LAN). A page embedded in another site's frame runs on the frame's origin, so check the page's
  `location.origin` in the browser console. `*` (the default) lets any page use the server.

### If the page is served over https

An https page can't call an `http://` signaling server: the browser blocks mixed content. Then the
server runs behind a TLS reverse proxy on the machine that serves the page, and `signal_url` is
`https://.../api/signal`. Memory is a few MB per thousand rooms. Example with Caddy, which gets the
certificate itself:

```
# /etc/caddy/Caddyfile
signal.example.org {
    reverse_proxy /api/signal* 127.0.0.1:8787
}
```

```
# /etc/systemd/system/bliss-signal.service
[Unit]
Description=Bliss co-op signaling
After=network.target
[Service]
ExecStart=/usr/bin/python3 /opt/bliss/signal_server.py --bind 127.0.0.1 --port 8787 --trust-proxy --quiet --allow-origin https://game.example.org
Restart=always
DynamicUser=yes
[Install]
WantedBy=multi-user.target
```

- **`--trust-proxy`:** behind the proxy, the client address is the proxy's, so rate limits read
  `X-Forwarded-For`. Use it only behind a proxy you run, since a client could otherwise forge the header.
