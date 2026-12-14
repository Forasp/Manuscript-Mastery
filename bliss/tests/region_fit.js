// region.fit, headless (docs/regions.md ▸ Authoring): a room's occupancy box fitted to the
// colliders it is built from, in the room's OWN frame (turned and scaled), through the op
// protocol, undoable — and an occupant inside the fitted box wakes the room in Play while one
// outside it does not.
//
//   node tests/region_fit.js [--engine build/web/bliss.js]
//
// Needs a web build (bliss.js runs under node). No browser.
'use strict';
const path = require('path');
const { bootEngine } = require('../tools/scene_compiler.js');
const BlissOps = require('../tools/scene_ops.js');

let engine = null;
const args = process.argv.slice(2);
for (let i = 0; i < args.length; ++i) if (args[i] === '--engine') engine = args[++i];

let failures = 0;
const ok = (cond, what) => { console.log(`  ${cond ? 'ok' : 'FAIL'} — ${what}`); if (!cond) ++failures; };
const near = (a, b, eps = 0.002) => Math.abs(a - b) <= eps;

(async () => {
  const M = await bootEngine(engine ? path.resolve(engine) : undefined, true);
  if (!M._bliss_init()) throw new Error('engine init failed');
  const s = BlissOps.createSession(M, {});
  const S = () => s.schema();
  const field = (id, comp, name) => M._bliss_comp_get(S()[comp].id, id, S()[comp].index[name]) / 1000;

  // A two-storey room, turned a quarter about +Y and drawn at scale 2: a 10 x 0.2 x 8 m floor at
  // 0, a 6 m tall back wall, an upper deck at 3 m whose box reaches past the floor's edge, and a
  // ball (a sphere collider) hanging at 5 m. Every collider is a child of the room object.
  s.apply([{ op: 'scene.new', name: 'Fit' }]);
  const yaw = Math.PI / 2;
  const [{ id: room }] = s.apply([{ op: 'object.create', name: 'Room', pos: [250, 0, 0],
                                    rot: [0, Math.sin(yaw / 2), 0, Math.cos(yaw / 2)], scale: 2 }]);
  s.apply([
    { op: 'object.create', parent: room, name: 'Floor', pos: [0, -0.1, 0], components: { Collider: { shape: 1, half_x: 5, half_y: 0.1, half_z: 4 } } },
    { op: 'object.create', parent: room, name: 'Back', pos: [0, 3, -4], components: { Collider: { shape: 1, half_x: 5, half_y: 3, half_z: 0.15 } } },
    { op: 'object.create', parent: room, name: 'Deck', pos: [1, 3, 2.5], components: { Collider: { shape: 1, half_x: 5, half_y: 0.1, half_z: 2 } } },
    { op: 'object.create', parent: room, name: 'Ball', pos: [-3, 5, 0], components: { Collider: { shape: 0, radius: 0.5 } } },
    { op: 'object.create', name: 'Elsewhere', pos: [0, 0, 0], components: { Collider: { shape: 1, half_x: 50, half_y: 1, half_z: 50 } } },
  ]);
  // expected, in the room's own frame: x -5..6 (deck), y -0.2..6 (wall top), z -4.15..4.5 (deck)
  const want = { cx: 0.5, cy: 2.9, cz: 0.175, hx: 5.5, hy: 3.1, hz: 4.325 };

  const r1 = s.applyUndoable([{ op: 'region.fit', id: room, pad: 0 }]);
  ok(M._bliss_comp_has(S().Region.id, room) === 1, 'region.fit attached a Region to the room object');
  const got = { cx: field(room, 'Region', 'center_x'), cy: field(room, 'Region', 'center_y'), cz: field(room, 'Region', 'center_z'),
                hx: field(room, 'Region', 'half_x'), hy: field(room, 'Region', 'half_y'), hz: field(room, 'Region', 'half_z') };
  // 6 mm: the op protocol keeps rotations in milli, so the quarter turn is (0, .707, 0, .707), 0.03 %
  // short of unit — the engine composes and the occupancy test inverts with that same quaternion,
  // so the fitted box is exactly what Play tests against; it is the arithmetic here that is ideal
  ok(Object.keys(want).every(k => near(got[k], want[k], 0.006)),
     `the box holds the room's four colliders, in its own frame, ignoring the turn, the scale and the collider outside it (${JSON.stringify(got)})`);
  s.apply(r1.inverse);
  ok(M._bliss_comp_has(S().Region.id, room) !== 1, 'undo removed the Region it attached');

  s.apply([{ op: 'component.attach', id: room, type: 'Region' }]);
  const r2 = s.applyUndoable([{ op: 'region.fit', id: room }]);
  ok(near(field(room, 'Region', 'half_y'), want.hy + 0.25), 'the default pad grows the box by 0.25 m');
  s.apply(r2.inverse);
  ok(near(field(room, 'Region', 'half_y'), 5) && near(field(room, 'Region', 'center_y'), 0),
     'undo put the default box back on a Region that was already there');
  let threw = false;
  try { s.apply([{ op: 'region.fit', id: s.apply([{ op: 'object.create', name: 'Empty' }])[0].id }]); } catch (e) { threw = true; }
  ok(threw, 'an object with no colliders is refused, not given an empty box');

  // In Play: an occupant inside the fitted box (above the upper deck, 5.8 m up in the room's frame — outside the
  // default box) wakes the AUTO room; outside it (past the floor's far edge) it does not.
  s.apply([{ op: 'region.fit', id: room }]);
  const [{ id: who }] = s.apply([{ op: 'object.create', name: 'Player', pos: [0, 0, 0], components: { RegionOccupant: {} } }]);
  s.apply([{ op: 'scene.finish' }]);
  const place = (lx, ly, lz) => {     // a point in the room's frame → world (turn +90° about Y, scale 2)
    const wx = 250 + 2 * lz, wy = 2 * ly, wz = -2 * lx;
    M._bliss_object_set_pos_milli(who, Math.round(wx * 1000), Math.round(wy * 1000), Math.round(wz * 1000));
  };
  const tick = () => { const t = M._bliss_current_tick(); for (let i = 0; i < 20 && M._bliss_current_tick() === t; ++i) M._bliss_frame(100); };
  place(1, 5.8, 2.5); tick();
  ok(M._bliss_region_awake(room) === 1, 'an occupant standing on the upper deck wakes the room');
  place(0, 1, 7); tick();
  ok(M._bliss_region_awake(room) === 0, 'an occupant past the room\'s far wall lets it sleep');

  console.log(failures ? `  region.fit: ${failures} FAILED` : '  region.fit: all passed');
  process.exit(failures ? 1 : 0);
})().catch(e => { console.error(e); process.exit(1); });
