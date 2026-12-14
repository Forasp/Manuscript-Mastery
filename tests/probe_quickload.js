// PROBE: the host's quick save and quick load, alone (no session), on the full house. Prints the tick,
// the sim hold, the game's pause and the books' places digest at every step. node tests/probe_quickload.js [--host]
'use strict';
const path = require('path');
const L = require('./lib/e2e_game.js');
const { game } = L;
const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const r = L.reporter();
const sleep = ms => new Promise(res => setTimeout(res, ms));
(async () => {
  L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const srv = await L.serve(WEB);
  const b = await L.launch(L.edge());
  try {
    const p = await L.watchedPage(b, srv.base, L.flag('host') ? '?host=probe' + Date.now() : '', 'p', r);
    p.on('console', m => { if (/\[mm\]|\[bliss\]|Saved|save|load/i.test(m.text())) console.log('   [page] ' + m.text().slice(0, 200)); });
    await p.waitForFunction(() => typeof inGame !== 'undefined' && inGame && Module._bliss_current_tick() > 20, null, { timeout: 240000 });
    const pl = (await game.ids(p, ['Librarian'])).Librarian;
    const digest = () => p.evaluate(() => {
      const V = Module._bliss_entity_view() / 4, F = Module.HEAPF32, t = COMPID.MMItem[0], rows = [];
      for (let i = 0, n = Module._bliss_comp_count(t); i < n; i++) {
        const e = Module._bliss_comp_instance_entity(t, i);
        rows.push(UTF8ToString(Module._bliss_table_str(Module._bliss_comp_get(t, e, 0))) + '@' + [0, 1, 2].map(k => Math.round(F[V + e * 10 + k] * 100)).join(','));
      }
      rows.sort();
      let h = 2166136261;
      for (const s of rows) for (let k = 0; k < s.length; k++) h = Math.imul(h ^ s.charCodeAt(k), 16777619) >>> 0;
      return h;
    });
    const state = async label => {
      const s = await p.evaluate(() => ({ tick: Module._bliss_current_tick(), held: Module._bliss_sim_held(), scene: Module._bliss_scene_request_count ? Module._bliss_scene_request_count() : -1 }));
      const hud = (await game.hud(p)).filter(x => /Saved|save|load|Paused|pause/i.test(x)).slice(0, 3);
      console.log(`  ${label}: tick ${s.tick}, held ${s.held}, scene requests ${s.scene}, digest ${await digest()}, hud ${JSON.stringify(hud)}`);
      return s;
    };
    await state('booted');
    await sleep(3000);
    await game.cmd(p, 121, pl, 0, 30);                      // OP_DEBUG_SHELVE: the Vestibule to 30 % (books really move)
    await sleep(4000);
    const before = await digest();
    await state('shelved to 30 %');
    if (L.flag('pause')) { await game.cmd(p, 122, pl, 1); await game.frames(p, 20); await state('OP_PAUSE 1'); }
    await p.keyboard.press('Digit5');
    await game.frames(p, 10);
    const saved = await digest();
    await state('saved (5)');
    if (L.flag('pause')) { await game.cmd(p, 122, pl, 0); await game.frames(p, 10); }
    void before;
    await game.cmd(p, 121, pl, 0, 60);                      // more of it shelved after the save
    await sleep(4000);
    await state('shelved to 60 % (after the save)');
    await p.keyboard.press('Digit9');
    for (let i = 0; i < 12; i++) { await sleep(2500); await state(`after load +${(i + 1) * 2.5}s`); }
    const after = await digest();
    console.log(after === saved ? '  OK: the load put every book back' : `  MISMATCH: saved ${saved}, after load ${after}`);
  } finally { await b.close(); srv.stop(); }
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
