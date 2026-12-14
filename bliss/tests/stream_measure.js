#!/usr/bin/env node
// WHAT A PLAYER DOWNLOADS: a static bundle in Edge on a throttled connection (docs/shipping.md ▸
// Room by room). Serves the bundle with tools/static_server.js (Range on), throttles the page
// (CDP Network.emulateNetworkConditions) and measures:
//   * first playable frame: the boot screen is gone and the sim is ticking — the bytes received
//     and the seconds to it;
//   * the start room complete: every mesh the drawn rooms want is in, and every material they want
//     is resident (its images loaded);
//   * a portal: after --dwell seconds in the start room, the player (the first enabled
//     RegionOccupant) goes through a door out of an awake room into one that is not (the engine's
//     portal command); the seconds and bytes until the room it arrives in is complete.
// Works on a bundle from before room-by-room streaming too (it then loads every mesh at boot).
//
//   BLISS_CHROMIUM=<edge> node tests/stream_measure.js <bundle dir> [--mbps 25] [--rtt 40]
//        [--dwell 5] [--hint] [--timeout 600] [--json out.json] [--shot arrived.png]
'use strict';
const fs = require('fs');
const { chromium } = require('playwright');
const { startStaticServer } = require('../tools/static_server.js');

const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };

// in the page: is everything the drawn rooms want here?
const ROOM_READY = () => {
  const tstr = i => UTF8ToString(Module._bliss_table_str(i));
  const missing = { meshes: [], materials: [] };
  if (Module._bliss_render_asset_wants) {
    const p = Module._bliss_render_asset_wants() >> 2, H = Module.HEAP32;
    for (let k = 0; k < H[p]; k++)
      if (H[p + 2 + 3 * k] === 0 && H[p + 3 + 3 * k] === 1) {
        const nm = tstr(H[p + 1 + 3 * k]);
        if (meshIds[nm] === undefined && (!window.BLISS_STREAM || !BLISS_STREAM.idx || (BLISS_STREAM.idx.assets || []).includes(nm)))
          missing.meshes.push(nm);
      }
  }
  if (typeof BlissLighting !== 'undefined' && BlissLighting.streamStats && Module._bliss_render_material_wants) {
    const st = BlissLighting.streamStats();
    const resident = new Set(st.resident), loading = new Set(st.loading);
    const p = Module._bliss_render_material_wants() >> 2, H = Module.HEAP32;
    for (let k = 0; k < H[p]; k++)
      if (H[p + 2 + 2 * k] === 0) {
        const nm = tstr(H[p + 1 + 2 * k]);
        if (loading.has(nm) || (window.BLISS_STREAM && BLISS_STREAM.mats.has(nm) && !resident.has(nm))) missing.materials.push(nm);
      }
  }
  return missing;
};

async function measure({ dir, mbps = 25, rtt = 40, dwell = 5, timeoutS = 600, shot = null, hint = false, log = console.log }) {
  const srv = await startStaticServer({ root: dir, port: 0, range: true });
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const out = { dir, mbps, rtt };
  try {
    const page = await (await browser.newContext({ viewport: { width: 1280, height: 720 } })).newPage();
    const errors = [];
    page.on('pageerror', e => errors.push(e.message));
    const cdp = await page.context().newCDPSession(page);
    await cdp.send('Network.enable');
    await cdp.send('Network.emulateNetworkConditions', { offline: false, latency: rtt,
      downloadThroughput: mbps * 1e6 / 8, uploadThroughput: Math.max(1, mbps / 5) * 1e6 / 8 });
    let received = 0;
    cdp.on('Network.dataReceived', e => { received += e.encodedDataLength || e.dataLength || 0; });
    const t0 = Date.now();
    const sec = () => (Date.now() - t0) / 1000;
    const MB = n => +(n / 1048576).toFixed(1);
    await page.goto(srv.url + 'index.html');
    const wait = (fn, arg2, what) => page.waitForFunction(fn, arg2, { timeout: timeoutS * 1000, polling: 100 })
      .catch(e => { throw new Error(what + ': ' + e.message.split('\n')[0]); });
    // 1. first playable frame
    await wait(() => !document.getElementById('loadnote') && typeof Module === 'object' && Module._bliss_current_tick &&
                     Module._bliss_current_tick() >= 2, null, 'first playable frame');
    out.firstPlayable = { s: +sec().toFixed(1), mb: MB(received) };
    log(`  first playable frame: ${out.firstPlayable.s} s, ${out.firstPlayable.mb} MB received`);
    // 2. the start room complete
    await wait(new Function('return (' + ROOM_READY.toString() + ')().meshes.length === 0 && (' +
                            ROOM_READY.toString() + ')().materials.length === 0'), null, 'start room complete');
    out.startRoom = { s: +sec().toFixed(1), mb: MB(received) };
    log(`  start room complete:  ${out.startRoom.s} s, ${out.startRoom.mb} MB received`);
    // 3. a door, after a dwell: an engine Portal out of the player's room if the scene has one; else
    // (a game whose doors are its own) the player is put into the nearest sleeping room's box. With
    // --hint the destination is named first (world_render_prefetch_region, what such a game does
    // for the rooms behind its doors), so its assets can arrive during the dwell.
    const pick = await page.evaluate(() => {
      const id = n => COMPID[n] ? COMPID[n][0] : -1;
      const nm = e => UTF8ToString(Module._bliss_object_name(e));
      const P = id('Portal'), O = id('RegionOccupant'), R = id('Region');
      if (O < 0 || R < 0) return null;
      let body = -1;
      for (let i = 0; i < Module._bliss_comp_count(O) && body < 0; i++) body = Module._bliss_comp_instance_entity(O, i);
      if (body < 0) return null;
      const here = Module._bliss_region_of(body);
      if (P >= 0) {
        const tf = COMPID.Portal[1].target;
        for (let i = 0; i < Module._bliss_comp_count(P); i++) {
          const door = Module._bliss_comp_instance_entity(P, i);
          const to = Module._bliss_comp_get(P, door, tf);
          if (to < 0 || Module._bliss_region_of(door) !== here) continue;
          const there = Module._bliss_region_of(to);
          if (there >= 0 && there !== here) return { how: 'portal', body, door, from: nm(here), to: nm(there), there };
        }
      }
      const pos = e => [0, 1, 2].map(a => Module._bliss_object_get_pos_milli(e, a));
      const f = COMPID.Region[1], b0 = pos(body);
      let best = null;
      for (let i = 0; i < Module._bliss_comp_count(R); i++) {
        const r = Module._bliss_comp_instance_entity(R, i);
        if (Module._bliss_region_awake(r)) continue;
        const rp = pos(r), c = [rp[0] + Module._bliss_comp_get(R, r, f.center_x), rp[1] + Module._bliss_comp_get(R, r, f.center_y),
                                rp[2] + Module._bliss_comp_get(R, r, f.center_z)];
        const d = Math.hypot(c[0] - b0[0], c[2] - b0[2]);
        if (!best || d < best.d) best = { d, r, c };
      }
      if (!best) return null;
      return { how: 'teleport', body, from: here >= 0 ? nm(here) : '(no room)', to: nm(best.r), there: best.r, at: best.c };
    });
    if (!pick) { out.portal = null; log('  no room to go to'); }
    else {
      if (hint) await page.evaluate(r => Module._bliss_render_prefetch_region(r, 1), pick.there);
      await page.waitForTimeout(dwell * 1000);
      const r0 = received, s0 = sec();
      if (pick.how === 'portal') await page.evaluate(([b, d]) => Module._bliss_portal_traverse(b, d), [pick.body, pick.door]);
      else await page.evaluate(([b, c]) => Module._bliss_object_set_pos_milli(b, c[0], c[1], c[2]), [pick.body, pick.at]);
      await wait(r => Module._bliss_region_awake(r) === 1, pick.there, 'the next room wakes');
      const sArrive = sec();
      await wait(new Function('return (' + ROOM_READY.toString() + ')().meshes.length === 0 && (' +
                              ROOM_READY.toString() + ')().materials.length === 0'), null, 'the next room complete');
      out.portal = { how: pick.how, hint: !!hint, from: pick.from, to: pick.to, arriveS: +(sArrive - s0).toFixed(2),
                     completeS: +(sec() - s0).toFixed(2), mb: MB(received - r0) };
      log(`  ${pick.how} "${pick.from}" -> "${pick.to}"${hint ? ' (named for prefetch ' + dwell + ' s before)' : ' (after ' + dwell + ' s)'}: ` +
          `awake in ${out.portal.arriveS} s, complete ${out.portal.completeS} s after the move, ${out.portal.mb} MB more`);
      if (shot) await page.screenshot({ path: shot });
    }
    out.totalMB = MB(received);
    out.serverMB = MB(srv.requests.reduce((s, r) => s + r.bytes, 0));
    out.stream = await page.evaluate(() => window.BLISS_STREAM ? BLISS_STREAM.stats : null);
    out.static = await page.evaluate(() => window.BLISS_STATIC_STATS || null);
    out.errors = errors;
    out.apiRequests = srv.requests.filter(r => r.path.startsWith('/api/')).length;
    out.failed = srv.requests.filter(r => r.status >= 400).length;
    log(`  ${out.totalMB} MB received in all (the host sent ${out.serverMB} MB); ${srv.requests.length} requests, ${out.failed} failed, ${out.apiRequests} to /api; page errors ${errors.length}`);
    return out;
  } finally {
    await browser.close().catch(() => {});
    await srv.close();
  }
}

module.exports = { measure };

if (require.main === module) {
  const dir = process.argv[2];
  if (!dir || dir.startsWith('--')) { console.error('usage: node tests/stream_measure.js <bundle dir> [--mbps 25] [--rtt 40] [--dwell 5]'); process.exit(2); }
  console.log(`${dir}: ${+arg('mbps', 25)} Mbps, ${+arg('rtt', 40)} ms RTT`);
  measure({ dir, mbps: +arg('mbps', 25), rtt: +arg('rtt', 40), dwell: +arg('dwell', 5), timeoutS: +arg('timeout', 600), shot: arg('shot', null), hint: process.argv.includes('--hint') })
    .then(r => { if (arg('json', null)) fs.writeFileSync(arg('json'), JSON.stringify(r, null, 2)); process.exit(r.errors.length || r.failed || r.apiRequests ? 1 : 0); },
          e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
}
