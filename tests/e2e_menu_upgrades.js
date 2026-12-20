// THE UPGRADES MENU (U; src/mm_menu_upgrades.cpp, mm_menu_frame.cpp), in a browser.
//
// Headless MICROSOFT EDGE, the lock path stubbed (tests/lib), a keeper given some workings, steps and teja:
//   * every one of spells.json's upgrades is a node of the tree, branch by branch, with its price or "taken";
//   * NO NAME OF A WORKING NOT FOUND is in any UI node, shown or not; Novel asleep, the Novel branch does not name Novel;
//   * the mouse: a tab, a node, the button that buys (the teja goes, the step is taken), the close button;
//   * the keyboard: the arrows, Z and X, Enter, Esc (which opens no pause card), U; the keeper does not walk under it;
//   * the pad: the D-pad, LT / RT and LB / RB, A, B;
//   * no game action behind it: Q casts nothing, E and G take and drop nothing; closed, E picks up and Q casts as ever;
//   * nothing up has no size, nothing hangs off the screen, at 1920x1080 and 1280x720; the frame's time with it open.
//
//   node tests/e2e_menu_upgrades.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game, OP } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'menu_upgrades')));
const r = L.reporter();
const CARRY = 109, SHELVE = 121;                              // (src/mm_world.h OP_CARRY, OP_DEBUG_SHELVE)
const SPELLS = JSON.parse(fs.readFileSync(path.join(L.ROOT, 'project', 'data', 'spells.json'), 'utf8')).spells;
const BRANCHES = [['kindle', 'gleam', 'unveil', 'douse'], ['sift', 'gather', 'beckon', 'recall', 'mark'], ['hoist', 'satchel', 'levitate'],
                  ['mend', 'settle', 'ward', 'fasten', 'quell'], ['novel-fetch', 'novel-nose']];
const KNOWN = ['kindle', 'gleam', 'sift', 'gather', 'beckon', 'mark', 'hoist', 'satchel', 'mend'];
const TAKEN = ['kindle.reach', 'kindle.ease', 'kindle.breadth', 'gleam.reach', 'sift.reach', 'sift.ease', 'beckon.reach', 'beckon.ease',
               'beckon.breadth', 'beckon.major', 'mark.five', 'satchel.margin', 'satchel.seams', 'satchel.board', 'mend.reach', 'hoist.reach'];
const fnv = s => { let h = 0x811c9dc5; for (const b of Buffer.from(s, 'utf8')) { h ^= b; h = Math.imul(h, 0x01000193) >>> 0; } return h | 0; };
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
    const open = async () => !!(await find(/^Upgrades$/));
    const teja = async () => { const n = (await nodes(false)).filter(x => /^\d+$/.test(x.s) && x.r[1] < 100); return n.length ? Math.max(...n.map(x => +x.s)) : -1; };
    const held = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(UTF8ToString(Module._mm_debug_hands_text())); return m ? +m[1] : -9; });
    if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }
    await H.keyboard.press('Backspace');

    await H.mouse.click(960, 620); await game.frames(H, 10);
    await carry(3, KNOWN); await carry(4, TAKEN);
    await game.frames(H, 60); await key('Enter', 20);         // (Mark Shelf's learned card, put away)
    await H.evaluate(([op, e]) => Module._bliss_cmd_game(op, e, 0, 12, 0, 0), [SHELVE, pl]); await game.frames(H, 60); await H.waitForTimeout(2500);

    // ---- opened: all of it there, and nothing of what is not found ----
    // a frame's length, the middle one of 180 (the browser's own pacing: compare the two, not either with a budget)
    const frameMs = async () => { await H.waitForTimeout(1500); return H.evaluate(() => new Promise(res => { const d = []; let t = performance.now();
      const f = () => { const n = performance.now(); d.push(n - t); t = n; if (d.length >= 180) { d.sort((a, b) => a - b); res([d[90], d[178]]); } else requestAnimationFrame(f); }; requestAnimationFrame(f); })); };
    const before = await frameMs();
    await key('KeyU', 25);
    check(await open(), 'U opens the Upgrades menu');
    await shot('01_opened');
    const unfound = SPELLS.filter(s => (s.upgrades || []).length && !KNOWN.includes(s.id));
    let drawn = 0;
    const after = await frameMs();
    for (let b = 0; b < 5; b++) {
      const all = await nodes(true), shown = all.filter(n => n.v && n.s);
      const steps = all.filter(n => n.v && n.hit).length - 5 /* tabs */ - 1 /* close */ - 1 /* take */ - 1 /* the ground */;
      const want = BRANCHES[b].reduce((a, id) => a + 1 + SPELLS.find(s => s.id === id).upgrades.length, 0);
      check(steps === want, `branch ${b + 1}: ${want} nodes to choose (its workings and their steps)`, String(steps));
      drawn += steps - BRANCHES[b].length;
      const said = all.filter(n => unfound.some(s => new RegExp('\\b' + s.name + '\\b').test(n.s)));
      check(!said.length, `branch ${b + 1}: no node holds the name of a working not found`, said.map(n => n.s).join(' | ').slice(0, 200));
      const off = all.filter(n => n.v && n.s && (n.r[0] < -1 || n.r[1] < -1 || n.r[0] + n.r[2] > 1921 || n.r[1] + n.r[3] > 1081));
      check(!off.length, `branch ${b + 1}: every word on the screen`, off.map(n => n.s).join(' | '));
      if (b === 0) check(shown.some(n => n.s === 'Not yet found'), 'what is not found says so');
      await shot(`02_branch_${b + 1}`);
      await key('KeyX', 12);
    }
    check(drawn + 2 === SPELLS.reduce((a, s) => a + (s.upgrades || []).length, 0), `all the game's upgrades are in the tree (${drawn} steps and Novel's two tricks)`);
    // THE RIGHT FACE (a reused node kept its last one): the page draws each label in the family the engine has for it
    await key('KeyZ', 8); await key('KeyX', 8);
    const faces = await H.evaluate(() => { const bad = []; for (const k of Object.keys(uiFontCache)) if (uiFontCache[k] !== UTF8ToString(Module._bliss_ui_font(+k))) bad.push(k); return bad; });
    check(!faces.length, 'every label is drawn in its own face', faces.length + ' are not');
    await game.drawn(H, r, 'the Upgrades menu');

    // ---- the mouse ----
    await clickOn(/^Order$/);
    await shot('03_mouse_order');
    const t0 = await teja();
    await clickOn(/^Take it$/);
    await game.frames(H, 20);
    const t1 = await teja();
    check(t1 < t0, `the button buys: ${t0} -> ${t1} teja`);
    // (what the menu shows is not captioned over it; another sound's caption stands along the bottom)
    const caps = () => H.evaluate(() => { const s = []; for (let i = 0; i < Module._bliss_captions_count(); ++i) s.push(UTF8ToString(Module._bliss_caption_text(i))); return { s, y: Module._bliss_captions_y() }; });
    const cap = await caps();
    check(!cap.s.some(s => /grows stronger/.test(s)), 'the purchase is not captioned over the tree', cap.s.join(' | '));
    check(cap.y > 0.97, 'captions stand along the bottom while the menu is up', String(cap.y));
    await H.evaluate(() => Module.ccall('bliss_caption', 'number', ['string', 'number', 'number', 'number'], ['[a bell, low]', 0, 3000, -1]));
    await game.frames(H, 20);
    await shot('04_bought');
    // ("Now" stands only on a step that can be taken next)
    const says = async re => !!(await find(re));
    check(await says(/^Before$/) && await says(/^With this$/) && !(await says(/^Now$/)), 'the step just taken says "Before", not "Now"');
    // ---- the keyboard ----
    const name = async () => { const n = (await nodes(false)).filter(x => x.r[0] > 1390 && x.s); return n.map(x => x.s).join(' / '); };
    const a = await name(); await key('ArrowRight'); const c = await name(); await key('ArrowUp'); const d = await name();
    check(a !== c && c !== d, 'the arrows choose another step');
    const at = await game.where(H, pl);
    await H.keyboard.down('KeyW'); await game.frames(H, 40); await H.keyboard.up('KeyW'); await game.frames(H, 6);
    const went = await game.where(H, pl);
    check(Math.hypot(went[0] - at[0], went[2] - at[2]) < 0.05, 'the keeper stands still under it');
    await H.setViewportSize({ width: 1280, height: 720 }); await game.frames(H, 20); await H.waitForTimeout(600);
    await shot('05_order_720');
    const small = (await nodes(false)).filter(n => n.s && (n.r[0] < -1 || n.r[0] + n.r[2] > 1281 || n.r[1] + n.r[3] > 721));
    check(!small.length, 'it fits at 1280x720', small.map(n => n.s).join(' | '));
    await H.setViewportSize({ width: 1920, height: 1080 }); await game.frames(H, 20);
    const draw = await H.evaluate(() => { const t = performance.now(); for (let k = 0; k < 60; k++) renderBlissUI(); return (performance.now() - t) / 60; });
    r.ok(`a frame: ${before[0].toFixed(1)} ms in play (slowest ${before[1].toFixed(1)}), ${after[0].toFixed(1)} ms with the menu open (slowest ${after[1].toFixed(1)}); its drawing ${draw.toFixed(2)} ms`);
    await key('Escape', 15);
    check(!(await open()) && !(await game.shown(H, ids['HUD Pause Card'])), 'Esc closes it, and no pause card comes up');
    check(await game.shown(H, ids['HUD Menu']), 'the HUD is back');
    await key('KeyU', 15); await key('KeyB', 15);
    check(!(await open()) && !!(await find(/^In your hands$/)), 'B, from it, opens the bag instead'); await key('KeyB', 15);
    await key('KeyU', 15); await clickOn(/^Close$/);
    check(!(await open()), 'its close button closes it');
    // ---- NO GAME ACTION BEHIND IT, and each key its own again once it is closed (a key the menu had taken was lost to the game) ----
    const doing = () => H.evaluate(() => (/one-shot ([^,]+)/.exec(UTF8ToString(Module._mm_debug_hands_text())) || [])[1]);
    const casts = async () => { await H.keyboard.press('KeyQ'); for (let k = 0; k < 40; k += 2) { if (/^cast/.test(await doing() || '')) return true; await game.frames(H, 2); } return false; };
    await game.frames(H, 60);
    let book = -1;
    for (const id of ['loop-diary-of-a-june-snow.v1', 'register-of-keepers-eighth', 'register-of-keepers-ninth', 'register-of-keepers-tenth']) {
      const e = await game.byField0(H, 'MMItem', id); if (!(e >= 0)) continue;
      const q = await game.where(H, e);
      await game.standBy(H, pl, e, [q[0] + 1, 0, q[2]]); await game.frames(H, 20);
      const m = await game.where(H, pl), dx = q[0] - m[0], dy = q[1] - (m[1] + 1.6), dz = q[2] - m[2];
      await H.evaluate(([y, p]) => Module._mm_debug_look(y, p), [Math.round(Math.atan2(dx, dz) * 1000), Math.round(Math.atan2(-dy, Math.hypot(dx, dz)) * 1000)]); await game.frames(H, 20);
      await H.keyboard.press('KeyE'); await game.frames(H, 50);
      if (await held() >= 0) { book = await held(); break; }
    }
    check(book >= 0, 'in play E picks a book up');
    await key('KeyU', 20);
    const b0 = await name(), t2 = await teja();
    check(!(await casts()) && await teja() === t2 && await name() === b0, 'under the menu Q casts nothing, and changes no branch');
    await key('KeyE', 15); await key('KeyG', 15); await key('KeyR', 15);
    check(await held() === book && await name() === b0, 'E, G and R neither take, drop nor turn what is held');
    await key('KeyX', 12); const b1 = await name(); await key('KeyZ', 12); const b2 = await name();
    check(b0 && b1 !== b0 && b2 === b0, 'X goes to the next branch and Z comes back', [b0, b1, b2].join(' / '));
    await key('KeyU', 20);
    check(await casts(), 'closed, Q casts again');
    await game.frames(H, 60); await key('KeyG', 40);
    check(await held() < 0, 'and G sets the book down');
    // ---- the pad ----
    await H.evaluate(PAD);
    const press = async k => { await H.evaluate(k => __press(k, true), k); await game.frames(H, 5); await H.evaluate(k => __press(k, false), k); await game.frames(H, 12); };
    await press(15); await press(5); await press(5);          // (D-pad right: the bag; RB twice: crafting, upgrades)
    check(await open(), 'on a pad: the bag, then RB twice');
    const p0 = await name(); await press(5); const p1 = await name(); await press(12); const p2 = await name();
    check(p0 !== p1 && p1 !== p2, 'RB turns to the next branch, the D-pad moves');
    await press(7); const p3 = await name(); await press(6); const p4 = await name();
    check(p3 !== p2 && p4 !== p3, 'RT and LT turn the branches too');
    await shot('06_pad');
    await press(1);
    check(!(await open()), 'B closes it');
  } catch (e) {
    r.fail('the run stopped: ' + (e && e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
