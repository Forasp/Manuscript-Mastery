// THE BOOK DROP'S LID, AS A PLAYER MEETS IT (the v0.1.4 playtest: the Seventh's register lay in the drop room's hopper under
// a lid that nothing opened, so the register run could not be finished).
//
// Three new games in headless MICROSOFT EDGE with ?nolock=1, the keeper walked up to the hopper; in each the lid is opened a
// different way -- a click, the E key, a gamepad's button (a simulated pad):
//   * shut, pointing at it offers "open the lid", and the register is not offered;
//   * one press swings the lid up, and the diary that lay on it is on the floor by the keeper;
//   * pointing at the open hopper offers what lies in it, and a press takes the Seventh's register;
//   * (the first game) saved, quit and continued, the lid stands open.
// A screenshot at each step goes to --shots (default build/review-shots/drop_lid). Fails on any console or page error, failed
// request or HTTP error (tests/lib/e2e_game.js watchedPage).
//
//   node tests/e2e_drop_lid.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'drop_lid')));
const EDGE = L.edge();
const r = L.reporter();

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    for (const how of ['a click', 'the E key', 'a gamepad']) {
      const tag = { 'a click': '1_click', 'the E key': '2_key', 'a gamepad': '3_pad' }[how];
      const H = await L.watchedPage(browser, srv.base, '', how, r, { title: how === 'a click' });
      const shot = async name => H.screenshot({ path: path.join(SHOTS, `${tag}_${name}.png`) });
      const until = async (f, frames) => { for (let k = 0; k < frames; k += 2) { if (await f()) return true; await game.frames(H, 2); } return false; };
      await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 5, null, { timeout: 240000 });
      const ids = await game.ids(H, ['Title', 'Title Row 0', 'Title Row 1', 'Title Card', 'HUD Pause Card', 'HUD Pause Button 3', 'Librarian', 'Hopper', 'Hopper Lid']);
      const shown = n => game.shown(H, ids[n]);
      const clickOn = async n => {
        const [x, y, w, h] = await H.evaluate(e => { const c = document.querySelector('canvas').getBoundingClientRect();
          return [c.left + Module._bliss_ui_rect(e, 0), c.top + Module._bliss_ui_rect(e, 1), Module._bliss_ui_rect(e, 2), Module._bliss_ui_rect(e, 3)]; }, ids[n]);
        await H.mouse.move(x + w / 2, y + h / 2); await game.frames(H, 4);
        await H.mouse.down(); await game.frames(H, 2); await H.mouse.up(); await game.frames(H, 8);
      };
      if (how === 'a click') {
        if (!(await until(() => shown('Title'), 3600))) throw new Error('the title never showed');
        await game.frames(H, 20);
        await clickOn('Title Row 1'); await until(() => shown('Title Card'), 60);
        await H.keyboard.press('Enter');
        await until(async () => !(await shown('Title')), 600);
      }
      await H.waitForTimeout(2500); await game.frames(H, 30);
      const pl = ids.Librarian;
      const held = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(UTF8ToString(Module._mm_debug_hands_text())); return m ? +m[1] : -9; });
      const says = async re => (await game.hud(H)).some(s => re.test(s));
      const seventh = await game.byField0(H, 'MMItem', 'register-of-keepers-seventh'), diary = await game.byField0(H, 'MMItem', 'loop-diary-of-a-june-snow.v1');
      const hop = await game.where(H, ids.Hopper);
      if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }
      await game.cmd(H, OP.GOTO, pl, Math.round((hop[0] - 0.18) * 1000), 0, Math.round((hop[2] + 0.75) * 1000));
      await game.frames(H, 30);
      const look = async (y, dz) => {
        const e = await game.where(H, pl), dx = hop[0] - e[0], d = hop[2] + dz - e[2];
        await H.evaluate(([a, b]) => Module._mm_debug_look(a, b), [Math.round(Math.atan2(dx, d) * 1000), Math.round(Math.atan2(e[1] + 1.6 - y, Math.hypot(dx, d)) * 1000)]);
        await game.frames(H, 10);
      };
      await H.mouse.move(640, 360); await game.frames(H, 10);
      await look(0.87, 0.28);                                  // (the lid's near corner, clear of the diary on it)
      await shot('1_shut');
      if (await says(/Hopper.*open the lid/i)) r.ok(`${how}: pointing at the shut hopper offers "open the lid"`);
      else r.fail(`${how}: the shut hopper offers: ${(await game.hud(H)).filter(s => /\[/.test(s)).join(' | ')}`);
      const turn = () => H.evaluate(e => { const b = Module._bliss_entity_view() / 4 + e * 10; const F = typeof HEAPF32 !== 'undefined' ? HEAPF32 : Module.HEAPF32; return Array.from(F.subarray(b + 3, b + 7)).map(v => +v.toFixed(3)).join(' '); }, ids['Hopper Lid']);
      const t0 = await turn();
      const press = async () => {
        if (how === 'a click') { await H.mouse.down(); await game.frames(H, 2); await H.mouse.up(); }
        else if (how === 'the E key') { await H.keyboard.down('KeyE'); await game.frames(H, 2); await H.keyboard.up('KeyE'); }
        else {
          await H.evaluate(() => {
            window.__pad = window.__pad || {};
            navigator.getGamepads = () => [{ id: 'Test pad (STANDARD GAMEPAD Vendor: 045e Product: 02ea)', index: 0, connected: true, mapping: 'standard',
              timestamp: performance.now(), axes: [0, 0, 0, 0],
              buttons: Array.from({ length: 17 }, (_, k) => ({ pressed: !!window.__pad[k], touched: !!window.__pad[k], value: window.__pad[k] ? 1 : 0 })) }];
          });
          await game.frames(H, 10);
          const b = 2;                                          // (X: the Grab action's pad button, project.json)
          await H.evaluate(b => { window.__pad[b] = 1; }, b); await game.frames(H, 4);
          await H.evaluate(b => { window.__pad[b] = 0; }, b);
        }
        await game.frames(H, 6);
      };
      await press();
      await shot('2_swinging');
      await H.waitForTimeout(1500); await game.frames(H, 20);
      await shot('3_open');
      if (await turn() !== t0) r.ok(`${how}: one press swings the lid up`); else r.fail(`${how}: the lid did not move`);
      const dy = await game.where(H, diary), me = await game.where(H, pl);
      if (dy[1] < 0.25 && Math.hypot(dy[0] - me[0], dy[2] - me[2]) < 1.5) r.ok(`${how}: the diary that lay on it is on the floor by the keeper`);
      else r.fail(`${how}: the diary is at ${dy.map(v => v.toFixed(2)).join(' ')}`);
      await look(0.45, 0);
      await shot('4_offered');
      await press(); await game.frames(H, 50);
      await shot('5_taken');
      if (await held() === seventh) r.ok(`${how}: a press takes the Seventh's register out of the hopper`);
      else r.fail(`${how}: the hands hold ${await held()}, not the Seventh's register (${seventh})`);
      if (how === 'a gamepad') {
        // THE MENU BUTTON PAUSES (issue 156): one press opens the pause card, one more closes it; each press counts once
        const menu = async () => { await H.evaluate(() => { window.__pad[9] = 1; }); await game.frames(H, 4);
          await H.evaluate(() => { window.__pad[9] = 0; }); await game.frames(H, 12); };
        await menu();
        await shot('6_menu_pause');
        if (await shown('HUD Pause Card')) r.ok('a gamepad: the Menu button opens the pause card'); else r.fail('a gamepad: the Menu button did not open the pause card');
        await menu();
        if (!(await shown('HUD Pause Card'))) r.ok('a gamepad: a second Menu press closes it'); else r.fail('a gamepad: a second Menu press left the pause card up');
      }
      if (how === 'a click') {
        const t1 = await turn();
        await H.keyboard.press('Escape'); await until(() => shown('HUD Pause Card'), 60);
        await clickOn('HUD Pause Button 3');
        if (!(await until(() => shown('Title'), 300))) throw new Error('Save and quit did not come back to the title');
        await H.waitForTimeout(1500);
        await clickOn('Title Row 0');
        await until(async () => !(await shown('Title')), 900);
        await H.waitForTimeout(3000); await game.frames(H, 30);
        await look(0.45, 0);
        await shot('6_continued');
        if (await turn() === t1) r.ok('saved, quit and continued: the lid stands open'); else r.fail(`continued, the lid is at ${await turn()}, it was at ${t1}`);
        if (await held() === seventh) r.ok('...and the register is in the hands'); else r.fail('...and the register is not in the hands');
      }
      await H.context().close();
    }
  } catch (e) {
    r.fail('the run stopped: ' + (e && e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
