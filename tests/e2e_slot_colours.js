// THE AIMED SLOT'S COLOURS, READ OFF THE SCREEN: green its own place, yellow its shelf, red another shelf.
//
// The pale marker in the gap is filled with the colour, not only lined with it (its own cream glow once washed all three out on
// WebGPU, while every setting said green, yellow and red). So this reads the PIXELS of the fill, from a screenshot, by day and by
// night: each is clearly its colour, and red is the darkest of the three and yellow the brightest.
// Headless MICROSOFT EDGE with ?nolock=1; screenshots to --shots (default build/review-shots/slot_colours).
//
//   node tests/e2e_slot_colours.js [--web build/web/bliss] [--no-publish] [--query <extra, e.g. gpu=webgl2>] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'slot_colours')));
const r = L.reporter();
const NAMES = ['red', 'yellow', 'green'];
const IS = [([R, G, B]) => R > 1.6 * G && R > 1.6 * B, ([R, G, B]) => R > 1.5 * B && G > 1.5 * B && Math.abs(R - G) < 0.35 * R, ([R, G, B]) => G > 1.3 * R && G > 1.3 * B];
const luma = ([R, G, B]) => 0.2126 * R + 0.7152 * G + 0.0722 * B;

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(L.edge());
  try {
    const H = await L.watchedPage(browser, srv.base, L.arg('query', ''), '', r);
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    await game.waitHud(H, /teja/, 60);
    const ids = await game.ids(H, ['Librarian', 'Room: Vestibule']);
    const pl = ids.Librarian, centre = await game.where(H, ids['Room: Vestibule']);
    const held = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(UTF8ToString(Module._mm_debug_hands_text())); return m ? +m[1] : -9; });
    const size = await H.evaluate(() => [innerWidth, innerHeight]);
    const aim = async slot => {
      await game.standBy(H, pl, slot, centre);
      const e = await game.where(H, pl), q = await game.where(H, slot);
      const dx = q[0] - e[0], dy = q[1] - (e[1] + 1.6), dz = q[2] - e[2];
      await H.evaluate(([y, p]) => Module._mm_debug_look(y, p), [Math.round(Math.atan2(dx, dz) * 1000), Math.round(Math.atan2(-dy, Math.hypot(dx, dz)) * 1000)]);
      await game.frames(H, 12);
      return H.evaluate(() => [Module._mm_debug_aim_slot(), Module._mm_debug_slot_colour()]);
    };
    // the middle value of each channel in a small patch beside the crosshair, where the marker aimed at stands
    const fill = async name => {
      const png = await H.screenshot({ path: path.join(SHOTS, name + '.png') });
      return H.evaluate(async ([b64, w, h]) => {
        const img = await createImageBitmap(new Blob([Uint8Array.from(atob(b64), c => c.charCodeAt(0))], { type: 'image/png' }));
        const g = new OffscreenCanvas(img.width, img.height).getContext('2d');
        g.drawImage(img, 0, 0);
        const k = img.width / w, d = g.getImageData(Math.round((w / 2 - 4) * k), Math.round((h / 2 - 34) * k), Math.round(8 * k), Math.round(22 * k)).data;
        return [0, 1, 2].map(c => { const v = []; for (let i = c; i < d.length; i += 4) v.push(d[i]); v.sort((a, b) => a - b); return v[v.length >> 1]; });
      }, [png.toString('base64'), ...size]);
    };

    // a book whose place is at a height to look at
    let home = -1;
    for (let k = 0; k < 30 && home < 0; k++) {
      if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 20); }
      const b = await H.evaluate(k => Module._mm_debug_plain_book_near(k), k);
      if (b < 0) break;
      await game.standBy(H, pl, b, centre);
      await game.cmd(H, OP.GRAB, pl, b); await game.frames(H, 30);
      const h = await H.evaluate(() => Module._mm_debug_home_slot());
      if (h < 0) continue;
      const y = (await game.where(H, h))[1];
      if (y > 0.6 && y < 2.2) home = h;
    }
    if (home < 0) throw new Error('no book in hand with a place at a height to look at');
    const spot = [-1, -1, -1];
    for (let k = 0; k < 400 && spot.some(s => s < 0); k++) {
      const slot = home + (k & 1 ? -1 : 1) * ((k + 1) >> 1), [at, c] = await aim(slot);
      if (at === slot && c >= 0 && c < 3 && spot[c] < 0) spot[c] = slot;
    }
    console.log(`  (red at slot ${spot[0]}, yellow ${spot[1]}, green ${spot[2]}; home ${home})`);
    for (const when of ['day', 'night']) {
      if (when === 'night') { await H.evaluate(() => Module._mm_debug_hours(16)); await game.frames(H, 120); }
      const seen = [];
      for (let c = 0; c < 3; c++) {
        if (spot[c] < 0) { r.fail(`no slot aimed at came to ${NAMES[c]}`); continue; }
        const [at, now] = await aim(spot[c]); await game.frames(H, 40);
        const rgb = seen[c] = await fill(`${when}_${NAMES[c]}`);
        if (at === spot[c] && now === c && IS[c](rgb)) r.ok(`${when}: the ${NAMES[c]} marker's fill is ${NAMES[c]} on the screen (${rgb.join(' ')})`);
        else r.fail(`${when}: the ${NAMES[c]} marker's fill is ${rgb.join(' ')} (aimed at ${at}, colour ${now})`);
      }
      if (seen[0] && seen[1] && seen[2]) {
        const l = seen.map(luma);
        if (l[0] < l[2] && l[2] < l[1]) r.ok(`${when}: red is the darkest and yellow the brightest (${l.map(Math.round).join(' / ')})`);
        else r.fail(`${when}: brightness red ${l[0] | 0}, yellow ${l[1] | 0}, green ${l[2] | 0}: want red < green < yellow`);
      }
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
