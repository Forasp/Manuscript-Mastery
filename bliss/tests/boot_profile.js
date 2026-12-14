#!/usr/bin/env node
// THE BOOT, PROFILED (docs/shipping.md ▸ Boot): a static bundle (tools/export_static.js) booted from a
// plain static host (tools/static_server.js, 127.0.0.1) in Microsoft Edge, --runs times, each in a
// fresh browser (a cold cache: what a player's first visit costs). Per run, from the page's own clock
// (window.BLISS_BOOT, shell/game.html) and its resource timings:
//
//   html       the page itself, fetched and parsed
//   wasm       bliss.wasm: fetched (its pack read) and compiled, to the runtime's start
//   datapack   the game's data pack (game_data.bdp) waited for and copied in, if the build has one
//   engine     bliss_init (the heaps, the caps) and the shell's set-up, to engine_ready
//   files      the game's own files from IndexedDB
//   index      the published index
//   scene      the start scene fetched, and built (bliss_bsb_load_as: parse + build)
//   assets     the start rooms' meshes and materials (the first asset wave)
//   fonts      the project's fonts (in parallel with the scene and its assets)
//   lighting   the advanced model's pipelines, if not ready by then
//   first      the first frame: the game's start-up runs in its first ticks (first_frame_cost)
//   → playable the first frame, from navigation start
//
//   BLISS_CHROMIUM=<edge> node tests/boot_profile.js <bundle dir> [--runs 3] [--json out.json] [--wait 2000]
//        [--throttle 25,40]   (a player's network: Mbit/s, latency ms, through CDP)
//   const { bootProfile } = require('./boot_profile.js');
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { startStaticServer } = require('../tools/static_server.js');
const { noPointerLock, withNoLock } = require('./lib/no_pointer_lock.js');

const PHASES = [
  ['html', 'navigation start → the page\'s script runs', b => b.script],
  ['wasm', 'script → runtime ready (wasm fetched + compiled)', b => b.runtime - b.script],
  ['datapack', 'runtime → the game\'s data pack in the heap (its fetch began with the wasm\'s)', b => (b.datapack === undefined ? 0 : b.datapack - b.runtime)],
  ['engine', 'data pack → engine ready (bliss_init: the game\'s catalogue load; the shell\'s set-up)', b => b.engine_ready - (b.datapack === undefined ? b.runtime : b.datapack)],
  ['files', 'the game\'s files (IndexedDB)', b => b.files - b.engine_ready],
  ['index', 'the published index', b => b.index - b.files],
  ['config', 'the project\'s configuration', b => b.config - b.index],
  ['scene_fetch', 'the start scene fetched', b => b.scene_fetched - b.config],
  ['scene_build', 'the start scene built (bsb parse + build)', b => b.scene_build_ms],
  ['scene_rest', 'after the build (structure, resets)', b => b.scene - b.scene_fetched - b.scene_build_ms],
  ['assets', 'the start rooms\' assets (the first asset wave)', b => b.assets - b.scene],
  ['fonts_wait', 'waiting on fonts after the assets', b => Math.max(0, b.fonts - b.assets)],
  ['lighting', 'waiting on the pipelines', b => b.lighting - Math.max(b.assets, b.fonts)],
  ['first_frame', 'to the first frame (its own cost included)', b => b.first_frame - b.lighting],
];

async function bootOnce(url, waitMs, throttle) {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js'), args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist'] });
  try {
    const ctx = await noPointerLock(await browser.newContext({ viewport: { width: 1280, height: 720 } }));
    const page = await ctx.newPage();
    if (throttle) {                                    // a player's network (CDP): [Mbit/s, latency ms]
      const cdp = await ctx.newCDPSession(page);
      await cdp.send('Network.enable');
      await cdp.send('Network.emulateNetworkConditions', { offline: false, latency: throttle[1],
        downloadThroughput: throttle[0] * 125000, uploadThroughput: throttle[0] * 125000 });
    }
    const errors = [];
    page.on('pageerror', e => errors.push(e.message));
    await page.goto(withNoLock(url));
    await page.waitForFunction(() => window.BLISS_BOOT && window.BLISS_BOOT.first_frame !== undefined, null, { timeout: 180000, polling: 50 });
    await page.waitForTimeout(waitMs);                  // the game's own start-up after the first frame (gameReady)
    return await page.evaluate(() => {
      const res = performance.getEntriesByType('resource').map(r => ({ name: r.name.split('/').pop().split('?')[0], start: r.startTime,
        end: r.responseEnd, bytes: r.transferSize || r.encodedBodySize || 0 }));
      const wasm = res.filter(r => /\.wasm$|\.pack$/.test(r.name));
      return { boot: { ...window.BLISS_BOOT }, res, wasm, backend: (typeof GL !== 'undefined' && GL.backend) || '?',
               tick: Module._bliss_current_tick(), objects: Module._bliss_object_count() };
    }).then(v => ({ ...v, errors }));
  } finally { await browser.close(); }
}

async function bootProfile({ dir, runs = 3, waitMs = 2000, log = console.log, range = true, throttle = null }) {
  const srv = await startStaticServer({ root: dir, port: 0, range });
  const out = [];
  try {
    for (let i = 0; i < runs; i++) out.push(await bootOnce(srv.url + 'index.html', waitMs, throttle));
  } finally { await srv.close(); }
  const med = f => { const v = out.map(o => f(o.boot)).filter(Number.isFinite).sort((a, b) => a - b); return v.length ? v[Math.floor(v.length / 2)] : NaN; };
  const rows = PHASES.map(([k, what, f]) => ({ k, what, ms: Math.round(med(f)) }));
  const playable = Math.round(med(b => b.first_frame));
  const ready = Math.round(med(b => b.game_ready));
  const firstCost = Math.round(med(b => b.first_frame_cost));
  const build = Math.round(med(b => b.scene_build_ms));
  log(`boot of ${path.resolve(dir)}: ${runs} cold runs, median per phase (backend ${out[0].backend}, ${out[0].objects} objects)`);
  for (const r of rows) log(`  ${r.k.padEnd(12)} ${String(r.ms).padStart(6)} ms   ${r.what}`);
  log(`  ${'→ playable'.padEnd(12)} ${String(playable).padStart(6)} ms   the first frame, from navigation start (its frame took ${firstCost} ms; the scene build ${build} ms)`);
  log(`  ${'game ready'.padEnd(12)} ${String(ready).padStart(6)} ms   the game claimed its scene (gameReady)`);
  const errs = out.flatMap(o => o.errors);
  if (errs.length) log('  page errors: ' + errs.slice(0, 5).join(' | '));
  return { rows, playable, ready, firstCost, build, runs: out };
}

module.exports = { bootProfile, PHASES };

if (require.main === module) {
  const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
  const dir = process.argv[2];
  if (!dir || dir.startsWith('--')) { console.error('usage: node tests/boot_profile.js <bundle dir> [--runs 3] [--json out.json]'); process.exit(2); }
  const th = arg('throttle', null);                    // --throttle 25,40: 25 Mbit/s, 40 ms
  bootProfile({ dir, runs: +arg('runs', 3), waitMs: +arg('wait', 2000), throttle: th ? th.split(',').map(Number) : null }).then(r => {
    const j = arg('json', null);
    if (j) fs.writeFileSync(j, JSON.stringify(r, null, 2));
    process.exit(0);
  }, e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
}
