#!/usr/bin/env node
// THE WHOLE LIBRARY, IN EDGE (2026-11-26; docs/scale.md). The browser half of
// bliss_smoke --library-stress: what a player's frame costs when every book on every shelf is a
// small DYNAMIC body (the scale target: 200-1000 items a room, 32 rooms).
//
//   BLISS_PORT=8318 BLISS_CHROMIUM=<edge> node tests/e2e_library_stress.js [--out results.json]
//
// A scratch copy of the `bighall` fixture project (its octavo book mesh and 16-layer cover array,
// advanced lighting), physics_model advanced at 30 Hz, the caps and heaps the scale needs, and two
// generated scenes, each published and played in game.html on the dev server:
//   A  one room, LIB_ONE (1000) books placed AWAKE on 20 shelves: the whole room settling at once,
//      then at rest
//   B  the library: LIB_ROOMS (32) rooms x LIB_BOOKS (625) books, placed asleep; the avatar's room
//      awake, every other room dormant
// For each it records, from the page's own frames (vsync and the frame cap off): the frame interval,
// the engine's frame (sim + render list), the renderer's JS, the sim's physics and hash zones,
// draw calls and instances drawn, the snapshot, the world save and a late joiner's package.
// It proves: both scenes load whole; dormant rooms neither step nor draw; the books are ONE
// instanced draw per pass (draw calls do not grow with books); no page errors. The rest it prints.
// Waits are on conditions, never on clocks. Needs Edge with WebGPU (the advanced model).
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const OUTFILE = arg('out', null);
const ROOMS = +(process.env.LIB_ROOMS || 32), BOOKS = +(process.env.LIB_BOOKS || 625), ONE = +(process.env.LIB_ONE || 1000);
const PER_SHELF = 50, COLS = 5, TIERS = 4, HZ = 30;
const SPACING = 250000;                          // rooms 250 m apart (separate places, one scene)
// LIB_ATLAS (default 1): the books' covers come from an ATLAS material (docs/lighting.md ▸ Atlases):
// the fixture's 16 cover layers as 4 x 4 grids, 256 covers in one material, each book its own tile.
// LIB_ATLAS=0: the fixture's plain 16-layer cover array, a layer a cover.
const ATLAS = process.env.LIB_ATLAS !== '0';
const COVERS = ATLAS ? 'library_covers' : 'hall_covers', NCOVERS = ATLAS ? 256 : 16;
const GPU_ARGS = ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11',
                  '--disable-gpu-vsync', '--disable-frame-rate-limit'];

// ---- the scenes (.bscene format 3; entity fields carry 1-based document-order serials) -------
function libraryScene(title, nrooms, books, asleep) {
  const out = ['<?xml version="1.0" encoding="UTF-8"?>', `<scene format="3" name="${title}" speed_milli="1000">`];
  const c = (n, f) => `<c n="${n}" ${Object.entries(f).map(([k, v]) => `${k}="${v}"`).join(' ')}/>`;
  const env = c('Environment', { sky_r: 420, sky_g: 300, sky_b: 260, sky_texture: '', sky_tint_r: 1000, sky_tint_g: 1000,
    sky_tint_b: 1000, ambient_r: 700, ambient_g: 620, ambient_b: 560, ground_r: 300, ground_g: 220, ground_b: 160,
    ambient: 450, fog_r: 220, fog_g: 160, fog_b: 130, fog_density: 0, fog_start: 3000, exposure: 1000, shafts: 0 });
  out.push(`  <o name="Avatar" pos="0 1600 2000" rot="0 0 0 1000" scale="1000">${c('RegionOccupant', { enabled: 1000 })}</o>`);
  let nbooks = 0;
  for (let r = 0; r < nrooms; r++) {
    const rn = String(r).padStart(2, '0');
    out.push(`  <o name="Room ${rn}" pos="${r * SPACING} 0 0" rot="0 0 0 1000" scale="1000">` +
             c('Region', { half_x: 30000, half_y: 6000, half_z: 30000 }) + env);
    const box = (name, x, y, z, hx, hy, hz, extra = '') =>
      out.push(`    <o name="${name}" pos="${x} ${y} ${z}" rot="0 0 0 1000" scale="1000">` +
               c('Collider', { shape: 1000, half_x: hx, half_y: hy, half_z: hz }) + extra + '</o>');
    box(`Room ${rn} floor`, 0, -50, 0, 25000, 50, 25000);
    out.push(`    <o name="Room ${rn} lamp" pos="0 3000 -4000" rot="0 0 0 1000" scale="1000">` +
             c('PointLight', { on: 1000, intensity: 1600, col_r: 1000, col_g: 800, col_b: 600, range: 12000, flicker: 0,
                               flicker_speed: 0, shadows: 0, bounce: 250 }) + '</o>');
    for (let b = 0, s = 0; b < books; ++s) {
      const col = s % COLS, tier = Math.floor(s / COLS) % TIERS, row = Math.floor(s / (COLS * TIERS));
      const sx = col * 2200 - 4400, sy = 300 + tier * 400, sz = row * 1500 - 6000;
      const sn = String(s).padStart(2, '0');
      box(`Room ${rn} shelf ${sn}`, sx, sy, sz, 900, 10, 120);
      for (let k = 0; k < PER_SHELF && b < books; ++k, ++b, ++nbooks) {
        const mr = c('MeshRenderer', { mesh: 'SM_Book_Octavo', tint_r: 1000, tint_g: 1000, tint_b: 1000, vis_scale: 915,
          visible: 1000, material: COVERS, cast_shadows: 1000, variant: ((b * 7) % NCOVERS) * 1000 });
        const rb = c('RigidBody', { mass: 450, start_asleep: asleep ? 1000 : 0 });
        box(`Room ${rn} shelf ${sn} book ${String(k).padStart(2, '0')}`, sx - 850 + k * 34, sy + 10 + 110 + 1, sz,
            15, 110, 80, rb + mr);
      }
    }
    out.push('  </o>');
  }
  out.push('</scene>', '');
  return { xml: out.join('\n'), books: nbooks };
}

sweepScratch();
const scratch = cloneProject('bighall', 'library');
process.on('exit', () => scratch.cleanup());
const PROJECT = scratch.name;
const A = libraryScene('One room', 1, ONE, false);
const B = libraryScene('Library', ROOMS, BOOKS, true);
fs.writeFileSync(path.join(scratch.dir, 'scenes', 'one_room.bscene'), A.xml);
fs.writeFileSync(path.join(scratch.dir, 'scenes', 'library.bscene'), B.xml);
if (ATLAS) {
  const hall = JSON.parse(fs.readFileSync(path.join(scratch.dir, 'assets', 'hall_covers.bmat'), 'utf8'));
  fs.writeFileSync(path.join(scratch.dir, 'assets', 'library_covers.bmat'),
                   JSON.stringify({ ...hall, atlas: [4, 4], atlas_pad: 0 }, null, 2) + '\n');
}
const pjPath = path.join(scratch.dir, 'project.json');
const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
const objects = ROOMS * (BOOKS + Math.ceil(BOOKS / PER_SHELF) + 3) + 64;
const pow2 = v => { let p = 1024; while (p < v) p *= 2; return p; };
Object.assign(pj, {
  scenes: ['one_room.bscene', 'library.bscene'], physics_model: 'advanced', sim_hz: HZ,
  caps: { entities: pow2(objects * 1.25), colliders: pow2(objects), collider_pairs: pow2(objects * 2),
          renders: pow2(Math.max(ONE, ROOMS * BOOKS) + 256),     // no "strings": the boot table grows to the library
          scene_kb: 65536, save_kb: 65536,
          components: { RigidBody: pow2(ROOMS * BOOKS + 64), MeshRenderer: pow2(ROOMS * BOOKS + 64),
                        Region: 64, Environment: 64, PointLight: 64 } },
  heaps: { persistent: 16, sim: +(process.env.LIB_SIM_MB || 512), asset: 64, frame: 8, debug: 8 },
});
// the advanced model sized for what can be awake at once (docs/project-json.md ▸ Awake budgets);
// LIB_BUDGET=0 measures the solver sized for the whole scene, as before the budgets
const BUDGET = process.env.LIB_BUDGET !== '0';
if (BUDGET) Object.assign(pj.caps, { physics_bodies: 4096, physics_colliders: 8192, physics_pairs: 16384 });

// LIB_DRY=<dir>: write the project there (project.json and both scenes) and stop: for compiling by hand
if (process.env.LIB_DRY) {
  const d = process.env.LIB_DRY;
  fs.mkdirSync(path.join(d, 'scenes'), { recursive: true });
  pj.default_scene = 'one_room.bscene';
  fs.writeFileSync(path.join(d, 'project.json'), JSON.stringify(pj, null, 2) + '\n');
  fs.writeFileSync(path.join(d, 'scenes', 'one_room.bscene'), A.xml);
  fs.writeFileSync(path.join(d, 'scenes', 'library.bscene'), B.xml);
  process.exit(0);
}

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js'), args: GPU_ARGS });
  const errors = [];
  let cur = null;
  const fail = async msg => {
    console.error('FAIL: ' + msg);
    try { await browser.close(); } catch (e) { /**/ }
    process.exit(1);
  };
  const ok = msg => console.log('  ok — ' + msg);
  const until = async (p, fn, a, what, timeout = 120000) => {
    try { await p.waitForFunction(fn, a, { timeout }); } catch (e) { await fail('timed out waiting for ' + what); }
  };
  const api = (await browser.newContext()).request;
  await login(api);

  const med = a => { const s = [...a].sort((x, y) => x - y); return s.length ? s[Math.floor(s.length / 2)] : 0; };
  const p95 = a => { const s = [...a].sort((x, y) => x - y); return s.length ? s[Math.floor(s.length * 0.95)] : 0; };
  const results = {};

  async function play(scene, title, books, phases) {
    pj.default_scene = scene;
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
    const pub = await api.post(BASE + '/api/publish', { data: { project: PROJECT } });
    if (!pub.ok()) await fail('publish ' + scene + ': ' + pub.status() + ' ' + (await pub.text()).slice(0, 400));
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 }, deviceScaleFactor: 1 });
    const g = await ctx.newPage();
    cur = g;
    g.on('pageerror', e => errors.push(`${scene}: pageerror: ${e.message}`));
    g.on('console', m => { if (m.type() === 'error' && !/Failed to load resource|favicon/.test(m.text())) errors.push(`${scene}: ${m.text()}`); });
    await g.goto(BASE + '/game.html');
    await until(g, t => typeof inGame !== 'undefined' && inGame && engineReady &&
                        UTF8ToString(Module._bliss_scene_name()) === t, title, `game.html to load "${title}"`);
    await until(g, () => GL.backend && GL.backend !== 'webgpu-pending', null, 'the renderer backend to be chosen');
    const backend = await g.evaluate(() => GL.backend);
    if (backend !== 'webgpu') { console.log(`[library] ${backend}, not WebGPU: the advanced model does not run here; SKIP`); await browser.close(); process.exit(0); }
    await until(g, c => typeof meshIds !== 'undefined' && meshIds.SM_Book_Octavo !== undefined &&
                         typeof BlissWebGPU !== 'undefined' && BlissWebGPU.material(c) && BlissWebGPU.material(c).layers,
                COVERS, 'the book mesh and its cover array');
    // instrument the page's own loop. A frame that ran sim ticks is timed per tick (the sim's
    // cost, with its physics and hash zones); every frame gives its interval (vsync and the frame
    // cap are off, so the interval is what a frame costs) and the renderer's JS. `hold` feeds the
    // engine dt 0: frames run, ticks do not (a scene reloaded under it starts at its first tick).
    await g.evaluate(() => {
      window.__L = { tick: [], phys: [], hash: [], dt: [], rv: [], draws: [], ticks: 0, last: 0, on: false, hold: false };
      const L = window.__L, F = Module._bliss_frame, RV = window.renderViewport;
      Module._bliss_frame = function (dt) {
        const t0 = Module._bliss_current_tick();
        const a = performance.now(); const r = F.call(this, L.hold ? 0 : dt); const b = performance.now();
        const n = Module._bliss_current_tick() - t0;
        if (L.on) {
          if (L.last) L.dt.push(a - L.last);
          if (n > 0) {
            L.ticks += n;
            L.tick.push((b - a) / n);
            const st = JSON.parse(UTF8ToString(Module._bliss_stats_json()));
            const z = k => (st.prof.find(p => p.name === k) || { ms: 0 }).ms / n;
            L.phys.push(z('sim.physics')); L.hash.push(z('sim.hash'));
          }
        }
        L.last = a;
        return r;
      };
      window.renderViewport = function (...x) {
        const a = performance.now(); const r = RV.apply(this, x);
        if (L.on) { L.rv.push(performance.now() - a);
                    if (typeof BlissLighting !== 'undefined' && BlissLighting.stats) L.draws.push(BlissLighting.stats.draws || 0); }
        return r;
      };
      Module._bliss_set_profiling(1);
      Module._bliss_camera_look_at(0, 1.2, -5.5, Math.PI, 0.25, 9);     // the room's first bookcase row
    });
    const out = {};
    for (const [name, ticks, before] of phases) {
      await g.evaluate(() => { const L = window.__L; for (const k of ['tick', 'phys', 'hash', 'dt', 'rv', 'draws']) L[k].length = 0;
                               L.ticks = 0; L.last = 0; L.on = false; });
      if (before) await g.evaluate(before);
      await g.evaluate(() => { window.__L.on = true; });
      await until(g, n => window.__L.ticks >= n, ticks, `${ticks} ticks of ${name}`);
      const L = await g.evaluate(() => { window.__L.on = false; const s = BlissLighting.stats;
        return { ...window.__L, instances: s.instances, visible: s.visible, bodies: Module._bliss_physics_stat(0),
                 awake: Module._bliss_physics_stat(1), drawn: Module._bliss_rendered_instances() }; });
      const mean = x => x.length ? x.reduce((p, q) => p + q, 0) / x.length : 0;
      const r = { tick_ms: +mean(L.tick).toFixed(3), tick_p95_ms: +p95(L.tick).toFixed(3), tick_max_ms: +Math.max(0, ...L.tick).toFixed(3),
                  physics_ms: +mean(L.phys).toFixed(3), hash_ms: +mean(L.hash).toFixed(3),
                  frame_ms: +med(L.dt).toFixed(3), frame_p95_ms: +p95(L.dt).toFixed(3), render_js_ms: +med(L.rv).toFixed(3),
                  draw_calls: med(L.draws), instances_listed: L.drawn, visible: L.visible, bodies: L.bodies, awake: L.awake,
                  ticks: L.ticks, frames: L.dt.length };
      out[name] = r;
      console.log(`[library] ${scene} ${name.padEnd(10)} sim ${r.tick_ms} ms/tick (p95 ${r.tick_p95_ms}, max ${r.tick_max_ms}; ` +
                  `physics ${r.physics_ms}, hash ${r.hash_ms}) | frame ${r.frame_ms} ms (p95 ${r.frame_p95_ms}), renderer JS ` +
                  `${r.render_js_ms} | ${r.draw_calls} draw calls, ${r.instances_listed} listed, ${r.visible} visible | ` +
                  `bodies ${r.bodies}, awake ${r.awake} | ${r.ticks} ticks in ${r.frames} frames`);
    }
    // what a session moves
    const bytes = await g.evaluate(() => {
      const snap = Module._bliss_snapshot_write(), save = Module._bliss_serialize();
      let pkg = 0;
      let pack_ms = 0, raw = 0;
      if (Module._bliss_net_host(2)) {
        const t = performance.now(); pkg = Module._bliss_net_package_write(1, 0); pack_ms = performance.now() - t;
        raw = Module._bliss_net_package_raw_bytes ? Module._bliss_net_package_raw_bytes() : 0;
        Module._bliss_net_stop();
      }
      const sim = JSON.parse(UTF8ToString(Module._bliss_stats_json())).heaps.find(h => h.name === 'sim');
      const budget = Module.ccall('bliss_get_cap', 'number', ['string'], ['physics_bodies']);
      const compose = Module._bliss_compose_visited ? { visited: Module._bliss_compose_visited(), skipped: Module._bliss_compose_skipped(),
                                                        match: Module._bliss_worlds_match_full() } : null;
      const strings = Module._bliss_table_count(), strings_boot = Module.ccall('bliss_get_cap', 'number', ['string'], ['strings']);
      return { compose, strings, strings_boot, physics_bodies: budget, snapshot: snap, save, join_package: pkg, join_write_ms: +pack_ms.toFixed(1), join_unpacked: raw, sim_heap_mb: +(sim.used / 1048576).toFixed(1),
               physics_mb: +(Module._bliss_physics_heap_bytes() / 1048576).toFixed(1) };
    });
    out.bytes = bytes;
    console.log(`[library] ${scene} snapshot ${bytes.snapshot} B, save ${bytes.save} B, join package ${bytes.join_package} B ` +
                `(written in ${bytes.join_write_ms} ms); ` +
                `sim heap ${bytes.sim_heap_mb} MB used (physics ${bytes.physics_mb} MB)`);
    await ctx.close();
    return out;
  }

  // ---- A: one room, every book awake at once, then at rest ----
  // settling: the scene reloaded under a held sim, so the first measured tick is its first
  const a = await play('one_room.bscene', 'One room', A.books, [
    ['settling', 30, async () => { window.__L.hold = true; await loadStartScene(); window.__L.hold = false; }],
    ['at rest', 90, null],
  ]);
  results.one_room = a;
  if (a['at rest'].bodies !== ONE) await fail(`one room: ${a['at rest'].bodies} bodies, want ${ONE}`);
  ok(`one room, ${ONE} dynamic books: settling ${a.settling.tick_ms} ms/tick, at rest ${a['at rest'].tick_ms} ms/tick; ` +
     `${a['at rest'].draw_calls} draw calls`);

  // ---- B: the library, one room occupied ----
  const b = await play('library.bscene', 'Library', B.books, [['one room', 90, null]]);
  results.library = b;
  const b1 = b['one room'];
  if (b1.bodies !== BOOKS || b1.instances_listed !== BOOKS)
    await fail(`library: ${b1.bodies} bodies stepped and ${b1.instances_listed} listed, want only the occupied room's ${BOOKS}`);
  ok(`library, ${ROOMS} x ${BOOKS} = ${B.books} books: the dormant rooms step and draw nothing (${b1.bodies} bodies, ` +
     `${b1.instances_listed} listed); sim ${b1.tick_ms} ms/tick`);
  // draw calls do not grow with books: the library's occupied room draws no more than room A
  if (b1.draw_calls > a['at rest'].draw_calls)
    await fail(`draw calls grew with the library: ${b1.draw_calls} vs one room's ${a['at rest'].draw_calls}`);
  // the sleeping rooms are not composed (the write barrier), and every world is still the full pass's
  const C = b.bytes.compose;
  if (C && (C.skipped < ROOMS - 1 || C.match !== 1))
    await fail(`the compose did not skip the sleeping rooms exactly: ${JSON.stringify(C)}`);
  if (C) ok(`the compose visited ${C.visited} objects and skipped ${C.skipped} sleeping rooms; every world transform is the full pass's`);
  // the library's names outgrow the table the engine boots with: it grows, nothing is refused
  if (!(b.bytes.strings > B.books && b.bytes.strings_boot < b.bytes.strings))
    await fail(`the string table did not grow to the library: ${b.bytes.strings} strings (boot ${b.bytes.strings_boot})`);
  ok(`the string table grew from its boot ${b.bytes.strings_boot} entries to the library's ${b.bytes.strings} names`);
  if (BUDGET && (b.bytes.physics_bodies !== 4096 || !(b.bytes.physics_mb < 40)))
    await fail(`the awake budget did not reach the engine: physics_bodies ${b.bytes.physics_bodies}, solver ${b.bytes.physics_mb} MB`);
  if (BUDGET) ok(`the solver sized for what is awake: physics_bodies ${b.bytes.physics_bodies}, ${b.bytes.physics_mb} MB of sim heap`);
  ok(`draw calls do not grow with books (${a['at rest'].draw_calls} for 1000 in one room, ${b1.draw_calls} for the library)`);

  const real = errors.filter(e => !/favicon/.test(e));
  if (real.length) await fail('page errors:\n  ' + real.join('\n  '));
  ok('no page errors');
  if (OUTFILE) fs.writeFileSync(OUTFILE, JSON.stringify(results, null, 2));
  console.log('E2E LIBRARY STRESS: ALL PASS');
  await browser.close();
})();
