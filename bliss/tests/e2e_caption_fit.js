// E2E: CAPTIONS AT LARGE UI SCALES (docs/accessibility.md ▸ The free band), in Edge, the player shell at 1280x720.
//
//   BLISS_PORT=8318 BLISS_CHROMIUM=<edge> node tests/e2e_caption_fit.js
//
// A scratch copy of `sample` with project.json "accessibility": { "min_text_px": 0 } (the default band, 0.72):
//   1. the caption text grows with the UI scale as it always did up to 1.5 (20 px at 1, 30 at 1.5) and stays at
//      30 px past it (2.0);
//   2. at UI scale 2.0, a two-line speech caption and a sound line under a top overlay that ends at 300 px at
//      1080p ("captions": { "top": 300 }, grown with the scale: 400 px here): the stack is drawn smaller
//      (blissCaptions.fit().k < 1) and no plate pixel stands above the overlay's line; the bottom stays clear;
//   3. without a top, the same captions are drawn at their full size (k 1), as before.
// Every wait is on a condition, never on a clock.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

sweepScratch();
const scratch = cloneProject('sample', 'capfit');
process.on('exit', () => scratch.cleanup());
const pjPath = path.join(scratch.dir, 'project.json');
const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
pj.accessibility = { min_text_px: 0 };
delete pj.captions;
fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

(async () => {
  const ok = m => console.log('  ok — ' + m);
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const fail = async m => { console.error('FAIL: ' + m); await browser.close().catch(() => {}); process.exit(1); };
  const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 }, deviceScaleFactor: 1 });
  await login(ctx.request);
  const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: scratch.name } });
  if (!pub.ok()) await fail('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300));
  ok(`published ${scratch.name}`);
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push(e.message));
  const until = async (fn, arg, what, timeout = 20000) => {
    try { await page.waitForFunction(fn, arg, { timeout, polling: 40 }); }
    catch (e) { await fail(`${what}: ${e.message.split('\n')[0]}`); }
  };
  await page.goto(BASE + '/game.html');
  await page.evaluate(() => localStorage.removeItem('bliss:a11y:' + location.pathname));
  await page.reload();
  await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame && typeof Module !== 'undefined' && Module._bliss_current_tick() > 2 &&
    Module._bliss_ui_draw_count() > 0, null, { timeout: 60000 });
  await page.evaluate(() => {
    // the caption plates' rows on the overlay canvas (ink, opaque enough), as fractions of the height
    // (pixels that were ink before any caption, the page's own UI, are left out: window.__base)
    window.__ink = () => {
      const c = document.getElementById('overlay'), g = c.getContext('2d');
      const X0 = Math.floor(c.width * 0.1), X1 = Math.ceil(c.width * 0.9);
      const d = g.getImageData(X0, 0, X1 - X0, c.height).data, m = new Uint8Array(d.length / 4);
      for (let i = 0; i < d.length; i += 4) m[i / 4] = d[i] < 30 && d[i + 1] < 30 && d[i + 2] < 35 && d[i + 3] > 150 ? 1 : 0;
      return { m, w: X1 - X0, H: c.height };
    };
    window.__plates = () => {
      const { m, w, H } = __ink(), base = window.__base;
      let top = 1e9, bottom = -1, n = 0;
      for (let i = 0; i < m.length; i++) {
        if (!m[i] || (base && base[i])) continue;
        const row = Math.floor(i / w);
        n++; top = Math.min(top, row); bottom = Math.max(bottom, row);
      }
      return { n, top, bottom, H };
    };
  });

  // ---- 1. the text's size at UI scales 1, 1.5 and 2 ----
  const sizes = [];
  for (const s of [1, 1.5, 2]) {
    sizes.push(await page.evaluate(s => { Module._bliss_ui_set_player_scale(s); return [blissCaptions.look(0).size, blissCaptions.look(2).size]; }, s));
  }
  if (sizes[0][0] !== 20 || sizes[0][1] !== 20) await fail(`at UI scale 1 the caption text is ${sizes[0]} px, want 20 as before`);
  if (sizes[1][0] !== 30 || sizes[1][1] !== 30) await fail(`at UI scale 1.5 the caption text is ${sizes[1]} px, want 30 as before`);
  if (sizes[2][0] !== 30 || sizes[2][1] !== 30) await fail(`at UI scale 2 the caption text is ${sizes[2]} px, want 30 (the 1.5 ceiling)`);
  ok(`the text is 20 px at UI scale 1 and 30 at 1.5, as before, and 30 at 2.0 (it stops growing at 1.5)`);

  // ---- 2. at 2.0 under a top overlay: smaller, clear of it ----
  await page.evaluate(() => Module._bliss_ui_set_player_scale(2));
  await page.evaluate(() => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r))));
  await page.evaluate(() => { window.__base = __ink().m; });         // the page's own UI at this scale, before any caption
  await page.evaluate(() => {
    blissCaptions.style({ top: 300 });
    Module.ccall('bliss_caption', 'number', ['string', 'number', 'number', 'number'],
      ['I kept a light for eleven years, and nobody tells you that a light is mostly darkness, nor how long a night can be.', 2, 60000, -1]);
    Module.ccall('bliss_caption', 'number', ['string', 'number', 'number', 'number'], ['a page turns, close by', 0, 60000, -1]);
  });
  await until(() => Module._bliss_captions_count() === 2 && __plates().n > 2000 && blissCaptions.fit().budget > 0, null, 'both captions drawn under the top');
  await page.evaluate(() => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r))));
  const fitted = await page.evaluate(() => ({ fit: blissCaptions.fit(), p: __plates(), band: Module._bliss_captions_y() }));
  const line = 300 * (720 / 1080) * 2;                                     // the overlay's lowest point here: 400 px
  if (!(fitted.fit.k < 1)) await fail(`the stack was not drawn smaller: ${JSON.stringify(fitted.fit)}`);
  if (fitted.p.top < line - 1) await fail(`a caption plate stands at ${fitted.p.top} px, above the overlay's line at ${line} px (${JSON.stringify(fitted)})`);
  if (fitted.p.bottom > fitted.band * fitted.p.H + 1) await fail(`a caption plate reaches ${fitted.p.bottom} px, under the band's lower edge`);
  ok(`at UI scale 2.0 in 1280x720 the stack fits the free band: shrunk to ${fitted.fit.k.toFixed(2)}, plates from ${fitted.p.top} to ${fitted.p.bottom} px, ` +
     `the overlay's line at ${line}, the band's edge at ${(fitted.band * fitted.p.H).toFixed(0)}`);

  // ---- 3. no top: full size, as before ----
  await page.evaluate(() => blissCaptions.style(null));
  await page.evaluate(() => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r))));
  const plain = await page.evaluate(() => ({ fit: blissCaptions.fit(), p: __plates() }));
  if (plain.fit.k !== 1) await fail(`with no top the stack was still shrunk: ${JSON.stringify(plain.fit)}`);
  if (!(plain.p.top < fitted.p.top)) await fail(`with no top the stack is no taller than the fitted one (${plain.p.top} vs ${fitted.p.top})`);
  ok(`with no top the same captions draw at full size (plates from ${plain.p.top} px), as before`);

  if (errors.length) await fail('page errors: ' + errors.join(' | '));
  ok('no page errors');
  await browser.close();
  console.log('E2E CAPTION FIT: ALL PASS');
})();
