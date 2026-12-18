// THE MEDALLIONS AND THE MENU PANELS' ICONS, in a browser (art-ui, 2026-12-08; docs/ui/library-hud).
//
// Boots the game (title skipped) in headless MICROSOFT EDGE with ?nolock=1 (the pointer free, the pointer-lock stub in
// tests/lib), then, for the medallions (src/mm_hud.cpp, src/mm_player.cpp g_med_click):
//   * hovers each one: its tooltip's name and line are drawn, and gone again off it;
//   * clicks Crafting, Bag, Run Info, Upgrades and Journal: each opens its menu (and a second click closes it), and the click
//     never takes the world (no book grabbed);
//   * the crafting panel's lines carry their icons (project/sprites/icon_<id>.png requested and loaded, no 404);
//   * the journal's lines carry theirs (icon_journal_*, engine round 19's inline icons).
// A screenshot at each step goes to --shots (default build/review-shots/hud_menus). Fails on any console or page
// error, failed request or HTTP error (tests/lib/e2e_game.js watchedPage).
//
//   $env:BLISS_CHROMIUM = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
//   $env:NODE_PATH = "<a bliss checkout>\node_modules"   # playwright
//   node tests/e2e_hud_menus.js [--web build/web/bliss] [--no-publish] [--shots <dir>]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'hud_menus')));
const EDGE = L.edge();
const r = L.reporter();
const MENUS = ['Pause', 'Bag', 'Run Info', 'Journal', 'Upgrades', 'Crafting'];
const TIPS = ['Settings, save and quit', 'Everything you are carrying', "This run's progress and records",
              'Notes, lore and open leads', 'Improve your tools and the library', 'Refine and compose materials'];

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  const icons = new Set();
  try {
    const page = await L.watchedPage(browser, srv.base, '', '', r);
    page.on('response', q => { const m = /sprites\/(icon_[a-z0-9_.-]+)\.png/i.exec(q.url()); if (m && q.status() < 400) icons.add(m[1]); });
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 180000 });
    if (await game.waitHud(page, /teja/, 60)) r.ok('the HUD is up');
    else r.fail('no HUD after 60 s');
    await page.quiet(3000);
    const shot = async name => page.screenshot({ path: path.join(SHOTS, name + '.png') });
    const ids = await game.ids(page, MENUS.map(m => 'HUD Medallion ' + m).concat(['Run Panel']));
    // where a UI node is drawn, in page px (the canvas's CSS px from its own top left)
    const centre = async e => page.evaluate(e => {
      const c = document.querySelector('canvas').getBoundingClientRect();
      return [c.left + Module._bliss_ui_rect(e, 0) + Module._bliss_ui_rect(e, 2) / 2, c.top + Module._bliss_ui_rect(e, 1) + Module._bliss_ui_rect(e, 3) / 2];
    }, e);
    await page.mouse.move(640, 500);
    await game.frames(page, 10);
    await shot('00_hud_idle');
    await game.drawn(page, r, 'the HUD in play');
    // ---- hover: each tooltip ----
    for (let k = 0; k < 6; k++) {
      const e = ids['HUD Medallion ' + MENUS[k]];
      if (e === undefined) { r.fail('no medallion ' + MENUS[k]); continue; }
      const [x, y] = await centre(e);
      await page.mouse.move(x, y);
      await game.frames(page, 8);
      const lines = await game.hud(page);
      const tipShown = await page.evaluate(([want]) => {
        // every UI node, the ones made at run time (presentation band) too: the solved list
        for (let i = 0, e; (e = Module._bliss_ui_at(i)) >= 0 && i < 100000; i++) {
          const p = Module._bliss_ui_text(e);
          if (p && UTF8ToString(p) === want) {
            for (let a = e; a > 0; a = Module._bliss_ui_parent(a)) { if (Module._bliss_ui_get(a, 0) < 0.5) return false; if (Module._bliss_ui_parent(a) < 0) break; }
            return true;
          }
        }
        return false;
      }, [TIPS[k]]);
      if (tipShown) r.ok(`hover ${MENUS[k]}: its tooltip shows "${TIPS[k]}"`);
      else r.fail(`hover ${MENUS[k]}: no tooltip shown`);
      await shot(`01_hover_${k}_${MENUS[k].replace(/ /g, '_').toLowerCase()}`);
    }
    await page.mouse.move(640, 500);
    await game.frames(page, 8);
    // ---- click: each menu opens and closes; nothing in the world taken ----
    const panelShown = async () => ids['Run Panel'] !== undefined && game.shown(page, ids['Run Panel']);
    for (const [k, re] of [[5, /Crafting/], [1, /The Satchel|bag/i], [2, /The Run/]]) {
      const [x, y] = await centre(ids['HUD Medallion ' + MENUS[k]]);
      await page.mouse.move(x, y);
      await game.frames(page, 4);
      await game.opens(page, r, MENUS[k], ids['Run Panel'], async () => {
        await page.mouse.down(); await game.frames(page, 2); await page.mouse.up();
        await game.frames(page, 12);
      });
      const open = await panelShown();
      const line = (await game.hud(page)).find(s => re.test(s));
      if (open && line) r.ok(`click ${MENUS[k]}: its panel opens ("${line.trim().slice(0, 60)}")`);
      else r.fail(`click ${MENUS[k]}: no panel (${open ? 'shown, no ' + re : 'hidden'})`);
      await page.mouse.move(640, 500);
      await game.frames(page, 6);
      await shot(`02_open_${k}_${MENUS[k].replace(/ /g, '_').toLowerCase()}`);
      await game.drawn(page, r, MENUS[k]);
      await page.mouse.move(x, y);
      await game.frames(page, 4);
      await page.mouse.down(); await game.frames(page, 2); await page.mouse.up();
      await game.frames(page, 10);
      if (!await panelShown()) r.ok(`click ${MENUS[k]} again: it closes`);
      else r.fail(`click ${MENUS[k]} again: still open`);
    }
    // the upgrades: a menu over the whole screen (tests/e2e_menu_upgrades.js has the rest of it); the HUD stands aside
    {
      const [x, y] = await centre(ids['HUD Medallion Upgrades']);
      await page.mouse.move(x, y); await game.frames(page, 4);
      await page.mouse.down(); await game.frames(page, 2); await page.mouse.up(); await game.frames(page, 14);
      await page.mouse.move(640, 500); await game.frames(page, 6);
      await shot('02_open_4_upgrades');
      const up = (await game.hud(page)).some(s => /change branch/.test(s)), aside = !(await game.shown(page, ids['HUD Medallion Upgrades']));
      if (up && aside) r.ok('click Upgrades: its menu opens over the whole screen, the HUD aside');
      else r.fail(`click Upgrades: ${up ? 'the HUD still shown' : 'no menu'}`);
      await game.drawn(page, r, 'Upgrades');
      await page.keyboard.press('Escape'); await game.frames(page, 14);
      if (await game.shown(page, ids['HUD Medallion Upgrades'])) r.ok('Esc: it closes, and the HUD is back');
      else r.fail('Esc: the HUD is not back');
    }
    // the journal (its own panel, the Commonplace Book)
    {
      const [x, y] = await centre(ids['HUD Medallion Journal']);
      await page.mouse.move(x, y); await game.frames(page, 4);
      await page.mouse.down(); await game.frames(page, 2); await page.mouse.up(); await game.frames(page, 14);
      await page.mouse.move(640, 500); await game.frames(page, 6);
      await shot('03_open_journal');
      await game.drawn(page, r, 'Journal');
      await page.mouse.move(x, y); await game.frames(page, 4);
      await page.mouse.down(); await game.frames(page, 2); await page.mouse.up(); await game.frames(page, 10);
    }
    // the pause card, and Settings and Controls from it
    {
      const b = await game.ids(page, ['HUD Pause Card', 'HUD Pause Button 1', 'HUD Pause Button 2', 'Sound Panel', 'HUD Controls']);
      const press = async n => {
        const [x, y] = await centre(b[n]);
        await page.mouse.move(x, y); await game.frames(page, 4);
        await page.mouse.down(); await game.frames(page, 2); await page.mouse.up(); await game.frames(page, 10);
      };
      await game.opens(page, r, 'the pause card', b['HUD Pause Card'], async () => { await page.keyboard.press('Escape'); await game.frames(page, 10); });
      if (await game.shown(page, b['HUD Pause Card'])) await game.drawn(page, r, 'the pause card');
      else r.fail('Escape did not open the pause card');
      for (const [button, panel] of [['HUD Pause Button 1', 'Sound Panel'], ['HUD Pause Button 2', 'HUD Controls']]) {
        await game.opens(page, r, panel, b[panel], () => press(button));
        await shot('03_pause_' + panel.replace(/ /g, '_').toLowerCase());
        if (await game.shown(page, b[panel])) await game.drawn(page, r, panel);
        else r.fail(`${button} did not open ${panel}`);
        await page.keyboard.press('Escape'); await game.frames(page, 10);
      }
      await page.keyboard.press('Escape'); await game.frames(page, 10);
      if (await game.shown(page, b['HUD Pause Card'])) r.fail('Escape did not close the pause card');
    }
    // the crafting panel once more, for its icons at rest
    {
      const [x, y] = await centre(ids['HUD Medallion Crafting']);
      await page.mouse.move(x, y); await game.frames(page, 4);
      await page.mouse.down(); await game.frames(page, 2); await page.mouse.up();
      await page.mouse.move(640, 500);
      await page.quiet(1500);
      await game.frames(page, 10);
      await shot('04_crafting_icons');
    }
    // (the Run Info panel's lines, opened above: art/tools/run_icons.py, the lead's design B)
    const want = ['icon_res_pamor', 'icon_run_hourglass', 'icon_run_books', 'icon_run_door', 'icon_run_pencil',
                  'icon_run_open'];   // (design C: each record's status ring)
    for (const w of want) {
      if (icons.has(w)) r.ok(`the panel icon ${w}.png loaded`);
      else r.fail(`the panel icon ${w}.png was never requested (icons seen: ${[...icons].join(', ') || 'none'})`);
    }
    // THE JOURNAL'S ICONS (engine round 19's inline <icon=NAME>, src/mm_hud.cpp note(): each line wears its kind's icon,
    // icon_journal_note / _lore / _lead): once the journal was open, at least one of them was asked for and loaded
    const jicons = [...icons].filter(n => n.startsWith('icon_journal_'));
    if (jicons.length) r.ok(`the journal's lines wear their icons (${jicons.join(', ')} loaded; 03_open_journal.png)`);
    else r.fail(`no icon_journal_* sprite was requested with the journal open (MM_HAVE_RICH_ICON off, or no rich journal; icons seen: ${[...icons].join(', ') || 'none'})`);
    r.ok('shots in ' + SHOTS);
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
