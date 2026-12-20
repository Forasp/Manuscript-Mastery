// SPDX-License-Identifier: CC-BY-NC-4.0
// The site Worker's only code (docs/metrics.md). It runs for /api/* alone (cloudflare.config.ts,
// runWorkerFirst): every game file is still served as a static asset, with no code.
//
// POST /api/m  anonymous play counts from the game, written to Workers Analytics Engine.
// It reads the request BODY (and its length) only: never the IP address, other headers, cookies,
// country or anything from request.cf. The body holds counts, the game version and fixed words; anything else is refused.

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

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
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
