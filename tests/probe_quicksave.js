// PROBE: the host's quick save (Digit5) and quick load (Digit9) as the soak drives them, alone in a
// hosted session, with ?nolock=1. Prints the HUD after each key and whether the pause card is up.
//   node tests/probe_quicksave.js [--dev] [--web build/web/bliss] [--no-publish]
'use strict';
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game } = L;
const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const r = L.reporter();
(async () => {
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const b = await L.launch(L.edge());
  try {
    const ctx = await b.newContext({ viewport: { width: 960, height: 540 } });
    await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {} });   // no title (as e2e_coop4)
    if (L.flag('dev')) await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.dev', '1'); } catch (e) {} });
    const p = await ctx.newPage();
    p.on('console', m => { const s = m.text(); if (/save|Save|lock|pause/i.test(s)) console.log('  [console] ' + s.slice(0, 200)); });
    await p.goto(srv.base + '/game.html?host=probe' + Math.floor(Math.random() * 1e6) + '&nolock=1');
    await p.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 60, null, { timeout: 240000 });
    await game.frames(p, 30);
    const show = async label => {
      // only text that is SHOWN: the node and every parent visible (UIF_VISIBLE = field 0)
      const hud = await p.evaluate(() => {
        const out = [];
        const ends = [[0, Module._bliss_high_index ? Module._bliss_high_index() : 40000]].concat(Module._mm_debug_ui_high ? [[Module._mm_debug_ui_base(), Module._mm_debug_ui_high() - 1]] : []);   // (the UI band too)
        const shown = e => { for (let k = e, d = 0; k >= 0 && d < 64; k = Module._bliss_ui_parent(k), d++) if (!Module._bliss_ui_alive(k) || Module._bliss_ui_get(k, 0) < 0.5) return false; return true; };
        for (const [a, b] of ends) for (let e = a; e <= b; e++) { if (!Module._bliss_ui_alive(e)) continue; const q = Module._bliss_ui_text(e); const s = q ? UTF8ToString(q) : ''; if (s && shown(e)) out.push(s); }
        return out;
      });
      console.log(`${label}: tick ${await p.evaluate(() => Module._bliss_current_tick())}; HUD (${hud.length}): ${hud.map(s => s.slice(0, 40)).join(' | ')}`);
    };
    await show('before');
    await p.keyboard.press('Digit5');
    await p.waitForTimeout(1500);
    await show('after 5');
    await p.keyboard.press('Digit9');
    await p.waitForTimeout(3000);
    await show('after 9');
  } finally { await b.close(); }
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
