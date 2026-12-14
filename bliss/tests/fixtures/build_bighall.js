#!/usr/bin/env node
// THE BIG ROOM fixture project — "bighall" (2026-11-26, docs/lighting.md ▸ Big rooms).
//
//   python tests/fixtures/make_bighall_assets.py     (once: the kit, compiled by the importer)
//   node tests/fixtures/build_bighall.js [--engine build/web-fx/bliss.js]
//
// The big-room target (docs/decisions.md ▸ Regions): rooms of 2,000 sq ft (~186 m²) and more, several floors. This is
// the perf scene for rendering INSIDE one awake room: a 19 × 10 m hall (190 m²), two floors (a
// U-shaped gallery at 3.5 m), 3,000 books in 16 cover variants on 18 bookcases (books are the
// cases' children: a scene has at most 256 roots), 60 lights — 40 candles that all ask for a
// shadow, 8 hanging lamps that do too, 12 unshadowed wall spots — and the evening sun through
// five tall windows, with light shafts. tests/e2e_bigroom.js measures it.
//
// Re-runnable and seeded; the output is committed.
'use strict';
const fs = require('fs');
const path = require('path');

const REPO = path.join(__dirname, '..', '..');
const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const ENGINE = path.resolve(arg('engine', path.join(REPO, 'build', 'web-fx', 'bliss.js')));
const OUT = path.join(__dirname, 'projects', 'bighall');
const WORK = '_fixture_bighall_build';
const WORK_DIR = path.join(REPO, 'projects', WORK);

const PROJECT = {
  name: 'bighall',
  title: 'Big Hall',
  default_scene: 'hall.bscene',
  scenes: ['hall.bscene'],
  sim_hz: 10,
  lighting_model: 'advanced',
  // 24 cube shadows at 256² (37.7 MB), at most 4 redrawn a frame; 2048² cascades
  lighting: { shadow_lights: 24, cube_size: 256, cascade_size: 2048, shadow_updates: 4, shaft_steps: 24 },
  camera: { near: 0.05, far: 300 },             // real metres: a shelf you stand beside is not cut away
};

let seed = 20261126;
const rnd = () => { seed = (seed * 1103515245 + 12345) >>> 0; return (seed >>> 8) / 16777216; };
const obj = (name, pos, components, extra = {}) =>
  ({ op: 'object.create', name, pos: pos || [0, 0, 0], ...(components ? { components } : {}), ...extra });
const mesh = (mesh, more = {}) => ({ MeshRenderer: { mesh, ...more } });
const qy = deg => { const h = deg * Math.PI / 360; return [0, Math.sin(h), 0, Math.cos(h)]; };
const qyx = (yaw, pitch) => {            // yaw about Y, then pitch about the turned X
  const hy = yaw * Math.PI / 360, hp = pitch * Math.PI / 360;
  const [sy, cy, sp, cp] = [Math.sin(hy), Math.cos(hy), Math.sin(hp), Math.cos(hp)];
  return [cy * sp, sy * cp, -sy * sp, cy * cp];
};
// a model of several parts: the first part on the object, the rest as children at its origin
const parts = (name, stem, n, pos, extra = {}, more = {}) => {
  const tag = '$' + name.replace(/\W/g, '_');
  return [obj(name, pos, mesh(stem, more), { as: tag, ...extra }),
          ...[...Array(n - 1).keys()].map(k => obj(`${name} part ${k + 1}`, [0, 0, 0], mesh(`${stem}-${k + 1}`, more), { parent: tag }))];
};

const SHELVES = [0.06, 0.52, 0.98, 1.44, 1.9];
const BOOKS = [['SM_Book_Octavo', 0.032, 0.55], ['SM_Book_Quarto', 0.05, 0.3], ['SM_Book_Folio', 0.07, 0.15]];
const pickBook = () => { let r = rnd(); for (const b of BOOKS) { if (r < b[2]) return b; r -= b[2]; } return BOOKS[0]; };

function hall() {
  const ops = [
    obj('Camera', [-8, 1.7, 3], { Camera: { enabled: 1, player: 0, dist: 10, height: 3 } }),
    obj('Environment', [0, 0, 0], { Environment: {
      sky_r: 0.42, sky_g: 0.3, sky_b: 0.26,
      ambient_r: 0.42, ambient_g: 0.36, ambient_b: 0.4, ground_r: 0.3, ground_g: 0.22, ground_b: 0.16, ambient: 0.13,
      fog_r: 0.22, fog_g: 0.16, fog_b: 0.13, fog_density: 0.012, fog_start: 3, exposure: 1.35, shafts: 1.4 } }),
    // the evening sun, low in the south-south-west: its beams cross the hall through the five
    // windows and land on the gallery and the north shelves
    obj('Evening Sun', [0, 12, 12], { Light: { on: 1, intensity: 2.6, col_r: 1, col_g: 0.64, col_b: 0.38,
                                                shadows: 1, shadow_distance: 40 } }, { rot: qyx(14, -19) }),
    ...parts('Hall', 'SM_HallShell', 3, [0, 0, 0]),
    ...parts('Gallery', 'SM_Gallery', 2, [0, 0, 0]),
  ];
  // 18 BOOKCASES on the north wall — nine under the gallery, nine on it — 3,000 books
  let left = 3000, cases = 0;
  for (const [floor, y] of [['Ground', 0], ['Gallery', 3.5]]) {
    for (let i = 0; i < 9; i++, cases++) {
      const tag = `$case${cases}`;
      ops.push(obj(`${floor} Case ${i + 1}`, [-8 + 2 * i, y, -5], mesh('SM_Bookcase'), { as: tag, rot: qy(180) }));
      const want = Math.round(left / (18 - cases));
      left -= want;
      let shelf = 0, x = -0.95, k = 0;
      while (k < want) {
        const [m, thick] = pickBook();
        const s = 0.9 + 0.2 * rnd();
        const w = thick * s;
        if (x + w > 0.95) { shelf = (shelf + 1) % SHELVES.length; x = -0.95; continue; }
        ops.push(obj(`Book ${cases + 1}.${k + 1}`, [x + w / 2, SHELVES[shelf], -0.045],
          mesh(m, { material: 'hall_covers', variant: Math.floor(rnd() * 16), vis_scale: s }), { parent: tag }));
        x += w + 0.002; k++;
      }
    }
  }
  // READING TABLES: five down the hall, one at each end of the gallery
  const tables = [[-6, 0, 1.2], [-3, 0, 1.2], [0, 0, 1.2], [3, 0, 1.2], [6, 0, 1.2], [-8.25, 3.5, 2], [8.25, 3.5, 2]];
  tables.forEach((p, i) => ops.push(obj(`Table ${i + 1}`, p, mesh('SM_ReadingTable'), { rot: i >= 5 ? qy(90) : [0, 0, 0, 1] })));
  // 40 CANDLES, every one asking for a shadow (the budget gives the nearest 24 a cube)
  const candle = (name, p, light) => [
    ...parts(name, 'SM_Candle', 3, p),
    obj(name + ' Light', [0, 0.25, 0], { PointLight: { intensity: 1.4, col_r: 1, col_g: 0.68, col_b: 0.4, range: 4.5,
      flicker: 0.15, flicker_speed: 6, shadows: 1, bounce: 0.25, ...light } }, { parent: '$' + name.replace(/\W/g, '_') }) ];
  let nc = 0;
  for (const [x, y, z] of tables.slice(0, 5)) for (const dx of [-0.5, 0.5]) ops.push(...candle(`Candle ${++nc}`, [x + dx, y + 0.75, z]));
  for (const [x, y, z] of tables.slice(5)) ops.push(...candle(`Candle ${++nc}`, [x, y + 0.75, z]));
  for (let i = 0; i < 12; i++) ops.push(...candle(`Candle ${++nc}`, [-6.6 + 1.2 * i, 3.5 + 1.03, -2.5]));   // on the rail
  for (const y of [2.55, 6.05]) for (const x of [-7, -3, 1, 5])                                           // north wall brackets
    ops.push(...candle(`Candle ${++nc}`, [x, y, -4.55], { intensity: 1.6, range: 5 }));
  for (const y of [2.3, 5.8]) for (const x of [-9.2, 9.2]) for (const z of [-1, 2.5])                    // east and west walls
    ops.push(...candle(`Candle ${++nc}`, [x, y, z], { intensity: 1.6, range: 5 }));
  // 8 HANGING LAMPS over the open middle, shadowed
  let nl = 0;
  for (const z of [0.6, 3]) for (const x of [-5.25, -1.75, 1.75, 5.25]) {
    const tag = `$lamp${++nl}`;
    ops.push(obj(`Lamp ${nl}`, [x, 6.2, z], mesh('SM_Lamp'), { as: tag }),
             obj(`Lamp ${nl} Light`, [0, -0.15, 0], { PointLight: { intensity: 3, col_r: 1, col_g: 0.78, col_b: 0.55,
               range: 8, flicker: 0.05, flicker_speed: 4, shadows: 1, bounce: 0.2 } }, { parent: tag }));
  }
  // 12 WALL SPOTS, unshadowed: six on the south piers, six under the gallery's edge
  let ns = 0;
  for (const x of [-9, -5.4, -1.8, 1.8, 5.4, 9])
    ops.push(obj(`Pier Spot ${++ns}`, [x, 3.2, 4.7], { SpotLight: { intensity: 3.5, col_r: 1, col_g: 0.86, col_b: 0.66,
      range: 8, inner_angle: 20, outer_angle: 38, bounce: 0.1 } }, { rot: qyx(0, -55) }));
  for (const x of [-7.5, -4.5, -1.5, 1.5, 4.5, 7.5])
    ops.push(obj(`Gallery Spot ${++ns}`, [x, 3.15, -2.3], { SpotLight: { intensity: 3, col_r: 1, col_g: 0.82, col_b: 0.6,
      range: 6, inner_angle: 22, outer_angle: 40, bounce: 0.1 } }, { rot: qyx(180, -60) }));
  ops.push({ op: 'scene.finish' });
  return { ops, counts: { cases, candles: nc, lamps: nl, spots: ns } };
}

(async () => {
  const { openSession } = require(path.join(REPO, 'tools', 'scene_api.js'));
  fs.rmSync(WORK_DIR, { recursive: true, force: true });
  fs.mkdirSync(path.join(WORK_DIR, 'scenes'), { recursive: true });
  fs.cpSync(path.join(OUT, 'assets'), path.join(WORK_DIR, 'assets'), { recursive: true });
  fs.writeFileSync(path.join(WORK_DIR, 'project.json'), JSON.stringify({ ...PROJECT, name: WORK }, null, 2) + '\n');
  try {
    const { ops, counts } = hall();
    const s = await openSession({ engine: ENGINE, project: WORK, scene: 'hall', create: 'Hall' });
    const t0 = Date.now();
    s.apply([{ op: 'scene.new', name: 'Hall' }, ...ops]);
    const r = s.save();
    console.log(`hall: ${r.objects} objects, ${r.bytes} B (${ops.length} ops in ${Date.now() - t0} ms); ` +
                `${counts.cases} cases, ${counts.candles} candles, ${counts.lamps} lamps, ${counts.spots} spots`);
    fs.mkdirSync(path.join(OUT, 'scenes'), { recursive: true });
    for (const f of fs.readdirSync(path.join(WORK_DIR, 'scenes')))
      fs.copyFileSync(path.join(WORK_DIR, 'scenes', f), path.join(OUT, 'scenes', f));
    fs.writeFileSync(path.join(OUT, 'project.json'), JSON.stringify(PROJECT, null, 2) + '\n');
    console.log('fixture project written: ' + OUT);
  } finally {
    fs.rmSync(WORK_DIR, { recursive: true, force: true });
  }
  process.exit(0);
})().catch(e => { console.error('build_bighall failed: ' + (e.stack || e.message)); process.exit(1); });
