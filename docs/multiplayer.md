<!-- SPDX-License-Identifier: CC-BY-NC-4.0 -->
# Multiplayer: co-op in the keeper's house

Manuscript Mastery's multiplayer is co-op in one house: the host's. This page is the design and the
plan for taking it from the local network to friends anywhere. The engine's side is
`bliss/docs/networking.md` (lockstep, drop-in sessions) and `bliss/docs/signaling.md` (room codes);
the game's is `docs/game-core.md` ("Simulacra and sessions", "Co-op: nothing shared").

## The design

- **One house, up to four players.** The host's house is the game. Friends drop in and leave at any
  time, and nobody else stops. A fifth is told the game is full.
- **Friends anywhere, by room code.** The host opens the house from the pause card (M, or Y on a pad)
  and reads out a six-letter code; the others type it on the title screen (Join co-op).
- **Every player is the keeper.** Joiners are simulacra: identical bodies, no labels, names or numbers.
  Each body has its own knowledge, hands, bag and spells. A joiner starts as a fair copy of what the
  host knows, and on leaving collates back: its facts, journal and spells join the host's, its bag
  goes into the host's bag (the rest at the host's feet).
- **Only the host saves.** All progress lives in the host's house. A joiner keeps nothing in their own
  game. The host leaving ends the session; the joiners go back to the title.
- **No pause with company.** With anyone else present, nobody's pause menu stops the house, the
  host's included. Only a player alone gets a real pause.
- **Flett speaks to the whole house.** A speech any player triggers plays once for everyone, wherever
  they are; a speech the house has heard does not play again, and speeches still come one at a time,
  spaced for the house as a whole. Reading is each player's own.
- **Hints and difficulty** follow the host's difficulty and spend the shared teja. Novel follows the
  host or any simulacrum at random.

## How players connect

Three things, all from the game's own host:

1. **Room codes** (`/api/signal` on manuscriptmastery.app): the site Worker's one piece of code,
   `deploy/web/api.js`, beside the anonymous play counts. It speaks the engine's signaling protocol 1
   (`bliss/server/signal_server.py`, the same routes and answers), so the engine's shell needs nothing
   new. Each room is one Durable Object (`SignalRoom`) that holds that room's mailboxes in memory; it
   writes nothing to storage and reads no address, header or cookie. A room lives while its host
   polls it; one that goes away (an idle object, a deploy) makes the host open a new room by itself,
   and the players already in notice nothing.
2. **STUN** (Cloudflare's, free): each browser learns its own public address.
3. **TURN** (Cloudflare Realtime): a relay for the home networks that block a direct link (roughly
   one in five pairs). Its credentials are short-lived and made per request by the Worker from the
   TURN key, two Worker secrets (`TURN_KEY_ID`, `TURN_KEY_API_TOKEN`). Without them the room codes
   still work, with STUN only.

Once a channel is open the game runs peer to peer; the Worker never sees play. Costs are in
`docs/hosting.md` ("Costs").

## What a room costs

The engine polls the room's mailboxes (`bliss/shell/bliss_net.js`):

- a host's main box every 1.2 s while no joiner is being connected, every 300 ms while one is (a few
  seconds a join);
- each joiner being connected: its own box every 300 ms, read by the host at the same pace, until the
  channel opens. Then joiners stop polling altogether.

So an hour with a house open is about 3,000 reads, plus about 50 requests a join: some 3,150 Worker
requests, each also a Durable Object request. The plan (Workers Paid, prices of December 2026) includes
each month:

- 1,000,000 Durable Object requests: about 320 open-house hours; then $0.15 a million.
- 400,000 GB-seconds of Durable Object duration. A room's object stays awake while it is polled
  (128 MB for 3,600 s is 450 GB-s an hour), so about 890 open-house hours; then $12.50 a million
  GB-s, about $0.0056 an hour. Duration, not requests, is what a room costs.
- 10,000,000 Worker requests, shared with the play counts: about 3,000 open-house hours.
- The TURN relay's first 1,000 GB: a join sends a few MB once, and play a few KB a second.

About 890 open-house hours a month cost nothing beyond the plan; past that an hour costs about $0.006,
so $5 buys about 800 more. An open-house hour is an hour a host's code is open, however many play. If
that ever matters, the next step is hibernating WebSockets: an idle room then bills no duration.

## Abuse

The Worker never reads a client's address, so it has no per-address limits; each room has its own
(above). Against a script opening rooms or polling flat out, including made-up codes (each of which
wakes an object), the site has:

- **A Cloudflare rate-limiting rule** on the zone (the free plan has one): path starts with
  `/api/signal/`, 300 requests per 10 seconds per address, blocked for 10 seconds. It runs before the
  Worker, so a blocked request costs nothing. The busiest real client sends under 15 requests a second,
  four players behind one router under 40.
- **A billing notification** for usage past a set amount, as a backstop.

Both are dashboard settings, not files. A global "rooms opened per minute" counter was considered and
left out: it would not stop polling floods, would add a request to every room opened, and would let one
script lock everyone out of hosting.

## Tests

- `tests/signal_api_test.mjs` (node, via `tests/test_metrics_api.py`): every route of the room codes.
- `tests/e2e_coop_worker.js` (Edge): two players join by code through the Worker's real code, run in local
  workerd with the exported bundle, on this machine only.
- `tests/e2e_coop.js` (Edge): co-op in the game itself, through the dev server's mailbox.

## Build steps

1. **Room codes in the site Worker** (this page's first change): `deploy/web/api.js`, the
   `SignalRoom` export in `deploy/web/cloudflare.config.ts`, the guard in `tools/check_web_bundle.py`,
   and `tests/signal_api_test.mjs` (run by `tests/test_metrics_api.py`).
2. **Engine (game-agnostic):** take the ICE servers from the signaling server's `/open` and `/room`
   and `/state` answers instead of a fixed list, so relay credentials can be renewed (the host's as
   each joiner comes or goes); poll more slowly while a host waits with nobody arriving. The project's `export.signal_url` names `/api/signal`.
3. **Game:** co-op on in the public build; the "local network only" lines reworded.
4. **Game: Flett for the whole house,** with the house's heard speeches in the save and a migration,
   so older saves still load.
5. **Tests:** the co-op end-to-end test through the Worker, one run forced through the relay, then a
   real session between two players on different networks.
6. **Release** as usual.

## Known and accepted for now

- No host hand-over: the host leaving ends the session.
- Lockstep runs at the slowest player's pace; a slow machine slows the house.
- Host and joiners must run the same release (another version is refused with a clear message).
- Finding a game is by code only: no friend list or public list.
