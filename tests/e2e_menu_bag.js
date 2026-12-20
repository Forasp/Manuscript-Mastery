// THE BAG MENU (B; src/mm_menu_bag.cpp), in a browser.
//
// Headless MICROSOFT EDGE, the lock path stubbed (tests/lib), a keeper given a bag of seven and some of the house's books:
//   * no bag yet: it says so, and names no satchel; then twelve places: filled, empty, and needing an upgrade;
//   * the longest title: cut on its card before its volume's number, whole beside it; a book not read keeps its author and date;
//   * taking out and putting in, by the button, Enter and P; a button that would be refused is off and says why;
//   * the mouse, the keyboard and the pad; every word on the screen at 1920x1080 and 1280x720; the frame's time with it open.
//
//   node tests/e2e_menu_bag.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game, OP } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'menu_bag')));
const r = L.reporter();
const CARRY = 109, PUT = 112, PLACES = 7;                     // (src/mm_world.h OP_CARRY, OP_BAG_PUT)
const LONG = 'the-statistical-account-of-kilcolm-3.v19', AUTHOR = /Gavin Smail|Kirkcudbright, 1794/;      // (the house's longest title)
const NEAR = fs.readdirSync(path.join(L.ROOT, 'writing', 'books', 'vestibule')).filter(f => f.endsWith('.yaml')).map(f => f.slice(0, -5));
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
    const open = async () => !!(await find(/^In your hands$/));
    const held = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(UTF8ToString(Module._mm_debug_hands_text())); return m ? +m[1] : -9; });
    if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }
    await H.keyboard.press('Backspace');
    await H.mouse.click(960, 620); await game.frames(H, 10);
    const bare = s => s.replace(/<[^>]*>/g, '').trim();
    const said = async re => (await nodes(false)).some(n => re.test(bare(n.s)));
    const count = async re => (await nodes(false)).filter(n => re.test(bare(n.s))).length;
    const onScreen = async (what, w = 1920, h = 1080) => {
      const off = (await nodes(false)).filter(n => n.s && (n.r[0] < -1 || n.r[1] < -1 || n.r[0] + n.r[2] > w + 1 || n.r[1] + n.r[3] > h + 1));
      check(!off.length, what + ': every word on the screen', off.map(n => n.s).join(' | '));
    };
    const frameMs = async () => { await H.waitForTimeout(1500); return H.evaluate(() => new Promise(res => { const d = []; let t = performance.now();
      const f = () => { const n = performance.now(); d.push(n - t); t = n; if (d.length >= 180) { d.sort((a, b) => a - b); res([d[90], d[178]]); } else requestAnimationFrame(f); }; requestAnimationFrame(f); })); };

    // ---- no bag yet ----
    await key('KeyB', 25);
    check(await open() && await count(/^You have no bag yet$/) >= 1, 'B opens the Bag menu; with no bag it says so');
    const names = (await nodes(true)).filter(n => /satchel/i.test(n.s) && n.v);
    check(!names.length, 'and names no satchel', names.map(n => n.s).join(' | '));
    await shot('01_no_bag');
    await key('KeyB', 15);
    check(!(await open()) && await game.shown(H, ids['HUD Menu']), 'B closes it, and the HUD is back');

    // ---- a bag of seven, and four books in it: the longest title first ----
    await H.evaluate(([op, e, n]) => Module._bliss_cmd_game(op, e, 6, n, 0, 0), [CARRY, pl, PLACES]); await game.frames(H, 10);
    const take = async id => {
      const e = await game.byField0(H, 'MMItem', id); if (e === undefined || e === null || e < 0) return false;
      const q = await game.where(H, e); if (!q || !isFinite(q[0])) return false;
      await game.cmd(H, OP.GOTO, pl, Math.round(q[0] * 1000), Math.round(Math.max(0, q[1] - 1) * 1000), Math.round(q[2] * 1000)); await H.waitForTimeout(800);
      await game.frames(H, 20); await game.cmd(H, OP.GRAB, pl, e); await game.frames(H, 40);
      return await held() === e;
    };
    const home = await game.where(H, pl);
    let inBag = 0;
    const bag = async id => { if (!(await take(id))) return false; await game.cmd(H, PUT, pl, -1); await game.frames(H, 20); if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 20); return false; } inBag++; return true; };
    check(await bag(LONG), 'the book with the longest title goes in the bag');
    await game.cmd(H, OP.GOTO, pl, ...home.map(v => Math.round(v * 1000))); await H.waitForTimeout(3000);
    for (const id of NEAR) { if (inBag >= 4) break; (await bag(id)) || (await bag(id + '.v1')); }
    check(inBag === 4, 'four books are in it', String(inBag));
    await key('Enter', 20);
    const before = await frameMs();
    await key('KeyB', 25);
    const after = await frameMs();
    check(await said(new RegExp(`^${inBag} of ${PLACES} places filled$`)), `${inBag} of ${PLACES} places filled`);
    check(await count(/^Empty$/) === PLACES - inBag && await count(/^Needs a satchel upgrade$/) === 12 - PLACES, 'the empty places, and those that need an upgrade');
    const titles = (await nodes(false)).map(n => ({ s: bare(n.s), r: n.r })).filter(n => /^The Statistical Account/.test(n.s));
    check(titles.some(n => n.r[0] < 1390 && /\u2026, III\.19$/.test(n.s)), 'on its card the longest title is cut before its volume number', titles.map(n => n.s).join(' | '));
    check(titles.some(n => n.r[0] > 1390 && /Parishioners, III\.19$/.test(n.s)), 'beside it, it is whole');
    check(!(await said(AUTHOR)) && await said(/^Read it to learn more about it\.$/) && await said(/^\? /), 'not read yet: no author, no date, "?" for its stratum');
    await shot('02_bag'); await onScreen('the bag');
    await game.drawn(H, r, 'the Bag menu');
    // ---- out and in ----
    await clickOn(/^Take it out$/); await game.frames(H, 20);
    check(await said(new RegExp(`^${inBag - 1} of`)) && await held() >= 0, 'the button takes it out, into the hands');
    check(await said(/^Your hands are full$/), 'then the hands are full, and the button says so');
    await shot('03_in_hand');
    await key('KeyP', 25);
    check(await said(new RegExp(`^${inBag} of`)) && await held() < 0, 'P puts it back');
    check(await said(/^Nothing to put in$/), 'with nothing in hand that button says so');
    const full = async () => (await nodes(false)).filter(n => n.r[0] > 1390 && n.s).map(n => bare(n.s)).join(' / ');
    await key('ArrowLeft'); await key('ArrowLeft'); await key('ArrowLeft');
    const a = await full(); await key('ArrowRight'); const b = await full();
    check(a !== b, 'the arrows choose another');
    await key('Enter', 25);
    check(await held() >= 0, 'Enter takes it out');
    await key('ArrowDown'); check(await count(/^Put it in the bag$/) === 2, 'Down goes to the hands');
    await key('Enter', 25);
    check(await held() < 0 && await said(new RegExp(`^${inBag} of`)), 'and Enter there puts it in');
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
    await key('KeyB', 15); await key('KeyY', 15);
    check(!(await open()) && !!(await find(/^Your materials$/)), 'Y, from it, opens crafting instead');
    await key('KeyB', 15); check(await open(), 'and B comes back');
    await clickOn(/^Close$/); check(!(await open()), 'its close button closes it');
    // ---- closed, each key is the game's again ----
    if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }
    await game.playKeys(H, r, pl, 'the Bag');
    // ---- the pad ----
    await H.evaluate(PAD);
    const press = async k => { await H.evaluate(k => __press(k, true), k); await game.frames(H, 5); await H.evaluate(k => __press(k, false), k); await game.frames(H, 12); };
    await press(15); check(await open(), 'on a pad: D-pad right opens it');
    const p0 = await full(); await press(15); await press(14); await press(15); const p1 = await full();
    check(p0 !== p1 || inBag < 2, 'the D-pad chooses');
    await press(0); check(await held() >= 0, 'A takes it out');
    await press(13); await press(0); await game.frames(H, 10); check(await held() < 0, 'Down to the hands, and A puts it in');
    await shot('05_pad');
    await press(5); check(!(await open()) && !!(await find(/^Your materials$/)), 'RB goes on to crafting');
    await press(1);
    check(!(await find(/^Your materials$/)), 'B closes it');
  } catch (e) {
    r.fail('the run stopped: ' + (e && e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
