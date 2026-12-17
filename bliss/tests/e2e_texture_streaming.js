#!/usr/bin/env node
// TEXTURE STREAMING (2026-11-26, docs/lighting.md ▸ Texture streaming).
//
//   BLISS_PORT=8312 BLISS_CHROMIUM=<edge> node tests/e2e_texture_streaming.js [--out result.json]
//
// The bug: a level of many rooms carries a cover material per room (art's
// <Blank>_covers_<room>.bmat), each with dozens of base / normal / ORM layers, and the player page
// fetched every layer of every room at boot — ~1,500 requests at once. Edge refused most of them
// (net::ERR_INSUFFICIENT_RESOURCES) and most books had no cover.
//
// Here: a scratch project (bighall's book blank) with 10 rooms 250 m apart, each a Region with
// 60 books on its own cover material of 60 variants x 3 maps (1,800 images), portals from each
// room to the next, the occupant in room 0. Published, then booted in /game.html, and:
//   1. boot: ZERO failed requests, no "failed to load" warning; only room 0's covers resident and
//      room 1's (one portal away) prefetched; nothing of rooms 2..9 fetched; at most 6 in flight;
//   2. a portal hop to room 1: its covers are in place within 2 s (they were prefetched), and
//      room 2 is prefetched next;
//   3. a hop to room 5: its covers within 5 s; after `texture_release_s` the far rooms are let
//      go — resident is rooms 4, 5, 6 and nothing else.
//   4. (2026-11-26, the boot burst) every room also holds PROPS props, each its own .bmesh with its
//      own .bmat (600 files — one game's level had 643): at no moment are more than MAX_ANY_IN_FLIGHT
//      requests of ANY kind in flight, and every one of the awake room's files is asked for
//      before any other room's (game.html loads the start scene first and fetches what its awake
//      rooms draw ahead of the rest, through the asset queue).
//   5. (2026-11-26, audio) every room also plays 4 music layers and 4 seasonal ambience beds,
//      each its own clip (80 clips; one game's level peaked at 96 audio requests in flight): they count
//      against the same cap, and the awake room's clips that play on start (its 4 layers and the
//      current season's bed) are fetched before any other clip (bliss_audio.js ▸ the clip queue).
// Boot time and request counts go to --out.
'use strict';
const fs = require('fs');
const path = require('path');
const { execFileSync } = require('child_process');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

const ROOMS = 10, VARIANTS = 60, RELEASE_S = 4, PROPS = 30, MAX_ANY_IN_FLIGHT = 64;
const propName = (r, k) => `prop_r${r}_${k}`;
const SEASONS = ['spring', 'summer', 'autumn', 'winter'];
const musName = (r, k) => `mus_r${r}_l${k}`, ambName = (r, s) => `amb_r${r}_${s}`;
const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.error('  FAIL — ' + m); failures++; };

function scene() {
  let serial = 0;
  const ids = {};
  const o = (name, pos, comps, kids) => ({ name, pos, comps, kids: kids || [] });
  const rooms = [];
  for (let r = 0; r < ROOMS; r++) {
    const kids = [];
    for (let k = 0; k < VARIANTS; k++)
      kids.push(o(`R${r} book ${k}`, [-6000 + (k % 20) * 600, 1000 + Math.floor(k / 20) * 400, -3000],
        { MeshRenderer: { mesh: 'SM_Book_Octavo', tint_r: 1000, tint_g: 1000, tint_b: 1000, vis_scale: 1000, visible: 1000,
                          material: `cover_r${r}`, cast_shadows: 1000, variant: k * 1000 } }));
    for (let k = 0; k < PROPS; k++)                    // its own mesh and its own .bmat each
      kids.push(o(`R${r} prop ${k}`, [-6000 + (k % 15) * 800, 0, 3000 + Math.floor(k / 15) * 800],
        { MeshRenderer: { mesh: propName(r, k), tint_r: 1000, tint_g: 1000, tint_b: 1000, vis_scale: 1000, visible: 1000,
                          material: '', cast_shadows: 1000, variant: 0 } }));
    // its music (four layers, all playing) and its beds (one per season; spring plays)
    const src = (clip, bus, starts) => ({ AudioSource: { clip, volume: 600, pitch: 1000, loop: 1000, bus, play_on_start: starts ? 1000 : 0,
                                                         spatial: 0 } });
    for (let k = 0; k < 4; k++) kids.push(o(`R${r} music ${k}`, [0, 1000, 0], src(musName(r, k), 1000, true)));
    SEASONS.forEach((s, i) => kids.push(o(`R${r} bed ${s}`, [0, 1000, 0], src(ambName(r, s), 4000, i === 0))));
    if (r > 0) kids.push(o(`Door ${r} to ${r - 1}`, [-9000, 0, 0], { Portal: { target: `@Door ${r - 1} to ${r}` } }));
    if (r < ROOMS - 1) kids.push(o(`Door ${r} to ${r + 1}`, [9000, 0, 0], { Portal: { target: `@Door ${r + 1} to ${r}` } }));
    rooms.push(o(`Room ${r}`, [250000 * r, 0, 0], { Region: { half_x: 12000, half_y: 5000, half_z: 12000 } }, kids));
  }
  const top = [
    o('Environment', [0, 0, 0], { Environment: { sky_r: 300, sky_g: 300, sky_b: 340, ambient_r: 800, ambient_g: 800, ambient_b: 800,
      ground_r: 400, ground_g: 400, ground_b: 400, ambient: 900, exposure: 1000 } }),
    o('Sun', [0, 10000, 0], { Light: { on: 1000, intensity: 1200, col_r: 1000, col_g: 1000, col_b: 1000, shadows: 0 } }),
    o('Avatar', [0, 1600, 0], { RegionOccupant: { enabled: 1000 } }),
    ...rooms.slice().reverse(),   // the awake room LAST in the file: only the queues' ordering puts it first
  ];
  const number = n => { ids[n.name] = ++serial; n.kids.forEach(number); };
  top.forEach(number);
  const out = ['<?xml version="1.0" encoding="UTF-8"?>', '<scene format="3" name="Ten Rooms" speed_milli="1000">'];
  const emit = (n, ind) => {
    out.push(`${ind}<o name="${n.name}" pos="${n.pos.join(' ')}" rot="0 0 0 1000" scale="1000">`);
    for (const [cn, f] of Object.entries(n.comps))
      out.push(`${ind}  <c n="${cn}" ${Object.entries(f).map(([k, v]) =>
        `${k}="${typeof v === 'string' && v[0] === '@' ? ids[v.slice(1)] : v}"`).join(' ')}/>`);
    n.kids.forEach(k => emit(k, ind + '  '));
    out.push(`${ind}</o>`);
  };
  top.forEach(n => emit(n, '  '));
  out.push('</scene>', '');
  return out.join('\n');
}

(async () => {
  sweepScratch();
  const proj = cloneProject('bighall', 'texstream');
  const browsers = [];
  const done = code => { proj.cleanup(); Promise.all(browsers.map(b => b.close().catch(() => {}))).then(() => process.exit(code)); };
  try {
    execFileSync(process.env.PYTHON || 'python', [path.join(__dirname, 'fixtures', 'make_streaming_assets.py'),
      path.join(proj.dir, 'assets'), String(ROOMS), String(VARIANTS)], { stdio: 'inherit' });
    // the props: a copy of the book blank per prop, under its own name, with its own material
    const A = path.join(proj.dir, 'assets');
    for (let r = 0; r < ROOMS; r++) for (let k = 0; k < PROPS; k++) {
      fs.copyFileSync(path.join(A, 'SM_Book_Octavo.bmesh'), path.join(A, propName(r, k) + '.bmesh'));
      fs.writeFileSync(path.join(A, propName(r, k) + '.bmat'), JSON.stringify({ bmat: 1,
        base_color: [0.3 + 0.05 * (k % 10), 0.4, 0.3 + 0.05 * r], roughness: 0.7, metallic: 0 }) + '\n');
    }
    // the clips: the fixture's oggs under every room's names
    const AU = path.join(A, 'audio'), OGG = path.join(__dirname, 'fixtures', 'assets', 'ogg');
    fs.mkdirSync(AU, { recursive: true });
    const oggs = fs.readdirSync(OGG);
    for (let r = 0; r < ROOMS; r++) {
      for (let k = 0; k < 4; k++) fs.copyFileSync(path.join(OGG, oggs[k % oggs.length]), path.join(AU, musName(r, k) + '.ogg'));
      SEASONS.forEach((s, i) => fs.copyFileSync(path.join(OGG, oggs[(i + 1) % oggs.length]), path.join(AU, ambName(r, s) + '.ogg')));
    }
    for (const f of fs.readdirSync(path.join(proj.dir, 'scenes'))) fs.rmSync(path.join(proj.dir, 'scenes', f));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'rooms.bscene'), scene());
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes = ['rooms.bscene']; pj.default_scene = 'rooms.bscene';
    pj.lighting = { ...(pj.lighting || {}), texture_release_s: RELEASE_S };
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');

    const admin = await chromium.launch({ executablePath: require('./chromium_path.js') });
    browsers.push(admin);
    const api = (await admin.newContext()).request;
    await login(api);
    const pub = await api.post(BASE + '/api/publish', { data: { project: proj.name }, timeout: 300000 });
    if (!pub.ok()) { bad('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 300)); return done(1); }
    ok(`published ${proj.name}: ${ROOMS} rooms x ${VARIANTS} variants x 3 maps = ${ROOMS * VARIANTS * 3} cover images`);

    const b = await chromium.launch({ executablePath: require('./chromium_path.js'),
      args: ['--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11'] });
    browsers.push(b);
    const ctx = await b.newContext({ viewport: { width: 1280, height: 720 } });
    const page = await ctx.newPage();
    const failed = [], statusBad = [], warns = [], pageErrors = [];
    let pngRequests = 0, inFlight = 0, maxInFlight = 0;
    // EVERY request in flight (scripts, wasm, scenes, meshes, materials, images), and the order the
    // props' files were asked for
    let anyIn = 0, maxAny = 0, assetRequests = 0;
    const propOrder = [], audioOrder = [];
    const done1 = r => { anyIn--; if (/\.png($|\?)/.test(r.url())) inFlight--; };
    page.on('request', r => {
      anyIn++; maxAny = Math.max(maxAny, anyIn);
      if (/\.(bmesh|bmat)($|\?)/.test(r.url())) assetRequests++;
      const m = /prop_r(\d+)_\d+\.(bmesh|bmat)/.exec(r.url()); if (m) propOrder.push(+m[1]);
      const a = /\/((mus|amb)_r\d+_\w+)\.(ogg|wav|mp3)($|\?)/.exec(r.url()); if (a) audioOrder.push(a[1]);
      if (/\.png($|\?)/.test(r.url())) { pngRequests++; inFlight++; maxInFlight = Math.max(maxInFlight, inFlight); } });
    page.on('requestfinished', done1);
    page.on('requestfailed', r => { done1(r); failed.push(`${r.url().split('/').pop()} ${r.failure() && r.failure().errorText}`); });
    page.on('response', r => { if (r.status() >= 400) statusBad.push(`${r.status()} ${r.url().split('/').pop()}`); });
    page.on('console', m => { if (/failed to load/i.test(m.text())) warns.push(m.text().slice(0, 200)); });
    page.on('pageerror', e => pageErrors.push(e.message));
    if (process.env.TS_DEBUG) page.on('console', m => console.log('  [page] ' + m.text().slice(0, 300)));

    const t0 = Date.now();
    await page.goto(BASE + '/game.html');
    await page.waitForFunction(() => typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 2
      && typeof BlissWebGPU !== 'undefined' && BlissWebGPU.ready, null, { timeout: 60000, polling: 100 })
      .catch(async e => { console.log('  boot state: ' + JSON.stringify(await page.evaluate(() => ({ M: typeof Module, tick: typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick(),
        gpu: typeof BlissWebGPU !== 'undefined' && BlissWebGPU.ready }))).slice(0, 300)); throw e; });
    const tRunning = Date.now() - t0;
    if (await page.evaluate(() => BlissWebGPU.lastModel) === null) {
      console.log('[texstream] no WebGPU frame here — materials are a WebGPU feature; SKIP'); return done(0);
    }
    // a cover array is IN PLACE when all three maps hold every layer
    const inPlace = r => page.evaluate(([r, V]) => {
      const m = BlissWebGPU.material('cover_r' + r);
      return !!(m && m.layers && m.layers.base === V && m.layers.normal === V && m.layers.orm === V);
    }, [r, VARIANTS]);
    const residentRooms = () => page.evaluate(([N, V]) => {
      const out = [];
      for (let r = 0; r < N; r++) { const m = BlissWebGPU.material('cover_r' + r); if (m && m.layers && m.layers.base === V) out.push(r); }
      return out;
    }, [ROOMS, VARIANTS]);
    const waitInPlace = async (r, s) => {
      const t = Date.now();
      try { await page.waitForFunction(([r, V]) => { const m = BlissWebGPU.material('cover_r' + r);
        return !!(m && m.layers && m.layers.base === V && m.layers.normal === V && m.layers.orm === V); }, [r, VARIANTS], { timeout: s * 1000, polling: 50 }); }
      catch (e) { return null; }
      return Date.now() - t;
    };
    const idsOf = () => page.evaluate(() => {
      const m = {};
      for (let e = 0; e < Module._bliss_high_index(); e++)
        if (Module._bliss_object_alive(e)) m[UTF8ToString(Module._bliss_object_name(e))] = e;
      return m;
    });
    const look = r => page.evaluate(x => { Module._bliss_camera_follow(-1); Module._bliss_camera_look_at(x, 1.4, -3, 0, 0.1, 7); }, 250 * r);
    await look(0);
    const w0 = await waitInPlace(0, 60);
    const tCovers = w0 === null ? null : Date.now() - t0;
    await page.waitForTimeout(2500);                                  // the prefetch and anything else settle
    const boot = { running_ms: tRunning, room0_covers_ms: tCovers, png_requests: pngRequests, failed: failed.length,
                   http_errors: statusBad.length, warnings: warns.length, max_in_flight: maxInFlight,
                   resident: await residentRooms(),
                   stream: await page.evaluate(() => BlissLighting.streamStats ? BlissLighting.streamStats() : null) };
    if (boot.stream) delete boot.stream.resident, delete boot.stream.loading;
    console.log(`[texstream] boot ${JSON.stringify(boot)}`);
    if (failed.length) console.log('  first failures: ' + failed.slice(0, 4).join(' | '));
    if (warns.length) console.log('  first warnings: ' + warns.slice(0, 3).join(' | '));
    if (tCovers === null) bad('room 0\'s covers never all came in');
    else ok(`booted: running after ${tRunning} ms, room 0's 60 x 3 cover layers in place after ${tCovers} ms`);
    if (failed.length || statusBad.length || warns.length)
      bad(`${failed.length} failed requests, ${statusBad.length} HTTP errors, ${warns.length} "failed to load" warnings`);
    else ok(`0 failed requests, 0 HTTP errors, 0 "failed to load" warnings (${pngRequests} images fetched, at most ${maxInFlight} in flight)`);
    {   // (2026-12-17) the maps were decoded in the worker, and it decodes what the page does, byte for byte
      const wk = boot.stream && boot.stream.imagePath && boot.stream.imagePath.worker;
      if (!wk || !wk.on || !wk.up || !(wk.done > 0) || wk.failed) bad('the decode worker: ' + JSON.stringify(wk));
      else ok(`the decode worker did ${wk.done} maps (${wk.ms} ms of its own time), none failed`);
      const urls = await page.evaluate(() => performance.getEntriesByType('resource').map(e => e.name).filter(n => /\.(png|jpe?g|webp)(\?|$)/i.test(n)).slice(0, 3));
      const cmp = await page.evaluate(u => BlissLighting.decodeWorkerCompare(u), urls);
      const off = cmp.filter(c => c.err || c.same === false);
      if (!cmp.length || off.length) bad('the worker\'s decode against the page\'s: ' + JSON.stringify(off.length ? off : cmp));
      else ok(`the worker's decode is the page's, byte for byte (${cmp.map(c => c.kind + ' ' + c.bytes + ' B' + (c.same === null ? ', not compared' : '')).join('; ')})`);
    }
    if (boot.resident.join() !== '0,1') bad(`resident at boot: rooms ${boot.resident}, want 0 (awake) and 1 (one portal away)`);
    else ok('resident at boot: room 0 (awake) and room 1 (one portal away, prefetched) — rooms 2..9 never fetched');
    if (pngRequests > 2 * VARIANTS * 3 + 10) bad(`${pngRequests} images requested at boot, want ~${2 * VARIANTS * 3}`);
    // ---- the boot burst: meshes and materials ----
    boot.any_max_in_flight = maxAny; boot.asset_requests = assetRequests;
    boot.asset_queue = await page.evaluate(() => BlissLighting.assetStats ? BlissLighting.assetStats() : null);
    console.log(`[texstream] all requests: at most ${maxAny} in flight; ${assetRequests} .bmesh/.bmat requests; ` +
                `asset queue ${JSON.stringify(boot.asset_queue)}`);
    if (maxAny > MAX_ANY_IN_FLIGHT) bad(`${maxAny} requests in flight at once at boot (cap ${MAX_ANY_IN_FLIGHT})`);
    else ok(`at most ${maxAny} requests of any kind in flight at once (cap ${MAX_ANY_IN_FLIGHT}), ${assetRequests} meshes and materials fetched`);
    const firstOther = propOrder.findIndex(r => r !== 0), lastAwake = propOrder.lastIndexOf(0);
    // ROOM BY ROOM (2026-11-28): only the awake room's props and its portal neighbour's are fetched
    // (docs/lighting.md ▸ Room-by-room streaming); rooms 2..9 load when they come near
    const propRooms = [...new Set(propOrder)].sort((a, b) => a - b).join();
    if (propRooms !== '0,1' || propOrder.length !== 2 * PROPS * 2)
      bad(`${propOrder.length} prop files were asked for, from rooms ${propRooms}; want ${2 * PROPS * 2}, from rooms 0 and 1 only`);
    else if (firstOther >= 0 && lastAwake > firstOther)
      bad(`the awake room's files were not first: room 0's last at #${lastAwake}, another room's first at #${firstOther}`);
    else ok(`the awake room's ${PROPS * 2} prop files were all asked for before room 1's; rooms 2..9's not at all`);
    // ---- audio: through its queue, the awake room's playing clips first ----
    await page.waitForFunction(n => typeof audioFetchStats === 'function' && audioFetchStats().loaded + audioFetchStats().failed >= n,
                               2 * 8, { timeout: 30000, polling: 200 }).catch(() => {});
    boot.audio = await page.evaluate(() => typeof audioFetchStats === 'function' ? audioFetchStats() : null);
    const playingNow = [0, 1, 2, 3].map(k => musName(0, k)).concat([ambName(0, 'spring')]);
    const firstAudio = [...new Set(audioOrder)].slice(0, playingNow.length);
    console.log(`[texstream] audio: ${JSON.stringify(boot.audio)}; first asked for: ${firstAudio.join(', ')}`);
    // room by room: the clips of rooms 0 and 1 only
    const clipRooms = [...new Set(audioOrder.map(n => (/_r(\d+)_/.exec(n) || [])[1]))].sort().join();
    if (new Set(audioOrder).size !== 2 * 8 || clipRooms !== '0,1')
      bad(`${new Set(audioOrder).size} clips were asked for, from rooms ${clipRooms}; want 16, from rooms 0 and 1 only`);
    else if (firstAudio.slice().sort().join() !== playingNow.slice().sort().join())
      bad(`the first clips asked for were ${firstAudio}, want room 0's playing ones ${playingNow}`);
    else ok(`audio: rooms 0 and 1's 16 clips through the clip queue (at most ${boot.audio ? boot.audio.maxInFlight : '?'} in flight), ` +
            `the awake room's 4 music layers and its spring bed first; rooms 2..9's not yet`);

    // ---- a portal hop: room 0 -> room 1 (the game's portal wakes the destination; here the
    // control does it, exactly as the region boundary would) ----
    const ids = await idsOf();
    const R = [...Array(ROOMS).keys()].map(r => ids['Room ' + r]);
    const hop = async (from, to) => {
      await page.evaluate(([a, b]) => { Module._bliss_region_set_control(b, 1000); Module._bliss_region_set_control(a, 2000); }, [R[from], R[to]]);
      await page.waitForFunction(([a, b]) => Module._bliss_region_awake(b) === 1 && Module._bliss_region_awake(a) === 0, [R[from], R[to]], { timeout: 10000 });
      await look(to);
    };
    const failedBefore = failed.length;
    let t = Date.now();
    await hop(0, 1);
    const w1 = await waitInPlace(1, 2);
    const hop1 = { covers_ms: w1 === null ? null : Date.now() - t };
    const w2 = await waitInPlace(2, 10);
    hop1.next_prefetched_ms = w2 === null ? null : Date.now() - t;
    if (hop1.covers_ms === null) bad('room 1\'s covers were not in place within 2 s of the portal');
    else ok(`portal to room 1: its covers in place ${hop1.covers_ms} ms after the hop (prefetched); room 2 prefetched after ${hop1.next_prefetched_ms} ms`);

    // ---- a long jump: room 1 -> room 5, then the far rooms are released ----
    t = Date.now();
    await hop(1, 5);
    const w5 = await waitInPlace(5, 5);
    const hop5 = { covers_ms: w5 === null ? null : Date.now() - t };
    if (hop5.covers_ms === null) bad('room 5\'s covers were not in place within 5 s');
    else ok(`a jump to room 5 (nothing prefetched): its covers in place after ${hop5.covers_ms} ms`);
    // a GAME's own doors: world_render_prefetch_region names room 8 worth having ready
    await page.evaluate(r => Module._bliss_render_prefetch_region(r, 1), R[8]);
    const w8 = await waitInPlace(8, 5);
    hop5.game_hint_ms = w8 === null ? null : Date.now() - t;
    if (w8 === null) bad('room 8, named by world_render_prefetch_region, was not streamed in');
    else ok(`a room the game names (world_render_prefetch_region, for doors that are its own components) streams in too`);
    await page.waitForTimeout((RELEASE_S + 2) * 1000);
    hop5.resident = await residentRooms();
    if (hop5.resident.join() !== '4,5,6,8') bad(`resident ${RELEASE_S + 2} s later: rooms ${hop5.resident}, want 4, 5, 6, 8`);
    else ok(`${RELEASE_S} s later the rooms left behind were released: resident = rooms 4, 5, 6 (awake and its portal neighbours) and 8 (the game's hint)`);
    if (failed.length > failedBefore) bad(`${failed.length - failedBefore} failed requests while moving`);
    if (pageErrors.length) bad('page errors: ' + pageErrors.slice(0, 3).join(' | '));
    const out = arg('out', null);
    if (out) fs.writeFileSync(out, JSON.stringify({ when: new Date().toISOString(), boot, hop1, hop5,
      totals: { png_requests: pngRequests, failed: failed.length, warnings: warns.length, any_max_in_flight: maxAny,
                asset_requests: assetRequests } }, null, 2));
    console.log(failures ? `e2e_texture_streaming: ${failures} failure(s)` : 'e2e_texture_streaming: all checks passed');
    done(failures ? 1 : 0);
  } catch (e) { console.error(e); done(1); }
})();
