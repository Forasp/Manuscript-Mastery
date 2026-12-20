// PLAYING BY TOUCH (docs/ui/touch.md), in headless MICROSOFT EDGE with ?nolock=1 on a page the size of a phone held sideways,
// with real touch events (the browser's own, over the debugging protocol):
//   * from the title: New Game and its card by taps alone;
//   * a drag on the right turns the view, right is right; one on the left walks, pushed to the edge it runs; both at once;
//   * a drag takes nothing; a finger held still takes nothing;
//   * a tap on a book OFF the middle of the view takes it; one on the floor sets it down there; one on its place shelves it;
//   * a tap beside the middle never asks for the pointer; the picture and the touches are the same size;
//   * the round buttons: Turn, and Crouch on and off; the keys drawn while playing are buttons ([G] sets down);
//   * held upright, the page asks to be turned;
//   * a key ends touch mode, the next finger begins it again.
// A screenshot at each step goes to --shots (default build/review-shots/touch). Fails on any console or page error, failed
// request or HTTP error (tests/lib/e2e_game.js watchedPage).
//
//   node tests/e2e_touch.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'touch')));
const EDGE = L.edge();
const r = L.reporter();
const W = 844, H_ = 390;

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const H = await L.watchedPage(browser, srv.base, '', '', r, { title: true });
    const cdp = await H.context().newCDPSession(H);
    await H.setViewportSize({ width: W, height: H_ });
    await cdp.send('Emulation.setTouchEmulationEnabled', { enabled: true, maxTouchPoints: 5 });
    const fingers = new Map();
    const send = type => cdp.send('Input.dispatchTouchEvent', { type, touchPoints: [...fingers].map(([id, p]) => ({ id, x: p[0], y: p[1] })) });
    const down = async (id, x, y) => { fingers.set(id, [x, y]); await send('touchStart'); };
    const move = async (id, x, y) => { fingers.set(id, [x, y]); await send('touchMove'); };
    const up = async id => { fingers.delete(id); await send('touchEnd'); };
    const tap = async (x, y) => { await down(1, x, y); await game.frames(H, 2); await up(1); await game.frames(H, 8); };
    const shot = async name => H.screenshot({ path: path.join(SHOTS, name + '.png') });
    const until = async (f, frames) => { for (let k = 0; k < frames; k += 2) { if (await f()) return true; await game.frames(H, 2); } return false; };
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 5, null, { timeout: 240000 });
    const ids = await game.ids(H, ['Title', 'Title Row 1', 'Title Card', 'Title Card Option 1', 'Librarian', 'Room: Vestibule']);
    const shown = n => game.shown(H, ids[n]);
    const tapOn = async n => {
      const [x, y, w, h] = await H.evaluate(e => [0, 1, 2, 3].map(k => Module._bliss_ui_rect(e, k)), ids[n]);
      await tap(x + w / 2, y + h / 2);
    };
    const size = await H.evaluate(() => { const c = canvas.getBoundingClientRect(); return [c.width, c.height, innerWidth, innerHeight]; });
    if (size[0] === size[2] && size[1] === size[3]) r.ok('the picture is as large as the page: ' + size.slice(2).join(' x ')); else r.fail('the picture is ' + size.join(' '));

    // ---- the title, by taps ----
    if (!(await until(() => shown('Title'), 3600))) throw new Error('the title never showed');
    await game.frames(H, 20);
    await shot('01_title');
    await tapOn('Title Row 1');
    if (await until(() => shown('Title Card'), 60)) r.ok('a tap on New Game opens its card'); else r.fail('a tap on New Game did nothing');
    await shot('02_card');
    await tap(12, H_ - 12);
    if (await until(async () => !(await shown('Title Card')), 60)) r.ok('a tap beside the card puts it away'); else r.fail('a tap beside the card did nothing');
    await tapOn('Title Row 1'); await until(() => shown('Title Card'), 60);
    await tapOn('Title Card Option 1');
    if (await until(async () => !(await shown('Title')), 600)) r.ok('a tap on its middle line begins the game'); else r.fail('a tap on the card did not begin the game');
    await H.waitForTimeout(2500); await game.frames(H, 30);
    await shot('03_play');

    const pl = ids.Librarian, centre = await game.where(H, ids['Room: Vestibule']);
    const held = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(UTF8ToString(Module._mm_debug_hands_text())); return m ? +m[1] : -9; });
    const look = () => H.evaluate(() => [Module._mm_debug_look_yaw() / 1000, Module._mm_debug_look_pitch() / 1000]);
    const turned = (a, b) => { let d = b - a; while (d > Math.PI) d -= 2 * Math.PI; while (d < -Math.PI) d += 2 * Math.PI; return d; };
    const device = () => H.evaluate(() => Module._bliss_input_device());
    const lookAt = async (q, off = 0) => {
      const e = await game.where(H, pl), dx = q[0] - e[0], dz = q[2] - e[2];
      await H.evaluate(([y, p]) => Module._mm_debug_look(y, p), [Math.round((Math.atan2(dx, dz) + off) * 1000), Math.round(Math.atan2(e[1] + 1.6 - q[1], Math.hypot(dx, dz)) * 1000)]);
      await game.frames(H, 12);
    };
    // where a place in the world is on the screen (the page's own view matrix)
    const onScreen = q => H.evaluate(([x, y, z]) => {
      const c = k => VP[k] * x + VP[4 + k] * y + VP[8 + k] * z + VP[12 + k];
      return c(3) > 0 ? [(c(0) / c(3) * 0.5 + 0.5) * innerWidth, (0.5 - c(1) / c(3) * 0.5) * innerHeight] : null;
    }, q);

    // ---- look and walk ----
    if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }
    const hands0 = await held();
    await H.evaluate(() => Module._mm_debug_look(0, 0)); await game.frames(H, 5);
    let a = await look();
    await down(2, 600, 200); for (let k = 1; k <= 10; k++) { await move(2, 600 + 12 * k, 200); await game.frames(H, 1); }
    await up(2); await game.frames(H, 4);
    let b = await look();
    // (yaw grows to the left; a drag to the right turns right)
    if (turned(a[0], b[0]) < -0.3 && Math.abs(b[1] - a[1]) < 0.05) r.ok(`a drag on the right turns the view (${turned(a[0], b[0]).toFixed(2)} rad)`);
    else r.fail(`a drag on the right: yaw ${a[0]} to ${b[0]}, pitch ${a[1]} to ${b[1]}`);
    const walk = async push => {
      await game.cmd(H, OP.GOTO, pl, Math.round(centre[0] * 1000), 0, Math.round(centre[2] * 1000)); await game.frames(H, 20);
      const p = await game.where(H, pl), t0 = await H.evaluate(() => Module._bliss_current_tick());
      await down(3, 150, 250); await move(3, 150, 250 - push / 2); await move(3, 150, 250 - push);
      await game.frames(H, 30);
      if (push > 60) await shot('04_run');
      const q = await game.where(H, pl), t1 = await H.evaluate(() => Module._bliss_current_tick());
      await up(3); await game.frames(H, 15);
      return Math.hypot(q[0] - p[0], q[2] - p[2]) / Math.max(1, t1 - t0);
    };
    const slow = await walk(45), fast = await walk(90);
    if (slow > 0 && fast > slow * 1.2) r.ok(`a drag on the left walks, at the edge it runs (${(slow * 1000).toFixed(0)} and ${(fast * 1000).toFixed(0)} mm a tick)`);
    else r.fail(`a drag on the left: ${slow} and ${fast} m a tick`);
    a = await look();
    const p0 = await game.where(H, pl);
    await down(4, 150, 250); await move(4, 150, 190); await down(5, 600, 200); await move(5, 560, 200);
    for (let k = 1; k <= 10; k++) { await move(5, 560 - 8 * k, 200); await game.frames(H, 2); }
    b = await look();
    const p1 = await game.where(H, pl);
    await up(4); await up(5); await game.frames(H, 10);
    if (turned(a[0], b[0]) > 0.2 && Math.hypot(p1[0] - p0[0], p1[2] - p0[2]) > 0.1) r.ok('both thumbs at once walk and look'); else r.fail('both thumbs at once: ' + [a, b, p0, p1].join(' / '));
    if (await held() === hands0) r.ok('none of the drags took anything'); else r.fail('a drag took something: ' + await held());

    // ---- a tap takes the book under the finger ----
    // (what would be under a finger: the place is off the middle, on the screen, and nothing hides it)
    let book = -1, at = null, book_rested = false;
    for (let k = 0; k < 20 && book < 0; k++) {
      const c = await H.evaluate(k => Module._mm_debug_plain_book_near(k), k);
      if (c < 0) break;
      await game.standBy(H, pl, c, centre);
      for (const off of [0.3, -0.3]) {
        const q = await game.where(H, c);
        await lookAt(q, off);
        at = await onScreen([q[0], q[1] + 0.01, q[2]]);
        if (!at || Math.abs(at[0] - W / 2) < 60 || at[0] < 10 || at[0] > W - 10 || at[1] < 10 || at[1] > H_ - 10) continue;
        await down(6, at[0], at[1]); await H.waitForTimeout(600); await game.frames(H, 4);
        const middle = await H.evaluate(() => Module._mm_debug_target());
        if (!book_rested) { book_rested = true; await shot('05_rest'); }
        await up(6); await game.frames(H, 10);
        if (await held() >= 0) throw new Error('a finger held still took ' + await held());
        if (middle === c) continue;                           // (in the middle too: it would prove nothing)
        await tap(at[0], at[1]); await game.frames(H, 30);
        if (await held() === c) { book = c; break; }
        if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }   // (its neighbour in the pile)
      }
    }
    if (book < 0) throw new Error('no tap beside the middle of the view took the book it was on');
    r.ok('a finger held still for 0.6 s takes nothing');
    r.ok(`a tap on a book ${Math.round(at[0] - W / 2)} px beside the middle takes it`);
    await shot('06_taken');

    // ---- the round buttons: Turn while a thing is held, Crouch on and off ----
    {
      // (what Turn changes is the hands' hold, OP_ROTATE: a book in both hands is shown in their pose, so its picture need not move)
      const turns = () => H.evaluate(() => Module._mm_debug_hold_turns());
      const t0 = await turns();
      await tap(W - 84 - 28, H_ - 14 - 28); await game.frames(H, 40);
      const t1 = await turns();
      if (t1 === (t0 + 1) % 24 && await held() === book) r.ok('the Turn button turns what is held a 24th of a turn'); else r.fail(`the Turn button: held ${await held()} (the book ${book}), turns ${t0} then ${t1}`);
      const eye = () => H.evaluate(() => EYE[1]);
      const e0 = await eye();
      await tap(W - 14 - 28, H_ - 14 - 28); await game.frames(H, 60);
      const e1 = await eye();
      await shot('06_crouched');
      await tap(W - 14 - 28, H_ - 14 - 28); await game.frames(H, 60);
      const e2 = await eye();
      if (e1 < e0 - 0.2 && Math.abs(e2 - e0) < 0.05) r.ok(`the Crouch button crouches until it is pressed again (the eye at ${e0.toFixed(2)}, ${e1.toFixed(2)}, ${e2.toFixed(2)} m)`);
      else r.fail(`the Crouch button: the eye at ${e0}, ${e1}, ${e2}`);
    }

    // ---- a tap on the floor sets it down there, not before the keeper ----
    {
      await game.cmd(H, OP.GOTO, pl, Math.round(centre[0] * 1000), 0, Math.round(centre[2] * 1000)); await game.frames(H, 30);
      const e = await game.where(H, pl);
      const open = [0, 1, 2, 3].map(k => [e[0] + 1.1 * Math.sin(k * 1.5708), e[1], e[2] + 1.1 * Math.cos(k * 1.5708)]);
      let best = 9;
      for (const q of open) {
        if (await held() !== book) { await game.cmd(H, OP.GRAB, pl, book); await game.frames(H, 30); }
        await lookAt(q, 0.35);
        const on = await onScreen(q);
        if (!on || on[0] < 10 || on[0] > W - 10 || on[1] < 10 || on[1] > H_ - 10) continue;
        await tap(on[0], on[1]); await game.frames(H, 60);
        const at = await game.where(H, book), off = Math.hypot(at[0] - q[0], at[2] - q[2]);
        if (await held() !== book) best = Math.min(best, off);
        await shot('06_floor');
        if (best < 0.4) break;
      }
      if (best < 0.4) r.ok(`a tap on the floor sets the book down there (${best.toFixed(2)} m off)`); else r.fail(`a tap on the floor: the book lies ${best.toFixed(2)} m off at best`);
      await game.standBy(H, pl, book, centre);
      await game.cmd(H, OP.GRAB, pl, book); await game.frames(H, 30);
      if (await held() !== book) throw new Error('the book was not taken up again');
    }

    // ---- the keys drawn while playing are buttons: the held book's [G] sets it down ----
    {
      const caps = () => H.evaluate(() => Array.from({ length: Module._mm_debug_cap_count() }, (_, i) =>
        ({ key: UTF8ToString(Module._mm_debug_cap_key(i)), x: Module._mm_debug_cap(i, 0), y: Module._mm_debug_cap(i, 1) })));
      const all = await caps(), g = all.find(c => c.key === 'G');
      await shot('07_caps');
      if (!g) r.fail('no [G] key drawn while a book is held: ' + JSON.stringify(all));
      else {
        await tap(g.x, g.y); await game.frames(H, 40);
        if (await held() !== book) r.ok(`a tap on the drawn [G] sets the book down (keys drawn: ${all.map(c => c.key).join(' ')})`);
        else r.fail(`a tap on the drawn [G] at ${g.x}, ${g.y} did nothing`);
      }
      await game.standBy(H, pl, book, centre);
      await game.cmd(H, OP.GRAB, pl, book); await game.frames(H, 30);
      if (await held() !== book) throw new Error('the book was not taken up again');
    }

    // ---- a tap shelves it ----
    const home = await H.evaluate(() => Module._mm_debug_home_slot());
    await game.standBy(H, pl, home, centre);
    const s = await game.where(H, home);
    await lookAt(s, 0.2);
    at = await onScreen(s);
    if (!at) throw new Error('the shelf is behind the keeper');
    await tap(at[0], at[1]); await game.frames(H, 40);
    await shot('08_shelved');
    const lies = await game.where(H, book), gap = Math.hypot(lies[0] - s[0], lies[1] - s[1], lies[2] - s[2]);
    if (await held() !== book && gap < 0.15) r.ok('a tap on its place puts it there'); else r.fail(`a tap on its place: held ${await held()}, the book ${gap.toFixed(2)} m from it`);

    // ---- the pause card: opened by its button, left by a tap beside it ----
    {
      const more = await game.ids(H, ['HUD Medallion Pause', 'HUD Pause Card']), med = more['HUD Medallion Pause'], card = more['HUD Pause Card'];
      const [x, y, w, h] = await H.evaluate(e => [0, 1, 2, 3].map(k => Module._bliss_ui_rect(e, k)), med);
      await tap(x + w / 2, y + h / 2);
      if (await until(() => game.shown(H, card), 60)) r.ok(`a tap on the pause button opens the card (the button is ${w.toFixed(0)} px wide)`); else r.fail('a tap on the pause button did nothing');
      await shot('09_pause');
      await tap(12, H_ - 12);
      if (await until(async () => !(await game.shown(H, card)), 60)) r.ok('a tap beside the card plays on'); else r.fail('a tap beside the pause card did nothing');
    }

    // ---- (pictures only, for the text sizes on a phone: the player's own UI scale at 1.6, in play and on the pause card) ----
    if (await H.evaluate(() => !!Module._bliss_ui_set_player_scale)) {
      await H.evaluate(() => Module._bliss_ui_set_player_scale(1.6)); await game.frames(H, 20);
      await game.standBy(H, pl, book, centre);
      await game.cmd(H, OP.GRAB, pl, book); await game.frames(H, 30);
      await shot('11_scale16_play');
      // (the buttons and the keys stand where they are drawn at any UI scale: the drawn [G] still sets the book down)
      const g = await H.evaluate(() => { for (let i = 0; i < Module._mm_debug_cap_count(); i++) if (UTF8ToString(Module._mm_debug_cap_key(i)) === 'G') return [Module._mm_debug_cap(i, 0), Module._mm_debug_cap(i, 1)]; return null; });
      if (g && g[0] > 0 && g[0] < W && g[1] > 0 && g[1] < H_) {
        await tap(g[0], g[1]); await game.frames(H, 40);
        if (await held() !== book) r.ok('at a UI scale of 1.6 the drawn [G] still sets the book down'); else r.fail(`at a UI scale of 1.6 a tap on the drawn [G] at ${g} did nothing`);
      } else r.fail('at a UI scale of 1.6 the [G] is not on the screen: ' + JSON.stringify(g));
      const more = await game.ids(H, ['HUD Medallion Pause', 'HUD Pause Card']), med = more['HUD Medallion Pause'], card = more['HUD Pause Card'];
      const [x, y, w, h] = await H.evaluate(e => [0, 1, 2, 3].map(k => Module._bliss_ui_rect(e, k)), med);
      await tap(x + w / 2, y + h / 2);
      await until(() => game.shown(H, card), 60);
      await shot('12_scale16_pause');
      await tap(12, H_ - 12);
      await until(async () => !(await game.shown(H, card)), 60);
      await H.evaluate(() => Module._bliss_ui_set_player_scale(1)); await game.frames(H, 10);
    }

    // ---- held upright: it asks to be turned, and takes the touches ----
    {
      const up_ = () => H.evaluate(() => getComputedStyle(document.getElementById('turnnote')).display !== 'none');
      const before = await up_();
      await H.setViewportSize({ width: H_, height: W }); await game.frames(H, 10);
      await shot('10_upright');
      const on = await up_();
      await H.setViewportSize({ width: W, height: H_ }); await game.frames(H, 10);
      if (!before && on && !(await up_())) r.ok('held upright the page asks to be turned, on its side it does not'); else r.fail(`the turn notice: ${before}, upright ${on}, after ${await up_()}`);
    }

    // ---- the device ----
    const asked = await H.evaluate(() => PLOCK.refused + PLOCK.requests);
    if (asked === 0) r.ok('nothing asked for the pointer'); else r.fail(`the pointer was asked for ${asked} times`);
    if (await device() === 1) r.ok('touch is the device in use'); else r.fail('device ' + await device());
    await H.keyboard.press('KeyC'); await game.frames(H, 3);
    if (await device() === 0) r.ok('a key ends touch mode'); else r.fail('a key did not end touch mode');
    await tap(700, 60);
    if (await device() === 1) r.ok('...and the next finger begins it again'); else r.fail('a finger did not begin it again');
  } catch (e) {
    r.fail('the run stopped: ' + (e && e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
