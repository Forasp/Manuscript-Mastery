#!/usr/bin/env node
// DOES AN EXPORTED BUNDLE BOOT FROM A PLAIN STATIC HOST? (docs/shipping.md)
//
// Serves the bundle with tools/static_server.js (files only: no /api, no project routes),
// opens its page in Edge (BLISS_CHROMIUM) and waits until the game has ticked. It fails on:
//   * any request for /api/... (the bundle must need no server API);
//   * any request the host answered with an error, or that failed;
//   * an uncaught page error;
//   * no boot within the time allowed, or a blank frame;
//   * more than --max-unlisted files (3) read that the project's first-load list does not have, all of them named.
//     THE FIRST LOAD ENDS when the first room is ready (the renderer's start room: popIn.boot.start_room_ms, or its
//     timeout): what is read after that is streaming (a room behind an open door coming in), counted apart and never
//     against the list. A page with no such signal (the simple model, no renderer) counts every read to the tick, as before.
// Run it with the host answering Range (the packs are read member by member) and without
// (--no-range: whole packs), as the two kinds of static host do.
//
//   BLISS_CHROMIUM=<edge> node tests/static_boot.js <bundle dir> [--no-range] [--ticks 60]
//        [--timeout 120] [--shot file.png] [--entry index.html]
//        [--max-unlisted 3] [--record-first-load <file.json>]
//   const { staticBoot } = require('./static_boot.js');
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { startStaticServer } = require('../tools/static_server.js');
const { bundleDirFile } = require('../tools/export_static.js');

// WHAT A BOOT READ THAT THE FIRST-LOAD LIST DOES NOT HAVE (project.json export.first_load, docs/shipping.md > Packs and
// the first load). dir: the bundle's directory (first_packs: how many packs hold the boot files and the list; only an
// export with a list has it); reads: static_fetch's [file, pack, offset, length]. costMB is what those files make a
// host without Range send: every pack outside the first ones that holds one of them, whole. null: nothing to compare.
function firstLoad(dir, reads) {
  if (!dir || !dir.first_packs) return null;
  const seen = new Map(); for (const r of reads) if (!seen.has(r[0])) seen.set(r[0], r);
  const miss = [...seen.values()].filter(r => r[1] >= dir.first_packs);
  const mb = n => +(n / 1048576).toFixed(1), packs = [...new Set(miss.map(r => r[1]))];
  return { read: seen.size, unlisted: miss.length, unlistedMB: mb(miss.reduce((s, r) => s + r[3], 0)),
           packs: packs.length, costMB: mb(packs.reduce((s, p) => s + dir.sizes[p], 0)), names: miss.map(r => r[0]) };
}

async function staticBoot({ dir, range = true, ticks = 60, timeoutS = 120, shot = null, entry = 'index.html', reads = null, record = null, maxUnlisted = 3, log = console.log }) {
  const srv = await startStaticServer({ root: dir, port: 0, range });
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const problems = [];
  try {
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 } });
    // the moment the first room is ready, and how many members had been read by then (every page of a gated export too)
    await ctx.addInitScript(() => {
      const iv = setInterval(() => {
        try {
          if (typeof BlissLighting === 'undefined' || !BlissLighting.streamStats) return;
          const b = (BlissLighting.streamStats().popIn || {}).boot;
          if (!b || (b.start_room_ms == null && !b.room_timed_out)) return;
          const st = window.BLISS_STATIC_STATS;
          window.__blissFirstRoom = { reads: st && st.reads ? st.reads.length : null, start_room_ms: b.start_room_ms,
                                      // the moment itself on the page clock (the renderer's streamed_at + start_room)
                                      ready_page_ms: b.start_room_ms != null && b.streamed_at_ms != null ? b.streamed_at_ms + b.start_room_ms : null,
                                      timed_out: !!b.room_timed_out, at: Math.round(performance.now()) };
          clearInterval(iv);
        } catch (e) {}
      }, 50);
    });
    const page = await ctx.newPage();
    page.on('pageerror', e => problems.push('page error: ' + e.message));
    page.on('requestfailed', r => problems.push(`request failed: ${r.url()} (${r.failure() && r.failure().errorText})`));
    page.on('response', r => { if (r.status() >= 400) problems.push(`HTTP ${r.status()}: ${r.url()}`); });
    if (process.env.SB_DEBUG) page.on('console', m => log('  [page] ' + m.text()));
    const t0 = Date.now();
    await page.goto(srv.url + entry);
    // a GATED export (shell/gate.html as the entry): the gate checks this browser and goes on to the game
    // page, so the wait outlives one navigation; a gate that shows its splash instead fails here, saying why
    const deadline = Date.now() + timeoutS * 1000;
    let waitErr = null;
    for (;;) {
      try {
        await page.waitForFunction(n => (typeof Module === 'object' && Module._bliss_current_tick &&
          Module._bliss_current_tick() >= n) || (document.body && document.body.classList.contains('unsupported')),
          ticks, { timeout: Math.max(1000, deadline - Date.now()), polling: 100 });
        waitErr = null;
        break;
      } catch (e) {
        waitErr = e;
        if (!/context was destroyed|navigat/i.test(String(e && e.message)) || Date.now() > deadline) break;
      }
    }
    const gateWhy = await page.evaluate(() => document.body && document.body.classList.contains('unsupported')
      ? (document.getElementById('why') || {}).textContent || 'no reason' : null).catch(() => null);
    if (gateWhy) problems.push(`the browser gate showed its splash: ${gateWhy}`);
    try {
      if (waitErr) throw waitErr;
    } catch (e) {
      const tick = await page.evaluate(() => typeof Module === 'object' && Module._bliss_current_tick ? Module._bliss_current_tick() : -1).catch(() => -2);
      problems.push(`did not reach tick ${ticks} in ${timeoutS} s (tick ${tick})`);
    }
    const bootMs = Date.now() - t0;
    const info = await page.evaluate(() => ({
      tick: typeof Module === 'object' && Module._bliss_current_tick ? Module._bliss_current_tick() : -1,
      title: document.title,
      stats: window.BLISS_STATIC_STATS || null,
      backend: typeof BlissLighting !== 'undefined' && BlissLighting.backend ? String(BlissLighting.backend()) : null,
      firstRoom: window.__blissFirstRoom || null,
    })).catch(() => ({}));
    // a frame that is not one colour (something was drawn)
    const png = await page.screenshot({ path: shot || undefined });
    const spread = await page.evaluate(async b64 => {
      const img = await createImageBitmap(await (await fetch('data:image/png;base64,' + b64)).blob());
      const c = new OffscreenCanvas(img.width, img.height), g = c.getContext('2d');
      g.drawImage(img, 0, 0);
      const d = g.getImageData(0, 0, img.width, img.height).data;
      const seen = new Set();
      for (let i = 0; i < d.length; i += 4 * 97) seen.add((d[i] >> 4) << 8 | (d[i + 1] >> 4) << 4 | (d[i + 2] >> 4));
      return seen.size;
    }, png.toString('base64'));
    if (spread < 8) problems.push(`the frame is blank (${spread} colours)`);
    const api = srv.requests.filter(r => r.path.startsWith('/api/'));
    for (const r of api) problems.push(`asked the host for an API: ${r.method} ${r.path}`);
    const bytes = srv.requests.reduce((s, r) => s + r.bytes, 0);
    // --reads <file>: every member the page read (static_fetch's stats.reads) and every request the host
    // answered, for working out what a layout costs a host without Range (docs/shipping.md > Packs)
    if (reads) fs.writeFileSync(reads, JSON.stringify({ range, tick: info.tick, reads: (info.stats && info.stats.reads) || [],
      requests: srv.requests.map(r => [r.path, r.range, r.status, r.bytes]) }));
    // THE FIRST-LOAD LIST (project.json export.first_load, docs/shipping.md > Packs and the first load): what this boot
    // read that the list did not have, from the bundle's own layout (its directory's first_packs); --record-first-load writes it
    const allReads = (info.stats && info.stats.reads) || [];
    // the first load: the reads up to the first room's ready; the rest is streaming
    // ...by TIME when the reads carry it (static_fetch: [file, pack, offset, length, asked, in]) and the moment is known: a read
    // in by the first room's ready is the first load. The count the poll saw is up to 50 ms (more under a long task) late, and
    // reads that came in meanwhile were counted as the first load (a release gate's 9 of the next room's materials)
    const ready = info.firstRoom && info.firstRoom.ready_page_ms;
    const timed = ready != null && allReads.length && allReads.every(r => typeof r[5] === 'number');
    const polled = info.firstRoom && typeof info.firstRoom.reads === 'number' ? info.firstRoom.reads : allReads.length;
    const readList = timed ? allReads.filter(r => r[5] <= ready) : allReads.slice(0, polled);
    const cut = readList.length;
    const late = timed ? Math.max(0, polled - cut) : 0;
    const firstNames = new Set(readList.map(r => r[0]));
    const streamed = new Set(allReads.slice(cut).map(r => r[0]).filter(f => !firstNames.has(f))).size;
    let first = null;
    try { first = firstLoad(JSON.parse(fs.readFileSync(bundleDirFile(dir), 'utf8')), readList); }
    catch (e) { /* a bundle of plain files has no packs */ }
    // (recording is what mends it, so it is no failure then)
    if (first && !record && first.unlisted > maxUnlisted)
      problems.push(`${first.unlisted} files of the first load are not in the first-load list (at most ${maxUnlisted}): record it again (docs/shipping.md > Packs and the first load)`);
    if (record) {
      const seen = [...new Set(readList.map(r => r[0]))];
      if (problems.length || !seen.length) problems.push('--record-first-load: nothing recorded (a clean boot of a packed bundle is needed)');
      else {
        fs.writeFileSync(record, JSON.stringify({ what: 'The files a first load reads, in order. Recorded, not edited: bliss/docs/shipping.md > Packs and the first load',
                                                  files: seen }, null, 1) + '\n');
        log(`  recorded ${seen.length} files to ${record}`);
      }
    }
    const res = { ok: problems.length === 0, first, firstRoom: info.firstRoom || null, streamed, problems, bootMs, tick: info.tick, title: info.title, stats: info.stats,
                  requests: srv.requests.length, ranged: srv.requests.filter(r => r.status === 206).length,
                  bytes, colours: spread, range };
    log(`${res.ok ? 'OK' : 'FAIL'}: ${path.resolve(dir)} from a plain static host (range ${range ? 'on' : 'off'}): ` +
        `tick ${res.tick} after ${(bootMs / 1000).toFixed(1)} s, "${res.title}", ${res.requests} requests ` +
        `(${res.ranged} ranged), ${(bytes / 1048576).toFixed(1)} MB` +
        (res.stats ? `; packs: ${res.stats.members} members read, ${res.stats.ranged} by range, ${res.stats.wholePacks} whole` : ''));
    log(info.firstRoom ? `  the first room ready at ${info.firstRoom.start_room_ms != null ? info.firstRoom.start_room_ms + ' ms' : 'its timeout'} ` +
                         `(page ${ready != null ? ready : info.firstRoom.at} ms): the first load is the ${cut} reads in by then${timed ? ' (by their times)' : ''}; ` +
                         `${streamed} more files streamed after it, not counted` + (late ? `; ${late} came in between it and the poll that saw it (${info.firstRoom.at} ms)` : '')
                       : `  no first-room signal (no renderer): every read to tick ${info.tick} counted`);
    if (first) {
      log(`  first load: ${first.read} files read, ${first.unlisted} not in the first-load list` +
          (first.unlisted ? ` (${first.unlistedMB} MB; without Range they cost ${first.packs} more packs, ${first.costMB} MB):` : ''));
      // (with the reads' times: asked and in, against the first room's ready)
      const at = new Map(readList.map(r => [r[0], r]));
      for (const n of first.names.slice(0, 40)) {
        const r = at.get(n);
        log('    ' + n + (timed && r ? `  (asked ${r[4] - ready} ms, in ${r[5] - ready} ms from the first room's ready)` : ''));
      }
      if (first.unlisted > 40) log(`    ... and ${first.unlisted - 40} more`);
    }
    for (const p of problems.slice(0, 20)) log('  ' + p);
    return res;
  } finally {
    await browser.close().catch(() => {});
    await srv.close();
  }
}

module.exports = { staticBoot, firstLoad };

if (require.main === module) {
  const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
  const dir = process.argv[2];
  if (!dir || dir.startsWith('--')) { console.error('usage: node tests/static_boot.js <bundle dir> [--no-range] [--ticks N] [--reads <file.json>] [--max-unlisted N] [--record-first-load <file.json>]'); process.exit(2); }
  staticBoot({ dir, range: !process.argv.includes('--no-range'), ticks: +arg('ticks', 60), timeoutS: +arg('timeout', 120),
               shot: arg('shot', null), entry: arg('entry', 'index.html'), reads: arg('reads', null), record: arg('record-first-load', null),
               maxUnlisted: +arg('max-unlisted', 3) })
    .then(r => process.exit(r.ok ? 0 : 1), e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
}
