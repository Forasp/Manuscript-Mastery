// Bliss Engine — THE STATIC BUNDLE'S FILES (2026-11-28; docs/shipping.md).
//
// A bundle made by tools/export_static.js runs from any static host, or from a zip a host
// unpacks, with no server API. Static hosts often cap or slow down many files
// and differ in how they serve compressed ones. So the bundle keeps its many small files in a
// few PACKS (data/<hash>.pack) and lists every member in a directory (data/dir-<hash>.json):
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
//   * A PACK IS NEVER READ AS ANOTHER BUILD'S (2026-12-15; docs/shipping.md ▸ A page open across a
//     release). A page stays open while its host is given a new release. Packs and the directory are
//     named by their content, so a name holds these bytes or nothing, and every answer is checked
//     against the size the directory gives. A pack that is missing or the wrong size is asked for
//     again a few times; if this page's own directory is not served either, the BUILD IS GONE:
//     window gets one 'bliss:build-gone' event (and BLISS_STATIC_API.gone), the shell tells the player,
//     and a pack that is missing fails at once from then on.
//   * A PACK THAT IS NOT READY (served empty, or with an error: a host can need minutes to have a fresh file
//     everywhere) is asked for in the background, with growing pauses, for about a quarter of an hour. Its
//     members fail at once meanwhile, so they hold up nobody else's, and when it comes the window gets a
//     'bliss:pack-back' event naming the members that failed: the shell asks for them again.
//
// window.BLISS_STATIC = { dir: 'data/dir-<hash>.json', packs: ['data/<hash>.pack', ...] }, written
// into the page's <head> by the export. Without it this script does nothing.
(function () {
  'use strict';
  const cfg = window.BLISS_STATIC;
  if (!cfg || !cfg.dir || !Array.isArray(cfg.packs)) return;
  const realFetch = window.fetch.bind(window);
  const root = new URL('.', document.baseURI);       // the bundle is the page's directory
  const at = rel => new URL(rel, root).href;

  const stats = { ranged: 0, wholePacks: 0, members: 0, bytes: 0 };
  // every member read, in order: [path, pack, offset, length] (a host without Range fetches whole packs, so
  // which packs a first load needs is a function of this list and the layout; tests/static_boot.js --reads)
  stats.reads = [];
  // WHAT THE LINE CARRIED, IN ORDER (2026-12-18; BLISS_STATIC_API.lineLog()): [ms asked, ms in (page clock), pack, bytes,
  // 'whole' | 'range' | 'heal']: every pack or span fetched, whatever the page then read of it. The first 5,000.
  const LINE = [];
  const line = (t0, name, bytes, how) => { if (LINE.length < 5000) LINE.push([Math.round(t0), Math.round(performance.now()), name, bytes, how]); };
  window.BLISS_STATIC_STATS = stats;
  // THE BUILD IS GONE: what this page asks for is no longer on its host
  const GONE = { is: false, why: '' };
  const missing = new Set();                         // packs found gone, not asked for again
  const pause = ms => new Promise(r => setTimeout(r, ms));
  const goneError = what => Object.assign(new Error(what + ': this build is no longer served'), { buildGone: true });
  const isMissing = st => st === 404 || st === 410;
  function setGone(why) {
    if (GONE.is) return;
    GONE.is = true; GONE.why = why;
    console.warn('[static] this page\'s build is no longer served (' + why + ')');
    window.dispatchEvent(new CustomEvent('bliss:build-gone', { detail: { why } }));
  }
  // is this page's own directory still served? (its name is this build's alone). A host that cannot be
  // reached, or answers with a server error, says nothing about the build: still served, as far as is known
  async function buildServed() {
    try {
      const r = await realFetch(at(cfg.dir), { cache: 'no-store' });
      if (isMissing(r.status)) return false;
      if (!r.ok) return true;
      const t = await r.json().catch(() => null);    // a host may answer a missing file with a page of its own
      return !!(t && t.files);
    } catch (e) { return true; }
  }
  const RETRY_MS = Array.isArray(cfg.retry_ms) ? cfg.retry_ms : [700, 2000];
  // run ask() until it gives something other than 'bad' (missing, or not the bytes this build has). A
  // release on its way out can answer either way for a moment, so one refusal decides nothing.
  async function insist(what, ask) {
    for (let i = 0; ; i++) {
      const r = await ask();
      if (r !== 'bad') return r;
      const last = i >= RETRY_MS.length;
      if ((last || GONE.is) && !(await buildServed())) { setGone(what); throw goneError(what); }
      if (last) throw new Error(what + ': missing from the host, or not the size this build has');
      await pause(RETRY_MS[i]);
    }
  }

  // THE PACKS NOT READY: pack -> { files that failed for it }. One asker each, at pauses of HEAL_S seconds
  const HEAL_S = Array.isArray(cfg.heal_s) ? cfg.heal_s : [1, 2, 4, 8, 15, 30, ...Array(14).fill(60)];
  const bad = new Map();
  stats.packsBad = 0; stats.packsBack = 0;
  async function heal(p) {
    if (bad.has(p) || whole.has(p) || GONE.is) return;
    const b = { files: new Set() };
    bad.set(p, b); stats.packsBad++;
    const name = cfg.packs[p], size = sizeOf(p);
    console.warn('[static] ' + name + ' is not ready on the host: asked for again in the background');
    for (const s of HEAL_S) {
      await pause(s * 1000);
      let back = false;
      try {
        // (one byte, where the host answers ranges: its Content-Range gives the pack's size; else the pack itself)
        const t0 = performance.now();
        const r = await realFetch(at(name), range ? { cache: 'no-store', headers: { Range: 'bytes=0-0' } } : { cache: 'no-store' });
        if (r.status === 206) { const t = /\/(\d+)\s*$/.exec(r.headers.get('Content-Range') || ''); await r.arrayBuffer(); back = !size || !t || +t[1] === size; }
        else if (r.ok) {
          const all = await r.arrayBuffer();
          line(t0, name, all.byteLength, 'heal');
          back = size ? all.byteLength === size : all.byteLength > 0;
          if (back) { stats.wholePacks++; whole.set(p, Promise.resolve(all)); held.set(p, all.byteLength); }
        } else if (isMissing(r.status) && !(await buildServed())) { setGone(name); break; }
      } catch (e) { /* not reached: asked again */ }
      if (back) {
        bad.delete(p); stats.packsBack++;
        console.log('[static] ' + name + ' is back (' + b.files.size + ' files waited for it)');
        window.dispatchEvent(new CustomEvent('bliss:pack-back', { detail: { files: [...b.files] } }));
        return;
      }
    }
    bad.delete(p);                                   // given up, or gone: the next read asks for itself
  }

  let dirP = null, D = null;
  const dir = () => dirP || (dirP = insist(cfg.dir, async () => {
    const r = await realFetch(at(cfg.dir));
    if (isMissing(r.status)) return 'bad';
    if (!r.ok) throw new Error('bundle directory ' + cfg.dir + ': HTTP ' + r.status);
    const t = await r.json().catch(() => null);
    return t && t.files ? t : 'bad';
  }).then(d => (D = d), e => { dirP = null; throw e; }));
  const sizeOf = p => (D && D.sizes && D.sizes[p]) || 0;   // 0: a bundle from before the sizes were listed

  // RANGE OR WHOLE. null: not known yet (the first request finds out, alone).
  let range = cfg.range === false ? false : null;
  let probe = null;
  const whole = new Map();                           // pack -> Promise<ArrayBuffer>
  const held = new Map();                            // pack -> its bytes, once in (BLISS_STATIC_API.heldBytes: the app's memory)

  // WHOLE PACKS, IN TURN (2026-12-16; docs/shipping.md ▸ Whole packs, in turn). A room's packs all asked for at once share
  // the line, so the first one, which holds what is drawn first, comes no sooner than the last. At most PACKS_MAX are on
  // their way; the rest wait, and the next one is, in this order:
  //   0  a pack outside the first load that the page reads a file of now (these may be PACKS_URGENT on their way);
  //   1  the first load's packs, in the order the export laid them out, whoever asks: a clip asked for early does not
  //      bring the last of them before the meshes;
  //   2  a pack of which the page reads only files it marked { priority: 'low' } (a material's detail maps);
  //   3  a drawn room's pack that nothing reads yet, 4 a next room's;
  //   5  the first load's, once a room that is no start room is drawn (a save continued elsewhere) and nothing reads them.
  const PACKS_MAX = Math.max(1, +cfg.packs_at_once || 3), PACKS_URGENT = PACKS_MAX + 2;
  const turns = new Map();                           // pack -> { go, seq, read, low, room }: waiting for its turn
  let packsActive = 0, turnSeq = 0, elsewhere = false;
  stats.packsAtOnce = 0;
  function turnOf(p, w) {
    const first = p < ((D && D.first_packs) || 0);
    if (first && (w.read || !elsewhere)) return 1;
    if (w.read) return 0;
    if (w.low) return 2;
    return first ? 5 : w.room > 0 ? 4 : 3;
  }
  // ONLY WHAT THE WAIT IS FOR (2026-12-18; rhi_lighting.js > holdExtras): while the drawn rooms' own files are still coming,
  // a pack goes out only when a file in it is read (turns 0 and 1 asked by a read); the rest wait, then go on in their turn
  const holding = () => { try { return !!(window.BLISS_HOLD_EXTRAS && window.BLISS_HOLD_EXTRAS()); } catch (e) { return false; } };
  stats.packsHeld = 0;
  function nextPacks() {
    while (turns.size && packsActive < PACKS_URGENT) {
      let best = -1, b = null, bt = 9;
      const hold = holding();
      for (const [p, w] of turns) {
        if (hold && !w.read) { if (!w.heldOnce) { w.heldOnce = true; stats.packsHeld++; } continue; }
        const t = turnOf(p, w);
        if (t < bt || (t === bt && (t === 1 ? p < best : w.seq < b.seq))) { best = p; b = w; bt = t; }
      }
      if (best < 0) return;
      if (bt > 0 && packsActive >= PACKS_MAX) return;
      turns.delete(best);
      packStarts();
      b.go();
    }
  }
  function packStarts() { packsActive++; if (packsActive > stats.packsAtOnce) stats.packsAtOnce = packsActive; }
  function packEnds() { packsActive--; nextPacks(); }
  // who wants a waiting pack: 'read', 'low', or a room's prefetch (its prio)
  function wanted(p, how) {
    const w = turns.get(p);
    if (!w) return;
    if (how === 'read') w.read = true; else if (how === 'low') w.low = true; else w.room = Math.min(w.room, how);
  }
  // a whole pack, checked; `r`: an answer already on its way (a host that ignored Range), which waits for no turn
  function wholePack(p, r, how = 'read') {
    if (!whole.has(p)) {
      const name = cfg.packs[p];
      const ask = async () => {
        if (missing.has(p)) return 'bad';
        const t0 = performance.now();
        const q = r || await realFetch(at(name));
        r = null;
        if (isMissing(q.status)) return 'bad';
        if (!q.ok) throw new Error(name + ': HTTP ' + q.status);
        const b = await q.arrayBuffer();
        line(t0, name, b.byteLength, 'whole');
        return sizeOf(p) && b.byteLength !== sizeOf(p) ? 'bad' : b;
      };
      let turn = null;
      if (r) packStarts();
      else turn = new Promise(go => turns.set(p, { go, seq: turnSeq++, read: false, low: false, room: 9 }));
      const fetched = () => { stats.wholePacks++; return insist(name, ask).finally(packEnds); };
      const got = turn ? turn.then(fetched) : fetched();
      whole.set(p, got);
      got.then(b => { if (whole.get(p) === got && b && b.byteLength) held.set(p, b.byteLength); }, () => {});
      // a failure is not kept: the next read asks again (a pack of a build that is gone: not asked for again)
      got.catch(e => { if (e.buildGone) missing.add(p); if (whole.get(p) === got) { whole.delete(p); held.delete(p); } });
    }
    wanted(p, how);
    // (after this round of asking: a room's packs, or a frame's files, are all in line before the first is picked)
    if (turns.size) Promise.resolve().then(nextPacks);
    return whole.get(p);
  }
  // [off, off + len) of a pack by Range: the bytes, or null when the host does not do ranges as asked (then
  // the whole pack is on its way)
  async function ranged(p, off, len) {
    const name = cfg.packs[p];
    return insist(name, async () => {
      if (missing.has(p)) return 'bad';
      const t0 = performance.now();
      const r = await realFetch(at(name), { headers: { Range: 'bytes=' + off + '-' + (off + len - 1) } });
      if (r.status === 206) {
        const total = /\/(\d+)\s*$/.exec(r.headers.get('Content-Range') || '');
        if (total && sizeOf(p) && +total[1] !== sizeOf(p)) return 'bad';
        const b = await r.arrayBuffer();
        line(t0, name + '@' + off, b.byteLength, 'range');
        if (b.byteLength === len) { range = true; return b; }
        range = false;                               // a 206 of another length: trust nothing partial
        return null;
      }
      if (isMissing(r.status) || r.status === 416) return 'bad';
      if (!r.ok) throw new Error(name + ': HTTP ' + r.status);
      range = false;                                 // 200: the host sent the whole pack: kept, checked
      wholePack(p, r);
      return null;
    }).catch(e => { if (e.buildGone) missing.add(p); throw e; });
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
    s.data = ranged(p, off, len).then(async b => b || (await wholePack(p)).slice(off, off + len))
      .then(b => { s.size = b.byteLength; spanBytes += s.size; stats.spanBytes += s.size; evict(); return b; },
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
    if (holding()) return;                           // (a read pulls its own piece meanwhile)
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
    if (!(prio > 0) && !(cfg.boot_rooms || []).includes(room)) elsewhere = true;
    for (const [p, off, len] of list) {
      if (whole.has(p)) wanted(p, prio > 0 ? prio : 0);
      if (whole.has(p) || bad.has(p) || spanOf(p, off, len)) continue;
      if (range === false) { wholePack(p, null, prio > 0 ? prio : 0).catch(() => null); continue; }
      for (const [q, o, l] of pieces(d, p, off, len)) {
        if (spanOf(q, o, l)) continue;
        (prio > 0 ? later : now).push([q, o, l]);
      }
    }
    pump();
    return true;
  }
  // what this script holds in memory: whole packs (a host without Range keeps them all) and the kept spans, against their budget
  function heldBytes() { let packs = 0; for (const b of held.values()) packs += b; return { packs, spans: spanBytes, spanBudget: budget }; }
  window.addEventListener('bliss:extras-free', () => { nextPacks(); pump(); });
  window.BLISS_STATIC_API = { prefetch, stats, heldBytes, lineLog: () => LINE.slice(), get gone() { return GONE.is; } };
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

  async function bytesOf(p, off, len, how) {
    if (bad.has(p) && !whole.has(p) && !spanOf(p, off, len)) throw new Error(cfg.packs[p] + ': not ready on the host yet');
    if (whole.has(p)) return (await wholePack(p, null, how)).slice(off, off + len);
    let s = spanOf(p, off, len);
    if (!s && range && pull(p, off, len)) { s = spanOf(p, off, len); stats.pulled = (stats.pulled || 0) + 1; }
    if (s) {
      const b = await s.data.catch(() => null);
      if (b) { s.used = performance.now(); stats.spanReads++; return b.slice(off - s.off, off - s.off + len); }
    }
    if (range === null) {
      if (probe) { await probe.catch(() => null); return bytesOf(p, off, len, how); }
      // the first request finds out alone; if it fails outright the next caller probes again
      probe = ranged(p, off, len);
      const b = await probe.finally(() => { if (range === null) probe = null; });
      if (b) { stats.ranged++; return b; }
    }
    if (range) {
      const b = await ranged(p, off, len);
      if (b) { stats.ranged++; return b; }
    }
    return (await wholePack(p, null, how)).slice(off, off + len);
  }
  async function gunzip(buf) {
    if (typeof DecompressionStream === 'undefined')
      throw new Error('this browser has no DecompressionStream (the bundle stores files gzipped)');
    return new Response(new Blob([buf]).stream().pipeThrough(new DecompressionStream('gzip'))).arrayBuffer();
  }

  window.fetch = async function (input, init) {
    const tAsk = performance.now();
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
    try { buf = await bytesOf(m[0], m[1], m[2], init && init.priority === 'low' ? 'low' : 'read'); }
    catch (e) {
      if (!(e && e.buildGone)) { heal(m[0]); if (bad.has(m[0])) bad.get(m[0]).files.add(rel); }
      throw e;
    } finally { memberInflight--; pump(); }
    if (m[3]) buf = await gunzip(buf);
    stats.members++; stats.bytes += buf.byteLength;
    // [file, pack, offset, length, asked at, in at] (page ms): when it was read, against the boot's own marks
    if (stats.reads.length < 50000) stats.reads.push([rel, m[0], m[1], m[2], Math.round(tAsk), Math.round(performance.now())]);
    return new Response(buf, { status: 200, headers: {
      'Content-Type': m[4] || 'application/octet-stream', 'Content-Length': String(buf.byteLength) } });
  };
})();
