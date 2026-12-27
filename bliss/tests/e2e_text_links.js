// E2E: LINKS in rich text (rich_text.h <a href=...>, UiSystem ▸ LINKS), in the editor's Play mode, which gives the UI the
// pointer exactly as shell/game.html does. window.open is stubbed: the test records what would have opened.
//   1. a pointer over a link's words is a hover (the engine says so, and the cursor is a pointer), which ends off it and
//      when the pointer leaves the view;
//   2. a real click on an https link opens it once, in a new tab, with noopener -- from the click's own handler;
//   3. a click on a link whose value is not http(s) (javascript:, a game action) opens nothing, and the game still hears it
//      (its value is the last link clicked);
//   4. a press on a link released off it opens nothing.
// Every wait is on a condition, never on a clock. The editor's UI is drawn on #viewport, over the 3D view's #glview: the
// cursor and the pointer's position are that canvas's.
'use strict';
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error' && !/404|favicon/.test(m.text())) errors.push('console: ' + m.text()); });
  const fail = msg => { console.error('FAIL: ' + msg); process.exit(1); };
  const ok = msg => console.log('  ok — ' + msg);
  const W = { timeout: 20000 };
  const until = (fn, arg, what) => page.waitForFunction(fn, arg, W).catch(() => fail('timed out waiting for ' + what));
  const frames = n => page.evaluate(k => new Promise(r => {
    let i = 0; const f = () => (++i >= k ? r() : requestAnimationFrame(f)); requestAnimationFrame(f);
  }), n);

  await login(page.context().request);
  await page.goto(BASE + '/editor.html?home=0');
  await until(() => typeof engineReady !== 'undefined' && engineReady && typeof editOps === 'function', null, 'the editor to be ready');
  await page.evaluate(() => {
    window.__opened = [];
    window.open = (url, target, features) => { window.__opened.push({ url, target, features }); return null; };
  });

  // a canvas with one rich node: three links on separate lines
  const node = await page.evaluate(() => {
    Module._bliss_ui_clear();
    const F = {};
    JSON.parse(UTF8ToString(Module._bliss_ui_schema_json())).fields.forEach(f => { F[f.name] = f.id; });
    const set = (n, k, v) => Module._bliss_ui_set(n, F[k], v);
    const cv = Module._bliss_ui_add(-1, 0);
    set(cv, 'scale_mode', 0);
    const r = Module._bliss_ui_add(cv, 6);                       // UI_RICH
    set(r, 'offset_l', 60); set(r, 'offset_t', 60); set(r, 'offset_r', -760); set(r, 'offset_b', -360);
    set(r, 'rich_size', 28);
    Module.ccall('bliss_ui_set_text', null, ['string', 'number'],
      ['Before you play, <a href="https://example.org/first-visit?x=1">read the notice</a>.<br>'
       + '<a href="javascript:alert(1)">never opened</a><br><a=menu:open>a game action</a>', r]);
    Module._bliss_ui_draw_list();
    return r;
  });
  await page.click('#play-btn');
  await until(() => Module._bliss_authoring() === 0, null, 'Play');
  await frames(3);
  const origin = await page.evaluate(() => { const r = document.getElementById('viewport').getBoundingClientRect(); return [r.left, r.top, r.width, r.height]; });
  // a point on the canvas away from every link: its bottom-right corner, below the text (the node ends 360 px above the
  // canvas's bottom). On the canvas, so the move is the canvas's own pointer event (off it, nothing ends the hover)
  const away = [origin[0] + origin[2] - 20, origin[1] + origin[3] - 20];
  // where each link is, BY WHAT IT SAYS: every point the engine's own hover finds on a link is pressed and released
  // through the engine (no page handler runs, so nothing opens) and the link it hit read back; each link's spot is
  // the middle of the points that hit it. (By spacing alone, a scan took the lower half of a tall link for the next.)
  const WANT = ['https://example.org/first-visit?x=1', 'javascript:alert(1)', 'menu:open'];
  const spots = await page.evaluate(([n, want]) => {
    const R = [0, 1, 2, 3].map(k => Module._bliss_ui_rect(n, k));
    const hits = {};
    for (let y = R[1] + 2; y < R[1] + R[3]; y += 3) {
      for (let x = R[0] + 2; x < R[0] + R[2]; x += 4) {
        Module._bliss_ui_pointer_move(x, y);
        if (Module._bliss_ui_link_hovered() !== n) continue;
        Module._bliss_ui_pointer_button(1, x, y); Module._bliss_ui_pointer_button(0, x, y);
        Module._bliss_ui_link_take();                                    // (taken here: no page handler opens it)
        const v = UTF8ToString(Module._bliss_ui_link_last());
        (hits[v] = hits[v] || []).push([x, y]);
      }
    }
    Module._bliss_ui_pointer_move(-1e5, -1e5);
    // the middle of each link's points: the median x and y of its hits (a link that wraps would need more)
    const mid = a => { const s = a.slice().sort((p, q) => p - q); return s[s.length >> 1]; };
    return want.map(v => hits[v] ? [mid(hits[v].map(h => h[0])), mid(hits[v].map(h => h[1]))] : null);
  }, [node, WANT]);
  if (spots.some(s => !s)) fail('not every link was found by hover: ' + JSON.stringify(spots));
  ok('three links found under the pointer, each by what it says');

  // 1. hover: the engine says so, and the cursor is a pointer
  await page.mouse.move(origin[0] + spots[0][0], origin[1] + spots[0][1]);
  await until(n => Module._bliss_ui_link_hovered() === n && document.getElementById('viewport').style.cursor === 'pointer', node, 'the link hovered with a pointer cursor');
  await page.mouse.move(away[0], away[1]);
  await until(() => Module._bliss_ui_link_hovered() === -1 && document.getElementById('viewport').style.cursor !== 'pointer', null, 'the hover to end');
  ok('a link under the pointer is hovered, with a pointer cursor; off it, not');
  // ...and leaving the canvas from the link ends it too (no move comes after the last one inside: pointerleave)
  const outside = await page.evaluate(() => {
    const r = document.getElementById('viewport').getBoundingClientRect();
    return r.top >= 4 ? [r.left + r.width / 2, r.top - 3] : r.left >= 4 ? [r.left - 3, r.top + r.height / 2]
         : r.bottom <= innerHeight - 4 ? [r.left + r.width / 2, r.bottom + 3] : r.right <= innerWidth - 4 ? [r.right + 3, r.top + r.height / 2] : null;
  });
  if (!outside) fail('set-up: the view fills the page, so the pointer cannot leave it');
  await page.mouse.move(origin[0] + spots[0][0], origin[1] + spots[0][1]);
  await until(n => Module._bliss_ui_link_hovered() === n, node, 'the link hovered again');
  await page.mouse.move(outside[0], outside[1], { steps: 1 });
  await until(() => Module._bliss_ui_link_hovered() === -1 && document.getElementById('viewport').style.cursor !== 'pointer', null, 'the hover to end as the pointer leaves the view');
  ok('leaving the view from a link ends the hover and the pointer cursor');

  // 2. a click on the https link: opened once, in a new tab, noopener, from the click
  await page.mouse.click(origin[0] + spots[0][0], origin[1] + spots[0][1]);
  let opened = await page.evaluate(() => window.__opened.slice());
  if (opened.length !== 1 || opened[0].url !== 'https://example.org/first-visit?x=1' || opened[0].target !== '_blank' || !/noopener/.test(opened[0].features || ''))
    fail('the https link did not open once in a new tab with noopener: ' + JSON.stringify(opened));
  if (await page.evaluate(() => UTF8ToString(Module._bliss_ui_link_last())) !== 'https://example.org/first-visit?x=1') fail('the game did not hear the https link');
  ok('a click on an https link opens it once, in a new tab, noopener, from the click itself');

  // 3. not http(s): nothing opens, the game hears it
  for (const [k, value] of [[1, 'javascript:alert(1)'], [2, 'menu:open']]) {
    await page.mouse.click(origin[0] + spots[k][0], origin[1] + spots[k][1]);
    opened = await page.evaluate(() => window.__opened.length);
    if (opened !== 1) fail(`the "${value}" link opened something`);
    const last = await page.evaluate(() => UTF8ToString(Module._bliss_ui_link_last()));
    if (last !== value) fail(`the game did not hear the "${value}" link (last: "${last}")`);
  }
  ok('a javascript: link and a game action open nothing; the game hears both');

  // 4. pressed on a link, released off it: nothing
  await page.mouse.move(origin[0] + spots[0][0], origin[1] + spots[0][1]);
  await page.mouse.down();
  await page.mouse.move(away[0], away[1]);
  await page.mouse.up();
  if (await page.evaluate(() => window.__opened.length) !== 1) fail('a press released off the link opened it');
  ok('a press released off the link opens nothing');

  if (errors.length) fail('page errors:\n' + errors.join('\n'));
  console.log('\nPASS — links in rich text: hover, an https link opened from its click, nothing else opened, the game hears every click');
  await browser.close();
})();
