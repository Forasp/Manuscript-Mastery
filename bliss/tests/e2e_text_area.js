// E2E: THE TEXT AREA (UiTextArea, 2026-11-28; engine/ui/ui.h), in Edge — the player shell.
//
//   BLISS_PORT=8318 BLISS_CHROMIUM=<edge> node tests/e2e_text_area.js
//
// The editing itself is proved natively (bliss_tests test_ui_text_area, bliss_smoke --ui-text-area);
// this proves what only a browser can answer, on the `sample` project's player page with a text
// area made at run time (bliss_ui_add 7), driven by a real mouse and keyboard:
//   1. a click focuses it and the hidden key element takes the DOM focus; typing, Enter and a
//      wrapped line reach the value; the lines are DRAWN (ink on two separate rows of the field);
//   2. while it holds focus a game key (W, bound to an action) reaches no binding; Escape gives
//      the keyboard back and W works again;
//   3. ArrowUp/ArrowDown move by line; a click on the second line puts the caret at its glyph;
//   4. a paste with CRLFs arrives as lines; Ctrl+A then Ctrl+X empties it;
//   5. IME through Edge's own composition API (CDP Input.imeSetComposition): the pre-edit is drawn
//      at the caret and the key element sits at the caret (where the candidate window opens);
//      the commit lands once; the pre-edit is never typed;
//   6. the wheel scrolls a value taller than the field.
// Every wait is on a condition, never on a clock.
'use strict';
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

sweepScratch();
const scratch = cloneProject('sample', 'textarea');
process.on('exit', () => scratch.cleanup());

(async () => {
  const ok = m => console.log('  ok — ' + m);
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const fail = async m => { console.error('FAIL: ' + m); await browser.close().catch(() => {}); process.exit(1); };
  const ctx = await browser.newContext({ viewport: { width: 1200, height: 760 }, deviceScaleFactor: 1 });
  await login(ctx.request);
  const pub = await ctx.request.post(BASE + '/api/publish', { data: { project: scratch.name } });
  if (!pub.ok()) await fail('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300));
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push(e.message));
  const until = async (fn, arg, what, timeout = 20000) => {
    try { await page.waitForFunction(fn, arg, { timeout, polling: 30 }); }
    catch (e) { await fail(`${what}: ${e.message.split('\n')[0]} — ${JSON.stringify(await page.evaluate(() => window.__state && __state()).catch(() => null))}`); }
  };
  await page.goto(BASE + '/game.html');
  await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame && typeof Module !== 'undefined' &&
    Module._bliss_current_tick() > 2, null, { timeout: 60000 });

  // a canvas and a text area over the game, made at run time; KeyW's action, for the keys check
  const made = await page.evaluate(() => {
    const F = {};
    JSON.parse(UTF8ToString(Module._bliss_ui_schema_json())).fields.forEach(f => { F[f.name] = f.id; });
    const cv = Module._bliss_ui_add(-1, 0);
    Module._bliss_ui_set(cv, F.scale_mode, 0);
    const ta = Module._bliss_ui_add(cv, 7);
    Module._bliss_ui_set(ta, F.offset_l, 100); Module._bliss_ui_set(ta, F.offset_t, 100);
    Module._bliss_ui_set(ta, F.offset_r, -520); Module._bliss_ui_set(ta, F.offset_b, -260);
    Module._bliss_ui_set(ta, F.bg_r, 0.06); Module._bliss_ui_set(ta, F.bg_g, 0.06); Module._bliss_ui_set(ta, F.bg_b, 0.08); Module._bliss_ui_set(ta, F.bg_a, 1);
    Module._bliss_ui_set(ta, F.fg_r, 1); Module._bliss_ui_set(ta, F.fg_g, 1); Module._bliss_ui_set(ta, F.fg_b, 1);
    Module._bliss_ui_set(ta, F.text_size, 18);
    // a game key to watch: a "Walk" action on W, in a project action table of its own
    Module.ccall('bliss_actions_begin', null, ['string'], ['textarea']);
    Module.ccall('bliss_actions_add', 'number', ['string', 'string', 'string', 'string'], ['Walk', 'walk forward', 'KeyW', '']);
    Module._bliss_actions_commit();
    ACTIONS_CACHE = null; mirrorActions();
    const walk = actionsList().find(a => a.name === 'Walk');
    window.__ta = ta;
    window.__info = () => {
      const A = uiTextAreaInfo(ta);
      return A && { lines: A.lines, lineH: A.lineH, inset: A.inset, scroll: A.scroll, cx: A.cx, cy: A.cy };
    };
    window.__state = () => ({ focus: Module._bliss_ui_focus(), value: UTF8ToString(Module._bliss_ui_text(ta)),
      caret: Module._bliss_ui_caret(ta), active: document.activeElement && document.activeElement.tagName,
      preedit: uiPreedit, info: __info() });
    // ink in a band of the overlay (CSS px, relative to the field's rect): light pixels on its dark plate
    window.__ink = (y0, y1) => {
      const c = document.getElementById('overlay'), g = c.getContext('2d');
      const r = [0, 1, 2, 3].map(k => Module._bliss_ui_rect(ta, k)), d = c.width / c.clientWidth;
      const X0 = Math.round((r[0] + 6) * d), X1 = Math.round((r[0] + r[2] - 14) * d);
      const Y0 = Math.round((r[1] + y0) * d), Y1 = Math.round((r[1] + y1) * d);
      if (Y1 <= Y0 || X1 <= X0) return 0;
      const px = g.getImageData(X0, Y0, X1 - X0, Y1 - Y0).data;
      let n = 0;
      for (let i = 0; i < px.length; i += 4) if (px[i] > 170 && px[i + 1] > 170 && px[i + 2] > 170 && px[i + 3] > 200) n++;
      return n;
    };
    return { ta, walk: walk ? walk.id : -1, rect: [0, 1, 2, 3].map(k => Module._bliss_ui_rect(ta, k)) };
  });
  if (made.ta < 0) await fail('bliss_ui_add(canvas, 7) made no text area');
  if (made.walk < 0) await fail('the sample project has no action to bind W to');
  await until(() => Module._bliss_ui_rect(__ta, 2) > 300 && __info(), null, 'the text area laid out');
  const rect = await page.evaluate(() => [0, 1, 2, 3].map(k => Module._bliss_ui_rect(__ta, k)));
  const origin = await page.evaluate(() => { const r = canvas.getBoundingClientRect(); return [r.left, r.top]; });
  const at = (x, y) => [origin[0] + rect[0] + x, origin[1] + rect[1] + y];

  // ---- 2 (before): W walks while nothing is focused ----
  await page.keyboard.down('KeyW');
  await until(w => Module._bliss_input_held(w) === 1, made.walk, 'W held with no field focused');
  await page.keyboard.up('KeyW');
  await until(w => Module._bliss_input_held(w) === 0, made.walk, 'W released');

  // ---- 1. click, type, Enter, wrap, drawn ----
  await page.mouse.click(...at(30, 20));
  await until(() => Module._bliss_ui_focus() === __ta && document.activeElement === uiKeyEl, null, 'a click focused the text area and its key element');
  const line2 = 'and a second line long enough to wrap at least once inside the field';
  await page.keyboard.type('First line');
  await page.keyboard.press('Enter');
  await page.keyboard.type(line2);
  await until(v => UTF8ToString(Module._bliss_ui_text(__ta)) === v, 'First line\n' + line2, 'typing and Enter reached the value');
  await until(() => { const i = __info(); return i && i.lines.length >= 3; }, null, 'the long line wrapped');
  const lh = (await page.evaluate(() => __info())).lineH, inset = (await page.evaluate(() => __info())).inset;
  await until(([a, b]) => __ink(a, b) > 40, [inset + 2, inset + lh - 2], 'the first line drawn');
  await until(([a, b]) => __ink(a, b) > 40, [inset + lh + 2, inset + 2 * lh - 2], 'the second line drawn on its own row');
  ok(`a click focuses it; typed text, Enter and a wrapped line reach the value (${(await page.evaluate(() => __info())).lines.length} lines) and are drawn row by row`);

  // ---- 2. game keys suspended while typing ----
  await page.keyboard.down('KeyW');
  await page.keyboard.up('KeyW');
  await until(() => UTF8ToString(Module._bliss_ui_text(__ta)).endsWith('w'), null, 'W typed as a letter');
  if (await page.evaluate(w => Module._bliss_input_held(w), made.walk)) await fail('W reached its binding while the field had focus');
  await page.keyboard.press('Backspace');
  ok('while the field holds focus W is a letter, never its binding');

  // ---- 3. by line, and a click on a line ----
  await page.keyboard.press('Control+Home');
  await page.keyboard.press('ArrowDown');
  await until(() => { const s = __state(); return s.caret === s.info.lines[1][0]; }, null, 'ArrowDown to the start of the second line');
  await page.keyboard.press('ArrowUp');
  await until(() => Module._bliss_ui_caret(__ta) === 0, null, 'ArrowUp back to the first line');
  await page.mouse.click(...at(inset + 2, inset + lh * 1.5));
  await until(() => { const s = __state(); return s.caret === s.info.lines[1][0]; }, null, 'a click at the second line\'s start');
  ok('ArrowUp/ArrowDown move by line, and a click lands on the line under it');

  // ---- 4. paste, select all, cut ----
  await page.keyboard.press('Control+End');
  await until(() => Module._bliss_ui_caret(__ta) === new TextEncoder().encode(UTF8ToString(Module._bliss_ui_text(__ta))).length, null, 'Ctrl+End to the end of the text');
  await page.evaluate(() => {
    const dt = new DataTransfer();
    dt.setData('text/plain', '\r\npasted one\r\npasted two\r\n' + 'long '.repeat(60));
    uiKeyEl.dispatchEvent(new ClipboardEvent('paste', { clipboardData: dt, bubbles: true, cancelable: true }));
  });
  await until(() => UTF8ToString(Module._bliss_ui_text(__ta)).endsWith('\npasted one\npasted two\n' + 'long '.repeat(60)), null, 'a CRLF paste arrived as lines');
  await page.keyboard.press('Control+A');
  await until(() => uiSelectionText().length > 380, null, 'Ctrl+A selected all of it');
  const cut = await page.evaluate(() => {
    const dt = new DataTransfer();
    uiKeyEl.dispatchEvent(new ClipboardEvent('cut', { clipboardData: dt, bubbles: true, cancelable: true }));
    return dt.getData('text/plain');
  });
  if (!cut.startsWith('First line\n') || !cut.endsWith('long ') || cut.length < 380) await fail('cut did not carry the whole selection: ' + JSON.stringify(cut.slice(0, 80)));
  await until(() => UTF8ToString(Module._bliss_ui_text(__ta)) === '', null, 'cut emptied it');
  ok(`a CRLF paste arrives as lines; Ctrl+A and cut carry all ${cut.length} characters (more than a label's 255-byte buffer would)`);

  // ---- 5. IME: the pre-edit at the caret, the commit once ----
  await page.keyboard.type('Ink: ');
  const cdp = await ctx.newCDPSession(page);
  await cdp.send('Input.imeSetComposition', { text: 'にほ', selectionStart: 2, selectionEnd: 2 });
  await until(() => uiPreedit === 'にほ', null, 'the composition reached the page as a pre-edit');
  if (await page.evaluate(() => UTF8ToString(Module._bliss_ui_text(__ta))) !== 'Ink: ') await fail('the pre-edit was typed before it was committed');
  const near = await page.evaluate(() => {
    const r = canvas.getBoundingClientRect(), e = uiKeyEl.getBoundingClientRect(), i = __info();
    return { dx: Math.abs(e.left - (r.left + i.cx)), dy: e.top - (r.top + i.cy) };
  });
  if (near.dx > 80 || near.dy < 0 || near.dy > 60) await fail('the key element is not at the caret (the candidate window would open elsewhere): ' + JSON.stringify(near));
  await until(([a, b]) => __ink(a, b) > 60, [inset + 2, inset + lh - 2], 'the pre-edit drawn');
  await cdp.send('Input.insertText', { text: '日本' });
  await until(() => UTF8ToString(Module._bliss_ui_text(__ta)) === 'Ink: 日本' && uiPreedit === '', null, 'the IME commit landed once');
  ok('IME: the pre-edit is drawn at the caret (not typed), the key element sits at the caret, the commit lands once');

  // ---- 6. the wheel scrolls a tall value ----
  await page.evaluate(() => { let s = ''; for (let i = 0; i < 40; i++) s += 'row ' + i + '\n'; Module.ccall('bliss_ui_set_text', null, ['string', 'number'], [s, __ta]); });
  await until(() => __info().lines.length > 30 && __info().scroll === 0, null, 'a tall value, at the top');
  await page.mouse.move(...at(60, 60));
  await page.mouse.wheel(0, 120);
  await until(() => __info().scroll > 0, null, 'the wheel scrolled it');
  ok('the wheel scrolls a value taller than the field');

  // ---- 2 (after): Escape gives the keyboard back ----
  await page.keyboard.press('Escape');
  await until(() => Module._bliss_ui_focus() === -1 && document.activeElement !== uiKeyEl, null, 'Escape gave the keyboard back');
  await page.keyboard.down('KeyW');
  await until(w => Module._bliss_input_held(w) === 1, made.walk, 'W walks again after Escape');
  await page.keyboard.up('KeyW');
  ok('Escape gives the keyboard back and W walks again');

  if (errors.length) await fail('page errors: ' + errors.join(' | '));
  console.log('E2E TEXT AREA: ALL PASS');
  await browser.close();
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + e.message); process.exit(1); });
