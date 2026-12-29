// E2E: WEB PERFORMANCE AT A LARGE SCENE'S SCALE (2026-11-28; bliss_smoke --web-perf is the native half), in Edge.
//
//   BLISS_PORT=8318 BLISS_CHROMIUM=<edge> node tests/e2e_web_perf.js [--regions 16] [--bodies 300]
//
// A many-region scene (a scratch copy of the `bighall` fixture: advanced lighting, the LOD body)
// gets REGIONS regions of BODIES bodies each, one awake at a time, and is published and played in the
// player shell (game.html). The engine's "only what changed" paths — the entity view and the
// render floats from the EntityPool's change log, the region gate's memo, the awake-mesh render
// list — are checked against the full walks they replaced, IN THE PAGE: at each step the entity
// view and the render list are taken, then taken again with bliss_set_full_walks(1), and must be
// the same bytes. Steps: boot; the avatar walked into three rooms in turn (each wakes, the last
// sleeps); a body moved by a write between frames; the avatar walked out of every room.
// Also: the shortcut paths ran (view_stat / region_gate_stat counters), only the awake room's
// bodies are listed, the tick goes on, no page errors. Timings of both paths are printed.
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject } = require('./lib/scratch_project.js');

const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? +process.argv[i + 1] : d; };
const REGIONS = arg('regions', 16), BODIES = arg('bodies', 300), PER_ROW = 25;
const SPACING = 100000;                                // milli: 100 m between rooms

function denseScene() {
  const out = ['<?xml version="1.0" encoding="UTF-8"?>', '<scene format="3" name="Web Perf Scene" speed_milli="1000">'];
  out.push('  <o name="Avatar" pos="0 1600 0" rot="0 0 0 1000" scale="1000">', '    <c n="RegionOccupant" enabled="1000"/>', '  </o>');
  for (let r = 0; r < REGIONS; r++) {
    out.push(`  <o name="Room ${r}" pos="${r * SPACING} 0 0" rot="0 0 0 1000" scale="1000">`,
             '    <c n="Region" half_x="30000" half_y="6000" half_z="30000"/>');
    for (let b = 0; b < BODIES; b++) {
      const x = -12000 + (b % PER_ROW) * 1000, z = -12000 + Math.floor(b / PER_ROW) * 1500;
      out.push(`    <o name="R${r} body ${b}" pos="${x} 1000 ${z}" rot="0 0 0 1000" scale="1000">`,
               `      <c n="MeshRenderer" mesh="SM_Slab_S" tint_r="1000" tint_g="1000" tint_b="1000" vis_scale="915" visible="1000" material="hall_faces" cast_shadows="1000" variant="${(b % 4) * 1000}"/>`,
               '    </o>');
    }
    out.push('  </o>');
  }
  out.push('</scene>', '');
  return out.join('\n');
}

(async () => {
  const W = { timeout: 120000 };
  const ok = msg => console.log('  ok — ' + msg);
  const errors = [];
  const browsers = [];
  let cleanup = () => {};
  const fail = msg => { console.error('FAIL: ' + msg); cleanup(); process.exit(1); };

  const proj = cloneProject('bighall', 'webperf');
  cleanup = () => { proj.cleanup(); for (const b of browsers) b.close().catch(() => {}); };
  fs.writeFileSync(path.join(proj.dir, 'scenes', 'dense.bscene'), denseScene());
  const pjPath = path.join(proj.dir, 'project.json');
  const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
  pj.scenes.push('dense.bscene');
  pj.default_scene = 'dense.bscene';
  pj.caps = Object.assign({}, pj.caps, { entities: 32768, renders: 16384, scene_kb: 8192, save_kb: 16384,
                                         components: { MeshRenderer: 16384 } });
  fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

  const EXE = require('./chromium_path.js');
  const admin = await chromium.launch({ executablePath: EXE });
  browsers.push(admin);
  const api = (await admin.newContext()).request;
  await login(api);
  const pub = await api.post(BASE + '/api/publish', { data: { project: proj.name } });
  if (!pub.ok()) fail('publish: ' + pub.status() + ' ' + await pub.text());
  ok(`published ${proj.name}: ${REGIONS} rooms x ${BODIES} bodies (${REGIONS * BODIES} meshes)`);

  const b = await chromium.launch({ executablePath: EXE, args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'] });
  browsers.push(b);
  const p = await (await b.newContext({ viewport: { width: 800, height: 500 } })).newPage();
  p.on('pageerror', e => errors.push(e.message));
  if (process.env.WP_DEBUG) p.on('console', m => console.log('  [page] ' + m.text()));
  await p.goto(`${BASE}/game.html`);                    // the player shell plays what was published
  try {
    await p.waitForFunction(() => typeof engineReady !== 'undefined' && engineReady && typeof Module !== 'undefined' &&
      Module._bliss_current_tick() > 2 && Module._bliss_object_count() > 1000, null, W);
  } catch (e) { fail('the scene did not boot: ' + e.message.split('\n')[0]); }
  if (!await p.evaluate(() => typeof Module._bliss_set_full_walks === 'function')) fail('no bliss_set_full_walks: an engine without the full-walks hook');
  const frames = n => p.evaluate(n => new Promise(r => { let k = 0; const f = () => (++k >= n ? r() : requestAnimationFrame(f)); requestAnimationFrame(f); }), n);
  const ids = await p.evaluate(() => {
    const m = {};
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e)) { const n = UTF8ToString(Module._bliss_object_name(e)); if (/^(Avatar|Room \d+|R\d+ body 0)$/.test(n)) m[n] = e; }
    return m;
  });
  const rooms = [...Array(REGIONS).keys()].map(r => ids['Room ' + r]);
  if (ids.Avatar === undefined || rooms.some(e => e === undefined)) fail('the scene is missing its avatar or a room: ' + JSON.stringify(ids).slice(0, 200));
  ok(`booted: ${await p.evaluate(() => Module._bliss_object_count())} objects`);

  // the two paths, in one frame: the shortcut's bytes, then the full walk's; and their costs
  const compare = async label => {
    const r = await p.evaluate(() => {
      const fnv = (u8) => { let h = 0x811c9dc5 >>> 0; for (let i = 0; i < u8.length; i++) h = Math.imul(h ^ u8[i], 16777619) >>> 0; return h; };
      const view = () => { const hi = Module._bliss_high_index(); return new Uint8Array(Module.HEAPU8.buffer, Module._bliss_entity_view(), hi * 40).slice(); };
      const list = () => {
        const ptr = Module._bliss_render_instances(), n = Module._bliss_rendered_instances(), fl = Module._bliss_render_instance_floats();
        const dl = Module._bliss_render_draw_list(), nc = Module.HEAP32[dl >> 2];
        return { inst: new Uint8Array(Module.HEAPU8.buffer, ptr, n * fl * 4).slice(), dl: new Uint8Array(Module.HEAPU8.buffer, dl, (1 + 3 * nc) * 4).slice(), n, nc };
      };
      const t0 = performance.now(); const v1 = view(); const t1 = performance.now(); const l1 = list(); const t2 = performance.now();
      Module._bliss_set_full_walks(1);
      const t3 = performance.now(); const v2 = view(); const t4 = performance.now(); const l2 = list(); const t5 = performance.now();
      Module._bliss_set_full_walks(0);
      return { view: fnv(v1) === fnv(v2) && v1.length === v2.length, list: fnv(l1.inst) === fnv(l2.inst) && fnv(l1.dl) === fnv(l2.dl),
               listed: l1.n, cmds: l1.nc, fast: [t1 - t0, t2 - t1], full: [t4 - t3, t5 - t4] };
    });
    if (!r.view) fail(`${label}: the entity view differs from the full walk's`);
    if (!r.list) fail(`${label}: the render list differs from the full walk's`);
    return r;
  };
  const awakeRooms = () => p.evaluate(R => R.map(e => Module._bliss_region_awake(e)).join(''), rooms);
  const walkTo = async r => {
    const x = r < 0 ? -SPACING : r * SPACING;
    await p.evaluate(([e, x]) => Module._bliss_object_set_pos_milli(e, x, 1600, 0), [ids.Avatar, x]);
    const want = rooms.map((_, k) => (k === r ? '1' : '0')).join('');
    try { await p.waitForFunction(([R, w]) => R.map(e => Module._bliss_region_awake(e)).join('') === w, [rooms, want], W); }
    catch (e) { fail(`walked to room ${r}: rooms awake ${await awakeRooms()}, want ${want}`); }
    await frames(3);
  };
  const s0 = await p.evaluate(() => [Module._bliss_view_stat(0), Module._bliss_view_stat(1), Module._bliss_region_gate_stat(0)]);
  let times = { fast: [0, 0], full: [0, 0], n: 0 };
  const note = r => { times.fast[0] += r.fast[0]; times.fast[1] += r.fast[1]; times.full[0] += r.full[0]; times.full[1] += r.full[1]; times.n++; };

  await frames(5);
  let r = await compare('boot');
  note(r);
  ok(`boot (room 0 awake: ${await awakeRooms()}): view and render list = the full walks' (${r.listed} listed, ${r.cmds} draw commands)`);
  if (r.listed > BODIES + 16) fail(`boot: ${r.listed} instances listed — more than one room's ${BODIES} bodies`);
  for (const room of [Math.floor(REGIONS / 2), REGIONS - 1, 0]) {
    await walkTo(room);
    r = await compare('room ' + room);
    note(r);
    if (r.listed < BODIES || r.listed > BODIES + 16) fail(`room ${room}: ${r.listed} listed, want its ${BODIES} bodies`);
    ok(`walked into room ${room} (it alone awake): view and render list = the full walks' (${r.listed} listed)`);
  }
  // a body moved between frames (a write the compose picks up): its row and its record follow
  const body = ids['R0 body 0'];
  // The write is to the LOCAL transform (bliss_object_set_pos_milli); the world transform, and so the
  // entity view's row, is composed by the next sim tick (a frame composes only what a frame hook
  // moved). At 10 Hz that is up to 100 ms away: three display frames (~50 ms) were often too few on a
  // loaded machine (y still 1). So wait for the compose itself, bounded; the sim must keep running.
  await p.evaluate(e => Module._bliss_object_set_pos_milli(e, -12000, 2500, -12000), body);
  const landed = await p.waitForFunction(e => Math.abs(Module.HEAPF32[(Module._bliss_entity_view() >> 2) + e * 10 + 1] - 2.5) < 1e-3, body, { timeout: 20000 })
    .then(() => true, () => false);
  r = await compare('a body moved');
  note(r);
  const y = await p.evaluate(e => Module.HEAPF32[(Module._bliss_entity_view() >> 2) + e * 10 + 1], body);
  if (!landed || Math.abs(y - 2.5) > 1e-3) fail(`a body moved: after 20 s its entity-view row says y = ${y}, want 2.5 (no tick composed it?)`);
  ok('a body moved by a write between frames: its view row followed, view and list = the full walks\'');
  await walkTo(-1);
  r = await compare('every room asleep');
  note(r);
  if (r.listed > 16) fail(`every room asleep: ${r.listed} listed`);
  ok(`the avatar out of every room: nothing of the scene listed (${r.listed}), view and list = the full walks'`);

  const s1 = await p.evaluate(() => [Module._bliss_view_stat(0), Module._bliss_view_stat(1), Module._bliss_region_gate_stat(0)]);
  const logged = s1[0] - s0[0], walks = s1[1] - s0[1], memo = s1[2] - s0[2];
  // compare() itself walks once per step (the full pass); the frames between ran the log
  if (logged < 20) fail(`the entity view followed the change log ${logged} times (walked ${walks})`);
  if (memo < 20) fail(`the region gate answered from its memo ${memo} times`);
  ok(`the shortcuts ran: entity view from the log ${logged}x (walked ${walks}x), gate memo ${memo}x`);
  const ms = v => (v / times.n).toFixed(3);
  console.log(`  entity view ${ms(times.fast[0])} ms (full walk ${ms(times.full[0])} ms), render list ${ms(times.fast[1])} ms (full walk ${ms(times.full[1])} ms), per step`);
  if (errors.length) fail('page errors: ' + errors.slice(0, 3).join(' | '));
  cleanup();
  console.log('PASS: e2e_web_perf');
  process.exit(0);
})();
