#!/usr/bin/env node
// THE ADVANCED LIGHTING FIXTURE PROJECT — "candlelit" (2026-11-25).
//
//   python tests/fixtures/make_lighting_assets.py     (once: meshes, materials, maps)
//   node tests/fixtures/build_candlelit.js [--engine build/web-fx/bliss.js]
//
// A neutral reading room lit the way the advanced model is meant to be used: the budget
// scene the perf target is measured against (docs/decisions.md ▸ Lighting models) —
// 32 lights: 24 flickering candles that all ASK for a shadow (the engine budget gives
// the nearest four a cube), a hearth, 4 wall spots, 3 unshadowed fill lights — plus a cold
// moon whose cascades throw the walls' shadows across the floor, every material map the
// importer and the .bmat format carry, a hemisphere ambient and fog.
//
// project.json opts in: "lighting_model": "advanced". Authored through the op protocol
// (tools/scene_api.js) like any project, then copied into tests/fixtures/projects/candlelit.
// Re-runnable; the output is committed.
'use strict';
const fs = require('fs');
const path = require('path');

const REPO = path.join(__dirname, '..', '..');
const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const ENGINE = path.resolve(arg('engine', path.join(REPO, 'build', 'web-fx', 'bliss.js')));
const OUT = path.join(__dirname, 'projects', 'candlelit');
const WORK = '_fixture_candlelit_build';
const WORK_DIR = path.join(REPO, 'projects', WORK);

const PROJECT = {
  name: 'candlelit',
  title: 'Candlelit',
  default_scene: 'reading_room.bscene',
  scenes: ['reading_room.bscene', 'plain.bscene', 'window_room.bscene'],
  sim_hz: 10,
  lighting_model: 'advanced',
  lighting: { shadow_lights: 4, cube_size: 512, cascade_size: 1024 },
};

const obj = (name, pos, components, extra = {}) =>
  ({ op: 'object.create', name, pos: pos || [0, 0, 0], ...(components ? { components } : {}), ...extra });
// size: MeshRenderer.vis_scale, NOT the object's scale. The mesh pass draws vis_scale only
// (docs/status.md, open item from 2026-11-25), so a fixture that wants a 28 m floor says so here.
const mesh = (mesh, material, more = {}) => ({ MeshRenderer: { mesh, ...(material ? { material } : {}), ...more } });
const qx = deg => { const h = deg * Math.PI / 360; return [Math.sin(h), 0, 0, Math.cos(h)]; };
const qyx = (yaw, pitch) => {            // yaw about Y, then pitch about the turned X
  const hy = yaw * Math.PI / 360, hp = pitch * Math.PI / 360;
  const [sy, cy, sp, cp] = [Math.sin(hy), Math.cos(hy), Math.sin(hp), Math.cos(hp)];
  return [cy * sp, sy * cp, -sy * sp, cy * cp];
};

function readingRoom() {
  const ops = [
    obj('Camera', [0, 6, 14], { Camera: { enabled: 1, player: 0, dist: 14, height: 6 } }),
    obj('Environment', [0, 0, 0], { Environment: {
      sky_r: 0.02, sky_g: 0.025, sky_b: 0.045,
      ambient_r: 0.32, ambient_g: 0.36, ambient_b: 0.52, ground_r: 0.3, ground_g: 0.22, ground_b: 0.16,
      ambient: 0.22, fog_r: 0.07, fog_g: 0.055, fog_b: 0.045, fog_density: 0.035, fog_start: 4, exposure: 1.25 } }),
    // a cold moon high and to one side: its cascades lay the walls' shadows over the floor
    obj('Moon', [0, 20, 0], { Light: { on: 1, intensity: 0.35, col_r: 0.6, col_g: 0.7, col_b: 1,
                                       shadows: 1, shadow_distance: 40 } }, { rot: qyx(35, -55) }),
    obj('Floor', [0, -14, 0], mesh('crate', 'stone', { vis_scale: 14 })),
    obj('Walls', [0, 0, 0], null, { as: '$walls' }),
    ...[[26, 0], [-26, 0], [0, 26], [0, -26]].map(([x, z], i) =>
      obj('Wall ' + (i + 1), [x, -8, z], mesh('crate', 'stone', { vis_scale: 14 }), { parent: '$walls' })),
    obj('Columns', [0, 0, 0], null, { as: '$cols' }),
    ...[[-8, -8], [8, -8], [-8, 8], [8, 8]].map(([x, z], i) =>
      obj('Column ' + (i + 1), [x, 3, z], mesh('pillar', 'stone', { vis_scale: 3 }), { parent: '$cols' })),
    obj('Probe', [0, 1.5, -11.8], mesh('crate', 'probe', { vis_scale: 1.2 })),
    obj('Rune Stones', [0, 0, 0], null, { as: '$runes' }),
    ...[[-5, 1, -9], [5, 1, -9], [0, 1, 9.5]].map((p, i) =>
      obj('Rune ' + (i + 1), p, mesh('crate', 'rune', { vis_scale: 0.5 }), { parent: '$runes' })),
    obj('Brass Orb', [2.5, 0.6, 2.5], mesh('crate', 'brass', { vis_scale: 0.6 })),
    obj('Iron-bound Chest', [-2.5, 0.7, 2], mesh('lit_crate', null, { vis_scale: 0.7 })),   // its imported material
    // VARIANTS: four books, one mesh, one material (covers), one draw bucket — a cover each
    obj('Books', [0.5, 0, 6], null, { as: '$books' }),
    ...[0, 1, 2, 3].map(k => obj('Book ' + (k + 1), [k * 0.7, 0.3, 0],
        mesh('crate', 'covers', { vis_scale: 0.3, variant: k }), { parent: '$books' })),
    obj('Candles', [0, 0, 0], null, { as: '$candles' }),
  ];
  // 24 candles: an outer ring of 14, an inner ring of 10, each on a pedestal
  const spots = [];
  for (let i = 0; i < 14; i++) { const a = i / 14 * Math.PI * 2; spots.push([Math.cos(a) * 9.5, Math.sin(a) * 9.5]); }
  for (let i = 0; i < 10; i++) { const a = (i + 0.5) / 10 * Math.PI * 2; spots.push([Math.cos(a) * 4.5, Math.sin(a) * 4.5]); }
  spots.forEach(([x, z], i) => {
    const tag = '$c' + i;
    ops.push(obj('Candle ' + (i + 1), [x, 0, z], null, { parent: '$candles', as: tag }));
    ops.push(obj('Pedestal', [0, 0.45, 0], mesh('crate', 'stone', { vis_scale: 0.45 }), { parent: tag }));
    ops.push(obj('Stick', [0, 1.05, 0], mesh('pillar', 'wax', { cast_shadows: 0, vis_scale: 0.15 }), { parent: tag }));
    ops.push(obj('Flame', [0, 1.33, 0], { ...mesh('pillar', 'flame', { cast_shadows: 0, vis_scale: 0.1 }),
      PointLight: { intensity: 2.2, col_r: 1, col_g: 0.68, col_b: 0.4, range: 5, flicker: 0.25,
                    flicker_speed: 6 + (i % 5), shadows: 1, bounce: 0.3 } }, { parent: tag }));
  });
  ops.push(
    obj('Hearth', [0, 0.8, -10.5], { PointLight: { intensity: 5, col_r: 1, col_g: 0.5, col_b: 0.2, range: 11,
                                                   flicker: 0.15, flicker_speed: 3, shadows: 1, bounce: 0.4 } }),
    obj('Sconces', [0, 0, 0], null, { as: '$sconces' }),
    ...[[-11.5, 0, -90], [11.5, 0, 90], [0, 11.5, 0], [6, -11.5, 180]].map(([x, z, yaw], i) =>
      obj('Sconce ' + (i + 1), [x, 4.5, z], { SpotLight: { intensity: 4, col_r: 1, col_g: 0.85, col_b: 0.65,
        range: 9, inner_angle: 18, outer_angle: 34, bounce: 0.1 } },
        { parent: '$sconces', rot: qyx(yaw, -70) })),
    obj('Fill', [0, 0, 0], null, { as: '$fill' }),
    ...[[-6, 3, 0], [6, 3, 0], [0, 3, -6]].map((p, i) =>
      obj('Fill ' + (i + 1), p, { PointLight: { intensity: 0.5, col_r: 0.7, col_g: 0.75, col_b: 1, range: 8,
                                               bounce: 0 } }, { parent: '$fill' })),
    { op: 'scene.finish' });
  return ops;
}

// the same objects, nothing advanced in them: what the simple model draws for a scene that
// names no lights and no materials must be what it always drew
function plain() {
  return [
    obj('Environment', [0, 0, 0], { Environment: { sky_r: 0.16, sky_g: 0.24, sky_b: 0.36 },
                                    Light: { on: 1, intensity: 1.1 } }, { rot: qx(-50) }),
    ...[-4, 0, 4].map((x, i) => obj('Crate ' + i, [x, 0, 0], mesh('crate'))),
    obj('Pillar', [0, 0, -4], mesh('pillar')),
    { op: 'scene.finish' },
  ];
}


// THE WINDOW ROOM (2026-11-25, docs/atmosphere.md): the day and its effects. A 12 m room whose
// west wall has ONE opening; an Atmosphere whose keys put the window light low in the west at
// dusk (so a beam crosses the room and lands on the brass plate), steep from the north at noon
// (no beam: the wall takes it), and nowhere at night. Dust motes hang in the room so the beam
// shows in the air; a candle smokes, wisps curl over a cursed book, soot, a dust patch, a tea
// stain and a fallen page lie on the floor.
const akey = (name, time, season, o) => obj(name, [0, 0, 0], { AtmosphereKey: { time, season, ...o } }, { parent: '$atmo' });
function windowRoom() {
  return [
    obj('Camera', [4, 2, 3], { Camera: { enabled: 1, player: 0, dist: 8, height: 2 } }),
    obj('Environment', [0, 0, 0], { Environment: { sky_r: 0.3, sky_g: 0.3, sky_b: 0.35 } }),
    obj('Atmosphere', [0, 0, 0], { Atmosphere: { time: 18, season: 3.4 } }, { as: '$atmo' }),
    obj('Window Light', [0, 8, 0], { Light: { on: 1, shadows: 1, shadow_distance: 24 } }, { parent: '$atmo', as: '$wl' }),
    akey('Night', 0, -1, { sun_r: 0.5, sun_g: 0.6, sun_b: 0.9, sun_intensity: 0.05, sun_elevation: 30, sun_azimuth: 0,
         sky_r: 0.02, sky_g: 0.025, sky_b: 0.05, ambient_r: 0.2, ambient_g: 0.22, ambient_b: 0.36, ambient: 0.2,
         fog_r: 0.03, fog_g: 0.03, fog_b: 0.05, fog_density: 0.02, exposure: 1.4, shafts: 0 }),
    akey('Dawn', 6, -1, { sun_r: 1, sun_g: 0.72, sun_b: 0.52, sun_intensity: 0.7, sun_elevation: 10, sun_azimuth: 90,
         sky_r: 0.35, sky_g: 0.3, sky_b: 0.36, ambient_r: 0.45, ambient_g: 0.42, ambient_b: 0.5, ambient: 0.3,
         fog_r: 0.3, fog_g: 0.27, fog_b: 0.3, fog_density: 0.02, exposure: 1.2, shafts: 0.6 }),
    akey('Noon', 12, -1, { sun_r: 1, sun_g: 0.96, sun_b: 0.9, sun_intensity: 1.4, sun_elevation: 60, sun_azimuth: 0,
         sky_r: 0.55, sky_g: 0.6, sky_b: 0.65, ambient_r: 0.55, ambient_g: 0.58, ambient_b: 0.62, ambient: 0.45,
         fog_r: 0.5, fog_g: 0.5, fog_b: 0.52, fog_density: 0.01, exposure: 1, shafts: 0.25 }),
    akey('Dusk', 18, -1, { sun_r: 1, sun_g: 0.6, sun_b: 0.34, sun_intensity: 2.2, sun_elevation: 12, sun_azimuth: -90,
         sky_r: 0.45, sky_g: 0.3, sky_b: 0.24, ambient_r: 0.4, ambient_g: 0.3, ambient_b: 0.26, ambient: 0.16,
         fog_r: 0.3, fog_g: 0.2, fog_b: 0.16, fog_density: 0.02, exposure: 1.3, shafts: 1.6 }),
    akey('Winter Noon', 12, 0, { sun_r: 0.92, sun_g: 0.96, sun_b: 1, sun_intensity: 1.7, sun_elevation: 30, sun_azimuth: 0,
         sky_r: 0.72, sky_g: 0.77, sky_b: 0.82, ambient_r: 0.6, ambient_g: 0.66, ambient_b: 0.78, ambient: 0.55,
         fog_r: 0.65, fog_g: 0.7, fog_b: 0.76, fog_density: 0.01, exposure: 1, shafts: 0.2 }),
    akey('Autumn Dusk', 18, 3, { sun_r: 0.9, sun_g: 0.52, sun_b: 0.25, sun_intensity: 2, sun_elevation: 12, sun_azimuth: -90,
         sky_r: 0.4, sky_g: 0.24, sky_b: 0.14, ambient_r: 0.42, ambient_g: 0.3, ambient_b: 0.2, ambient: 0.15,
         fog_r: 0.32, fog_g: 0.2, fog_b: 0.11, fog_density: 0.025, exposure: 1.3, shafts: 1.8 }),
    { op: 'component.set', id: '$atmo', type: 'Atmosphere', fields: { sun: '$wl' } },
    // the room: floor, ceiling, three whole walls and a west wall built around one opening
    obj('Floor', [0, -6, 0], mesh('crate', 'stone', { vis_scale: 6 })),
    obj('Ceiling', [0, 11, 0], mesh('crate', 'stone', { vis_scale: 6 })),
    obj('East Wall', [12, 0, 0], mesh('crate', 'stone', { vis_scale: 6 })),
    obj('North Wall', [0, 0, -12], mesh('crate', 'stone', { vis_scale: 6 })),
    obj('South Wall', [0, 0, 12], mesh('crate', 'stone', { vis_scale: 6 })),
    obj('West Wall S', [-12, 0, -6.6], mesh('crate', 'stone', { vis_scale: 6 })),
    obj('West Wall N', [-12, 0, 6.6], mesh('crate', 'stone', { vis_scale: 6 })),
    obj('Sill', [-6.75, 0.75, 0], mesh('crate', 'stone', { vis_scale: 0.75 })),
    obj('Lintel', [-6.75, 4.25, 0], mesh('crate', 'stone', { vis_scale: 0.75 })),
    // where the dusk beam lands: the puzzle's mark (a game would test it with its own clock)
    obj('Brass Plate', [0.6, 0.02, 0], mesh('crate', 'brass', { vis_scale: 0.3 })),
    obj('Dust in the Air', [0, 2.2, 0], { ParticleEmitter: { rate: 60, lifetime: 10, speed: 0.02, spread: 180,
      drag: 0.3, turbulence: 0.08, size: 0.016, size_end: 0.016, col_r: 1, col_g: 0.95, col_b: 0.85,
      col_end_r: 1, col_end_g: 0.95, col_end_b: 0.85, alpha: 0.9, alpha_end: 0, shape: 2, extent: 4, blend: 1,
      lit: 1, max: 800 } }),
    obj('Table', [3, 0.45, -3], mesh('crate', 'stone', { vis_scale: 0.45 }), { as: '$table' }),
    obj('Candle', [0, 0.75, 0], { ...mesh('pillar', 'wax', { vis_scale: 0.15, cast_shadows: 0 }),
      PointLight: { intensity: 1.6, col_r: 1, col_g: 0.68, col_b: 0.4, range: 5, flicker: 0.2, flicker_speed: 7, bounce: 0.3 } },
      { parent: '$table' }),
    obj('Smoke', [0, 0.95, 0], { ParticleEmitter: { rate: 14, lifetime: 3.5, speed: 0.25, spread: 8, gravity: 0.05,
      drag: 0.6, turbulence: 0.15, size: 0.04, size_end: 0.3, col_r: 0.55, col_g: 0.52, col_b: 0.5,
      col_end_r: 0.42, col_end_g: 0.42, col_end_b: 0.45, alpha: 0.35, alpha_end: 0, blend: 0, lit: 1, max: 64 } },
      { parent: '$table' }),
    obj('Cursed Book', [-2, 0.15, 3], mesh('crate', 'covers', { vis_scale: 0.15, variant: 0 })),
    obj('Wisps', [-2, 0.4, 3], { ParticleEmitter: { rate: 18, lifetime: 2.5, speed: 0.4, spread: 60, gravity: 0.1,
      drag: 0.8, turbulence: 0.5, size: 0.08, size_end: 0.02, col_r: 0.45, col_g: 0.2, col_b: 0.75,
      col_end_r: 0.1, col_end_g: 0.6, col_end_b: 0.5, alpha: 0.9, alpha_end: 0, shape: 1, extent: 0.4,
      blend: 1, lit: 0, emissive: 2, max: 128 } }),
    obj('Soot', [3.5, 0, 1.5], { Decal: { mode: 0, col_r: 0.12, col_g: 0.1, col_b: 0.09, opacity: 0.9,
      size_x: 1.6, size_y: 0.6, size_z: 1.6 } }),
    obj('Dust Patch', [-4.5, 0, -3.5], { Decal: { mode: 1, col_r: 0.78, col_g: 0.74, col_b: 0.66, opacity: 0.6,
      size_x: 2.5, size_y: 0.5, size_z: 2.5 } }),
    obj('Tea Stain', [1.8, 0.92, -3], { Decal: { mode: 0, col_r: 0.62, col_g: 0.45, col_b: 0.28, opacity: 0.8,
      size_x: 0.5, size_y: 0.3, size_z: 0.5 } }),
    obj('Fallen Page', [-1.5, 0, -1], { Decal: { mode: 1, material: 'covers', variant: 2, opacity: 1,
      size_x: 0.6, size_y: 0.3, size_z: 0.8 } }, { rot: [0, Math.sin(0.3), 0, Math.cos(0.3)] }),
    { op: 'scene.finish' },
  ];
}

(async () => {
  const { openSession } = require(path.join(REPO, 'tools', 'scene_api.js'));
  fs.rmSync(WORK_DIR, { recursive: true, force: true });
  fs.mkdirSync(path.join(WORK_DIR, 'scenes'), { recursive: true });
  fs.cpSync(path.join(OUT, 'assets'), path.join(WORK_DIR, 'assets'), { recursive: true });
  fs.writeFileSync(path.join(WORK_DIR, 'project.json'), JSON.stringify({ ...PROJECT, name: WORK }, null, 2) + '\n');
  try {
    for (const [id, title, ops] of [['reading_room', 'Reading Room', readingRoom()], ['plain', 'Plain', plain()],
                                     ['window_room', 'Window Room', windowRoom()]]) {
      const s = await openSession({ engine: ENGINE, project: WORK, scene: id, create: title });
      s.apply([{ op: 'scene.new', name: title }, ...ops]);
      const r = s.save();
      console.log(`${id}: ${r.objects} objects, ${r.bytes} B`);
    }
    fs.mkdirSync(path.join(OUT, 'scenes'), { recursive: true });
    for (const f of fs.readdirSync(path.join(WORK_DIR, 'scenes')))
      fs.copyFileSync(path.join(WORK_DIR, 'scenes', f), path.join(OUT, 'scenes', f));
    fs.writeFileSync(path.join(OUT, 'project.json'), JSON.stringify(PROJECT, null, 2) + '\n');
    console.log('fixture project written: ' + OUT);
  } finally {
    fs.rmSync(WORK_DIR, { recursive: true, force: true });
  }
  process.exit(0);
})().catch(e => { console.error('build_candlelit failed: ' + (e.stack || e.message)); process.exit(1); });
