// THE MOUSE IS THE UI'S WHILE A MENU IS OPEN (design ruling, 2026-12-10: "When popups, menus, etc. are open, the mouse should be free
// to use and should control the UI"; and on his 8460 build, a click on NEW GAME did nothing).
//
// Boots the game WITH ITS TITLE in headless MICROSOFT EDGE on the LOCK PATH (tests/lib/e2e_game.js opts.lock: ?lock=1, the
// shell and the game ask for the pointer as for a player, under a counting stub; a page whose requestPointerLock is the
// platform's is refused before anything runs), and checks, with requestPointerLock / exitPointerLock counted:
//   * Enter, pressed the moment the title is first drawn, opens NEW GAME's card (its keys are live), Escape closes it;
//   * the title asks for no lock; a click on NEW GAME opens the difficulty card, a click on Normal starts the game, and
//     only then is the lock asked for (once) and held;
//   * Escape (the browser ends the lock) opens the pause card with the pointer free; a click on Controls opens Controls,
//     a click closes it, a click on Resume closes the card and the lock is asked for again (once) and held;
//   * B (a key, the lock held) opens the bag: the page gives the pointer back (exitPointerLock); a click on the Bag
//     medallion closes it once (still closed 30 frames on) and the lock comes back;
//   * Enter on the pause card's Resume (the keys' / a pad's m_ok) closes it once, and the lock comes back;
//   * every pause row by the mouse: Settings opens its panel, Export save downloads, Import save opens the picker, Save and
//     quit writes the quick save and goes back to the title;
//   * no lock is asked for while any menu is up, and no request is refused (each follows a press).
// It also times the boot to the title (window.BLISS_BOOT's marks, the title shown, the key art's response): the black
// screen before the backdrop. Screenshots to --shots (default build/review-shots/ui_pointer).
//
//   $env:BLISS_CHROMIUM = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
//   $env:NODE_PATH = "<a bliss checkout>\node_modules"   # playwright
//   node tests/e2e_ui_pointer.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'ui_pointer')));
const EDGE = L.edge();
const r = L.reporter();

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const t0 = Date.now();
    let keyart = 0;
    const initLines = [];
    const page = await L.watchedPage(browser, srv.base, '', '', r, { title: true, lock: true,
      console: t => { if (/^\[(bliss|mm)\] init:/.test(t)) initLines.push(t); } });
    page.on('response', q => { if (!keyart && /title_keyart/i.test(q.url())) keyart = Date.now() - t0; });
    r.ok('the page runs the lock path under the stub (?lock=1; requestPointerLock is not the platform\'s)');
    const shot = async name => page.screenshot({ path: path.join(SHOTS, name + '.png') });
    const pl = () => page.evaluate(() => Object.assign({}, window.__pl, { held: !!document.pointerLockElement }));
    // a condition, polled a frame at a time (up to n frames)
    const until = async (fn, n = 240) => { for (let i = 0; i < n; i++) { if (await fn()) return true; await game.frames(page, 1); } return false; };
    const NAMES = ['Title', 'Title Row 1', 'Title Card', 'Title Card Option 1', 'HUD Pause', 'HUD Pause Button 0', 'HUD Pause Button 2',
                   'HUD Controls'];
    let ids = {};
    const shown = async n => ids[n] !== undefined && game.shown(page, ids[n]);
    const centre = async e => page.evaluate(e => {
      const c = document.querySelector('canvas').getBoundingClientRect();
      return [c.left + Module._bliss_ui_rect(e, 0) + Module._bliss_ui_rect(e, 2) / 2, c.top + Module._bliss_ui_rect(e, 1) + Module._bliss_ui_rect(e, 3) / 2];
    }, e);
    const click = async n => {
      const [x, y] = await centre(ids[n]);
      await page.mouse.move(x, y); await game.frames(page, 4);
      await page.mouse.down(); await game.frames(page, 2); await page.mouse.up(); await game.frames(page, 4);
    };
    const held = async () => (await pl()).held;

    // ---- the boot, to the title ----
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 240000 });
    // THE KEYS WORK FROM THE TITLE'S FIRST FRAME (the lead, 2026-12-11: the title now shows before the game is "ready" --
    // are its keys bound yet?). Enter, pressed the moment the shell takes the loading screen down over the drawn title
    // (BLISS_BOOT.cover_shown, polled each frame), takes the chosen row: NEW GAME, so the difficulty card opens
    await page.waitForFunction(() => window.BLISS_BOOT && BLISS_BOOT.cover_shown !== undefined, null, { timeout: 240000, polling: 'raf' });
    await page.keyboard.press('Enter');
    const pressAt = await page.evaluate(() => [Math.round(performance.now()), Math.round(BLISS_BOOT.cover_shown),
                                               BLISS_BOOT.game_ready !== undefined ? Math.round(BLISS_BOOT.game_ready) : null]);
    ids = await game.ids(page, NAMES);
    for (const n of NAMES) if (ids[n] === undefined) r.fail('no UI node named ' + n);
    if (await until(() => shown('Title'), 3600)) r.ok('the title is up');
    else throw new Error('the title never showed');
    if (await until(() => shown('Title Card'), 60))
      r.ok(`Enter pressed as the title was first drawn (${pressAt[0]} ms; drawn at ${pressAt[1]}, game_ready ${pressAt[2]}) opens NEW GAME's difficulty card`);
    else r.fail(`Enter pressed as the title was first drawn (${pressAt[0]} ms; drawn at ${pressAt[1]}) did nothing: the title's keys were not live`);
    await page.keyboard.press('Escape');
    if (await until(async () => !(await shown('Title Card')) && await shown('Title'), 60)) r.ok('...and Escape closes the card back to the title');
    else r.fail('...Escape did not close the difficulty card');
    const tTitle = Date.now() - t0;
    await game.frames(page, 10);                  // (the loading screen comes down the frame after the title is drawn)
    const boot = await page.evaluate(() => Object.assign({}, window.BLISS_BOOT));
    const marks = Object.entries(boot).filter(([k, v]) => typeof v === 'number' && !/_ms$|_bytes$|_cost$/.test(k)).sort((a, b) => a[1] - b[1]);
    console.log('  BOOT TO THE TITLE (ms since the page began; the black screen is everything before "title"):');
    for (const [k, v] of marks) console.log(`    ${k.padEnd(20)} ${Math.round(v)}`);
    for (const k of ['scene_build_ms', 'scene_bytes', 'first_frame_cost']) if (boot[k] !== undefined) console.log(`    (${k} ${Math.round(boot[k])})`);
    console.log(`    title shown at ~${tTitle} ms after goto; the key art's response at ${keyart ? keyart + ' ms' : 'not seen'}`);
    console.log('  BLISS_INIT, BY PHASE (ms):');
    for (const t of initLines) console.log('    ' + t);
    if (!initLines.length) console.log('    (no "[bliss] init:" line: an engine before the profile)');
    // THE TITLE BEFORE THE WORLD (the lead, 2026-12-10): frames start under the title (cover_frames) before the start
    // rooms' assets are in, the loading screen comes down once the title is drawn (cover_shown), and the key art was
    // asked for with the index (boot_sprites) and is in before the title shows
    if (boot.cover_frames !== undefined && (boot.assets === undefined || boot.cover_frames <= boot.assets))
      r.ok(`the frames started under the title at ${Math.round(boot.cover_frames)} ms, before the world's assets (${boot.assets !== undefined ? Math.round(boot.assets) : '-'})`);
    else r.fail(`no early frames under the title (cover_frames ${boot.cover_frames}, assets ${boot.assets})`);
    if (boot.cover_shown !== undefined) r.ok(`the loading screen came down with the title drawn at ${Math.round(boot.cover_shown)} ms`);
    else r.fail('the loading screen never came down under the title (cover_shown unset)');
    if (boot.boot_sprites !== undefined && boot.boot_sprites < (boot.init || 1e9))
      r.ok(`the key art was asked for with the index (${Math.round(boot.boot_sprites)} ms), in at ${boot.boot_sprites_loaded !== undefined ? Math.round(boot.boot_sprites_loaded) + ' ms' : '-'}`);
    else r.fail(`the key art was not asked for before the engine's init (boot_sprites ${boot.boot_sprites})`);
    if (boot.boot_sprites_loaded !== undefined && boot.cover_shown !== undefined && boot.boot_sprites_loaded <= boot.cover_shown)
      r.ok('...and it was in before the title showed');
    else r.fail(`...not in before the title showed (loaded ${boot.boot_sprites_loaded}, shown ${boot.cover_shown})`);
    await game.frames(page, 20);
    await shot('00_title');
    let s = await pl();
    if (s.requests === 0 && !s.held) r.ok('the title asked for no lock; the pointer is free');
    else r.fail(`the title: ${s.requests} lock request(s), held ${s.held}`);

    // ---- NEW GAME by the mouse ----
    await click('Title Row 1');
    if (await until(() => shown('Title Card'), 60)) r.ok('click NEW GAME: the difficulty card opens');
    else r.fail('click NEW GAME: no difficulty card (design ruling\'s 8460 bug)');
    await shot('01_new_game_card');
    s = await pl();
    if (s.requests === 0) r.ok('...and no lock asked for while it is up');
    else r.fail(`...${s.requests} lock request(s) with the card up`);
    await click('Title Card Option 1');
    // (the title stays, "Loading… n%" on the row, until the room behind it is in: 30 s at the most, then it goes anyway)
    const pressedAt = Date.now(); let gone = false;
    while (!(gone = !(await shown('Title'))) && Date.now() - pressedAt < 40000) await game.frames(page, 5);
    if (gone) r.ok(`click Normal: the title closes and the game begins (held ${((Date.now() - pressedAt) / 1000).toFixed(1)} s for the room)`);
    else r.fail('click Normal: the title is still up 40 s on (its wait gives up at 30 s)');
    if (await until(held, 120)) r.ok(`...and the pointer is locked for play (${(await pl()).requests} request(s))`);
    else r.fail(`...the pointer was never locked (${JSON.stringify(await pl())})`);
    const reqPlay = (await pl()).requests;
    if (reqPlay === 1) r.ok('...asked for once');
    else r.fail(`...asked for ${reqPlay} times`);
    await game.frames(page, 30);
    await shot('02_playing');

    // ---- the pause card by the mouse ----
    await page.keyboard.press('Escape');
    if (await until(() => shown('HUD Pause'), 120)) r.ok('Escape: the lock ends and the pause card opens');
    else r.fail('Escape: no pause card');
    if (!(await held())) r.ok('...the pointer is free on the card');
    else r.fail('...the pointer is still locked on the card');
    await click('HUD Pause Button 2');
    if (await until(() => shown('HUD Controls'), 60)) r.ok('click Controls: Controls opens');
    else r.fail('click Controls: nothing opened');
    await shot('03_controls');
    await click('HUD Controls');
    if (await until(async () => !(await shown('HUD Controls')) && await shown('HUD Pause'), 60)) r.ok('a click on Controls closes it back to the card');
    else r.fail('a click on Controls did not close it back to the card');
    s = await pl();
    if (s.requests === reqPlay) r.ok('...no lock asked for while the card is up');
    else r.fail(`...${s.requests - reqPlay} lock request(s) with the card up`);
    await click('HUD Pause Button 0');
    if (await until(async () => !(await shown('HUD Pause')), 60)) r.ok('click Resume: the card closes');
    else r.fail('click Resume: the card is still up');
    if (await until(held, 120)) r.ok('...and the pointer is locked again');
    else r.fail('...the pointer was not locked again');
    const reqResume = (await pl()).requests;
    if (reqResume === reqPlay + 1) r.ok('...asked for once');
    else r.fail(`...asked for ${reqResume - reqPlay} times`);
    await game.frames(page, 30);
    if (!(await shown('HUD Pause'))) r.ok('...and the card stays closed (the click fired once)');
    else r.fail('...the card came back');

    // ---- a menu opened by its key, under the lock; closed by its own button ----
    const exits0 = (await pl()).exits, runUp = async () => (await game.hud(page)).some(s => /^Rooms restored$/.test(s));
    await page.keyboard.press('KeyL');
    if (await until(runUp, 60)) r.ok('L: Run Info opens');
    else r.fail('L: no Run Info');
    if (await until(async () => !(await held()), 60) && (await pl()).exits > exits0) r.ok('...and the page gives the pointer back (exitPointerLock)');
    else r.fail(`...the pointer is still locked with the menu open (${JSON.stringify(await pl())})`);
    await shot('04_run_pointer_free');
    const reqMenu = (await pl()).requests;
    const at = await page.evaluate(() => { const M = Module, c = document.querySelector('canvas').getBoundingClientRect();
      for (let i = 0, e; (e = M._bliss_ui_at(i)) >= 0 && i < 100000; i++) { const p = M._bliss_ui_text(e); if (!p || UTF8ToString(p) !== 'Close') continue;
        let v = true; for (let k = e; k > 0 && k !== 0xFFFFFFFF && v; k = M._bliss_ui_parent(k)) if (M._bliss_ui_get(k, 0) < 0.5) v = false;
        if (v) return [c.left + M._bliss_ui_rect(e, 0) + M._bliss_ui_rect(e, 2) / 2, c.top + M._bliss_ui_rect(e, 1) + M._bliss_ui_rect(e, 3) / 2]; } return null; });
    if (!at) r.fail('no Close button on it');
    else { await page.mouse.move(...at); await game.frames(page, 4); await page.mouse.down(); await game.frames(page, 2); await page.mouse.up(); await game.frames(page, 8); }
    if (await until(async () => !(await runUp()), 60)) r.ok('click Close: it closes');
    else r.fail('click Close: it is still open');
    if (await until(held, 120)) r.ok('...and the pointer is locked again');
    else r.fail('...the pointer was not locked again');
    await game.frames(page, 30);
    if (!(await runUp())) r.ok('...and it stays closed (the click fired once)');
    else r.fail('...it opened again (the click fired twice)');
    if ((await pl()).requests === reqMenu + 1) r.ok('...the lock asked for once');
    else r.fail(`...the lock asked for ${(await pl()).requests - reqMenu} times`);

    // ---- the keys' (a pad's) m_ok on the card ----
    await page.keyboard.press('Escape');
    if (!(await until(() => shown('HUD Pause'), 120))) r.fail('Escape (2): no pause card');
    await game.frames(page, 6);
    await page.keyboard.press('Enter');
    if (await until(async () => !(await shown('HUD Pause')), 60)) r.ok('Enter on Resume: the card closes');
    else r.fail('Enter on Resume: the card is still up');
    await game.frames(page, 30);
    if (!(await shown('HUD Pause'))) r.ok('...and stays closed (fired once)');
    else r.fail('...the card came back');
    if (await until(held, 120)) r.ok('...and the pointer is locked again');
    else r.fail('...the pointer was not locked again');

    // ---- EVERY PAUSE ROW BY THE MOUSE (the playtest, 2026-12-11: "save and quit when I click with mouse does nothing") ----
    {
      const more = await game.ids(page, ['HUD Pause Button 1', 'HUD Pause Button 3', 'HUD Pause Button 4', 'HUD Pause Button 5', 'Sound Panel']);
      Object.assign(ids, more);
      // THE FILE PICKER, INTERCEPTED FROM HERE ON (as e2e_save_transfer, 65310a79): the shell opens it INSIDE the press, and
      // waitForEvent's listener, made just before the click, can reach the browser after the picker, which then opens unseen
      // and is dismissed. A listener that does nothing keeps interception on; the Import step still waits for its own event
      page.on('filechooser', () => {});
      const quickSize = () => page.evaluate(() => {
        for (let i = 0, n = Module._bliss_files_total(); i < n; i++)
          if (UTF8ToString(Module._bliss_file_name_at(i)) === 'mm/quick.sav') return Module._bliss_file_size_at(i);
        return -1;
      });
      // the card closed by Escape (checked: a card left up would turn the next Escape into a close)
      const closeCard = async tag => {
        await page.keyboard.press('Escape');
        if (!(await until(async () => !(await shown('HUD Pause')) && !(await shown('Sound Panel')), 60)))
          r.fail(`${tag}: Escape did not close the card`);
        // the card gone, the game asks for the lock back; let the grant land and the game see it held before the next
        // Escape. Pressed sooner (the delta gate of 12-11, Export), the lock came and went inside one frame: the shell
        // took that Escape as the lock's, and the game, never having seen the lock held, opened no card. No hand is that fast
        await page.waitForTimeout(300);
        await game.frames(page, 10);
      };
      const openCard = async tag => {
        await page.keyboard.press('Escape');
        if (!(await until(() => shown('HUD Pause'), 120))) { r.fail(`${tag}: Escape opened no pause card`); return false; }
        // that Escape ended the lock, and the shell takes an Escape within 0.5 s of a lock's end as the lock's own
        // (plockOwnsEscape: a browser may deliver it late); a player's next Escape comes later, so this one does too
        await page.waitForTimeout(600);
        await game.frames(page, 4);
        return true;
      };
      // Settings
      if (ids['HUD Pause Button 1'] !== undefined && ids['Sound Panel'] !== undefined && await openCard('Settings')) {
        await click('HUD Pause Button 1');
        if (await until(() => shown('Sound Panel'), 60)) r.ok('click Settings: the settings panel opens');
        else r.fail('click Settings: no settings panel');
        await shot('06_pause_settings');
        await page.keyboard.press('Escape');
        if (await until(async () => !(await shown('Sound Panel')) && await shown('HUD Pause'), 60)) r.ok('...Escape steps back to the card');
        else r.fail('...Escape did not step back from Settings to the card');
        await closeCard('Settings');
      } else r.fail('no Settings row or settings panel to click');
      // Export (rows 4 and 5 are there once the scene has them: hud_ops.py)
      if (ids['HUD Pause Button 4'] !== undefined && await openCard('Export')) {
        const dl = page.waitForEvent('download', { timeout: 15000 }).catch(() => null);
        await click('HUD Pause Button 4');
        const d = await dl;
        if (d) r.ok(`click Export save: a download starts (${d.suggestedFilename()})`);
        else r.fail('click Export save: no download within 15 s');
        await closeCard('Export');
      } else console.log('  skip Export save: the scene has no row 4');
      // Import
      if (ids['HUD Pause Button 5'] !== undefined && await openCard('Import')) {
        const fc = page.waitForEvent('filechooser', { timeout: 10000 }).catch(() => null);
        await click('HUD Pause Button 5');
        if (await fc) r.ok('click Import save: the file picker opens');
        else r.fail('click Import save: no file picker within 10 s');
        await closeCard('Import');
      } else console.log('  skip Import save: the scene has no row 5');
      // Save and quit: the save written, the title back
      if (ids['HUD Pause Button 3'] !== undefined && await openCard('Save and quit')) {
        const before = await quickSize();
        await click('HUD Pause Button 3');
        if (await until(async () => !(await shown('HUD Pause')) && await shown('Title'), 120)) r.ok('click Save and quit: back to the title');
        else r.fail(`click Save and quit: the title is not back (card up ${await shown('HUD Pause')}, title ${await shown('Title')})`);
        const after = await quickSize();
        if (after > 0) r.ok(`...and the quick save is written (mm/quick.sav ${before < 0 ? 'new' : before + ' B before'}, ${after} B now)`);
        else r.fail('...no quick save written (mm/quick.sav absent)');
        if (!(await held())) r.ok('...and the pointer is free on the title');
        else r.fail('...the pointer is still locked on the title');
        await shot('07_save_and_quit_title');
      } else r.fail('no Save and quit row to click');
    }
    await shot('05_end');
    const fin = await pl();
    console.log(`  the lock: ${fin.requests} requests (${fin.granted} granted, ${fin.refused} refused), ${fin.exits} exits by the page`);
    if (fin.refused === 0) r.ok('no request was refused (each followed a press: the browser\'s gesture)');
    else r.fail(`${fin.refused} request(s) refused: asked without a fresh press`);
    r.ok('shots in ' + SHOTS);
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
