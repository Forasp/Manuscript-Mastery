// THE SLICE TOUR: boot the published game (/game.html, the slice is the start scene) in headless
// MICROSOFT EDGE, photograph each room from the keeper's own eyes, and MEASURE what a frame costs
// with that room awake. Edge only: the browser is BLISS_CHROMIUM (never a downloaded Chromium, never
// Chrome); WebGPU on, so the advanced lighting model (and mm/bigrooms' culling, LOD and shadow
// budget) is what is photographed and timed.
//
//   $env:BLISS_CHROMIUM = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
//   $env:NODE_PATH = "<a checkout's bliss\node_modules>"      # playwright (the driver only)
//   node tools/slice_tour.js [http://127.0.0.1:8315] [docs/img] [--perf docs/perf-rooms.json]
//
// The keeper is put in each room with the engine's own exports (bliss_object_set_pos_milli), facing
// north (+Z), the way a person walking in first sees it. FRAME COST (the method of the engine's
// tests/e2e_bigroom.js): 60 frames simulated and rendered back to back, then the GPU drained, three
// runs, the best kept — CPU and GPU overlap as in play, so it is what a frame costs whichever side is
// slower; plus the renderer's own counts (instances drawn of those emitted, triangles, shadow work).
// Prints the page's console errors.
'use strict';
const fs = require('fs');
const path = require('path');
require('../tests/lib/no_real_pointer_lock.js');   // no automated Edge ever takes a REAL pointer lock (the user's mouse)
const { chromium } = require('playwright');

const EDGE = process.env.BLISS_CHROMIUM;
if (!EDGE || !/msedge/i.test(EDGE)) throw new Error('set BLISS_CHROMIUM to msedge.exe (Edge only)');
const pos = process.argv.slice(2).filter(a => !a.startsWith('--'));
const BASE = pos[0] || 'http://127.0.0.1:8315';
const OUT = pos[1] || path.join(__dirname, '..', 'docs', 'img');
const PERF = (() => { const i = process.argv.indexOf('--perf'); return i > 0 ? process.argv[i + 1] : null; })();

// [file, room, x, y, z] in engine metres (tools/author_slice.py from art's block-outs: room n at
// x = 250 (n - 1), north = +Z); each a separate place: putting the keeper there wakes that room's
// region, the one left sleeps
const VIEWS = [
  ['slice_vestibule', 'vestibule', 0.0, 0.0, -5.0],
  ['slice_vestibule_gallery', 'vestibule', 8.7, 3.0, -1.0],
  ['slice_reading_room', 'reading-room', 250.0, 0.0, -6.0],
  ['slice_reading_room_west', 'reading-room', 262.0, 0.0, -6.0],
  ['slice_bindery', 'bindery', 503.5, 0.0, -2.2],
  ['slice_long_stair', 'long-stair', 752.0, 0.0, -5.5],
  ['slice_long_stair_landing', 'long-stair', 752.0, 12.0, -6.5],
  ['slice_map_gallery', 'map-gallery', 1010.0, 0.0, -4.5],
  ['slice_chandlery', 'chandlery', 1250.0, 0.0, -5.0],
  ['slice_scriptorium', 'scriptorium', 1504.0, 0.0, -4.0],
  ['slice_chronicle_stacks', 'chronicle-stacks', 1751.0, 0.0, -12.0],
  ['slice_chronicle_cage', 'chronicle-stacks', 1751.0, 0.0, 6.0],
  ['slice_orrery', 'orrery', 2000.0, 0.0, -6.0],
  ['slice_still_room', 'still-room', 2247.5, 0.0, 0.5],
  ['slice_cipher_cabinet', 'cipher-cabinet', 2503.0, 0.0, -4.0],
  ['slice_dream_gallery', 'dream-gallery', 2754.0, 0.0, -3.0],
  ['slice_memory_theatre', 'memory-theatre', 3000.0, 0.0, -4.0],
  ['slice_counting_house', 'counting-house', 3250.0, 0.0, -8.5],
  ['slice_hearth_hall', 'hearth-hall', 3500.0, 0.0, -7.0],
  ['slice_lens_room', 'lens-room', 3752.0, 0.0, -6.0],
];

(async () => {
  fs.mkdirSync(OUT, { recursive: true });
  const browser = await chromium.launch({
    executablePath: EDGE, headless: true,
    args: ['--allow-insecure-localhost', '--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11',
           '--disable-gpu-vsync', '--disable-frame-rate-limit'],
  });
  const errors = [];
  const perf = [];
  let insufficient = 0;
  try {
    const page = await (await browser.newContext({ viewport: { width: 1280, height: 720 }, deviceScaleFactor: 1 })).newPage();
    page.on('pageerror', e => errors.push('pageerror: ' + e.message));
    page.on('console', m => {
      if (m.type() !== 'error') return;
      if (/ERR_INSUFFICIENT_RESOURCES/.test(m.text())) insufficient++;
      errors.push('console: ' + m.text());
    });
    await page.goto(BASE + '/game.html?nolock=1');   // (no pointer lock under a driver)
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 180000 });
    await page.waitForTimeout(4000);
    const info = await page.evaluate(() => ({
      hz: Module._bliss_sim_hz(), scene: INDEX.start, lighting: INDEX.lighting_model, physics: INDEX.physics_model,
      backend: (typeof GL !== 'undefined' && GL.backend) ? GL.backend : (navigator.gpu ? 'webgpu?' : 'webgl2'),
    }));
    console.log('booted in Edge:', JSON.stringify(info));
    const pl = await page.evaluate(() => {
      for (let e = 0; e < 20000; e++) if (UTF8ToString(Module._bliss_object_name(e)) === 'Librarian') return e;
      return -1;
    });
    if (pl < 0) throw new Error('no Librarian in the scene');
    for (const [file, room, x, y, z] of VIEWS) {
      await page.evaluate(([e, x, y, z]) => Module._bliss_object_set_pos_milli(e, Math.round(x * 1000), Math.round(y * 1000), Math.round(z * 1000)),
        [pl, x, y, z]);
      await page.waitForTimeout(3500);
      await page.screenshot({ path: path.join(OUT, file + '.png') });
      // what a frame costs here (the room awake, the others asleep)
      const m = await page.evaluate(async () => {
        const d = (typeof BlissWebGPU !== 'undefined' && BlissWebGPU.device) ? BlissWebGPU.device : null;
        const drain = () => d ? d.queue.onSubmittedWorkDone() : Promise.resolve();
        for (let i = 0; i < 20; i++) { Module._bliss_frame(16.7); renderViewport(); }   // settle: shadow slots, LODs
        await drain();
        const run = async N => {
          const t0 = performance.now();
          for (let f = 0; f < N; f++) { Module._bliss_frame(16.7); renderViewport(); }
          await drain();
          return (performance.now() - t0) / N;
        };
        const runs = [await run(60), await run(60), await run(60)];
        const st = (typeof BlissLighting !== 'undefined' && BlissLighting.stats) ? BlissLighting.stats : {};
        return { frame_ms: +Math.min(...runs).toFixed(2), runs: runs.map(r => +r.toFixed(2)),
                 emitted: Module._bliss_rendered_instances ? Module._bliss_rendered_instances() : null,
                 drawn: st.visible ?? null, triangles: st.viewTris ?? null, shadow_instances: st.shadowInstances ?? null,
                 cube_faces: st.cubeFaces ?? null, cascades: st.cascades ?? null, lights: st.lights ?? null };
      });
      perf.push({ view: file, room, ...m });
      console.log('shot', file, JSON.stringify(m));
    }
  } finally {
    await browser.close();
  }
  if (PERF) fs.writeFileSync(PERF, JSON.stringify({ when: new Date().toISOString(), viewport: '1280x720', views: perf }, null, 1) + '\n');
  console.log(errors.length ? 'page errors:\n  ' + errors.join('\n  ') : 'page errors: none');
  console.log('insufficient-resource errors:', insufficient);
})().catch(e => { console.error(e); process.exit(1); });
