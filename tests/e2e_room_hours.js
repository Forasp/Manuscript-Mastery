// ROOMS BY THE HOUR (design ruling, 2026-12-02: the Dream Gallery and the Cellar Archive darker, mood exposure 0.8; lighting checks
// they stay readable, the puzzle faces above all): each room shot from its middle, looking four ways, at noon and at night.
// Headless Edge only, no pointer lock (stub, ?nolock=1).
//   node tests/e2e_room_hours.js [--base http://127.0.0.1:8315 --no-publish] [--shots <dir>] [--rooms id,id]
// The shots default to build/review-shots/room-hours/.
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const EDGE = L.edge();
const r = L.reporter();
const SHOTS = L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'room-hours'));
const ROOMS = L.arg('rooms', 'Dream Gallery,Cellar Archive').split(',');

(async () => {
  const t0 = Date.now();
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  fs.mkdirSync(SHOTS, { recursive: true });
  const browser = await L.launch(EDGE);
  try {
    const page = await L.watchedPage(browser, srv.base, '', '', r);
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    await game.waitHud(page, /teja/, 60);
    const pl = (await game.ids(page, ['Librarian'])).Librarian;
    await game.cmd(page, OP.PLACE, pl, -1);                    // (the letter set down: nothing in the hands)
    await game.frames(page, 10);
    const look = (yaw, pitch) => page.evaluate(([y, q]) => Module._mm_debug_look(y, q), [Math.round(yaw * 1000), Math.round(pitch * 1000)]);
    const clock = async () => (await game.hud(page)).find(s => /^\d\d:\d\d$/.test(s.trim())) || '?';
    // the clock starts at dawn (06:00): noon is 6 hours on, night 16 (22:00)
    for (const [label, hours] of [['noon', 6], ['night', 10]]) {
      await page.evaluate(h => Module._mm_debug_hours(h), hours);
      await game.frames(page, 20);
      for (const name of ROOMS) {
        const id = (await game.ids(page, [`Room: ${name}`]))[`Room: ${name}`];
        if (id === undefined || id < 0) { r.fail(`no room "${name}"`); continue; }
        const c = await game.where(page, id);
        await game.cmd(page, OP.GOTO, pl, Math.round(c[0] * 1000), 0, Math.round(c[2] * 1000));
        await game.frames(page, 40);
        await game.frames(page, 40);                         // (its covers streaming in)
        for (let k = 0; k < 4; k++) {
          await look(k * Math.PI / 2, 0.15);
          await game.frames(page, 25);
          const f = `${name.toLowerCase().replace(/[^a-z]+/g, '_')}_${label}_${k}.png`;
          await page.screenshot({ path: path.join(SHOTS, f) });
          const s = await game.frameStats(page);
          r.ok(`${f}: ${await clock()}, mean luminance ${s.mean}`);
        }
      }
    }
  } catch (err) {
    r.fail('error: ' + (err && err.stack || err));
  } finally {
    await browser.close().catch(() => {});
    srv.stop();
  }
  console.log(`e2e_room_hours: ${r.failures.length ? r.failures.length + ' failure(s)' : 'clean'} in ${((Date.now() - t0) / 1000).toFixed(0)} s, shots in ${SHOTS}`);
  process.exit(r.failures.length ? 1 : 0);
})();
