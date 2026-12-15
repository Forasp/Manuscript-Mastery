// "I'M STUCK" AND THE TOPPLED CHAIR, AS A PLAYER MEETS THEM (the v0.1.2 playtest).
//
// Boots a new game from the title in headless MICROSOFT EDGE with ?nolock=1 and puts the keeper where v0.1.2 trapped them, in
// the Vestibule's toppled chair:
//   * a held W walks out of it;
//   * back in it, Esc and a CLICK on the pause card's "I'm stuck" closes the card, says its line, and the keeper is elsewhere
//     in the room and walks; what is held, the teja and the run's timer are as they were;
//   * the same by the keys (Down to the last row, Enter), and by a gamepad (the D-pad to it, A; a simulated pad);
//   * saved while in it (Save and quit), then Continue: the row takes a click there too.
// A screenshot at each step goes to --shots (default build/review-shots/stuck). Fails on any console or page error, failed
// request or HTTP error (tests/lib/e2e_game.js watchedPage).
//
//   node tests/e2e_stuck.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'stuck')));
const EDGE = L.edge();
const r = L.reporter();
const IN_CHAIR = [-2570, 0, 1128];                           // (milli metres: where walks over it ended in v0.1.2, test_slice stuck_repro)

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const H = await L.watchedPage(browser, srv.base, '', '', r, { title: true });
    const shot = async name => H.screenshot({ path: path.join(SHOTS, name + '.png') });
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 240000 });
    const until = async (f, frames) => { for (let k = 0; k < frames; k += 2) { if (await f()) return true; await game.frames(H, 2); } return false; };
    const byText = want => H.evaluate(want => {
      for (let i = 0, e; (e = Module._bliss_ui_at(i)) >= 0 && i < 100000; i++) { const p = Module._bliss_ui_text(e); if (p && UTF8ToString(p) === want) return e; }
      return -1;
    }, want);
    const clickOn = async e => {
      if (e === undefined || e < 0) throw new Error('a click on a node that is not there');
      const [x, y, w, h] = await H.evaluate(e => { const c = document.querySelector('canvas').getBoundingClientRect();
        return [c.left + Module._bliss_ui_rect(e, 0), c.top + Module._bliss_ui_rect(e, 1), Module._bliss_ui_rect(e, 2), Module._bliss_ui_rect(e, 3)]; }, e);
      await H.mouse.move(x + w / 2, y + h / 2); await game.frames(H, 4);
      await H.mouse.down(); await game.frames(H, 2); await H.mouse.up(); await game.frames(H, 8);
    };
    const ids = await game.ids(H, ['Title', 'Title Row 0', 'Title Row 1', 'Title Card', 'HUD Pause Card', 'HUD Pause Button 3', 'HUD Resource 0 Text', 'Librarian']);
    const shown = e => game.shown(H, e);
    if (!(await until(() => shown(ids.Title), 3600))) throw new Error('the title never showed');
    await game.frames(H, 20);
    await clickOn(ids['Title Row 1']);
    await until(() => shown(ids['Title Card']), 60);
    await H.keyboard.press('Enter');
    if (!(await until(async () => !(await shown(ids.Title)), 600))) throw new Error('NEW GAME did not start the game');
    await H.waitForTimeout(2500); await game.frames(H, 30);

    const pl = ids.Librarian;
    const where = () => game.where(H, pl);
    const held = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(UTF8ToString(Module._mm_debug_hands_text())); return m ? +m[1] : -9; });
    const teja = () => H.evaluate(e => { const p = Module._bliss_ui_text(e); return p ? UTF8ToString(p) : ''; }, ids['HUD Resource 0 Text']);
    const trap = async () => { await game.cmd(H, OP.GOTO, pl, ...IN_CHAIR); await game.frames(H, 20); };
    const walk = async (key = 'KeyW') => {
      const a = await where();
      await H.keyboard.down(key); await game.frames(H, 60); await H.keyboard.up(key); await game.frames(H, 10);
      const b = await where();
      return Math.hypot(b[0] - a[0], b[2] - a[2]);
    };
    const near = q => Math.hypot(q[0] - IN_CHAIR[0] / 1000, q[2] - IN_CHAIR[2] / 1000);
    const pause = async () => { await H.keyboard.press('Escape'); await until(() => shown(ids['HUD Pause Card']), 40); await game.frames(H, 6); };
    const freed = async (how, h0, t0, name) => {
      const gone = await until(async () => !(await shown(ids['HUD Pause Card'])), 60);
      await game.frames(H, 20);
      const q = await where(), line = (await game.hud(H)).some(s => /back on clear floor/i.test(s));
      await shot(name);
      if (gone) r.ok(`${how}: the card closes`); else r.fail(`${how}: the pause card is still up`);
      if (near(q) > 0.4 && Math.abs(q[1]) < 0.1) r.ok(`${how}: the keeper is on clear floor, ${near(q).toFixed(1)} m from the chair's trap`);
      else r.fail(`${how}: the keeper is at ${q.map(v => v.toFixed(2)).join(' ')}`);
      if (line) r.ok(`${how}: it says so`); else r.fail(`${how}: no line on the screen says so`);
      if (await held() === h0 && await teja() === t0) r.ok(`${how}: what is held and the teja are as they were`);
      else r.fail(`${how}: held ${h0} -> ${await held()}, teja ${t0} -> ${await teja()}`);
      // (any way will do: the place it last walked freely may have a wall or a door before it, and each step here walks on
      //  the same way -- W alone met one by the last of them)
      const went = {};
      for (const k of ['KeyW', 'KeyS', 'KeyA', 'KeyD']) went[k.slice(3)] = await walk(k);
      const ways = Object.entries(went).map(([k, m]) => `${k} ${m.toFixed(1)}`).join(', ');
      if (Math.max(...Object.values(went)) > 0.5) r.ok(`${how}: and walks on (metres: ${ways})`); else r.fail(`${how}: and cannot walk any way (metres: ${ways})`);
    };

    // ---- 1. in the chair, by walking ----
    const h0 = await held(), t0 = await teja();
    await trap();
    await shot('01_in_the_chair');
    const w = await walk();
    if (w > 0.5) r.ok(`in the toppled chair, W walks out of it (${w.toFixed(1)} m)`);
    else r.fail(`in the toppled chair, W goes nowhere (${w.toFixed(2)} m)`);
    // ---- 2. by a click ----
    await trap(); await pause();
    const row = await byText("I'm stuck");
    if (row < 0 || !(await shown(row))) r.fail('the pause card has no "I\'m stuck" row');
    else {
      const R = await H.evaluate(([row, card]) => [row, card].map(e => [0, 1, 2, 3].map(k => Math.round(Module._bliss_ui_rect(e, k)))), [row, ids['HUD Pause Card']]);
      if (R[0][1] >= R[1][1] && R[0][1] + R[0][3] <= R[1][1] + R[1][3]) r.ok('the row stands inside the card'); else r.fail(`the row is outside the card (${JSON.stringify(R)})`);
      await shot('02_pause_card');
      await clickOn(row);
      await freed('a click', h0, t0, '03_freed_by_a_click');
    }
    // ---- 3. by the keys ----
    await trap(); await pause();
    for (let k = 0; k < 6; k++) { await H.keyboard.press('ArrowDown'); await game.frames(H, 4); }
    await shot('04_chosen_by_the_keys');
    await H.keyboard.press('Enter'); await game.frames(H, 6);
    await freed('the keys', h0, t0, '05_freed_by_the_keys');
    // ---- 3b. by a gamepad: navigator.getGamepads stands in for one, as bliss/tests/e2e_gamepad.js's ----
    await trap(); await pause();
    await H.evaluate(() => {
      window.__pad = {};
      navigator.getGamepads = () => [{ id: 'Test pad (STANDARD GAMEPAD Vendor: 045e Product: 02ea)', index: 0, connected: true, mapping: 'standard',
        timestamp: performance.now(), axes: [0, 0, 0, 0],
        buttons: Array.from({ length: 17 }, (_, k) => ({ pressed: !!window.__pad[k], touched: !!window.__pad[k], value: window.__pad[k] ? 1 : 0 })) }];
    });
    const padTap = async k => { await H.evaluate(k => { window.__pad[k] = 1; }, k); await game.frames(H, 4); await H.evaluate(k => { window.__pad[k] = 0; }, k); await game.frames(H, 4); };
    await game.frames(H, 10);
    for (let k = 0; k < 6; k++) await padTap(13);               // (D-pad down)
    await shot('05b_chosen_by_the_pad');
    await padTap(0);                                            // (A)
    await H.evaluate(() => { navigator.getGamepads = () => []; });
    await freed('a gamepad', h0, t0, '05c_freed_by_the_pad');
    // ---- 4. saved in it, and continued ----
    await trap(); await pause();
    await clickOn(ids['HUD Pause Button 3']);
    if (!(await until(() => shown(ids.Title), 300))) r.fail('Save and quit did not come back to the title');
    else {
      await H.waitForTimeout(1500);
      await clickOn(ids['Title Row 0']);
      await until(async () => !(await shown(ids.Title)), 600);
      await H.waitForTimeout(3000); await game.frames(H, 60);
      if (near(await where()) < 0.2) r.ok('a game saved in the chair continues in the chair'); else console.log(`  (continued at ${(await where()).map(v => v.toFixed(2)).join(' ')})`);
      await pause();
      const row2 = await byText("I'm stuck");
      if (row2 < 0) r.fail('after Continue the pause card has no "I\'m stuck" row');
      else { await clickOn(row2); await freed('after Continue, a click', h0, t0, '06_freed_after_continue'); }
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
