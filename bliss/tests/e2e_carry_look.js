// E2E (mm/integration): POINTER-LOCK LOOK steering a HELD RIGID BODY, in editor Play mode.
//
// Nobody could write this alone: mm/pointer-lock delivers mouse-look as axes under a lock the
// game asks for, mm/physics-advanced holds a rigid body on a spring the game moves every tick.
// A first-person carrying game needs both at once, split the way decisions.md demands:
// the look is PRESENTATION (per frame, floats), the hand is SIMULATION (fixed point, hashed),
// and the bridge is a game command carrying the look as milli ints. The fixture game's
// TestCarry (tests/fixtures/game) is that game:
//   1. Play; a click makes the game ask for the lock (TestLook) and the page take it;
//   2. KeyG grabs the book the look ray hits (world_phys_raycast -> world_rb_hold);
//   3. mouse motion turns the look (LookX) and the held book follows the hand off its pedestal,
//      held up in the air — the hand is moved by commands, in ticks;
//   4. looking down (LookY) lowers it; KeyR lets go and it falls to the floor;
//   5. Stop gives the pointer back and the editor's world is the authored one again.
//
// The pointer lock is stubbed as in e2e_pointer_lock (headless has none). Waits on conditions.
'use strict';
const { chromium } = require('playwright');
const { BASE, shotPath } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { projectOpened } = require('./lib/open_project.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const fs = require('fs');
const path = require('path');

sweepScratch();
const scratch = cloneProject('sample', 'carry');
process.on('exit', () => scratch.cleanup());
const PROJECT = scratch.name;

// the project: the advanced physics model, and look axes at half a degree per pixel
const pjPath = path.join(scratch.dir, 'project.json');
const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
pj.physics_model = 'advanced';
pj.actions = [
  { name: 'LookX', label: 'Look left / right', keys: ['MouseX'], axis: { per_count: 0.5, per_second: 90 } },
  { name: 'LookY', label: 'Look up / down', keys: ['MouseY'], axis: { per_count: 0.5, per_second: 90 } },
];
fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

const STUB = () => {
  let el = null;
  window.__pl = { requests: 0 };
  const fire = t => setTimeout(() => document.dispatchEvent(new Event(t)), 0);
  Object.defineProperty(Document.prototype, 'pointerLockElement', { configurable: true, get() { return el; } });
  HTMLCanvasElement.prototype.requestPointerLock = function () {
    window.__pl.requests++;
    const ua = navigator.userActivation;
    if (!ua || ua.isActive) { el = this; fire('pointerlockchange'); } else fire('pointerlockerror');
    return Promise.resolve();
  };
  Document.prototype.exitPointerLock = function () {
    if (el) setTimeout(() => { el = null; document.dispatchEvent(new Event('pointerlockchange')); }, 0);
  };
};

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const ctx = await browser.newContext({ viewport: { width: 1400, height: 860 } });
  await ctx.addInitScript(STUB);
  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error') errors.push('console: ' + m.text()); });
  const fail = async msg => {
    console.error('FAIL: ' + msg + (errors.length ? '\n  page errors: ' + errors.slice(0, 5).join(' | ') : ''));
    try { await page.screenshot({ path: shotPath('carry-look-FAIL.png') }); } catch (e) { /**/ }
    try { await browser.close(); } catch (e) { /**/ }
    process.exit(1);
  };
  const ok = msg => console.log('  ok — ' + msg);

  // everything a check needs, read where it lives
  const state = () => page.evaluate(() => {
    const find = n => Module.ccall('bliss_comp_find', 'number', ['string'], [n]);
    const named = nm => { for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === nm) return e; return -1; };
    const tc = find('TestCarry'), carrier = named('Carrier'), book = named('Book');
    const c = k => (tc >= 0 && carrier >= 0 ? Module._bliss_comp_get(tc, carrier, k) : null);
    const pos = e => e < 0 ? null : [0, 1, 2].map(a => Module._bliss_object_get_pos_milli(e, a));
    return { tc, carrier, book, holding: c(2), grabs: c(3), dir: [c(4), c(5), c(6)], looks: c(7),
             bookPos: pos(book), locked: !!document.pointerLockElement, physics: Module._bliss_physics_model(),
             authoring: Module._bliss_authoring(), tick: Module._bliss_current_tick() };
  });
  const until = async (fn, arg, what, timeout = 20000) => {
    try { await page.waitForFunction(fn, arg, { timeout }); }
    catch (e) { await fail('timed out waiting for ' + what + ': ' + JSON.stringify(await state().catch(() => null))); }
  };
  // a condition on the live state, evaluated in the page
  const STATE_FN = `(() => {
    const find = n => Module.ccall('bliss_comp_find', 'number', ['string'], [n]);
    const named = nm => { for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === nm) return e; return -1; };
    const tc = find('TestCarry'), carrier = named('Carrier'), book = named('Book');
    const c = k => Module._bliss_comp_get(tc, carrier, k);
    const p = a => Module._bliss_object_get_pos_milli(book, a);
    return { holding: c(2), grabs: c(3), looks: c(7), book, x: p(0), y: p(1), z: p(2) };
  })()`;
  const when = (expr, what, timeout) => until(new Function('return (s => ' + expr + ')(' + STATE_FN + ')'), null, what, timeout);

  // ---- 0. the scene, authored through the REST door: a floor, a pedestal, a book on it, an eye
  const api = page.context().request;
  await login(api);
  const O = [40, 0, 40];                 // away from the courtyard's own props
  const at = (x, y, z) => [O[0] + x, O[1] + y, O[2] + z];
  const r = await api.post(BASE + '/api/author', { data: {
    project: PROJECT, scene: 'courtyard',
    ops: [
      { op: 'object.create', name: 'Carry floor', pos: at(0, -0.05, 0),
        components: { Collider: { shape: 1, half_x: 3, half_y: 0.05, half_z: 3 } } },
      { op: 'object.create', name: 'Pedestal', pos: at(0, 0.44, 1.2),
        components: { Collider: { shape: 1, half_x: 0.2, half_y: 0.44, half_z: 0.2 } } },
      { op: 'object.create', name: 'Book', pos: at(0, 1.0, 1.2),
        components: { Collider: { shape: 1, half_x: 0.1, half_y: 0.12, half_z: 0.03 }, RigidBody: { mass: 0.5 } } },
      { op: 'object.create', name: 'Carrier', pos: at(0, 1.0, 0),
        components: { TestCarry: {}, TestLook: {} } },
    ] } });
  const authored = await r.json().catch(() => ({}));
  if (!r.ok() || !authored.ok) await fail('authoring the carry scene: ' + JSON.stringify(authored).slice(0, 400));
  ok('the courtyard carries a floor, a pedestal, a 0.5 kg book on it, and a TestCarry eye 1.2 m away');

  // ---- 1. Play, and the lock -----------------------------------------------------
  await page.goto(BASE + '/editor.html?lock=1');   // an automated run that means it (PLOCK.blocked)
  await page.waitForSelector(`[data-open="${PROJECT}"]`, { timeout: 20000 });
  await page.click(`[data-open="${PROJECT}"]`);
  await projectOpened(page, 'Courtyard');
  let S = await state();
  if (S.tc < 0) await fail('no TestCarry: run against an engine built with -DBLISS_TEST_FIXTURES=ON');
  if (S.physics !== 1) await fail('the project says "physics_model": "advanced" but the editor runs model ' + S.physics);
  const authoredBook = S.bookPos;
  ok(`editor: physics model advanced; book authored at ${authoredBook.map(v => v / 1000)}`);

  await page.click('#play-btn');
  await until(() => Module._bliss_authoring() === 0, null, 'Play');
  // TestLook's own frame counter: the game is running (a click before that is nobody's)
  await until(() => { const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestLook']);
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && Module._bliss_comp_has(t, e)) return Module._bliss_comp_get(t, e, 7) > 0;
    return false; }, null, 'the game running');
  // the book rests on the pedestal (top 0.88 + half height 0.12)
  await when('Math.abs(s.y - ' + (O[1] + 1000) + ') < 15', 'the book at rest on the pedestal');
  const c = await page.evaluate(() => { const r = document.querySelector('canvas').getBoundingClientRect();
                                         return { x: r.left + r.width / 2, y: r.top + r.height / 2 }; });
  await page.mouse.click(c.x, c.y);
  await until(() => !!document.pointerLockElement, null, 'the pointer lock after a click');
  ok('Play: a click, the game asks, the page locks the pointer');

  // ---- 2. grab ----------------------------------------------------------------------
  await page.keyboard.down('KeyG');
  await when('s.grabs === 1 && s.holding === s.book', 'KeyG grabbing the book the look ray hits');
  await page.keyboard.up('KeyG');
  ok('KeyG: the look ray (sent as a command, milli) hit the book; world_rb_hold took it');

  // ---- 3. look right: the book follows the hand off its pedestal, held in the air ------
  // 60 px x 0.5 = 30 degrees: the hand (reach 1 m) goes to x +0.50, z +0.87 from the eye
  let mx = c.x, my = c.y;
  for (let i = 0; i < 6; i++) { mx += 10; await page.mouse.move(mx, my); }
  await when(`s.x > ${O[0] * 1000 + 350} && s.y > 800 && s.holding === s.book`,
             'the held book carried 35+ cm to the right, still up in the air');
  S = await state();
  if (S.dir[0] < 450 || S.dir[0] > 550) await fail('the look the sim holds is not 30 degrees right: ' + JSON.stringify(S.dir));
  ok(`look right 30°: the sim's look is ${S.dir} (milli), the book is at ${S.bookPos.map(v => v / 1000)} — off the pedestal, held`);

  // ---- 4. look down: it lowers; KeyR: it falls ------------------------------------------
  for (let i = 0; i < 6; i++) { my += 10; await page.mouse.move(mx, my); }
  await when(`s.y < 650 && s.y > 150 && s.holding === s.book`, 'looking down lowering the held book');
  ok('look down 30°: the held book lowered with the hand');
  await page.keyboard.down('KeyR');
  await when('s.holding === -1', 'KeyR releasing');
  await page.keyboard.up('KeyR');
  await when('s.y < 200', 'the released book falling to the floor');
  S = await state();
  ok(`KeyR: released, the book fell to the floor (y ${S.bookPos[1] / 1000}); ${S.looks} look commands reached the sim`);
  await page.screenshot({ path: shotPath('carry-look.png') });

  // ---- 5. Stop: the pointer back, the authored world back ------------------------------
  await page.click('#play-btn').catch(async () => { await page.keyboard.press('Escape'); await page.keyboard.press('Escape'); });
  await until(() => Module._bliss_authoring() === 1, null, 'Stop');
  await until(() => !document.pointerLockElement, null, 'the pointer back after Stop');
  S = await state();
  if (S.bookPos.join() !== authoredBook.join()) await fail(`after Stop the book is at ${S.bookPos}, authored ${authoredBook}`);
  ok('Stop: the pointer is back and the book is where it was authored');

  // as e2e_pointer_lock: a favicon / sprite-fallback 404 is not a page error
  const real = errors.filter(e => !/favicon|404/.test(e));
  if (real.length) await fail('page errors:\n' + real.join('\n'));
  ok('no console/page errors');
  console.log('E2E carry-look (pointer lock x held rigid body, editor Play): ALL PASS');
  await browser.close();
  process.exit(0);
})().catch(e => { console.error('FAIL(exception): ' + e.stack); process.exit(1); });
