// E2E: 120k OBJECTS IN AN EDGE PAGE (2026-11-28; docs/scale.md ▸ 120k objects).
//
//   BLISS_PORT=8318 BLISS_CHROMIUM=<edge> node tests/e2e_scale.js
//
// Needs a FIXTURE build (-DBLISS_TEST_FIXTURES=ON): no shipped engine carries the world's builder.
// The synthetic world of bliss_smoke --scale (shell/scale_world.inc: 33 regions x 1800 bodies, two
// objects a body, 120,055 objects, 120,060 unique strings) built in the PLAYER PAGE of a scratch
// copy of `sample` whose project.json carries the caps and heaps such a world needs, then measured
// where the game runs:
//   1. it builds, and frames keep coming with the player in one region (32 dormant): the frame cost;
//   2. the .bsb: written, its size raw and gzipped (what the export's download costs), loaded back,
//      the same object count;
//   3. a snapshot: written, its size raw and gzipped, restored, the same tick hash;
//   4. a save (world_serialize) and the page's memory (the wasm heap, the JS heap).
// Asserted: everything round-trips, nothing errs, the wasm memory stays under the 2 GB cap with
// room to spare. Timings are printed, not asserted. Every wait is on a condition, never a clock.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

const REGIONS = 33, BODIES = 1800;
sweepScratch();
const scratch = cloneProject('sample', 'scale');
process.on('exit', () => scratch.cleanup());
const pjPath = path.join(scratch.dir, 'project.json');
const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
// what a 120k-object world asks of a project (docs/scale.md ▸ What a project sets at 120k)
pj.caps = Object.assign({}, pj.caps || {}, {
  entities: 262144, colliders: 131072, collider_pairs: 131072, renders: 65536,
  scene_kb: 32768, save_kb: 49152,
  physics_bodies: 4096, physics_colliders: 8192, physics_pairs: 16384,
  components: Object.assign({}, (pj.caps && pj.caps.components) || {}, { RigidBody: 65536, MeshRenderer: 65536 }),
});
pj.heaps = { persistent: 16, sim: 384, asset: 64, frame: 8, debug: 8 };
fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

(async () => {
  const ok = m => console.log('  ok — ' + m);
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const fail = async m => { console.error('FAIL: ' + m); await browser.close().catch(() => {}); process.exit(1); };
  const ctx = await browser.newContext({ viewport: { width: 1200, height: 760 }, deviceScaleFactor: 1 });
  await login(ctx.request);
  const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: scratch.name } });
  if (!pub.ok()) await fail('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300));
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push(e.message));
  page.on('console', m => { if (m.type() === 'error') errors.push(m.text()); });
  await page.goto(BASE + '/game.html');
  await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame && typeof Module !== 'undefined' &&
    Module._bliss_current_tick() > 2, null, { timeout: 90000 });
  const caps = await page.evaluate(() => ['entities', 'renders', 'colliders', 'scene_kb', 'save_kb'].map(k => Module.ccall('bliss_get_cap', 'number', ['string'], [k])));
  if (caps[0] < 262144 || caps[3] < 32768) await fail('the project\'s caps did not apply: ' + JSON.stringify(caps));
  const frames = n => page.evaluate(n => new Promise(r => { let k = 0; const f = () => (++k >= n ? r() : requestAnimationFrame(f)); requestAnimationFrame(f); }), n);
  const stats = () => page.evaluate(() => JSON.parse(UTF8ToString(Module._bliss_stats_json())));

  // ---- 1. build, and frames with 32 regions dormant ----
  if (!(await page.evaluate(() => !!Module._bliss_test_scale_world)))
    await fail('no bliss_test_scale_world: run against an engine built with -DBLISS_TEST_FIXTURES=ON');
  const built = await page.evaluate(([r, b]) => {
    const t0 = performance.now();
    const n = Module._bliss_test_scale_world(r, b, 1);
    return { n, want: Module._bliss_test_scale_world_objects(r, b), ms: performance.now() - t0,
             strings: Module._bliss_table_count ? Module._bliss_table_count() : -1 };
  }, [REGIONS, BODIES]);
  if (built.n !== built.want) await fail(`the world made ${built.n} objects, want ${built.want}`);
  await frames(30);
  const costs = [];
  for (let k = 0; k < 30; k++) { await frames(1); costs.push((await stats()).frame_cost_ms); }
  costs.sort((a, b) => a - b);
  ok(`built ${built.n} objects (${built.strings} strings) in ${built.ms.toFixed(0)} ms; frames keep coming, bliss_frame median ${costs[15].toFixed(2)} ms with 32 regions dormant`);

  // ---- 2. the scene file ----
  const bsb = await page.evaluate(async () => {
    const gz = async u8 => { const s = new Blob([u8]).stream().pipeThrough(new CompressionStream('gzip')); return (await new Response(s).arrayBuffer()).byteLength; };
    let t0 = performance.now();
    const n = Module._bliss_bsb_write();
    const write_ms = performance.now() - t0;
    if (n <= 0) return { n };
    const bytes = Module.HEAPU8.slice(Module._bliss_bsb_buffer(), Module._bliss_bsb_buffer() + n);
    const zipped = await gz(bytes);
    t0 = performance.now();
    const loaded = Module._bliss_bsb_load(n);
    const load_ms = performance.now() - t0;
    return { n, zipped, write_ms, load_ms, loaded, objects: Module._bliss_object_count() };
  });
  if (!(bsb.n > 0)) await fail('the .bsb did not fit scene_kb');
  if (!bsb.loaded || bsb.objects !== built.n) await fail('the .bsb did not load back whole: ' + JSON.stringify(bsb));
  ok(`.bsb ${(bsb.n / 1048576).toFixed(1)} MB, ${(bsb.zipped / 1048576).toFixed(1)} MB gzipped (the download); written in ${bsb.write_ms.toFixed(0)} ms, loaded in ${bsb.load_ms.toFixed(0)} ms, ${bsb.objects} objects`);
  await frames(10);

  // ---- 3. a snapshot ----
  const snap = await page.evaluate(async () => {
    const gz = async u8 => { const s = new Blob([u8]).stream().pipeThrough(new CompressionStream('gzip')); return (await new Response(s).arrayBuffer()).byteLength; };
    const hh = () => Module._bliss_state_hash_hi().toString(16) + ':' + Module._bliss_state_hash_lo().toString(16);
    const before = hh();
    let t0 = performance.now();
    const n = Module._bliss_snapshot_write();
    const write_ms = performance.now() - t0;
    if (n <= 0) return { n };
    const bytes = Module.HEAPU8.slice(Module._bliss_snapshot_buffer(), Module._bliss_snapshot_buffer() + n);
    const zipped = await gz(bytes);
    Module.HEAPU8.set(bytes, Module._bliss_snapshot_buffer());
    t0 = performance.now();
    const restored = Module._bliss_snapshot_restore(n);
    const restore_ms = performance.now() - t0;
    return { n, zipped, write_ms, restore_ms, restored, same: hh() === before };
  });
  if (!(snap.n > 0)) await fail('the snapshot did not fit save_kb');
  if (!snap.restored || !snap.same) await fail('the snapshot did not restore to the same hash: ' + JSON.stringify(snap));
  ok(`snapshot ${(snap.n / 1048576).toFixed(1)} MB, ${(snap.zipped / 1048576).toFixed(1)} MB gzipped; written in ${snap.write_ms.toFixed(0)} ms, restored in ${snap.restore_ms.toFixed(0)} ms to the same hash`);

  // ---- 4. a save, and memory ----
  const save = await page.evaluate(() => { const t0 = performance.now(); const n = Module._bliss_serialize(); return { n, ms: performance.now() - t0 }; });
  const mem = await page.evaluate(() => ({ wasm: Module.HEAPU8.length, js: performance.memory ? performance.memory.usedJSHeapSize : 0 }));
  if (mem.wasm > 1.6 * 1024 * 1024 * 1024) await fail(`the wasm memory is ${(mem.wasm / 1048576).toFixed(0)} MB, too near the 2 GB cap`);
  ok(`save ${save.n > 0 ? (save.n / 1024).toFixed(1) + ' KB in ' + save.ms.toFixed(0) + ' ms' : '(no export)'}; wasm memory ${(mem.wasm / 1048576).toFixed(0)} MB, JS heap ${(mem.js / 1048576).toFixed(0)} MB`);
  // ---- 5. four players in four regions (the multiplayer case) ----
  const extra = await page.evaluate(r => Module._bliss_test_scale_world_add_players(r, 4), REGIONS);
  if (extra !== 3) await fail('the other three players were not made');
  await frames(20);
  const c4 = [];
  for (let k = 0; k < 30; k++) { await frames(1); c4.push((await stats()).frame_cost_ms); }
  c4.sort((a, b) => a - b);
  const mem4 = await page.evaluate(() => ({ wasm: Module.HEAPU8.length, js: performance.memory ? performance.memory.usedJSHeapSize : 0 }));
  if (mem4.wasm > 1.6 * 1024 * 1024 * 1024) await fail(`with four players the wasm memory is ${(mem4.wasm / 1048576).toFixed(0)} MB`);
  ok(`four players in four regions: bliss_frame median ${c4[15].toFixed(2)} ms; wasm memory ${(mem4.wasm / 1048576).toFixed(0)} MB, JS heap ${(mem4.js / 1048576).toFixed(0)} MB`);
  await frames(10);
  if (errors.length) await fail('page errors: ' + errors.slice(0, 5).join(' | '));
  console.log('E2E SCALE: PASS');
  await browser.close();
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + e.message); process.exit(1); });
