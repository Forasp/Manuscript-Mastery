// E2E: THE DOCUMENT VIEW (2026-11-30; shell/docview.inc, docs/docview.md), in Edge — the player shell.
//
//   BLISS_PORT=8318 BLISS_CHROMIUM=<edge> node tests/e2e_docview.js
//
// A scratch copy of `sample` with a layout of its own (assets/docview/testdoc.json: the
// placeholder spread, its own rects and type), published and opened in game.html?nolock=1. What a
// browser answers (the logic is bliss_smoke --docview):
//   1. the project's layout reaches the engine through the published index;
//   2. a spread open: the paper is drawn (warm paper across the page), ink inside BOTH text rects
//      and none in the gutter, the HUD's title label not drawn; the ink multiplies;
//   3. a turn draws different text in the left page;
//   4. the built-in scroll: the wheel over its window scrolls it;
//   5. closed: the HUD is drawn again.
// Every wait is on a condition, never a clock. Pointer lock: the shared stub (tests/chromium_path.js)
// and ?nolock=1.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

sweepScratch();
const scratch = cloneProject('sample', 'docview');
process.on('exit', () => scratch.cleanup());
const rdir = path.join(scratch.dir, 'assets', 'docview');
fs.mkdirSync(rdir, { recursive: true });
// the layout's rects in its image's pixels (the placeholder spread is 1600 x 1000, its pages
// 66..800 and 800..1534 across, 46..948 down)
const LAYOUT = {
  kind: 'spread', image: '@paper_spread', size: [1600, 1000],
  pages: [[150, 130, 560, 740], [890, 130, 560, 740]],
  text: { size: 24, ink: '#2b1c0e', line_height: 1.4, align: 'justify', indent: 20, drop_cap: 3, multiply: true },
};
fs.writeFileSync(path.join(rdir, 'testdoc.json'), JSON.stringify(LAYOUT, null, 2) + '\n');
// ...the project's own forms and fonts for its sidecars (project.json "docview"; REAL backgrounds bring theirs:
// DOCVIEW_CFG, a project.json)
const pjPath = path.join(scratch.dir, 'project.json');
const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
pj.docview = process.env.DOCVIEW_CFG ? JSON.parse(fs.readFileSync(process.env.DOCVIEW_CFG, 'utf8')).docview
  : { forms: { pocket: 0.88 }, fonts: { plain: 'Georgia, serif' } };
const POCKET = process.env.DOCVIEW_CFG ? { form: 'sized', scale: 0.88 } : { form: 'Pocket' };
fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
// ...and a background with a SIDECAR: a PNG sprite and
// <background>.docview.json beside it, rects normalised to the image
const zlib = require('zlib');
function solidPng(w, h, [r, g, b]) {
  const raw = Buffer.alloc((w * 3 + 1) * h);
  for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) { const o = y * (w * 3 + 1) + 1 + x * 3; raw[o] = r; raw[o + 1] = g; raw[o + 2] = b; }
  const chunk = (type, data) => {
    const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
    const td = Buffer.concat([Buffer.from(type), data]);
    const crc = Buffer.alloc(4); crc.writeUInt32BE(zlib.crc32(td) >>> 0);
    return Buffer.concat([len, td, crc]);
  };
  const ihdr = Buffer.alloc(13); ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4); ihdr[8] = 8; ihdr[9] = 2;
  return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', ihdr), chunk('IDAT', zlib.deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]);
}
// an RGBA PNG, each pixel from fn(x, y) -> [r, g, b, a]
function png(w, h, fn) {
  const raw = Buffer.alloc((w * 4 + 1) * h);
  for (let y = 0; y < h; y++) for (let x = 0; x < w; x++) { const o = y * (w * 4 + 1) + 1 + x * 4, p = fn(x, y); raw[o] = p[0]; raw[o + 1] = p[1]; raw[o + 2] = p[2]; raw[o + 3] = p[3]; }
  const chunk = (type, data) => {
    const len = Buffer.alloc(4); len.writeUInt32BE(data.length);
    const td = Buffer.concat([Buffer.from(type), data]);
    const crc = Buffer.alloc(4); crc.writeUInt32BE(zlib.crc32(td) >>> 0);
    return Buffer.concat([len, td, crc]);
  };
  const ihdr = Buffer.alloc(13); ihdr.writeUInt32BE(w, 0); ihdr.writeUInt32BE(h, 4); ihdr[8] = 8; ihdr[9] = 6;
  return Buffer.concat([Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]), chunk('IHDR', ihdr), chunk('IDAT', zlib.deflateSync(raw)), chunk('IEND', Buffer.alloc(0))]);
}
const sdir = path.join(scratch.dir, 'assets', 'sprites');
fs.mkdirSync(sdir, { recursive: true });
fs.writeFileSync(path.join(sdir, 'sidespread.png'), solidPng(1200, 800, [232, 214, 176]));
const ART = { kind: 'spread', rects: [[0.08, 0.12, 0.46, 0.88], [0.54, 0.12, 0.92, 0.88]], scroll: false, ink: '#2A211B', font: 'plain' };
fs.writeFileSync(path.join(sdir, 'sidespread.docview.json'), JSON.stringify(ART) + '\n');
// A HELD CUT-OUT: the document on transparent ground (an inset paper rectangle in
// a 900 x 600 PNG, alpha 0 round it), its sidecar with no "fit" (held is the default), a form of the project's
const HELD_W = 900, HELD_H = 600;
fs.writeFileSync(path.join(sdir, 'helddoc.png'), png(HELD_W, HELD_H, (x, y) => {
  const inside = x >= 30 && x < HELD_W - 30 && y >= 20 && y < HELD_H - 20;
  return inside ? [226, 213, 180, 255] : [0, 0, 0, 0];
}));
const HELD = { kind: 'spread', rects: [[0.09, 0.1, 0.46, 0.86], [0.54, 0.1, 0.91, 0.86]], scroll: false, ink: '#2A211B', font: 'plain', ...POCKET };
fs.writeFileSync(path.join(sdir, 'helddoc.docview.json'), JSON.stringify(HELD) + '\n');
// REAL BACKGROUNDS, when DOCVIEW_ART names a folder of <name>.png + <name>.docview.json: copied into the scratch project, each opened at three screen
// shapes (DOCVIEW_SHOTS: a screenshot of each)
const ART_DIR = process.env.DOCVIEW_ART || '';
const REAL = ART_DIR ? fs.readdirSync(ART_DIR).filter(f => f.endsWith('.docview.json')).map(f => f.slice(0, -'.docview.json'.length))
  .filter(n => fs.existsSync(path.join(ART_DIR, n + '.png'))) : [];
for (const n of REAL) for (const ext of ['.png', '.docview.json']) fs.copyFileSync(path.join(ART_DIR, n + ext), path.join(sdir, n + ext));

(async () => {
  const ok = m => console.log('  ok — ' + m);
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const fail = async m => { console.error('FAIL: ' + m); await browser.close().catch(() => {}); process.exit(1); };
  const ctx = await browser.newContext({ viewport: { width: 1280, height: 800 }, deviceScaleFactor: 1 });
  await login(ctx.request);
  const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: scratch.name } });
  if (!pub.ok()) await fail('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300));
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push(e.message));
  const until = async (fn, arg, what, timeout = 20000) => {
    try { await page.waitForFunction(fn, arg, { timeout, polling: 40 }); }
    catch (e) { await fail(`${what}: ${e.message.split('\n')[0]}`); }
  };
  await page.goto(BASE + '/game.html?nolock=1');
  await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame && typeof Module !== 'undefined' &&
    Module._bliss_current_tick() > 2 && Module._bliss_ui_draw_count() > 0, null, { timeout: 60000 });
  await page.evaluate(() => {
    // the title label of the sample's HUD, by its text
    window.__drawn = text => {
      const S = Module._bliss_ui_draw_stride(), F = Module.HEAPF32, p = Module._bliss_ui_draw_list() >> 2, n = Module._bliss_ui_draw_count();
      for (let i = 0; i < n; i++) if (UTF8ToString(Module._bliss_ui_text(F[p + i * S + 22])) === text) return true;
      return false;
    };
    window.__node = k => Module._bliss_docview_node(k);
    // a node's rect (CSS px) and the overlay's pixels in it: { paper, ink, n }
    window.__scan = (node, inset = 0) => {
      const c = document.getElementById('overlay'), g = c.getContext('2d'), d = c.width / c.clientWidth;
      const r = [0, 1, 2, 3].map(k => Module._bliss_ui_rect(node, k));
      const X0 = Math.round((r[0] + inset) * d), Y0 = Math.round((r[1] + inset) * d), X1 = Math.round((r[0] + r[2] - inset) * d), Y1 = Math.round((r[1] + r[3] - inset) * d);
      const px = g.getImageData(X0, Y0, X1 - X0, Y1 - Y0).data;
      let paper = 0, ink = 0, h = 2166136261;
      for (let i = 0; i < px.length; i += 4) {
        const R = px[i], G = px[i + 1], B = px[i + 2], A = px[i + 3];
        if (A > 200 && R > 180 && G > 150 && B > 100 && R > B + 25) paper++;
        if (A > 200 && R < 110 && G < 90 && B < 70) ink++;
        if ((i & 63) === 0) h = Math.imul(h ^ (R + G * 3 + B * 7), 16777619);
      }
      return { paper, ink, n: px.length / 4, hash: h >>> 0 };
    };
  });
  if (!(await page.evaluate(() => __drawn('Courtyard')))) await fail('the sample\'s HUD title is not drawn before the view opens');

  // ---- 1 and 2: the project's spread ----
  let text = '';
  for (let p = 0; p < 30; p++) text += `<i>Leaf ${p + 1}.</i> The surveyor of the northern line measured every mile twice, once on foot and once again by the chain in the spring, and wrote both into the record in a hand that grew smaller as the years went on.\n\n`;
  const opened = await page.evaluate(t => Module.ccall('bliss_docview_open', 'number', ['string', 'string', 'number'], ['testdoc', t, 0]), text);
  if (!opened) await fail('the project\'s layout "testdoc" did not open (not defined from the index?)');
  await until(() => __scan(__node(2)).paper > 20000 && __scan(__node(4), 6).ink > 300 && __scan(__node(5), 6).ink > 300, null, 'the page and ink on both pages drawn');
  const L0 = await page.evaluate(() => __scan(__node(4), 6)), R0 = await page.evaluate(() => __scan(__node(5), 6));
  const gutter = await page.evaluate(() => {
    const c = document.getElementById('overlay'), g = c.getContext('2d'), d = c.width / c.clientWidth;
    const r = [0, 1, 2, 3].map(k => Module._bliss_ui_rect(__node(2), k));
    const x = Math.round((r[0] + r[2] / 2) * d), y0 = Math.round((r[1] + r[3] * 0.2) * d), y1 = Math.round((r[1] + r[3] * 0.8) * d);
    const px = g.getImageData(x - 3, y0, 6, y1 - y0).data;
    let ink = 0;
    for (let i = 0; i < px.length; i += 4) if (px[i] < 70 && px[i + 1] < 50 && px[i + 2] < 40) ink++;
    return ink;
  });
  if (process.env.DOCVIEW_SHOTS) await page.screenshot({ path: path.join(process.env.DOCVIEW_SHOTS, 'docview-spread.png') });
  if (gutter > 40) await fail(`ink in the gutter (${gutter} px): text drawn across the spine`);
  if (await page.evaluate(() => __drawn('Courtyard'))) await fail('the HUD title is drawn while the view is open');
  if (!(await page.evaluate(() => Module._bliss_ui_rich_blend(__node(4)) === 1))) await fail('the ink does not multiply');
  const pages = await page.evaluate(() => Module._bliss_docview_page_count());
  ok(`the project's spread (from the published index) open: paper, ink on the left (${L0.ink} px) and right (${R0.ink} px) pages, a clean gutter, the HUD hidden, ${pages} pages, ink multiplying`);

  // ---- 3: a turn ----
  await page.evaluate(() => Module._bliss_docview_turn(1));
  await until(h => __scan(__node(4), 6).hash !== h && Module._bliss_docview_page() === 2, L0.hash, 'a turn redrawing the left page');
  ok('a turn shows the next spread (pages 2 and 3)');
  await page.evaluate(() => Module._bliss_docview_close());

  // ---- 3b: a background with a sidecar, read from its sidecar ----
  if (!(await page.evaluate(t => Module.ccall('bliss_docview_open', 'number', ['string', 'string', 'number'], ['sidespread', t, 0]), text)))
    await fail('the sidecar sidespread.docview.json did not become a layout');
  await until(() => __scan(__node(2)).paper > 20000 && __scan(__node(4), 6).ink > 300 && __scan(__node(5), 6).ink > 300, null, 'the background and ink on both pages');
  const where = await page.evaluate(() => {
    const r = n => [0, 1, 2, 3].map(k => Module._bliss_ui_rect(n, k));
    const bg = r(__node(2)), L = r(__node(4)), R = r(__node(5));
    return { bg, L, R };
  });
  const near = (a, b) => Math.abs(a - b) <= 1.5;
  const { bg, L, R } = where;
  if (!near(bg[2] / bg[3], 1.5) || !near(L[0], bg[0] + 0.08 * bg[2]) || !near(L[1], bg[1] + 0.12 * bg[3]) ||
      !near(L[2], 0.38 * bg[2]) || !near(R[0], bg[0] + 0.54 * bg[2]) || !near(R[3], 0.76 * bg[3]))
    await fail('the normalised rects did not land on its image: ' + JSON.stringify(where));
  ok('a background with a sidecar (<name>.docview.json beside <name>.png): its image at its own aspect, the text in its normalised rects, ink on both pages');
  await page.evaluate(() => Module._bliss_docview_close());

  // ---- 3d: HELD (design ruling, 2026-11-30): the cut-out over the running world, at 0.8 x its form's 0.88 of the
  // screen's height, a little low, the world only dimmed and blurred, breathing; reduced motion stills it ----
  {
    if (!(await page.evaluate(t => Module.ccall('bliss_docview_open', 'number', ['string', 'string', 'number'], ['helddoc', t, 0]), text)))
      await fail('the held cut-out helddoc did not open');
    await until(() => __scan(__node(4), 6).ink > 200 && __scan(__node(5), 6).ink > 200, null, 'the held document drawn with ink on both pages');
    await page.evaluate(() => { window.__place = () => { const p = Module._bliss_docview_scratch(); Module._bliss_docview_placement(p);
      return Array.from(Module.HEAPF32.subarray(p >> 2, (p >> 2) + 9)); }; });
    const place = () => page.evaluate(() => __place());
    const H = 800, W = 1280, want = 0.8 * 0.88 * H;
    // placed on the next frame the page runs (the PNG's own pixels are the image: 900 x 600)
    await until(want => Math.abs(__place()[4] - want) <= 1.5, want, `the held document placed at ${want} px high`);
    const P = await place();
    if (P[0] !== 1) await fail('helddoc is not held');
    if (Math.abs(P[3] / P[4] - HELD_W / HELD_H) > 0.01) await fail(`held: ${P[3]} x ${P[4]}, not at ${HELD_W}:${HELD_H}`);
    const cy = P[2] + P[4] / 2;
    if (Math.abs(P[1] + P[3] / 2 - W / 2) > 6 || Math.abs(cy - (H / 2 + 0.04 * H)) > 0.02 * H) await fail(`held: not centred a little low (${JSON.stringify(P)})`);
    // the world shows round the document: the overlay outside it is only a little dark, inside the paper is opaque
    // (once the cut-out's image has loaded)
    await until(P => { const c = document.getElementById('overlay'), d = c.width / c.clientWidth;
      return c.getContext('2d').getImageData(Math.round((P[1] + P[3] * 0.25) * d), Math.round((P[2] + P[4] * 0.5) * d), 1, 1).data[3] > 250; }, P, 'the cut-out drawn');
    const ov = await page.evaluate(P => {
      const c = document.getElementById('overlay'), g = c.getContext('2d'), d = c.width / c.clientWidth;
      const a = (x, y) => g.getImageData(Math.round(x * d), Math.round(y * d), 1, 1).data[3];
      return { corner: a(10, 10), side: a(Math.max(2, P[1] - 20), P[2] + P[4] / 2), paper: a(P[1] + P[3] * 0.25, P[2] + P[4] * 0.5),
               blur: getComputedStyle(glcanvas).filter };
    }, P);
    if (ov.corner > 0.3 * 255 || ov.side > 0.3 * 255) await fail('held: the world behind is covered, not dimmed: ' + JSON.stringify(ov));
    if (ov.paper < 250) await fail('held: the document is not opaque over the world: ' + JSON.stringify(ov));
    if (!/blur\(/.test(ov.blur)) await fail('held: the world behind is not blurred (' + ov.blur + ')');
    if (process.env.DOCVIEW_SHOTS) await page.screenshot({ path: path.join(process.env.DOCVIEW_SHOTS, 'docview-held.png') });
    // breathing (the document moves frame to frame), then still under reduced motion (over 40 frames)
    const y0 = P[2];
    await until(y0 => Math.abs(__place()[2] - y0) > 1, y0, 'the held document breathing');
    const hi = Math.abs((await place())[2] - y0), lo = 0;
    await page.evaluate(() => Module._bliss_a11y_set(-1, 1, -1, -1));
    const frames = n => page.evaluate(n => new Promise(r => { const f = k => k ? requestAnimationFrame(() => f(k - 1)) : r(); f(n); }), n);
    await frames(3);
    const s0 = await place();
    await frames(40);
    const s1 = await place();
    await page.evaluate(() => Module._bliss_a11y_set(-1, 0, -1, -1));
    if (Math.abs(s1[2] - s0[2]) > 0.01 || Math.abs(s1[1] - s0[1]) > 0.01) await fail('held: reduced motion did not still the document');
    if (Math.abs(s1[2] + s1[4] / 2 - (H / 2 + 0.04 * H)) > 1) await fail('held: stilled, the document is not at its rest (centre ' + (s1[2] + s1[4] / 2) + ')');
    // the hands' grips at the document's left and right edges
    if (!(P[5] < P[1] + 0.05 * P[3] && P[7] > P[1] + 0.95 * P[3] && P[6] > P[2] && P[6] < P[2] + P[4])) await fail('held: the grips ' + JSON.stringify(P));
    await page.evaluate(() => Module._bliss_docview_close());
    await until(() => getComputedStyle(glcanvas).filter === 'none' || getComputedStyle(glcanvas).filter === '', null, 'the world unblurred after closing');
    ok(`held: the cut-out over the running world at ${(P[4] / H).toFixed(3)} of the screen's height (0.8 x its form's 0.88), a little low, ` +
       `the world dimmed (overlay alpha ${ov.corner}/255) and blurred, breathing ${(hi - lo).toFixed(1)} px, still under reduced motion, its grips at its edges`);
  }

  // ---- 3c: real backgrounds at 16:10, 21:9 and 4:3: the text on screen and on its page ----
  for (const name of REAL) {
    if (!(await page.evaluate(([n, t]) => Module.ccall('bliss_docview_open', 'number', ['string', 'string', 'number'], [n, t, 0]), [name, text])))
      await fail(`the ${name} did not open`);
    const side = JSON.parse(fs.readFileSync(path.join(ART_DIR, name + '.docview.json'), 'utf8'));
    for (const [w, h] of [[1280, 800], [1680, 720], [1024, 768]]) {
      await page.setViewportSize({ width: w, height: h });
      await until(([w, h]) => innerWidth === w && innerHeight === h && __scan(__node(4), 4).ink > 100, [w, h], `${name} drawn at ${w}x${h}`);
      await page.evaluate(() => new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r))));
      const g = await page.evaluate(() => {
        const r = n => n >= 0 ? [0, 1, 2, 3].map(k => Module._bliss_ui_rect(n, k)) : null;
        return { bg: r(__node(2)), view: r(__node(3)), a: r(__node(4)), b: Module._bliss_docview_page_count() && __node(5) >= 0 && Module._bliss_ui_get(__node(5), 0) > 0.5 ? r(__node(5)) : null,
                 scroll: Module._bliss_docview_node(3) >= 0 };
      });
      const boxes = (g.scroll ? [g.view] : [g.a, g.b]).filter(Boolean);
      for (const r of boxes)
        if (r[0] < -0.5 || r[1] < -0.5 || r[0] + r[2] > w + 0.5 || r[1] + r[3] > h + 0.5) await fail(`${name} at ${w}x${h}: a text rect left the screen ${JSON.stringify(r)}`);
      const want = side.rects[0];
      const first = g.scroll ? g.view : g.a;
      if ((side.fit || 'held') === 'held') {                          // held: hold x the form's scale of the height, or 96% of the width
        const form = pj.docview.forms || {}, f = side.form || name.split('_').pop();
        const hh = Math.min(0.8 * (+side.scale || form[f] || 1) * h, 0.96 * w * g.bg[3] / g.bg[2]);
        if (Math.abs(g.bg[3] - hh) > 1.5) await fail(`${name} at ${w}x${h}: held ${g.bg[3].toFixed(1)} px high, wanted ${hh.toFixed(1)}`);
      }
      if (Math.abs(first[0] - (g.bg[0] + want[0] * g.bg[2])) > 1.5 || Math.abs(first[2] - (want[2] - want[0]) * g.bg[2]) > 1.5)
        await fail(`${name} at ${w}x${h}: the text is not where the sidecar puts it on the image`);
      if (process.env.DOCVIEW_SHOTS) await page.screenshot({ path: path.join(process.env.DOCVIEW_SHOTS, `docview-${name}-${w}x${h}.png`) });
    }
    await page.evaluate(() => Module._bliss_docview_close());
    await page.setViewportSize({ width: 1280, height: 800 });
    ok(`the ${name} (${side.kind}): its text on screen and on its page at 16:10, 21:9 and 4:3`);
  }

  // ---- 4: the built-in scroll ----
  await page.evaluate(t => Module.ccall('bliss_docview_open', 'number', ['string', 'string', 'number'], ['scroll', t, 0]), text);
  await until(() => __scan(__node(4), 0).ink > 200 && Module._bliss_docview_page() === 0, null, 'the scroll drawn, at its top');
  const vr = await page.evaluate(() => { const r = [0, 1, 2, 3].map(k => Module._bliss_ui_rect(__node(3), k)); const c = canvas.getBoundingClientRect(); return [c.left + r[0] + r[2] / 2, c.top + r[1] + r[3] / 2]; });
  await page.mouse.move(vr[0], vr[1]);
  await page.mouse.wheel(0, 120);
  await until(() => Module._bliss_docview_page() > 0, null, 'the wheel scrolling the scroll');
  if (process.env.DOCVIEW_SHOTS) await page.screenshot({ path: path.join(process.env.DOCVIEW_SHOTS, 'docview-scroll.png') });
  ok('the built-in scroll: drawn, and the wheel over its window scrolls it');

  // ---- 5: closed ----
  await page.evaluate(() => Module._bliss_docview_close());
  await until(() => __drawn('Courtyard') && !Module._bliss_docview_is_open(), null, 'the HUD back after closing');
  ok('closed: the HUD is drawn again');
  if (errors.length) await fail('page errors: ' + errors.join(' | '));
  console.log('E2E DOCVIEW: ALL PASS');
  await browser.close();
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + e.message); process.exit(1); });
