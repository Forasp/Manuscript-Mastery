// THE PROMPT FOR THE LONGEST TITLE STAYS ON THE SCREEN (src/mm_hud.cpp set_prompt), in a browser: headless MICROSOFT EDGE.
// Aimed at a volume of the house's longest title, with empty hands and then with the book beside it in them: every word of the
// prompt is measured by the page that draws it and lies inside the screen, and its keys are there; a short title keeps one line.
//
//   node tests/e2e_long_prompt.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game, OP } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'long_prompt')));
const r = L.reporter();

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB), browser = await L.launch(L.edge());
  try {
    const H = await L.watchedPage(browser, srv.base, '', '', r, { lock: true });
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 5, null, { timeout: 300000 });
    await game.waitHud(H, /teja/, 90);
    await H.mouse.click(640, 420); await game.frames(H, 20);
    const pl = (await game.ids(H, ['Librarian'])).Librarian;
    const held = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(UTF8ToString(Module._mm_debug_hands_text())); return m ? +m[1] : -9; });
    if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }
    const lookAt = async e => {
      const a = await game.where(H, pl), q = await game.where(H, e), dx = q[0] - a[0], dy = q[1] - (a[1] + 1.6), dz = q[2] - a[2];
      await H.evaluate(([y, p]) => Module._mm_debug_look(y, p), [Math.round(Math.atan2(dx, dz) * 1000), Math.round(Math.atan2(-dy, Math.hypot(dx, dz)) * 1000)]);
      await game.frames(H, 20);
    };
    // the prompt's lines: the shown labels that hold a bracketed key or the long title, with the width the page draws them in
    // (the prompt stands on a plate in the text in play: its title in one or two lines of its own size, its keys on caps; the words
    //  as the game said them come whole from mm_debug_play_text)
    const said = () => H.evaluate(() => UTF8ToString(Module._mm_debug_play_text()));
    const lines = () => H.evaluate(() => { const M = Module, o = [], c = document.querySelector('canvas').getBoundingClientRect(), g = document.createElement('canvas').getContext('2d');
      const play = M._mm_debug_play_canvas(), under = e => { for (let k = e, up = 0; k >= 0 && k !== 0xFFFFFFFF && up < 4; k = M._bliss_ui_parent(k), up++) if (k === play) return true; return false; };
      for (let i = 0, e; (e = M._bliss_ui_at(i)) >= 0 && i < 100000; i++) { const p = M._bliss_ui_text(e), s = p ? UTF8ToString(p) : ''; if (!s || !under(e) || Math.abs(M._bliss_ui_get(e, 26) - 28) > 0.5) continue;
        let v = true; for (let k = e; k > 0 && k !== 0xFFFFFFFF && v; k = M._bliss_ui_parent(k)) if (M._bliss_ui_get(k, 0) < 0.5) v = false; if (!v) continue;
        const y = M._bliss_ui_rect(e, 1), scale = c.height / 900; if (y < c.height * 0.1) continue;                 // (not the held book's own line)
        g.font = `500 ${M._bliss_ui_get(e, 26) * scale}px Cormorant, serif`; o.push({ s, w: g.measureText(s).width, y: Math.round(y), screen: c.width }); }
      return o; });
    const check = (ok, what, more = '') => (ok ? r.ok(what) : r.fail(what + (more ? ': ' + more : '')));
    const fits = async (what, keys) => {
      const l = await lines(); console.log('  ' + JSON.stringify(l));
      check(l.length === 2, `${what}: the prompt stands in two lines`, String(l.length));
      check(l.length && l.every(x => x.w < x.screen - 40), `${what}: each inside the screen`, l.map(x => Math.round(x.w)).join(', '));
      const whole = await said();
      check(whole.includes(keys) && /III\.\d+/.test(whole), `${what}: its keys and its volume's number are there`, whole.slice(0, 200));
    };
    const book = await game.byField0(H, 'MMItem', 'the-statistical-account-of-kilcolm-3.v19'), q = await game.where(H, book);
    await game.cmd(H, OP.GOTO, pl, Math.round(q[0] * 1000), 0, Math.round(q[2] * 1000)); await H.waitForTimeout(4000);
    await game.standBy(H, pl, book, [q[0] + 1, 0, q[2]]); await lookAt(book);
    await fits('aimed at', '[LMB] take');
    await H.screenshot({ path: path.join(SHOTS, '01_aimed_at.png') });
    await game.cmd(H, OP.GRAB, pl, book); await game.frames(H, 50);
    if ((await lines()).length) await fits('with one in hand', '[LMB] stack it');
    await H.screenshot({ path: path.join(SHOTS, '02_in_hand.png') });
  } catch (e) {
    r.fail('the run stopped: ' + (e && e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
