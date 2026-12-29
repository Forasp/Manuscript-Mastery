// DROP-IN CO-OP IN THE SLICE (PLAN §8 M5; GDD §4.9), two MICROSOFT EDGE pages on the published game:
//
//   1. the host boots /game.html?host=<room>; a second page drops in with ?join=<room> and its
//      body is a FAIR COPY (the game's peer hook: "Simulacrum Template", the same entity on both)
//   2. the host shelves the Short Key and goes through the Reading Room's doors while the copy
//      stays in the Vestibule: on BOTH pages both rooms are awake (every room holding a body is)
//   3. the copy follows through the doors, commanded from its own page: the Vestibule sleeps on
//      both pages, the joiner's HUD names the Reading Room, and the Reading Room's covers load there
//   4. the joiner leaves: the copy is folded back into the host on the host's page
//   4b. THE HOST LEAVES: a second joiner drops in and the host's page closes; it plays on alone, goes through the doors (a room
//      changed) and saves nothing, says no "Could not save", and the 5 key gives the refusal line (#337)
//   1b. FLETT SPEAKS TO THE WHOLE HOUSE (docs/multiplayer.md): a line the host's page begins (OP_HEARD + HEARD_SAY from the
//      host's body) is said on the joiner's page too, and not again on the host's (its own, come back)
//   5. every step: tick hashes identical on both pages, the desync tripwire silent, and on both
//      pages no console error, page error, failed request or HTTP error
//
// Bodies move only by game commands (OP_GOTO, a door taken), so every peer applies them at one tick.
// Edge only (BLISS_CHROMIUM). Same setup and options as tests/e2e_boot.js.
'use strict';
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const EDGE = L.edge();
const r = L.reporter();
const W = { timeout: 180000 };                         // (the re-cut house, ~150k objects: a drop-in can take minutes on a loaded machine)

(async () => {
  const t0 = Date.now();
  const writing = L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const home = L.keyHome(writing);
  const srv = await L.serve(WEB);
  const browser = await L.launch(EDGE);
  let browser2 = null;
  const room = 'mmco' + Math.floor(Math.random() * 1e8);
  try {
    const waitFor = async (p, fn, a, what) => {
      try { await p.waitForFunction(fn, a, W); return true; }
      catch (e) {
        const info = await p.evaluate(() => window.netInfo && netInfo()).catch(() => '(page gone)');
        r.fail(`${p.tag}: ${what} (${e.message.split(/\r?\n/)[0]}) ${JSON.stringify(info)}`);
        return false;
      }
    };
    const tickOf = p => p.evaluate(() => Module._bliss_current_tick());
    async function hashesAgree(peers, label) {
      const top = Math.max(...await Promise.all(peers.map(tickOf))) + 16;
      for (const p of peers) if (!await waitFor(p, t => Module._bliss_current_tick() >= t, top, 'reach tick ' + top)) return;
      const span = [];
      for (let t = top - 15; t <= top; t++) span.push(t);
      const rows = await Promise.all(peers.map(p => p.evaluate(ts => ts.map(t => Module._bliss_tick_hash_hi(t) + ':' + Module._bliss_tick_hash_lo(t)), span)));
      for (let i = 0; i < span.length; i++)
        for (let k = 1; k < rows.length; k++)
          if (rows[k][i] !== rows[0][i]) { r.fail(`${label}: HASH MISMATCH at tick ${span[i]}: ${peers[0].tag} ${rows[0][i]}, ${peers[k].tag} ${rows[k][i]}`); return; }
      for (const p of peers) if (await p.evaluate(() => netInfo().desync) !== -1) { r.fail(`${label}: ${p.tag}'s desync tripwire`); return; }
      r.ok(`${label}: ticks ${span[0]}..${top} hash-identical on ${peers.map(p => p.tag).join(' and ')}, tripwire silent`);
    }

    // ---- 1. the host, then a joiner: a fair copy ----
    const H = await L.watchedPage(browser, srv.base, '?host=' + room, 'host', r);
    H.tag = 'host';
    await waitFor(H, () => typeof inGame !== 'undefined' && inGame && window.netInfo && netInfo().role === 'host' && Module._bliss_current_tick() > 20,
                  null, 'boot and host');
    if (await game.waitHud(H, /teja/, 30)) r.ok(`game.html?host=${room}: the host is up, its HUD too`);
    else r.fail('host: no HUD');
    browser2 = await L.launch(EDGE);                    // each peer its own Edge, as two players' machines
    const J = await L.watchedPage(browser2, srv.base, '?join=' + room, 'joiner', r);
    J.tag = 'joiner';
    // its own boot first (as long as the host's: the house is ~40k objects), THEN the drop-in's own minute
    await J.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 180000 }).catch(() => {});
    await waitFor(J, () => window.netInfo && netInfo().phase === 'playing', null, 'drop in');
    const slot = await J.evaluate(() => netInfo().slot);
    r.ok(`game.html?join=${room}: dropped in as slot ${slot}`);
    await game.frames(H, 20);
    const simsH = await game.activeNamed(H, 'Simulacrum Template'), simsJ = await game.activeNamed(J, 'Simulacrum Template');
    if (simsH.length === 1 && simsJ.length === 1 && simsH[0] === simsJ[0]) r.ok(`the joiner's body is a fair copy, entity ${simsH[0]} on both pages`);
    else r.fail(`fair copies: host sees [${simsH}], joiner sees [${simsJ}] (want one, the same)`);
    const sim = simsH[0];
    if (await game.waitHud(J, /The Vestibule/, 10)) r.ok("the joiner's HUD names the Vestibule");
    else r.fail("joiner: the HUD does not name the Vestibule");
    await hashesAgree([H, J], 'after the drop-in');

    // ---- 1b. a line the host's page begins: the joiner's says it too ----
    {
      const lines = require(path.join(L.ROOT, 'project', 'data', 'voice_lines.json')).voice_lines.lines;
      const line = lines.find(l => /^vo_flett_/.test(l.id) && !/opening/.test(l.id)) || lines[0];
      let h = 2166136261;                                // fact_hash: FNV-1a, never 0
      for (const ch of Buffer.from(line.id, 'utf8')) h = Math.imul(h ^ ch, 16777619) >>> 0;
      if (!h) h = 1;
      const voice = p => p.evaluate(() => Module._mm_debug_voice ? UTF8ToString(Module._mm_debug_voice()) : '');
      const hostBody = (await game.ids(H, ['Librarian'])).Librarian;
      const before = await voice(H);
      await game.cmd(H, 126, hostBody, h | 0, 0x100);    // OP_HEARD, b = HEARD_SAY: the host's page has begun it
      let said = '';
      for (let i = 0; i < 40 && !said.includes('saying ' + line.id); ++i) { await game.frames(J, 3); said = await voice(J); }
      if (said.includes('saying ' + line.id)) r.ok(`the host's line ${line.id} is said on the joiner's page too`);
      else r.fail(`joiner: ${line.id} not said (${said || 'no voice hook'})`);
      await game.frames(H, 10);
      const after = await voice(H);
      if (!after.includes('saying ' + line.id) || before.includes('saying ' + line.id)) r.ok("the host's page does not say its own line a second time");
      else r.fail(`host: its own line said again (${after})`);
      await hashesAgree([H, J], 'after a line for the house');
    }

    const names = ['Librarian', 'Reading Room Doors', 'Room: Vestibule', 'Vestibule', 'Reading Room'];
    const ids = await game.ids(H, names);
    const idsJ = await game.ids(J, names);
    ids.key = await game.byField0(H, 'MMItem', home.id);
    idsJ.key = await game.byField0(J, 'MMItem', home.id);
    ids.home = await game.byField0(H, 'MMSlot', home.rule);
    idsJ.home = await game.byField0(J, 'MMSlot', home.rule);
    names.push('key', 'home');
    let missing = 0;
    for (const n of names) if (ids[n] === undefined || ids[n] < 0 || ids[n] !== idsJ[n]) { r.fail(`"${n}": host ${ids[n]}, joiner ${idsJ[n]}`); ++missing; }
    if (!missing && sim !== undefined) {
      const pl = ids.Librarian, centre = await game.where(H, ids['Room: Vestibule']);
      const awake = async (p, name) => game.regionAwake(p, ids[name]);

      // ---- 2. the host through the doors; the copy stays ----
      await game.shelveKey(H, pl, home, centre);                  // the Short Key: every volume shelved
      await game.cmd(H, 121, pl, 0, 30);                          // the Vestibule a quarter restored (the director's gate)
      await game.frames(H, 10);
      await game.standBy(H, pl, ids['Reading Room Doors'], centre);
      await game.cmd(H, OP.GRAB, pl, ids['Reading Room Doors']);
      await game.frames(H, 30);
      await game.frames(J, 30);
      const hx = [(await game.where(H, pl))[0], (await game.where(J, pl))[0]];
      if (hx[0] > 200 && hx[1] > 200) r.ok(`the host went through the doors (x ${hx[0].toFixed(1)} m; the joiner sees ${hx[1].toFixed(1)} m)`);
      else r.fail(`the host's body: x ${hx[0].toFixed(1)} on the host, ${hx[1].toFixed(1)} on the joiner (want > 200)`);
      for (const p of [H, J]) {
        if (await awake(p, 'Vestibule') && await awake(p, 'Reading Room')) r.ok(`${p.tag}: the Vestibule (the copy) and the Reading Room (the host) are both awake`);
        else r.fail(`${p.tag}: Vestibule awake ${await awake(p, 'Vestibule')}, Reading Room awake ${await awake(p, 'Reading Room')} (want both)`);
      }
      await hashesAgree([H, J], 'one body in each room');

      // ---- 3. the copy follows, from its own page ----
      await game.standBy(J, sim, ids['Reading Room Doors'], centre);
      await game.cmd(J, OP.GRAB, sim, ids['Reading Room Doors']);
      await game.frames(J, 30);
      await game.frames(H, 30);
      const sx = [(await game.where(H, sim))[0], (await game.where(J, sim))[0]];
      if (sx[0] > 200 && sx[1] > 200) r.ok(`the copy went through the doors from its own page (x ${sx[1].toFixed(1)} m)`);
      else r.fail(`the copy: x ${sx[0].toFixed(1)} on the host, ${sx[1].toFixed(1)} on the joiner (want > 200)`);
      for (const p of [H, J]) {
        if (!await awake(p, 'Vestibule') && await awake(p, 'Reading Room')) r.ok(`${p.tag}: the Vestibule sleeps, the Reading Room is awake`);
        else r.fail(`${p.tag}: Vestibule awake ${await awake(p, 'Vestibule')}, Reading Room awake ${await awake(p, 'Reading Room')}`);
      }
      if (await game.waitHud(J, /The Reading Room/, 10)) r.ok("the joiner's HUD names the Reading Room");
      else r.fail("joiner: the HUD does not name the Reading Room");
      await game.covers(J, 'reading-room', 60000, r, 'joiner');
      await J.waitForTimeout(1500);                       // the portal's fade (0.45 s) long gone
      const seen = await game.frameStats(J);
      if (seen.mean >= 12 && seen.hud >= 150) r.ok(`joiner: the Reading Room is lit after its portal (mean luminance ${seen.mean}, HUD ${seen.hud})`);
      else r.fail(`joiner: near-black after its portal (mean luminance ${seen.mean}, HUD ${seen.hud})`);
      await hashesAgree([H, J], 'both in the Reading Room');

      // ---- 4. the joiner leaves: the copy folds back into the host ----
      await browser2.close();
      browser2 = null;
      const gone = await waitFor(H, () => {
        for (let e = 0; e <= (Module._bliss_high_index ? Module._bliss_high_index() : 40000); e++)
          if (UTF8ToString(Module._bliss_object_name(e)) === 'Simulacrum Template' && Module._bliss_object_active(e)) return false;
        return true;
      }, null, 'the copy folded back');
      if (gone) r.ok('the joiner left: the copy is folded back into the host');
      await game.frames(H, 30);

      // ---- 4b. THE HOST LEAVES (#337: the autosave on a former joiner's page): a second joiner drops in, the host's page closes;
      // the joiner plays on alone and is "host" again, but its world is still the librarian's. A room changed there must not
      // try to save (no "Could not save", no "Saved.", no save written), and the 5 key says why, in the refusal line ----
      browser2 = await L.launch(EDGE);
      const J2 = await L.watchedPage(browser2, srv.base, '?join=' + room, 'joiner 2', r);
      J2.tag = 'joiner 2';
      await J2.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 180000 }).catch(() => {});
      if (await waitFor(J2, () => window.netInfo && netInfo().phase === 'playing', null, 'drop in (second joiner)')) {
        await game.frames(H, 20);
        const sims = await game.activeNamed(J2, 'Simulacrum Template');
        const sim2 = sims.length === 1 ? sims[0] : undefined;
        if (sim2 === undefined) r.fail(`second joiner: copies [${sims}] (want one)`);
        // what this page has kept: the quick save's bytes, and the note the title's Continue row reads
        const kept = () => J2.evaluate(() => {
          let file = 'none';
          for (let i = 0; i < Module._bliss_files_total(); i++) {
            if (UTF8ToString(Module._bliss_file_name_at(i)) !== 'mm/quick.sav') continue;
            const at = Module._bliss_file_data_at ? Module._bliss_file_data_at(i) : 0, n = Module._bliss_file_size_at ? Module._bliss_file_size_at(i) : -1;
            let h = 2166136261;
            if (at) for (let k = 0; k < n; k++) { h ^= Module.HEAPU8[at + k]; h = Math.imul(h, 16777619) >>> 0; }
            file = `${n} bytes, ${h.toString(16)}`;
          }
          let note = '';
          try { note = localStorage.getItem('bliss:persist:mm.save_note') || ''; } catch (e) {}
          return file + ' | note "' + note + '"';
        });
        const before = await kept();
        await H.close();                                          // the host's page closes: the session ends with it
        if (await waitFor(J2, () => !netInfo().active, null, 'see the session end with the host')) {
          const t = await tickOf(J2);
          if (await waitFor(J2, t => Module._bliss_current_tick() > t + 20, t, 'play on alone')) r.ok('the host left: the second joiner plays on alone');
          await J2.waitForTimeout(22000);                         // (past the room autosave's gap, 20 s: a room changed now would save)
          if (sim2 !== undefined) {
            const vestibule = await game.where(J2, ids['Room: Vestibule']);
            const seen = new Set((await game.hud(J2)).filter(s => /Could not save|Saved\./.test(s)));   // (what was up before: an old line, not this room's)
            const x0 = (await game.where(J2, sim2))[0];
            await game.standBy(J2, sim2, ids['Reading Room Doors'], vestibule);
            await game.cmd(J2, OP.GRAB, sim2, ids['Reading Room Doors']);
            await game.frames(J2, 30);
            const x1 = (await game.where(J2, sim2))[0];
            if (x1 > 200) r.ok(`the second joiner went through the doors alone (x ${x0.toFixed(1)} -> ${x1.toFixed(1)} m)`);
            else r.fail(`the second joiner's body: x ${x0.toFixed(1)} -> ${x1.toFixed(1)} (want > 200: no room changed, the autosave not asked)`);
            await J2.waitForTimeout(3000); await game.frames(J2, 10);
            const lines = await game.hud(J2);
            const bad = lines.filter(s => /Could not save|Saved\./.test(s) && !seen.has(s));
            if (!bad.length) r.ok('a room changed after the host left: no "Could not save", no "Saved."');
            else r.fail(`a room changed after the host left: the HUD says ${JSON.stringify(bad)}`);
            const after = await kept();
            if (after === before) r.ok(`...and nothing was saved (${after})`);
            else r.fail(`...but this page saved: before ${before}, after ${after}`);
            await J2.keyboard.press('Digit5');                    // the 5 key: the player's own save
            if (await game.waitHud(J2, /Only the librarian keeps the save/, 10)) r.ok('the 5 key: the joiner\'s refusal line');
            else r.fail(`the 5 key: no refusal line; the HUD says ${JSON.stringify((await game.hud(J2)).filter(s => /sav/i.test(s)))}`);
            if (await kept() === before) r.ok('...and still nothing saved');
            else r.fail('the 5 key saved the librarian\'s house on the second joiner\'s page');
          }
        }
      }
    }
  } finally {
    if (browser2) await browser2.close();
    await browser.close();
    srv.stop();
  }
  console.log(`e2e_coop: ${r.failures.length ? r.failures.length + ' failure(s)' : 'clean'} in ${((Date.now() - t0) / 1000).toFixed(0)} s`);
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
