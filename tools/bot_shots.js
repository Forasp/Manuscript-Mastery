// THE BOT'S PLAYTHROUGH, SHOWN (design ruling: "a visual feel for the game"): the milestone snapshots the
// completability bot writes (build/native/mm_complete with MM_COMPLETE_SHOTS=<dir>: NNN_<room>_<event>.snap and
// milestones.tsv) restored one by one in the game's web build in MICROSOFT EDGE, each shot at 1280x720 from the
// keeper's eye, with an index.md that says what each one shows.
//
// A snapshot is what a co-op joiner loads (the state over a fresh scene), so the page boots as a player's would
// (the title, New Game, Normal: the first shots), then takes each snapshot in turn, waits for the room's assets to
// stream in, and shoots. Nothing is replayed: the bot played natively, the page only looks.
//
//   node tools/bot_shots.js --snaps <dir> --out <dir> [--web build/web/bliss] [--no-publish] [--settle-ms 2500]
//   (tools/complete-run.ps1 runs the bot, then this, and keeps the newest runs' shots)
//
// EDGE ONLY (BLISS_CHROMIUM), its own dev server on 127.0.0.1, every tab and server closed at the end.
// Exit 0 when every milestone was shot; 1 when one could not be (each said in the index and here).
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('../tests/lib/e2e_game.js');
const { game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SNAPS = L.arg('snaps', null);
const OUT = L.arg('out', null);
const SETTLE = +L.arg('settle-ms', 2500);
const TITLE = L.arg('title', 'The bot\'s playthrough');
if (!SNAPS || !OUT) { console.error('usage: node tools/bot_shots.js --snaps <dir> --out <dir>'); process.exit(2); }
const EDGE = L.edge();
const r = L.reporter();

// --follow: the bot is still running; shoot each milestone as it is written, delete its snapshot once shot (a whole
// run's snapshots are gigabytes), and stop when <snaps>/done appears and every row is shot
const FOLLOW = L.flag('follow');
const readRows = () => fs.existsSync(path.join(SNAPS, 'milestones.tsv'))
  ? fs.readFileSync(path.join(SNAPS, 'milestones.tsv'), 'utf8').split('\n').filter(l => l.trim()).map(l => {
      const [name, room, event, tick, what, pose] = l.replace(/\r$/, '').split('\t');
      return { name, room, event, tick: +tick, what, pose: pose ? pose.split(',').map(Number) : null };
    }).filter(m => m.name)
  : [];

(async () => {
  fs.mkdirSync(OUT, { recursive: true });
  const index = [];
  const shot = async (page, name, what) => {
    await page.screenshot({ path: path.join(OUT, name + '.png') });
    index.push(`| \`${name}.png\` | ${what} |`);
    console.log('  shot ' + name);
  };
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  const problems = [];
  try {
    // a shot's console noise is not this tool's business: only what stops a shot is reported
    const page = await L.watchedPage(browser, srv.base, '', '', { fail: () => {}, ok: () => {} }, { title: true });
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 180000 });
    // ---- THE TITLE AND NEW GAME, as a player boots ----
    const t = await game.ids(page, ['Title', 'Title Row 1', 'Title Card']);
    for (let k = 0; k < 720; k++) { await game.frames(page, 5); if (t.Title !== undefined && await game.shown(page, t.Title)) break; }
    await page.quiet(1500);
    await shot(page, '000_title_title-and-menu', 'the title and main menu, as the game boots');
    // New Game (the title's second row: a click on it, as tests/e2e_new_game_card.js does), then its card's Enter
    const [x, y, w, h] = await page.evaluate(e => [0, 1, 2, 3].map(k => Module._bliss_ui_rect(e, k)), t['Title Row 1']);
    await page.mouse.move(x + w / 2, y + h / 2); await game.frames(page, 4);
    await page.mouse.down(); await game.frames(page, 2); await page.mouse.up(); await game.frames(page, 8);
    for (let k = 0; k < 30 && !(await game.shown(page, t['Title Card'])); k++) await game.frames(page, 2);
    await shot(page, '000_title_new-game-difficulty', 'New Game: the difficulty card (the bot plays Normal)');
    await page.keyboard.press('Enter');
    for (let k = 0; k < 450 && await game.shown(page, t.Title); k++) await game.frames(page, 2);
    await game.waitHud(page, /teja/, 60);
    // ---- EACH MILESTONE: its snapshot restored, the keeper posed, the room's assets in, the view ----
    const pl = (await game.ids(page, ['Librarian'])).Librarian;
    let done = 0;
    for (;;) {
      const rows = readRows();
      if (done >= rows.length) {
        if (!FOLLOW || fs.existsSync(path.join(SNAPS, 'done'))) { if (done >= readRows().length) break; else continue; }
        await page.waitForTimeout(1000);
        continue;
      }
      const m = rows[done++];
      const file = path.join(SNAPS, m.name + '.snap');
      if (!fs.existsSync(file)) { problems.push(`${m.name}: no snapshot`); continue; }
      const b64 = fs.readFileSync(file).toString('base64');
      const res = await page.evaluate(s => {
        const bin = atob(s), n = bin.length;
        if (n > Module._bliss_snapshot_capacity()) return { ok: 0, why: `the snapshot is ${n} bytes, the page's buffer ${Module._bliss_snapshot_capacity()}` };
        const at = Module._bliss_snapshot_buffer();
        for (let i = 0; i < n; i++) Module.HEAPU8[at + i] = bin.charCodeAt(i);
        const ok = Module._bliss_snapshot_restore(n);
        return { ok, why: ok ? '' : UTF8ToString(Module._bliss_snapshot_error()) };
      }, b64);
      if (!res.ok) { problems.push(`${m.name}: the page refused the snapshot (${res.why})`); index.push(`| \`${m.name}.png\` | (not shot: ${res.why}) |`); continue; }
      if (FOLLOW) fs.rmSync(file, { force: true });
      await game.frames(page, 6);
      if (m.pose && m.pose.length === 6 && pl !== undefined) {   // the shot's pose: stand there (OP_GOTO, in this page's world only), look at it
        const [sx, sy, sz, lx, ly, lz] = m.pose;
        await game.cmd(page, 120, pl, Math.round(sx * 1000), Math.round(sy * 1000), Math.round(sz * 1000));
        await game.frames(page, 6);
        const dx = lx - sx, dy = ly - (sy + 1.6), dz = lz - sz;
        const yaw = Math.atan2(dx, dz), pitch = Math.atan2(-dy, Math.hypot(dx, dz));
        await page.evaluate(([y, q]) => Module._mm_debug_look(y, q), [Math.round(yaw * 1000), Math.round(pitch * 1000)]);
      }
      await game.frames(page, 20);
      await page.quiet(SETTLE);
      await game.frames(page, 10);
      // A FADE CAUGHT HALF WAY (a full-screen layer: the frame, HUD and all, near black): wait for it, up to 3 times
      for (let k = 0; k < 3; k++) {
        const s = await game.frameStats(page).catch(() => ({ mean: 255, hud: 255 }));
        if (s.mean >= 10 || s.hud >= 120) break;
        await page.waitForTimeout(2500);
        await game.frames(page, 20);
      }
      await shot(page, m.name, `${m.what} (${m.room}, tick ${m.tick})`);
    }
    await page.context().close();
  } catch (e) {
    problems.push('stopped: ' + (e && e.message || e));
  } finally {
    await browser.close().catch(() => {});
    srv.stop();
  }
  const head = [`# ${TITLE}`, '', `${index.length} shots, 1280x720, Edge, the web build (${path.relative(L.ROOT, WEB)}).` +
                ` The bot's own log is \`mm_complete.log\` beside them.`, ''];
  if (problems.length) head.push('**Not shot:**', ...problems.map(p => '- ' + p), '');
  fs.writeFileSync(path.join(OUT, 'index.md'), head.concat(['| shot | what it shows |', '|---|---|'], index, ['']).join('\n'));
  for (const p of problems) console.log('  PROBLEM ' + p);
  console.log(`bot_shots: ${index.length} shots in ${OUT}${problems.length ? `, ${problems.length} problems` : ''}`);
  process.exit(problems.length ? 1 : 0);
})();
