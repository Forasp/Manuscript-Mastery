// THE CRAFTING MENU (Y; src/mm_menu_crafting.cpp), in a browser.
//
// Headless MICROSOFT EDGE, the lock path stubbed (tests/lib), a keeper given some words, recipes and teja:
//   * NOTHING NAMES WHAT IS NOT LEARNED: no word, working or recipe of its own in any UI node; the unlearned recipes are a count;
//   * a pair not tried says only that; tried, it is found and named, or failed and remembered, and the button goes off;
//   * the twelve materials, at 0 too; a recipe's needs against what there is; refining at the desk, and not away from it;
//   * the mouse, the keyboard and the pad; every word on the screen at 1920x1080 and 1280x720; the frame's time with it open.
//
//   node tests/e2e_menu_crafting.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game, OP } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'menu_crafting')));
const r = L.reporter();
const CARRY = 109, SHELVE = 121;                              // (src/mm_world.h OP_CARRY, OP_DEBUG_SHELVE)
const BOOK = JSON.parse(fs.readFileSync(path.join(L.ROOT, 'project', 'data', 'spells.json'), 'utf8'));
const DATA = path.join(L.ROOT, 'project', 'data');
const RECIPES = fs.readdirSync(DATA, { recursive: true }).map(String).filter(f => f.endsWith('.json'))
  .flatMap(f => { const d = JSON.parse(fs.readFileSync(path.join(DATA, f), 'utf8')); return Array.isArray(d.recipes) ? d.recipes : []; });
const VERBS = ['draw', 'light', 'join', 'lift'], MATTERS = ['book', 'flame', 'thread', 'dust'];
const works = (v, m) => BOOK.spells.find(s => s.parts && s.parts[0] === v && s.parts[1] === m);
const pairs = VERBS.flatMap(v => MATTERS.map(m => [v, m]));
const GOOD = pairs.find(p => works(...p)), BAD = pairs.find(p => !works(...p) && p[0] !== GOOD[0]);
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
    const ids = await game.ids(H, ['Librarian', 'HUD Pause Card', 'HUD Menu', 'Circulation Desk']), pl = ids.Librarian;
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
    const open = async () => !!(await find(/^Your materials$/));
    const held = () => H.evaluate(() => { const m = /held (-?\d+)/.exec(UTF8ToString(Module._mm_debug_hands_text())); return m ? +m[1] : -9; });
    if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }
    await H.keyboard.press('Backspace');
    await H.mouse.click(960, 620); await game.frames(H, 10);
    const word = w => new RegExp('^' + w + '$');
    const onScreen = async (what, w = 1920, h = 1080) => {
      const off = (await nodes(false)).filter(n => n.s && (n.r[0] < -1 || n.r[1] < -1 || n.r[0] + n.r[2] > w + 1 || n.r[1] + n.r[3] > h + 1));
      check(!off.length, what + ': every word on the screen', off.map(n => n.s).join(' | '));
    };
    const unsaid = async (what, names) => {                   // (in any node, shown or not)
      const all = await nodes(true), said = all.filter(n => names.some(s => new RegExp('(^|[^A-Za-z])' + s.replace(/[.*+?^${}()|[\]\\]/g, '\\$&') + '($|[^A-Za-z])').test(n.s)));
      check(!said.length, `${what}: nothing names what is not learned`, said.map(n => n.s).join(' | ').slice(0, 200));
    };
    const frameMs = async () => { await H.waitForTimeout(1500); return H.evaluate(() => new Promise(res => { const d = []; let t = performance.now();
      const f = () => { const n = performance.now(); d.push(n - t); t = n; if (d.length >= 180) { d.sort((a, b) => a - b); res([d[90], d[178]]); } else requestAnimationFrame(f); }; requestAnimationFrame(f); })); };

    // ---- with nothing learned ----
    await key('KeyY', 25);
    check(await open(), 'Y opens the Crafting menu');
    check((await nodes(false)).filter(n => n.s === 'unknown').length === BOOK.spell_parts.length, 'no word known: every one of them is "unknown"');
    check(!!(await find(/^Nothing to compose yet$/)), 'and there is nothing to compose');
    await shot('01_nothing_known');
    await key('KeyX', 12);
    check(!!(await find(new RegExp('^' + RECIPES.length + ' recipes, none learned yet'))), `the ${RECIPES.length} recipes are a count`);
    await unsaid('recipes', RECIPES.map(x => x.name));
    await key('KeyY', 15);
    check(!(await open()) && await game.shown(H, ids['HUD Menu']), 'Y closes it, and the HUD is back');

    // ---- some words and teja ----
    await carry(2, [...VERBS, ...MATTERS]);
    await H.evaluate(([op, e]) => Module._bliss_cmd_game(op, e, 0, 12, 0, 0), [SHELVE, pl]); await game.frames(H, 60); await H.waitForTimeout(2500);
    await key('Enter', 20);                                   // (a learned card, if one came)
    const before = await frameMs();
    await key('KeyY', 20); await clickOn(/^Compose$/);
    const unknownWords = BOOK.spell_parts.filter(p => !VERBS.includes(p.id) && !MATTERS.includes(p.id)).map(p => p.name);
    const choose = async ([v, m]) => { await clickOn(word(v)); await clickOn(word(m)); };
    const button = re => find(re);
    await choose(GOOD);
    check(!!(await find(/^Not tried yet$/)), `${GOOD.join(' + ')}: "Not tried yet"`);
    check(!(await nodes(true)).some(n => new RegExp('\\b' + works(...GOOD).name + '\\b').test(n.s)), 'and nothing says what it would be');
    const said = (await nodes(false)).filter(n => n.s).map(n => n.s);
    check(!said.some(s => unknownWords.includes(s)), 'the words not learned are not named', said.filter(s => unknownWords.includes(s)).join(' | '));
    await unsaid('compose', BOOK.spells.filter(s => s.parts).map(s => s.name));
    await shot('02_untried');
    await onScreen('compose');
    const after = await frameMs();
    // the button is the lowest "Compose" (the other is the tab)
    const doIt = async () => { const n = (await nodes(false)).filter(x => x.s === 'Compose').sort((a, b) => b.r[1] - a.r[1])[0]; await clickAt(n.r[0] + n.r[2] / 2, n.r[1] + n.r[3] / 2); await game.frames(H, 20); };
    await doIt();
    check(!!(await button(/^You know this$/)) && !!(await find(word(works(...GOOD).name))), `composed, it is ${works(...GOOD).name}`);
    await shot('03_found');
    await choose(BAD); await doIt();
    check(!!(await find(/^Not a working$/)) && !!(await button(/^Tried$/)), `${BAD.join(' + ')}: not a working, and it is remembered as tried`);
    await shot('04_failed');
    // the menu alone gives the house's answer (no message repeats it): a pair with an answer of its own, whole, and a working no book suggests
    const dud = [].concat(BOOK.spell_duds)[0], alone = BOOK.spells.find(s => s.found && s.parts);
    await key('KeyY', 12); await carry(2, [...dud.parts, ...alone.parts]); await key('KeyY', 15);
    await choose(dud.parts); await doIt();
    const bare = s => s.replace(/<[^>]*>/g, '').trim();
    check((await nodes(false)).some(n => bare(n.s) === dud.text), `${dud.parts.join(' + ')}: its own answer, in full`);
    await shot('04b_own_answer');
    await choose(alone.parts); await doIt();
    check(!!(await find(word(alone.name))) && (await nodes(false)).some(n => /No book taught you this one\.$/.test(bare(n.s))), `${alone.name}: the menu says no book taught it`);
    await shot('04c_own_find');
    // ---- the keyboard ----
    const sum = async () => ((await find(/^[A-Z][a-z]+ \+ [a-z]+$/)) || {}).s;
    const a = await sum(); await key('ArrowUp'); await key('ArrowLeft'); const b = await sum(); await key('ArrowDown'); await key('ArrowRight'); const c = await sum();
    check(a !== b && b !== c, 'the arrows choose a verb, then a matter', [a, b, c].join(', '));
    // no game action behind it: Q casts nothing, and changes neither the page nor the pair
    const s0 = await sum(), doing = () => H.evaluate(() => (/one-shot ([^,]+)/.exec(UTF8ToString(Module._mm_debug_hands_text())) || [])[1]);
    await H.keyboard.press('KeyQ'); let cast = false; for (let k = 0; k < 40; k += 2) { cast = cast || /^cast/.test(await doing() || ''); await game.frames(H, 2); }
    await key('KeyE', 12);
    check(!cast && await sum() === s0, 'Q casts nothing under it, and E does nothing');
    const at = await game.where(H, pl);
    await H.keyboard.down('KeyW'); await game.frames(H, 40); await H.keyboard.up('KeyW'); await game.frames(H, 6);
    const went = await game.where(H, pl);
    check(Math.hypot(went[0] - at[0], went[2] - at[2]) < 0.05, 'the keeper stands still under it');
    // ---- recipes: one learned, then all ----
    await key('KeyY', 12);
    await carry(0, ['recipe-mended-book']); await key('KeyY', 15); await clickOn(/^Recipes$/);
    const first = RECIPES.find(x => x.id === 'bindery.mend');
    check(!!(await find(word(first.name))), 'a recipe learned is a row of its own');
    check(!!(await find(/^Paste \d+ \/ \d+$/)), 'with what it takes, against what there is');
    check(!!(await find(new RegExp('^' + (RECIPES.length - 1) + ' more recipes, not yet learned'))), 'the rest are a count');
    await unsaid('recipes', RECIPES.filter(x => x !== first).map(x => x.name));
    await shot('05_recipes_one');
    await key('KeyY', 12);
    const facts = []; const walk = o => { if (o && typeof o === 'object') for (const [k, v] of Object.entries(o)) { if (k === 'knows') facts.push(...[].concat(v)); else walk(v); } };
    RECIPES.forEach(x => walk(x.needs)); await carry(0, facts.filter(f => typeof f === 'string'));
    await key('KeyY', 15); await game.frames(H, 30);
    // (a recipe told by a book read, or by a thing found, is not learned this way)
    const taught = RECIPES.filter(x => x.needs && !JSON.stringify(x.needs).includes('"read"'));
    const missing = []; for (const x of taught) if (!(await find(word(x.name.replace(/[.*+?]/g, '\\$&'))))) missing.push(x.name);
    check(taught.length >= 2 && !missing.length, `the ${taught.length} recipes taught by a fact are rows`, missing.join(', '));
    check(!!(await find(new RegExp('^' + (RECIPES.length - taught.length) + ' more recipes, not yet learned'))), 'the others are still a count');
    await unsaid('recipes', RECIPES.filter(x => !taught.includes(x)).map(x => x.name));
    await shot('06_recipes_most'); await onScreen('recipes');
    // ---- refining: at the desk, and away from it ----
    const d = await game.where(H, ids['Circulation Desk']), here = await game.where(H, pl);
    const teja = async () => Math.max(...(await nodes(false)).filter(x => /^\d+$/.test(x.s) && x.r[1] > 900).map(x => +x.s), -1);
    await key('KeyY', 12);
    await H.evaluate(([op, e, x, y, z]) => Module._bliss_cmd_game(op, e, x, y, z, 0), [OP.GOTO, pl, ...[d[0] + 1.6, here[1], d[2]].map(v => Math.round(v * 1000))]); await game.frames(H, 40);
    await key('KeyY', 15); await clickOn(/^Refine$/);
    const t0 = await teja(); await shot('07_refine');
    if (t0 >= 10) { await clickOn(/^Refine \d+ teja$/); await game.frames(H, 20); const t1 = await teja(); check(t1 === t0 - 10, `at the desk it refines: ${t0} -> ${t1} teja`); }
    else r.fail('the keeper has too little teja to refine: ' + t0);
    const caps = await H.evaluate(() => { const s = []; for (let i = 0; i < Module._bliss_captions_count(); ++i) s.push(UTF8ToString(Module._bliss_caption_text(i))); return s; });
    check(!caps.some(s => /refined/.test(s)), 'and no caption says over the menu what it shows', caps.join(' | '));
    await key('KeyY', 12);
    await H.evaluate(([op, e, x, y, z]) => Module._bliss_cmd_game(op, e, x, y, z, 0), [OP.GOTO, pl, ...[d[0] + 5, here[1], d[2]].map(v => Math.round(v * 1000))]); await game.frames(H, 40);
    await key('KeyY', 15);
    check(!!(await find(/^Not at the desk$/)), 'away from the desk the button says so');
    await shot('08_refine_away'); await onScreen('refine');
    // ---- small, the frame, closing, the other menus ----
    await H.setViewportSize({ width: 1280, height: 720 }); await game.frames(H, 20); await H.waitForTimeout(600);
    for (const [k, tab] of [[0, 'Compose'], [1, 'Recipes'], [2, 'Refine']]) { await clickOn(word(tab)); await shot(`09_720_${k}_${tab.toLowerCase()}`); await onScreen(`${tab} at 1280x720`, 1280, 720); }
    await H.setViewportSize({ width: 1920, height: 1080 }); await game.frames(H, 20);
    r.ok(`a frame: ${before[0].toFixed(1)} ms in play (slowest ${before[1].toFixed(1)}), ${after[0].toFixed(1)} ms with the menu open (slowest ${after[1].toFixed(1)})`);
    await game.drawn(H, r, 'the Crafting menu');
    await key('Escape', 15);
    check(!(await open()) && !(await game.shown(H, ids['HUD Pause Card'])), 'Esc closes it, and no pause card comes up');
    await key('KeyY', 15); await key('KeyU', 15);
    check(!(await open()) && !!(await find(/change branch/)), 'U, from it, opens the upgrades instead');
    await key('KeyY', 15); check(await open(), 'and Y, from them, comes back');
    await clickOn(/^Close$/); check(!(await open()), 'its close button closes it');
    // ---- closed, each key is the game's again ----
    if (await held() >= 0) { await game.cmd(H, OP.PLACE, pl, -1); await game.frames(H, 30); }
    await game.playKeys(H, r, pl, 'Crafting');
    // ---- the pad ----
    await H.evaluate(PAD);
    const press = async k => { await H.evaluate(k => __press(k, true), k); await game.frames(H, 5); await H.evaluate(k => __press(k, false), k); await game.frames(H, 12); };
    await press(15); await press(5);                          // (D-pad right: the bag; RB: crafting)
    check(await open(), 'on a pad: the bag, then RB');
    for (let k = 0; k < 3 && !(await sum()); k++) await press(5);
    const p0 = await sum(); await press(13); await press(14); await press(14); const p1 = await sum();
    check(!!p0 && p0 !== p1, 'RB turns the page, the D-pad chooses', [p0, p1].join(', '));
    await shot('10_pad');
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
