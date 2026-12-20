// RUN INFO (L; src/mm_menu_run.cpp), in a browser.
//
// Headless MICROSOFT EDGE, the lock path stubbed (tests/lib):
//   * a new run: its time, the day, the difficulty, the house; nothing restored yet, and it says so;
//   * rooms restored (OP_DEBUG_SHELVE): each in the list with its time, the count gone up; past seven, the list moves;
//   * no button to watch a run that is not finished; the time goes on while it is up;
//   * the mouse, the keyboard and the pad; every word on the screen at 1920x1080 and 1280x720; the frame's time with it open.
//
//   node tests/e2e_menu_run.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game, OP } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'menu_run')));
const r = L.reporter();
const SHELVE = 121;                                           // (src/mm_world.h OP_DEBUG_SHELVE: the room it stands in, to a percent)
const BOOKS = path.join(L.ROOT, 'writing', 'books');
const ROOMS = fs.readdirSync(BOOKS).filter(d => fs.statSync(path.join(BOOKS, d)).isDirectory() && d !== 'vestibule');
const PAD = () => {
  const p = { id: 'Xbox 360 Controller (XInput STANDARD GAMEPAD)', index: 0, connected: true, mapping: 'standard', timestamp: 0, axes: [0, 0, 0, 0],
              buttons: Array.from({ length: 17 }, () => ({ pressed: false, touched: false, value: 0 })) };
  navigator.getGamepads = () => { p.timestamp = performance.now(); return [p, null, null, null]; };
  window.__press = (k, on) => { p.buttons[k] = { pressed: on, touched: on, value: on ? 1 : 0 }; };
  dispatchEvent(new Event('gamepadconnected'));
};

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB), browser = await L.launch(L.edge());
  try {
    const H = await L.watchedPage(browser, srv.base, '', '', r, { lock: true });
    await H.setViewportSize({ width: 1920, height: 1080 });
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 5, null, { timeout: 300000 });
    await game.waitHud(H, /teja/, 90);
    await H.quiet(2500, 60000);
    const shot = name => H.screenshot({ path: path.join(SHOTS, name + '.png') });
    const check = (ok, what, more = '') => (ok ? r.ok(what) : r.fail(what + (more ? ': ' + more : '')));
    const ids = await game.ids(H, ['Librarian', 'HUD Pause Card', 'HUD Menu']), pl = ids.Librarian;
    const key = async (k, n = 10) => { await H.keyboard.press(k); await game.frames(H, n); };
    const carry = async (what, names) => { for (let i = 0; i < names.length; i += 3) await H.evaluate(([op, e, w, a, b, c]) => Module._bliss_cmd_game(op, e, w, a, b, c),
      [CARRY, pl, what, ...[0, 1, 2].map(k => names[i + k] ? fnv(names[i + k]) : 0)]); await game.frames(H, 6); };
    // what is drawn: every UI node solved and shown, with its words and its place in the page
    const nodes = all => H.evaluate(all => { const M = Module, o = [];
      for (let i = 0, e; (e = M._bliss_ui_at(i)) >= 0 && i < 100000; i++) { const p = M._bliss_ui_text(e), s = p ? UTF8ToString(p).replace(/^<p=[a-z_]+>/, '') : '';
        let v = true; for (let k = e; k > 0 && k !== 0xFFFFFFFF && v; k = M._bliss_ui_parent(k)) if (M._bliss_ui_get(k, 0) < 0.5) v = false;
        if (v || all) o.push({ e, s, v, hit: M._bliss_ui_get(e, 1) >= 0.5, r: [0, 1, 2, 3].map(k => M._bliss_ui_rect(e, k)) }); } return o; }, all);
    const find = async re => (await nodes(false)).find(n => re.test(n.s));
    const clickAt = async (x, y) => { await H.mouse.move(x, y); await game.frames(H, 4); await H.mouse.down(); await game.frames(H, 3); await H.mouse.up(); await game.frames(H, 10); };
    const clickOn = async re => { const n = await find(re); if (!n) { r.fail('nothing to click: ' + re); return; } await clickAt(n.r[0] + n.r[2] / 2, n.r[1] + n.r[3] / 2); };
    const open = async () => !!(await find(/^Rooms restored$/));
    const held = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(UTF8ToString(Module._mm_debug_hands_text())); return m ? +m[1] : -9; });
    if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }
    await H.keyboard.press('Backspace');
    await H.mouse.click(960, 620); await game.frames(H, 10);
    const onScreen = async (what, w = 1920, h = 1080) => {
      const off = (await nodes(false)).filter(n => n.s && (n.r[0] < -1 || n.r[1] < -1 || n.r[0] + n.r[2] > w + 1 || n.r[1] + n.r[3] > h + 1));
      check(!off.length, what + ': every word on the screen', off.map(n => n.s).join(' | '));
    };
    const frameMs = async () => { await H.waitForTimeout(1500); return H.evaluate(() => new Promise(res => { const d = []; let t = performance.now();
      const f = () => { const n = performance.now(); d.push(n - t); t = n; if (d.length >= 180) { d.sort((a, b) => a - b); res([d[90], d[178]]); } else requestAnimationFrame(f); }; requestAnimationFrame(f); })); };

    const texts = async () => (await nodes(false)).filter(n => n.s).map(n => n.s.replace(/<[^>]*>/g, '').trim());
    const has = async re => (await texts()).some(s => re.test(s));
    const clock = async () => { const t = (await nodes(false)).filter(n => /^\d+(:\d\d)+$/.test(n.s) && n.r[1] < 330); return t.length ? t[0].s : ''; };

    // ---- a new run ----
    await key('KeyL', 25);
    check(await open(), 'L opens the Run Info menu');
    const t0 = await clock(); await H.waitForTimeout(2500); await game.frames(H, 10); const t1 = await clock();
    check(!!t0 && t0 !== t1, 'the time goes on', `${t0} -> ${t1}`);
    check(await has(/^1, (Spring|Summer|Autumn|Winter)$/) && await has(/^(Easy|Normal|Hard)$/) && await has(/^(As built|(Set s|S)eed \d+)$/), 'the day, the difficulty and the house');
    check(await has(/^None yet\./) && await has(/^\d+ rooms to go$/), 'nothing restored yet, and it says so');
    check((await texts()).filter(s => /^\d+ of \d+$/.test(s)).length === 3, 'books, rooms and pencil notes, each of how many');
    check(!(await has(/^Watch this run/)), 'no button to watch a run that is not finished');
    await shot('01_new_run'); await onScreen('a new run');
    await key('KeyL', 15);
    check(!(await open()) && await game.shown(H, ids['HUD Menu']), 'L closes it, and the HUD is back');

    // ---- rooms restored ----
    const rows = async () => (await nodes(false)).filter(n => /^\d+(:\d\d)+\.\d$/.test(n.s)).length / 2;      // (each has two times)
    const restore = async () => { await H.evaluate(([op, e]) => Module._bliss_cmd_game(op, e, 0, 100, 0, 0), [SHELVE, pl]); await game.frames(H, 40); await H.waitForTimeout(1500); };
    await restore(); await key('Enter', 20);
    const before = await frameMs();
    await key('KeyL', 25); const after = await frameMs();
    check(await rows() === 1 && !(await has(/^None yet\./)), 'the room restored is in the list, with its time', String(await rows()));
    await shot('02_one_room');
    await key('KeyL', 15);
    let done = 1;
    for (const room of ROOMS) {                               // (a book of each room's own, where it lies: that room, shelved)
      if (done >= 9) break;
      const first = fs.readdirSync(path.join(BOOKS, room)).filter(f => f.endsWith('.yaml'))[0].slice(0, -5);
      let e = await game.byField0(H, 'MMItem', first); if (!(e >= 0)) e = await game.byField0(H, 'MMItem', first + '.v1'); if (!(e >= 0)) continue;
      const q = await game.where(H, e);
      await H.evaluate(([op, p, x, y, z]) => Module._bliss_cmd_game(op, p, x, y, z, 0), [OP.GOTO, pl, ...q.map(v => Math.round(v * 1000))]); await H.waitForTimeout(1500);
      await restore(); await key('Enter', 10);
      await key('KeyL', 25); const n = (await texts()).map(s => /^(\d+) to (\d+) of (\d+)$/.exec(s)).filter(Boolean)[0]; done = n ? +n[3] : await rows(); await key('KeyL', 15);
    }
    await key('KeyL', 25);
    const span = async () => (await texts()).find(s => /^\d+ to \d+ of \d+$/.test(s)) || '';
    check(done > 7, `${done} rooms restored: more than the list shows at once`);
    const s0 = await span(); await key('ArrowUp'); const s1 = await span(); await key('ArrowDown'); const s2 = await span();
    check(await rows() === 7 && s0 !== s1 && s0 === s2, 'the newest at first; Up and Down move it', [s0, s1, s2].join(' / '));
    await key('KeyZ'); const s3 = await span(); await key('KeyX'); const s4 = await span();
    check(/^1 to/.test(s3) && s4 === s0, 'Z goes to the first page and X comes back', [s3, s4].join(' / '));
    await shot('03_many_rooms'); await onScreen('many rooms');
    await game.drawn(H, r, 'the Run Info menu');
    const at = await game.where(H, pl);
    await H.keyboard.down('KeyW'); await game.frames(H, 40); await H.keyboard.up('KeyW'); await game.frames(H, 6);
    const went = await game.where(H, pl);
    check(Math.hypot(went[0] - at[0], went[2] - at[2]) < 0.05, 'the keeper stands still under it');
    // ---- small, the frame, closing, the other menus ----
    await H.setViewportSize({ width: 1280, height: 720 }); await game.frames(H, 20); await H.waitForTimeout(600);
    await shot('04_720'); await onScreen('at 1280x720', 1280, 720);
    await H.setViewportSize({ width: 1920, height: 1080 }); await game.frames(H, 20);
    r.ok(`a frame: ${before[0].toFixed(1)} ms in play (slowest ${before[1].toFixed(1)}), ${after[0].toFixed(1)} ms with the menu open (slowest ${after[1].toFixed(1)})`);
    await key('Escape', 15);
    check(!(await open()) && !(await game.shown(H, ids['HUD Pause Card'])), 'Esc closes it, and no pause card comes up');
    await key('KeyL', 15); await key('KeyU', 15);
    check(!(await open()) && await has(/change branch/), 'U, from it, opens the upgrades instead');
    await key('KeyL', 15); check(await open(), 'and L comes back');
    await clickOn(/^Close$/); check(!(await open()), 'its close button closes it');
    // ---- closed, each key is the game's again ----
    if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }
    await game.playKeys(H, r, pl, 'Run Info');
    // ---- the pad ----
    await H.evaluate(PAD);
    const press = async k => { await H.evaluate(k => __press(k, true), k); await game.frames(H, 5); await H.evaluate(k => __press(k, false), k); await game.frames(H, 12); };
    await press(15); await press(4); await press(4); check(await open(), 'on a pad: the bag, then LB twice, past the journal');
    const p0 = await span(); await press(12); const p1 = await span();
    check(p0 !== p1, 'the D-pad moves the list', [p0, p1].join(' / '));
    await shot('05_pad');
    await press(1); check(!(await open()), 'B closes it');
  } catch (e) {
    r.fail('the run stopped: ' + (e && e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
