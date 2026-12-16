// MARK SHELF, LEARNED AND USED AS A PLAYER WOULD (the playtest: learned without a word, and no one found how to use it).
//
// Boots a new game (title skipped) in headless MICROSOFT EDGE with ?nolock=1 and, through the game's own paths:
//   * shelves the Vestibule's loose volumes at their homes until Mark Shelf is learned (the tutorial's ten);
//   * the "learned" card shows ("You remember: Mark Shelf"), painted, and a click anywhere dismisses it;
//   * N: the HUD's spell line names Mark Shelf;
//   * looking at a shelf: the hover line offers "[RMB] mark this shelf";
//   * a right click marks it -- and the hover line then offers "[RMB] unmark this shelf";
//   * a book of that shelf set down at the keeper's feet is outlined, and back in its place is not;
//   * with the spell's last upgrade, on a gamepad: cast at the same shelf again and its bookcase is marked, then nothing.
// A screenshot at each step goes to --shots (default build/review-shots/mark_shelf). Fails on any console or page error,
// failed request or HTTP error (tests/lib/e2e_game.js watchedPage).
//
//   node tests/e2e_mark_shelf.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'mark_shelf')));
const EDGE = L.edge();
const r = L.reporter();

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const H = await L.watchedPage(browser, srv.base, '', '', r);
    const shot = async name => H.screenshot({ path: path.join(SHOTS, name + '.png') });
    await H.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    await game.waitHud(H, /teja/, 60);
    const ids = await game.ids(H, ['Librarian', 'Room: Vestibule']);
    const pl = ids.Librarian, centre = await game.where(H, ids['Room: Vestibule']);
    const homeOf = () => H.evaluate(() => Module._mm_debug_home_slot());
    const held = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(UTF8ToString(Module._mm_debug_hands_text())); return m ? +m[1] : -9; });
    const hudHas = async re => (await game.hud(H)).some(s => re.test(s));
    const waitHud = async (re, frames) => { for (let k = 0; k < frames; k += 5) { if (await hudHas(re)) return true; await game.frames(H, 5); } return false; };
    const lookAtPoint = async q => {
      const e = await game.where(H, pl);
      const dx = q[0] - e[0], dy = q[1] - (e[1] + 1.6), dz = q[2] - e[2];
      await H.evaluate(([y, p]) => Module._mm_debug_look(y, p), [Math.round(Math.atan2(dx, dz) * 1000), Math.round(Math.atan2(-dy, Math.hypot(dx, dz)) * 1000)]);
    };
    if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }

    // ---- 1. shelve until Mark Shelf is learned: the card shows ----
    let shelved = 0, lastSlot = -1, lastBook = -1, card = false, skip = 0;
    for (let attempt = 0; attempt < 40 && !card; attempt++) {
      const b = await H.evaluate(k => Module._mm_debug_plain_book_near(k), skip);
      if (b < 0) break;
      await game.standBy(H, pl, b, centre);
      await game.cmd(H, OP.GRAB, pl, b); await game.frames(H, 30);
      const h = await homeOf();
      if (h < 0) { skip++; await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 20); continue; }
      await game.standBy(H, pl, h, centre);
      await game.cmd(H, OP.PLACE, pl, h); await game.frames(H, 40);
      if (await held() >= 0) { skip++; await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 20); continue; }
      shelved++; lastSlot = h; lastBook = b;
      card = await waitHud(/You remember: Mark Shelf/, 60);
    }
    if (card) {
      // (said once: the co-op template in the scene learned it too, and said so under the keeper's own line)
      const said = (await game.hud(H)).join('\n').split('You know Mark Shelf.').length - 1;
      if (said <= 1) r.ok(`"You know Mark Shelf." is said once, not twice (${said} on the screen)`);
      else r.fail(`"You know Mark Shelf." is on the screen ${said} times`);
    }
    if (card) r.ok(`after ${shelved} books shelved, the learned card shows: "You remember: Mark Shelf"`);
    else r.fail(`no learned card after ${shelved} books shelved`);
    await game.frames(H, 10);
    await shot('01_learned_card');
    // DRAWN, not only up (the first card had its text and its visible flag and no size at all, and this test passed): the
    // card has a card's size, all of it is on the screen, and each line of it lies inside it with text that fits its box
    const CARD = [21, 19, 15];                                // (the card's ground, mm_settings.cpp lp_build: 0.082 0.075 0.059)
    let cardRect = null;
    if (card) {
      const m = await H.evaluate(() => {
        const M = Module, rect = e => [0, 1, 2, 3].map(k => M._bliss_ui_rect(e, k));
        let title = -1;
        for (let i = 0, e; (e = M._bliss_ui_at(i)) >= 0 && i < 100000 && title < 0; i++) {
          const p = M._bliss_ui_text(e);
          if (p && /^You remember: Mark Shelf/.test(UTF8ToString(p))) title = e;
        }
        if (title < 0) return null;
        const cardNode = M._bliss_ui_parent(title), kids = [];
        for (let i = 0, e; (e = M._bliss_ui_at(i)) >= 0 && i < 100000; i++)
          if (M._bliss_ui_parent(e) === cardNode) {
            const p = M._bliss_ui_text(e);
            // (wrapped text on one page: more than one and its last lines are not shown)
            kids.push({ text: p ? UTF8ToString(p).slice(0, 60) : '', rect: rect(e), pages: M._bliss_ui_rich_page_count ? M._bliss_ui_rich_page_count(e) : 1 });
          }
        const c = document.querySelector('canvas').getBoundingClientRect();
        return { card: rect(cardNode), kids, screen: [c.width, c.height] };
      });
      console.log(`  (the card: ${JSON.stringify(m)})`);
      const inside = (a, b) => a[0] >= b[0] - 1 && a[1] >= b[1] - 1 && a[0] + a[2] <= b[0] + b[2] + 1 && a[1] + a[3] <= b[1] + b[3] + 1;
      if (m && m.card[2] > 300 && m.card[3] > 120 && inside(m.card, [0, 0, ...m.screen])) r.ok(`the card is drawn, ${Math.round(m.card[2])} x ${Math.round(m.card[3])} px, on the screen`);
      else r.fail(`the card is not drawn on the screen (${m ? m.card.map(Math.round) : 'not found'})`);
      if (m) {
        const c = await H.evaluate(() => { const q = document.querySelector('canvas').getBoundingClientRect(); return [q.left, q.top]; });
        cardRect = [c[0] + m.card[0], c[1] + m.card[1], m.card[2], m.card[3]];
        const share = await game.painted(H, cardRect, CARD);
        if (share > 0.6) r.ok(`the card is PAINTED: ${Math.round(share * 100)} % of its place is the card's ground`);
        else {
          r.fail(`the card is not painted: only ${Math.round(share * 100)} % of its place is the card's ground (01_learned_card.png)`);
          // EVERY WAY A PANEL WITH A SIZE CAN FAIL TO DRAW, in this one run, the pause card (which does draw) beside it: each
          // node from it to its canvas and each child -- every UI field (visible, colours and their alpha, image, text size,
          // rotation ..), its rectangle, its place in the solved (drawn) list, what is over it there, and the exclusive canvas
          const dump = await H.evaluate(title => {
            const M = Module, order = [];
            for (let i = 0, e; (e = M._bliss_ui_at(i)) >= 0 && i < 100000; i++) order.push(e);
            const name = e => UTF8ToString(M._bliss_object_name(e)) || '#' + e, rect = e => [0, 1, 2, 3].map(k => Math.round(M._bliss_ui_rect(e, k)));
            const one = e => ({ node: name(e), id: e, at: order.indexOf(e), rect: rect(e), text: (p => p ? UTF8ToString(p).slice(0, 30) : '')(M._bliss_ui_text(e)),
                                image: (p => p ? UTF8ToString(p) : '')(M._bliss_ui_image(e)), fields: Array.from({ length: 70 }, (_, f) => +M._bliss_ui_get(e, f).toFixed(3)).join(' ') });
            const chain = e => { const out = []; for (let k = e; k > 0 && k !== 0xFFFFFFFF && out.length < 8; k = M._bliss_ui_parent(k)) out.push(one(k)); return out; };
            const t = order.find(e => { const p = M._bliss_ui_text(e); return p && UTF8ToString(p).startsWith(title); });
            const card = t === undefined ? -1 : M._bliss_ui_parent(t), pause = order.find(e => name(e) === 'HUD Pause Card');
            const q = card < 0 ? [0, 0, 0, 0] : rect(card), hit = b => b[0] < q[0] + q[2] && b[1] < q[1] + q[3] && b[0] + b[2] > q[0] && b[1] + b[3] > q[1];
            return { nodes: order.length, card: card < 0 ? [] : chain(card), children: order.filter(e => M._bliss_ui_parent(e) === card).map(one),
                     over: order.slice(order.indexOf(card) + 1).filter(e => M._bliss_ui_parent(e) !== card && hit(rect(e))).slice(0, 12).map(e => `${name(e)} ${rect(e).join(' ')}`),
                     pause: pause === undefined ? 'not in the list' : chain(pause) };
          }, 'You remember: Mark Shelf');
          console.log('  (the card, undrawn: ' + JSON.stringify(dump, null, 1) + ')');
        }
      }
      const bad = m ? m.kids.filter(k => k.rect[2] < 40 || k.rect[3] < 12 || k.pages > 1 || !inside(k.rect, m.card)) : [];
      if (m && m.kids.length >= 4 && !bad.length) r.ok('its title, line, how-to and button all lie inside it, their text whole');
      else r.fail(`the card's parts: ${m ? m.kids.length : 0} of 4, out of it or cut: ${JSON.stringify(bad)}`);
    }
    if (card) {
      await game.frames(H, 40);                               // (past the half second in which a click is still the shelving's)
      await H.mouse.click(640, 600);                          // a click on nothing: any click will do
      let gone = false;                                       // (up to 60 frames: a wait counted in game frames, not paint)
      // (the card's text stays set when it is hidden: is the node SHOWN, every parent with it -- game.shown)
      const cardText = await H.evaluate(() => {
        for (let i = 0, e; (e = Module._bliss_ui_at(i)) >= 0 && i < 100000; i++) {
          const p = Module._bliss_ui_text(e);
          if (p && /^You remember: Mark Shelf/.test(UTF8ToString(p))) return e;
        }
        return -1;
      });
      for (let k = 0; k < 12 && !gone; k++) { await game.frames(H, 5); gone = cardText < 0 || !(await game.shown(H, cardText)); }
      const left = cardRect ? await game.painted(H, cardRect, CARD) : 1;
      if (gone && left < 0.3) r.ok(`a click anywhere dismisses the card (${Math.round(left * 100)} % of its place still that dark)`);
      else r.fail('a click did not dismiss the learned card');
    }

    // (any click dismisses it too, mm_settings.cpp learned_popup_frame: shown once a keeper a save, so one way is run here)
    // ---- 2. N: the spell line names it ----
    await H.keyboard.press('KeyN'); await game.frames(H, 10);
    if (await waitHud(/Spell: Mark Shelf/, 30)) r.ok('N: the spell line names Mark Shelf');
    else r.fail(`N: no "Spell: Mark Shelf" on the HUD (${(await game.hud(H)).join(' | ').slice(0, 300)})`);
    await shot('02_spell_line');

    // ---- 3. look at a shelf: the offer; right click: marked ----
    if (lastSlot < 0) r.fail('no shelf to look at');
    else {
      // (the pointer to where the right click will be BEFORE the look is set: it is free here, and a right button held turns
      //  the view by the mouse's movement in the same frame -- a jump just before the click swung it to the shelf above)
      await H.mouse.move(640, 360); await game.frames(H, 20);
      await game.standBy(H, pl, lastSlot, centre);
      await lookAtPoint(await game.where(H, lastSlot)); await game.frames(H, 10);
      if (await waitHud(/\[RMB\] mark this shelf/, 30)) r.ok('looking at a shelf, the hover line offers "[RMB] mark this shelf"');
      else r.fail(`looking at a shelf: no "[RMB] mark this shelf" (${(await game.hud(H)).join(' | ').slice(0, 300)})`);
      await shot('03_offer');
      // (down and up where the pointer already is: mouse.click would send a move first)
      await H.mouse.down({ button: 'right' }); await game.frames(H, 2); await H.mouse.up({ button: 'right' }); await game.frames(H, 10);
      const isMarked = await H.evaluate(() => Module._mm_debug_mark_case(0));        // (nothing is said: the prompt and the outlines show it)
      if (isMarked === 1) r.ok('a right click marks the shelf');
      else r.fail(`a right click: marked ${isMarked} (${(await game.hud(H)).join(' | ').slice(0, 300)})`);
      if (await waitHud(/\[RMB\] unmark this shelf/, 30)) r.ok('...and the hover line now offers "[RMB] unmark this shelf"');
      else r.fail('...the hover line does not offer the unmark');
      await shot('04_marked');

      // ---- 4. its books: outlined while they are not home ----
      const lines = () => H.evaluate(() => [Module._mm_debug_mark_glow(), Module._bliss_render_outline_set_count()]);
      const waitLines = async (ok, frames) => { let v = await lines(); for (let k = 0; k < frames && !ok(v); k += 5) { await game.frames(H, 5); v = await lines(); } return v; };
      const home = await lines();
      await game.cmd(H, OP.GRAB, pl, lastBook); await game.frames(H, 60);
      await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 60);
      const out = await waitLines(v => v[0] > home[0], 240);
      await lookAtPoint(await game.where(H, lastBook)); await game.frames(H, 20);
      await shot('05_outlined');
      if (out[0] === home[0] + 1 && out[1] === out[0]) r.ok(`a book of the marked shelf set down at the keeper's feet is outlined (${home[0]} -> ${out[0]} books)`);
      else r.fail(`the marked shelf's book on the floor: ${out[0]} books marked (want ${home[0] + 1}), ${out[1]} outlines`);
      await game.standBy(H, pl, lastBook, centre);
      await game.cmd(H, OP.GRAB, pl, lastBook); await game.frames(H, 30);
      await game.standBy(H, pl, lastSlot, centre);
      await game.cmd(H, OP.PLACE, pl, lastSlot);
      const back = await waitLines(v => v[0] === home[0] && v[1] === home[0], 240);
      if (back[0] === home[0] && back[1] === home[0]) r.ok('...and back in its place it is not');
      else r.fail(`back in its place: ${back[0]} books marked (want ${home[0]}), ${back[1]} outlines`);

      // ---- 5. with its last upgrade, on a gamepad: the shelf (marked above), its bookcase, nothing, the shelf again ----
      await H.evaluate(() => {
        Module._mm_debug_mark_case(1);
        window.__pad = {};
        navigator.getGamepads = () => [{ id: 'Test pad (STANDARD GAMEPAD Vendor: 045e Product: 02ea)', index: 0, connected: true, mapping: 'standard',
          timestamp: performance.now(), axes: [0, 0, 0, 0],
          buttons: Array.from({ length: 17 }, (_, k) => ({ pressed: !!window.__pad[k], touched: !!window.__pad[k], value: window.__pad[k] ? 1 : 0 })) }, null, null, null];
      });
      await lookAtPoint(await game.where(H, lastSlot)); await game.frames(H, 10);
      const padPress = async b => {
        await H.evaluate(b => { window.__pad[b] = 1; }, b); await game.frames(H, 4);
        await H.evaluate(b => { window.__pad[b] = 0; }, b); await game.frames(H, 10);
      };
      const marked = () => H.evaluate(() => Module._mm_debug_mark_case(0));
      const CAST = 14;                                        // (D-pad Left)
      for (const [now, next, name] of [[2, /unmark this bookcase/, 'the whole bookcase'], [0, /mark this shelf/, 'nothing'], [1, /mark the whole bookcase/, 'the shelf'], [2, /unmark this bookcase/, 'the whole bookcase']]) {
        await padPress(CAST);
        const at = await marked();
        if (at === now && await waitHud(next, 30)) r.ok(`D-pad Left at the shelf: ${name} is marked, and the line offers the next step`);
        else r.fail(`D-pad Left at the shelf: marked ${at} (want ${now}: ${name}); the HUD: ${(await game.hud(H)).join(' | ').slice(0, 300)}`);
        await shot(`06_case_${now}`);
      }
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
