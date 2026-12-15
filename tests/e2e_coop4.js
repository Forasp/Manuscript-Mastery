// FOUR-PEER CO-OP AT THE HOUSE'S SIZE (GDD §4.9; the engine's drop-in, bliss/docs/networking.md), four
// MICROSOFT EDGE browsers on the published game, each its own browser as four players' machines:
//
//   1. the host boots ?host=<room> and plays; joiner 1 drops in MID-RUN (the host keeps commanding)
//   2. a lot of shelving: the host shelves the Short Key and then moves --shelve books (grab, carry,
//      place), joiner 1 moves books of its own at the same time, from its own page
//   3. joiners 2 and 3 LATE-JOIN into that world (a package carrying every move so far)
//   4. joiner 2 LEAVES (its browser closed, no goodbye) and REJOINS from a new browser
//   5. a LONG SESSION (--minutes, default 4): every peer walks its body and moves books on a timer;
//      every 30 s all four agree on 16 ticks of hashes, no tripwire, nobody dropped
//   every step: tick hashes identical, desync tripwires silent, no console/page error on any page
//
// MEASURED per join: the joiner's own boot (page open → in game), then the drop-in's phases from the
// page's own clock (joining → loading → catching-up → admitting → playing), the package's packed and
// unpacked size, and the joiner's and the host's long tasks during it. A table at the end.
//
//   node tests/e2e_coop4.js [--web build/web/bliss] [--minutes 4] [--shelve 40] [--no-publish] [--base URL]
//
// Bodies and books move only by game commands (OP_GOTO, OP_GRAB, OP_PLACE), so every peer applies
// them at one tick. Edge only (BLISS_CHROMIUM).
'use strict';
const path = require('path');
const L = require('./lib/e2e_game.js');
const { OP, game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const EDGE = L.edge();
const MINUTES = +L.arg('minutes', '4');
const SHELVE = +L.arg('shelve', '40');
const r = L.reporter();
const W = { timeout: 120000 };
const T0 = Date.now();
const secs = ms => (ms / 1000).toFixed(1);

// every page records its drop-in phases and long tasks on its own clock, from the first script on
const RECORDER = () => {
  window.__phases = []; window.__long = [];
  let last = '', forensics = false;
  setInterval(() => {
    try {
      // desync forensics on from the engine's first moment (bliss_hash_parts_enable, if this build has it)
      if (!forensics && typeof engineReady !== 'undefined' && engineReady) {
        forensics = true;
        if (Module._bliss_hash_parts_enable && !/noforensics/.test(location.hash)) Module._bliss_hash_parts_enable(1, -1);
        // the package's two ends, timed: the host's write (snapshot + pack), the joiner's load
        // (unpack + restore), and how far behind the joiner starts (ticks ready ahead of it)
        window.__net_t = [];
        const wrap = (name, after) => {
          const f = Module[name];
          if (!f) return;
          Module[name] = (...a) => { const t = performance.now(); const v = f(...a); window.__net_t.push([name, Math.round(performance.now() - t), v, after ? after() : 0, Date.now()]); return v; };
        };
        wrap('_bliss_net_package_write');
        wrap('_bliss_net_package_load', () => Module._bliss_net_ready_ahead());
        // the catch-up, sampled: [time, tick, ready ahead]
        window.__cu = [];
        setInterval(() => { if (window.netInfo && /catching-up|admitting/.test(netInfo().phase)) window.__cu.push([Date.now(), Module._bliss_current_tick(), Module._bliss_net_ready_ahead()]); }, 100);
        // frames a second
        window.__fps = 0; let fr = 0, ft = performance.now();
        const fcount = () => { fr++; const n = performance.now(); if (n - ft >= 2000) { window.__fps = +(fr * 1000 / (n - ft)).toFixed(1); fr = 0; ft = n; } requestAnimationFrame(fcount); };
        requestAnimationFrame(fcount);
      }
      if (!window.netInfo) return;
      const p = netInfo().phase;
      if (p !== last) { last = p; window.__phases.push([p, Date.now()]); }
    } catch (e) { /* not booted */ }
  }, 20);
  try {
    new PerformanceObserver(l => { for (const e of l.getEntries()) window.__long.push([Math.round(performance.timeOrigin + e.startTime), Math.round(e.duration)]); })
      .observe({ type: 'longtask', buffered: true });
  } catch (e) { /* no longtask API */ }
};

async function openPeer(browser, base, query, tag) {
  const ctx = await browser.newContext({ viewport: { width: 960, height: 540 } });
  await ctx.addInitScript(RECORDER);
  await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {} });   // no title
  const page = await ctx.newPage();
  const t = tag + ': ';
  page.tag = tag;
  page.logs = [];
  page.on('pageerror', e => r.fail(t + 'page error: ' + e.message));
  page.on('console', m => {
    const s = m.text();
    if (/\[net\]|\[bliss\] (joined|resynced)/.test(s)) page.logs.push([Date.now(), s]);
    if (m.type() === 'error') r.fail(t + 'console error: ' + s.slice(0, 240));
  });
  const failed = q => r.fail(`${t}request failed: ${q.url().replace(base, '')} (${(q.failure() || {}).errorText})`);
  const gaveUp = L.signalGiveUps(page, tag, failed);          // (a poll the page gave up on itself: printed, not a failure)
  page.on('requestfailed', q => { if (!gaveUp(q)) failed(q); });
  page.on('response', q => { if (q.status() >= 400) r.fail(`${t}HTTP ${q.status()}: ${q.url().replace(base, '')}`); });
  page.opened = Date.now();
  await page.goto(base + '/game.html' + query + (query.includes('?') ? '&' : '?') + 'nolock=1');   // (no pointer lock under a driver)
  return page;
}

(async () => {
  const writing = L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  const home = L.keyHome(writing);
  const srv = await L.serve(WEB);
  const room = 'mm4p' + Math.floor(Math.random() * 1e8);
  const browsers = [];
  const launch = async () => { const b = await L.launch(EDGE); browsers.push(b); return b; };
  const joins = [];
  try {
    const waitFor = async (p, fn, a, what, opts = W) => {
      try { await p.waitForFunction(fn, a, opts); return true; }
      catch (e) {
        const info = await p.evaluate(() => window.netInfo && netInfo()).catch(() => '(page gone)');
        r.fail(`${p.tag}: ${what} (${e.message.split(/\r?\n/)[0]}) ${JSON.stringify(info)}`);
        return false;
      }
    };
    const tickOf = p => p.evaluate(() => Module._bliss_current_tick());
    async function hashesAgree(peers, label) {
      const top = Math.max(...await Promise.all(peers.map(tickOf))) + 16;
      for (const p of peers) if (!await waitFor(p, t => Module._bliss_current_tick() >= t, top, 'reach tick ' + top)) return false;
      const span = [];
      for (let t = top - 15; t <= top; t++) span.push(t);
      const rows = await Promise.all(peers.map(p => p.evaluate(ts => ts.map(t => Module._bliss_tick_hash_hi(t) + ':' + Module._bliss_tick_hash_lo(t)), span)));
      for (let i = 0; i < span.length; i++)
        for (let k = 1; k < rows.length; k++)
          if (rows[k][i] !== rows[0][i]) { r.fail(`${label}: HASH MISMATCH at tick ${span[i]}: ${peers[0].tag} ${rows[0][i]}, ${peers[k].tag} ${rows[k][i]}`); return false; }
      for (const p of peers) { const d = await p.evaluate(() => netInfo().desync); if (d !== -1) { r.fail(`${label}: ${p.tag}'s desync tripwire at ${d}`); return false; } }
      r.ok(`${label}: ticks ${span[0]}..${top} hash-identical on ${peers.map(p => p.tag).join(', ')}, tripwires silent`);
      return true;
    }
    const sims = p => game.activeNamed(p, 'Simulacrum Template');

    // ---- the joiner's drop-in, measured ----
    async function join(tag, label) {
      const b = await launch();
      const J = await openPeer(b, srv.base, '?join=' + room, tag);
      peersNow.push(J);
      const before = await sims(H);
      const booted = await J.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 240000 }).then(() => Date.now(), () => 0);
      if (!booted) r.fail(`${tag}: never in game (its own boot)`);
      const ok = await waitFor(J, () => window.netInfo && netInfo().phase === 'playing', null, 'drop in', { timeout: 180000 });
      const done = Date.now();
      const phases = await J.evaluate(() => window.__phases);
      const at = n => { const x = phases.find(q => q[0] === n); return x ? x[1] : 0; };
      const jLong = await J.evaluate(() => window.__long);
      const hLong = await H.evaluate(() => window.__long);
      const t0 = at('joining') || J.opened;
      const sizeLog = (J.logs.find(l => /joined a session/.test(l[1])) || [0, ''])[1];
      const kb = +((sizeLog.match(/\((\d+) KB\)/) || [0, 0])[1]);
      const raw = await H.evaluate(() => Module._bliss_net_package_raw_bytes ? Module._bliss_net_package_raw_bytes() : 0);
      const objs = await H.evaluate(() => Module._bliss_high_index());
      const inWin = (l, a, z) => l.filter(([s, d]) => s + d >= a && s <= z);
      const worst = l => l.reduce((m, q) => Math.max(m, q[1]), 0);
      const sum = l => l.reduce((m, q) => m + q[1], 0);
      const hw = (await H.evaluate(() => window.__net_t || [])).filter(q => q[0] === '_bliss_net_package_write' && q[4] >= t0 - 1000).pop() || [0, -1, 0];
      const jl = (await J.evaluate(() => window.__net_t || [])).filter(q => q[0] === '_bliss_net_package_load').pop() || [0, -1, 0, 0];
      const cu = await J.evaluate(() => window.__cu || []);
      const cuRate = cu.length > 1 ? (cu[cu.length - 1][1] - cu[0][1]) / ((cu[cu.length - 1][0] - cu[0][0]) / 1000) : 0;
      const rec = {
        write: hw[1], load: jl[1], behind: jl[3], cuRate: Math.round(cuRate), cuMax: cu.reduce((m, q) => Math.max(m, q[2]), 0),
        tag, label, slot: ok ? await J.evaluate(() => netInfo().slot) : -1, objs,
        boot: booted ? booted - J.opened : -1,
        connect: at('loading') ? at('loading') - t0 : -1,
        transfer: at('loading') && at('catching-up') ? at('catching-up') - at('loading') : -1,
        catchup: at('catching-up') && at('admitting') ? at('admitting') - at('catching-up') : -1,
        admit: at('admitting') && at('playing') ? at('playing') - at('admitting') : -1,
        total: at('playing') ? at('playing') - t0 : done - t0,
        kb, raw: Math.round(raw / 1024),
        jLongWorst: worst(inWin(jLong, t0, done)), jLongSum: sum(inWin(jLong, t0, done)),
        hLongWorst: worst(inWin(hLong, t0, done)), hLongSum: sum(inWin(hLong, t0, done)),
      };
      joins.push(rec);
      if (ok) r.ok(`${label}: ${tag} dropped in as slot ${rec.slot}: boot ${secs(rec.boot)} s, then join ${secs(rec.total)} s ` +
                   `(connect ${secs(rec.connect)}, package ${secs(rec.transfer)}, catch-up ${secs(rec.catchup)}, admit ${secs(rec.admit)}); ` +
                   `package ${rec.kb} KB packed, ${rec.raw} KB unpacked, ${objs} objects, written in ${rec.write} ms, loaded in ${rec.load} ms; ` +
                   `${rec.behind} ticks behind after the load (most ${rec.cuMax}), catching up at ${rec.cuRate} ticks/s (host at ${await H.evaluate(() => Module._bliss_sim_hz())} Hz, ` +
                   `${await H.evaluate(() => window.__fps)} fps; joiner ${await J.evaluate(() => window.__fps)} fps); longest task joiner ${rec.jLongWorst} ms, host ${rec.hLongWorst} ms`);
      await game.frames(H, 10);
      const after = await sims(H);
      const mine = after.filter(e => !before.includes(e));
      J.body = mine.length === 1 ? mine[0] : -1;
      const onJ = await sims(J);
      if (J.body < 0 || onJ.slice().sort().join() !== after.slice().sort().join())
        r.fail(`${tag}: bodies: host [${after}] (new ${mine}), joiner [${onJ}]`);
      J.browser = b;
      return J;
    }

    // ---- 1. the host, playing; joiner 1 drops in mid-run ----
    const H = await openPeer(await launch(), srv.base, '?host=' + room, 'host');
    await waitFor(H, () => typeof inGame !== 'undefined' && inGame && window.netInfo && netInfo().role === 'host' && Module._bliss_current_tick() > 20,
                  null, 'boot and host', { timeout: 240000 });
    r.ok(`host up in ${secs(Date.now() - H.opened)} s, ${await H.evaluate(() => Module._bliss_high_index())} objects`);
    const names = ['Librarian', 'Room: Vestibule'];
    const ids = await game.ids(H, names);
    const pl = ids.Librarian, centre = await game.where(H, ids['Room: Vestibule']);
    H.body = pl;
    const vestibule = await H.evaluate(e => Module._bliss_region_of(e), ids['Room: Vestibule']);
    // the Vestibule's books and slots, by component, in authoring order (the same on every page)
    const inRoom = (p, type) => p.evaluate(([type, reg]) => {
      const t = COMPID[type][0], out = [];
      for (let i = 0, n = Module._bliss_comp_count(t); i < n; i++) {
        const e = Module._bliss_comp_instance_entity(t, i);
        if (Module._bliss_region_of(e) === reg) out.push(e);
      }
      return out;
    }, [type, vestibule]);
    void inRoom;
    // the Vestibule's books (writing's ids) and shelf slots (their rules), by component
    const bookIds = JSON.parse(require('fs').readFileSync(path.join(writing, 'books', 'vestibule.json'), 'utf8')).books.map(b => b.id);
    const byField0In = (p, type, test) => p.evaluate(([type, test]) => {
      const t = COMPID[type][0], out = [];
      const ok = test.prefix ? s => s.startsWith(test.prefix) : (set => s => set.has(s))(new Set(test.ids));
      for (let i = 0, n = Module._bliss_comp_count(t); i < n; i++) {
        const e = Module._bliss_comp_instance_entity(t, i);
        if (ok(UTF8ToString(Module._bliss_table_str(Module._bliss_comp_get(t, e, 0))))) out.push(e);
      }
      return out;
    }, [type, test]);
    const items = await byField0In(H, 'MMItem', { ids: bookIds }), slots = await byField0In(H, 'MMSlot', { prefix: 'shelf:vestibule/' });
    if (items.length && slots.length) r.ok(`the Vestibule: ${items.length} books, ${slots.length} shelf slots`);
    else r.fail(`the Vestibule: ${items.length} books, ${slots.length} shelf slots (want some of each)`);

    // THE DESYNC WATCH: the moment any page's tripwire latches, read that page's and the host's hash
    // parts at that tick (bliss_hash_parts_json) and name the component types that differ
    const seenDesync = new Set();
    let watching = true;
    const peersNow = [H];
    const watch = (async () => {
      while (watching) {
        for (const p of peersNow.slice()) {
          // a joiner is watched only once it has its package (its 'joined a session' line): before that
          // netInfo().desync is not a tick yet, and "DESYNC at tick undefined" was this watcher's own race
          if (p !== H && !(p.logs || []).some(x => /joined a session|resynced:/.test(x[1]))) continue;
          const d = await p.evaluate(() => window.netInfo ? netInfo().desync : -1).catch(() => -1);
          if (!Number.isInteger(d) || d < 0 || seenDesync.has(p.tag + d)) continue;
          seenDesync.add(p.tag + d);
          const others = peersNow.filter(q => q !== p);
          const parts = async q => JSON.parse(await q.evaluate(t => Module._bliss_hash_parts_json ? UTF8ToString(Module._bliss_hash_parts_json(t)) : '{"missing":1}', d).catch(() => '{"missing":1}'));
          const mine = await parts(p);
          const mask = await p.evaluate(() => Module._bliss_net_desync_mask()).catch(() => 0);
          const bases = peersNow.filter(q => q !== H).map(q => {
            const l = q.logs.filter(x => /joined a session|resynced:/.test(x[1])).map(x => (x[1].match(/at tick (\d+)/) || [0, '?'])[1]);
            return `${q.tag} @ ${l.join('/') || '-'}`;
          });
          let msg = `DESYNC on ${p.tag} at tick ${d} (mask ${mask}; packages: ${bases.join(', ')})`;
          for (const q of others) {
            const theirs = await parts(q);
            if (mine.missing || theirs.missing) { msg += `; parts vs ${q.tag}: missing (${mine.missing ? p.tag : q.tag})`; continue; }
            const diff = [];
            for (let i = 0; i < mine.parts.length; i++) {
              const a = mine.parts[i], b = theirs.parts[i];
              if (!b || a[2] !== b[2] || a[3] !== b[3]) diff.push(`${a[1]}${b && a[2] !== b[2] ? ' (transforms)' : ''}${b && a[3] !== b[3] ? ' (state)' : ''}`);
            }
            msg += `; vs ${q.tag}: ${diff.length ? diff.join(', ') : 'no part differs'}`;
          }
          r.fail(msg);
        }
        await new Promise(res => setTimeout(res, 250));
      }
    })();
    // a seeded walk through the shelves: the same moves every run
    let seed = 12345;
    const rnd = n => { seed = (seed * 1103515245 + 12345) & 0x7fffffff; return seed % n; };
    async function moveBook(p, body) {
      const v = items[rnd(items.length)], s = slots[rnd(slots.length)];
      await game.standBy(p, body, v, centre);
      await game.cmd(p, OP.GRAB, body, v);
      await game.frames(p, 12);
      await game.standBy(p, body, s, centre);
      await game.frames(p, 12);
      await game.cmd(p, OP.PLACE, body, s);
      await game.frames(p, 8);
    }
    // the host keeps playing while joiner 1 arrives: a book every few seconds, from node
    let hostPlaying = true;
    // --bogus: the moves of a broken run that desynced a joiner (GRAB and PLACE aimed at entity 0,
    // walking to entity 0), kept to reproduce it
    const bogus = async () => {
      await game.standBy(H, pl, 0, centre); await game.cmd(H, OP.GRAB, pl, 0); await game.frames(H, 12);
      await game.standBy(H, pl, 0, centre); await game.frames(H, 12); await game.cmd(H, OP.PLACE, pl, 0); await game.frames(H, 8);
    };
    const hostLoop = (async () => { while (hostPlaying) { await (L.flag('bogus') ? bogus() : moveBook(H, pl)).catch(() => {}); await H.waitForTimeout(1500).catch(() => {}); } })();
    const J1 = await join('j1', 'drop-in mid-run');
    hostPlaying = false; await hostLoop;
    await hashesAgree([H, J1], 'host + j1');
    if (L.flag('codec')) {
      // CODECS, measured on this world: the browser's own deflate (CompressionStream) over the raw
      // snapshot and over the engine's LZ-packed package, against the LZ alone
      const c = await H.evaluate(async () => {
        const n = Module._bliss_snapshot_write();
        const raw = Module.HEAPU8.slice(Module._bliss_snapshot_buffer(), Module._bliss_snapshot_buffer() + n);
        const pl = Module._bliss_net_package_write(1, 0);
        const pkg = Module.HEAPU8.slice(Module._bliss_net_package_ptr(), Module._bliss_net_package_ptr() + pl);
        const run = async (bytes, fmt, de) => {
          const t = performance.now();
          const s = new Blob([bytes]).stream().pipeThrough(de ? new DecompressionStream(fmt) : new CompressionStream(fmt));
          const out = new Uint8Array(await new Response(s).arrayBuffer());
          return [out, Math.round(performance.now() - t)];
        };
        const res = { raw: n, lz: pl };
        for (const [name, src] of [['raw', raw], ['lz', pkg]]) {
          const [z, tz] = await run(src, 'deflate-raw');
          const [, tu] = await run(z, 'deflate-raw', true);
          res[name + '_deflate'] = [z.length, tz, tu];
        }
        return res;
      });
      r.ok(`codecs on ${c.raw >> 10} KB of snapshot: LZ ${c.lz >> 10} KB; deflate(raw) ${c.raw_deflate[0] >> 10} KB in ${c.raw_deflate[1]} ms (inflate ${c.raw_deflate[2]} ms); ` +
           `deflate(LZ) ${c.lz_deflate[0] >> 10} KB in ${c.lz_deflate[1]} ms (inflate ${c.lz_deflate[2]} ms)`);
    }

    // ---- 2. a lot of shelving, on two pages at once ----
    const tShelve = Date.now();
    await game.shelveKey(H, pl, home, centre);
    await Promise.all([
      (async () => { for (let i = 0; i < SHELVE; i++) await moveBook(H, pl); })(),
      (async () => { for (let i = 0; i < SHELVE / 2; i++) await moveBook(J1, J1.body); })(),
    ]);
    r.ok(`shelving: the Short Key plus ${SHELVE} books by the host and ${SHELVE / 2} by j1 in ${secs(Date.now() - tShelve)} s`);
    await hashesAgree([H, J1], 'after the shelving');

    // ---- 3. two late joiners into the shelved world ----
    const J2 = await join('j2', 'late join after shelving');
    const J3 = await join('j3', 'late join, the fourth player');
    let all = [H, J1, J2, J3];
    await hashesAgree(all, 'four peers');

    // ---- 4. j2 leaves without a goodbye and comes back ----
    const gone = J2.body;
    peersNow.splice(peersNow.indexOf(J2), 1);
    await J2.browser.close();
    browsers.splice(browsers.indexOf(J2.browser), 1);
    await waitFor(H, e => !Module._bliss_object_active(e), gone, "j2's copy folded back");
    r.ok("j2's browser closed: the host folded its copy back");
    await hashesAgree([H, J1, J3], 'three peers after the leave');
    const J2b = await join('j2b', 'rejoin');
    all = [H, J1, J2b, J3];
    await hashesAgree(all, 'four peers after the rejoin');

    // ---- 5. the long session ----
    const end = Date.now() + MINUTES * 60000;
    let checks = 0, bad = 0;
    const walkers = all.map(p => (async () => {
      let k = 0;
      while (Date.now() < end) {
        if (k++ % 3 === 0) await moveBook(p, p.body).catch(() => {});
        else await game.cmd(p, OP.GOTO, p.body, Math.round((centre[0] + (rnd(80) - 40) / 10) * 1000), 0,
                            Math.round((centre[2] + (rnd(80) - 40) / 10) * 1000)).catch(() => {});
        await p.waitForTimeout(1500 + rnd(1500)).catch(() => {});
      }
    })());
    const t0 = await tickOf(H), w0 = Date.now();
    while (Date.now() < end) {
      await H.waitForTimeout(Math.min(30000, Math.max(0, end - Date.now())));
      const phases = await Promise.all(all.map(p => p.evaluate(() => netInfo().phase).catch(() => 'gone')));
      if (phases.some(ph => ph !== 'playing')) { r.fail(`long session: phases ${phases.join(', ')}`); bad++; break; }
      ++checks;
      if (!await hashesAgree(all, `long session, check ${checks} (${secs(Date.now() - w0)} s)`)) { bad++; break; }
    }
    await Promise.all(walkers);
    const t1 = await tickOf(H);
    const ticks = await Promise.all(all.map(tickOf));
    r.ok(`long session: ${secs(Date.now() - w0)} s, host ticks ${t0}..${t1} (${((t1 - t0) / ((Date.now() - w0) / 1000)).toFixed(1)} ticks/s), ` +
         `peers at ${ticks.join(' / ')}, ${checks} hash checks, ${bad} bad`);
    r.ok(`frames a second at the end: ${(await Promise.all(all.map(p => p.evaluate(() => window.__fps)))).map((f, i) => all[i].tag + ' ' + f).join(', ')}`);
    const lag = await Promise.all(all.map(p => p.evaluate(() => (window.__long || []).filter(q => q[1] > 200).length)));
    r.ok(`long tasks > 200 ms over the run: ${all.map((p, i) => p.tag + ' ' + lag[i]).join(', ')}`);
    watching = false;
    await watch;
  } finally {
    for (const b of browsers) await b.close().catch(() => {});
    srv.stop();
  }
  if (joins.length) {
    console.log('\n  join          slot objects  boot s  join s  connect package catch-up admit   KB packed  KB raw  write ms load ms behind cu t/s  longest(j/h) ms');
    for (const j of joins)
      console.log(`  ${(j.tag + ' ' + j.label).padEnd(30).slice(0, 13)} ${String(j.slot).padStart(4)} ${String(j.objs).padStart(7)} ${secs(j.boot).padStart(7)} ${secs(j.total).padStart(7)} ` +
                  `${secs(j.connect).padStart(8)} ${secs(j.transfer).padStart(7)} ${secs(j.catchup).padStart(9)} ${secs(j.admit).padStart(5)} ` +
                  `${String(j.kb).padStart(10)} ${String(j.raw).padStart(7)} ${String(j.write).padStart(8)} ${String(j.load).padStart(7)} ${String(j.behind).padStart(6)} ${String(j.cuRate).padStart(7)} ` +
                  `${(j.jLongWorst + '/' + j.hLongWorst).padStart(16)}`);
  }
  console.log(`\ne2e_coop4: ${r.failures.length ? r.failures.length + ' failure(s)' : 'clean'} in ${((Date.now() - T0) / 1000).toFixed(0)} s`);
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
