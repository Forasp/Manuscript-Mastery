// E2E: RICH, PAGINATED TEXT authored in the editor, saved, and read in the game.
//
// The layout itself is bliss_tests' (test_rich_* — markup, lines, justify, drop caps, pages,
// widows/orphans, the UiRichText node). What only a browser can answer:
//   1. the editor authors a rich node through the op protocol (ui.add type "rich") and its
//      inspector edits the markup in a TEXTAREA — multi-line text, the whole point;
//   2. the layout measures with THIS page's fonts (Module.blissMeasureText is called) and draws
//      the current page onto the UI canvas (pixels appear inside the node's rect);
//   3. the page turns (the `page` field) and the fragments shown change;
//   4. File ▸ Save to Project keeps the paragraph breaks (newlines survive the .bscene: an XML
//      attribute's literal newline is folded to a space by a parser, so they are written as
//      &#10;) and a reload lays the same pages out again;
//   5. shell/game.html, from the published scene, paginates the same text the same way.
// Every wait is on a condition, never on a clock.
'use strict';
const { chromium } = require('playwright');
const { BASE, shotPath } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { projectOpened } = require('./lib/open_project.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

sweepScratch();
const scratch = cloneProject('sample', 'rich');
process.on('exit', () => scratch.cleanup());
const PROJECT = scratch.name;
const SCENE = 'courtyard.bscene';

const PARA = 'The archive keeps what the river brings down: ledgers swollen with water, letters '
  + 'folded into boats, a psalter whose clasp has rusted shut. Each one is dried on the long '
  + 'tables, catalogued by hand, and shelved where its kind is kept.';
const MARKUP = `<p drop=3 dropcolor=#8b1a1a align=justify>${PARA}</p>\n\n`
  + `<b>Bold words</b>, <i>italic words</i> and <size=22>larger ones</size> share a line.\n\n`
  + Array.from({ length: 6 }, (_, i) => `Paragraph ${i + 1}. ${PARA}`).join('\n\n')
  + '<pagebreak>The last page begins here.';

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage({ viewport: { width: 1500, height: 900 } });
  const errors = [];
  const watch = p => {
    p.on('pageerror', e => errors.push('pageerror: ' + e.message));
    p.on('console', m => { if (m.type() === 'error') errors.push('console: ' + m.text()); });
  };
  watch(page);
  let cur = page;
  const fail = async msg => {
    console.error('FAIL: ' + msg);
    try { await cur.screenshot({ path: shotPath('rich-text-FAIL.png') }); } catch (e) { /**/ }
    try { await browser.close(); } catch (e) { /**/ }
    process.exit(1);
  };
  const ok = msg => console.log('  ok — ' + msg);
  const until = async (p, fn, arg, what, timeout = 20000, why = null) => {
    try { await p.waitForFunction(fn, arg, { timeout }); }
    catch (e) { await fail('timed out waiting for ' + what + (why ? ': ' + JSON.stringify(await why().catch(x => String(x))) : '')); }
  };
  // the rich node and what it shows, read from the engine
  const state = p => p.evaluate(() => {
    let node = -1;
    for (let i = 0; i < Module._bliss_ui_count(); i++)
      if (Module._bliss_ui_type(Module._bliss_ui_at(i)) === 6) { node = Module._bliss_ui_at(i); break; }
    if (node < 0) return null;
    const n = Module._bliss_ui_rich_frag_count(node), FS = Module._bliss_ui_rich_frag_stride();
    const fp = Module._bliss_ui_rich_frags(node) >> 2, F = Module.HEAPF32;
    const frags = [];
    for (let i = 0; i < n; i++) frags.push({ x: F[fp + i * FS], y: F[fp + i * FS + 1], style: F[fp + i * FS + 3],
                                             start: F[fp + i * FS + 4], flags: F[fp + i * FS + 6] });
    const SS = Module._bliss_ui_rich_style_stride(), sp = Module._bliss_ui_rich_styles(node) >> 2;
    const styles = Array.from({ length: Module._bliss_ui_rich_style_count(node) },
                              (_, i) => ({ size: F[sp + i * SS + 1], weight: F[sp + i * SS + 2], italic: F[sp + i * SS + 3] }));
    return { node, pages: Module._bliss_ui_rich_page_count(node), page: Module._bliss_ui_rich_page(node),
             frags, styles, text: UTF8ToString(Module._bliss_ui_text(node)),
             start1: Module._bliss_ui_rich_page_start(node, 1), measured: window.__measured || 0 };
  });
  // count what the layout asks the page to measure
  const countMeasures = p => p.evaluate(() => {
    const m = Module.blissMeasureText;
    window.__measured = 0;
    Module.blissMeasureText = (...a) => { window.__measured++; return m(...a); };
  });

  await login(page.context().request);
  const api = page.context().request;
  await page.goto(BASE + '/editor.html');
  await page.waitForSelector(`[data-open="${PROJECT}"]`, { timeout: 20000 });
  await page.click(`[data-open="${PROJECT}"]`);
  await projectOpened(page, 'Courtyard');
  await countMeasures(page);

  // ---- 1. author a rich node through the op protocol -------------------------------
  await page.evaluate(markup => {
    const c = editOps('Add Canvas', [{ op: 'ui.add', type: 'canvas' }], 'all');
    const r = editOps('Add Rich Text', [{ op: 'ui.add', type: 'rich', parent: c[0].id, text: markup,
      fields: { anchor_min_x: 0.5, anchor_max_x: 0.5, anchor_min_y: 0.5, anchor_max_y: 0.5,
                offset_l: -210, offset_r: -210, offset_t: -150, offset_b: -150, rich_size: 16 } }], 'all');
    Module._bliss_select_single(r[0].id); pollSelection(true);
  }, MARKUP);
  await until(page, () => { for (let i = 0; i < Module._bliss_ui_count(); i++) { const n = Module._bliss_ui_at(i);
    if (Module._bliss_ui_type(n) === 6) return Module._bliss_ui_rich_page_count(n) > 2; } return false; }, null, 'the rich node paginating');
  let S = await state(page);
  if (S.text !== MARKUP) await fail('the node does not hold the whole markup (' + S.text.length + ' of ' + MARKUP.length + ' bytes)');
  if (!S.measured) await fail('the layout never asked the page to measure (Module.blissMeasureText)');
  if (!(S.frags[0].flags & 1)) await fail('page 1 does not open with a drop cap: ' + JSON.stringify(S.frags[0]));
  const big = S.styles[S.frags[0].style];
  if (!big || big.size < 40) await fail('the drop cap is not large: ' + JSON.stringify(big));
  ok(`editor: a ${MARKUP.length}-byte rich node lays out in ${S.pages} pages, measured by the page ` +
     `(${S.measured} widths), opening on a drop cap`);
  if (!S.styles.some(s => s.weight === 700) || !S.styles.some(s => s.italic) || !S.styles.some(s => s.size === 22))
    await fail('bold / italic / size spans did not resolve: ' + JSON.stringify(S.styles));
  ok('inline markup: bold, italic and sized spans resolve to their styles');

  // ---- 2. it is DRAWN: pixels inside the node's rect on the UI canvas
  const inked = async p => p.evaluate(node => {
    const cv = document.getElementById('viewport') || document.querySelector('canvas');
    const r = [0, 1, 2, 3].map(k => Module._bliss_ui_rect(node, k) * devicePixelRatio);
    const img = cv.getContext('2d').getImageData(r[0] | 0, r[1] | 0, Math.max(1, r[2] | 0), Math.max(1, r[3] | 0)).data;
    let n = 0;
    for (let i = 3; i < img.length; i += 4) if (img[i] > 0) n++;
    return n;
  }, S.node);
  await until(page, node => { const cv = document.getElementById('viewport');
    const r = [0, 1, 2, 3].map(k => Module._bliss_ui_rect(node, k) * devicePixelRatio);
    const d = cv.getContext('2d').getImageData(r[0] | 0, r[1] | 0, Math.max(1, r[2] | 0), Math.max(1, r[3] | 0)).data;
    for (let i = 3; i < d.length; i += 4) if (d[i] > 0) return true; return false; }, S.node, 'ink in the node');
  const ink0 = await inked(page);
  ok(`editor: the page is drawn (${ink0} inked pixels in the node's rect)`);

  // ---- 3. the inspector edits markup in a TEXTAREA, and the page field turns it
  const tag = await page.evaluate(() => { const t = document.getElementById('ui-text'); return t && t.tagName; });
  if (tag !== 'TEXTAREA') await fail('the rich node\'s text is not a textarea in the inspector: ' + tag);
  await page.evaluate(() => {
    const inp = document.querySelector('[data-uif]');
    void inp;
  });
  const pageField = await page.evaluate(() => {
    const schema = JSON.parse(UTF8ToString(Module._bliss_ui_schema_json())).fields;
    return schema.find(f => f.name === 'page').id;
  });
  const first0 = S.frags[1].start;
  await page.fill(`[data-uif="${pageField}"]`, '1');
  await page.dispatchEvent(`[data-uif="${pageField}"]`, 'change');
  await until(page, n => Module._bliss_ui_rich_page(n) === 1, S.node, 'page 2 after the inspector edit');
  S = await state(page);
  if (!(S.frags.length && S.frags[0].start > first0 && !(S.frags[0].flags & 1)))
    await fail('page 2 shows the same fragments: ' + JSON.stringify(S.frags.slice(0, 2)));
  ok('the inspector\'s page field turns the page (page 2 starts further into the text, no drop cap)');
  // an edit through the textarea re-lays out
  await page.fill('#ui-text', 'Short.\n\nNow two paragraphs.');
  await page.locator('#ui-text').blur();          // a textarea commits on blur, like any field
  await until(page, n => Module._bliss_ui_rich_page_count(n) === 1, S.node, 'the shorter text in one page');
  ok('editing the textarea re-lays the node out (two paragraphs, one page)');
  // ---- 3b. an INLINE ICON (<icon=NAME scale=>): its own fragment, flagged 4, named by its start byte, and DRAWN. The ink is
  //      counted inside the icon's own square only (the node's whole rect also holds the editor's gizmos and selection,
  //      which move between frames), against the same layout with a sprite that does not exist (its box kept, nothing
  //      drawn): the shared 'circle' is a thin ring, so a few hundred pixels at most
  const iconWhy = () => page.evaluate(n => {
    const nf = Module._bliss_ui_rich_frag_count(n), FS = Module._bliss_ui_rich_frag_stride(), fp = Module._bliss_ui_rich_frags(n) >> 2, F = Module.HEAPF32;
    const frags = [];
    for (let i = 0; i < nf; i++) {
      const o = fp + i * FS, fl = F[o + 6] | 0, st = F[o + 4] | 0;
      frags.push({ flags: fl, start: st, len: F[o + 5] | 0, icon: fl & 4 ? UTF8ToString(Module._bliss_ui_rich_icon_name(n, st)) : undefined });
    }
    return { markup: UTF8ToString(Module._bliss_ui_text(n)), plain: UTF8ToString(Module._bliss_ui_rich_plain(n)).replace(/￼/g, '[OBJ]'),
             rev: Module._bliss_ui_rich_rev(n), page: Module._bliss_ui_rich_page(n), pages: Module._bliss_ui_rich_page_count(n), frags };
  }, S.node);
  const setText = m => page.evaluate(([n, mk]) => editOps('Set UI Text', [{ op: 'ui.set', id: n, text: mk }]), [S.node, m]);
  const iconFrag = () => page.evaluate(n => {
    const nf = Module._bliss_ui_rich_frag_count(n), FS = Module._bliss_ui_rich_frag_stride(), fp = Module._bliss_ui_rich_frags(n) >> 2, F = Module.HEAPF32;
    for (let i = 0; i < nf; i++) {
      const o = fp + i * FS;
      if ((F[o + 6] | 0) & 4) return { x: F[o], y: F[o + 1], w: F[o + 2], start: F[o + 4] | 0,
                                       name: UTF8ToString(Module._bliss_ui_rich_icon_name(n, F[o + 4] | 0)),
                                       tint: Module._bliss_ui_rich_icon_tint(n, F[o + 4] | 0) };
    }
    return null;
  }, S.node);
  const boxInk = fr => page.evaluate(([n, f]) => {
    const cv = document.getElementById('viewport') || document.querySelector('canvas');
    const d = devicePixelRatio, sc = Module._bliss_ui_rich_scale(n);
    const rx = Module._bliss_ui_rect(n, 0) * d, ry = Module._bliss_ui_rect(n, 1) * d;
    const z = f.w * sc * d, x0 = rx + f.x * sc * d, y0 = ry + f.y * sc * d - z * 0.8;
    const px = cv.getContext('2d').getImageData(x0 | 0, y0 | 0, Math.max(1, Math.ceil(z)), Math.max(1, Math.ceil(z))).data;
    let k = 0; for (let i = 3; i < px.length; i += 4) if (px[i] > 0) k++;
    return k;
  }, [S.node, fr]);
  await setText('Before <icon=no_such_sprite_e2e scale=2> after');
  await until(page, n => UTF8ToString(Module._bliss_ui_rich_plain(n)).includes('￼'), S.node, 'the missing icon in the plain text', 20000, iconWhy);
  const missing = await iconFrag();
  if (!missing || missing.name !== 'no_such_sprite_e2e') await fail('the missing-sprite icon is not a fragment of its own: ' + JSON.stringify(missing));
  await page.waitForTimeout(400);
  const inkMissing = await boxInk(missing);
  await setText('Before <icon=circle scale=2> after');
  await until(page, n => { const nf = Module._bliss_ui_rich_frag_count(n), FS = Module._bliss_ui_rich_frag_stride(), fp = Module._bliss_ui_rich_frags(n) >> 2;
    for (let i = 0; i < nf; i++) if ((Module.HEAPF32[fp + i * FS + 6] | 0) & 4)
      return UTF8ToString(Module._bliss_ui_rich_icon_name(n, Module.HEAPF32[fp + i * FS + 4] | 0)) === 'circle';
    return false; }, S.node, 'the circle icon', 20000, iconWhy);
  const icon = await iconFrag();
  if (!icon || icon.name !== 'circle' || !icon.tint || !(icon.w > 20)) await fail('the inline icon is not a fragment of its own: ' + JSON.stringify(icon));
  if (Math.abs(icon.x - missing.x) > 0.01 || Math.abs(icon.w - missing.w) > 0.01)
    await fail('a missing sprite did not keep the same box: ' + JSON.stringify({ icon, missing }));
  let inkIcon = 0;
  for (let k = 0; k < 30 && inkIcon <= inkMissing + 40; k++) { await page.waitForTimeout(100); inkIcon = await boxInk(icon); }
  if (inkIcon <= inkMissing + 40) await fail(`the inline icon is not drawn: ${inkIcon} inked pixels in its square, ${inkMissing} with a missing sprite`);
  ok(`an inline icon: <icon=circle scale=2> is its own fragment (${icon.w.toFixed(1)} px square), drawn (${inkIcon} inked pixels in its square, ${inkMissing} for a missing sprite, whose box is kept)`);
  // put the long markup back, through the same op an undo would use
  await page.evaluate(([n, m]) => editOps('Set UI Text', [{ op: 'ui.set', id: n, text: m }]), [S.node, MARKUP]);
  await until(page, n => Module._bliss_ui_rich_page_count(n) > 2, S.node, 'the long text back');
  const pagesEditor = (await state(page)).pages;

  // ---- 4. Save to Project keeps the paragraph breaks; a reload lays the same pages out
  await page.click('#m-file > button');
  await page.click('#mi-srvsave');
  const sceneUrl = `${BASE}/api/scenes/${SCENE}?project=${PROJECT}`;
  let xml = '';
  for (let k = 0; k < 200 && !xml.includes('UiRichText'); k++) xml = await (await api.get(sceneUrl)).text();
  if (!xml.includes('UiRichText')) await fail('the saved scene has no UiRichText');
  if (!xml.includes('&#10;&#10;')) await fail('the saved markup lost its paragraph breaks (no &#10; in the .bscene)');
  ok('File ▸ Save to Project writes the markup with its newlines as &#10;');
  await page.reload();
  await page.waitForSelector(`[data-open="${PROJECT}"]`, { timeout: 20000 });
  await page.click(`[data-open="${PROJECT}"]`);
  await projectOpened(page, 'Courtyard');
  await until(page, () => { for (let i = 0; i < Module._bliss_ui_count(); i++) { const n = Module._bliss_ui_at(i);
    if (Module._bliss_ui_type(n) === 6) return Module._bliss_ui_rich_page_count(n) > 2; } return false; }, null, 'the rich node after a reload',
    20000, () => page.evaluate(() => {
      const out = [];
      for (let e = 0; e < Module._bliss_high_index(); e++) if (Module._bliss_object_alive(e) && Module._bliss_ui_type(e) >= 0)
        out.push([e, Module._bliss_ui_type(e), UTF8ToString(Module._bliss_object_name(e)), Module._bliss_ui_type(e) === 6 ?
                  [Module._bliss_ui_rich_page_count(e), [0, 1, 2, 3].map(k => Module._bliss_ui_rect(e, k)), UTF8ToString(Module._bliss_ui_text(e)).length] : 0]);
      return { solved: Module._bliss_ui_count(), nodes: out };
    }));
  S = await state(page);
  if (S.text !== MARKUP) await fail('the reloaded markup differs (newlines lost?): ' + JSON.stringify(S.text.slice(0, 120)));
  if (S.pages !== pagesEditor) await fail(`a reload paginates differently: ${S.pages} vs ${pagesEditor}`);
  ok(`a reload reads the same markup back and lays out the same ${S.pages} pages`);

  // ---- 5. the game paginates the same text the same way
  const pub = await api.post(BASE + '/api/publish', { data: { project: PROJECT } });
  if (!pub.ok()) await fail('publish: ' + pub.status());
  const gp = await browser.newPage({ viewport: { width: 1280, height: 800 } });
  cur = gp; watch(gp);
  await gp.goto(BASE + '/game.html');
  await gp.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 30000 });
  await until(gp, () => { for (let i = 0; i < Module._bliss_ui_count(); i++) { const n = Module._bliss_ui_at(i);
    if (Module._bliss_ui_type(n) === 6) return Module._bliss_ui_rich_page_count(n) > 2; } return false; }, null, 'the rich node in game.html');
  const G = await state(gp);
  if (G.pages !== pagesEditor) await fail(`game.html paginates differently: ${G.pages} vs the editor's ${pagesEditor}`);
  await until(gp, node => Module._bliss_ui_rich_frag_count(node) > 10, G.node, 'fragments on the game\'s page');
  ok(`game.html lays the published text out in the same ${G.pages} pages`);

  const real = errors.filter(e => !/favicon|404/.test(e));
  if (real.length) await fail('page errors:\n  ' + real.join('\n  '));
  ok('no console/page errors');
  await browser.close();
  console.log('e2e_rich_text: PASS — rich, paginated text from the editor to the game');
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e.stack || e.message)); process.exit(1); });
