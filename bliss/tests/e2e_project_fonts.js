#!/usr/bin/env node
// PROJECT FONTS (2026-11-27; docs/project-json.md ▸ Fonts), in Edge.
//
//   BLISS_PORT=8318 BLISS_CHROMIUM=<edge> node tests/e2e_project_fonts.js [--shots dir]
//
// A scratch copy of the `sample` fixture project lists its fonts in project.json:
//   "Bliss Test Block"   a static font whose letters are blocks twice an em wide
//   "Bliss Test Var"     a VARIABLE font, one [wght] axis 100..900, its letters 1 em wide at 100
//                        and 2 at 900 (the file is named BlissTestVar[wght].ttf: brackets in a URL)
//   "Bliss Feature On"   a font with an OpenType feature (lnum) that halves its letters' width, listed
//   "Bliss Feature Off"  twice: with "features": ["lnum"], and without
//   "Bliss Missing"      a file that is not there
// (the fonts are made by tests/fixtures/make_test_fonts.js), and a scene of labels, each one
// colour, each the same text:
//   white    the UI font (no family)          red      UiText font "Bliss Test Block"
//   green    "Bliss Test Var" at weight 100   blue     "Bliss Test Var" at weight 900
//   orange   "Bliss Feature On"              azure    "Bliss Feature Off"
//   yellow   "Bliss Missing" (falls back)     magenta  a UiRichText whose base font is the block
//   cyan     a UiRichText in the UI font with <font=Bliss Test Block> markup around its text
// The width each colour covers on screen PROVES which font drew it: the block ~2.5x the UI font,
// the variable font twice as wide at 900 as at 100, the missing family the UI font's width again
// with a warning and no stop. Checked on the published player page (fonts staged by publish and
// fetched from beside the scenes), in a built single-file page (/api/build: the bytes embedded),
// and in the editor (the project's own files: /api/project_font). Waits are on conditions.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const { build: buildFont } = require('./fixtures/make_test_fonts.js');

const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const SHOTS = arg('shots', null);
let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };
const W = { timeout: 60000 };

const TEXT = 'ABCabc123';
const LABELS = [   // name, colour (fg milli), font, weight, rgb test for its pixels
  ['fallback', [1000, 1000, 1000], '', 400000, p => p[0] > 200 && p[1] > 200 && p[2] > 200],
  ['block', [1000, 0, 0], 'Bliss Test Block', 400000, p => p[0] > 180 && p[1] < 70 && p[2] < 70],
  ['var100', [0, 1000, 0], 'Bliss Test Var', 100000, p => p[1] > 180 && p[0] < 70 && p[2] < 70],
  ['var900', [0, 0, 1000], 'Bliss Test Var', 900000, p => p[2] > 180 && p[0] < 70 && p[1] < 70],
  ['missing', [1000, 1000, 0], 'Bliss Missing', 400000, p => p[0] > 180 && p[1] > 180 && p[2] < 70],
  ['featOn', [1000, 500, 0], 'Bliss Feature On', 400000, p => p[0] > 200 && p[1] > 100 && p[1] < 155 && p[2] < 70],
  ['featOff', [0, 500, 1000], 'Bliss Feature Off', 400000, p => p[2] > 200 && p[1] > 100 && p[1] < 155 && p[0] < 70],
];
const LOADED = ['Bliss Feature Off', 'Bliss Feature On', 'Bliss Test Block', 'Bliss Test Var'];
function scene() {
  const rect = (y, h) => `<c n="RectTransform" visible="1000" interactive="0" anchor_min_x="0" anchor_min_y="0" anchor_max_x="0" anchor_max_y="0" ` +
    `offset_l="20000" offset_t="${y}" offset_r="-1220000" offset_b="${-(y + h)}" pivot_x="500" pivot_y="500" clip="0" rotation="0"/>`;
  const out = ['<?xml version="1.0" encoding="UTF-8"?>', '<scene format="3" name="Fonts" speed_milli="1000">',
    '  <o name="Canvas" pos="0 0 0" rot="0 0 0 1000" scale="1000">',
    '    <c n="Canvas" ref_w="1600000" ref_h="900000" scale_mode="0"/>',
    '    <c n="RectTransform" visible="1000" interactive="0" anchor_min_x="0" anchor_min_y="0" anchor_max_x="1000" anchor_max_y="1000" offset_l="0" offset_t="0" offset_r="0" offset_b="0" pivot_x="500" pivot_y="500" clip="0" rotation="0"/>'];
  LABELS.forEach(([name, c, font, weight], k) => {
    out.push(`    <o name="${name}" pos="0 0 0" rot="0 0 0 1000" scale="1000">${rect(20000 + k * 70000, 50000)}` +
      `<c n="UiText" text="${TEXT}" fg_r="${c[0]}" fg_g="${c[1]}" fg_b="${c[2]}" fg_a="1000" text_size="30000" align="0" text_weight="${weight}" font="${font}"/></o>`);
  });
  out.push(`    <o name="rich" pos="0 0 0" rot="0 0 0 1000" scale="1000">${rect(20000 + LABELS.length * 70000, 60000)}` +
    `<c n="UiRichText" text="${TEXT}" font="Bliss Test Block" size="30000" fg_r="1000" fg_g="0" fg_b="1000" fg_a="1000" weight="400000" italic="0" align="0" line_height="1300" para_space="0" indent="0" drop_cap="0" page="0"/></o>`);
  out.push(`    <o name="rich markup" pos="0 0 0" rot="0 0 0 1000" scale="1000">${rect(20000 + (LABELS.length + 1) * 70000, 60000)}` +
    `<c n="UiRichText" text="&lt;font=Bliss Test Block&gt;${TEXT}&lt;/font&gt;" font="" size="30000" fg_r="0" fg_g="1000" fg_b="1000" fg_a="1000" weight="400000" italic="0" align="0" line_height="1300" para_space="0" indent="0" drop_cap="0" page="0"/></o>`);
  out.push('  </o>', '</scene>', '');
  return out.join('\n');
}
const isMagenta = p => p[0] > 180 && p[2] > 180 && p[1] < 70;
const isCyan = p => p[1] > 180 && p[2] > 180 && p[0] < 70;

// the page as shown, decoded in the page: for each colour, the horizontal extent of its pixels
async function widths(pg, label) {
  const b64 = (await pg.screenshot()).toString('base64');
  if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); fs.writeFileSync(path.join(SHOTS, `fonts-${label}.png`), Buffer.from(b64, 'base64')); }
  const px = await pg.evaluate(async b => {
    const bmp = await createImageBitmap(await (await fetch('data:image/png;base64,' + b)).blob());
    const c = document.createElement('canvas'); c.width = bmp.width; c.height = bmp.height;
    const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(bmp, 0, 0);
    return { w: bmp.width, h: bmp.height, d: Array.from(g.getImageData(0, 0, bmp.width, bmp.height).data) };
  }, b64);
  const tests = [...LABELS.map(l => [l[0], l[4]]), ['rich', isMagenta], ['markup', isCyan]];
  const out = {};
  for (const [name, test] of tests) {
    let x0 = Infinity, x1 = -Infinity, n = 0;
    for (let y = 0; y < px.h; y++) for (let x = 0; x < px.w; x++) {
      const o = (y * px.w + x) * 4;
      if (test([px.d[o], px.d[o + 1], px.d[o + 2]])) { if (x < x0) x0 = x; if (x > x1) x1 = x; ++n; }
    }
    out[name] = n > 20 ? x1 - x0 + 1 : 0;
  }
  return out;
}
// each UiText's label and font family, as the engine holds them (a failure says what it drew from)
const labelFonts = pg => pg.evaluate(() => {
  const T = Module.ccall('bliss_comp_find', 'number', ['string'], ['UiText']), out = [];
  for (let i = 0; i < Module._bliss_comp_count(T); i++) {
    const e = Module._bliss_comp_instance_entity(T, i);
    out.push([UTF8ToString(Module._bliss_ui_text(e)), Module._bliss_ui_font ? UTF8ToString(Module._bliss_ui_font(e)) : '(no export)']);
  }
  return out;
});
function judge(where, w) {
  const r = (a, b) => (w[b] ? w[a] / w[b] : 0);
  console.log(`  [${where}] widths ${JSON.stringify(w)}`);
  if (!(w.fallback > 50)) { bad(`${where}: the UI-font label was not found on screen`); return; }
  if (r('block', 'fallback') > 2.0) ok(`${where}: UiText "font" draws in the project's block font (${r('block', 'fallback').toFixed(2)}x the UI font)`);
  else bad(`${where}: the block-font label is ${r('block', 'fallback').toFixed(2)}x the UI font's width, want > 2`);
  if (Math.abs(r('var900', 'var100') - 2) < 0.25) ok(`${where}: the variable font's weight axis answers text_weight (900 is ${r('var900', 'var100').toFixed(2)}x 100)`);
  else bad(`${where}: the variable font at 900 is ${r('var900', 'var100').toFixed(2)}x its width at 100, want ~2`);
  if (Math.abs(r('featOff', 'featOn') - 2) < 0.1) ok(`${where}: "features" turns a font feature on (the label is ${r('featOff', 'featOn').toFixed(2)}x as wide without it)`);
  else bad(`${where}: the label without the font feature is ${r('featOff', 'featOn').toFixed(2)}x the one with it, want 2`);
  if (Math.abs(r('missing', 'fallback') - 1) < 0.08) ok(`${where}: a family whose file is missing falls back to the UI font`);
  else bad(`${where}: the missing family drew ${r('missing', 'fallback').toFixed(2)}x the UI font's width, want 1`);
  if (r('rich', 'fallback') > 2.0) ok(`${where}: rich text's base font resolves the project font (${r('rich', 'fallback').toFixed(2)}x)`);
  else bad(`${where}: the rich text is ${r('rich', 'fallback').toFixed(2)}x the UI font's width, want > 2`);
  if (r('markup', 'fallback') > 2.0) ok(`${where}: rich text's <font=...> markup resolves the project font (${r('markup', 'fallback').toFixed(2)}x)`);
  else bad(`${where}: the <font=> markup text is ${r('markup', 'fallback').toFixed(2)}x the UI font's width, want > 2`);
}
// tried every font it was given: the editor reads project.json (five entries, one missing); the
// player page reads the published index, which carries the four publish could stage
const settled = n => typeof PROJECT_FONTS !== 'undefined' && PROJECT_FONTS.loaded.length + PROJECT_FONTS.failed.length >= n;
const fontState = () => ({ loaded: PROJECT_FONTS.loaded.slice().sort(), failed: PROJECT_FONTS.failed.slice().sort(),
  check: document.fonts.check('30px "Bliss Test Block"') && document.fonts.check('900 30px "Bliss Test Var"') });
function judgeLoad(where, s, warnings, missingTried) {
  const failed = missingTried ? ['Bliss Missing'] : [];
  if (JSON.stringify(s.loaded) === JSON.stringify(LOADED) && JSON.stringify(s.failed) === JSON.stringify(failed) && s.check)
    ok(`${where}: the project fonts registered (document.fonts.check)` + (missingTried ? ', the missing one reported' : ''));
  else bad(`${where}: fonts ${JSON.stringify(s)}`);
  if (missingTried && !warnings.some(w => /Bliss Missing/.test(w) && /falls back/.test(w))) bad(`${where}: no warning names the missing font`);
  else if (missingTried) ok(`${where}: the missing font is named in a warning, and the page went on`);
}

(async () => {
  sweepScratch();
  const proj = cloneProject('sample', 'fonts');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    const FD = path.join(proj.dir, 'assets', 'fonts');
    fs.mkdirSync(FD, { recursive: true });
    fs.writeFileSync(path.join(FD, 'BlissTestBlock.ttf'), buildFont('Bliss Test Block', false));
    fs.writeFileSync(path.join(FD, 'BlissTestVar[wght].ttf'), buildFont('Bliss Test Var', true));
    fs.writeFileSync(path.join(FD, 'BlissTestFeature.ttf'), buildFont('Bliss Test Feature', false, true));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'fonts.bscene'), scene());
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = [...(pj.scenes || []), 'fonts.bscene'];
    pj.default_scene = 'fonts.bscene';
    pj.fonts = [
      { family: 'Bliss Test Block', src: 'assets/fonts/BlissTestBlock.ttf' },
      { family: 'Bliss Test Var', src: 'assets/fonts/BlissTestVar[wght].ttf' },          // weight: the whole axis
      { family: 'Bliss Feature On', src: 'assets/fonts/BlissTestFeature.ttf', features: ['lnum'] },
      { family: 'Bliss Feature Off', src: 'assets/fonts/BlissTestFeature.ttf' },
      { family: 'Bliss Missing', src: 'assets/fonts/BlissMissing.ttf' },
    ];
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

    const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
    browsers.push(browser);
    const ctx = await browser.newContext({ viewport: { width: 1600, height: 900 }, deviceScaleFactor: 1 });
    await login(ctx.request);
    const page = async () => {
      const p = await ctx.newPage();
      p.errors = []; p.warnings = [];
      p.on('pageerror', e => p.errors.push(e.message));
      p.on('console', m => {
        if (m.type() === 'error' && !/Failed to load resource|favicon/.test(m.text())) p.errors.push(m.text());
        if (m.type() === 'warning') p.warnings.push(m.text());
      });
      return p;
    };

    // ---- 1. published: the player page fetches the staged copies from beside its scenes ----
    const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
    if (!pub.ok()) { bad('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300)); return done(1); }
    const g = await page();
    await g.goto(BASE + '/game.html');
    await g.waitForFunction(() => typeof inGame !== 'undefined' && inGame && engineReady &&
      UTF8ToString(Module._bliss_scene_name()) === 'Fonts', null, W).catch(async () => {
      throw new Error('the player page did not load the Fonts scene: ' + JSON.stringify(await g.evaluate(() => ({
        inGame: typeof inGame !== 'undefined' && inGame, ready: typeof engineReady !== 'undefined' && engineReady,
        scene: typeof Module !== 'undefined' && Module._bliss_scene_name ? UTF8ToString(Module._bliss_scene_name()) : null,
        index: typeof INDEX !== 'undefined' ? INDEX.start : null }))) + ' errors ' + g.errors.slice(0, 3).join(' | ') +
        ' warnings ' + g.warnings.slice(0, 3).join(' | '));
    });
    await g.waitForFunction(settled, 4, W);
    judgeLoad('player page', await g.evaluate(fontState), g.warnings, false);
    const idx = await g.evaluate(() => INDEX.fonts);
    if (!Array.isArray(idx) || idx.length !== 4 || !idx.some(f => f.file === 'BlissTestVar[wght].ttf'))
      bad('player page: the published index lists ' + JSON.stringify(idx));
    else ok('publish staged the four fonts beside the scenes (the missing one left out), the bracketed name intact');
    await g.waitForFunction(() => !document.getElementById('loadnote'), null, W);        // the boot is over
    await g.evaluate(() => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r))));
    console.log('  [player page] labels ' + JSON.stringify(await labelFonts(g)));
    judge('player page', await widths(g, 'player'));
    if (g.errors.length) bad('player page errors: ' + g.errors.slice(0, 3).join(' | '));
    await g.close();

    // ---- 2. a built single-file page: the font bytes ride in it ----
    const r = await ctx.request.post(BASE + '/api/build', { data: { project: proj.name, scene: 'fonts.bscene' }, timeout: 300000 });
    const j = await r.json().catch(() => ({}));
    if (!j.ok) bad('/api/build: ' + JSON.stringify(j).slice(0, 300));
    else {
      const b = await page();
      await b.goto(`${BASE}/api/dist/${path.basename(j.out)}?project=${proj.name}`, { waitUntil: 'domcontentloaded', timeout: 120000 });
      await b.waitForFunction(() => typeof engineReady !== 'undefined' && engineReady && typeof PROJECT_FONTS !== 'undefined' &&
        PROJECT_FONTS.loaded.length >= 4, null, W).catch(() => {});
      const st = await b.evaluate(() => ({ loaded: PROJECT_FONTS.loaded.slice().sort(), embedded: (window.BLISS_PROJECT && BLISS_PROJECT.fonts || []).map(f => !!f.data) }));
      if (JSON.stringify(st.loaded) === JSON.stringify(LOADED) && st.embedded.length === 4 && st.embedded.every(Boolean)) {
        ok('built page: the fonts embedded and registered (nothing fetched)');
        await b.evaluate(() => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r))));
        console.log('  [built page] labels ' + JSON.stringify(await labelFonts(b)));
        judge('built page', await widths(b, 'built'));
      } else bad('built page: fonts ' + JSON.stringify(st));
      if (b.errors.length) bad('built page errors: ' + b.errors.slice(0, 3).join(' | '));
      await b.close();
    }

    // ---- 3. the editor: the project's own files, through /api/project_font ----
    const e = await page();
    await e.goto(BASE + '/editor.html');
    await e.waitForSelector(`[data-open="${proj.name}"]`, { timeout: 30000 });
    await e.click(`[data-open="${proj.name}"]`);
    await e.waitForFunction(n => typeof PROJ !== 'undefined' && PROJ.name === n, proj.name, W);
    await e.waitForFunction(settled, 5, W);
    judgeLoad('editor', await e.evaluate(fontState), e.warnings, true);
    const bad404 = await e.evaluate(async n => (await fetch('/api/project_font/' + n + '?src=' + encodeURIComponent('../../server/serve.py'))).status, proj.name);
    if (bad404 !== 400) bad(`editor: /api/project_font answered ${bad404} for a path outside the project, want 400`);
    else ok('/api/project_font refuses a path outside the project (400)');
    if (e.errors.length) bad('editor errors: ' + e.errors.slice(0, 3).join(' | '));
    await e.close();
  } catch (err) { bad(err.stack || String(err)); }
  if (failures) { console.error(`E2E PROJECT FONTS: ${failures} FAILED`); return done(1); }
  console.log('E2E PROJECT FONTS: ALL PASS');
  done(0);
})();
