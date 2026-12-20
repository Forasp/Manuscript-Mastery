#!/usr/bin/env node
// load_probe.js: how long an exported bundle takes to fill the first room on a SLOW COMPUTER, with one number of meshes and
// materials in flight against another (lighting.asset_fetches; the page's ?assetfetches=N, so both run on one bundle).
// The bundle is served whole packs at a time (no HTTP Range), as the live host does, with the page's own thread slowed by
// --cpu and an empty cache each time. The title is left up: nothing is pressed.
// Printed for each load, and the medians for each pair of settings:
//   shown      from opening the page until every mesh and base map the drawn rooms want is in
//   complete   ...and every other map of them
//   first map  until the first texture is asked for
//   frames     from the first frame drawn until complete: how many, the 95th percentile, the longest, how many over 100 ms
//   in flight  the most meshes and materials at once (the run FAILS if the setting did not take)
// It measures and compares nothing to a limit: read the medians, and the spread beside them.
//
//   BLISS_CHROMIUM=<msedge> NODE_PATH=<playwright's node_modules> node tools/diag/load_probe.js --bundle <an exported bundle>
//        [--fetches 8,24] [--cpu 1,4] [--runs 3] [--mbps 0] [--out <a .json>]
// EDGE ONLY, the pointer-lock stub loaded (tests/lib/e2e_game.js launch) and ?nolock=1; its own server, 127.0.0.1.
'use strict';
const fs = require('fs');
const path = require('path');
const L = require(path.join(__dirname, '..', '..', 'tests', 'lib', 'e2e_game.js'));
const { startStaticServer } = require(path.join(__dirname, '..', '..', 'bliss', 'tools', 'static_server.js'));
const BUNDLE = path.resolve(L.arg('bundle', path.join(L.ROOT, 'build', 'web-export', 'bundle')));
const nums = (n, d) => L.arg(n, d).split(',').map(Number);
const FETCHES = nums('fetches', '8,24'), CPU = nums('cpu', '1,4'), RUNS = +L.arg('runs', 3), MBPS = +L.arg('mbps', 0), OUT = L.arg('out', '');
const WAIT = 180000;
const EDGE = L.edge();

// in the page, from its first script: the frames, then four times a second what the drawn rooms still lack
const WATCH = () => {
  const W = window.__load = { frames: [], shown: 0, complete: 0, firstMap: 0, quiet: 0, done: false, wanted: 0, left: '' };
  const look = () => {
    if (typeof STREAM === 'undefined' || typeof engineReady === 'undefined' || !engineReady || !STREAM.idx || typeof BlissLighting === 'undefined') return;
    const failed = k => { const s = STREAM.state.get(k); return !!(s && s.failed); };
    const based = n => !STREAM.mats.has(n) || failed('0:' + n) || (STREAM.defs.has(n) && BlissWebGPU.materialBaseIn(n));
    const whole = n => !STREAM.mats.has(n) || failed('0:' + n) || (STREAM.defs.has(n) && BlissWebGPU.materialReady(n));
    let wanted = 0, bare = 0, fine = 0;
    for (const w of streamWants()) {
      if (w.prio !== 0 || w.kind > 1) continue;
      wanted++;
      if (w.kind === 1) {
        const m = meshIds[w.name] === undefined ? null : GL.meshes[meshIds[w.name]];
        if ((!m || !m.vb || m.pendingUpload) && STREAM.known.has(w.name) && !failed('1:' + w.name)) bare++;
        continue;
      }
      const d = STREAM.defs.get(w.name), all = [w.name, ...(d && Array.isArray(d.regions) ? d.regions.slice(0, 2).filter(r => typeof r === 'string') : [])];
      if (!all.every(based)) bare++;
      if (!all.every(whole)) fine++;
    }
    const now = performance.now();
    W.wanted = wanted; W.left = `${bare} without a mesh or base map, ${fine} with a map to come`;
    if (!W.firstMap && BlissLighting.streamStats().requested > 0) W.firstMap = now;
    // (a thing wanted later starts the wait again: the last moment it became true counts)
    if (wanted < 50 || bare) W.shown = 0; else if (!W.shown) W.shown = now;
    if (wanted < 50 || bare || fine) W.complete = 0; else if (!W.complete) W.complete = now;
    if (W.complete && now - W.complete > 3000) W.done = true;
  };
  let last = 0;
  const f = t => {
    if (window.BLISS_BOOT && BLISS_BOOT.first_frame !== undefined && W.frames.length < 200000) W.frames.push(t);
    if (!W.done && performance.now() - last > 250) { last = performance.now(); try { look(); } catch (e) { W.error = String(e && e.stack || e); } }
    requestAnimationFrame(f);
  };
  requestAnimationFrame(f);
};

const median = v => { const s = [...v].sort((a, b) => a - b); return s.length ? s.length % 2 ? s[s.length >> 1] : (s[s.length / 2 - 1] + s[s.length / 2]) / 2 : NaN; };
const sec = ms => (ms / 1000).toFixed(1) + ' s';

(async () => {
  if (!fs.existsSync(path.join(BUNDLE, 'data'))) throw new Error(`no exported bundle in ${BUNDLE} (bliss/tools/export_static.js)`);
  const entry = fs.existsSync(path.join(BUNDLE, 'play.html')) ? 'play.html' : 'index.html';
  const srv = await startStaticServer({ root: BUNDLE, port: 0, range: false });
  const browser = await L.launch(EDGE);
  const rows = [], bad = [];
  const load = async (cpu, fetches, run) => {
    const tag = `cpu 1/${cpu}, ${fetches} in flight, run ${run + 1}`;
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 } });        // (a new context: an empty cache)
    try {
      await ctx.addInitScript(WATCH);
      const page = await ctx.newPage(), cdp = await ctx.newCDPSession(page);
      page.on('pageerror', e => bad.push(`${tag}: page error: ${e.message}`));
      if (cpu > 1) await cdp.send('Emulation.setCPUThrottlingRate', { rate: cpu });
      if (MBPS) { await cdp.send('Network.enable');
                  await cdp.send('Network.emulateNetworkConditions', { offline: false, latency: 40, downloadThroughput: MBPS * 125000, uploadThroughput: MBPS * 125000 }); }
      const at = new Date().toTimeString().slice(0, 8);
      await page.goto(`${srv.url}${entry}?nolock=1&assetfetches=${fetches}`);
      await page.waitForFunction(() => window.__load && window.__load.done, null, { timeout: WAIT, polling: 500 }).catch(() => {});
      const w = await page.evaluate(() => { const W = window.__load, a = BlissLighting.assetStats(), b = BlissLighting.streamStats().popIn.boot;
        return { ...W, fetches: a.fetches, inFlight: a.maxInFlight, failed: a.failed, backend: GL.backend, longMs: b.long_tasks_ms,
                 packsAtOnce: window.BLISS_STATIC_STATS ? BLISS_STATIC_STATS.packsAtOnce : null }; });
      if (!w.done) { bad.push(`${tag}: not complete after ${WAIT / 1000} s: ${w.left || w.error || 'nothing was looked at'}`); return; }
      if (w.backend !== 'webgpu') bad.push(`${tag}: the renderer is ${w.backend}, whose textures do not stream`);
      if (w.fetches !== fetches) bad.push(`${tag}: the page let ${w.fetches} be in flight, not ${fetches}: the setting did not take`);
      if (w.failed) bad.push(`${tag}: ${w.failed} files failed`);
      const f = w.frames.filter(t => t <= w.complete), gaps = f.slice(1).map((t, i) => t - f[i]).sort((a, b) => a - b);
      const row = { cpu, fetches, run, at, shown: w.shown, complete: w.complete, firstMap: w.firstMap, frames: f.length, p95: gaps[Math.floor(gaps.length * 0.95)] || 0,
                    longest: gaps[gaps.length - 1] || 0, over100: gaps.filter(g => g > 100).length, inFlight: w.inFlight, longMs: w.longMs, packsAtOnce: w.packsAtOnce, wanted: w.wanted };
      rows.push(row);
      console.log(`  ${at}  ${tag}: shown ${sec(row.shown)}, complete ${sec(row.complete)}, first map ${sec(row.firstMap)}; ${row.frames} frames, p95 ${row.p95.toFixed(0)} ms, ` +
                  `longest ${row.longest.toFixed(0)} ms, ${row.over100} over 100 ms; ${row.inFlight} in flight at most`);
    } catch (e) { bad.push(`${tag}: ${e && e.message || e}`); }
    finally { await ctx.close(); }
  };
  try {
    // turn and turn about, the order reversed every other round: a machine that slows down does not favour one setting
    for (const cpu of CPU) for (let run = 0; run < RUNS; run++) for (const n of run % 2 ? [...FETCHES].reverse() : FETCHES) await load(cpu, n, run);
  } finally { await browser.close(); await srv.close(); }
  console.log('\nmedians (least to most)');
  for (const cpu of CPU) for (const n of FETCHES) {
    const R = rows.filter(r => r.cpu === cpu && r.fetches === n);
    const of = (k, u) => { const v = R.map(r => r[k]); return v.length ? `${u(median(v))} (${u(Math.min(...v))} to ${u(Math.max(...v))})` : 'none'; };
    const ms = x => x.toFixed(0) + ' ms';
    console.log(`  cpu 1/${cpu}, ${n} in flight: shown ${of('shown', sec)}, complete ${of('complete', sec)}, p95 frame ${of('p95', ms)}, longest frame ${of('longest', ms)}`);
  }
  if (OUT) fs.writeFileSync(OUT, JSON.stringify(rows, null, 1));
  for (const b of bad) console.log('  FAIL ' + b);
  console.log(bad.length ? `FAILED: ${bad.length}` : 'MEASURED');
  process.exit(bad.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
