// PROBE: IS WHAT IS DRAWN SMOOTH BETWEEN SIM TICKS? (render interpolation, 2026-12-02)
//
// The sim runs at 30 Hz; the display at 60 or 165. Every displayed frame should move things by about
// their speed x the frame's time, not hold still for a frame or two and then jump a tick's worth. This
// boots the house in headless Edge (uncapped: --disable-frame-rate-limit; the game's own frame cap set to
// --hz), and on every drawn frame records the camera's eye (bliss_camera_eye) and where chosen objects
// were DRAWN (bliss_render_drawn_pose: the instance record, after interpolation and sockets), while:
//
//   walk      the keeper walks straight on                       camera eye, body mesh
//   crouch    the keeper crouches and stands, standing still       camera eye height
//   carry     the keeper walks with a book in hand                 the held book
//   drop      the held book is let go and falls                    the falling book (physics)
//   novel     the keeper walks and the cat follows                 Novel
//   remote    (--remote) a second page's keeper walks, seen by the host   the copy's body mesh
//
// Per path, against its average speed over the run: FROZEN = frames it moved < 15% of what that speed says
// it should (a 30 Hz step on a 60 Hz display freezes ~half the frames); CV = the spread of its per-frame
// speed (smooth ~0.1, stepping ~1); JUMP = the p95 per-frame speed / the average (stepping ~2 at 60 Hz).
//   BLISS_HIGH_PERF_GPU=1 node tests/probe_smooth.js [--hz 60] [--secs 4] [--remote] [--no-publish] [--json out]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game } = L;
if (process.env.BLISS_HIGH_PERF_GPU === '1') {          // the discrete GPU (as tests/soak_coop.js)
  const c = require('playwright').chromium, FLAG = '--force_high_performance_gpu';
  if (c && c._channel && !c.__blissHighPerf) {
    c.__blissHighPerf = true;
    const ch = c._channel;
    c._channel = new Proxy(ch, { get(t, k) { const v = Reflect.get(t, k); return (k === 'launch' || k === 'launchPersistentContext') ? (q, ...rest) => v.call(t, Object.assign({}, q, { args: [...((q && q.args) || []), FLAG] }), ...rest) : v; } });
  }
}
{                                                        // uncapped frames: the game's own cap (--hz) paces them
  const c = require('playwright').chromium, ch = c._channel, EXTRA = ['--disable-frame-rate-limit', '--disable-gpu-vsync'];
  c._channel = new Proxy(ch, { get(t, k) { const v = Reflect.get(t, k); return (k === 'launch') ? (q, ...rest) => v.call(t, Object.assign({}, q, { args: [...((q && q.args) || []), ...EXTRA] }), ...rest) : v; } });
}
const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const HZ = +L.arg('hz', '60');
const SECS = +L.arg('secs', '1.2');
const r = L.reporter();
const sleep = ms => new Promise(res => setTimeout(res, ms));
const pack = (f, s, crouch) => (f + 1) * 3 + (s + 1) + (crouch ? 16 : 0);

// installed in the page: wraps renderViewport, so a row is taken right after each frame is drawn
const RECORDER = () => {
  window.__sm = { on: false, watch: [], rows: [] };
  const arm = setInterval(() => {
    if (typeof renderViewport !== 'function' || typeof streamTick !== 'function' || window.__smWrapped) return;
    // the frame's own clock: the rAF timestamp the loop hands streamTick (and the engine its dt from), not the
    // time the frame's work happened to finish
    const st = streamTick;
    window.streamTick = function (now) { window.__smNow = now; return st.apply(this, arguments); };
    const orig = renderViewport;
    window.renderViewport = function () {
      const v = orig.apply(this, arguments);
      const S = window.__sm;
      if (S.on) {
        const ep = Module._bliss_camera_eye() >> 2, F = Module.HEAPF32;
        const row = [window.__smNow || performance.now(), Module._bliss_current_tick(), F[ep], F[ep + 1], F[ep + 2]];
        const V = Module._bliss_entity_view() >> 2;
        for (const e of S.watch) {
          const p = Module._bliss_render_drawn_pose ? Module._bliss_render_drawn_pose(e) >> 2 : 0;
          if (p) row.push(F[p], F[p + 1], F[p + 2]); else row.push(NaN, NaN, NaN);
          row.push(F[V + e * 10], F[V + e * 10 + 1], F[V + e * 10 + 2]);   // and its raw sim position
        }
        S.rows.push(row);
      }
      return v;
    };
    window.__smWrapped = true;
    clearInterval(arm);
  }, 50);
};

function stats(rows, col) {               // col: index of x of a 3-vector in each row
  // only while it moves: from the frame it first moves to the frame it last moves (the key's start-up ticks
  // and the stop at the end are not stepping)
  const mv = i => i > 0 && [0, 1, 2].some(k => Math.abs(rows[i][col + k] - rows[i - 1][col + k]) > 1e-5);
  let first = 1, last = rows.length - 1;
  while (first < rows.length && !mv(first)) first++;
  while (last > first && !mv(last)) last--;
  rows = rows.slice(Math.max(0, first - 1), last + 1);
  const d = [], v = [];
  for (let i = 1; i < rows.length; i++) {
    const a = rows[i - 1], b = rows[i];
    if ([a[col], b[col]].some(Number.isNaN)) continue;
    const dt = (b[0] - a[0]) / 1000;
    if (!(dt > 0)) continue;
    const dist = Math.hypot(b[col] - a[col], b[col + 1] - a[col + 1], b[col + 2] - a[col + 2]);
    d.push([dist, dt]); v.push(dist / dt);
  }
  if (v.length < 10) return null;
  // the reference is the AVERAGE speed (path over time): a 30 Hz step on a 60 Hz display holds still on half
  // the frames, so the per-frame median is 0 exactly when it steps worst
  const path = d.reduce((a, x) => a + x[0], 0), time = d.reduce((a, x) => a + x[1], 0), ref = path / time;
  if (ref < 0.05) return { moving: false, frames: v.length, speed: +ref.toFixed(3) };
  const sv = v.slice().sort((x, y) => x - y), p95 = sv[Math.floor(sv.length * 0.95)];
  const sd = Math.sqrt(v.reduce((a, b) => a + (b - ref) * (b - ref), 0) / v.length);
  const frozen = d.filter(([dist, dt]) => dist < 0.15 * ref * dt).length;
  return { moving: true, frames: v.length, speed: +ref.toFixed(2), frozenPct: +(100 * frozen / v.length).toFixed(0), cv: +(sd / ref).toFixed(2), jump: +(p95 / ref).toFixed(2) };
}
// the eye's HEIGHT alone (crouch): per-frame change in y while it changes
function heightStats(rows) {
  const ys = rows.map(x => x[3]), ch = [];
  for (let i = 1; i < ys.length; i++) ch.push(Math.abs(ys[i] - ys[i - 1]));
  const moving = ch.filter(x => x > 1e-4);
  if (!moving.length) return { moving: false };
  const frames = ch.length, still = ch.filter(x => x <= 1e-4).length;
  const total = Math.abs(ys[ys.length - 1] - ys[0]);
  return { frames, framesChanging: moving.length, framesStill: still, biggestStepM: +Math.max(...ch).toFixed(3), totalM: +total.toFixed(3) };
}

(async () => {
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browsers = [];
  const room = 'smooth' + Math.floor(Math.random() * 1e6);
  const open = async q => {
    const b = await L.launch(L.edge()); browsers.push(b);
    const ctx = await b.newContext({ viewport: { width: 960, height: 540 } });
    await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {} });
    await ctx.addInitScript(RECORDER);
    const p = await ctx.newPage();
    await p.goto(srv.base + '/game.html' + q + (q ? '&' : '?') + 'nolock=1&gfxbench=0');
    await p.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 60, null, { timeout: 240000 });
    await p.evaluate(hz => { GFX.cap = hz; GFX.due = 0; }, HZ);
    await game.frames(p, 60);
    await p.focus('canvas').catch(() => {});          // the keys reach the game (no click: that asks for a lock)
    await game.frames(p, 10);
    return p;
  };
  const out = { hz: HZ, paths: {} };
  try {
    const H = await open(L.flag('remote') ? '?host=' + room : '');
    const gpu = await H.evaluate(async () => { try { const a = await navigator.gpu.requestAdapter(); const i = a.info || {}; return [i.vendor, i.architecture].join('/'); } catch (e) { return '?'; } });
    const ids = await game.ids(H, ['Librarian']);
    const body = ids.Librarian;
    // the body's drawn mesh: itself, or the first descendant that draws one
    const meshOf = (p, e) => p.evaluate(root => {
      const q = [root];
      while (q.length) { const x = q.shift(); const d = Module._bliss_render_drawn_pose(x) >> 2; if (!Number.isNaN(Module.HEAPF32[d])) return x; for (let c = Module._bliss_object_first_child(x); c > 0; c = Module._bliss_object_next_sibling(c)) q.push(c); }
      return -1;
    }, e);
    const bodyMesh = await meshOf(H, body);
    const pet = await H.evaluate(() => { const t = COMPID.MMPet ? COMPID.MMPet[0] : -1; return t >= 0 && Module._bliss_comp_count(t) ? Module._bliss_comp_instance_entity(t, 0) : -1; });
    const yaw = await H.evaluate(() => typeof look_yaw_bam === 'function' ? look_yaw_bam() : 0);
    const rec = async (p, watch, fn) => {
      await p.evaluate(w => { window.__sm.watch = w; window.__sm.rows = []; window.__sm.on = true; }, watch);
      await fn();
      await p.evaluate(() => { window.__sm.on = false; });
      return p.evaluate(() => window.__sm.rows);
    };
    // walking through the real input path (W held: the page's own intent, toward where the camera faces); the turn
    // between runs keeps the walks inside the room
    let turn = 0;
    // every walk starts from the same spot (OP_GOTO: a snap, in the tick) and lasts about 3 m: the Vestibule's
    // middle has room for that straight ahead
    const home = await game.where(H, body);
    const walk = async (p, e, ms) => {
      await p.keyboard.down('KeyW'); await sleep(ms); await p.keyboard.up('KeyW');
      await sleep(250);
    };
    const toHome = async () => { await game.cmd(H, 120, body, Math.round(home[0] * 1000), Math.round(home[1] * 1000), Math.round(home[2] * 1000)); await game.frames(H, 15); };
    console.log(`smoothness at ${HZ} Hz (frame cap), GPU ${gpu}; body ${body} (drawn mesh ${bodyMesh}), Novel ${pet}`);

    // walk: the camera and the body
    await toHome();
    let rows = await rec(H, [body], () => walk(H, body, SECS * 1000));
    out.paths.walk = { camera: stats(rows, 2), bodyRaw: stats(rows, 8), frames: rows.length, ticks: rows.length ? rows[rows.length - 1][1] - rows[0][1] : 0 };
    if (L.flag('dump')) for (const k of [0, 10, 20, 40, rows.length - 1]) if (rows[k]) console.log('  row', k, JSON.stringify(rows[k].map(v => (typeof v === 'number' ? +v.toFixed(3) : v))));
    // crouch: the eye height
    rows = await rec(H, [], async () => { await game.cmd(H, 100, body, pack(0, 0, true), yaw, 0); await sleep(1200); await game.cmd(H, 100, body, pack(0, 0, false), yaw, 0); await sleep(1200); });
    out.paths.crouch = heightStats(rows);
    // carry: a book of the room in hand, walking
    const book = await H.evaluate(b => {
      const t = COMPID.MMItem[0], V = Module._bliss_entity_view() / 4, F = Module.HEAPF32;
      let best = -1, bd = 1e9;
      for (let i = 0, n = Module._bliss_comp_count(t); i < n; i++) { const e = Module._bliss_comp_instance_entity(t, i); const d = Math.hypot(F[V + e * 10] - F[V + b * 10], F[V + e * 10 + 2] - F[V + b * 10 + 2]); if (d < bd && Module._bliss_object_active_world(e)) { bd = d; best = e; } }
      return best;
    }, body);
    await game.standBy(H, body, book, null).catch(() => {});
    await game.cmd(H, 101, body, book); await game.frames(H, 20);
    await toHome();
    rows = await rec(H, [book], () => walk(H, body, SECS * 1000));
    out.paths.carry = { book: stats(rows, 5), bookRaw: stats(rows, 8), camera: stats(rows, 2) };
    if (L.flag('dump-carry')) for (let k = 20; k < 50 && k < rows.length; k++) console.log('  carry', k, 't', rows[k][0].toFixed(1), 'tick', rows[k][1], 'drawn z', rows[k][7].toFixed(4), 'raw z', rows[k][10].toFixed(4), 'eye z', rows[k][4].toFixed(4));
    // drop: let it go and watch it fall
    rows = await rec(H, [book], async () => { await game.cmd(H, 102, body, -1); await sleep(1500); });
    out.paths.drop = { book: stats(rows.slice(0, 40), 5), bookRaw: stats(rows.slice(0, 40), 8) };
    // novel: the cat following
    if (pet >= 0) {
      const petMesh = await meshOf(H, pet);
      await toHome();
      rows = await rec(H, [petMesh], () => walk(H, body, SECS * 1000));
      out.paths.novel = { cat: stats(rows, 5), catRaw: stats(rows, 8), mesh: petMesh };
    }
    // remote: a second page's keeper walks; the host watches
    if (L.flag('remote')) {
      const J = await open('?join=' + room);
      await J.waitForFunction(() => window.netInfo && netInfo().phase === 'playing', null, { timeout: 240000 });
      await game.frames(H, 60);
      const copy = (await game.activeNamed(H, 'Simulacrum Template'))[0];
      const copyMesh = await meshOf(H, copy);
      const jyaw = 0;
      rows = await rec(H, [copyMesh], async () => { await game.cmd(J, 100, copy, pack(1, 0, false), jyaw, 0); await sleep(SECS * 1000); await game.cmd(J, 100, copy, pack(0, 0, false), jyaw, 0); });
      out.paths.remote = { copy: stats(rows, 5), copyRaw: stats(rows, 8), mesh: copyMesh };
    }
    for (const [k, v] of Object.entries(out.paths)) console.log(`  ${k.padEnd(7)} ${JSON.stringify(v)}`);
    const j = L.arg('json', null);
    if (j) fs.writeFileSync(j, JSON.stringify(out, null, 2));
  } finally { for (const b of browsers) await b.close().catch(() => {}); srv.stop(); }
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
