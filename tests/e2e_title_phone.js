// THE TITLE ON A PHONE (src/mm_hud.cpp, "the title on a short screen"), in a browser: at a landscape phone's sizes and a
// player's UI scale of 1, 1.6 and 2, every row of the title and every option of the New Game card is on the screen, so a new
// game can be begun by touch. A picture of each, with the card open; and one held upright.
//
// Headless MICROSOFT EDGE (tests/lib).
//
//   node tests/e2e_title_phone.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'title_phone')));
const r = L.reporter();
const SIZES = [[844, 390], [740, 360], [932, 430], [1280, 720]];
const SCALES = [1, 1.6, 2];

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB), browser = await L.launch(L.edge());
  try {
    const H = await L.watchedPage(browser, srv.base, '', '', r, { title: true });
    await H.setViewportSize({ width: 1280, height: 720 });
    const until = async (f, frames) => { for (let k = 0; k < frames; k += 2) { if (await f()) return true; await game.frames(H, 2); } return false; };
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 240000 });
    const names = ['Title', 'Title Row 0', 'Title Row 1', 'Title Row 2', 'Title Row 3', 'Title Row 4', 'Title Row 5',
                   'Title Card', 'Title Card Option 0', 'Title Card Option 1', 'Title Card Option 2'];
    const ids = await game.ids(H, names);
    const shown = n => game.shown(H, ids[n]);
    if (!(await until(() => shown('Title'), 3600))) throw new Error('the title never showed');
    await game.frames(H, 20);
    const rect = n => H.evaluate(e => [0, 1, 2, 3].map(k => Module._bliss_ui_rect(e, k)), ids[n]);
    const clickOn = async n => {
      const [x, y, w, h] = await rect(n);
      await H.mouse.move(x + w / 2, y + h / 2); await game.frames(H, 4);
      await H.mouse.down(); await game.frames(H, 2); await H.mouse.up(); await game.frames(H, 8);
    };
    // the shown ones of `list` that are not wholly on a w x h screen
    const off = async (list, w, h) => {
      const out = [];
      for (const n of list) {
        if (!(await shown(n))) continue;
        const [x, y, bw, bh] = await rect(n);
        if (x < 0 || y < 0 || x + bw > w + 0.5 || y + bh > h + 0.5) out.push(`${n} at [${[x, y, bw, bh].map(v => Math.round(v)).join(',')}]`);
      }
      return out;
    };
    const ROWS = names.filter(n => /^Title Row/.test(n)), OPTS = names.filter(n => /Option/.test(n));
    for (const s of SCALES) {
      await H.evaluate(v => Module._bliss_ui_set_player_scale(v), s);
      for (const [w, h] of SIZES) {
        const tag = `${w}x${h} at UI scale ${s}`;
        await H.setViewportSize({ width: w, height: h }); await game.frames(H, 20); await H.waitForTimeout(300); await game.frames(H, 6);
        const rows = await off(ROWS, w, h);
        if (!rows.length) r.ok(`${tag}: every row of the title is on the screen`); else r.fail(`${tag}: off the screen: ${rows.join('; ')}`);
        await clickOn('Title Row 1');
        if (!(await until(() => shown('Title Card'), 60))) { r.fail(`${tag}: New Game did not open the card`); continue; }
        await game.frames(H, 6);
        const opts = await off(['Title Card', ...OPTS], w, h);
        if (!opts.length) r.ok(`${tag}: the card and its three options are on the screen`); else r.fail(`${tag}: off the screen: ${opts.join('; ')}`);
        await H.screenshot({ path: path.join(SHOTS, `${w}x${h}_scale${String(s).replace('.', '')}.png`) });
        await H.keyboard.press('Escape');
        if (!(await until(async () => !(await shown('Title Card')), 60))) r.fail(`${tag}: Escape did not close the card`);
      }
    }
    // held upright: what it shows (a phone's own page puts the turn notice over it)
    await H.evaluate(() => Module._bliss_ui_set_player_scale(1));
    await H.setViewportSize({ width: 390, height: 844 }); await game.frames(H, 20); await H.waitForTimeout(300);
    await H.screenshot({ path: path.join(SHOTS, '390x844_upright.png') });
    {
      const nids = await game.ids(H, [0, 1, 2, 3, 4, 5].map(k => `Title Row ${k} Note`));
      const cut = await off(ROWS, 390, 844);
      for (const [n, e] of Object.entries(nids)) {
        if (e == null || !(await game.shown(H, e))) continue;
        const [x, y, bw, bh] = await H.evaluate(e => [0, 1, 2, 3].map(k => Module._bliss_ui_rect(e, k)), e);
        if (x < 0 || x + bw > 390.5) cut.push(`${n} at [${[x, y, bw, bh].map(v => Math.round(v)).join(',')}]`);
      }
      if (!cut.length) r.ok('390x844 upright: the rows and their notes are on the screen'); else r.fail(`390x844 upright: off the screen: ${cut.join('; ')}`);
    }
    // IN PLAY, THE TOP BAND: a new game begun, and at each size and scale the run line's difficulty chip clear of the counters'
    // row (the task line under the room's chips is drawn, not a node: the pictures show it)
    await H.setViewportSize({ width: 1280, height: 720 }); await game.frames(H, 10);
    await clickOn('Title Row 1');
    if (!(await until(() => shown('Title Card'), 60))) throw new Error('New Game did not open the card');
    await H.keyboard.press('Enter');
    if (!(await until(async () => !(await shown('Title')), 900))) throw new Error('the game did not start');
    await H.waitForTimeout(3000); await game.frames(H, 30);
    const band = await game.ids(H, ['HUD Difficulty Chip', 'HUD Run Line', 'HUD Resource 0', 'HUD Resource 1', 'HUD Resource 2', 'HUD Resource 3', 'HUD Resource 4',
                                    'HUD Room Chip 0', 'HUD Room Chip 1', 'HUD Room Chip 2', 'HUD Room Chip 3']);
    const wids = await game.ids(H, [0, 1, 2, 3, 4].flatMap(k => [`HUD Resource ${k}`, `HUD Resource ${k} Label`]));
    const words = [0, 1, 2, 3, 4].flatMap(k => [wids[`HUD Resource ${k}`], wids[`HUD Resource ${k} Label`]]);
    const box = e => H.evaluate(e => [0, 1, 2, 3].map(k => Module._bliss_ui_rect(e, k)), e);
    const meet = (a, b) => a[0] < b[0] + b[2] && b[0] < a[0] + a[2] && a[1] < b[1] + b[3] && b[1] < a[1] + a[3];
    for (const s of [1, 1.6, 2]) {
      await H.evaluate(v => Module._bliss_ui_set_player_scale(v), s);
      for (const [w, h] of SIZES) {
        const tag = `in play, ${w}x${h} at UI scale ${s}`;
        await H.setViewportSize({ width: w, height: h }); await game.frames(H, 20); await H.waitForTimeout(300); await game.frames(H, 6);
        const hit = [];
        const above = ['HUD Difficulty Chip', 'HUD Run Line'];
        for (let c = 0; c < 4; c++) if (await game.shown(H, band[`HUD Room Chip ${c}`])) above.push(`HUD Room Chip ${c}`);
        for (const a of above)
          for (let k = 0; k < 5; k++) if (meet(await box(band[a]), await box(band[`HUD Resource ${k}`]))) hit.push(`${a} over HUD Resource ${k}`);
        if (!hit.length) r.ok(`${tag}: the run line, its difficulty chip and the room's chips are clear of the counters`); else r.fail(`${tag}: ${hit.join('; ')}`);
        // each counter's count and word inside its own box (the boxes are 116 reference px wide; a word that would not fit is not shown)
        const spill = await H.evaluate(rs => { const M = Module, o = [];
          for (let k = 0; k < 5; k++) {
            const b = rs[2 * k], l = rs[2 * k + 1];
            if (b == null || l == null || M._bliss_ui_get(l, 0) < 0.5) continue;
            // (drawn at the authored 14.2 reference px, or the floor where that is larger; Cinzel draws its lower case as small
            //  capitals, so measured in capitals, which is no narrower)
            const bx = [0, 1, 2, 3].map(j => M._bliss_ui_rect(b, j)), lx = M._bliss_ui_rect(l, 0), per = bx[2] / 116;
            const floor = M._bliss_ui_text_floor ? M._bliss_ui_text_floor() : 0, size = Math.max(900 / 1080 * 17 * per, floor);
            if (floor > 900 / 1080 * 17 * per * 1.02) { o.push(`HUD Resource ${k}'s word is shown though the floor (${floor} px) draws it larger than authored (${(900 / 1080 * 17 * per).toFixed(1)} px)`); continue; }
            const ctx = document.createElement('canvas').getContext('2d');
            ctx.font = `600 ${size}px "${UTF8ToString(M._bliss_ui_font(l))}"`;
            const end = lx + 8 + ctx.measureText(UTF8ToString(M._bliss_ui_text(l)).toUpperCase()).width;
            if (end > bx[0] + bx[2] + 1) o.push(`HUD Resource ${k}'s word ends at ${Math.round(end)}, its box at ${Math.round(bx[0] + bx[2])}`);
          } return o; }, words);
        if (!spill.length) r.ok(`${tag}: every counter's words inside its box`); else r.fail(`${tag}: ${spill.join('; ')}`);
        if (s !== 1 || w === 844) await H.screenshot({ path: path.join(SHOTS, `play_${w}x${h}_scale${String(s).replace('.', '')}.png`) });
      }
    }
    await H.evaluate(() => Module._bliss_ui_set_player_scale(1));
  } catch (e) {
    r.fail('the run stopped: ' + (e && e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
