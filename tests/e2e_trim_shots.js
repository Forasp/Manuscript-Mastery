// THE WALL TRIM'S SHOTS (#252): the Vestibule from the two places of the report (the tall windows with the rails across
// them; the gallery wall where the rails stopped short), before and after, the same camera. Headless Edge only, no
// pointer lock (stub, ?nolock=1).
//
//   node tests/e2e_trim_shots.js --label before|after [--web build/web/bliss] [--shots <dir>] [--views <file>]
// --views: a JSON list of [name, x, y, z, yaw, pitch] in place of the ones below (one stand per room, for a contact sheet).
// Shots: build/review-shots/trim252/<label>/<view>.png.
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const EDGE = L.edge();
const r = L.reporter();
const LABEL = L.arg('label', 'after');
const SHOTS = L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'trim252', LABEL));
// [name, engine x, z, yaw (deg; 0 looks +Z = the layout's north, 90 looks +X = its west), pitch (deg; negative looks up)]
// (the Vestibule's origin is engine x 0; layout (x, y) is engine (-x, y))
const VIEWS = [
  ['windows', -0.3, 1.5, 180, -20],          // the south wall's two lancets and the great door between them
  ['windows_wide', -0.3, 4.0, 180, -16],
  ['gallery', -2.0, -3.0, 45, -22],          // the west stair and mezzanine, the north-west corner, the galleries
  ['gallery_b', -1.0, -4.5, 35, -20],
  ['door', 0.0, 1.0, 180, -8],               // the great door, the 3 m course running on over it
  ['corner_sw', -1.0, -1.0, 142, -20],       // the south-east and south-west corners: the bands turn them
  ['corner_se', 1.0, -1.0, -142, -20],
  ['east', -2.0, 0.0, -90, -18],             // the east wall: the clerestory, the gallery's end at y -4
  ['north', 0.0, -5.0, 0, -18],              // the north wall: the two portals, the galleries' ends
  // Reaction Mass (engine x 8000): its walls lose the baked bands with every tall wall; it gets no trim piece (a look of its own)
  ['rm_hub', 8000.0, -6.0, 0, -12],          // in from the Vestibule's door, the hub and Loki's wing ahead
  ['rm_wing', 8000.0 + 9.5, -5.85, 90, -8],  // down Baldr's wing to its portrait (layout x -9.5 is engine +9.5; 90 looks +X)
];

(async () => {
  const t0 = Date.now();
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  fs.mkdirSync(SHOTS, { recursive: true });
  const browser = await L.launch(EDGE);
  try {
    const page = await L.watchedPage(browser, srv.base, '', '', r);
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    const pl = (await game.ids(page, ['Librarian'])).Librarian;
    await game.cmd(page, OP.PLACE, pl, -1);                    // nothing held in the shots
    await game.frames(page, 20);
    const list = L.arg('views', '');
    const views = list ? JSON.parse(fs.readFileSync(list, 'utf8')) : VIEWS.map(([n, x, z, a, p]) => [n, x, 0, z, a, p]);
    for (const [name, x, y, z, yaw, pitch] of views) {
      await game.cmd(page, OP.GOTO, pl, Math.round(x * 1000), Math.round(y * 1000), Math.round(z * 1000));
      await game.frames(page, 40);
      if (list) await page.waitForTimeout(5000);               // a far room wakes and its maps load
      await page.evaluate(([y, q]) => Module._mm_debug_look(y, q), [Math.round(yaw * Math.PI / 180 * 1000), Math.round(pitch * Math.PI / 180 * 1000)]);
      await game.frames(page, 20);
      await page.waitForTimeout(1500);
      await page.screenshot({ path: path.join(SHOTS, name + '.png') });
      r.ok('shot ' + name);
    }
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(`e2e_trim_shots (${LABEL}): ${r.failures.length ? r.failures.length + ' failure(s)' : 'clean'} in ${((Date.now() - t0) / 1000).toFixed(0)} s, shots in ${SHOTS}`);
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error(e); process.exit(1); });
