// ART'S PROPS IN THE GAME (fp-art-ui, 2026-12-08): each named scene object shot from in front of it, at noon, in headless
// MICROSOFT EDGE (?nolock=1, the pointer-lock stub), for the puzzle-readability props and anything else art seats.
//
// Targets: a JSON list [{name, x, y, z, yaw, dist?, look_y?}] in engine metres / degrees (the object's front is its local
// -Z turned by yaw: art's -Y). tools/prop_shot_targets.py writes it from the scene for a list of object names.
//
//   node tests/e2e_prop_shots.js --targets <json> [--shots build/review-shots/props] [--web build/web/bliss] [--no-publish]
'use strict';
const fs = require('fs');
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const SHOTS = path.resolve(L.arg('shots', path.join(L.ROOT, 'build', 'review-shots', 'props')));
const TARGETS = JSON.parse(fs.readFileSync(L.arg('targets', ''), 'utf8'));
const EDGE = L.edge();
const r = L.reporter();

(async () => {
  fs.mkdirSync(SHOTS, { recursive: true });
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  try {
    const page = await L.watchedPage(browser, srv.base, '', '', r);
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    const pl = (await game.ids(page, ['Librarian'])).Librarian;
    await game.cmd(page, OP.PLACE, pl, -1);
    await page.evaluate(h => Module._mm_debug_hours(h), 4);          // from the start's morning to about noon
    await game.frames(page, 30);
    const look = (yaw, pitch) => page.evaluate(([y, q]) => Module._mm_debug_look(y, q), [Math.round(yaw * 1000), Math.round(pitch * 1000)]);
    for (const t of TARGETS) {
      const a = t.yaw * Math.PI / 180, d = t.dist || 1.8;
      const fx = -Math.sin(a), fz = -Math.cos(a);       // (a piece's front is its local -Z: tools/kit_layout.to_engine)
      const cx = t.x + fx * d, cz = t.z + fz * d;
      await game.cmd(page, OP.GOTO, pl, Math.round(cx * 1000), Math.round((t.floor || 0) * 1000), Math.round(cz * 1000));
      await game.frames(page, 40);
      const eye = (t.floor || 0) + 1.6, aimY = t.look_y !== undefined ? t.look_y : t.y + 0.4;
      await look(Math.atan2(-fx, -fz), Math.atan2(eye - aimY, d));
      await game.frames(page, 20);
      await page.waitForTimeout(1200);
      const file = t.name.replace(/[^A-Za-z0-9]+/g, '_').replace(/^_|_$/g, '') + '.png';
      await page.screenshot({ path: path.join(SHOTS, file) });
      r.ok(`shot ${file} (${t.x.toFixed(1)}, ${t.z.toFixed(1)})`);
    }
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `FAILED: ${r.failures.length}` : 'PASS');
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL:', e && e.stack || e); process.exit(1); });
