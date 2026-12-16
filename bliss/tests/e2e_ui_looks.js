#!/usr/bin/env node
// THE LOOKS A GAME'S MENUS ARE DRAWN WITH, in Edge: letter spacing and a label's width (UiText
// "letter_spacing", rich text ls=, bliss_ui_text_width), dashed borders (UiImage "border_dash") and a
// button without the shell's hover look (UiButton "plain").
//
//   BLISS_PORT=8318 BLISS_CHROMIUM=<edge> node tests/e2e_ui_looks.js [--shots dir]
//
// A scratch copy of the `sample` fixture project gets a scene of pairs, each node its own colour and
// the same text: a label, a button and a rich text, plain and with 0.2 em of spacing. The extent each
// colour covers on screen must grow by 0.2 em for every gap between two letters, and the engine's
// text width must be what is drawn. A dashed circle and a dashed card must show even dashes all the way
// round, beside solid ones. Checked on the published player page and in the editor. On the player page
// a scroll bar has its own colour and the right length, on a high-density screen too, and the pointer
// then rests on two buttons: the ordinary one changes, the plain one does not, and both click.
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
// name, left, top, width, height, radius, dash, button ('' none): every border 2 px, white
const SHAPES = [
  ['circle', 20, 130, 100, 100, 50, 0, ''], ['circle dashed', 130, 130, 100, 100, 50, 6, ''],
  ['card', 20, 250, 100, 130, 14, 0, ''], ['card dashed', 130, 250, 100, 130, 14, 6, ''],
  ['ordinary', 20, 400, 100, 50, 10, 0, 'ordinary'], ['plain', 130, 400, 100, 50, 10, 0, 'plain'],
];
const BARS = [['long list', 470, 200], ['short list', 590, 70]];   // name, top, its content's height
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
  for (const [name, x, y, w, h, r, dash, btn] of SHAPES)
    out.push(`    <o name="${name}" pos="0 0 0" rot="0 0 0 1000" scale="1000"><c n="RectTransform" visible="1000" interactive="${btn ? 1000 : 0}" anchor_min_x="0" anchor_min_y="0" anchor_max_x="0" anchor_max_y="0" ` +
      `offset_l="${x}000" offset_t="${y}000" offset_r="${-(x + w)}000" offset_b="${-(y + h)}000" pivot_x="500" pivot_y="500" clip="0" rotation="0"/>` +
      `<c n="UiImage" bg_r="100" bg_g="100" bg_b="100" bg_a="1000" border_r="1000" border_g="1000" border_b="1000" border_a="1000" border_w="2000" radius="${r}000" border_dash="${dash}000"/>` +
      (btn ? `<c n="UiText" text="" letter_spacing="0"/><c n="UiButton" event="${btn}" plain="${btn === 'plain' ? 1000 : 0}"/>` : '') + '</o>');
  // a text area whose selection is red, on white
  out.push('    <o name="notes" pos="0 0 0" rot="0 0 0 1000" scale="1000"><c n="RectTransform" visible="1000" interactive="1000" anchor_min_x="0" anchor_min_y="0" anchor_max_x="0" anchor_max_y="0" ' +
    'offset_l="130000" offset_t="470000" offset_r="-230000" offset_b="-570000" pivot_x="500" pivot_y="500" clip="0" rotation="0"/>' +
    '<c n="UiImage" bg_r="1000" bg_g="1000" bg_b="1000" bg_a="1000" border_w="0" radius="0"/><c n="UiText" text="" text_size="30000" fg_r="0" fg_g="0" fg_b="0" fg_a="1000" letter_spacing="0"/>' +
    '<c n="UiTextArea" placeholder="" change="" submit="" max_len="4000000" readonly="0" wrap="1000" line_height="1300" scroll_y="0" commit="" sel_r="1000" sel_g="0" sel_b="0"/></o>');
  // two lists 100 px high, 8 px wide bars seen by colour: one's content is twice its height, one's fits
  for (const [name, y, inner] of BARS)
    out.push(`    <o name="${name}" pos="0 0 0" rot="0 0 0 1000" scale="1000"><c n="RectTransform" visible="1000" interactive="0" anchor_min_x="0" anchor_min_y="0" anchor_max_x="0" anchor_max_y="0" ` +
      `offset_l="20000" offset_t="${y}000" offset_r="-120000" offset_b="${-(y + 100)}000" pivot_x="500" pivot_y="500" clip="1000" rotation="0"/>` +
      '<c n="UiImage" bg_r="900" bg_g="900" bg_b="900" bg_a="1000" border_w="0" radius="0"/><c n="UiScroll" scroll_x="0" scroll_y="0" wheel_step="60000" bar_r="1000" bar_g="0" bar_b="1000"/>' +
      `<o name="${name} inner" pos="0 0 0" rot="0 0 0 1000" scale="1000"><c n="RectTransform" visible="1000" interactive="0" anchor_min_x="0" anchor_min_y="0" anchor_max_x="0" anchor_max_y="0" ` +
      `offset_l="0" offset_t="0" offset_r="-20000" offset_b="${-inner}000" pivot_x="500" pivot_y="500" clip="0" rotation="0"/></o></o>`);
  out.push('  </o>', '</scene>', '');
  return out.join('\n');
}

// each colour's horizontal extent on the page as shown, px
async function extents(pg, label) {
  const b64 = (await pg.screenshot()).toString('base64');
  if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); fs.writeFileSync(path.join(SHOTS, `looks-${label}.png`), Buffer.from(b64, 'base64')); }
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

// brightness along a shape's border, every half px of the way round, from the screenshot
async function borders(pg) {
  const b64 = (await pg.screenshot()).toString('base64');
  return pg.evaluate(async ([b, shapes]) => {
    const bmp = await createImageBitmap(await (await fetch('data:image/png;base64,' + b)).blob());
    const c = document.createElement('canvas'); c.width = bmp.width; c.height = bmp.height;
    const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(bmp, 0, 0);
    const px = g.getImageData(0, 0, bmp.width, bmp.height).data, out = {};
    const R = Module._bliss_comp_find ? n => {
      for (let i = 0; i < Module._bliss_ui_count(); i++) {
        const e = Module._bliss_ui_at(i);
        if (UTF8ToString(Module._bliss_object_name(e)) === n) return [0, 1, 2, 3].map(k => Module._bliss_ui_rect(e, k));
      }
    } : null;
    const at = document.querySelector('canvas').getBoundingClientRect();
    for (const [name, , , , , rad] of shapes) {
      const [x, y, w, h] = R(name), path = document.createElementNS('http://www.w3.org/2000/svg', 'path');
      path.setAttribute('d', `M${x + rad} ${y}h${w - 2 * rad}a${rad} ${rad} 0 0 1 ${rad} ${rad}v${h - 2 * rad}a${rad} ${rad} 0 0 1 ${-rad} ${rad}h${2 * rad - w}a${rad} ${rad} 0 0 1 ${-rad} ${-rad}v${2 * rad - h}a${rad} ${rad} 0 0 1 ${rad} ${-rad}z`);
      const len = path.getTotalLength(), on = [];
      for (let s = 0; s < len; s += 0.5) {
        const p = path.getPointAtLength(s), u = at.left + p.x - 0.5, v = at.top + p.y - 0.5;   // between four pixels
        const x0 = Math.floor(u), y0 = Math.floor(v), fx = u - x0, fy = v - y0;
        const green = (a, b) => px[(b * bmp.width + a) * 4 + 1];
        on.push((1 - fy) * ((1 - fx) * green(x0, y0) + fx * green(x0 + 1, y0)) + fy * ((1 - fx) * green(x0, y0 + 1) + fx * green(x0 + 1, y0 + 1)) > 120);
      }
      let k0 = on.findIndex((v, i) => v && !on[(i + on.length - 1) % on.length]);
      const dashes = [];
      if (k0 >= 0) for (let i = 0; i < on.length; i++) { const v = on[(k0 + i) % on.length]; if (v && !on[(k0 + i + on.length - 1) % on.length]) dashes.push(0); if (v) dashes[dashes.length - 1]++; }
      out[name] = { len, lit: on.filter(Boolean).length / on.length, dashes: dashes.map(n => n / 2) };
    }
    return out;
  }, [b64, SHAPES]);
}
async function judgeBorders(where, pg) {
  const B = await borders(pg);
  for (const k of ['circle', 'card']) {
    const solid = B[k], dash = B[k + ' dashed'], want = Math.round(dash.len / 12);
    if (solid.lit > 0.97) ok(`${where}: a ${k} without dashes has a whole border`); else bad(`${where}: the solid ${k}'s border is lit ${solid.lit}`);
    const lo = Math.min(...dash.dashes), hi = Math.max(...dash.dashes);
    if (dash.dashes.length === want && hi - lo <= 2.5 && dash.lit > 0.35 && dash.lit < 0.65) ok(`${where}: a dashed ${k} has ${want} even dashes round it (${lo} to ${hi} px)`);
    else bad(`${where}: the dashed ${k} has ${dash.dashes.length} dashes of ${lo} to ${hi} px, want ${want}; lit ${dash.lit}`);
  }
}
// on a high-density screen too (2 device px to a CSS px): the thumb is half the track, and a list that
// fits has no bar
async function judgeBars(where, pg, scale) {
  const b64 = (await pg.screenshot()).toString('base64');
  const runs = await pg.evaluate(async ([b, bars, k]) => {
    const bmp = await createImageBitmap(await (await fetch('data:image/png;base64,' + b)).blob());
    const c = document.createElement('canvas'); c.width = bmp.width; c.height = bmp.height;
    const g = c.getContext('2d', { willReadFrequently: true }); g.drawImage(bmp, 0, 0);
    return bars.map(([, y]) => {
      const d = g.getImageData(Math.round((120 - 4) * k), Math.round(y * k), 1, Math.round(100 * k)).data;
      let track = 0, thumb = 0;
      for (let o = 0; o < d.length; o += 4) { const tint = d[o] - d[o + 1]; if (tint > 10) track++; if (tint > 60) thumb++; }
      return { track: track / k, thumb: thumb / k };
    });
  }, [b64, BARS, scale]);
  const [long, short] = runs;
  if (Math.abs(long.track - 96) <= 1.5 && Math.abs(long.thumb - 48) <= 1.5) ok(`${where}: a scroll bar in its own colour, its thumb half the track for a list twice as long`);
  else bad(`${where}: the long list's bar is ${JSON.stringify(long)}, want a 96 px track and a 48 px thumb`);
  if (short.track === 0) ok(`${where}: a list that fits has no scroll bar`); else bad(`${where}: a list that fits has a bar, ${JSON.stringify(short)}`);
}
// "HHH" selected in the text area: the space behind the letters is the selection's red over white
async function judgeSelection(pg) {
  await pg.evaluate(() => {
    for (let i = 0; i < Module._bliss_ui_count(); i++) {
      const e = Module._bliss_ui_at(i);
      if (Module._bliss_ui_type(e) === 7) { Module._bliss_ui_set_focus(e); Module.ccall('bliss_ui_insert_text', 'number', ['string'], ['HHH']); Module._bliss_ui_key(9, 0, 0); }
    }
    return new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
  });
  const b64 = (await pg.screenshot({ clip: { x: 130, y: 470, width: 100, height: 100 } })).toString('base64');
  const n = await pg.evaluate(async b => {
    const bmp = await createImageBitmap(await (await fetch('data:image/png;base64,' + b)).blob());
    const c = document.createElement('canvas'); c.width = bmp.width; c.height = bmp.height;
    const g = c.getContext('2d'); g.drawImage(bmp, 0, 0);
    const d = g.getImageData(0, 0, bmp.width, bmp.height).data; let red = 0, blue = 0;
    for (let o = 0; o < d.length; o += 4) { if (d[o] > 240 && Math.abs(d[o + 1] - 140) < 8 && Math.abs(d[o + 2] - 140) < 8) red++; if (d[o + 2] > d[o] + 30) blue++; }
    Module._bliss_ui_set_focus(-1);
    return { red, blue };
  }, b64);
  if (n.red > 500 && n.blue === 0) ok(`player page: a text area's selection is drawn in its own colour (${n.red} px)`); else bad(`player page: the selection: ${JSON.stringify(n)}`);
}
async function judgeHover(pg) {
  const colour = (x, y) => pg.screenshot({ clip: { x, y, width: 1, height: 1 } }).then(b => b.toString('base64'));
  const two = () => pg.evaluate(() => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r))));
  for (const [name, x, y, w, h] of SHAPES.filter(s => s[7])) {
    await pg.mouse.move(400, 800); await two();
    const spots = [[x + w / 2, y], [x + 30, y + 15]], rest = [];             // its border and its face
    for (const s of spots) rest.push(await colour(...s));
    await pg.mouse.move(x + w / 2, y + h / 2); await two();
    const over = [];
    for (const s of spots) over.push(await colour(...s));
    const hovered = await pg.evaluate(n => Module._bliss_ui_pointer_over() === 1, name);
    const moved = over.map((c, i) => c !== rest[i]);
    if (!hovered) bad(`player page: the pointer is not over the ${name} button`);
    else if (name === 'plain' ? !moved[0] && !moved[1] : moved[0] && moved[1]) ok(`player page: the ${name} button ${name === 'plain' ? 'is drawn the same' : 'changes its face and border'} under the pointer`);
    else bad(`player page: the ${name} button under the pointer: border changed ${moved[0]}, face changed ${moved[1]}`);
    const [ev] = await pg.evaluate(([px, py]) => {
      Module._bliss_ui_pointer_button(1, px, py); Module._bliss_ui_pointer_button(0, px, py);
      return [UTF8ToString(Module._bliss_ui_poll_event())];
    }, [x + w / 2, y + h / 2]);
    if (ev === name) ok(`player page: the ${name} button clicks`); else bad(`player page: the ${name} button sent "${ev}"`);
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
    await judgeBorders('player page', g);
    await judgeBars('player page', g, 1);
    await judgeHover(g);
    await judgeSelection(g);
    if (g.errors.length) bad('player page errors: ' + g.errors.slice(0, 3).join(' | '));
    await g.close();
    const dense = await browser.newContext({ viewport: { width: 1600, height: 900 }, deviceScaleFactor: 2 });
    await login(dense.request);
    const h = await dense.newPage();
    await h.goto(BASE + '/game.html');
    await h.waitForFunction(shown, null, W);
    await h.waitForFunction(() => inGame && !document.getElementById('loadnote'), null, W);
    await twoFrames(h);
    await judgeBars('player page, 2 device px to a CSS px', h, 2);
    await dense.close();

    const e = await open('/editor.html');
    await e.waitForSelector(`[data-open="${proj.name}"]`, { timeout: 30000 });
    await e.click(`[data-open="${proj.name}"]`);
    await e.waitForFunction(shown, null, W);
    await twoFrames(e);
    await judge('editor', e);
    await judgeBorders('editor', e);
    if (e.errors.length) bad('editor errors: ' + e.errors.slice(0, 3).join(' | '));
  } catch (err) { bad(err.stack || String(err)); }
  if (failures) { console.error(`E2E UI LOOKS: ${failures} FAILED`); return done(1); }
  console.log('E2E UI LOOKS: ALL PASS');
  return done(0);
})();
