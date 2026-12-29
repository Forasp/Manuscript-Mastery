// THE JOIN CO-OP PANEL, OPENED BY THE MOUSE, AT 1920x1080 AND 1280x720 (#155, #158).
//
// Boots the game to its title (no title skip) in headless MICROSOFT EDGE with ?nolock=1, then at each size:
//   * a click on JOIN CO-OP opens the join panel, and the code box has the keys at once: the engine's focus is on it and
//     letters typed with no further click land in it (#155: the box was focused while the panel was still hidden, and the
//     engine gives no focus to a field it cannot see, so typing did nothing until the box was clicked);
//   * EVERY WORD STAYS IN THE PANEL (#158: the help ran past the panel's right edge, further on a small screen, where the
//     text floor draws it larger): each of the panel's text nodes is measured as the page draws it (the draw list's size
//     and weight, game.html's uiFontCss) and must end inside the panel; a status line (a code that will not be found) is
//     measured the same way;
//   * Escape twice closes it.
// A screenshot at each step goes to --shots (default build/review-shots/coop_join_panel). Fails on any console or page
// error, failed request or HTTP error (tests/lib/e2e_game.js watchedPage). Needs a build with co-op offered (not
// MM_PUBLIC_BUILD before co-op is on there): the test fails if the title has no JOIN CO-OP row.
//
//   $env:BLISS_CHROMIUM = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
//   $env:NODE_PATH = "<a bliss checkout>\node_modules"   # playwright
//   node tests/e2e_coop_join_panel.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'coop_join_panel')));
const EDGE = L.edge();
const r = L.reporter();
const NAMES = ['Title', 'Title Row 3', 'Title Row 3 Text'];   // (a row's words are on its Text child)
const SIZES = [[1920, 1080], [1280, 720]];

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const page = await L.watchedPage(browser, srv.base, '', '', r, { title: true });
    await page.setViewportSize({ width: SIZES[0][0], height: SIZES[0][1] });
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 240000 });
    const ids = await game.ids(page, NAMES);
    for (const n of NAMES) if (ids[n] === undefined) r.fail('no UI node named ' + n);
    const until = async (f, frames) => { for (let k = 0; k < frames; k++) { if (await f()) return true; await game.frames(page, 1); } return false; };
    const text = async e => page.evaluate(e => { const p = Module._bliss_ui_text(e); return p ? UTF8ToString(p) : ''; }, e);
    const rect = async e => page.evaluate(e => {
      const c = document.querySelector('canvas').getBoundingClientRect();
      return [c.left + Module._bliss_ui_rect(e, 0), c.top + Module._bliss_ui_rect(e, 1), Module._bliss_ui_rect(e, 2), Module._bliss_ui_rect(e, 3)];
    }, e);
    const clickAt = async (x, y) => {
      await page.mouse.move(x, y); await game.frames(page, 4);
      await page.mouse.down(); await game.frames(page, 2); await page.mouse.up(); await game.frames(page, 6);
    };
    const click = async e => { const [x, y, w, h] = await rect(e); await clickAt(x + w / 2, y + h / 2); };
    // the panel: the parent of its heading, a run-time node found by its words
    // (the title's own row says JOIN CO-OP too: the panel is the Title's child that is not one of its rows)
    const panelNow = async () => page.evaluate(([title, row]) => {
      for (let i = 0, e; (e = Module._bliss_ui_at(i)) >= 0 && i < 100000; i++) {
        const p = Module._bliss_ui_text(e);
        if (!p || UTF8ToString(p) !== 'JOIN CO-OP') continue;
        const panel = Module._bliss_ui_parent(e);
        if (panel === row || e === row || Module._bliss_ui_parent(panel) !== title) continue;
        if (Module._bliss_ui_get(panel, 0) > 0.5) return panel;
      }
      return -1;
    }, [ids['Title'], ids['Title Row 3']]);
    // every drawn word of the panel's own text nodes, measured as game.html draws it: [{ text, end, right }]
    const words = async panel => page.evaluate(panel => {
      const c = document.querySelector('canvas').getBoundingClientRect();
      const px = Module._bliss_ui_rect(panel, 0), pw = Module._bliss_ui_rect(panel, 2);
      const F = Module.HEAPF32, ptr = Module._bliss_ui_draw_list() >> 2, n = Module._bliss_ui_draw_count(), S = Module._bliss_ui_draw_stride();
      const cv = new OffscreenCanvas(8, 8).getContext('2d'), out = [];
      for (let i = 0; i < n; i++) {
        const o = ptr + i * S, id = F[o + 22] | 0;
        if (Module._bliss_ui_parent(id) !== panel || Module._bliss_ui_type(id) === 4) continue;     // (the code box: its own)
        const t = Module._bliss_ui_text(id), s = t ? UTF8ToString(t) : '';
        if (!s) continue;
        const fam = Module._bliss_ui_font ? UTF8ToString(Module._bliss_ui_font(id)) : '';
        cv.font = uiFontCss(F[o + 23], F[o + 19], fam);
        const x = F[o + 1], w = F[o + 3], al = F[o + 20], tw = cv.measureText(s).width;
        const end = al === 1 ? x + w / 2 + tw / 2 : al === 2 ? x + w - 8 : x + 8 + tw;
        out.push({ text: s, end: c.left + end, right: c.left + px + pw, size: F[o + 19] });
      }
      return out;
    }, panel);
    const inside = async (label, panel) => {
      const ws = await words(panel);
      if (!ws.length) { r.fail(`${label}: no words measured in the panel`); return; }
      const over = ws.filter(w => w.end > w.right - 2);
      for (const w of ws) console.log(`    ${label}: "${w.text}" at ${w.size.toFixed(1)} px ends ${w.end.toFixed(0)} (panel right ${w.right.toFixed(0)})`);
      if (over.length) r.fail(`${label}: ${over.length} line(s) past the panel's edge: ` + over.map(w => `"${w.text}" ends ${w.end.toFixed(0)} > ${w.right.toFixed(0)}`).join('; '));
      else r.ok(`${label}: all ${ws.length} lines end inside the panel`);
    };

    for (const [W, H] of SIZES) {
      const tag = `${W}x${H}`;
      await page.setViewportSize({ width: W, height: H }); await game.frames(page, 20);
      if (!/JOIN CO-OP/i.test(await text(ids['Title Row 3 Text']))) { r.fail(`${tag}: the title's fourth row is "${await text(ids['Title Row 3 Text'])}", not JOIN CO-OP (co-op not offered in this build?)`); break; }
      await click(ids['Title Row 3']);
      let panel = -1;
      await until(async () => (panel = await panelNow()) >= 0, 30);
      if (panel < 0) { r.fail(`${tag}: a click on JOIN CO-OP opened no join panel`); continue; }
      await game.frames(page, 6);
      const focus = await page.evaluate(() => Module._bliss_ui_focus());
      const focusOk = focus >= 0 && await page.evaluate(([f, p]) => Module._bliss_ui_parent(f) === p && Module._bliss_ui_type(f) === 4, [focus, panel]);
      if (focusOk) r.ok(`${tag}: opened by the mouse, the code box has the keys`);
      else r.fail(`${tag}: opened by the mouse, the focus is on #${focus}, not the panel's code box`);
      await page.keyboard.type('ab2', { delay: 30 }); await game.frames(page, 6);
      const typed = focus >= 0 ? (await text(focus)).toUpperCase().replace(/[^A-Z0-9]/g, '') : '';
      if (typed === 'AB2') r.ok(`${tag}: letters typed with no click land in the box ("${typed}")`);
      else r.fail(`${tag}: typed "ab2" with no click; the box holds "${typed}"`);
      await page.screenshot({ path: path.join(SHOTS, `join_${tag}.png`) });
      await inside(`${tag} help`, panel);
      // a status line: three more characters make a whole code, which no host holds (or no signal server answers)
      const before = (await words(panel)).length;
      await page.keyboard.type('xyz', { delay: 30 });
      if (!await until(async () => (await words(panel)).length > before, 600)) r.fail(`${tag}: a whole code typed, and no status line came`);
      await game.frames(page, 10);
      await page.screenshot({ path: path.join(SHOTS, `join_status_${tag}.png`) });
      await inside(`${tag} help and status`, panel);
      await page.keyboard.press('Escape'); await game.frames(page, 4);
      await page.keyboard.press('Escape'); await game.frames(page, 10);
      if (await panelNow() >= 0) r.fail(`${tag}: Escape twice left the join panel up`);
      else r.ok(`${tag}: Escape twice closes the panel`);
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
