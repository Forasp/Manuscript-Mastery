// PROBE: INPUT TO CAMERA, AND LOCAL PREDICTION'S CORRECTIONS (2026-12-02)
//
// Latency: from a standing start, W goes down (its keydown time stamped in the page); the latency is the time
// to the first drawn frame whose camera eye has moved (> 1 mm). --runs times; median and worst. With
// --peers N the session has N pages (host + joiners), and it is measured on the last joiner (the one furthest
// from the host's input) and on the host. --nopredict turns local prediction off (Module._bliss_set_predict_local).
//
// Corrections (mm_pred_stat, the game's counters): while walking in the open, walking into a wall, through a
// door, and shoved by another body (--peers >= 2: a joiner walks into the host's keeper).
//   BLISS_HIGH_PERF_GPU=1 node tests/probe_latency.js [--peers 1] [--hz 60] [--runs 6] [--nopredict] [--no-publish]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game } = L;
if (process.env.BLISS_HIGH_PERF_GPU === '1') {
  const c = require('playwright').chromium, FLAG = '--force_high_performance_gpu';
  if (c && c._channel && !c.__blissHighPerf) {
    c.__blissHighPerf = true;
    const ch = c._channel;
    c._channel = new Proxy(ch, { get(t, k) { const v = Reflect.get(t, k); return (k === 'launch' || k === 'launchPersistentContext') ? (q, ...rest) => v.call(t, Object.assign({}, q, { args: [...((q && q.args) || []), FLAG] }), ...rest) : v; } });
  }
}
{
  const c = require('playwright').chromium, ch = c._channel, EXTRA = ['--disable-frame-rate-limit', '--disable-gpu-vsync'];
  c._channel = new Proxy(ch, { get(t, k) { const v = Reflect.get(t, k); return (k === 'launch') ? (q, ...rest) => v.call(t, Object.assign({}, q, { args: [...((q && q.args) || []), ...EXTRA] }), ...rest) : v; } });
}
const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const HZ = +L.arg('hz', '60');
const PEERS = +L.arg('peers', '1');
const RUNS = +L.arg('runs', '6');
const PREDICT = !L.flag('nopredict');
const r = L.reporter();
const sleep = ms => new Promise(res => setTimeout(res, ms));

const RECORDER = () => {
  window.__lt = { on: false, rows: [], keyAt: 0 };
  window.addEventListener('keydown', e => { if (e.code === 'KeyW' && !e.repeat) window.__lt.keyAt = performance.now(); }, true);
  const arm = setInterval(() => {
    if (typeof renderViewport !== 'function' || typeof streamTick !== 'function' || window.__ltWrapped) return;
    const st = streamTick;
    window.streamTick = function (now) { window.__ltNow = now; return st.apply(this, arguments); };
    const orig = renderViewport;
    window.renderViewport = function () {
      const v = orig.apply(this, arguments);
      if (window.__lt.on) { const ep = Module._bliss_camera_eye() >> 2, F = Module.HEAPF32; window.__lt.rows.push([window.__ltNow, performance.now(), F[ep], F[ep + 1], F[ep + 2]]); }
      return v;
    };
    window.__ltWrapped = true;
    clearInterval(arm);
  }, 50);
};

(async () => {
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browsers = [];
  const room = 'lat' + Math.floor(Math.random() * 1e6);
  const open = async q => {
    const b = await L.launch(L.edge()); browsers.push(b);
    const ctx = await b.newContext({ viewport: { width: 960, height: 540 } });
    await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {} });
    await ctx.addInitScript(RECORDER);
    const p = await ctx.newPage();
    await p.goto(srv.base + '/game.html' + q + (q ? '&' : '?') + 'nolock=1&gfxbench=0');
    await p.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 60, null, { timeout: 240000 });
    await p.evaluate(([hz, pr]) => { GFX.cap = hz; GFX.due = 0; if (Module._bliss_set_predict_local) Module._bliss_set_predict_local(pr ? 1 : 0); }, [HZ, PREDICT]);
    await game.frames(p, 30);
    await p.focus('canvas').catch(() => {});
    return p;
  };
  try {
    const pages = [await open(PEERS > 1 ? '?host=' + room : '')];
    for (let i = 1; i < PEERS; i++) {
      const J = await open('?join=' + room);
      await J.waitForFunction(() => window.netInfo && netInfo().phase === 'playing', null, { timeout: 240000 });
      await J.focus('canvas').catch(() => {});
      pages.push(J);
    }
    const H = pages[0];
    for (const p of pages) await game.frames(p, 30);
    const delay = await H.evaluate(() => (Module._bliss_net_active() ? Module._bliss_net_delay() : 0));
    const gpu = await H.evaluate(async () => { try { const a = await navigator.gpu.requestAdapter(); const i = a.info || {}; return [i.vendor, i.architecture].join('/'); } catch (e) { return '?'; } });
    // each page's own body: the host's keeper, a joiner's copy (its slot's body)
    const bodyOf = p => p.evaluate(() => {
      const t = COMPID.MMPlayer[0], me = Module._bliss_net_active() ? Module._bliss_net_local_slot() : 0;
      for (let i = 0, n = Module._bliss_comp_count(t); i < n; i++) {
        const e = Module._bliss_comp_instance_entity(t, i);
        if (!Module._bliss_object_active_world(e)) continue;
        const host = Module._bliss_comp_get(t, e, COMPID.MMPlayer[1].is_host);
        const peer = Module._bliss_comp_get(t, e, COMPID.MMPlayer[1].peer);
        if (me === 0 ? host > 500 : (host < 500 && (peer === me || peer === me * 1000))) return e;
      }
      return -1;
    });
    const latency = async (p, label) => {
      const body = await bodyOf(p);
      const home = await game.where(p, body);
      const out = [];
      for (let i = 0; i < RUNS; i++) {
        await game.cmd(p, 120, body, Math.round(home[0] * 1000), Math.round(home[1] * 1000), Math.round(home[2] * 1000));
        await sleep(500);
        await p.evaluate(() => { window.__lt.rows = []; window.__lt.keyAt = 0; window.__lt.on = true; });
        await sleep(100 + 37 * i);                     // a different phase against the ticks each run
        await p.keyboard.down('KeyW'); await sleep(450); await p.keyboard.up('KeyW');
        await sleep(300);
        const res = await p.evaluate(() => {
          const S = window.__lt; S.on = false;
          const rows = S.rows, k = S.keyAt;
          if (!k || !rows.length) return null;
          const before = rows.filter(x => x[0] <= k).pop() || rows[0];
          const moved = rows.find(x => x[0] > k && Math.hypot(x[2] - before[2], x[3] - before[3], x[4] - before[4]) > 0.001);
          return moved ? { ms: moved[1] - k, frameStartMs: moved[0] - k } : null;
        });
        if (res) out.push(res.ms);
      }
      out.sort((a, b) => a - b);
      const med = out[Math.floor(out.length / 2)], worst = out[out.length - 1];
      console.log(`  ${label}: input to the camera moving: median ${med.toFixed(0)} ms, worst ${worst.toFixed(0)} ms (${out.map(x => x.toFixed(0)).join(' ')})`);
      return { median: +med.toFixed(1), worst: +worst.toFixed(1), runs: out.map(x => +x.toFixed(1)) };
    };
    const result = { hz: HZ, peers: PEERS, predict: PREDICT, delay, gpu, latency: {}, corrections: {} };
    console.log(`latency at ${HZ} Hz, ${PEERS} peer(s), input delay ${delay}, prediction ${PREDICT ? 'on' : 'off'}, GPU ${gpu}`);
    result.latency.host = await latency(H, PEERS > 1 ? 'host' : 'solo');
    if (PEERS > 1) result.latency.joiner = await latency(pages[PEERS - 1], `joiner ${PEERS - 1}`);
    // corrections: walking in the open, into a wall, through a door, shoved
    const stat = (p, k) => p.evaluate(k => (Module._mm_pred_stat ? Module._mm_pred_stat(k) : -1), k);
    const corr = async (p, label, fn) => {
      await stat(p, 9);
      await fn();
      const c = { corrections: await stat(p, 0), meanM: +(await stat(p, 1)).toFixed(4), maxM: +(await stat(p, 2)).toFixed(4), frames: await stat(p, 3), snaps: await stat(p, 4), last: [5, 6, 7, 8].map(k => 0) };
      for (let k = 0; k < 4; k++) c.last[k] = +(await stat(p, 5 + k)).toFixed(4);
      result.corrections[label] = c;
      console.log(`  corrections, ${label}: ${JSON.stringify(c)}`);
    };
    const P = pages[PEERS - 1], body = await bodyOf(P), home = await game.where(P, body);
    const goHome = async () => { await game.cmd(P, 120, body, Math.round(home[0] * 1000), Math.round(home[1] * 1000), Math.round(home[2] * 1000)); await sleep(400); };
    await goHome();
    await corr(P, 'open walk (1.2 s)', async () => { await P.keyboard.down('KeyW'); await sleep(1200); await P.keyboard.up('KeyW'); await sleep(400); });
    await goHome();
    await corr(P, 'into a wall (3 s, stops after ~1.3)', async () => { await P.keyboard.down('KeyW'); await sleep(3000); await P.keyboard.up('KeyW'); await sleep(400); });
    await goHome();
    await corr(P, 'strafe along the wall', async () => { await P.keyboard.down('KeyW'); await sleep(1600); await P.keyboard.down('KeyD'); await sleep(1200); await P.keyboard.up('KeyD'); await P.keyboard.up('KeyW'); await sleep(400); });
    if (PEERS > 1) {
      // shoved: the host's keeper walks into this page's body (the other peer's motion is not predicted here)
      await goHome();
      const hb = await bodyOf(H);
      const hp = await game.where(H, hb);
      await game.cmd(H, 120, hb, Math.round(home[0] * 1000), Math.round(home[1] * 1000), Math.round((home[2] - 2) * 1000));
      await sleep(400);
      await corr(P, 'another keeper walks through (shove)', async () => { await H.keyboard.down('KeyW'); await sleep(1500); await H.keyboard.up('KeyW'); await sleep(400); });
      void hp;
    }
    const j = L.arg('json', null);
    if (j) fs.writeFileSync(j, JSON.stringify(result, null, 2));
  } finally { for (const b of browsers) await b.close().catch(() => {}); srv.stop(); }
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
