// E2E: ACCESSIBILITY (2026-11-28; docs/accessibility.md), in Edge — the player shell.
//
//   BLISS_PORT=8318 BLISS_CHROMIUM=<edge> node tests/e2e_accessibility.js
//
// A scratch copy of `sample` (its courtyard: a title label, a button) with project.json
// "captions": { "y": 0.66 } and "accessibility": { "min_text_px": 0 }. What only a browser can
// answer (the logic is bliss_smoke --accessibility):
//   1. a KEY caption is DRAWN: its plate and its cream text in the caption band, centred, its lower
//      edge at the project's 0.66 of the height, the bottom of the screen left clear; a DETAIL one
//      is not, until the player asks for every sound; the setting is kept across a reload;
//   2. reduced motion follows the OS (prefers-reduced-motion: reduce) until the player chooses,
//      and the player's choice wins after that;
//   3. high text contrast draws a plate behind the title label and its text reaches 7:1 against
//      it; a minimum text size grows the label; both kept across a reload.
// Every wait is on a condition, never on a clock.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

sweepScratch();
const scratch = cloneProject('sample', 'a11y');
process.on('exit', () => scratch.cleanup());
const pjPath = path.join(scratch.dir, 'project.json');
const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
pj.captions = { y: 0.66 };
pj.accessibility = { min_text_px: 0 };
fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

(async () => {
  const ok = m => console.log('  ok — ' + m);
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const fail = async m => { console.error('FAIL: ' + m); await browser.close().catch(() => {}); process.exit(1); };
  const ctx = await browser.newContext({ viewport: { width: 1200, height: 760 }, deviceScaleFactor: 1 });
  await login(ctx.request);
  const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: scratch.name } });
  if (!pub.ok()) await fail('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300));
  ok(`published ${scratch.name} with a caption band at 0.66`);
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push(e.message));
  const until = async (fn, arg, what, timeout = 20000) => {
    try { await page.waitForFunction(fn, arg, { timeout, polling: 40 }); }
    catch (e) { await fail(`${what}: ${e.message.split('\n')[0]} — ${JSON.stringify(await page.evaluate(() => [0, 1, 2, 3].map(k => Module._bliss_a11y_get(k))).catch(() => null))}`); }
  };
  const boot = async () => {
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame && typeof Module !== 'undefined' && Module._bliss_current_tick() > 2 &&
      Module._bliss_ui_draw_count() > 0, null, { timeout: 60000 });
    await page.evaluate(() => {
      // the overlay canvas's pixels: { cream, plate, any } counts in a rectangle (fractions of the canvas)
      window.__scan = (x0, y0, x1, y1) => {
        const c = document.getElementById('overlay'), g = c.getContext('2d');
        const X0 = Math.floor(c.width * x0), Y0 = Math.floor(c.height * y0), X1 = Math.ceil(c.width * x1), Y1 = Math.ceil(c.height * y1);
        const d = g.getImageData(X0, Y0, X1 - X0, Y1 - Y0).data;
        let cream = 0, plate = 0, any = 0, top = 1e9, bottom = -1;
        for (let i = 0; i < d.length; i += 4) {
          if (d[i + 3] === 0) continue;
          any++;
          const row = Y0 + Math.floor((i / 4) / (X1 - X0));
          if (d[i] > 225 && d[i + 1] > 215 && d[i + 2] > 195 && d[i + 3] > 200) cream++;
          if (d[i] < 30 && d[i + 1] < 30 && d[i + 2] < 35 && d[i + 3] > 150) { plate++; top = Math.min(top, row); bottom = Math.max(bottom, row); }
        }
        return { cream, plate, any, top: top / c.height, bottom: bottom / c.height };
      };
      // the title label's draw record
      window.__label = () => {
        const S = Module._bliss_ui_draw_stride(), F = Module.HEAPF32, p = Module._bliss_ui_draw_list() >> 2, n = Module._bliss_ui_draw_count();
        for (let i = 0; i < n; i++) { const o = p + i * S; if (F[o] === 2 && UTF8ToString(Module._bliss_ui_text(F[o + 22])) === 'Courtyard') return Array.from(F.subarray(o, o + S)); }
        return null;
      };
      window.__ratio = (a, b) => { const L = c => { const f = x => x <= 0.04045 ? x / 12.92 : Math.pow((x + 0.055) / 1.055, 2.4); return 0.2126 * f(c[0]) + 0.7152 * f(c[1]) + 0.0722 * f(c[2]); };
        const la = L(a), lb = L(b); return (Math.max(la, lb) + 0.05) / (Math.min(la, lb) + 0.05); };
    });
  };
  const frames = n => page.evaluate(n => new Promise(r => { let k = 0; const f = () => (++k >= n ? r() : requestAnimationFrame(f)); requestAnimationFrame(f); }), n);

  await page.emulateMedia({ reducedMotion: 'no-preference' });
  await page.goto(BASE + '/game.html');
  await boot();
  await page.evaluate(() => localStorage.removeItem('bliss:a11y:' + location.pathname));
  await page.reload();
  await boot();
  if (JSON.stringify(await page.evaluate(() => [0, 1, 2, 3].map(k => Module._bliss_a11y_get(k)))) !== '[1,0,0,0]') await fail('the defaults are not captions on, motion as the OS, contrast as authored');
  if (Math.abs(await page.evaluate(() => Module._bliss_captions_y()) - 0.66) > 1e-6) await fail('the project\'s caption band did not apply');
  ok('defaults: captions for key events, motion as the OS (no preference), contrast as authored; the project\'s band at 0.66');

  // ---- 1. captions drawn ----
  await page.evaluate(() => Module.ccall('bliss_caption', 'number', ['string', 'number', 'number', 'number'], ['[a bell, low]', 0, 8000, -1]));
  await until(() => { const s = __scan(0.3, 0.45, 0.7, 0.7); return s.cream > 30 && s.plate > 300; }, null, 'the key caption drawn in its band');
  const band = await page.evaluate(() => __scan(0.3, 0.45, 0.7, 0.7));
  const below = await page.evaluate(() => __scan(0.2, 0.8, 0.8, 1.0));
  if (band.bottom > 0.665 || band.bottom < 0.6) await fail(`the caption's plate ends at ${band.bottom.toFixed(3)} of the height, want just above 0.66`);
  if (below.any > 0) await fail(`the bottom of the screen is not clear: ${below.any} drawn pixels`);
  ok(`a key caption is drawn: a plate (${band.plate} px) and cream text (${band.cream} px), its lower edge at ${band.bottom.toFixed(3)} of the height, the bottom fifth clear`);
  await page.evaluate(() => Module._bliss_captions_count() && Module.ccall('bliss_caption', 'number', ['string', 'number', 'number', 'number'], ['[footsteps on stone]', 1, 8000, -1]));
  if (await page.evaluate(() => { for (let i = 0; i < Module._bliss_captions_count(); i++) if (UTF8ToString(Module._bliss_caption_text(i)) === '[footsteps on stone]') return true; return false; }))
    await fail('a DETAIL caption showed by default');
  await page.evaluate(() => Module._bliss_a11y_world_set(0, 2));
  await page.evaluate(() => Module.ccall('bliss_caption', 'number', ['string', 'number', 'number', 'number'], ['[footsteps on stone]', 1, 8000, -1]));
  await until(() => Module._bliss_captions_count() === 2, null, 'the detail caption with "every sound"');
  await until(() => { try { return JSON.parse(localStorage.getItem('bliss:a11y:' + location.pathname)).c === 2; } catch (e) { return false; } }, null, 'the captions setting kept');
  ok('a detail caption shows only with "every sound"; the setting is kept in the browser');

  // ---- 1b. the captions' look per kind (project.json "captions": { "speech", "sound" }) ----
  const today = { size: 20, font: '500 20px "Segoe UI", system-ui, sans-serif', plate: 'rgba(10,10,14,0.82)', plateA: 1, color: 'rgb(242,234,216)', borderW: 0, bottom: null };
  const looks = await page.evaluate(() => [blissCaptions.look(0), blissCaptions.look(1), blissCaptions.look(2), Module._bliss_ui_player_scale ? Module._bliss_ui_player_scale() : 1,
    document.getElementById('overlay').width]);
  for (const [k, L] of looks.slice(0, 3).entries()) {
    const sz = 20 * looks[3], pad = 0.45 * sz;
    const want = { ...today, size: sz, font: `500 ${sz}px "Segoe UI", system-ui, sans-serif`, lineH: sz * 1.25,
                   pad: [pad * 0.6, pad, pad * 0.6, pad], radius: 0.3 * sz, gap: 0.3 * sz, maxW: looks[4] * 0.7 };
    if (JSON.stringify(L) !== JSON.stringify(want)) await fail(`with no style, kind ${k} is not drawn as before: ${JSON.stringify(L)}`);
  }
  await until(() => Module._bliss_captions_count() === 0, null, 'the first captions gone');
  await page.evaluate(() => blissCaptions.style({
    speech: { plate: 'rgb(40,90,160)', font: 'Georgia, serif', italic: true, size: 32, line_height: 1.28, color: 'rgb(255,255,255)', bottom: 176,
              radius: 14, padding: [14, 34, 16, 34], max_w: 980, border: 'rgb(200,160,60)', border_width: 3, border_opacity: 1 },
    sound: { size: 16, bottom: 40, radius: 16, padding: [5, 16, 6, 16], gap: 8 } }));
  await frames(2);
  await page.evaluate(() => { const c = document.getElementById('overlay'); window.__before = c.getContext('2d').getImageData(0, 0, c.width, c.height).data; });
  await page.evaluate(() => { const c = (t, k) => Module.ccall('bliss_caption', 'number', ['string', 'number', 'number', 'number'], [t, k, 8000, -1]);
    c('words a speaker says', 2); c('[a bell, low]', 0); });
  const styled = await page.evaluate(() => [blissCaptions.look(2), blissCaptions.look(0), document.getElementById('overlay').height]);
  const [sp, so, H] = styled;
  if (!/^italic 500 /.test(sp.font) || !/Georgia/.test(sp.font) || Math.abs(sp.bottom - (H - 176 * H / 1080 * looks[3])) > 0.01 ||
      Math.abs(sp.pad[0] - 14 * H / 1080 * looks[3]) > 0.01 || Math.abs(sp.pad[1] - 34 * H / 1080 * looks[3]) > 0.01 ||
      Math.abs(sp.radius - 14 * H / 1080 * looks[3]) > 0.01 || Math.abs(sp.lineH - 1.28 * sp.size) > 0.01 || sp.plateA !== 1) await fail('the speech look: ' + JSON.stringify(sp));
  // (the pixels: the speech plate's blue and the sound plate's ink, each stack's lower edge where its "bottom" says;
  //  only what changed since the frame before they came)
  await until(([spB, soB]) => {
    const c = document.getElementById('overlay'), g = c.getContext('2d'), d = g.getImageData(0, 0, c.width, c.height).data, was = __before;
    if (was.length !== d.length) return false;
    let blue = 0, blueLow = -1, gold = 0, ink = 0, inkLow = -1;
    for (let i = 0; i < d.length; i += 4) {
      if (d[i] === was[i] && d[i + 1] === was[i + 1] && d[i + 2] === was[i + 2] && d[i + 3] === was[i + 3]) continue;   // (only what the captions drew)
      const row = Math.floor((i / 4) / c.width);
      if (Math.abs(d[i] - 40) < 8 && Math.abs(d[i + 1] - 90) < 8 && Math.abs(d[i + 2] - 160) < 8 && d[i + 3] > 240) { blue++; blueLow = Math.max(blueLow, row); }
      if (Math.abs(d[i] - 200) < 10 && Math.abs(d[i + 1] - 160) < 10 && Math.abs(d[i + 2] - 60) < 10 && d[i + 3] > 200) gold++;
      if (row > c.height * 0.85 && d[i] < 30 && d[i + 1] < 30 && d[i + 2] < 35 && d[i + 3] > 150) { ink++; inkLow = Math.max(inkLow, row); }
    }
    window.__styled = { blue, blueLow, gold, ink, inkLow };
    return blue > 400 && gold > 50 && Math.abs(blueLow - spB) <= 3 && ink > 100 && Math.abs(inkLow - soB) <= 3;
  }, [sp.bottom, so.bottom], 'the styled captions drawn: the speech plate (blue, a gold border) and the sound plate, each at its own height');
  const px = await page.evaluate(() => __styled);
  await page.evaluate(() => blissCaptions.style(null));
  if (JSON.stringify(await page.evaluate(() => blissCaptions.look(2))) !== JSON.stringify(looks[2])) await fail('blissCaptions.style(null) did not give the project\'s look back');
  ok(`a style per kind is read: speech italic ${sp.size.toFixed(1)} px on its blue plate (${px.blue} px, border ${px.gold} px), its lower edge at ${px.blueLow} (want ${sp.bottom.toFixed(0)}); sound ${so.size.toFixed(1)} px ending at ${px.inkLow} (want ${so.bottom.toFixed(0)}); with none, every kind is drawn as before`);

  // ---- 1c. a rect the game keeps clear (world_captions_clear_rect): the captions stack under it, or none when none fits ----
  // (two captions in the project's look, long enough to outlast the section)
  await page.evaluate(() => { const c = (t, k) => Module.ccall('bliss_caption', 'number', ['string', 'number', 'number', 'number'], [t, k, 30000, -1]);
    c('a voice, kept clear of', 2); c('[a door shuts]', 0); });
  const capPx = () => page.evaluate(() => {
    const c = document.getElementById('overlay'), d = c.getContext('2d').getImageData(0, 0, c.width, c.height).data, was = __before;
    let n = 0, top = -1, low = -1;
    for (let i = 0; i < d.length; i += 4) {
      if (d[i] === was[i] && d[i + 1] === was[i + 1] && d[i + 2] === was[i + 2] && d[i + 3] === was[i + 3]) continue;
      const row = Math.floor((i / 4) / c.width); n++; if (top < 0) top = row; low = row;
    }
    return { n, top, low, H: c.height, d: devicePixelRatio || 1 };
  });
  await page.evaluate(() => Module._bliss_captions_set_clear(0, 0, innerWidth, innerHeight * 0.6));
  await until(() => { const c = document.getElementById('overlay'), d = c.getContext('2d').getImageData(0, 0, c.width, Math.floor(c.height * 0.6)).data, was = __before;
    for (let i = 0; i < d.length; i++) if (d[i] !== was[i]) return false; return true; }, null, 'no caption drawn over a rect the game keeps clear');
  const under = await capPx();
  if (!(under.n > 300 && under.top >= under.H * 0.6 && Math.abs(under.low - under.H * 0.985) <= 3))
    await fail('the captions under a kept-clear rect: ' + JSON.stringify(under));
  await page.evaluate(() => Module._bliss_captions_set_clear(0, 0, innerWidth, innerHeight * 0.98));
  await until(() => { const c = document.getElementById('overlay'), d = c.getContext('2d').getImageData(0, 0, c.width, c.height).data, was = __before;
    for (let i = 0; i < d.length; i++) if (d[i] !== was[i]) return false; return true; }, null, 'no caption at all when none fits under the kept-clear rect');
  const still = await page.evaluate(() => Module._bliss_captions_count());
  if (still < 2) await fail('the captions\' timers did not keep running under a kept-clear rect (' + still + ' left)');
  await page.evaluate(() => Module._bliss_captions_set_clear(0, 0, 0, 0));
  if (await page.evaluate(() => Module._bliss_captions_clear(2)) !== 0) await fail('the kept-clear rect not cleared');
  ok(`a kept-clear rect: the captions drawn under it (${under.n} px, rows ${under.top}..${under.low} of ${under.H}), none when the gap is too small, both still timed`);

  // ---- 2. reduced motion follows the OS until the player chooses ----
  await page.evaluate(() => localStorage.removeItem('bliss:a11y:' + location.pathname));
  await page.emulateMedia({ reducedMotion: 'reduce' });
  await page.reload();
  await boot();
  await until(() => Module._bliss_a11y_get(1) === 1, null, 'reduced motion from the OS');
  await page.evaluate(() => Module._bliss_a11y_world_set(1, 0));
  await until(() => { try { return JSON.parse(localStorage.getItem('bliss:a11y:' + location.pathname)).r === 0; } catch (e) { return false; } }, null, 'the player\'s choice kept');
  await page.reload();
  await boot();
  if (await page.evaluate(() => Module._bliss_a11y_get(1)) !== 0) await fail('the OS setting overrode the player\'s choice');
  ok('reduced motion: on from the OS (prefers-reduced-motion) until the player turned it off, which then stays off');

  // ---- 3. high contrast and the minimum text size ----
  const before = await page.evaluate(() => __label());
  if (!before) await fail('no title label in the draw list');
  await page.evaluate(() => { Module._bliss_a11y_world_set(2, 2); Module._bliss_a11y_world_set(3, 260); });
  await frames(3);
  const after = await page.evaluate(() => __label());
  const ratio = await page.evaluate(r => __ratio([r[9], r[10], r[11]], [r[5], r[6], r[7]]), after);
  if (!(after[8] > 0.5) || ratio < 7 - 0.01) await fail(`high contrast: plate alpha ${after[8]}, ratio ${ratio.toFixed(2)}`);
  if (!(after[19] >= 26 - 0.01)) await fail(`the minimum size: the label is drawn at ${after[19]} px`);
  const lx = after[1] / 1200, ly = after[2] / 760, lw = after[3] / 1200, lh = after[4] / 760;
  const plate = await page.evaluate(([x, y, w, h]) => __scan(x, y, x + w, y + h), [lx, ly, lw, lh]);
  if (plate.plate < 200) await fail('no plate drawn behind the label');
  await page.reload();
  await boot();
  if (JSON.stringify(await page.evaluate(() => [2, 3].map(k => Module._bliss_a11y_get(k)))) !== '[2,260]') await fail('contrast or the minimum lost on a reload');
  ok(`high contrast: the title on a plate (${plate.plate} px drawn), ${ratio.toFixed(1)}:1; the minimum text 26 px (was ${before[19].toFixed(0)}); both kept across a reload`);

  const real = errors.filter(e => !/favicon|404/.test(e));
  if (real.length) await fail('page errors:\n  ' + real.join('\n  '));
  ok('no page errors');
  await browser.close();
  console.log('e2e_accessibility: PASS');
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e.stack || e.message)); process.exit(1); });
