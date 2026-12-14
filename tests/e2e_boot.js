// THE GAME BOOTS CLEAN IN A BROWSER (game-side; nothing in the native suites can see this).
//
// First, writing's data must be in the web build (build/web/generated/writing_data, embedded):
// without it the game boots with no books, rooms or doors, and this stops and says so. Then it
// publishes the project with the engine's own publish (the step the editor's Publish runs), serves
// it, opens the player shell (/game.html) in headless MICROSOFT EDGE and FAILS on:
//
//   * any console error, any uncaught page error,
//   * any failed request (net::ERR_*, e.g. ERR_INSUFFICIENT_RESOURCES) or HTTP status >= 400,
//   * a texture array that loads with missing layers ("[bliss] material ... layers failed to load"),
//   * more than 64 requests in flight at once (--max-inflight): Edge refuses an unbounded burst only
//     SOME of the time (three runs on one machine: 258, 64 and 0 refused), so the cause is checked
//     directly and every run fails while the shell has no bounded fetch queue,
//
// waits for the HUD (the ledger line), checks the start room's covers are loaded, then plays the
// first door the way a keeper would: the Short Key to the Keeper's Order taken and shelved (the
// primer: the Reading Room's doors unlock), the doors taken (a portal: the keeper arrives in the
// Reading Room, 250 m away), and the NEXT room's covers load (the engine may stream them in when
// the room wakes; this waits up to 60 s for them). No errors at any point.
//
// EDGE ONLY: BLISS_CHROMIUM must name Microsoft Edge (msedge.exe / microsoft-edge); never a
// downloaded Chromium, never Chrome. Playwright is the driver library only.
//
//   cmake --build build/web                          # the game's web build (build/web/bliss)
//   $env:BLISS_CHROMIUM = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
//   $env:NODE_PATH = "<a bliss checkout>\node_modules"   # playwright
//   node tests/e2e_boot.js                           # its own server on a spare port
//   node tests/e2e_boot.js --base http://127.0.0.1:8315 --no-publish   # a running dev server
//
// Options: --web <dir> (default build/web/bliss), --base <url> (use a running server: BLISS_BASE),
// --no-publish (serve what is already published), --shots <dir> (a screenshot per room).
// Exit code 0 = clean; 1 = a failure (each one printed).
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = L.arg('shots', null);
const MAX_INFLIGHT = +L.arg('max-inflight', process.env.BOOT_MAX_INFLIGHT || 64);
const MIN_MEAN = +L.arg('min-luminance', 12);       // 0-255: a lit room is ~25-45 here; a stuck black layer is ~0-6
const MIN_HUD = +L.arg('min-hud', 150);             // the ledger line's yellow text is ~210 when nothing covers it
const EDGE = L.edge();
const r = L.reporter();

(async () => {
  const t0 = Date.now();
  const writing = L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const home = L.keyHome(writing);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const page = await L.watchedPage(browser, srv.base, '', '', r, { title: true });

    // ---- boot to the title (art's docs/ui/title-and-menus.md 1): New Game, then the difficulty card's Normal ----
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 180000 });
    {
      const t = await game.ids(page, ['Title', 'Title Card']);
      let up = false;
      for (let k = 0; k < 120 && !up; k++) { await game.frames(page, 5); up = t.Title !== undefined && await game.shown(page, t.Title); }
      if (up && await game.waitHud(page, /NEW GAME/, 5)) r.ok('the title and main menu is up at boot (NEW GAME)');
      else r.fail('no title at boot');
      if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); await page.screenshot({ path: path.join(SHOTS, 'title_menu.png') }); }
      await page.keyboard.press('Enter'); await game.frames(page, 6);
      if (t['Title Card'] !== undefined && await game.shown(page, t['Title Card'])) r.ok('New Game opens the difficulty card');
      else r.fail('New Game did not open the difficulty card');
      if (SHOTS) await page.screenshot({ path: path.join(SHOTS, 'title_difficulty.png') });
      await page.keyboard.press('Enter'); await game.frames(page, 10);
      if (t.Title !== undefined && !await game.shown(page, t.Title)) r.ok('Normal begins: the title is gone');
      else r.fail('the title is still up after the difficulty card');
    }
    const ledger = await game.waitHud(page, /teja/, 30);
    if (ledger) r.ok('the HUD is up: ' + ledger.trim());
    else r.fail('no HUD ledger line after 30 s');
    if (await game.waitHud(page, /The Vestibule/, 5)) r.ok('the room line names the Vestibule');
    else r.fail('the room line does not name the Vestibule');
    r.ok('renderer: ' + await page.evaluate(() => (typeof GL !== 'undefined' && GL.backend) || 'none'));
    await page.quiet(3000);
    await game.covers(page, 'vestibule', 60000, r);
    const seen = async room => {                                // the frame is not near-black, the HUD is readable
      const s = await game.frameStats(page);
      if (s.mean >= MIN_MEAN && s.hud >= MIN_HUD) r.ok(`${room}: the frame is lit (mean luminance ${s.mean}), the HUD readable (${s.hud})`);
      else r.fail(`${room}: the frame is near-black or the HUD unreadable: mean luminance ${s.mean} (want >= ${MIN_MEAN}), ` +
                  `the almanac clock's brightest pixel ${s.hud} (want >= ${MIN_HUD}) — a full-screen layer left over?`);
    };
    await seen('the Vestibule');
    if (SHOTS) { fs.mkdirSync(SHOTS, { recursive: true }); await page.screenshot({ path: path.join(SHOTS, 'boot_vestibule.png') }); }

    // ---- through one portal: the primer shelved, then the Reading Room's doors ----
    const ids = await game.ids(page, ['Librarian', 'Reading Room Doors', 'Room: Vestibule']);
    ids.key = await game.byField0(page, 'MMItem', home.id);
    ids.home = await game.byField0(page, 'MMSlot', home.rule);
    let missing = 0;
    for (const n of ['Librarian', 'key', 'home', 'Reading Room Doors', 'Room: Vestibule'])
      if (ids[n] === undefined || ids[n] < 0) { r.fail('no "' + n + '" in the scene'); ++missing; }
    if (!missing) {
      const pl = ids.Librarian;
      const centre = await game.where(page, ids['Room: Vestibule']);
      // SHELVING, SHOWN (the playtest): held and aimed at a gap, the hands offer it, and the pale marker stands there
      {
        const v = await game.byField0(page, 'MMItem', home.ids[0]);
        const slots = await game.allByField0(page, 'MMSlot', home.rule);
        await game.standBy(page, pl, v, centre);
        await game.cmd(page, OP.GRAB, pl, v);
        await game.frames(page, 20);
        await game.standBy(page, pl, slots[0], centre);
        await game.frames(page, 20);
        const e = await game.where(page, pl), sp = await game.where(page, slots[0]);
        const dx = sp[0] - e[0], dy = sp[1] + 0.04 - (e[1] + 1.6), dz = sp[2] - e[2];
        const yaw = Math.atan2(dx, dz), pitch = Math.atan2(-dy, Math.hypot(dx, dz));
        await page.evaluate(([y, q]) => Module._mm_debug_look(y, q), [Math.round(yaw * 1000), Math.round(pitch * 1000)]);
        await game.frames(page, 20);
        if (await game.waitHud(page, /shelve it here/, 3)) r.ok('held and aimed at a gap: "[LMB] shelve it here", the marker in the gap');
        else r.fail('held and aimed at a gap, the hands do not offer the slot');
        if (SHOTS) await page.screenshot({ path: path.join(SHOTS, 'boot_shelving.png') });
        // THE KEEPER'S HANDS (the director approved art's Tripo keeper, 2026-11-30): at the eye, the held book on SOCKET_Stack
        {
          const hid = (await game.ids(page, ['Keeper Hands']))['Keeper Hands'];
          if (hid === undefined || hid < 0) r.fail('no "Keeper Hands" in the scene');
          else {
            const h = await game.where(page, hid), e = await game.where(page, pl);
            const d = Math.hypot(h[0] - e[0], h[2] - e[2]), up = h[1] - e[1];
            if (d < 0.3 && up > 1.2 && up < 2.0) r.ok(`the keeper's hands at the eye (${d.toFixed(2)} m off, ${up.toFixed(2)} m up)`);
            else r.fail(`the keeper's hands are not at the eye (${d.toFixed(2)} m off, ${up.toFixed(2)} m up)`);
          }
        }
      }
      await game.shelveKey(page, pl, home, centre);               // the Short Key: every volume shelved
      // the first room opens the second at about 25 % restored (design ruling, 2026-11-27): the debug door shelves the rest
      await game.cmd(page, 121, pl, 0, 30);   // past the gate: shelving brings Book Drop arrivals, whose slots count
      await game.frames(page, 10);
      await game.standBy(page, pl, ids['Reading Room Doors'], centre);
      await game.cmd(page, OP.GRAB, pl, ids['Reading Room Doors']);   // a door taken: through it
      await game.frames(page, 30);
      const at = await game.where(page, pl);
      if (at[0] > 200) r.ok(`through the portal: the keeper is in the Reading Room (x ${at[0].toFixed(1)} m)`);
      else {
        r.fail(`the keeper did not go through the Reading Room doors (x ${at[0].toFixed(1)} m)`);
        console.log('  (the HUD: ' + (await game.hud(page)).map(s => s.replace(/\s+/g, ' ').slice(0, 120)).join(' | ') + ')');
      }
      if (await game.waitHud(page, /The Reading Room/, 5)) r.ok('the room line names the Reading Room');
      else r.fail('the room line does not name the Reading Room');
      await game.covers(page, 'reading-room', 60000, r);
      await page.quiet(3000);
      await seen('the Reading Room after the portal');          // the portal's fade (0.45 s) long gone
      if (SHOTS) await page.screenshot({ path: path.join(SHOTS, 'boot_reading_room.png') });
    }
    // THE CAUSE, checked every run: the browser refuses requests only some of the time, but a shell
    // that fires every asset at once does so every time; a bounded fetch queue never passes the cap
    if (page.net.peak > MAX_INFLIGHT) r.fail(`${page.net.peak} requests in flight at once (more than ${MAX_INFLIGHT}): the shell does not queue its fetches`);
    else r.ok(`at most ${page.net.peak} requests in flight at once`);
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(`e2e_boot: ${r.failures.length ? r.failures.length + ' failure(s)' : 'clean'} in ${((Date.now() - t0) / 1000).toFixed(0)} s`);
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
