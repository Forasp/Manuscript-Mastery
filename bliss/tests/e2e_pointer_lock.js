// E2E: MOUSE-LOOK — pointer lock asked for by GAME CODE, and axis actions, in both shells.
//
// What only a browser can answer (the arithmetic is bliss_tests' test_input_axes*,
// test_input_pointer_lock):
//   1. editor Play mode: a click makes the game ask for the lock and the page take it; mouse
//      motion reaches the game as the project's "LookX"/"LookY" axes at the project's scale;
//      the browser ending the lock (Escape) is the game's world_pointer_lock_lost(); a game
//      that keeps asking is NOT re-granted until the player presses something again; Stop
//      gives the pointer back;
//   2. shell/game.html: the same, plus a gamepad's right stick turning the same axis, the
//      player's sensitivity/invert set through the settings path (world_input_set_axis) and
//      kept across a reload, and Escape under a lock never reaching the game's escape handler.
//
// THE POINTER LOCK IS STUBBED by default: headless Chromium has no real one. The stub behaves
// as Chrome does where it matters — it grants a request only while the page has transient user
// activation (navigator.userActivation) and reports through the real events — so what is under
// test is the shells' logic. (BLISS_REAL_POINTER_LOCK=1, which ran against the real API headed, is
// RETIRED: no automated browser may take a real lock, tests/no_real_pointer_lock.js.)
//
// The game is the fixture game's TestLook (tests/fixtures/game); run against an engine built
// with -DBLISS_TEST_FIXTURES=ON. Every wait is on a condition, never on a clock.
'use strict';
const { chromium } = require('playwright');
const { BASE, shotPath } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { projectOpened } = require('./lib/open_project.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const fs = require('fs');
const path = require('path');

sweepScratch();
const scratch = cloneProject('sample', 'plock');
process.on('exit', () => scratch.cleanup());
const PROJECT = scratch.name;

// the project's action table: two axes, mouse + right stick, 0.1 per px, 2 per second
const pjPath = path.join(scratch.dir, 'project.json');
const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
pj.actions = [
  { name: 'LookX', label: 'Look left / right', keys: ['MouseX', 'PadRStickX'], axis: { per_count: 0.1, per_second: 2 } },
  { name: 'LookY', label: 'Look up / down', keys: ['MouseY', 'PadRStickY'], axis: { per_count: 0.1, per_second: 2 } },
];
fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

const STUB = () => {
  let el = null;
  window.__pl = { requests: 0, exits: 0, raw: 0 };
  const fire = t => setTimeout(() => document.dispatchEvent(new Event(t)), 0);
  Object.defineProperty(Document.prototype, 'pointerLockElement', { configurable: true, get() { return el; } });
  HTMLCanvasElement.prototype.requestPointerLock = function (opts) {
    window.__pl.requests++;
    if (opts && opts.unadjustedMovement) window.__pl.raw++;
    const ua = navigator.userActivation;
    if (!ua || ua.isActive) { el = this; fire('pointerlockchange'); } else fire('pointerlockerror');
    return Promise.resolve();
  };
  // As in Chrome, the element lets go when the change event fires, not when the exit is asked.
  const release = () => setTimeout(() => { el = null; document.dispatchEvent(new Event('pointerlockchange')); }, 0);
  Document.prototype.exitPointerLock = function () { window.__pl.exits++; if (el) release(); };
  // the BROWSER ending it (a tab switch, Escape): no call from the page
  window.__plUserEnd = () => { if (el) release(); };
  // a trusted Escape while locked is the browser's first (this listener is registered before
  // any page script); the key is still delivered here, the harder case for the page
  addEventListener('keydown', e => { if (e.code === 'Escape' && el) release(); }, true);
  // a fake standard-mapping pad the test steers (window.__pad.axes)
  window.__pad = { axes: [0, 0, 0, 0], on: false };
  const mk = () => ({ id: 'Test pad (STANDARD GAMEPAD)', index: 0, connected: true, mapping: 'standard',
                      axes: window.__pad.axes.slice(),
                      buttons: Array.from({ length: 17 }, () => ({ pressed: false, value: 0 })) });
  navigator.getGamepads = () => (window.__pad.on ? [mk()] : []);
};

(async () => {
  // never the real API in automation (the user's mouse): the old opt-in is refused, not ignored
  if (process.env.BLISS_REAL_POINTER_LOCK === '1') {
    console.error('FAIL: BLISS_REAL_POINTER_LOCK=1 is retired: an automated browser never takes a real pointer lock (tests/no_real_pointer_lock.js)');
    process.exit(1);
  }
  const REAL = false;
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const ctx = await browser.newContext({ viewport: { width: 1400, height: 860 } });
  if (!REAL) await ctx.addInitScript(STUB);
  const page = await ctx.newPage();
  const errors = [];
  const watch = p => {
    p.on('pageerror', e => errors.push('pageerror: ' + e.message));
    p.on('console', m => { if (m.type() === 'error') errors.push('console: ' + m.text()); });
  };
  watch(page);
  let cur = page;
  const fail = async msg => {
    console.error('FAIL: ' + msg);
    try { await cur.screenshot({ path: shotPath('pointer-lock-FAIL.png') }); } catch (e) { /**/ }
    try { await browser.close(); } catch (e) { /**/ }
    process.exit(1);
  };
  const ok = msg => console.log('  ok — ' + msg);
  const until = async (p, fn, arg, what, timeout = 15000) => {
    try { await p.waitForFunction(fn, arg, { timeout }); }
    catch (e) { await fail('timed out waiting for ' + what + ': ' + JSON.stringify(await look(p).catch(() => null))); }
  };
  // TestLook's fields, read where they live
  const look = p => p.evaluate(() => {
    const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestLook']);
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && Module._bliss_comp_has(t, e)) {
        const f = k => Module._bliss_comp_get(t, e, k);
        return { x: f(2), y: f(3), locked: f(4), lost: f(5), clicks: f(6), entity: e, type: t,
                 wanted: Module._bliss_pointer_lock_wanted(), held: !!document.pointerLockElement,
                 requests: window.__pl ? window.__pl.requests : -1, raw: window.__pl ? window.__pl.raw : -1,
                 exits: window.__pl ? window.__pl.exits : -1, active: document.activeElement && document.activeElement.tagName };
      }
    return null;
  });
  const center = async p => {
    const b = await p.evaluate(() => { const r = document.querySelector('canvas').getBoundingClientRect();
                                       return { x: r.left + r.width / 2, y: r.top + r.height / 2 }; });
    return b;
  };
  // the mouse, moved RELATIVE to where it last was (a re-centring move would be motion too)
  const mpos = new Map();
  const clickCenter = async p => { const c = await center(p); await p.mouse.click(c.x, c.y); mpos.set(p, c); };
  // TestLook STARTS on the scene's first sim tick, not when the page says it is in game: a click
  // before that is nobody's. Wait for its own frame counter.
  const running = p => until(p, () => { const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestLook']);
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && Module._bliss_comp_has(t, e)) return Module._bliss_comp_get(t, e, 7) > 0;
    return false; }, null, 'TestLook running');
  const moveBy = async (p, dx, dy) => {
    const at = mpos.get(p) || await center(p);
    const to = { x: at.x + dx, y: at.y + dy };
    await p.mouse.move(to.x, to.y);
    mpos.set(p, to);
  };

  // ---- 0. the scene: the fixture courtyard plus a TestLook object, authored through the REST door
  const api = page.context().request;
  await login(api);
  const r = await api.post(BASE + '/api/author', { data: {
    project: PROJECT, scene: 'courtyard',
    ops: [{ op: 'object.create', name: 'Looker', components: { TestLook: {} } }] } });
  const authored = await r.json().catch(() => ({}));
  if (!r.ok() || !authored.ok) await fail('authoring TestLook: ' + JSON.stringify(authored).slice(0, 400));
  ok('the courtyard carries a TestLook object; the project declares LookX/LookY axes');

  // ---- 1. editor Play mode -------------------------------------------------------
  await page.goto(BASE + '/editor.html?lock=1');   // an automated run that means it (PLOCK.blocked)
  await page.waitForSelector(`[data-open="${PROJECT}"]`, { timeout: 20000 });
  await page.click(`[data-open="${PROJECT}"]`);
  await projectOpened(page, 'Courtyard');
  if (!await page.evaluate(() => Module.ccall('bliss_comp_find', 'number', ['string'], ['TestLook']) >= 0))
    await fail('no TestLook: run against an engine built with -DBLISS_TEST_FIXTURES=ON');
  await page.click('#play-btn');
  await page.waitForFunction(() => Module._bliss_authoring() === 0, null, { timeout: 10000 });
  await until(page, () => { const n = Module._bliss_frame_number(); return (window.__f0 ??= n) + 5 < n; }, null, 'Play frames');
  let L = await look(page);
  if (!L) await fail('TestLook is not in the played scene');
  if (L.wanted || L.locked || L.held) await fail('a lock before anyone asked: ' + JSON.stringify(L));

  await running(page);
  await clickCenter(page);
  await until(page, () => { const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestLook']);
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && Module._bliss_comp_has(t, e)) return Module._bliss_comp_get(t, e, 4) === 1000;
    return false; }, null, 'the lock after a click (Play)');
  L = await look(page);
  if (!REAL && L.raw < 1) await fail('the request did not ask for raw input (unadjustedMovement)');
  ok(`Play: a click → the game asks → the page locks the pointer (${L.requests} request, raw input)`);

  const x0 = L.x, y0 = L.y;
  await moveBy(page, 30, -10);
  await until(page, ([x0, y0]) => { const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestLook']);
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && Module._bliss_comp_has(t, e))
        return Math.abs(Module._bliss_comp_get(t, e, 2) - x0 - 3000) <= 2 && Math.abs(Module._bliss_comp_get(t, e, 3) - y0 + 1000) <= 2;
    return false; }, [x0, y0], 'LookX +3.0 / LookY -1.0 from a (30, -10) px move');
  ok('Play: mouse motion reaches the game as LookX/LookY at the project scale (30 px x 0.1 = 3.0)');

  if (!REAL) {
    // the browser ends it (Escape): the game hears it once, the want is gone
    await page.evaluate(() => window.__plUserEnd());
    await until(page, () => Module._bliss_pointer_lock_wanted() === 0 && !document.pointerLockElement, null, 'the lock ending');
    await until(page, () => { const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestLook']);
      for (let e = 0; e < Module._bliss_high_index(); e++)
        if (Module._bliss_object_alive(e) && Module._bliss_comp_has(t, e)) return Module._bliss_comp_get(t, e, 5) === 1000;
      return false; }, null, 'world_pointer_lock_lost() once');
    ok('Play: the browser ending the lock is world_pointer_lock_lost(), once, and clears the request');

    // a game that keeps asking is not re-granted until the player presses something
    L = await look(page);
    await page.evaluate(([t, e]) => Module._bliss_comp_set(t, e, 1, 1000), [L.type, L.entity]);   // keep_wanting
    await until(page, () => Module._bliss_pointer_lock_wanted() === 1, null, 'the game asking again');
    const reqs = L.requests;
    await until(page, () => { const n = Module._bliss_frame_number(); return (window.__f1 ??= n) + 20 < n; }, null, '20 frames');
    L = await look(page);
    if (L.requests !== reqs || L.held) await fail('re-requested without a fresh press: ' + JSON.stringify(L));
    await clickCenter(page);
    await until(page, () => !!document.pointerLockElement, null, 'the re-lock after a press');
    ok('Play: a game that keeps asking waits for the player\'s next press, then gets the lock back');
    await page.evaluate(([t, e]) => Module._bliss_comp_set(t, e, 1, 0), [L.type, L.entity]);
  }

  // Stop: the pointer goes back and stays back
  await page.click('#play-btn').catch(async () => { await page.keyboard.press('Escape'); await page.keyboard.press('Escape'); });
  await until(page, () => Module._bliss_authoring() === 1, null, 'Stop');
  await until(page, () => !document.pointerLockElement && Module._bliss_pointer_lock_wanted() === 0, null, 'the pointer back after Stop');
  ok('Stop gives the pointer back and drops the game\'s request');

  // ---- 2. shell/game.html ---------------------------------------------------------
  const pub = await api.post(BASE + '/api/publish', { data: { project: PROJECT } });
  if (!pub.ok()) await fail('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300));
  const gp = await ctx.newPage();
  cur = gp;
  watch(gp);
  await gp.goto(BASE + '/game.html?lock=1');
  await gp.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 30000 });
  await gp.evaluate(() => { try { localStorage.removeItem('bliss:axes:' + location.pathname); } catch (e) {} });
  await until(gp, () => { try { return JSON.parse(UTF8ToString(Module._bliss_actions_json())).actions.some(a => a.name === 'LookX' && a.axis); }
                          catch (e) { return false; } }, null, 'the project table with its axes');
  await running(gp);
  await clickCenter(gp);
  await until(gp, () => !!document.pointerLockElement && Module._bliss_pointer_locked() === 1, null, 'the lock after a click (game.html)');
  L = await look(gp);
  await moveBy(gp, 40, 0);
  await until(gp, x0 => { const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestLook']);
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && Module._bliss_comp_has(t, e)) return Math.abs(Module._bliss_comp_get(t, e, 2) - x0 - 4000) <= 2;
    return false; }, L.x, 'LookX +4.0 in game.html');
  ok('game.html: the click locks, a 40 px move is LookX +4.0');

  if (!REAL) {
    // the right stick turns the same axis: full right at 2/s
    L = await look(gp);
    await gp.evaluate(() => { window.__pad.on = true; window.__pad.axes = [0, 0, 1, 0]; });
    await until(gp, x0 => { const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestLook']);
      for (let e = 0; e < Module._bliss_high_index(); e++)
        if (Module._bliss_object_alive(e) && Module._bliss_comp_has(t, e)) return Module._bliss_comp_get(t, e, 2) - x0 >= 1000;
      return false; }, L.x, 'the right stick turning LookX');
    await gp.evaluate(() => { window.__pad.axes = [0, 0, 0, 0]; });
    ok('game.html: a gamepad\'s right stick turns the same LookX axis (a rate: 2 per second)');
  }

  // the settings path: KeyI → world_input_set_axis(LookX, 2, inverted); kept in the browser
  // held until the setting lands: the fixture reads KeyI as a held key, and a tap can fall
  // between two frames
  await gp.keyboard.down('KeyI');
  await until(gp, () => { try { const o = JSON.parse(localStorage.getItem('bliss:axes:' + location.pathname) || '{}');
                              return o.LookX && o.LookX.s === 2 && o.LookX.i === true; } catch (e) { return false; } },
              null, 'the axis setting kept in localStorage');
  await gp.keyboard.up('KeyI');
  L = await look(gp);
  await moveBy(gp, 30, 0);
  await until(gp, x0 => { const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestLook']);
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && Module._bliss_comp_has(t, e)) return Math.abs(Module._bliss_comp_get(t, e, 2) - x0 + 6000) <= 3;
    return false; }, L.x, 'LookX -6.0 (x2, inverted) from a 30 px move');
  ok('game.html: the player\'s sensitivity x2 + invert, set through world_input_set_axis, applies at once');

  if (!REAL) {
    // Escape under a lock is the browser's: the lock ends, the game hears the loss
    const lost0 = (await look(gp)).lost;
    await gp.keyboard.press('Escape');
    await until(gp, lost0 => { const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestLook']);
      for (let e = 0; e < Module._bliss_high_index(); e++)
        if (Module._bliss_object_alive(e) && Module._bliss_comp_has(t, e)) return Module._bliss_comp_get(t, e, 5) === lost0 + 1000;
      return false; }, lost0, 'Escape ending the lock');
    ok('game.html: Escape under a lock ends it and is the game\'s world_pointer_lock_lost()');
  }

  // a reload keeps the player's setting
  await gp.reload();
  await gp.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 30000 });
  await until(gp, () => { try { const a = JSON.parse(UTF8ToString(Module._bliss_actions_json())).actions.find(x => x.name === 'LookX');
                              return a && Module._bliss_frame_owned !== undefined &&
                                     Module._bliss_input_axis_sensitivity(a.id) === 2 && Module._bliss_input_axis_inverted(a.id) === 1; }
                        catch (e) { return false; } }, null, 'the axis setting after a reload', 30000);
  ok('game.html: the setting survives a reload');

  // ---- 3. AUTOMATION NEVER TAKES THE REAL POINTER (PLOCK.blocked; the director, 2026-11-28) -------------
  // A page driven by automation (navigator.webdriver: this run) without ?lock=1, or any page with
  // ?nolock=1, refuses the game's request itself and never asks the browser, however it is clicked.
  for (const q of ['', '?nolock=1', '?lock=1&nolock=1']) {
    const bp = await ctx.newPage();
    cur = bp;
    watch(bp);
    await bp.goto(BASE + '/game.html' + q);
    await bp.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 30000 });
    await running(bp);
    if (!(await bp.evaluate(() => navigator.webdriver && PLOCK.blocked))) await fail(`game.html${q}: the lock is not blocked under automation`);
    await clickCenter(bp);
    // refused as a browser refuses one: the game hears it as world_pointer_lock_lost() and stops asking
    await until(bp, () => PLOCK.refused >= 1, null, `the game's request refused (game.html${q})`);
    await bp.evaluate(() => new Promise(r => { let k = 0; const f = () => (++k >= 12 ? r() : requestAnimationFrame(f)); requestAnimationFrame(f); }));
    const st = await bp.evaluate(() => ({ held: !!document.pointerLockElement, asked: window.__pl ? window.__pl.requests : 0,
                                          refused: PLOCK.refused, locked: Module._bliss_pointer_locked() }));
    if (st.held || st.asked > 0 || st.locked) await fail(`game.html${q}: a lock was asked of the browser: ${JSON.stringify(st)}`);
    if (st.refused > 1) await fail(`game.html${q}: refused ${st.refused} times for one click (it must wait for the next press)`);
    await bp.close();
  }
  {
    const ep = await ctx.newPage();
    cur = ep;
    watch(ep);
    await ep.goto(BASE + '/editor.html');
    await ep.waitForFunction(() => typeof PLOCK !== 'undefined', null, { timeout: 30000 });
    if (!(await ep.evaluate(() => PLOCK.blocked))) await fail('editor.html: the lock is not blocked under automation');
    await ep.close();
  }
  ok('under automation (navigator.webdriver) or with ?nolock=1 the game\'s request is refused in the page: no lock asked of the browser, one refusal a click; ?lock=1 opts a test in, ?nolock=1 wins');

  const real = errors.filter(e => !/favicon|404/.test(e));
  if (real.length) await fail('page errors:\n  ' + real.join('\n  '));
  ok('no console/page errors');
  await browser.close();
  console.log('e2e_pointer_lock: PASS — mouse-look in Play and in the player shell');
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e.stack || e.message)); process.exit(1); });
