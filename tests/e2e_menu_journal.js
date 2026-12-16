// THE JOURNAL (J; src/mm_menu_journal.cpp), in a browser.
//
// Headless MICROSOFT EDGE, the lock path stubbed (tests/lib), on Normal:
//   * it opens at the room one stands in; the pages of the leads, the lore and the workings; rooms not entered are a count;
//   * passages (pinned here by the test): on their room's page, and past one page it turns;
//   * THE KEEPER'S NOTES: typed (J, U and Q among the letters change nothing else), kept from page to page and after closing, Esc gives the
//     keys back without closing, no more than the game keeps;
//   * the hint: what it costs, offered only in the room one stands in, and paid for;
//   * the mouse, the keyboard and the pad; every word on the screen at 1920x1080 and 1280x720; the frame's time with it open.
//
//   node tests/e2e_menu_journal.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game, OP } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'menu_journal')));
const r = L.reporter();
const CARRY = 109;                                            // (src/mm_world.h OP_CARRY: 1 a passage pinned, 2 a word learned)
const doc = JSON.parse(fs.readFileSync(path.join(WEB, '..', 'generated', 'writing_data', 'facts.json'), 'utf8'));
const FACTS = (Array.isArray(doc) ? doc : doc.facts).filter(f => f.needed_in === 'vestibule').map(f => f.id);
const NOTE = 'Quiet day. Just the eleventh register left, under the jug? Ask by the U-shaped desk.';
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
    const open = async () => !!(await find(/^Everywhere$/));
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

    // the field's own words: the one node in the notes' half that holds what was typed
    const note = async () => { const n = (await nodes(false)).filter(x => x.r[0] > 1200 && x.r[2] > 500 && x.r[3] >= 80 && !/^<p=/.test(x.s) && x.hit); return n.length ? n[n.length - 1] : null; };
    const title = async () => { const n = (await nodes(false)).filter(x => x.r[0] > 520 && x.r[0] < 600 && Math.abs(x.r[1] - 192) < 14 && x.s); return n.length ? bare(n[0].s) : ''; };

    // ---- as a new game has it ----
    const before = await frameMs();
    await key('KeyJ', 25);
    check(await open(), 'J opens the Journal');
    const after = await frameMs();
    check(await title() === 'The Vestibule', 'at the room one stands in', await title());
    check(await said(/^\d+ rooms not yet entered$/) && await said(/^Leads$/) && await said(/^Lore$/) && await said(/^Workings$/), 'the rooms not entered are a count; the three pages that belong to no room');
    check(!(await said(/Commonplace/)), 'it is called the journal');
    await shot('01_opened'); await onScreen('opened');
    for (const [name, empty] of [['Leads', /^No leads yet/], ['Lore', /^Nothing here yet/], ['Workings', /^No verbs or matters yet/]]) {
      await clickOn(new RegExp('^' + name + '$'));
      check(await title() === name && await said(empty), `${name}: its page, and that it is empty`, await title());
      check(!(await said(/^Your notes$/)), `${name}: no place for notes, which belong to the rooms`);
    }
    await shot('02_workings_empty');

    // ---- the keeper's own notes ----
    await key('ArrowUp'); await key('ArrowUp'); await key('ArrowUp'); await key('ArrowUp');
    check(await title() === 'The Vestibule' && await said(/^Your notes$/), 'the arrows come back up to the room');
    await key('Enter', 12);
    await H.keyboard.type(NOTE, { delay: 15 }); await game.frames(H, 15);
    const typed = await note();
    check(!!typed && typed.s === NOTE, 'Enter, and what is typed is in the field', typed ? JSON.stringify(typed.s) : 'no field');
    check(await open() && !(await said(/change branch/)), 'J, U and Q were letters: no menu opened or closed');
    await shot('03_note');
    await key('Escape', 12);
    check(await open(), 'Esc gives the keys back, and the journal stays');
    await clickOn(/^Lore$/); await clickOn(/^The Vestibule$/);
    let again = await note(); check(!!again && again.s === NOTE, 'it is there when the page is come back to', again ? again.s : 'no field');
    await key('KeyJ', 15); check(!(await open()) && await game.shown(H, ids['HUD Menu']), 'J closes it, and the HUD is back');
    await key('KeyJ', 20); again = await note(); check(!!again && again.s === NOTE, 'and after closing and opening', again ? again.s : 'no field');
    await key('Enter', 12); await H.keyboard.press('Control+End');
    await H.evaluate(() => 0); await H.keyboard.insertText('x'.repeat(1200)); await game.frames(H, 20);
    const full = await note();
    check(!!full && full.s.length <= 1000 && await said(/^\d+ of 1000 characters$/), 'no more than a thousand characters, and it says how many', full ? String(full.s.length) : 'no field');
    await key('Escape', 12);

    // ---- passages, more than a page of them ----
    await key('KeyJ', 12); await carry(1, FACTS); await carry(2, ['draw', 'light', 'book', 'flame']); await key('KeyJ', 25);
    const notes = (await nodes(false)).map(n => /^(\d+) entries$/.exec(bare(n.s))).filter(Boolean)[0];
    check(!!notes && +notes[1] >= 10, `${notes ? notes[1] : 0} entries on the room's page`);
    const turn = async () => ((await nodes(false)).map(n => bare(n.s)).filter(s => /^\d of \d$/.test(s))[0]) || '';
    const t0 = await turn(); await shot('04_page_one'); await onScreen('a full page');
    await key('KeyX'); const t1 = await turn(); await shot('05_page_two'); await key('KeyZ'); const t2 = await turn();
    check(/^1 of [2-9]$/.test(t0) && /^2 of/.test(t1) && t2 === t0, 'X turns the page and Z turns it back', [t0, t1, t2].join(' / '));
    await clickOn(/^Workings$/); check(await said(/^Verbs: draw, light$/) && await said(/^Matters: book, flame$/), 'the words known are on the workings page');
    await clickOn(/^The Vestibule$/);

    // ---- the hint: in the room one stands in, at the game's price ----
    const offer = await find(/^(Note the next step|Mark the book that knows), \d+ teja$|^\d+ teja needed$/);
    check(!!offer, 'a hint is offered here, with what it costs', offer ? offer.s : 'none');
    await H.evaluate(([op, e]) => Module._bliss_cmd_game(op, e, 0, 12, 0, 0), [121, pl]); await game.frames(H, 80);
    const pay = await find(/^(Note the next step|Mark the book that knows), \d+ teja$/);
    if (pay) { await clickAt(pay.r[0] + pay.r[2] / 2, pay.r[1] + pay.r[3] / 2); await game.frames(H, 40);
      check(await said(/^Marked for you: /) || !(await find(new RegExp('^' + pay.s + '$'))), `"${pay.s}": paid, and the page says what came of it`); }
    else r.fail('with teja in hand no hint can be paid for');
    await shot('06_hint');
    await game.drawn(H, r, 'the Journal');
    const at = await game.where(H, pl);
    await H.keyboard.down('KeyW'); await game.frames(H, 40); await H.keyboard.up('KeyW'); await game.frames(H, 6);
    const went = await game.where(H, pl);
    check(Math.hypot(went[0] - at[0], went[2] - at[2]) < 0.05, 'the keeper stands still under it');

    // ---- small, the frame, closing, the other menus ----
    await H.setViewportSize({ width: 1280, height: 720 }); await game.frames(H, 20); await H.waitForTimeout(600);
    await shot('07_720'); await onScreen('at 1280x720', 1280, 720);
    await H.setViewportSize({ width: 1920, height: 1080 }); await game.frames(H, 20);
    r.ok(`a frame: ${before[0].toFixed(1)} ms in play (slowest ${before[1].toFixed(1)}), ${after[0].toFixed(1)} ms with the menu open (slowest ${after[1].toFixed(1)})`);
    await key('Escape', 15);
    check(!(await open()) && !(await game.shown(H, ids['HUD Pause Card'])), 'Esc closes it, and no pause card comes up');
    await key('KeyJ', 15); await key('KeyU', 15);
    check(!(await open()) && await said(/change branch/), 'U, from it, opens the upgrades instead');
    await key('KeyJ', 15); check(await open(), 'and J comes back');
    await clickOn(/^Close$/); check(!(await open()), 'its close button closes it');
    // ---- closed, each key is the game's again ----
    if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }
    await game.playKeys(H, r, pl, 'the Journal');
    // ---- the pad ----
    await H.evaluate(PAD);
    const press = async k => { await H.evaluate(k => __press(k, true), k); await game.frames(H, 5); await H.evaluate(k => __press(k, false), k); await game.frames(H, 12); };
    await press(3); check(await open(), 'on a pad: Y opens it');
    check(await said(/^D-pad chooses a page/), 'and it says the pad\'s buttons');
    const p0 = await title(); await press(13); const p1 = await title();
    check(p0 !== p1, 'the D-pad chooses another page', [p0, p1].join(' / '));
    await shot('08_pad');
    await press(5); check(!(await open()) && await said(/^In your hands$/), 'RB goes on to the bag');
    await press(1); check(!(await said(/^In your hands$/)), 'B closes it');
  } catch (e) {
    r.fail('the run stopped: ' + (e && e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
