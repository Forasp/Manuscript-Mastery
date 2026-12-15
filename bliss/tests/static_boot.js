#!/usr/bin/env node
// DOES AN EXPORTED BUNDLE BOOT FROM A PLAIN STATIC HOST? (docs/shipping.md)
//
// Serves the bundle with tools/static_server.js (files only: no /api, no project routes),
// opens its page in Edge (BLISS_CHROMIUM) and waits until the game has ticked. It fails on:
//   * any request for /api/... (the bundle must need no server API);
//   * any request the host answered with an error, or that failed;
//   * an uncaught page error;
//   * no boot within the time allowed, or a blank frame.
// Run it with the host answering Range (the packs are read member by member) and without
// (--no-range: whole packs), as the two kinds of static host do.
//
//   BLISS_CHROMIUM=<edge> node tests/static_boot.js <bundle dir> [--no-range] [--ticks 60]
//        [--timeout 120] [--shot file.png] [--entry index.html]
//   const { staticBoot } = require('./static_boot.js');
'use strict';
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { startStaticServer } = require('../tools/static_server.js');
const { bundleDirFile } = require('../tools/export_static.js');

async function staticBoot({ dir, range = true, ticks = 60, timeoutS = 120, shot = null, entry = 'index.html', reads = null, record = null, log = console.log }) {
  const srv = await startStaticServer({ root: dir, port: 0, range });
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const problems = [];
  try {
    const page = await (await browser.newContext({ viewport: { width: 1280, height: 720 } })).newPage();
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
    const readList = (info.stats && info.stats.reads) || [];
    const seenAt = new Map(); for (const r of readList) if (!seenAt.has(r[0])) seenAt.set(r[0], r);
    let first = null;
    try {
      const dir2 = JSON.parse(fs.readFileSync(bundleDirFile(dir), 'utf8'));
      if (dir2.first_packs) {
        const miss = [...seenAt.values()].filter(r => r[1] >= dir2.first_packs);
        first = { read: seenAt.size, unlisted: miss.length, unlistedMB: +(miss.reduce((s, r) => s + r[3], 0) / 1048576).toFixed(1),
                  share: seenAt.size ? miss.length / seenAt.size : 0, names: miss.slice(0, 5).map(r => r[0]) };
      }
    } catch (e) { /* a bundle of plain files has no packs */ }
    if (record) {
      if (problems.length || !seenAt.size) problems.push('--record-first-load: nothing recorded (a clean boot of a packed bundle is needed)');
      else {
        fs.writeFileSync(record, JSON.stringify({ what: 'The files a first load reads, in order. Recorded, not edited: bliss/docs/shipping.md > Packs and the first load',
                                                  files: [...seenAt.keys()] }, null, 1) + '\n');
        log(`  recorded ${seenAt.size} files to ${record}`);
      }
    }
    const res = { ok: problems.length === 0, first, problems, bootMs, tick: info.tick, title: info.title, stats: info.stats,
                  requests: srv.requests.length, ranged: srv.requests.filter(r => r.status === 206).length,
                  bytes, colours: spread, range };
    log(`${res.ok ? 'OK' : 'FAIL'}: ${path.resolve(dir)} from a plain static host (range ${range ? 'on' : 'off'}): ` +
        `tick ${res.tick} after ${(bootMs / 1000).toFixed(1)} s, "${res.title}", ${res.requests} requests ` +
        `(${res.ranged} ranged), ${(bytes / 1048576).toFixed(1)} MB` +
        (res.stats ? `; packs: ${res.stats.members} members read, ${res.stats.ranged} by range, ${res.stats.wholePacks} whole` : ''));
    if (first) {
      const pct = Math.round(first.share * 100);
      log(`  first load: ${first.read} files read, ${first.unlisted} not in the first-load list (${pct} %, ${first.unlistedMB} MB)` + (first.unlisted ? `: ${first.names.join(', ')}${first.unlisted > 5 ? ', ...' : ''}` : ''));
      if (first.share > 0.1) log(`  WARNING: ${pct} % of what a first load reads is not in the list: record it again (docs/shipping.md > Packs and the first load)`);
    }
    for (const p of problems.slice(0, 20)) log('  ' + p);
    return res;
  } finally {
    await browser.close().catch(() => {});
    await srv.close();
  }
}

module.exports = { staticBoot };

if (require.main === module) {
  const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
  const dir = process.argv[2];
  if (!dir || dir.startsWith('--')) { console.error('usage: node tests/static_boot.js <bundle dir> [--no-range] [--ticks N] [--reads <file.json>] [--record-first-load <file.json>]'); process.exit(2); }
  staticBoot({ dir, range: !process.argv.includes('--no-range'), ticks: +arg('ticks', 60), timeoutS: +arg('timeout', 120),
               shot: arg('shot', null), entry: arg('entry', 'index.html'), reads: arg('reads', null), record: arg('record-first-load', null) })
    .then(r => process.exit(r.ok ? 0 : 1), e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
}
