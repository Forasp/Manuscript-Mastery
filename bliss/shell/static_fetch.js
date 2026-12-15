// Bliss Engine — THE STATIC BUNDLE'S FILES (2026-11-28; docs/shipping.md).
//
// A bundle made by tools/export_static.js runs from any static host, or from a zip a host
// unpacks, with no server API. Static hosts often cap or slow down many files
// and differ in how they serve compressed ones. So the bundle keeps its many small files in a
// few PACKS (data/<n>.pack) and lists every member in a directory (data/dir.json):
//   "published/slice.bsb": [pack, offset, length, gzip ? 1 : 0, "content type"]
// This script, loaded before anything else on the page, answers the page's own fetch() of
// any listed path from its pack. Everything else goes to the network unchanged.
//
//   * A member is read with an HTTP Range request. A host that ignores Range answers 200 with
//     the whole pack: from then on every pack is fetched whole, once, and kept. The first
//     request is made alone, so a host without Range never downloads the same pack twice.
//   * A member stored gzipped (tools/export_static.js packs a file gzipped when that saves
//     10% or more) is decompressed here (DecompressionStream). The page never depends on the
//     host's Content-Encoding, which differs between hosts and is not documented for all.
//   * Sprites stay plain files: the shells draw them through <img>, which no fetch() sees.
//
// window.BLISS_STATIC = { dir: 'data/dir.json', packs: ['data/0.pack', ...] }, written into
// the page's <head> by the export. Without it this script does nothing.
(function () {
  'use strict';
  const cfg = window.BLISS_STATIC;
  if (!cfg || !cfg.dir || !Array.isArray(cfg.packs)) return;
  const realFetch = window.fetch.bind(window);
  const root = new URL('.', document.baseURI);       // the bundle is the page's directory
  const at = rel => new URL(rel, root).href;

  let dirP = null;
  const dir = () => dirP || (dirP = realFetch(at(cfg.dir)).then(r => {
    if (!r.ok) throw new Error('bundle directory ' + cfg.dir + ': HTTP ' + r.status);
    return r.json();
  }));

  // RANGE OR WHOLE. null: not known yet (the first request finds out, alone).
  let range = cfg.range === false ? false : null;
  let probe = null;
  const whole = new Map();                           // pack -> Promise<ArrayBuffer>
  const stats = { ranged: 0, wholePacks: 0, members: 0, bytes: 0 };
  // every member read, in order: [path, pack, offset, length] (a host without Range fetches whole packs, so
  // which packs a first load needs is a function of this list and the layout; tests/static_boot.js --reads)
  stats.reads = [];
  window.BLISS_STATIC_STATS = stats;

  function wholePack(p) {
    if (!whole.has(p)) {
      stats.wholePacks++;
      whole.set(p, realFetch(at(cfg.packs[p])).then(r => {
        if (!r.ok) throw new Error(cfg.packs[p] + ': HTTP ' + r.status);
        return r.arrayBuffer();
      }));
    }
    return whole.get(p);
  }
  async function ranged(p, off, len) {
    const r = await realFetch(at(cfg.packs[p]), { headers: { Range: 'bytes=' + off + '-' + (off + len - 1) } });
    if (r.status === 206) {
      const b = await r.arrayBuffer();
      if (b.byteLength === len) { range = true; stats.ranged++; return b; }
      range = false;                                 // a 206 of another length: trust nothing partial
      return null;
    }
    if (r.ok) {                                      // 200: the host sent the whole pack
      range = false;
      stats.wholePacks++;
      const all = r.arrayBuffer();
      whole.set(p, all);
      return (await all).slice(off, off + len);
    }
    throw new Error(cfg.packs[p] + ': HTTP ' + r.status);
  }
  // ROOM BLOCKS (2026-11-28). The export lays each room's files out together, nearest the start
  // first, and lists every room's byte spans (dir.rooms: name -> [[pack, offset, length], ...]).
  // prefetch(room, prio) fetches a room's spans, one Range request each, and keeps them; a member
  // inside a kept span is read from it. prio 0 (a room being drawn) starts at once; prio 1 (a room
  // one portal away) waits until nothing more urgent is in flight. Kept spans live under a memory
  // budget (cfg.cache_mb, default 96 MB); the least recently read go first. A host without Range
  // keeps whole packs instead, as before (they are all the page has).
  const spans = [];                                  // { p, off, len, data: Promise<ArrayBuffer>, size, used }
  const budget = Math.max(8, +cfg.cache_mb || 96) * 1048576;
  let spanBytes = 0, inflight = 0;
  const later = [];                                  // prio-1 room spans waiting for a quiet moment
  stats.roomPrefetches = 0; stats.spanReads = 0; stats.spanBytes = 0; stats.evicted = 0;
  const spanOf = (p, off, len) => spans.find(s => s.p === p && off >= s.off && off + len <= s.off + s.len);
  function evict() {
    spans.sort((a, b) => a.used - b.used);
    while (spanBytes > budget && spans.length) {
      const s = spans.find(x => x.size);            // only spans that have arrived
      if (!s) break;
      spans.splice(spans.indexOf(s), 1); spanBytes -= s.size; stats.evicted++;
    }
  }
  function fetchSpan(p, off, len, queued) {
    if (spanOf(p, off, len)) return;
    const s = { p, off, len, size: 0, used: performance.now() };
    inflight++;
    s.data = realFetch(at(cfg.packs[p]), { headers: { Range: 'bytes=' + off + '-' + (off + len - 1) } }).then(async r => {
      if (r.status === 206) {
        const b = await r.arrayBuffer();
        if (b.byteLength !== len) throw new Error('short span');
        range = true;
        return b;
      }
      if (r.ok) {                                    // the host sent the whole pack: keep it whole
        range = false; stats.wholePacks++;
        const all = r.arrayBuffer(); whole.set(p, all);
        return (await all).slice(off, off + len);
      }
      throw new Error(cfg.packs[p] + ': HTTP ' + r.status);
    }).then(b => { s.size = b.byteLength; spanBytes += s.size; stats.spanBytes += s.size; evict(); return b; },
            e => { const i = spans.indexOf(s); if (i >= 0) spans.splice(i, 1); throw e; })
      .finally(() => { inflight--; if (s.queued) pinflight--; pump(); });
    s.data.catch(() => null);
    s.queued = !!queued;
    if (queued) pinflight++;
    spans.push(s);
  }
  // A drawn room's pieces wait in `now`, read PREFETCH_MAX at a time, in their order (a room's
  // meshes first): all at once they took every connection the browser gives a host, and the start
  // scene's own read queued behind megabytes of clips (8.5 s at 25 Mbit/s). A page's own read of a
  // file in a piece still waiting starts that piece at once (pull).
  const now = [];
  const PREFETCH_MAX = 2;
  let pinflight = 0;
  function pump() {
    while (now.length && pinflight < PREFETCH_MAX) { const [p, off, len] = now.shift(); fetchSpan(p, off, len, true); }
    while (!now.length && later.length && inflight === 0 && memberInflight === 0) {
      const [p, off, len] = later.shift();
      fetchSpan(p, off, len);
    }
  }
  function pull(p, off, len) {                       // the waiting piece that holds [off, off+len), started now
    for (const q of [now, later]) {
      const i = q.findIndex(([qp, qo, ql]) => qp === p && off >= qo && off + len <= qo + ql);
      if (i >= 0) { const [qp, qo, ql] = q.splice(i, 1)[0]; fetchSpan(qp, qo, ql, true); return true; }
    }
    return false;
  }
  let memberInflight = 0;
  // A ROOM'S SPAN IN PIECES (2026-11-28): one Range request for a whole room block made every file
  // in it wait for the last byte (one game's start room is a 35 MB block). Cut into pieces of about
  // PIECE bytes, at file boundaries (a file is never split), read in order: a room's meshes and
  // materials come first in its block (export_static.js), so they are in while its clips still load.
  const PIECE = 4 * 1048576;
  let ends = null;                                   // pack -> sorted member ends
  function pieces(d, p, off, len) {
    if (!ends) {
      ends = new Map();
      for (const m of Object.values(d.files || {})) { if (!ends.has(m[0])) ends.set(m[0], []); ends.get(m[0]).push(m[1] + m[2]); }
      for (const v of ends.values()) v.sort((a, b) => a - b);
    }
    const e = ends.get(p) || [], out = [];
    let at = off;
    const stop = off + len;
    while (at < stop) {
      let cut = stop;
      if (stop - at > PIECE) {                         // the first member end at or past at + PIECE
        let lo = 0, hi = e.length;
        while (lo < hi) { const mid = (lo + hi) >> 1; if (e[mid] < at + PIECE) lo = mid + 1; else hi = mid; }
        if (lo < e.length && e[lo] < stop) cut = e[lo];
      }
      out.push([p, at, cut - at]);
      at = cut;
    }
    return out;
  }
  async function prefetch(room, prio) {
    const d = await dir();
    const list = d.rooms && d.rooms[room];
    if (!list) return false;
    stats.roomPrefetches++;
    for (const [p, off, len] of list) {
      if (whole.has(p) || spanOf(p, off, len)) continue;
      if (range === false) { wholePack(p); continue; }
      for (const [q, o, l] of pieces(d, p, off, len)) {
        if (spanOf(q, o, l)) continue;
        (prio > 0 ? later : now).push([q, o, l]);
      }
    }
    pump();
    return true;
  }
  window.BLISS_STATIC_API = { prefetch, stats };
  // THE START ROOMS AT ONCE (2026-11-28; docs/shipping.md ▸ Boot): the export names them, so their
  // blocks are read now, while the wasm compiles and the engine starts, instead of once the start
  // scene is built and asks (game.html ▸ streamPrefetchRooms then finds them here)
  // — once the first read (the wasm's) has found out whether the host answers Range: before that,
  // several spans at once from a host that ignores it would each download a whole pack
  stats.bootRooms = 0;
  (async () => {
    const rooms = cfg.boot_rooms || [];
    if (!rooms.length) return;
    for (let i = 0; range === null && i < 2000; i++) { if (probe) await probe.catch(() => null); else await new Promise(r => setTimeout(r, 5)); }
    for (const room of rooms) { stats.bootRooms++; prefetch(room, 0).catch(() => {}); }
  })();

  async function bytesOf(p, off, len) {
    if (whole.has(p)) return (await whole.get(p)).slice(off, off + len);
    let s = spanOf(p, off, len);
    if (!s && range && pull(p, off, len)) { s = spanOf(p, off, len); stats.pulled = (stats.pulled || 0) + 1; }
    if (s) {
      const b = await s.data.catch(() => null);
      if (b) { s.used = performance.now(); stats.spanReads++; return b.slice(off - s.off, off - s.off + len); }
    }
    if (range === null) {
      if (probe) { await probe.catch(() => null); return bytesOf(p, off, len); }
      // the first request finds out alone; if it fails outright the next caller probes again
      probe = ranged(p, off, len);
      const b = await probe.finally(() => { if (range === null) probe = null; });
      if (b) return b;
    }
    if (range) {
      const b = await ranged(p, off, len);
      if (b) return b;
    }
    return (await wholePack(p)).slice(off, off + len);
  }
  async function gunzip(buf) {
    if (typeof DecompressionStream === 'undefined')
      throw new Error('this browser has no DecompressionStream (the bundle stores files gzipped)');
    return new Response(new Blob([buf]).stream().pipeThrough(new DecompressionStream('gzip'))).arrayBuffer();
  }

  window.fetch = async function (input, init) {
    const method = (init && init.method) || (input && typeof input === 'object' && input.method) || 'GET';
    const url = typeof input === 'string' ? input : (input instanceof URL ? input.href : input && input.url);
    let u = null;
    try { u = new URL(url, document.baseURI); } catch (e) { u = null; }
    if (!u || method.toUpperCase() !== 'GET' || u.origin !== root.origin || !u.pathname.startsWith(root.pathname))
      return realFetch(input, init);
    let rel = u.pathname.slice(root.pathname.length);
    try { rel = decodeURIComponent(rel); } catch (e) { /* as written */ }
    const d = await dir();
    const m = d.files && d.files[rel];
    if (!m) return realFetch(input, init);           // not in a pack: the host answers (a 404 stays one)
    memberInflight++;
    let buf;
    try { buf = await bytesOf(m[0], m[1], m[2]); } finally { memberInflight--; pump(); }
    if (m[3]) buf = await gunzip(buf);
    stats.members++; stats.bytes += buf.byteLength;
    if (stats.reads.length < 50000) stats.reads.push([rel, m[0], m[1], m[2]]);
    return new Response(buf, { status: 200, headers: {
      'Content-Type': m[4] || 'application/octet-stream', 'Content-Length': String(buf.byteLength) } });
  };
})();
