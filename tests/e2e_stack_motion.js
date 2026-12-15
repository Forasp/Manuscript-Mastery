// A TALL STACK IN MOTION (filmed on the v0.1.5 build: the reach of a pickup or a shelving swung three case boxes up over the
// crosshair). In headless MICROSOFT EDGE with ?nolock=1, with one case box in hand and then with three, another is taken from
// the floor, shelved, and taken back off the shelf. No reach is played, and the hands ease to the new height; one thin book in
// empty hands is still reached for. A picture every few frames goes to --shots (default build/review-shots/stack_motion), for the eye.
//
//   node tests/e2e_stack_motion.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'stack_motion')));
const EDGE = L.edge();
const r = L.reporter();
const BOX = 0, OCTAVO = 1, THIN = 2, QUARTO = 3, FOLIO = 4;   // (mm_debug_loose_of_mesh's kinds)

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const H = await L.watchedPage(browser, srv.base, '', '', r);
    const shot = async name => H.screenshot({ path: path.join(SHOTS, name + '.png') });
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    await game.waitHud(H, /teja/, 60);
    const ids = await game.ids(H, ['Librarian', 'Room: Vestibule']);
    const pl = ids.Librarian, centre = await game.where(H, ids['Room: Vestibule']);
    const held = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(UTF8ToString(Module._mm_debug_hands_text())); return m ? +m[1] : -9; });
    const target = () => H.evaluate(() => Module._mm_debug_target());
    const loose = (kind, k) => H.evaluate(([kind, k]) => Module._mm_debug_loose_of_mesh(kind, k), [kind, k]);
    const name = e => e < 0 ? 'nothing' : H.evaluate(e => UTF8ToString(Module._bliss_object_name(e)) + ' #' + e, e);
    const lay = (e, x, y, z) => H.evaluate(a => Module._mm_debug_lay(...a), [e, x, y, z].map((v, i) => (i ? Math.round(v * 1000) : v)));
    const look = (yaw, pitch) => H.evaluate(([y, p]) => Module._mm_debug_look(y, p), [Math.round(yaw * 1000), Math.round(pitch * 1000)]);
    const lookAt = async q => {
      const e = await game.where(H, pl);
      const dx = q[0] - e[0], dy = q[1] - (e[1] + 1.6), dz = q[2] - e[2];
      await look(Math.atan2(dx, dz), Math.atan2(-dy, Math.hypot(dx, dz)));
      await game.frames(H, 6);
    };
    const empty = async () => { for (let k = 0; k < 10 && await held() >= 0; k++) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 20); } };
    const stand = async () => { await game.cmd(H, OP.GOTO, pl, Math.round(centre[0] * 1000), 0, Math.round(centre[2] * 1000)); await game.frames(H, 10); };
    await empty();
    await stand();

    // ---- one case box in hand, then a second, filmed; three, then a fourth ----
    const take = async e => { await game.standBy(H, pl, e, centre); await game.cmd(H, OP.GRAB, pl, e); await game.frames(H, 70); return (await held()) === e; };
    const drop = () => H.evaluate(() => Module._mm_debug_hands_drop());
    const hands = () => H.evaluate(() => UTF8ToString(Module._mm_debug_hands_text()));
    // what the hands play and how low they are, frame by frame; a picture every sixth
    const film = async (name, act, end) => {
      const from = await drop();
      await shot(`${name}_0`);
      await act();
      const clips = new Set(), lows = [];
      for (let k = 1; k <= 60; k++) {
        await game.frames(H, 2);
        const m = /one-shot ([a-z_]+)/.exec(await hands());
        if (m) clips.add(m[1]);
        lows.push(await drop());
        if (k % 6 === 0) await shot(`${name}_${k / 6}`);
      }
      const jump = Math.max(...lows.map((v, k) => Math.abs(v - (k ? lows[k - 1] : from))));
      if (!clips.size) r.ok(`${name}: the stack keeps its hold, no reach is played`); else r.fail(`${name}: the hands play ${[...clips].join(', ')}`);
      if (Math.abs(lows[59] - end) <= 8) r.ok(`${name}: the hands end ${lows[59]} mm down (from ${from}), at most ${jump} mm a step`);
      else r.fail(`${name}: the hands end ${lows[59]} mm down, not ${end}: ${lows.join(' ')}`);
    };
    let n = 0;
    for (const want of [1, 3]) {
      for (let k = 0; k < 12 && n < want; k++) {
        const e = await loose(BOX, 0);
        if (e < 0) break;
        if (await take(e)) n++; else await lay(e, centre[0] + 6, 0.06, centre[2]);
      }
      if (n !== want) throw new Error(`only ${n} case boxes could be carried`);
      const tag = `boxes_${want + 1}`, low = 100 * want, next = await loose(BOX, 0);
      if (next < 0) throw new Error('no case box left to take');
      await game.standBy(H, pl, next, centre);
      await lookAt(await game.where(H, next)); await game.frames(H, 30);
      await film(`${tag}_1_floor_pickup`, () => game.cmd(H, OP.GRAB, pl, next), low);
      const home = await H.evaluate(() => Module._mm_debug_home_slot());
      if (home < 0) { r.fail(`${tag}: the box in hand has no slot of its own`); n++; continue; }
      await game.standBy(H, pl, home, centre);
      await lookAt(await game.where(H, home)); await game.frames(H, 30);
      await film(`${tag}_2_shelving`, () => game.cmd(H, OP.PLACE, pl, home), low - 100);
      await film(`${tag}_3_shelf_pickup`, () => game.cmd(H, OP.GRAB, pl, next), low);
      n++;
    }
    // ---- and one book in empty hands is still reached for ----
    await empty(); await stand();
    const thin = await loose(THIN, 0);
    if (thin >= 0) {
      await game.standBy(H, pl, thin, centre);
      await game.cmd(H, OP.GRAB, pl, thin); await game.frames(H, 6);
      const m = /one-shot (pickup_[a-z]+)/.exec(await hands());
      if (m) r.ok(`one thin book in empty hands: ${m[1]}, as before`); else r.fail(`one thin book in empty hands plays no pickup: ${await hands()}`);
    }
  } catch (e) {
    r.fail('the run stopped: ' + (e && e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
