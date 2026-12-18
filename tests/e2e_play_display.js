// ROUND 2'S DISPLAY HALF, in a browser (art-ui; build/ui-redesign/round2): the room's moments, the captions, the counters, the
// almanac, the top scrim and the medallions, at 1920x1080 and at 1280x720.
//
// Boots the game (title skipped) in headless MICROSOFT EDGE with ?nolock=1, then at each size:
//   * the HUD as it stands; a room restored ("The Vestibule" / "Restored", mm_debug_moment) and a first entry (the name alone);
//   * Flett's words (mm_debug_speech) with a sound caption under them (bliss_caption);
//   * every word drawn: the smallest on screen, and at 1280x720 none under 15 px (the game's floor, engine PR 219);
//   * no counter's or chip's words wider than their box.
// Pictures to --shots (default build/review-shots/play_display). Fails on any console or page error (tests/lib/e2e_game.js).
//
//   $env:BLISS_CHROMIUM = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
//   node tests/e2e_play_display.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'play_display')));
const EDGE = L.edge();
const r = L.reporter();

// every word in the UI draw list: its text, its size on screen (CSS px), its box, and its parent's box
const words = page => page.evaluate(() => {
  const F = Module.HEAPF32, ptr = Module._bliss_ui_draw_list() >> 2, n = Module._bliss_ui_draw_count(), S = Module._bliss_ui_draw_stride();
  const g = document.createElement('canvas').getContext('2d');
  const out = [];
  for (let i = 0; i < n; i++) {
    const o = ptr + i * S, id = F[o + 22] | 0;
    const p = Module._bliss_ui_text(id);
    const t = p ? UTF8ToString(p) : '';
    if (!t.trim() || F[o + 12] < 0.05) continue;                 // (no words, or not to be seen)
    const size = F[o + 19];
    g.font = `${size}px Cormorant, serif`;
    out.push({ t: t.slice(0, 40), size: +size.toFixed(1), w: F[o + 3], h: F[o + 4], need: g.measureText(t).width,
               name: Module._bliss_object_name ? UTF8ToString(Module._bliss_object_name(id)) : '' });
  }
  return out;
});

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const page = await L.watchedPage(browser, srv.base, '', '', r);
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 180000 });
    await page.waitForTimeout(3000);
    for (const [W, H] of [[1920, 1080], [1280, 720]]) {
      const tag = `${W}x${H}`;
      await page.setViewportSize({ width: W, height: H });
      await page.waitForTimeout(1500);
      await page.screenshot({ path: path.join(SHOTS, `${tag}_hud.png`) });
      // a room restored, then a first entry
      await page.evaluate(() => Module.ccall('mm_debug_moment', null, ['string', 'string'], ['The Vestibule', 'Restored']));
      await page.waitForTimeout(1200);
      const up = await page.evaluate(() => UTF8ToString(Module._mm_debug_moment_title()));
      if (up === 'The Vestibule') r.ok(`${tag}: the room restored is up`); else r.fail(`${tag}: no moment up (${JSON.stringify(up)})`);
      await page.screenshot({ path: path.join(SHOTS, `${tag}_restored.png`) });
      await page.waitForTimeout(3600);
      await page.evaluate(() => Module.ccall('mm_debug_moment', null, ['string', 'string'], ['The Reading Room', '']));
      await page.waitForTimeout(1200);
      await page.screenshot({ path: path.join(SHOTS, `${tag}_first_entry.png`) });
      await page.waitForTimeout(3600);
      // Flett, and a sound under
      await page.evaluate(() => {
        Module.ccall('mm_debug_speech', 'number', ['string', 'number'], ['I kept a light for eleven years, and nobody tells you that a light is mostly darkness.', 8000]);
        Module.ccall('bliss_caption', 'number', ['string', 'number', 'number', 'number'], ['a page turns, close by', 0, 8000, -1]); });
      await page.waitForTimeout(900);
      await page.screenshot({ path: path.join(SHOTS, `${tag}_captions.png`) });
      // the pause card open, and Flett speaking: the captions keep below the card (game core's lowering), the card's rows clear
      const ids = await L.game.ids(page, ['HUD Medallion Pause', 'HUD Pause Button 0']);
      const centre = e => page.evaluate(e => {
        const c = document.querySelector('canvas').getBoundingClientRect();
        return [c.left + Module._bliss_ui_rect(e, 0) + Module._bliss_ui_rect(e, 2) / 2, c.top + Module._bliss_ui_rect(e, 1) + Module._bliss_ui_rect(e, 3) / 2];
      }, e);
      if (ids['HUD Medallion Pause'] !== undefined) {
        const [px, py] = await centre(ids['HUD Medallion Pause']);
        await page.mouse.click(px, py);
        await page.waitForTimeout(700);
        await page.evaluate(() => Module.ccall('mm_debug_speech', 'number', ['string', 'number'], ['The house keeps what it is given, and gives back what it keeps.', 8000]));
        await page.waitForTimeout(900);
        await page.screenshot({ path: path.join(SHOTS, `${tag}_pause_captions.png`) });
        if (ids['HUD Pause Button 0'] !== undefined) { const [bx, by] = await centre(ids['HUD Pause Button 0']); await page.mouse.click(bx, by); }
        await page.waitForTimeout(700);
        await page.mouse.move(W / 2, H * 0.7);
      } else r.fail(`${tag}: no pause medallion to open the card with`);
      const ws = await words(page);
      const least = ws.reduce((m, w) => Math.min(m, w.size), 99);
      fs.writeFileSync(path.join(SHOTS, `${tag}_words.json`), JSON.stringify(ws, null, 1));
      r.ok(`${tag}: ${ws.length} words drawn, the smallest ${least} px`);
      if (H < 900) {
        const small = ws.filter(w => w.size < 14.95);
        if (small.length) r.fail(`${tag}: ${small.length} under 15 px: ${small.slice(0, 6).map(w => `${w.name || w.t} ${w.size}`).join('; ')}`);
        else r.ok(`${tag}: nothing under 15 px`);
      }
      const over = ws.filter(w => /HUD (Resource|Room Chip|Difficulty|Paused)/.test(w.name) && w.need > w.w + 1);
      if (over.length) r.fail(`${tag}: wider than its box: ${over.map(w => `${w.name} "${w.t}" ${Math.round(w.need)}/${Math.round(w.w)}`).join('; ')}`);
      else r.ok(`${tag}: the counters and chips fit their boxes`);
      await page.waitForTimeout(8000);
    }
    r.ok('shots in ' + SHOTS);
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
