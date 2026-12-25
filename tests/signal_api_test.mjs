// SPDX-License-Identifier: CC-BY-NC-4.0
// deploy/web/api.js, the co-op room codes (docs/multiplayer.md): the routes and answers of the engine's
// signaling protocol 1 (bliss/server/signal_server.py), one SignalRoom per code, expiry, the per-room limits
// and the ICE servers. Run by tests/test_metrics_api.py, under `node --import ./tests/cf_workers_stub.mjs`.
import w, { SignalRoom, signal, iceServers } from "../deploy/web/api.js";
import assert from "node:assert/strict";

// a Durable Object namespace in memory: one SignalRoom per name, all on one clock
let now = 1_000_000;
function namespace() {
  const objs = new Map();
  return {
    count: () => objs.size,
    idFromName: (name) => name,
    get(id) {
      let o = objs.get(id);
      if (!o) { o = new SignalRoom({}, {}); o.clock = () => now; objs.set(id, o); }
      return { fetch: (req) => o.fetch(req) };
    },
  };
}
const ns = namespace();
const noIce = async () => [{ urls: ["stun:test"] }];
const B = "https://mm.test/api/signal";
async function call(method, path, body) {
  const init = { method };
  if (body !== undefined) init.body = typeof body === "string" ? body : JSON.stringify(body);
  const res = await signal(new Request(B + path, init), {}, ns, noIce);
  return { status: res.status, j: await res.json() };
}
const get = (p) => call("GET", p);
const post = (p, b) => call("POST", p, b);

// health
let r = await get("/health");
assert.deepEqual(r.j, { ok: true, protocol: 1 });

// open: a code, the host's token, the ICE servers
r = await post("/open", { build: "fp.abc" });
assert.equal(r.status, 200); assert.equal(r.j.ok, true); assert.match(r.j.code, /^[ABCDEFGHJKMNPQRSTUVWXYZ23456789]{6}$/);
assert.equal(r.j.max_players, 4); assert.deepEqual(r.j.ice_servers, [{ urls: ["stun:test"] }]);
const { code, token } = r.j;
assert.equal((await post("/open", { build: "bad build!" })).status, 400);
assert.equal((await post("/open", "not json")).status, 400);

// look a code up: lower case and the right build; another build; no such room; not a code
r = await get(`/room?code=${code.toLowerCase()}&build=fp.abc`);
assert.equal(r.j.ok, true); assert.equal(r.j.code, code); assert.ok(r.j.ice_servers);
assert.deepEqual((await get(`/room?code=${code}&build=other`)).j, { ok: false, error: "version", host_build: "fp.abc" });
const unused = code === "QQQQQQ" ? "WWWWWW" : "QQQQQQ";
assert.deepEqual((await get(`/room?code=${unused}&build=fp.abc`)).j, { ok: false, error: "no such room" });
assert.deepEqual((await get(`/room?code=I0&build=fp.abc`)).j, { ok: false, error: "no such room" });

// the mailboxes: the host's offer wipes the main box (its token only), hellos, a joiner's box
assert.equal((await post("", { room: code, msg: { t: "hello", cid: "old" } })).j.n, 1);
assert.equal((await post("", { room: code, msg: { t: "offer", open: 1 } })).status, 403);
assert.equal((await post("", { room: code, msg: { t: "offer", open: 1 }, token })).j.n, 2);
assert.deepEqual((await get(`?room=${code}&since=0`)).j, { msgs: [{ t: "offer", open: 1 }], n: 2 });
await post("", { room: code, msg: { t: "hello", cid: "j1" } });
assert.deepEqual((await get(`?room=${code}&since=2`)).j, { msgs: [{ t: "hello", cid: "j1" }], n: 3 });
assert.deepEqual((await get(`?room=${code}-j1&since=0`)).j, { msgs: [], n: 0 });          // not made yet
assert.equal((await post("", { room: `${code}-j1`, msg: { t: "offer" } })).j.n, 1);
assert.deepEqual((await get(`?room=${code}-j1&since=0`)).j, { msgs: [{ t: "offer" }], n: 1 });
assert.equal((await get(`?room=${code}-bad!id&since=0`)).j.gone, true);
assert.equal((await post("", { room: `${code}-bad!id`, msg: {} })).j.gone, true);
assert.equal((await get(`?room=${unused}&since=0`)).j.gone, true);
assert.equal((await get(`?room=${code}&since=-1`)).status, 400);
assert.equal((await post("", { room: code, msg: "text" })).status, 400);
assert.equal((await post("", "x".repeat(17 * 1024))).status, 413);

// a box keeps its newest 256, numbered from its start
for (let i = 0; i < 300; ++i) { now += 100; await post("", { room: `${code}-j2`, msg: { i } }); }   // 10 a second
r = await get(`?room=${code}-j2&since=0`);
assert.equal(r.j.n, 300); assert.equal(r.j.msgs.length, 256); assert.deepEqual(r.j.msgs[0], { i: 44 });
now += 60_000;                                   // let the room's request bucket refill

// sixteen joiner boxes at most
for (let i = 3; i <= 15; ++i) assert.equal((await post("", { room: `${code}-j${i}`, msg: {} })).status, 200);
assert.equal((await post("", { room: `${code}-j16`, msg: {} })).status, 200);   // the 16th joiner box (main + j1..j16 = 17)
assert.equal((await post("", { room: `${code}-j17`, msg: {} })).status, 429);
now += 60_000;

// the host says how many are in: four is full; the token is the host's alone
assert.equal((await post("/state", { code, token: "nope", players: 4 })).status, 403);
assert.deepEqual((await post("/state", { code, token, players: 4 })).j, { ok: true, ice_servers: [{ urls: ["stun:test"] }] });   // (fresh for the host's next joiner)
assert.deepEqual((await get(`/room?code=${code}&build=fp.abc`)).j, { ok: false, error: "full", max_players: 4 });
assert.equal((await post("/state", { code, token, players: "x" })).status, 400);
await post("/state", { code, token, players: 2 });

// too many requests for one room in a burst: 429, and fine again a moment later
let limited = 0;
for (let i = 0; i < 200; ++i) if ((await get(`?room=${code}&since=0`)).status === 429) ++limited;
assert.ok(limited > 0 && limited < 200, `limited ${limited}`);
now += 5_000;
assert.equal((await get(`?room=${code}&since=0`)).status, 200);

// the host leaving: the room is gone at once
assert.equal((await post("/close", { code, token: "nope" })).status, 403);
assert.deepEqual((await post("/close", { code, token })).j, { ok: true });
assert.equal((await get(`?room=${code}&since=0`)).j.gone, true);
assert.deepEqual((await get(`/room?code=${code}&build=fp.abc`)).j, { ok: false, error: "no such room" });

// expiry: 30 minutes idle, 8 hours at most however busy
r = await post("/open", { build: "fp.abc" });
const c2 = r.j.code;
now += 29 * 60_000; assert.equal((await get(`/room?code=${c2}&build=fp.abc`)).j.ok, true);
now += 31 * 60_000; assert.equal((await get(`/room?code=${c2}&build=fp.abc`)).j.error, "no such room");
r = await post("/open", { build: "fp.abc" });
const c3 = r.j.code;
for (let h = 0; h < 25; ++h) { now += 20 * 60_000; await get(`?room=${c3}&since=0`); }
assert.equal((await get(`?room=${c3}&since=0`)).j.gone, true);

// a code already in use is never handed out twice: the Worker tries another
{
  const taken = new SignalRoom({}, {}); taken.clock = () => now;
  let asked = 0;
  const busy = { idFromName: (n) => n, get: (id) => ({ fetch: (req) => { ++asked; return (asked < 3 ? taken : new SignalRoom({}, {})).fetch(req); } }) };
  taken.handle("open", { code: "X", token: "t", build: "b" });
  r = await signal(new Request(B + "/open", { method: "POST", body: '{"build":"b"}' }), {}, busy, noIce);
  assert.equal((await r.json()).ok, true); assert.equal(asked, 3);
}

// no room namespace: busy, not a crash
assert.equal((await signal(new Request(B + "/health"), {}, null, noIce)).status, 503);
// wrong method
assert.equal((await call("PUT", "")).status, 405);

// the ICE servers: STUN alone without the TURN key; the relay's list when it answers; STUN when it fails
assert.deepEqual(await iceServers({}), [{ urls: ["stun:stun.cloudflare.com:3478"] }]);
assert.deepEqual(await iceServers({ ICE_SERVERS: '[{"urls":"stun:127.0.0.1:9"}]', TURN_KEY_ID: "kid", TURN_KEY_API_TOKEN: "tok" }, async () => { throw new Error("asked"); }),
  [{ urls: "stun:127.0.0.1:9" }]);                                // a local run's own list, nothing asked of Cloudflare
assert.deepEqual(await iceServers({ ICE_SERVERS: "not json" }), [{ urls: ["stun:stun.cloudflare.com:3478"] }]);
const turn = { iceServers: [{ urls: ["stun:stun.cloudflare.com:3478"] }, { urls: ["turn:turn.cloudflare.com:3478?transport=udp"], username: "u", credential: "c" }] };
let seen;
const ok = async (url, init) => { seen = { url, init }; return new Response(JSON.stringify(turn)); };
assert.deepEqual(await iceServers({ TURN_KEY_ID: "kid", TURN_KEY_API_TOKEN: "tok" }, ok), turn.iceServers);
assert.match(seen.url, /\/v1\/turn\/keys\/kid\/credentials\/generate-ice-servers$/);
assert.equal(seen.init.headers.authorization, "Bearer tok");
assert.deepEqual(await iceServers({ TURN_KEY_ID: "kid", TURN_KEY_API_TOKEN: "tok" }, async () => new Response("no", { status: 401 })),
  [{ urls: ["stun:stun.cloudflare.com:3478"] }]);
assert.deepEqual(await iceServers({ TURN_KEY_ID: "kid", TURN_KEY_API_TOKEN: "tok" }, async () => { throw new Error("down"); }),
  [{ urls: ["stun:stun.cloudflare.com:3478"] }]);

// the Worker's own fetch sends /api/signal/* to the rooms (ctx.exports.SignalRoom), and /api/m still to metrics
r = await w.fetch(new Request(B + "/health"), {}, { exports: { SignalRoom: ns } });
assert.deepEqual(await r.json(), { ok: true, protocol: 1 });
assert.equal((await w.fetch(new Request("https://mm.test/api/signalx"), {}, { exports: { SignalRoom: ns } })).status, 404);
console.log("signal api ok");
