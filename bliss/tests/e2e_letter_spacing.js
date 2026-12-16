#!/usr/bin/env node
// LETTER SPACING AND A LABEL'S WIDTH (UiText "letter_spacing", rich text ls=, bliss_ui_text_width), in Edge.
//
//   BLISS_PORT=8318 BLISS_CHROMIUM=<edge> node tests/e2e_letter_spacing.js [--shots dir]
//
// A scratch copy of the `sample` fixture project gets a scene of pairs, each node its own colour and
// the same text: a label, a button and a rich text, plain and with 0.2 em of spacing. The extent each
// colour covers on screen must grow by 0.2 em for every gap between two letters, and the engine's
// text width must be what is drawn. Checked on the published player page and in the editor.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const SHOTS = arg('shots', null);
let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };
const W = { timeout: 60000 };

const TEXT = 'HIMNEHMIEH', SIZE = 30, EM = 0.2, GAPS = (TEXT.length - 1) * EM * SIZE;
// name, kind, colour (0/1 each channel), spaced
const NODES = [
  ['label', 'text', [1, 0, 0], false], ['label spaced', 'text', [0, 1, 0], true],
  ['button', 'button', [1, 1, 0], false], ['button spaced', 'button', [0, 1, 1], true],
  ['rich', 'rich', [1, 0, 1], false], ['rich spaced', 'rich', [0, 0, 1], true],
];
function scene() {
  const rect = (y, h) => `<c n="RectTransform" visible="1000" interactive="0" anchor_min_x="500" anchor_min_y="0" anchor_max_x="500" anchor_max_y="0" ` +
    `offset_l="-300000" offset_t="${y}" offset_r="-300000" offset_b="${-(y + h)}" pivot_x="500" pivot_y="500" clip="0" rotation="0"/>`;
  const out = ['<?xml version="1.0" encoding="UTF-8"?>', '<scene format="3" name="Spacing" speed_milli="1000">',
    '  <o name="Canvas" pos="0 0 0" rot="0 0 0 1000" scale="1000">',
    '    <c n="Canvas" ref_w="1600000" ref_h="900000" scale_mode="0"/>',
    '    <c n="RectTransform" visible="1000" interactive="0" anchor_min_x="0" anchor_min_y="0" anchor_max_x="1000" anchor_max_y="1000" offset_l="0" offset_t="0" offset_r="0" offset_b="0" pivot_x="500" pivot_y="500" clip="0" rotation="0"/>'];
  NODES.forEach(([name, kind, c, spaced], k) => {
    const m = c.map(v => v * 1000);
    out.push(`    <o name="${name}" pos="0 0 0" rot="0 0 0 1000" scale="1000">${rect(120000 + k * 60000, 50000)}` +
      (kind === 'rich'
        ? `<c n="UiRichText" text="${spaced ? `&lt;p ls=${EM}&gt;${TEXT}&lt;/p&gt;` : TEXT}" font="" size="${SIZE}000" fg_r="${m[0]}" fg_g="${m[1]}" fg_b="${m[2]}" fg_a="1000" weight="400000" italic="0" align="0" line_height="1300" para_space="0" indent="0" drop_cap="0" page="0"/>`
        : (kind === 'button' ? '<c n="UiImage" bg_r="0" bg_g="0" bg_b="0" bg_a="0" border_r="0" border_g="0" border_b="0" border_a="0" border_w="0" radius="0"/><c n="UiButton" event="b"/>' : '') +
          `<c n="UiText" text="${TEXT}" fg_r="${m[0]}" fg_g="${m[1]}" fg_b="${m[2]}" fg_a="1000" text_size="${SIZE}000" align="0" text_weight="400000" font="" letter_spacing="${spaced ? EM * 1000 : 0}"/>`) + '</o>');
  });
  out.push('  </o>', '</scene>', '');
  return out.join('\n');
}

// each colour's horizontal extent on the page as shown, px
async function extents(pg, label) {
  const b64 = (await pg.screenshot()).toString('base64');
  if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); fs.writeFileSync(path.join(SHOTS, `spacing-${label}.png`), Buffer.from(b64, 'base64')); }
  return pg.evaluate(async ([b, nodes]) => {
    const bmp = await createImageBitmap(await (await fetch('data:image/png;base64,' + b)).blob());
    const c = document.createElement('canvas'); c.width = bmp.width; c.height = bmp.height;
    const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(bmp, 0, 0);
    const d = g.getImageData(0, 0, bmp.width, bmp.height).data, out = {};
    for (const [name, , col] of nodes) {
      let x0 = Infinity, x1 = -Infinity, n = 0;
      for (let o = 0; o < d.length; o += 4) {
        if (!col.every((v, k) => v ? d[o + k] > 200 : d[o + k] < 40)) continue;
        const x = (o / 4) % bmp.width; if (x < x0) x0 = x; if (x > x1) x1 = x; ++n;
      }
      out[name] = n > 40 ? x1 - x0 + 1 : 0;
    }
    return out;
  }, [b64, NODES]);
}
// the engine's own widths, by the label's colour
const engineWidths = pg => pg.evaluate(nodes => {
  const find = n => Module.ccall('bliss_comp_find', 'number', ['string'], [n]), T = find('UiText'), out = {};
  for (let i = 0; i < Module._bliss_comp_count(T); i++) {
    const e = Module._bliss_comp_instance_entity(T, i), fg = [16, 17, 18].map(f => Math.round(Module._bliss_ui_get(e, f)));
    const n = nodes.find(n => n[1] !== 'rich' && n[2].every((v, k) => v === fg[k]));
    if (n) out[n[0]] = Module._bliss_ui_text_width(e);
  }
  return out;
}, NODES);

async function judge(where, pg) {
  const px = await extents(pg, where.replace(/\s/g, '-')), eng = await engineWidths(pg);
  console.log(`  [${where}] drawn ${JSON.stringify(px)} engine ${JSON.stringify(eng)}`);
  for (const k of ['label', 'button', 'rich']) {
    const a = px[k], b = px[k + ' spaced'];
    if (!a || !b) bad(`${where}: the ${k} pair was not found on screen`);
    else if (Math.abs(b - a - GAPS) <= 2) ok(`${where}: a ${k} with ${EM} em of spacing is ${b - a} px wider (${GAPS.toFixed(0)} expected)`);
    else bad(`${where}: a ${k} with spacing is ${b - a} px wider, want ${GAPS.toFixed(0)}`);
  }
  // the width counts the side bearings, and the space after the last letter: a little over the ink
  for (const k of ['label', 'label spaced', 'button', 'button spaced']) {
    const over = eng[k] - px[k] - (/spaced/.test(k) ? EM * SIZE : 0);
    if (over >= -1 && over < SIZE * 0.3) ok(`${where}: the engine's width of the ${k} is what is drawn (${eng[k].toFixed(1)} for ${px[k]} px of ink)`);
    else bad(`${where}: the engine's width of the ${k} is ${eng[k]}, its ink ${px[k]} px`);
  }
}

(async () => {
  sweepScratch();
  const proj = cloneProject('sample', 'spacing');
  let browser;
  const done = async code => { proj.cleanup(); if (browser) await browser.close().catch(() => {}); process.exit(code); };
  try {
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'spacing.bscene'), scene());
    const pjPath = path.join(proj.dir, 'project.json'), pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = [...(pj.scenes || []), 'spacing.bscene'];
    pj.default_scene = 'spacing.bscene';
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
    browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
    const ctx = await browser.newContext({ viewport: { width: 1600, height: 900 }, deviceScaleFactor: 1 });
    await login(ctx.request);
    const open = async url => {
      const p = await ctx.newPage(); p.errors = [];
      p.on('pageerror', e => p.errors.push(e.message));
      await p.goto(BASE + url);
      return p;
    };
    const twoFrames = p => p.evaluate(() => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r))));
    const shown = () => typeof engineReady !== 'undefined' && engineReady && UTF8ToString(Module._bliss_scene_name()) === 'Spacing';

    const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
    if (!pub.ok()) { bad('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300)); return done(1); }
    const g = await open('/game.html');
    await g.waitForFunction(shown, null, W);
    await g.waitForFunction(() => inGame && !document.getElementById('loadnote'), null, W);
    await twoFrames(g);
    await judge('player page', g);
    if (g.errors.length) bad('player page errors: ' + g.errors.slice(0, 3).join(' | '));
    await g.close();

    const e = await open('/editor.html');
    await e.waitForSelector(`[data-open="${proj.name}"]`, { timeout: 30000 });
    await e.click(`[data-open="${proj.name}"]`);
    await e.waitForFunction(shown, null, W);
    await twoFrames(e);
    await judge('editor', e);
    if (e.errors.length) bad('editor errors: ' + e.errors.slice(0, 3).join(' | '));
  } catch (err) { bad(err.stack || String(err)); }
  if (failures) { console.error(`E2E LETTER SPACING: ${failures} FAILED`); return done(1); }
  console.log('E2E LETTER SPACING: ALL PASS');
  return done(0);
})();
