// E2E: GAMEPADS, THE PLAYER'S PAD TUNING, REBINDING AND D-PAD MENUS (2026-11-28), in Edge.
//
//   BLISS_PORT=8318 BLISS_CHROMIUM=<edge> node tests/e2e_gamepad.js     (a -DBLISS_TEST_FIXTURES=ON build)
//
// A SIMULATED GAMEPAD: navigator.getGamepads is replaced before any page script runs by a
// standard-mapping pad the test steers (window.__pad: 4 axes, 17 button values), polled by the
// player shell exactly as a real one. The game is the fixture game's TestPad (a controls screen
// and a menu; tests/fixtures/game) in a scratch copy of `sample` with its own scene: a 2 x 2 grid
// of buttons whose click event TestPad reads right after driving the menu.
// What only a browser can answer (the arithmetic is bliss_tests' test_input_pad_tuning, the
// sim-state rule bliss_smoke --input-settings):
//   1. the left stick drives "Fwd" past the default deadzone; the right stick turns "LookY"; the
//      right trigger's analog travel is read without a press; LB presses "Prev";
//   2. the controls screen (KeyT, KeyY): the player's stick and trigger tuning apply at once
//      (a wider deadzone, the right stick's look x2 inverted, a trigger deadzone) and are KEPT
//      in the browser; KeyB rebinds "Use" to PadX without a capture (world_input_bind_code):
//      PadX is Use, PadA no longer is, and KeyF still is (the other class is kept);
//   3. a reload keeps the tuning and the binding;
//   4. the menu: the UI holds the controller; focus is on the first button with no press, the
//      D-pad snaps it right / down / left, Accept (PadA) clicks the focused button (its event is
//      read by the game in the same frame), and LB is the nav layer's tab there — not "Prev";
//   5. KeyN resets the controls: the tuning, the binding and the stored copies go.
// Every wait is on a condition, never on a clock.
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

sweepScratch();
const scratch = cloneProject('sample', 'gpad');
process.on('exit', () => scratch.cleanup());

const pjPath = path.join(scratch.dir, 'project.json');
const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
pj.actions = [
  { name: 'Fwd', label: 'Forward', keys: ['KeyW', 'PadLStickUp'] },
  { name: 'LookY', label: 'Look up / down', keys: ['MouseY', 'PadRStickY'], axis: { per_count: 0.1, per_second: 1 } },
  { name: 'Prev', label: 'Previous', keys: ['KeyQ', 'PadLB'] },
  { name: 'Throttle', label: 'Throttle', keys: ['PadRT'] },
  { name: 'Use', label: 'Use', keys: ['KeyF', 'PadA'] },
];
const ms = v => Math.round(v * 1000);
const button = (i, l, t) => `    <o name="Btn ${i}" pos="0 0 0" rot="0 0 0 1000" scale="1000">
      <c n="RectTransform" visible="1000" interactive="1000" anchor_min_x="0" anchor_min_y="0" anchor_max_x="0" anchor_max_y="0" offset_l="${ms(l)}" offset_t="${ms(t)}" offset_r="${-ms(l + 140)}" offset_b="${-ms(t + 70)}" pivot_x="500" pivot_y="500" clip="0" rotation="0"/>
      <c n="UiImage" bg_r="50" bg_g="90" bg_b="160" bg_a="850" border_r="230" border_g="360" border_b="580" border_a="1000" border_w="1000" radius="3000" sprite="" img_fit="0" img_r="1000" img_g="1000" img_b="1000" img_a="1000"/>
      <c n="UiText" text="Button ${i}" fg_r="810" fg_g="890" fg_b="1000" fg_a="1000" text_size="20000" align="1000" text_weight="400000"/>
      <c n="UiButton" event="test.count"/>
    </o>`;
fs.writeFileSync(path.join(scratch.dir, 'scenes', 'pad.bscene'), `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Pad" speed_milli="1000">
  <o name="Flow" pos="0 0 0" rot="0 0 0 1000" scale="1000">
    <c n="TestFlow" enabled="1000"/>
  </o>
  <o name="Pad" pos="0 0 0" rot="0 0 0 1000" scale="1000">
    <c n="TestPad" enabled="1000"/>
  </o>
  <o name="Canvas" pos="0 0 0" rot="0 0 0 1000" scale="1000">
    <c n="Canvas" ref_w="1600000" ref_h="900000" scale_mode="0"/>
    <c n="RectTransform" visible="1000" interactive="0" anchor_min_x="0" anchor_min_y="0" anchor_max_x="1000" anchor_max_y="1000" offset_l="0" offset_t="0" offset_r="0" offset_b="0" pivot_x="500" pivot_y="500" clip="0" rotation="0"/>
${[0, 1, 2, 3].map(i => button(i, 100 + (i % 2) * 180, 120 + Math.floor(i / 2) * 110)).join('\n')}
  </o>
</scene>
`);
pj.scenes.push('pad.bscene');
pj.default_scene = 'pad.bscene';
fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

// the simulated pad: what navigator.getGamepads hands the shell's poll
const PAD = () => {
  window.__pad = { on: true, axes: [0, 0, 0, 0], b: Array(17).fill(0) };
  const mk = () => ({ id: 'Test pad (STANDARD GAMEPAD Vendor: 045e Product: 02ea)', index: 0, connected: true, mapping: 'standard',
                      timestamp: performance.now(), axes: window.__pad.axes.slice(),
                      buttons: window.__pad.b.map(v => ({ pressed: v > 0.5, touched: v > 0, value: v })) });
  navigator.getGamepads = () => (window.__pad.on ? [mk()] : []);
};

(async () => {
  let failures = 0;
  const ok = m => console.log('  ok — ' + m);
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const fail = async m => { console.error('FAIL: ' + m); failures++; await browser.close().catch(() => {}); process.exit(1); };
  const ctx = await browser.newContext({ viewport: { width: 1200, height: 760 } });
  await ctx.addInitScript(PAD);
  const api = ctx.request;
  await login(api);
  const pub = await api.post(BASE + '/api/publish', { data: { project: scratch.name } });
  if (!pub.ok()) await fail('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300));
  ok(`published ${scratch.name}: a 2 x 2 button menu, TestPad, and five actions`);

  const page = await ctx.newPage();
  const errors = [];
  page.on('pageerror', e => errors.push(e.message));
  const until = async (fn, arg, what, timeout = 20000) => {
    try { await page.waitForFunction(fn, arg, { timeout, polling: 30 }); }
    catch (e) {
      const st = await page.evaluate(() => { try { return window.__padState ? window.__padState() : null; } catch (e) { return String(e); } }).catch(() => null);
      await fail(`${what}: ${e.message.split('\n')[0]} — ${JSON.stringify(st)}`);
    }
  };
  const boot = async () => {
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 60000 });
    // the state the test reads: TestPad's fields, by name
    await page.evaluate(() => {
      const F = ['enabled', 'menu', 'focused', 'accepted', 'fwd', 'look_y', 'throttle', 'prev', 'frames', 'clicks'];
      window.__padEnt = () => { const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestPad']);
        for (let e = 0; e < Module._bliss_high_index(); e++) if (Module._bliss_object_alive(e) && Module._bliss_comp_has(t, e)) return [t, e];
        return null; };
      window.__padState = () => { const te = __padEnt(); if (!te) return null; const o = {};
        F.forEach((f, i) => { o[f] = Module._bliss_comp_get(te[0], te[1], i); }); return o; };
      window.__actId = n => { try { const a = JSON.parse(UTF8ToString(Module._bliss_actions_json())).actions.find(x => x.name === n); return a ? a.id : -1; } catch (e) { return -1; } };
      window.__btn = i => { for (let e = 0; e < Module._bliss_high_index(); e++) if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === 'Btn ' + i) return e; return -1; };
    });
    await until(() => { const s = __padState(); return s && s.frames > 2000 && __actId('Use') >= 0; }, null, 'TestPad running and the project\'s actions in');
  };
  const pad = (axes, buttons) => page.evaluate(([a, b]) => { if (a) window.__pad.axes = a; if (b) window.__pad.b = Array.from({ length: 17 }, (_, i) => b[i] || 0); }, [axes, buttons]);
  const st = () => page.evaluate(() => __padState());
  const holdKey = async (code, cond, arg, what) => { await page.keyboard.down(code); await until(cond, arg, what); await page.keyboard.up(code); };

  await page.goto(BASE + '/game.html');
  await boot();
  await page.evaluate(() => { for (const k of ['bindings', 'axes', 'pad']) localStorage.removeItem(`bliss:${k}:` + location.pathname); });
  await page.reload();
  await boot();
  await page.mouse.click(1100, 700);                   // focus for the keyboard (not on a button)
  ok('booted with the simulated pad connected and nothing kept');

  // ---- 1. sticks, the trigger, a bumper ----
  await pad([0, -0.6, 0, 0], []);
  await until(() => Math.abs(__padState().fwd - 500) <= 2, null, 'the left stick 0.6 up as Fwd 0.5 (the default deadzone)');
  let s = await st();
  await pad([0, 0, 0, 1], []);
  await until(y0 => __padState().look_y - y0 > 300, s.look_y, 'the right stick turning LookY');
  await pad([0, 0, 0, 0], { 7: 0.3 });
  await until(() => Math.abs(__padState().throttle - 300) <= 2 && Module._bliss_input_held(__actId('Throttle')) === 0, null, 'RT at 0.3: travel 0.3, not pressed');
  s = await st();
  await pad(null, { 4: 1 });
  await until(p0 => __padState().prev === p0 + 1000, s.prev, 'LB pressing Prev');
  await pad(null, {});
  ok('the left stick drives Fwd (0.6 -> 0.5), the right stick turns LookY, RT reads 0.3 of travel unpressed, LB presses Prev');

  // ---- 2. the controls screen ----
  await holdKey('KeyT', () => { try { const o = JSON.parse(localStorage.getItem('bliss:pad:' + location.pathname));
    return o && Math.abs(o.sticks[0][0] - 0.5) < 1e-6 && Math.abs(o.sticks[1][3] - 2) < 1e-6 && o.sticks[1][5] === 1; } catch (e) { return false; } },
    null, 'the stick tuning kept in localStorage');
  await pad([0, -0.6, 0, 0], {});
  await until(() => __padState().fwd === 0, null, 'the left stick 0.6 up inside the new 0.5 deadzone: centred');
  await pad([0, -0.9, 0, 0], {});
  await until(() => Math.abs(__padState().fwd - 800) <= 2, null, 'the left stick 0.9 up as Fwd 0.8 ((0.9-0.5)/0.5)');
  s = await st();
  await pad([0, 0, 0, 1], {});
  await until(y0 => y0 - __padState().look_y > 600, s.look_y, 'the right stick turning LookY the other way, faster');
  await pad([0, 0, 0, 0], {});
  ok('KeyT: a 0.5 deadzone on the left stick, the right stick\'s look x2 and inverted — applied at once and kept');
  await holdKey('KeyY', () => { try { const o = JSON.parse(localStorage.getItem('bliss:pad:' + location.pathname));
    return o && Math.abs(o.triggers[0] - 0.1) < 1e-6 && Math.abs(o.triggers[1] - 0.3) < 1e-6; } catch (e) { return false; } },
    null, 'the trigger tuning kept');
  await pad(null, { 7: 0.3 });
  await until(() => Math.abs(__padState().throttle - 222) <= 2, null, 'RT at 0.3 past a 0.1 deadzone: 0.222');
  await pad(null, { 7: 0.5 });
  await until(() => Module._bliss_input_held(__actId('Throttle')) === 1, null, 'RT pressing at the new 0.3 point (0.44 of travel)');
  await pad(null, {});
  ok('KeyY: the triggers\' deadzone 0.1 and press point 0.3 apply and are kept');
  await holdKey('KeyB', () => { try { const o = JSON.parse(localStorage.getItem('bliss:bindings:' + location.pathname));
    return o && Array.isArray(o.Use) && o.Use.includes('PadX') && o.Use.includes('KeyF') && !o.Use.includes('PadA'); } catch (e) { return false; } },
    null, 'Use rebound to PadX and kept (KeyF kept)');
  await pad(null, { 2: 1 });
  await until(() => Module._bliss_input_held(__actId('Use')) === 1, null, 'PadX holding Use');
  await pad(null, { 0: 1 });
  await until(() => Module._bliss_input_held(__actId('Use')) === 0, null, 'PadA no longer Use');
  await pad(null, {});
  await page.keyboard.down('KeyF');
  await until(() => Module._bliss_input_held(__actId('Use')) === 1, null, 'KeyF still Use');
  await page.keyboard.up('KeyF');
  ok('KeyB: world_input_bind_code put Use on PadX (PadA off it, KeyF kept), kept in the browser');

  // ---- 3. a reload keeps them ----
  await page.reload();
  await boot();
  await until(() => Module._bliss_input_stick_tuning_get(0, 0) === 0.5 && Module._bliss_input_stick_tuning_get(1, 3) === 2 &&
                    Module._bliss_input_stick_tuning_get(1, 5) === 1 && Math.abs(Module._bliss_input_trigger_tuning_get(1) - 0.3) < 1e-6,
              null, 'the tuning after a reload');
  await pad(null, { 2: 1 });
  await until(() => Module._bliss_input_held(__actId('Use')) === 1, null, 'PadX still Use after a reload');
  await pad(null, {});
  ok('a reload keeps the tuning and the binding');

  // ---- 4. the menu ----
  const B = await page.evaluate(() => [0, 1, 2, 3].map(i => __btn(i)));
  if (B.some(e => e < 0)) await fail('the menu buttons are missing: ' + B);
  await page.evaluate(() => { const te = __padEnt(); Module._bliss_comp_set(te[0], te[1], 1, 1000); });
  await until(b0 => __padState().focused === b0, B[0], 'the focus on the first button with no press');
  s = await st();
  const tap = async (k, want, what) => { await pad(null, { [k]: 1 }); await until(w => __padState().focused === w, want, what); await pad(null, {});
    await until(() => window.__pad.b.every(v => v === 0) && Module._bliss_nav_pressed(0) === 0, null, 'released'); };
  await tap(15, B[1], 'D-pad right to button 1');
  await tap(13, B[3], 'D-pad down to button 3');
  await tap(14, B[2], 'D-pad left to button 2');
  await pad(null, { 0: 1 });
  await until(b2 => __padState().accepted === b2, B[2], 'Accept on button 2');
  await pad(null, {});
  await until(() => __padState().clicks === 1000, null, 'the click event (test.count) read by the game in that frame');
  const after = await page.evaluate(() => __padState().clicks / 1000);
  s = await st();
  await pad(null, { 4: 1 });
  await until(f0 => __padState().frames >= f0 + 10000, s.frames, 'ten frames with LB down');
  await pad(null, {});
  await until(f0 => __padState().frames >= f0 + 20000, s.frames, 'ten more with it up');
  const s2 = await st();
  if (s2.prev !== s.prev) await fail(`LB in the menu pressed Prev (${s.prev} -> ${s2.prev}); the UI holds the controller`);
  ok(`the menu: focus on button 0, the D-pad snaps right / down / left, A clicks button 2 (its event read by the game: ${after}), LB is the menu's, not Prev`);
  await page.evaluate(() => { const te = __padEnt(); Module._bliss_comp_set(te[0], te[1], 1, 0); });
  await until(() => __padState().focused === -1, null, 'the menu closed');

  // ---- 5. reset ----
  await holdKey('KeyN', () => !localStorage.getItem('bliss:pad:' + location.pathname) && !localStorage.getItem('bliss:bindings:' + location.pathname) &&
                              Math.abs(Module._bliss_input_stick_tuning_get(0, 0) - 0.2) < 1e-6 && Module._bliss_input_stick_tuning_get(1, 3) === 1,
                null, 'the controls reset (tuning, binding, the stored copies)');
  await pad(null, { 0: 1 });
  await until(() => Module._bliss_input_held(__actId('Use')) === 1, null, 'PadA Use again after the reset');
  await pad(null, {});
  ok('KeyN: world_input_reset_keys puts the tuning and the binding back and forgets the stored copies');

  const real = errors.filter(e => !/favicon|404/.test(e));
  if (real.length) await fail('page errors:\n  ' + real.join('\n  '));
  ok('no page errors');
  await browser.close();
  console.log('e2e_gamepad: PASS');
  process.exit(failures ? 1 : 0);
})().catch(e => { console.error('FAIL: ' + (e.stack || e.message)); process.exit(1); });
