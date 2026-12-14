// THE ROOM RE-LAYOUT'S SHOTS (tools/relayout_recipe.json): every re-laid room from the same two places, before and
// after, for the lead's sheet; plus game core's asks, the Chapel's shrine altar and the Great Hearth lit (its MMLamp set
// lit, as laying the fire would), and the Little Theatre's portrait corridor. Headless Edge only, no pointer lock (stub,
// ?nolock=1).
//
// THE SAME CAMERA BEFORE AND AFTER: a room's doors do not move with its cases, so each room is shot from 1.5 m inside
// its two ground-floor doors farthest apart, looking at the room's middle (its MMRoom box's), 8 degrees down.
//
//   node tests/e2e_relayout_shots.js --label before|after [--web build/web/bliss] [--base URL --no-publish]
//        [--shots <dir>] [--only room,room]
// Shots: build/review-shots/relayout/<label>/<room>_<k>.png. tools/relayout_sheet.py pairs them.
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const EDGE = L.edge();
const r = L.reporter();
const LABEL = L.arg('label', 'after');
const SHOTS = L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'relayout', LABEL));
const ONLY = (L.arg('only', '') || '').split(',').filter(Boolean);
const RECIPE = JSON.parse(fs.readFileSync(path.join(L.ROOT, 'tools', 'relayout_recipe.json'), 'utf8'));
// room id -> [title, engine x of its origin] (tools/author_slice.py TITLES, ROOM_X)
const ROOMS = {
  'vestibule': ['Vestibule', 0], 'bindery': ['Bindery', 500], 'map-gallery': ['Map Gallery', 1000], 'chandlery': ['Chandlery', 1250],
  'scriptorium': ['Scriptorium', 1500], 'chronicle-stacks': ['Chronicle Stacks', 1750], 'orrery': ['Orrery', 2000],
  'still-room': ['Still Room', 2250], 'cipher-cabinet': ['Cipher Cabinet', 2500], 'dream-gallery': ['Dream Gallery', 2750],
  'hearth-hall': ['Hearth Hall', 3500], 'lens-room': ['Lens Room', 3750], 'automaton-workshop': ['Automaton Workshop', 4000],
  'chapel-of-rites': ['Chapel of Rites', 4250], 'music-room': ['Music Room', 4500], 'little-theatre': ['Little Theatre', 4750],
  'keepers-quarters': ["Keepers' Study", 5250], 'cellar-archive': ['Cellar Archive', 5500], 'tablet-vault': ['Tablet Vault', 5750],
  'ash-stack': ['Ash Stack', 6000], 'lead-stack': ['Lead Stack', 6250], 'loop-stack': ['Loop Stack', 6500],
  'lodestone-stack': ['Lodestone Stack', 7000],
  'reading-room': ['Reading Room', 250], 'long-stair': ['Long Stair', 750], 'memory-theatre': ['Memory Theatre', 3000],
  'counting-house': ['Counting House', 3250], 'catalogue-hall': ['Catalogue Hall', 5000],
  'flett-shelves': ["Flett's Shelves", 7250], 'own-timeline-wing': ["Your Timeline's Wing", 7500],
};
// [name, engine x, z, yaw (deg; 0 looks +Z), pitch (deg; mm_debug_look: POSITIVE looks down), lamp to light]
// (the room views' -8 and the first specials' negative pitches look UP: kept so before and after stay the same camera)
const SPECIAL = [
  ['chapel_shrine', 4250 + 13.0, -8.6, 180, -12, null],        // the altar at block-out (-13, -11.15), its front to -Y
  ['hearth_lit', 3500 + 0.0, 6.0, 0, -6, 'Hearth'],            // the great hearth at block-out (0, 9.85), front to -Y
  ['little_theatre_corridor', 4750 + 16.0, -2.0, 90, 0, null], // its west wall (block-out x -20) is engine +X
  // round 43's close views for the director to judge (tools/relayout_recipe.json; block-out (x, y) is engine (ox - x, y)):
  ['counting_house_coin_cabinet', 3250 + 9.625, -9.85 + 2.6, 180, -6, null],  // the coin cabinet, its back to a window
  // the niche (engine 5759.62, -7.85) past the corner of its wall (z -8) and the east wall (x 5760): from the room's side, 2.8 m off
  ['tablet_vault_lamp_niche', 5758.6, -5.9, 152, 21, null],   // clear of the table's chairs
  // the Keeper's Bed (engine 7750, 4.75; its canopy hides the mattress from above): from each long side, 2 m off, looking down under the canopy's rail
  ['keepers_bed_east', 7752.0, 4.75, -90, 27, null],
  ['keepers_bed_west', 7748.0, 4.75, 90, 27, null],
];
// a room view re-aimed by hand: [engine x, z, yaw, pitch] in place of the door view
let ASH = [6000, 0, 0];
const AIM = {
  'cellar-archive_2': [5500 + 10.0, -8.0, 180, -6],  // the south wall's run (block-out y -14.79, x -5.9 .. -14.2); its far door faced a wall
};
// the Ash Stack's first view again at noon and at night, to tell the rig's white case tops from the game's lighting

(async () => {
  const t0 = Date.now();
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  fs.mkdirSync(SHOTS, { recursive: true });
  const browser = await L.launch(EDGE);
  const shoot = async (page, file) => {
    await game.frames(page, 20);
    await page.waitForTimeout(1500);
    await page.screenshot({ path: path.join(SHOTS, file) });
    r.ok('shot ' + file);
  };
  try {
    const page = await L.watchedPage(browser, srv.base, '', '', r);
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    const pl = (await game.ids(page, ['Librarian'])).Librarian;
    await game.cmd(page, OP.PLACE, pl, -1);                    // the letter of appointment set down: nothing held in the shots
    await game.frames(page, 20);
    const look = (yaw, pitch) => page.evaluate(([y, q]) => Module._mm_debug_look(y, q), [Math.round(yaw * 1000), Math.round(pitch * 1000)]);
    const goto = async (x, z) => { await game.cmd(page, OP.GOTO, pl, Math.round(x * 1000), 0, Math.round(z * 1000)); await game.frames(page, 40); };
    const doors = await page.evaluate(() => {
      const T = COMPID.MMDoor[0], H = typeof HEAPF32 !== 'undefined' ? HEAPF32 : Module.HEAPF32, out = [];
      for (let i = 0, m = Module._bliss_comp_count(T); i < m; i++) {
        const e = Module._bliss_comp_instance_entity(T, i), v = H.subarray(Module._bliss_entity_view() / 4 + e * 10);
        out.push([v[0], v[1], v[2]]);
      }
      return out;
    });
    for (const rid of RECIPE.enabled.filter(k => !ONLY.length || ONLY.includes(k))) {
      const [title, ox] = ROOMS[rid] || [];
      if (title === undefined) { r.fail(`${rid}: not in the shot table`); continue; }
      const c = await game.where(page, (await game.ids(page, ['Room: ' + title]))['Room: ' + title]);
      const mine = doors.filter(d => Math.abs(d[0] - ox) < 45 && Math.abs(d[2]) < 45 && d[1] < 1.5);
      let pair = mine.slice(0, 1);
      for (let a = 0; a < mine.length; a++) for (let b = a + 1; b < mine.length; b++) {
        const dd = (p, q) => Math.hypot(p[0] - q[0], p[2] - q[2]);
        if (pair.length < 2 || dd(mine[a], mine[b]) > dd(pair[0], pair[1])) pair = [mine[a], mine[b]];
      }
      if (!pair.length) { r.fail(`${rid}: no ground-floor door`); continue; }
      for (let k = 0; k < pair.length; k++) {
        const d = pair[k], dx = c[0] - d[0], dz = c[2] - d[2], n = Math.hypot(dx, dz) || 1, aim = AIM[`${rid}_${k + 1}`];
        if (aim) {
          await goto(aim[0], aim[1]);
          await look(aim[2] * Math.PI / 180, aim[3] * Math.PI / 180);
        } else {
          await goto(d[0] + dx / n * 1.5, d[2] + dz / n * 1.5);
          await look(Math.atan2(dx, dz), -8 * Math.PI / 180);
        }
        if (rid === 'ash-stack' && k === 0) ASH = aim ? [aim[0], aim[1], aim[2] * Math.PI / 180] : [d[0] + dx / n * 1.5, d[2] + dz / n * 1.5, Math.atan2(dx, dz)];
        await shoot(page, `${rid}_${k + 1}.png`);
      }
    }
    for (const [name, x, z, yaw, pitch, lamp] of SPECIAL.filter(v => !ONLY.length || ONLY.includes(v[0]))) {
      await goto(x, z);
      if (lamp) {
        const lit = await page.evaluate(n => {
          const T = COMPID.MMLamp[0];
          for (let i = 0, m = Module._bliss_comp_count(T); i < m; i++) {
            const e = Module._bliss_comp_instance_entity(T, i);
            if (UTF8ToString(Module._bliss_object_name(e)) === n) { Module._bliss_comp_set(T, e, 7, 1); return e; }
          }
          return -1;
        }, lamp);
        if (lit < 0) r.fail(`${name}: no lamp named ${lamp}`); else r.ok(`${name}: ${lamp} set lit`);
        await game.frames(page, 40);
      }
      await look(yaw * Math.PI / 180, pitch * Math.PI / 180);
      await shoot(page, `${name}.png`);
    }
    // the hour checks last (the clock only runs on): from dawn (06:00) to noon, then to night (22:00)
    if (!ONLY.length || ONLY.includes('ash-stack')) {
      for (const [label, hours] of [['noon', 6], ['night', 10]]) {
        await page.evaluate(h => Module._mm_debug_hours(h), hours);
        await game.frames(page, 40);
        await goto(...ASH.slice(0, 2));
        await look(ASH[2], -8 * Math.PI / 180);
        await shoot(page, `ash-stack_1_${label}.png`);
      }
    }
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(`e2e_relayout_shots (${LABEL}): ${r.failures.length ? r.failures.length + ' failure(s)' : 'clean'} in ${((Date.now() - t0) / 1000).toFixed(0)} s, shots in ${SHOTS}`);
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error(e); process.exit(1); });
