// SPDX-License-Identifier: CC-BY-NC-4.0
// The site Worker's only code (docs/metrics.md, docs/multiplayer.md). It runs for /api/* alone
// (cloudflare.config.ts, runWorkerFirst): every game file is still served as a static asset, with no code.
//
// POST /api/m         anonymous play counts from the game, written to Workers Analytics Engine.
//                     It reads the request BODY (and its length) only: never the IP address, other headers,
//                     cookies, country or anything from request.cf. The body holds counts, the game version and
//                     fixed words; anything else is refused.
// /api/signal/*       co-op room codes (docs/multiplayer.md): the engine's signaling protocol 1
//                     (bliss/docs/signaling.md, bliss/server/signal_server.py), one Durable Object per room.
//                     It too reads only the request's path, query, body and its length: no address or cookie.

import { DurableObject } from "cloudflare:workers";   // the runtime's own module (tests/cf_workers_stub.mjs in node)

const MAX_BODY = 2048;
const VISITS = new Set(["", "new", "continue", "ngplus"]);
const BUCKETS = new Set(["", "0-5", "5-15", "15-30", "30-60", "60-120", "120+"]);
const VERSION = /^\d{1,3}\.\d{1,3}\.\d{1,4}$/;
const ROOM = /^[a-z0-9_-]{1,40}$/;
const MAX_ROOMS = 40;      // more rooms than the house has
const MAX_COUNT = 1000;    // per batch (about five minutes of play): far over what a player can do

// a whole number in [0, max], or null
function count(x, max) {
  return Number.isInteger(x) && x >= 0 && x <= max ? x : null;
}

// the checked batch, or null when anything in it is wrong (then nothing is written)
export function parse(text) {
  let b;
  try { b = JSON.parse(text); } catch { return null; }
  if (!b || typeof b !== "object" || Array.isArray(b)) return null;
  const allowed = new Set(["v", "visit", "s", "r", "h", "f", "ng", "t", "u"]);
  for (const k of Object.keys(b)) if (!allowed.has(k)) return null;
  if (typeof b.v !== "string" || !VERSION.test(b.v)) return null;
  const visit = b.visit ?? "", t = b.t ?? "";
  if (!VISITS.has(visit) || !BUCKETS.has(t)) return null;
  const s = count(b.s ?? 0, MAX_COUNT), r = count(b.r ?? 0, MAX_COUNT), h = count(b.h ?? 0, MAX_COUNT);
  const f = count(b.f ?? 0, 1), ng = count(b.ng ?? 0, 1);
  if (s === null || r === null || h === null || f === null || ng === null) return null;
  const u = b.u ?? [];
  if (!Array.isArray(u) || u.length > MAX_ROOMS) return null;
  for (const room of u) if (typeof room !== "string" || !ROOM.test(room)) return null;
  return { v: b.v, visit, t, s, r, h, f, ng, u: [...new Set(u)] };
}

// the Analytics Engine data points for a batch: one "batch" point, and one "room" point per room
export function points(p) {
  const out = [{ indexes: ["batch"], blobs: ["batch", p.v, p.visit, p.t], doubles: [p.s, p.r, p.h, p.f, p.ng] }];
  for (const room of p.u) out.push({ indexes: ["room"], blobs: ["room", p.v, room], doubles: [1] });
  return out;
}

const done = () => new Response(null, { status: 204, headers: { "cache-control": "no-store" } });

// ---- co-op room codes ------------------------------------------------------------------------------------
// The same routes and answers as bliss/server/signal_server.py (protocol 1), so the engine's shell
// (bliss/shell/bliss_net.js) needs nothing new to use them. Differences, all on purpose:
//  * one Durable Object per room code holds that room's mailboxes in memory: nothing is written to storage.
//    A room lives while its host polls it (every 300 ms); one that goes away (an idle object, a deploy) is
//    "gone" to its pollers, and a host then opens a new room by itself (signaling.md: "A room that goes away").
//  * no per-address rate limits: this Worker never reads the client's address. Each room keeps its own limits
//    (16 joiner boxes, 256 messages a box, 16 KB a request), and requests a second per room.
//  * same origin as the game (manuscriptmastery.app/api/signal), so no CORS headers: another site's page cannot
//    read the answers.
//  * /open, /room and /state answers carry ice_servers: Cloudflare's STUN, and its TURN relay when the TURN key is set
//    (env.TURN_KEY_ID + env.TURN_KEY_API_TOKEN, Worker secrets); short-lived credentials made per request.
const SIGNAL = "/api/signal";
const PROTOCOL = 1;
const MAX_PLAYERS = 4;
const CODE_ALPHABET = "ABCDEFGHJKMNPQRSTUVWXYZ23456789";
const CODE_LEN = 6;
const CODE_RE = /^[ABCDEFGHJKMNPQRSTUVWXYZ23456789]{6}$/;
const CID_RE = /^[A-Za-z0-9]{1,16}$/;
const BUILD_RE = /^[A-Za-z0-9._:-]{1,64}$/;
const SIG_MAX_BODY = 16 * 1024;
const BOX_KEEP = 256;
const MAX_SUBS = 16;
const ROOM_IDLE_MS = 30 * 60 * 1000;
const ROOM_MAX_MS = 8 * 3600 * 1000;
const ROOM_RATE = 40, ROOM_BURST = 120;          // requests a second for one room (all its players together)
const STUN = { urls: ["stun:stun.cloudflare.com:3478"] };
const TURN_TTL_S = 12 * 3600;                    // a relay credential outlives the longest room (8 h)

const json = (status, body, extra) =>
  new Response(JSON.stringify(body), { status, headers: { "content-type": "application/json", "cache-control": "no-store", ...extra } });

function randomCode() {
  const b = new Uint8Array(CODE_LEN);
  crypto.getRandomValues(b);
  let s = "";
  for (const x of b) s += CODE_ALPHABET[x % CODE_ALPHABET.length];   // 31 letters: a slight bias, harmless here
  return s;
}
function randomToken() {
  const b = new Uint8Array(18);
  crypto.getRandomValues(b);
  return btoa(String.fromCharCode(...b)).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
}
function same(a, b) {           // compare two strings in time that does not depend on where they differ
  a = String(a); b = String(b);
  let d = a.length ^ b.length;
  for (let i = 0; i < Math.max(a.length, b.length); ++i) d |= (a.charCodeAt(i) | 0) ^ (b.charCodeAt(i) | 0);
  return d === 0;
}

// the ICE servers a peer should use: STUN always, the TURN relay when its key is set and answers
export async function iceServers(env, fetcher = fetch) {
  // ICE_SERVERS: a JSON list in place of all of this, for a local run (tests/e2e_coop_worker.js: nothing leaves the machine).
  // The site sets none.
  if (env && env.ICE_SERVERS) {
    try { const l = JSON.parse(env.ICE_SERVERS); if (Array.isArray(l) && l.length) return l; } catch { /* the default */ }
  }
  if (!env || !env.TURN_KEY_ID || !env.TURN_KEY_API_TOKEN) return [STUN];
  try {
    const r = await fetcher(`https://rtc.live.cloudflare.com/v1/turn/keys/${encodeURIComponent(env.TURN_KEY_ID)}/credentials/generate-ice-servers`, {
      method: "POST",
      headers: { authorization: `Bearer ${env.TURN_KEY_API_TOKEN}`, "content-type": "application/json" },
      body: JSON.stringify({ ttl: TURN_TTL_S }),
    });
    if (!r.ok) return [STUN];
    const j = await r.json();
    const list = Array.isArray(j && j.iceServers) ? j.iceServers : j && j.iceServers ? [j.iceServers] : [];
    return list.length ? list : [STUN];
  } catch {
    return [STUN];              // no relay this time: most players still connect directly
  }
}

class Box {                     // a mailbox: messages numbered from its start; the newest BOX_KEEP kept
  constructor() { this.base = 0; this.msgs = []; }
  post(msg) {
    this.msgs.push(msg);
    if (this.msgs.length > BOX_KEEP) { const drop = this.msgs.length - BOX_KEEP; this.msgs.splice(0, drop); this.base += drop; }
    return this.base + this.msgs.length;
  }
  read(since) { return [this.msgs.slice(Math.max(0, since - this.base)), this.base + this.msgs.length]; }
  wipe() { this.base += this.msgs.length; this.msgs = []; }
}

// One room: its host's token and build, the player count, the mailboxes. In memory only (the class has
// SQLite storage, as a new Durable Object class must, and never touches it).
// Its own little protocol, from the Worker: POST https://room/<op> with a JSON body; answers {status, body}.
export class SignalRoom extends DurableObject {
  constructor(ctx, env) {
    super(ctx, env);
    this.clock = () => Date.now();      // tests replace it
    this.room = null;
    this.level = ROOM_BURST; this.at = 0;
  }
  live(now) {
    const r = this.room;
    if (r && (now - r.touched > ROOM_IDLE_MS || now - r.created > ROOM_MAX_MS)) this.room = null;
    return this.room;
  }
  limited(now) {
    if (!this.at) this.at = now;
    this.level = Math.min(ROOM_BURST, this.level + ((now - this.at) / 1000) * ROOM_RATE);
    this.at = now;
    if (this.level >= 1) { this.level -= 1; return false; }
    return true;
  }
  // is `name` this room's main box or a joiner's box (<code>-<cid>)?
  mine(name) {
    const r = this.room;
    return name === r.code || (name.startsWith(r.code + "-") && CID_RE.test(name.slice(CODE_LEN + 1)));
  }
  box(name, create) {
    const r = this.room;
    if (!this.mine(name)) return null;
    let b = r.boxes.get(name);
    if (!b && create) {
      if (r.boxes.size > MAX_SUBS) return "too many";
      b = new Box(); r.boxes.set(name, b);
    }
    return b || null;
  }
  // the room's answer to one op: [status, body]
  handle(op, q) {
    const now = this.clock();
    const r = this.live(now);
    if (op === "open") {
      if (r) return [200, { ok: false, taken: true }];
      this.room = { code: q.code, token: q.token, build: q.build, created: now, touched: now, players: 1, boxes: new Map([[q.code, new Box()]]) };
      return [200, { ok: true }];
    }
    if (this.limited(now)) return [429, { error: "slow down" }];
    if (op === "room") {
      if (!r) return [200, { ok: false, error: "no such room" }];
      if (q.build !== r.build) return [200, { ok: false, error: "version", host_build: r.build }];
      if (r.players >= MAX_PLAYERS) return [200, { ok: false, error: "full", max_players: MAX_PLAYERS }];
      r.touched = now;
      return [200, { ok: true, code: r.code }];
    }
    if (op === "state" || op === "close") {
      if (!r) return [200, { ok: false, error: "no such room" }];
      if (!same(q.token ?? "", r.token)) return [403, { error: "not the host" }];
      if (op === "close") { this.room = null; return [200, { ok: true }]; }
      const n = Number.parseInt(q.players, 10);
      if (!Number.isFinite(n)) return [400, { error: "bad players" }];
      r.players = Math.max(1, Math.min(MAX_PLAYERS, n));
      r.touched = now;
      return [200, { ok: true }];
    }
    if (op === "read") {
      if (!r || !this.mine(q.room)) return [200, { msgs: [], n: 0, gone: true }];
      const b = this.box(q.room, false);
      r.touched = now;
      if (!b) return [200, { msgs: [], n: 0 }];
      const [msgs, n] = b.read(q.since);
      return [200, { msgs, n }];
    }
    if (op === "post") {
      if (!r) return [200, { ok: false, gone: true }];
      const b = this.box(q.room, true);
      if (b === null) return [200, { ok: false, gone: true }];
      if (b === "too many") return [429, { error: "too many joiners" }];
      if (q.room === r.code && q.msg.t === "offer") {
        // the host's "a new session" on the main box: the host's alone
        if (!same(q.token ?? "", r.token)) return [403, { error: "not the host" }];
        b.wipe();
      }
      r.touched = now;
      return [200, { ok: true, n: b.post(q.msg) }];
    }
    return [404, { error: "not here" }];
  }
  async fetch(request) {
    const op = new URL(request.url).pathname.slice(1);
    const [status, body] = this.handle(op, await request.json());
    return json(status, body);
  }
}

// ask room `code`'s object; [status, body]
async function ask(rooms, code, op, q) {
  const stub = rooms.get(rooms.idFromName(code));
  const res = await stub.fetch(new Request(`https://room/${op}`, { method: "POST", body: JSON.stringify(q) }));
  return [res.status, await res.json()];
}

// the code a mailbox name belongs to ("K7QW2M" or "K7QW2M-<cid>"), or ""
function codeOf(name) {
  const code = String(name || "").slice(0, CODE_LEN);
  return CODE_RE.test(code) ? code : "";
}

export async function signal(request, env, rooms, ice = iceServers) {
  const url = new URL(request.url);
  const sub = url.pathname.slice(SIGNAL.length).replace(/^\/+|\/+$/g, "");
  if (!rooms) return json(503, { error: "busy" });
  if (request.method === "GET") {
    const q = Object.fromEntries(url.searchParams);
    if (sub === "health") return json(200, { ok: true, protocol: PROTOCOL });
    if (sub === "ice") return json(200, { ok: true, ice_servers: await ice(env) });
    if (sub === "room") {
      const code = String(q.code || "").toUpperCase();
      if (!CODE_RE.test(code)) return json(200, { ok: false, error: "no such room" });
      const [st, body] = await ask(rooms, code, "room", { build: String(q.build || "") });
      if (st === 200 && body.ok) body.ice_servers = await ice(env);
      return json(st, body);
    }
    if (sub === "") {
      const since = Number.parseInt(q.since ?? "0", 10);
      if (!Number.isFinite(since) || since < 0) return json(400, { error: "bad since" });
      const room = String(q.room || ""), code = codeOf(room);
      if (!code) return json(200, { msgs: [], n: 0, gone: true });
      const [st, body] = await ask(rooms, code, "read", { room, since });
      return json(st, body);
    }
    return json(404, { error: "not here" });
  }
  if (request.method !== "POST") return json(405, { error: "not here" }, { allow: "GET, POST" });
  const len = Number(request.headers.get("content-length") || 0);
  if (len > SIG_MAX_BODY) return json(413, { error: "too large" });
  const text = await request.text();
  if (text.length > SIG_MAX_BODY) return json(413, { error: "too large" });
  let req;
  try { req = JSON.parse(text || "{}"); } catch { return json(400, { error: "bad json" }); }
  if (!req || typeof req !== "object" || Array.isArray(req)) return json(400, { error: "bad json" });
  if (sub === "open") {
    const build = String(req.build ?? "");
    if (!BUILD_RE.test(build)) return json(400, { error: "bad build" });
    const token = randomToken();
    for (let i = 0; i < 8; ++i) {
      const code = randomCode();
      const [st, body] = await ask(rooms, code, "open", { code, token, build });
      if (st === 200 && body.ok)
        return json(200, { ok: true, code, token, protocol: PROTOCOL, max_players: MAX_PLAYERS, ice_servers: await ice(env) });
    }
    return json(503, { error: "busy" });
  }
  if (sub === "state" || sub === "close") {
    const code = String(req.code ?? "").toUpperCase();
    if (!CODE_RE.test(code)) return json(200, { ok: false, error: "no such room" });
    const [st, body] = await ask(rooms, code, sub, { token: String(req.token ?? ""), players: req.players });
    // the host's relay credentials, renewed as each joiner comes or goes (bliss/docs/signaling.md)
    if (sub === "state" && st === 200 && body.ok) body.ice_servers = await ice(env);
    return json(st, body);
  }
  if (sub === "") {
    const room = req.room, msg = req.msg;
    if (typeof room !== "string" || !msg || typeof msg !== "object" || Array.isArray(msg)) return json(400, { error: "bad message" });
    const code = codeOf(room);
    if (!code) return json(200, { ok: false, gone: true });
    const [st, body] = await ask(rooms, code, "post", { room, msg, token: String(req.token ?? "") });
    return json(st, body);
  }
  return json(404, { error: "not here" });
}

export default {
  async fetch(request, env, ctx) {
    const url = new URL(request.url);
    if (url.pathname === SIGNAL || url.pathname.startsWith(SIGNAL + "/"))
      return signal(request, env, (ctx && ctx.exports && ctx.exports.SignalRoom) || null);
    if (url.pathname !== "/api/m") return new Response("not found", { status: 404 });
    if (request.method !== "POST") return new Response(null, { status: 405, headers: { allow: "POST" } });
    const len = Number(request.headers.get("content-length") || 0);
    if (len > MAX_BODY) return done();
    const text = await request.text();
    if (text.length > MAX_BODY) return done();
    const p = parse(text);
    // a bad batch is dropped quietly: the game never retries, and the answer tells a sender nothing
    if (p && env.PLAY) for (const d of points(p)) env.PLAY.writeDataPoint(d);
    return done();
  },
};
