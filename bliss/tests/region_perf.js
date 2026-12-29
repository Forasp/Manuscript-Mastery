// What a sleeping room costs IN WEBASSEMBLY (docs/regions.md ▸ Cost): `bliss_smoke --regions-perf`'s
// scene, built through the op protocol in bliss.js under node — the engine the browser runs.
// Eleven library rooms of 300 books (rigid bodies with meshes) 60 m apart; the tick and the
// render list with every room awake (books asleep), with ten dormant and one occupied, and with
// the occupied room alone.
//
//   node tests/region_perf.js [--engine build/web/bliss.js] [--rooms 11]
'use strict';
const path = require('path');
const { bootEngine } = require('../tools/scene_compiler.js');
const BlissOps = require('../tools/scene_ops.js');

let engine = null, ROOMS = 11;
const args = process.argv.slice(2);
for (let i = 0; i < args.length; ++i) {
  if (args[i] === '--engine') engine = args[++i];
  else if (args[i] === '--rooms') ROOMS = +args[++i];
}

(async () => {
  const M = await bootEngine(engine ? path.resolve(engine) : undefined, true);
  const cap = (n, v) => M.ccall('bliss_set_cap', 'number', ['string', 'number'], [n, v]);
  cap('entities', 16384); cap('colliders', 4096); cap('collider_pairs', 16384); cap('renders', 8192);
  if (!M._bliss_init_config(16, 256, 16, 4, 1) || !M._bliss_init()) throw new Error('engine init failed');
  M._bliss_set_physics_model(1);
  M._bliss_set_sim_hz(10);
  const s = BlissOps.createSession(M, {});
  const now = () => Number(process.hrtime.bigint()) / 1e6;

  const rooms = [];
  function build(n) {
    rooms.length = 0;
    s.apply([{ op: 'scene.new', name: 'Scene regions' }]);
    for (let r = 0; r < n; ++r) {
      const [{ id: room }] = s.apply([{ op: 'object.create', name: 'Room ' + r, pos: [r * 60, 0, 0],
                                        components: { Region: { half_x: 25, half_z: 25 } } }]);
      rooms.push(room);
      const ops = [{ op: 'object.create', parent: room, name: 'Floor', pos: [0, -0.05, 0],
                     components: { Collider: { shape: 1, half_x: 20, half_y: 0.05, half_z: 20 } } }];
      for (let sh = 0; sh < 10; ++sh) {
        const sx = (sh % 5) * 1.5 - 3, sy = 0.3 + Math.floor(sh / 5) * 0.6;
        ops.push({ op: 'object.create', parent: room, name: 'Board', pos: [sx, sy, 0],
                   components: { Collider: { shape: 1, half_x: 0.6, half_y: 0.01, half_z: 0.15 } } });
        for (let k = 0; k < 30; ++k)
          ops.push({ op: 'object.create', parent: room, name: 'Body', pos: [sx - 0.58 + k * 0.034, sy + 0.12, 0],
                     components: { Collider: { shape: 1, half_x: 0.015, half_y: 0.11, half_z: 0.08 },
                                   RigidBody: { mass: 0.45, start_asleep: k >= 2 ? 1 : 0 },
                                   MeshRenderer: { mesh: 'body' } } });
      }
      s.apply(ops);
    }
    s.apply([{ op: 'object.create', name: 'Player', pos: [0, 1, 2], components: { RegionOccupant: {} } },
             { op: 'scene.finish' }]);
    M._bliss_sim_reset();
  }
  const control = (r, c) => M._bliss_region_set_control(r, c);
  function measure(ticks) {
    let tick = 0, rend = 0;
    for (let t = 0; t < ticks; ++t) {
      const a = now();
      M._bliss_frame(100);
      const b = now();
      M._bliss_render_instances();
      rend += now() - b; tick += b - a;
    }
    return [tick / ticks, rend / ticks];
  }
  const f = x => x.toFixed(3);

  build(ROOMS);
  rooms.forEach(r => control(r, 1000));
  const [settle] = measure(60);
  const [allT, allR] = measure(40);
  const bodies = M._bliss_physics_stat(0);
  rooms.forEach(r => control(r, 0));
  M._bliss_frame(100);
  const [tenT, tenR] = measure(40);
  const stepped = M._bliss_physics_stat(0), drawn = M._bliss_rendered_instances();
  const dormant = rooms.filter(r => M._bliss_region_awake(r) !== 1).length;
  build(1);
  control(rooms[0], 1000);
  measure(60);
  control(rooms[0], 0);
  const [oneT, oneR] = measure(40);
  if (dormant !== ROOMS - 1 || stepped !== 300 || drawn !== 300) {
    console.error(`region perf: ${dormant} dormant, ${stepped} bodies stepped, ${drawn} drawn`); process.exit(1);
  }
  console.log(`region perf (wasm, node ${process.version}): ${ROOMS} rooms x 300 bodies (${bodies} bodies): settling ${f(settle)} ms/tick; ` +
              `all awake and asleep ${f(allT)} ms/tick, render list ${f(allR)} ms; ${ROOMS - 1} dormant + 1 occupied ` +
              `${f(tenT)} ms/tick, render list ${f(tenR)} ms; the occupied room alone ${f(oneT)} ms/tick, render list ` +
              `${f(oneR)} ms -> ${ROOMS - 1} dormant rooms cost ${f(tenT - oneT)} ms/tick and ${f(tenR - oneR)} ms of render list`);
})().catch(e => { console.error(e); process.exit(1); });
