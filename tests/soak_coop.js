// CO-OP SOAK AT THE HOUSE'S SIZE: a host and three joiners, each its own Microsoft Edge, for --minutes of
// seeded random play (GDD §4.9; bliss/docs/networking.md). Every bot plays from ITS OWN page, by game command:
//
//   walking (OP_INTENT, a few seconds in a random direction), going room to room (through a door: OP_GOTO beside
//   it, OP_GRAB on it; or the debug door, OP_GOTO into another room), picking books up and shelving them (OP_GRAB,
//   OP_PLACE on a slot of the room), dropping them (OP_PLACE -1), bagging (OP_BAG_PUT / OP_BAG_TAKE), holding a
//   CURSED book for a while, casting spells (OP_CAST, every spell of the catalogue, on a book or on itself), puzzles
//   (OP_GRAB on a device; the host buys hints, OP_HINT), reading (OP_READ)
//
// and on a timeline: three drop-ins at the start; every few minutes a joiner LEAVES (in turn: a polite leave, its
// browser killed) and REJOINS from a new browser; the host's game PAUSE (OP_PAUSE) and the engine's HOLD
// (world_set_sim_paused); the host's QUICK SAVE mid-session; and late on, everyone leaves, the host QUICK LOADS the
// save (the house must be as it was saved), and everyone drops back in.
//
// TRACKED, every minute, into <out>/soak.jsonl: each peer's tick, phase, frame time (p50 / p95 / max between frames),
// long tasks, JS heap and wasm memory, objects; the host's snapshot and join package sizes; a four-way hash check (16
// ticks, every peer in play); and at every moment a desync watch that names the differing component types (engine
// desync forensics). Every join is timed. A summary table at the end.
//
//   node tests/soak_coop.js [--minutes 40] [--seed 1] [--web build/web/bliss] [--out build/logs/soak] [--no-publish] [--autosave]
//
// The seed decides every bot's every choice (and the timeline is fixed), so a failure can be re-run. Edge only.
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
// NO REAL POINTER LOCK (design ruling, 2026-11-29): L.launch stubs every context (tests/lib/no_real_pointer_lock.js);
// every game URL also carries ?nolock=1, so the game never asks for one.
const noLock = q => (q && q.length ? q + '&' : '?') + 'nolock=1';
const { game } = L;

const OPS = { INTENT: 100, GRAB: 101, PLACE: 102, READ: 104, BAG_PUT: 112, BAG_TAKE: 113, CAST: 116, GOTO: 120, PAUSE: 122, HINT: 123 };
const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const EDGE = L.edge();
const MINUTES = +L.arg('minutes', '40');
const SEED = +L.arg('seed', '1');
const OUT = path.resolve(L.arg('out', path.join(L.ROOT, 'build', 'logs', 'soak', `seed${SEED}-${new Date().toISOString().replace(/[:.]/g, '-')}`)));
fs.mkdirSync(OUT, { recursive: true });
const JSONL = path.join(OUT, 'soak.jsonl');
const r = L.reporter();
const T0 = Date.now();
const elapsed = () => (Date.now() - T0) / 60000;
const secs = ms => (ms / 1000).toFixed(1);
const log = rec => fs.appendFileSync(JSONL, JSON.stringify({ t: +elapsed().toFixed(3), ...rec }) + '\n');
const fnv = s => { let h = 2166136261; for (const c of Buffer.from(s, 'utf8')) h = Math.imul(h ^ c, 16777619) >>> 0; return h || 1; };
const mulberry = a => () => { a |= 0; a = (a + 0x6D2B79F5) | 0; let t = Math.imul(a ^ (a >>> 15), 1 | a); t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t; return ((t ^ (t >>> 14)) >>> 0) / 4294967296; };
const sleep = ms => new Promise(res => setTimeout(res, ms));

// every page: drop-in phases, long tasks, the time between frames, the package's two ends, desync forensics
const RECORDER = () => {
  window.__phases = []; window.__long = []; window.__frames = []; window.__net_t = [];
  let last = '', armed = false, prev = 0, focused = false;
  const frame = t => { if (prev) window.__frames.push(t - prev); prev = t; if (window.__frames.length > 20000) window.__frames.splice(0, 10000); requestAnimationFrame(frame); };
  requestAnimationFrame(frame);
  setInterval(() => {
    try {
      if (!armed && typeof engineReady !== 'undefined' && engineReady) {
        armed = true;
        if (Module._bliss_hash_parts_enable) Module._bliss_hash_parts_enable(1, -1);
        for (const name of ['_bliss_net_package_write', '_bliss_net_package_write_delta', '_bliss_net_package_load']) {
          const f = Module[name];
          if (f) Module[name] = (...a) => { const t = performance.now(); const v = f(...a); window.__net_t.push([name, Math.round(performance.now() - t), v, Date.now()]); return v; };
        }
      }
      // FOCUS (bliss_hash_focus_set, engine 2026-11-30): the types a desync has shown so far, kept one
      // instance at a time, so the watch can name the entities that differ (ids from the parts' names)
      if (armed && !focused && Module._bliss_hash_focus_set && Module._bliss_current_tick() > 2) {
        const pj = JSON.parse(UTF8ToString(Module._bliss_hash_parts_json(Module._bliss_current_tick() - 1)));
        if (pj.parts) {
          focused = true;
          const want = ['RegionOccupant', 'MMPlayer', 'RigidBody', 'MMItem'];
          window.__focus = want.map(n => (pj.parts.find(q => q[1] === n) || [-1])[0]);
          window.__focus.forEach((id, i) => Module._bliss_hash_focus_set(i, id));
        }
      }
      if (!window.netInfo) return;
      const p = netInfo().phase;
      if (p !== last) { last = p; window.__phases.push([p, Date.now()]); }
    } catch (e) { /* not booted */ }
  }, 20);
  try { new PerformanceObserver(l => { for (const e of l.getEntries()) window.__long.push([Math.round(performance.timeOrigin + e.startTime), Math.round(e.duration)]); }).observe({ type: 'longtask', buffered: true }); } catch (e) { /* none */ }
};

(async () => {
  const writing = L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const room = 'mmsoak' + SEED + Math.floor(Math.random() * 1e6);
  const browsers = new Set();
  const peers = {};                                 // tag → page (present ones)
  const joins = [];
  const counts = {};
  const bump = k => { counts[k] = (counts[k] || 0) + 1; };
  const desyncs = [];
  let stop = false;

  async function openPeer(tag, query) {
    const b = await L.launch(EDGE);
    browsers.add(b);
    const ctx = await b.newContext({ viewport: { width: 960, height: 540 } });
    await ctx.addInitScript(RECORDER);
    // straight into play: no title (its menu took the 5 and 9 keys: "no Saved", round 1 2026-11-30), and the
    // developer keys on (the game answers 9, quick load, only in dev mode: mm.dev=1)
    await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.title', 'skip'); localStorage.setItem('bliss:persist:mm.dev', '1'); } catch (e) {} });
    const p = await ctx.newPage();
    p.tag = tag; p.browser = b; p.logs = [];
    p.on('pageerror', e => r.fail(`${tag}: page error: ${e.message}`));
    p.on('console', m => {
      const s = m.text();
      if (/\[net\]|\[bliss\] (joined|resynced|sim hold)/.test(s)) p.logs.push([Date.now(), s]);
      if (m.type() === 'error') r.fail(`${tag}: console error: ${s.slice(0, 240)}`);
    });
    const polls = require('./lib/signal_polls.js')(p, tag + ': ', r);
    p.on('requestfailed', q => { if (!p.closing && !polls(q)) r.fail(`${tag}: request failed: ${q.url().replace(srv.base, '')} (${(q.failure() || {}).errorText})`); });
    p.on('response', q => { if (q.status() >= 400) r.fail(`${tag}: HTTP ${q.status()}: ${q.url().replace(srv.base, '')}`); });
    p.opened = Date.now();
    await p.goto(srv.base + '/game.html' + noLock(query));
    return p;
  }
  const waitFor = async (p, fn, a, what, timeout = 120000) => {
    try { await p.waitForFunction(fn, a, { timeout }); return true; }
    catch (e) { r.fail(`${p.tag}: ${what} (${e.message.split(/\r?\n/)[0]}) ${JSON.stringify(await p.evaluate(() => window.netInfo && netInfo()).catch(() => '(gone)'))}`); return false; }
  };
  const playing = () => Object.values(peers).filter(p => !p.leaving);
  async function hashesAgree(label) {
    const ps = playing();
    if (ps.length < 2) return true;
    const ticks = await Promise.all(ps.map(p => p.evaluate(() => Module._bliss_current_tick()).catch(() => -1)));
    const top = Math.max(...ticks) + 16;
    for (const p of ps) if (!await waitFor(p, t => Module._bliss_current_tick() >= t, top, 'reach tick ' + top, 60000)) return false;
    const rows = await Promise.all(ps.map(p => p.evaluate(t => { const o = []; for (let k = t - 15; k <= t; k++) o.push(Module._bliss_tick_hash_hi(k) + ':' + Module._bliss_tick_hash_lo(k)); return o.join(','); }, top)));
    const okAll = rows.every(x => x === rows[0]);
    if (!okAll) r.fail(`${label}: HASH MISMATCH over ticks ${top - 15}..${top} among ${ps.map(p => p.tag).join(', ')}`);
    return okAll;
  }

  // ---- the house's map, read once from the host (entity ids are the same on every peer) ----
  async function mapHouse(H) {
    return H.evaluate(() => {
      const V = Module._bliss_entity_view() / 4, F = Module.HEAPF32;
      const pos = e => [F[V + e * 10], F[V + e * 10 + 1], F[V + e * 10 + 2]];
      const str = (t, e, f) => UTF8ToString(Module._bliss_table_str(Module._bliss_comp_get(t, e, f)));
      const of = n => (COMPID[n] ? COMPID[n][0] : -1);
      const each = (n, fn) => { const t = of(n); if (t < 0) return; for (let i = 0, c = Module._bliss_comp_count(t); i < c; i++) fn(Module._bliss_comp_instance_entity(t, i), t); };
      const rooms = [];
      each('MMRoom', (e, t) => {
        const fi = COMPID.MMRoom[1];
        const half = ['half_x', 'half_y', 'half_z'].map(k => Module._bliss_comp_get(t, e, fi[k]) / 1000);
        const c = fi.centred !== undefined && Module._bliss_comp_get(t, e, fi.centred) > 0 ?     // (the room's group: its box's middle authored)
          ['centre_x', 'centre_y', 'centre_z'].map(k => Module._bliss_comp_get(t, e, fi[k]) / 1000) : pos(e);
        rooms.push({ e, id: str(t, e, fi.room_id), c, half });
      });
      const items = [], slots = [], doors = [], uses = [];
      each('MMItem', (e, t) => items.push({ e, id: str(t, e, 0) }));
      each('MMSlot', (e, t) => slots.push({ e, room: str(t, e, COMPID.MMSlot[1].room) }));
      each('MMDoor', e => doors.push({ e, p: pos(e) }));
      each('MMUse', e => uses.push({ e, p: pos(e) }));
      return { rooms, items, slots, doors, uses, objects: Module._bliss_object_count() };
    });
  }
  const inRoom = (rm, p) => Math.abs(p[0] - rm.c[0]) <= rm.half[0] && Math.abs(p[2] - rm.c[2]) <= rm.half[2] && Math.abs(p[1] - rm.c[1]) <= rm.half[1] + 3;
  const roomAt = (house, p) => { let best = null; for (const rm of house.rooms) if (inRoom(rm, p) && (!best || rm.half[0] * rm.half[2] < best.half[0] * best.half[2])) best = rm; return best; };
  async function positions(p, es) {
    return p.evaluate(es => { const V = Module._bliss_entity_view() / 4, F = Module.HEAPF32; return es.map(e => [F[V + e * 10], F[V + e * 10 + 1], F[V + e * 10 + 2]]); }, es);
  }
  const bodyOf = (p, slot) => p.evaluate(slot => {
    const c = COMPID.MMPlayer; if (!c) return -1;
    const t = c[0], f = c[1];
    for (let i = 0, n = Module._bliss_comp_count(t); i < n; i++) {
      const e = Module._bliss_comp_instance_entity(t, i);
      if (!Module._bliss_object_active(e)) continue;
      const host = Module._bliss_comp_get(t, e, f.is_host) > 500, peer = Module._bliss_comp_get(t, e, f.peer);
      if (slot === 0 ? host : (!host && peer === slot)) return e;
    }
    return -1;
  }, slot);

  // ---- a join, timed ----
  async function join(tag) {
    const before = Date.now();
    const J = await openPeer(tag, '?join=' + room);
    J.leaving = true;                              // not in play until it is
    peers[tag] = J;
    const okJ = await waitFor(J, () => window.netInfo && netInfo().phase === 'playing', null, 'drop in', 240000);
    const ph = await J.evaluate(() => window.__phases).catch(() => []);
    const at = n => { const x = ph.find(q => q[0] === n); return x ? x[1] : 0; };
    const jl = (await J.evaluate(() => window.__net_t).catch(() => [])).filter(q => q[0] === '_bliss_net_package_load').pop() || [0, -1, 0];
    const hw = (await peers.host.evaluate(() => window.__net_t).catch(() => [])).filter(q => q[0] === '_bliss_net_package_write' && q[3] >= before).shift() || [0, -1, 0];
    const kb = +(((J.logs.find(l => /joined a session/.test(l[1])) || [0, ''])[1].match(/\((\d+) KB\)/) || [0, 0])[1]);
    const rec = { tag, t: +elapsed().toFixed(2), ok: okJ, boot: at('joining') ? (at('joining') - J.opened) / 1000 : -1,
                  total: at('playing') ? (at('playing') - (at('joining') || J.opened)) / 1000 : -1, kb, write: hw[1], load: jl[1],
                  slot: okJ ? await J.evaluate(() => netInfo().slot) : -1,
                  // each drop-in phase's length (s), in order: where a slow join spends its time
                  phases: ph.map((q, i) => [q[0], +(((ph[i + 1] ? ph[i + 1][1] : (at('playing') || q[1])) - q[1]) / 1000).toFixed(1)]) };
    joins.push(rec);
    log({ ev: 'join', ...rec });
    if (okJ) {
      J.slot = rec.slot;
      for (let i = 0; i < 40 && (J.body = await bodyOf(J, J.slot)) < 0; i++) await sleep(250);
      J.leaving = false;
      r.ok(`${tag} joined as slot ${rec.slot} (body ${J.body}) in ${rec.total.toFixed(1)} s after its boot; package ${kb} KB, written in ${rec.write} ms, loaded in ${rec.load} ms; phases ${rec.phases.map(q => q[0] + ' ' + q[1]).join(', ')}`);
    }
    return J;
  }
  async function leave(tag, how) {
    const J = peers[tag];
    if (!J) return;
    J.leaving = true;
    J.closing = true;
    if (how === 'polite') { await J.evaluate(() => netSession().leave()).catch(() => {}); await sleep(500); }
    await J.browser.close().catch(() => {});
    browsers.delete(J.browser);
    delete peers[tag];
    const H = peers.host;
    if (J.slot > 0) await waitFor(H, s => !Module._bliss_net_member(s), J.slot, `see ${tag} leave`, 60000);
    const reason = await H.evaluate(s => (Module._bliss_net_leave_reason ? Module._bliss_net_leave_reason(s) : -1), J.slot);
    log({ ev: 'leave', tag, how, reason });
    bump('leave_' + how);
    r.ok(`${tag} left (${how}); the host read leave reason ${reason} (${how === 'polite' ? 'want 0, goodbye' : 'want 1, lost'})`);
    if (reason !== (how === 'polite' ? 0 : 1)) r.fail(`${tag}'s leave reason ${reason} after a ${how} leave`);
  }

  // ---- the desync watch ----
  // the entities of focused type `type` whose hashes differ between pages p and q at tick d (null if not focused)
  const entityDiff = async (p, q, d, type) => {
    const read = pg => pg.evaluate(([t, ty]) => {
      const slot = (window.__focus || []).indexOf(ty);
      if (slot < 0 || !Module._bliss_hash_focus_slot_json) return null;
      return JSON.parse(UTF8ToString(Module._bliss_hash_focus_slot_json(t, slot)));
    }, [d, type]).catch(() => null);
    const A = await read(p), B = await read(q);
    if (!A || !B || A.missing || B.missing) return null;
    const mb = new Map(B.inst.map(x => [x[0], x]));
    const out = [];
    for (const x of A.inst) {
      const y = mb.get(x[0]);
      if (y && y[1] === x[1] && y[2] === x[2]) { mb.delete(x[0]); continue; }
      out.push({ e: x[0], what: !y ? 'only here' : (y[1] !== x[1] ? 'xf' : '') + (y[2] !== x[2] ? (y[1] !== x[1] ? '+state' : 'state') : '') });
      mb.delete(x[0]);
    }
    for (const y of mb.values()) out.push({ e: y[0], what: 'only there' });
    const pos = (pg, e) => pg.evaluate(e => Module._bliss_object_alive(e) ? [0, 1, 2].map(a => Module._bliss_object_get_pos_milli(e, a)).join(',') + ' p' + Module._bliss_object_parent(e) : 'gone', e).catch(() => '?');
    for (const o of out.slice(0, 12)) {
      o.name = await p.evaluate(e => UTF8ToString(Module._bliss_object_name(e)), o.e).catch(() => '?');
      o.here = await pos(p, o.e); o.there = await pos(q, o.e);
    }
    return out;
  };
  const watch = (async () => {
    const seen = new Set();
    while (!stop) {
      for (const p of Object.values(peers)) {
        const d = await p.evaluate(() => (window.netInfo ? netInfo().desync : -1)).catch(() => -1);
        if (typeof d !== 'number' || d < 0 || seen.has(p.tag + d)) continue;   // (no number before the engine is up)
        seen.add(p.tag + d);
        const parts = async q => JSON.parse(await q.evaluate(t => (Module._bliss_hash_parts_json ? UTF8ToString(Module._bliss_hash_parts_json(t)) : '{"missing":1}'), d).catch(() => '{"missing":1}'));
        const mine = await parts(p), out = [], focus = [];
        for (const q of Object.values(peers)) {
          if (q === p) continue;
          const th = await parts(q);
          if (mine.missing || th.missing) { out.push(`${q.tag}: parts missing`); continue; }
          const dp = mine.parts.filter((a, i) => { const b = th.parts[i]; return !b || a[2] !== b[2] || a[3] !== b[3]; });
          const diff = dp.map(a => { const b = th.parts.find(x => x[0] === a[0]) || []; return a[1] + (a[2] !== b[2] ? ' (xf)' : '') + (a[3] !== b[3] ? ' (state)' : ''); });
          out.push(`${q.tag}: ${diff.join(', ') || 'no part differs'}`);
          // which ENTITIES (the focused types): each one's transform / state hash at that tick, both pages
          for (const a of dp) {
            const ents = await entityDiff(p, q, d, a[0]);
            if (ents) { focus.push({ vs: q.tag, type: a[1], ents }); out.push(`  ${a[1]} vs ${q.tag}: ${ents.slice(0, 6).map(x => `${x.e} "${x.name}" ${x.what} at ${x.here} / ${x.there}`).join('; ') || 'none listed'}`); }
          }
        }
        desyncs.push({ tag: p.tag, tick: d, t: elapsed(), diff: out });
        log({ ev: 'desync', tag: p.tag, tick: d, diff: out, focus });
        r.fail(`DESYNC on ${p.tag} at tick ${d} (minute ${elapsed().toFixed(1)}, seed ${SEED}): ${out.join('; ')}`);
      }
      await sleep(300);
    }
  })();

  // ---- the bots ----
  let house = null, cursed = [], spells = [], puzzleCount = 0;
  const itemsByRoom = new Map(), slotsByRoom = new Map(), doorsByRoom = new Map(), usesByRoom = new Map();
  async function bucket(H) {
    house = await mapHouse(H);
    const ip = await positions(H, house.items.map(i => i.e));
    itemsByRoom.clear(); doorsByRoom.clear(); usesByRoom.clear(); slotsByRoom.clear();
    house.items.forEach((it, k) => { const rm = roomAt(house, ip[k]); if (rm) { if (!itemsByRoom.has(rm.id)) itemsByRoom.set(rm.id, []); itemsByRoom.get(rm.id).push(it.e); } });
    // slots by where they are, like the books (a slot's "room" field and an MMRoom's id are not the same strings)
    const sp = await positions(H, house.slots.map(s => s.e));
    house.slots.forEach((s, k) => { const rm = roomAt(house, sp[k]); if (rm) { if (!slotsByRoom.has(rm.id)) slotsByRoom.set(rm.id, []); slotsByRoom.get(rm.id).push(s.e); } });
    for (const [list, map] of [[house.doors, doorsByRoom], [house.uses, usesByRoom]])
      for (const d of list) { const rm = roomAt(house, d.p); if (rm) { if (!map.has(rm.id)) map.set(rm.id, []); map.get(rm.id).push(d.e); } }
    if (cursedIds) cursed = house.items.filter(i => cursedIds.has(i.id)).map(i => i.e);
  }
  let cursedIds = null;
  const pick = (rng, a) => (a && a.length ? a[Math.floor(rng() * a.length)] : undefined);
  async function botStep(p, rng) {
    const body = p.body;
    if (body === undefined || body < 0) return;
    const [here] = await positions(p, [body]);
    const rm = roomAt(house, here);
    const rid = rm ? rm.id : null;
    const cmd = (op, a = 0, b = 0, c = 0) => game.cmd(p, op, body, a, b, c);
    const roll = rng();
    let act;
    if (roll < 0.22) {                                   // walk a while in some direction
      act = 'walk';
      const yaw = Math.floor(rng() * 4294967296) | 0;
      await cmd(OPS.INTENT, (1 + 1) * 3 + (Math.floor(rng() * 3) - 1 + 1) + (rng() < 0.3 ? 32 : 0), yaw, 0);
      await sleep(800 + rng() * 2500);
      await cmd(OPS.INTENT, 1 * 3 + 1, yaw, 0);
    } else if (roll < 0.32) {                            // room to room: a door of this room, or the debug door
      const door = pick(rng, doorsByRoom.get(rid));
      if (door !== undefined && rng() < 0.7) { act = 'door'; await game.standBy(p, body, door, rm.c); await cmd(OPS.GRAB, door); }
      else { act = 'travel'; const to = pick(rng, house.rooms); const d = pick(rng, doorsByRoom.get(to.id)); if (d !== undefined) await game.standBy(p, body, d, to.c); else await cmd(OPS.GOTO, Math.round(to.c[0] * 1000), Math.round((to.c[1] - to.half[1] + 0.1) * 1000), Math.round(to.c[2] * 1000)); }
    } else if (roll < 0.57) {                            // a book off the floor onto a shelf of this room
      act = 'shelve';
      const it = pick(rng, itemsByRoom.get(rid)), sl = pick(rng, slotsByRoom.get(rid));
      if (it === undefined || sl === undefined) { act = 'shelve-none'; return bump(act); }
      await game.standBy(p, body, it, rm.c); await cmd(OPS.GRAB, it); await game.frames(p, 10);
      await game.standBy(p, body, sl, rm.c); await game.frames(p, 6); await cmd(OPS.PLACE, sl);
    } else if (roll < 0.62) {                            // pick up and drop where it floats
      act = 'drop';
      const it = pick(rng, itemsByRoom.get(rid));
      if (it !== undefined) { await game.standBy(p, body, it, rm.c); await cmd(OPS.GRAB, it); await game.frames(p, 15); }
      await cmd(OPS.PLACE, -1);
    } else if (roll < 0.67) {                            // a cursed book, held a while
      act = 'cursed';
      const it = pick(rng, cursed);
      if (it === undefined) return bump('cursed-none');
      const [ip] = await positions(p, [it]);
      const crm = roomAt(house, ip) || rm;
      await game.standBy(p, body, it, crm ? crm.c : ip); await cmd(OPS.GRAB, it);
      await sleep(1500 + rng() * 3500);
      await cmd(OPS.PLACE, -1);
    } else if (roll < 0.72) {                            // the bag
      act = 'bag';
      const it = pick(rng, itemsByRoom.get(rid));
      if (it !== undefined) { await game.standBy(p, body, it, rm.c); await cmd(OPS.GRAB, it); await game.frames(p, 8); await cmd(OPS.BAG_PUT); await game.frames(p, 20); await cmd(OPS.BAG_TAKE, -1); await game.frames(p, 8); await cmd(OPS.PLACE, -1); }
    } else if (roll < 0.84) {                            // a spell, on a book of the room or on itself
      act = 'cast';
      const sp = pick(rng, spells), it = rng() < 0.6 ? pick(rng, itemsByRoom.get(rid)) : -1;
      await cmd(OPS.CAST, sp, it === undefined ? -1 : it);
    } else if (roll < 0.94) {                            // a puzzle: a device of the room; the host buys a hint
      const dev = pick(rng, usesByRoom.get(rid));
      if (p.slot === 0 && (dev === undefined || rng() < 0.3)) { act = 'hint'; await cmd(OPS.HINT, Math.floor(rng() * Math.max(1, puzzleCount))); }
      else if (dev !== undefined) { act = 'device'; await game.standBy(p, body, dev, rm.c); await cmd(OPS.GRAB, dev); }
      else act = 'device-none';
    } else {                                             // read the held book (or nothing)
      act = 'read';
      await cmd(OPS.READ, -1); await sleep(600 + rng() * 1200); await cmd(OPS.READ, -1);
    }
    bump(act);
  }
  function runBot(tag) {
    const rng = mulberry(SEED * 7919 + fnv(tag));
    return (async () => {
      while (!stop) {
        const p = peers[tag];
        if (!p || p.leaving || p.paused) { await sleep(500); continue; }
        try { await botStep(p, rng); } catch (e) { if (peers[tag] === p && !p.leaving) { bump('step-error'); log({ ev: 'step-error', tag, err: String(e.message).slice(0, 200) }); } }
        await sleep(700 + rng() * 1800);
      }
    })();
  }

  // ---- metrics, every minute ----
  async function sample() {
    const out = { ev: 'sample', peers: {} };
    for (const p of Object.values(peers)) {
      out.peers[p.tag] = await p.evaluate(() => {
        const fr = window.__frames.splice(0).sort((a, b) => a - b);
        const q = k => (fr.length ? +fr[Math.min(fr.length - 1, Math.floor(fr.length * k))].toFixed(1) : -1);
        const lt = window.__long.splice(0);
        return { tick: Module._bliss_current_tick(), phase: netInfo().phase, objects: Module._bliss_object_count(),
                 heapMB: performance.memory ? +(performance.memory.usedJSHeapSize / 1048576).toFixed(1) : -1,
                 wasmMB: +(Module.HEAPU8.length / 1048576).toFixed(1), frames: fr.length, p50: q(0.5), p95: q(0.95), max: fr.length ? +fr[fr.length - 1].toFixed(1) : -1,
                 long200: lt.filter(x => x[1] > 200).length, longMax: lt.reduce((m, x) => Math.max(m, x[1]), 0), desync: netInfo().desync };
      }).catch(e => ({ error: String(e.message).slice(0, 120) }));
    }
    const H = peers.host;
    if (H) out.host = await H.evaluate(() => {
      const t = performance.now(); const snap = Module._bliss_snapshot_write(); const ts = performance.now() - t;
      let pkg = 0, tp = 0;
      if (Module._bliss_net_active() && !Module._bliss_net_scene_hold()) { const t1 = performance.now(); pkg = Module._bliss_net_package_write(1, 0); tp = performance.now() - t1; }
      return { snapKB: Math.round(snap / 1024), snapMs: Math.round(ts), pkgKB: Math.round(pkg / 1024), pkgMs: Math.round(tp), members: Module._bliss_net_member_count() };
    }).catch(e => ({ error: String(e.message).slice(0, 120) }));
    out.agree = await hashesAgree(`minute ${elapsed().toFixed(1)}`);
    out.counts = { ...counts };
    log(out);
    const line = Object.entries(out.peers).map(([k, v]) => `${k} t${v.tick} ${v.p50}/${v.p95}ms heap ${v.heapMB} wasm ${v.wasmMB}`).join(' | ');
    console.log(`  [${elapsed().toFixed(1)} min] ${out.agree ? 'hashes agree' : 'HASHES DIFFER'}; snapshot ${out.host && out.host.snapKB} KB, package ${out.host && out.host.pkgKB} KB; ${line}`);
    return out;
  }

  try {
    // ---- the host, then three drop-ins ----
    const H = await openPeer('host', '?host=' + room);
    peers.host = H;
    await waitFor(H, () => typeof inGame !== 'undefined' && inGame && window.netInfo && netInfo().role === 'host' && Module._bliss_current_tick() > 20, null, 'boot and host', 240000);
    // THE AUTOSAVE OFF on the host (#319 saves on a room change and at milestones): the quick load (9) must load the save the
    // soak made with 5 and compared, not a later one the bots' travels wrote (2026-12-29: 190 books "moved" were that)
    if (L.flag('autosave')) console.log('  (--autosave: the host\'s autosave left on, to see it rewrite the save: the load check is expected to fail)');
    else if (await H.evaluate(() => typeof Module._mm_debug_autosave === 'function' ? (Module._mm_debug_autosave(0), true) : false)) r.ok('the host\'s autosave is off for the soak');
    else r.fail('no _mm_debug_autosave in this build: the quick load would load whatever the autosave wrote last');
    H.slot = 0; H.body = await bodyOf(H, 0);
    await bucket(H);
    const books = [];
    for (const f of fs.readdirSync(path.join(writing, 'books'))) books.push(...(JSON.parse(fs.readFileSync(path.join(writing, 'books', f), 'utf8')).books || []));
    cursedIds = new Set(books.filter(b => b.curse || b.curses).map(b => b.id));
    cursed = house.items.filter(i => cursedIds.has(i.id)).map(i => i.e);
    spells = (JSON.parse(fs.readFileSync(path.join(L.ROOT, 'project', 'data', 'spells.json'), 'utf8')).spells || []).map(s => fnv(s.id));
    // the catalogue's puzzles (113 on 2026-11-28, from several files): an index past the end is ignored by OP_HINT
    puzzleCount = 128;
    const both = [...itemsByRoom.keys()].filter(k => slotsByRoom.has(k)).length;
    r.ok(`rooms with books ${itemsByRoom.size}, with slots ${slotsByRoom.size}, both ${both}; with doors ${doorsByRoom.size}, devices ${usesByRoom.size}`);
    r.ok(`host up in ${secs(Date.now() - H.opened)} s: ${house.objects} objects, ${house.rooms.length} rooms, ${house.items.length} books (${cursed.length} cursed), ` +
         `${house.slots.length} slots, ${house.doors.length} doors, ${house.uses.length} devices, ${spells.length} spells, ${puzzleCount} puzzles; seed ${SEED}; log ${JSONL}`);
    log({ ev: 'start', seed: SEED, minutes: MINUTES, objects: house.objects, rooms: house.rooms.length, items: house.items.length, cursed: cursed.length });
    const bots = ['host', 'j1', 'j2', 'j3'].map(runBot);
    await sleep(45000);
    await join('j1'); await sleep(30000);
    await join('j2'); await sleep(30000);
    await join('j3');
    await sample();

    // ---- the timeline ----
    const plan = [];
    const at = (min, what, fn) => plan.push({ min, what, fn });
    for (let m = 6, k = 0; m < MINUTES * 0.65; m += 8, k++) {
      const tag = ['j1', 'j2', 'j3'][k % 3], how = k % 2 ? 'kill' : 'polite';
      at(m, `${tag} leaves (${how})`, () => leave(tag, how));
      at(m + 0.75, `${tag} rejoins`, () => join(tag));
    }
    for (let m = 4.5; m < MINUTES - 3; m += 7) at(m, "the host's game pause (OP_PAUSE) for 20 s", async () => {
      const Hh = peers.host;
      await game.cmd(Hh, OPS.PAUSE, Hh.body, 1); Hh.paused = true; bump('pause');
      await sleep(20000);
      await game.cmd(Hh, OPS.PAUSE, Hh.body, 0); Hh.paused = false;
    });
    // A PAUSE HOLDS ONLY ALONE (design ruling, 2026-11-29; engine mm/coop-pause): with joiners in, the host's
    // hold is refused and every peer's house runs on. An engine without the rule (no
    // _bliss_sim_hold_allowed) still holds everyone, so the check follows whichever is built.
    for (let m = 9.5; m < MINUTES - 3; m += 13) at(m, "the engine hold (world_set_sim_paused) for 10 s", async () => {
      const ps = Object.values(peers);
      const alone_rule = await peers.host.evaluate(() => typeof Module._bliss_sim_hold_allowed === 'function');
      await peers.host.evaluate(() => Module._bliss_set_sim_paused(1));
      bump('hold');
      await sleep(3000);
      const t0 = await Promise.all(ps.map(p => p.evaluate(() => Module._bliss_current_tick()).catch(() => -1)));
      const flags = await Promise.all(ps.map(p => p.evaluate(() => (Module._bliss_net_host_paused ? Module._bliss_net_host_paused() : -1)).catch(() => -1)));
      await sleep(7000);
      const t1 = await Promise.all(ps.map(p => p.evaluate(() => Module._bliss_current_tick()).catch(() => -1)));
      await peers.host.evaluate(() => Module._bliss_set_sim_paused(0));
      const moved = t1.map((t, i) => t !== t0[i]);
      log({ ev: 'hold', alone_rule, t0, t1, flags });
      if (alone_rule) {
        if (moved.some(m => !m) || flags.some(f => f === 1)) r.fail(`the host's hold with others present: ticks ${t0} → ${t1}, paused flags ${flags} (it should be refused)`);
        else r.ok(`the host's hold with others present was refused: every peer ran on (ticks ${t0.join(' / ')} → ${t1.join(' / ')})`);
      } else if (moved.some(m => m) || flags.some(f => f !== 1)) r.fail(`the engine hold: ticks ${t0} → ${t1}, paused flags ${flags}`);
      else r.ok(`the engine hold stopped every peer for 7 s (ticks ${t1.join(' / ')}), each said "paused by the host"`);
    });
    let saveDigest = null, savePlaces = null;
    // every book's place by its writing id: what a load is compared with, book by book (a book in
    // flight or held when the save was made may have moved by the time the loaded house is read)
    const places = p => p.evaluate(() => {
      const V = Module._bliss_entity_view() / 4, F = Module.HEAPF32, t = COMPID.MMItem[0], out = {};
      for (let i = 0, n = Module._bliss_comp_count(t); i < n; i++) {
        const e = Module._bliss_comp_instance_entity(t, i);
        out[UTF8ToString(Module._bliss_table_str(Module._bliss_comp_get(t, e, 0)))] = [F[V + e * 10], F[V + e * 10 + 1], F[V + e * 10 + 2]];
      }
      return out;
    });
    // DIAGNOSIS (2026-12-29, the lead: count every candidate in one run): how many books moved more than 10 cm between two
    // snapshots, and the quick save file's fingerprint (did anything else write it between the soak's 5 and its 9?)
    const movedBetween = (a, b) => { let n = 0; for (const [id, p0] of Object.entries(a || {})) { const p1 = b[id]; if (!p1 || Math.hypot(p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]) > 0.1) ++n; } return n; };
    const saveFile = p => p.evaluate(() => {
      for (let i = 0; i < Module._bliss_files_total(); i++) {
        if (UTF8ToString(Module._bliss_file_name_at(i)) !== 'mm/quick.sav') continue;
        const at = Module._bliss_file_data_at ? Module._bliss_file_data_at(i) : 0, n = Module._bliss_file_size_at ? Module._bliss_file_size_at(i) : -1;
        let h = 2166136261;
        if (at) for (let k = 0; k < n; k++) { h ^= Module.HEAPU8[at + k]; h = Math.imul(h, 16777619) >>> 0; }
        return `${n}:${h.toString(16)}`;
      }
      return 'none';
    });
    let saveFileAt = null, inFlightAtSave = -1;
    // where every book is, by its writing id (a load rebuilds the scene: entity ids may differ), to the centimetre
    const itemDigest = p => p.evaluate(() => {
      const V = Module._bliss_entity_view() / 4, F = Module.HEAPF32, t = COMPID.MMItem[0], rows = [];
      for (let i = 0, n = Module._bliss_comp_count(t); i < n; i++) {
        const e = Module._bliss_comp_instance_entity(t, i);
        rows.push(UTF8ToString(Module._bliss_table_str(Module._bliss_comp_get(t, e, 0))) + '@' +
                  [0, 1, 2].map(k => Math.round(F[V + e * 10 + k] * 100)).join(','));
      }
      rows.sort();
      let h = 2166136261;
      for (const s of rows) for (let k = 0; k < s.length; k++) h = Math.imul(h ^ s.charCodeAt(k), 16777619) >>> 0;
      return h + ':' + rows.length;
    });
    at(MINUTES * 0.5, "the host's quick save (5)", async () => {
      const Hh = peers.host;
      Hh.paused = true;
      await sleep(2500);                                  // the bots' last moves land
      await game.cmd(Hh, OPS.PAUSE, Hh.body, 1);          // the house still while it is saved
      await game.frames(Hh, 30);
      await Hh.keyboard.press('Digit5');
      const saved = await game.waitHud(Hh, /Saved\./, 10);
      await game.frames(Hh, 5);
      saveDigest = await itemDigest(Hh);
      savePlaces = await places(Hh);
      saveFileAt = await saveFile(Hh);
      await game.frames(Hh, 30);                          // (candidate: books still moving as it was saved -- with peers the hold is refused)
      inFlightAtSave = movedBetween(savePlaces, await places(Hh));
      await game.cmd(Hh, OPS.PAUSE, Hh.body, 0);
      Hh.paused = false;
      log({ ev: 'save', saved, digest: saveDigest, file: saveFileAt, movedIn30Frames: inFlightAtSave });
      if (saved) r.ok(`the host saved mid-session ("${saved}"); the books' places digest ${saveDigest}`); else r.fail('the host\'s quick save showed no "Saved"');
    });
    at(MINUTES * 0.72, 'everyone leaves; the host quick-loads (9); everyone drops back in', async () => {
      for (const tag of ['j1', 'j2', 'j3']) if (peers[tag]) await leave(tag, 'polite');
      const Hh = peers.host;
      Hh.paused = true;
      await waitFor(Hh, () => !Module._bliss_net_active(), null, 'the session closes with nobody in it', 60000);
      const preFile = await saveFile(Hh), prePlaces = await places(Hh);   // (candidates: the file rewritten since; the house's own change since)
      await Hh.keyboard.press('Digit9');
      await sleep(5000);                                   // the scene is fetched and built, then the save laid over it
      // (a load restarts the scene's clock, then sets the save's tick: wait for it to run again, whatever its value)
      const tl = await Hh.evaluate(() => Module._bliss_current_tick());
      await waitFor(Hh, t => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > t + 10, tl, 'run on after the load', 120000);
      Hh.body = await bodyOf(Hh, 0);
      await game.cmd(Hh, OPS.PAUSE, Hh.body, 1);
      await game.frames(Hh, 10);
      const after = await itemDigest(Hh);
      const now = await places(Hh);
      await game.cmd(Hh, OPS.PAUSE, Hh.body, 0);
      await game.frames(Hh, 120);                          // (candidate: books shifting once the loaded house runs: overlaps, waking)
      const later = await places(Hh);
      Hh.body = await bodyOf(Hh, 0);
      Hh.paused = false;
      // book by book: how many are more than 10 cm from where the save had them
      const moved = [];
      for (const [id, p0] of Object.entries(savePlaces || {})) {
        const p1 = now[id];
        if (!p1 || Math.hypot(p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]) > 0.1) moved.push({ id, from: p0.map(v => +v.toFixed(2)), to: p1 && p1.map(v => +v.toFixed(2)) });
      }
      const diag = { fileAtSave: saveFileAt, fileBeforeLoad: preFile, fileRewritten: saveFileAt !== preFile, movedIn30FramesAfterSave: inFlightAtSave,
                     movedSaveToBeforeLoad: movedBetween(savePlaces, prePlaces), movedLoadVsSave: moved.length, movedLoadVsBeforeLoad: movedBetween(prePlaces, now),
                     movedIn120FramesAfterLoad: movedBetween(now, later) };
      console.log('  (diagnosis) ' + JSON.stringify(diag));
      log({ ev: 'load', digest: after, want: saveDigest, moved: moved.length, movedSample: moved.slice(0, 20), diag });
      const total = Object.keys(savePlaces || {}).length;
      if (saveDigest !== null && after === saveDigest) r.ok(`the host quick-loaded the save: every book exactly where it was saved (digest ${after})`);
      else if (savePlaces && moved.length <= 12) r.ok(`the host quick-loaded the save: ${total - moved.length} of ${total} books where it was saved, ` +
                                                    `${moved.length} moved > 10 cm (in hand or in flight at the save: ${moved.slice(0, 4).map(m => m.id).join(', ')})`);
      else r.fail(`after the quick load ${moved.length} of ${total} books are more than 10 cm from the save (e.g. ${JSON.stringify(moved.slice(0, 3))})`);
      await bucket(Hh);
      for (const tag of ['j1', 'j2', 'j3']) { await join(tag); await sleep(10000); }
    });
    plan.sort((a, b) => a.min - b.min);
    let nextSample = elapsed() + 1;
    for (const step of plan) {
      while (elapsed() < step.min) { if (elapsed() >= nextSample) { await sample(); nextSample += 1; } await sleep(1000); }
      console.log(`  [${elapsed().toFixed(1)} min] ${step.what}`);
      log({ ev: 'step', what: step.what });
      try { await step.fn(); } catch (e) { r.fail(`${step.what}: ${e.message}`); }
    }
    while (elapsed() < MINUTES) { if (elapsed() >= nextSample) { await sample(); nextSample += 1; } await sleep(1000); }
    await sample();
    stop = true;
    await Promise.all(bots);
    await watch;
  } finally {
    stop = true;
    for (const b of browsers) await b.close().catch(() => {});
    srv.stop();
  }

  // ---- the summary ----
  const lines = fs.readFileSync(JSONL, 'utf8').trim().split('\n').map(l => JSON.parse(l));
  const samples = lines.filter(l => l.ev === 'sample');
  console.log(`\n  ${MINUTES} min, seed ${SEED}: ${samples.length} samples, ${samples.filter(s => s.agree).length} hash checks agreed, ${desyncs.length} desyncs`);
  console.log('  actions: ' + Object.entries(counts).sort((a, b) => b[1] - a[1]).map(([k, v]) => `${k} ${v}`).join(', '));
  console.log('  joins: ' + joins.map(j => `${j.tag}@${j.t}m ${j.ok ? j.total.toFixed(1) + 's ' + j.kb + 'KB' : 'FAILED'}`).join(', '));
  for (const tag of ['host', 'j1', 'j2', 'j3']) {
    const s = samples.map(x => x.peers[tag]).filter(v => v && !v.error);
    if (!s.length) continue;
    const first = s[0], last = s[s.length - 1];
    const p95s = s.map(v => v.p95).sort((a, b) => a - b);
    console.log(`  ${tag.padEnd(4)} heap ${first.heapMB} → ${last.heapMB} MB (max ${Math.max(...s.map(v => v.heapMB))}), wasm ${first.wasmMB} → ${last.wasmMB} MB, ` +
                `frame p50 ${s.map(v => v.p50).sort((a, b) => a - b)[Math.floor(s.length / 2)]} ms, p95 median ${p95s[Math.floor(s.length / 2)]} ms, worst ${Math.max(...s.map(v => v.max))} ms, ` +
                `long tasks >200 ms ${s.reduce((m, v) => m + v.long200, 0)}`);
  }
  const hs = samples.map(x => x.host).filter(Boolean);
  if (hs.length) console.log(`  snapshot ${hs[0].snapKB} → ${hs[hs.length - 1].snapKB} KB (max ${Math.max(...hs.map(h => h.snapKB))}), package ${Math.max(...hs.map(h => h.pkgKB))} KB at most`);
  console.log(`\nsoak_coop: ${r.failures.length ? r.failures.length + ' failure(s)' : 'clean'} in ${((Date.now() - T0) / 60000).toFixed(1)} min (log ${JSONL})`);
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
