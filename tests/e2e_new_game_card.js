// THE NEW GAME CARD (src/mm_hud.cpp, the title), in a browser: every line inside its box, and with a save kept, the warning
// that the new game's first save replaces it.
//
// Headless MICROSOFT EDGE (tests/lib): New Game with no save, at 1920x1080 and 1280x720; a game begun, saved and quit by the
// player; New Game again. The words are measured in the face and size the page draws them in.
//
//   node tests/e2e_new_game_card.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'new_game_card')));
const r = L.reporter();

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB), browser = await L.launch(L.edge());
  try {
    const H = await L.watchedPage(browser, srv.base, '', '', r, { title: true });
    await H.setViewportSize({ width: 1920, height: 1080 });
    const until = async (f, frames) => { for (let k = 0; k < frames; k += 2) { if (await f()) return true; await game.frames(H, 2); } return false; };
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 240000 });
    const ids = await game.ids(H, ['Title', 'Title Row 1', 'Title Card', 'HUD Pause Card', 'HUD Pause Button 3']);
    const shown = n => game.shown(H, ids[n]);
    if (!(await until(() => shown('Title'), 3600))) throw new Error('the title never showed');
    await game.frames(H, 20);
    const clickOn = async n => {
      const [x, y, w, h] = await H.evaluate(e => [0, 1, 2, 3].map(k => Module._bliss_ui_rect(e, k)), ids[n]);
      await H.mouse.move(x + w / 2, y + h / 2); await game.frames(H, 4);
      await H.mouse.down(); await game.frames(H, 2); await H.mouse.up(); await game.frames(H, 8);
    };
    // the card's labels that are shown: their words, their place, and how wide the page draws them
    const labels = () => H.evaluate(card => { const M = Module, ctx = document.createElement('canvas').getContext('2d'), o = [];
      const box = [0, 1, 2, 3].map(k => M._bliss_ui_rect(card, k));
      for (let i = 0, e; (e = M._bliss_ui_at(i)) >= 0 && i < 100000; i++) {
        let v = true, mine = false; for (let k = e; k > 0 && k !== 0xFFFFFFFF; k = M._bliss_ui_parent(k)) { if (M._bliss_ui_get(k, 0) < 0.5) v = false; if (k === card) mine = true; }
        const p = M._bliss_ui_text(e), s = p ? UTF8ToString(p) : '';
        if (!v || !mine || !s) continue;
        const rect = [0, 1, 2, 3].map(k => M._bliss_ui_rect(e, k)), unit = box[2] / 700;             // (the card is 700 of the design's units wide)
        const size = (/^(Easy|Normal|Hard)$/.test(s) ? 24 : /^Your Commonplace|^No hints/.test(s) ? 20 : /^DIFF/.test(s) ? 20 : 18) * unit;
        ctx.font = `600 ${size}px "${UTF8ToString(M._bliss_ui_font(e))}"`;
        o.push({ s, r: rect, w: ctx.measureText(s).width });
      } return { box, o, font: document.fonts.check('600 20px Cormorant') }; }, ids['Title Card']);
    const look = async (what, name, kept) => {
      for (const [w, h] of [[1920, 1080], [1280, 720]]) {
        await H.setViewportSize({ width: w, height: h }); await game.frames(H, 20); await H.waitForTimeout(500);
        const { box, o, font } = await labels(), edge = box[0] + box[2], foot = box[1] + box[3];
        if (o.length < 8 || !font) r.fail(`${what}, ${w}x${h}: ${o.length} labels on the card, its font ${font ? '' : 'not '}loaded`);
        const over = o.filter(n => n.r[0] + n.w > edge - 12 || n.r[1] + n.r[3] > foot + 1);
        if (!over.length) r.ok(`${what}, ${w}x${h}: ${o.length} lines, each inside the card`);
        else r.fail(`${what}, ${w}x${h}: past the card's edge: ${over.map(n => n.s).join(' | ')}`);
        const said = o.some(n => /saved game/.test(n.s));
        if (said === kept) r.ok(`${what}, ${w}x${h}: ${kept ? 'it says the save will be replaced' : 'no warning'}`);
        else r.fail(`${what}, ${w}x${h}: ${kept ? 'no warning that the save will be replaced' : 'a warning with nothing to lose'}`);
        await H.screenshot({ path: path.join(SHOTS, `${name}_${h}.png`) });
      }
      await H.setViewportSize({ width: 1920, height: 1080 }); await game.frames(H, 20);
    };
    await clickOn('Title Row 1');
    if (!(await until(() => shown('Title Card'), 60))) throw new Error('New Game did not open the card');
    await look('no save', '01_no_save', false);
    await H.keyboard.press('Enter');
    if (!(await until(async () => !(await shown('Title')), 900))) throw new Error('the game did not start');
    await H.waitForTimeout(3000); await game.frames(H, 30);
    await H.keyboard.press('Escape'); await until(() => shown('HUD Pause Card'), 60);
    await clickOn('HUD Pause Button 3');
    if (!(await until(() => shown('Title'), 300))) throw new Error('Save and quit did not come back to the title');
    await H.waitForTimeout(1500);
    await clickOn('Title Row 1');
    if (!(await until(() => shown('Title Card'), 60))) throw new Error('New Game did not open the card a second time');
    await look('a save kept', '02_a_save', true);
  } catch (e) {
    r.fail('the run stopped: ' + (e && e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
