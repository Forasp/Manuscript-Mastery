#!/usr/bin/env node
// THE E2E FIXTURE PROJECT — "sample": a neutral project the browser suites work on
// (cloned per run by tests/lib/scratch_project.js, never edited in place).
//
//   node tests/fixtures/make_assets.py      (once: the meshes, the tone, the sprite)
//   node tests/fixtures/build_sample.js [--engine build/web-fx/bliss.js]
//
// Authored through the op protocol (tools/scene_api.js) like any project, against an
// engine built with -DBLISS_TEST_FIXTURES=ON, because the scenes carry the fixture
// game's components (tests/fixtures/game). Writes tests/fixtures/projects/sample/
// {project.json, scenes/*.bscene, scenes/*.bsb}. Re-runnable; the output is committed.
//
//   courtyard   Camera, Environment + Light, "Props" (three crates with colliders and
//               TestStats), "Columns" (two pillars), "Movers" (four TestMovers), an
//               inactive "Prefabs" container with a template, a TestSpawner pointing at
//               it, a sprite marker, 16 full-colour sprite tiles, a looping music source,
//               a HUD canvas with a button to the hall, TestFlow
//   hall        a canvas with buttons back to the courtyard and a counter, TestFlow
//   music_room  one looping AudioSource on the music bus, play_on_start
'use strict';
const fs = require('fs');
const path = require('path');

const REPO = path.join(__dirname, '..', '..');
const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const ENGINE = path.resolve(arg('engine', path.join(REPO, 'build', 'web-fx', 'bliss.js')));
const OUT = path.join(__dirname, 'projects', 'sample');
const WORK = '_fixture_sample_build';     // authored in projects/, then copied out
const WORK_DIR = require('../../tools/projects_dir.js').projectDir(WORK);

const PROJECT = {
  name: 'sample',
  title: 'Sample',
  default_scene: 'courtyard.bscene',
  scenes: ['courtyard.bscene', 'hall.bscene', 'music_room.bscene'],
  sim_hz: 10,
};

const obj = (name, pos, components, extra = {}) =>
  ({ op: 'object.create', name, pos: pos || [0, 0, 0], ...(components ? { components } : {}), ...extra });
// a fixed box from (l, t) to (r, b) pixels, anchored top-left (offset_r/_b are insets from
// the anchor, so a box reaching right of it is negative)
const btnFields = (l, t, r, b) => ({ anchor_min_x: 0, anchor_min_y: 0, anchor_max_x: 0, anchor_max_y: 0,
                                     offset_l: l, offset_t: t, offset_r: -r, offset_b: -b, text_size: 20 });

const SCENES = {
  courtyard: ['Courtyard', [
    obj('Camera', [0, 20, 30], { Camera: { enabled: 1, player: 0, dist: 30, height: 20 } }),
    obj('Environment', [0, 0, 0], { Environment: { sky_r: 0.16, sky_g: 0.24, sky_b: 0.36 },
                                    Light: { on: 1, intensity: 1.1 } }),
    obj('Props', [0, 0, 0], null, { as: '$props' }),
    ...['A', 'B', 'C'].map((n, i) => obj('Crate ' + n, [-6 + 6 * i, 0, 0],
        { MeshRenderer: { mesh: 'crate' }, Collider: { radius: 1.5 }, TestStats: { hp: 30, max_hp: 30 } },
        { parent: '$props' })),
    obj('Columns', [0, 0, -8], null, { as: '$cols' }),
    obj('Pillar L', [-10, 0, 0], { MeshRenderer: { mesh: 'pillar' } }, { parent: '$cols' }),
    obj('Pillar R', [10, 0, 0], { MeshRenderer: { mesh: 'pillar' } }, { parent: '$cols' }),
    obj('Movers', [0, 0, 12], null, { as: '$movers' }),
    ...[1, 2, 3, 4].map(i => obj('Mover ' + i, [-9 + 6 * (i - 1), 0, 0],
        { MeshRenderer: { mesh: 'crate' }, TestMover: { speed: 20 } }, { parent: '$movers' })),
    obj('Prefabs', [0, -50, 0], null, { as: '$prefabs', active: false }),
    obj('Crate Template', [0, 0, 0], { MeshRenderer: { mesh: 'crate' }, TestStats: { hp: 10, max_hp: 10 } },
        { parent: '$prefabs', as: '$tmpl' }),
    obj('Spawner', [0, 0, 6], { TestSpawner: { prefab: '$tmpl', count: 3 } }),
    obj('Marker', [0, 1, -3], { SpriteRenderer: { sprite: 'marker', size: 24, visible: 1 } }),
    obj('Tiles', [0, 0, 0], null, { as: '$tiles' }),
    ...Array.from({ length: 16 }, (_, k) => obj('Tile ' + (k + 1), [-6 + 4 * (k % 4), 0, -6 + 4 * Math.floor(k / 4)],
        { SpriteRenderer: { sprite: 'tile', size: 40, visible: 1 } }, { parent: '$tiles' })),
    obj('Music', [0, 0, 0], { AudioSource: { clip: 'tone', loop: 1, bus: 1, play_on_start: 1, volume: 0.3 } }),
    obj('Flow', [0, 0, 0], { TestFlow: { enabled: 1 } }),
    { op: 'ui.add', type: 'canvas', as: '$hud' },
    { op: 'ui.add', parent: '$hud', type: 'text', text: 'Courtyard', fields: btnFields(20, 20, 260, 52) },
    { op: 'ui.add', parent: '$hud', type: 'button', text: 'To the hall', event: 'test.go.hall',
      fields: btnFields(20, 64, 220, 104) },
    { op: 'scene.finish' },
  ]],
  hall: ['Hall', [
    obj('Camera', [0, 20, 30], { Camera: { enabled: 1, player: 0, dist: 30, height: 20 } }),
    obj('Environment', [0, 0, 0], { Environment: { sky_r: 0.3, sky_g: 0.2, sky_b: 0.25 },
                                    Light: { on: 1, intensity: 1 } }),
    obj('Crate', [0, 0, 0], { MeshRenderer: { mesh: 'crate' } }),
    obj('Flow', [0, 0, 0], { TestFlow: { enabled: 1 } }),
    { op: 'ui.add', type: 'canvas', as: '$ui' },
    { op: 'ui.add', parent: '$ui', type: 'text', text: 'Hall', fields: btnFields(20, 20, 260, 52) },
    { op: 'ui.add', parent: '$ui', type: 'button', text: 'Back', event: 'test.go.courtyard',
      fields: btnFields(20, 64, 220, 104) },
    { op: 'ui.add', parent: '$ui', type: 'button', text: 'Count', event: 'test.count',
      fields: btnFields(20, 116, 220, 156) },
    { op: 'scene.finish' },
  ]],
  music_room: ['Music Room', [
    obj('Camera', [0, 20, 30], { Camera: { enabled: 1, player: 0, dist: 30, height: 20 } }),
    obj('Music', [0, 0, 0], { AudioSource: { clip: 'tone', loop: 1, bus: 1, play_on_start: 1, volume: 0.5 } }),
    { op: 'scene.finish' },
  ]],
};

(async () => {
  const { openSession } = require(path.join(REPO, 'tools', 'scene_api.js'));
  fs.rmSync(WORK_DIR, { recursive: true, force: true });
  fs.mkdirSync(path.join(WORK_DIR, 'scenes'), { recursive: true });
  fs.writeFileSync(path.join(WORK_DIR, 'project.json'), JSON.stringify({ ...PROJECT, name: WORK }, null, 2) + '\n');
  try {
    for (const [id, [title, ops]] of Object.entries(SCENES)) {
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
})().catch(e => { console.error('build_sample failed: ' + (e.stack || e.message)); process.exit(1); });
