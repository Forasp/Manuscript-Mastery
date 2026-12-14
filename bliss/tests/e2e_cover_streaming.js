// E2E (mm/integration2 cross-feature): COVER ARRAYS x ROOMS THAT SLEEP x PORTALS — texture streaming.
//
// The game's round-4 boot fired ~1,500 cover-layer requests at once and Edge refused most of them
// (net::ERR_INSUFFICIENT_RESOURCES): most book covers never loaded. This suite builds that shape in
// a scratch copy of the `bighall` fixture project: ROOMS rooms, 250 m apart, each a Region with its
// own cover material of LAYERS layers (ROOMS x LAYERS distinct cover images), books in every room,
// and portal doors room i -> room i+1. Then, in the player shell (game.html), waiting on conditions:
//
//   1. boot: ZERO failed requests (no network failure, no HTTP error, no "layers failed to load"),
//      and the occupied room's covers arrive complete (every layer)
//   2. at most MAX_IN_FLIGHT cover requests in flight at once (the bounded queue), and a far dormant
//      room's covers are not fetched at boot (materials load for drawn rooms and one portal away)
//   3. through a portal to room 1: its covers are complete, room 2's (now one portal away) stream in,
//      room 3 is not fetched, still with zero failures and the queue's bound
//
// Needs a FIXTURE build (op 250 portals) served from build/web-fx, and Edge with WebGPU.
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject } = require('./lib/scratch_project.js');

const ROOMS = 8, LAYERS = 200, BOOKS = 24;
const MAX_IN_FLIGHT = 6;                        // lighting.texture_fetches default (docs/lighting.md ▸ Texture streaming)
const coverFile = (r, i) => `r${r}_cover_${i}.png`;
const matName = r => `room${r}_covers`;

function scene() {
  let serial = 0;
  const ids = {};
  const o = (name, pos, comps, kids) => ({ name, pos, comps, kids: kids || [] });
  const rooms = [];
  for (let r = 0; r < ROOMS; r++) {
    const kids = [];
    for (let b = 0; b < BOOKS; b++)
      kids.push(o(`R${r} book ${b}`, [-6000 + (b % 12) * 1000, 1000, -3000 + Math.floor(b / 12) * 1500], {
        MeshRenderer: { mesh: 'SM_Book_Octavo', tint_r: 1000, tint_g: 1000, tint_b: 1000, vis_scale: 915, visible: 1000,
                        material: matName(r), cast_shadows: 1000, variant: ((b * 7) % LAYERS) * 1000 } }));
    kids.push(o(`R${r} lamp`, [0, 3000, 0], { PointLight: { on: 1000, intensity: 1400, col_r: 1000, col_g: 900, col_b: 800,
      range: 9000, flicker: 0, flicker_speed: 0, shadows: 0, bounce: 250 } }));
    if (r + 1 < ROOMS) kids.push(o(`Door ${r} to ${r + 1}`, [0, 0, 11000], { Portal: { target: `@Door ${r + 1} to ${r}` } }));
    if (r > 0) kids.push(o(`Door ${r} to ${r - 1}`, [6000, 0, 11000], { Portal: { target: `@Door ${r - 1} to ${r}` } }));
    rooms.push(o(`Room ${r}`, [r * 250000, 0, 0], { Region: { half_x: 12000, half_y: 5000, half_z: 12000 } }, kids));
  }
  const top = [
    o('Avatar 0', [0, 1600, 0], { RegionOccupant: { enabled: 1000 } }),
    ...rooms,
  ];
  const number = n => { ids[n.name] = ++serial; n.kids.forEach(number); };
  top.forEach(number);
  const out = ['<?xml version="1.0" encoding="UTF-8"?>', '<scene format="3" name="Many Rooms" speed_milli="1000">'];
  const emit = (n, ind) => {
    out.push(`${ind}<o name="${n.name}" pos="${n.pos.join(' ')}" rot="0 0 0 1000" scale="1000">`);
    for (const [cn, f] of Object.entries(n.comps)) {
      const attrs = Object.entries(f).map(([k, v]) =>
        `${k}="${typeof v === 'string' && v[0] === '@' ? ids[v.slice(1)] : v}"`).join(' ');
      out.push(`${ind}  <c n="${cn}" ${attrs}/>`);
    }
    n.kids.forEach(k => emit(k, ind + '  '));
    out.push(`${ind}</o>`);
  };
  top.forEach(n => emit(n, '  '));
  out.push('</scene>', '');
  return out.join('\n');
}

(async () => {
  const W = { timeout: 60000 };
  const ok = msg => console.log('  ok — ' + msg);
  const browsers = [];
  let cleanup = () => {};
  const fail = msg => { console.error('FAIL: ' + msg); cleanup(); process.exit(1); };

  // ---- the project: ROOMS x LAYERS distinct cover files, one array material per room ----------
  const proj = cloneProject('bighall', 'covers');
  cleanup = () => { proj.cleanup(); for (const b of browsers) b.close().catch(() => {}); };
  const A = path.join(proj.dir, 'assets');
  const src = fs.readdirSync(A).filter(f => /^hall_cover_\d+\.png$/.test(f)).sort();
  const base = JSON.parse(fs.readFileSync(path.join(A, 'hall_covers.bmat'), 'utf8'));
  for (let r = 0; r < ROOMS; r++) {
    const maps = [];
    for (let i = 0; i < LAYERS; i++) {
      fs.copyFileSync(path.join(A, src[(r * 3 + i) % src.length]), path.join(A, coverFile(r, i)));
      maps.push(coverFile(r, i));
    }
    fs.writeFileSync(path.join(A, matName(r) + '.bmat'), JSON.stringify({ ...base, base_maps: maps }, null, 2) + '\n');
  }
  fs.writeFileSync(path.join(proj.dir, 'scenes', 'rooms.bscene'), scene());
  const pjPath = path.join(proj.dir, 'project.json');
  const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
  pj.scenes.push('rooms.bscene');
  pj.default_scene = 'rooms.bscene';
  pj.caps = Object.assign({}, pj.caps, { renders: Math.max(5000, (pj.caps || {}).renders || 0) });
  fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
  const admin = await chromium.launch({ executablePath: require('./chromium_path.js') });
  browsers.push(admin);
  const api = (await admin.newContext()).request;
  await login(api);
  const pub = await api.post(BASE + '/api/publish', { data: { project: proj.name } });
  if (!pub.ok()) fail('publish: ' + pub.status() + ' ' + await pub.text());
  ok(`published ${proj.name}: ${ROOMS} rooms, ${ROOMS} cover arrays of ${LAYERS} layers (${ROOMS * LAYERS} cover images)`);

  // ---- boot, watching every request ------------------------------------------------------------
  const b = await chromium.launch({ executablePath: require('./chromium_path.js'), args: ['--allow-insecure-localhost'] });
  browsers.push(b);
  const P = await (await b.newContext({ viewport: { width: 800, height: 500 } })).newPage();
  const failed = [], warned = [], errors = [];
  const requested = new Map();                                   // room -> cover requests seen
  const coverRe = /\/r(\d+)_cover_\d+\.png(\?|$)/;
  let inFlight = 0, peak = 0;
  const done = q => { if (coverRe.test(q.url())) inFlight--; };
  P.on('request', q => { const m = q.url().match(coverRe); if (!m) return;
    requested.set(+m[1], (requested.get(+m[1]) || 0) + 1); if (++inFlight > peak) peak = inFlight; });
  P.on('requestfinished', done);
  P.on('requestfailed', q => done(q) || failed.push(`${q.url().split('/').pop()} ${q.failure() && q.failure().errorText}`));
  P.on('response', r => { if (r.status() >= 400 && !/favicon/.test(r.url())) failed.push(`${r.url().split('/').pop()} HTTP ${r.status()}`); });
  P.on('console', m => { if (/layers failed to load|ERR_INSUFFICIENT/i.test(m.text())) warned.push(m.text().slice(0, 160)); });
  P.on('pageerror', e => errors.push(e.message));
  const waitFor = async (fn, arg, what) => {
    try { await P.waitForFunction(fn, arg, W); }
    catch (e) {
      const info = await P.evaluate(n => { const out = {}; for (let r = 0; r < n; r++) {
        const m = window.BlissWebGPU && BlissWebGPU.material(`room${r}_covers`); out[r] = m ? m.baseLayers || 0 : null; } return out; }, ROOMS)
        .catch(() => '(page gone)');
      fail(`${what} — ${e.message.split(/\r?\n/)[0]} — layers per room ${JSON.stringify(info)}; failed requests ${failed.length}; requested ${JSON.stringify([...requested])}`);
    }
  };
  const t0 = Date.now();
  await P.goto(`${BASE}/game.html`);                    // /api/publish fills the default slot
  await waitFor(() => typeof GL !== 'undefined' && GL.backend && typeof Module !== 'undefined' && Module._bliss_current_tick && Module._bliss_current_tick() > 20, null, 'boot');
  if (await P.evaluate(() => GL.backend) !== 'webgpu') fail('not WebGPU: cover arrays are a WebGPU path');
  const regions = await P.evaluate(n => { const m = {};
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e)) m[UTF8ToString(Module._bliss_object_name(e))] = e;
    return m; }, ROOMS);
  const R = []; for (let r = 0; r < ROOMS; r++) R.push(regions[`Room ${r}`]);
  await waitFor(([r0]) => Module._bliss_region_awake(r0) === 1, [R], 'room 0 awake');
  await waitFor(n => { const m = BlissWebGPU.material('room0_covers'); return m && m.baseLayers === n; }, LAYERS, "room 0's covers complete");
  await P.evaluate(() => new Promise(r => setTimeout(r, 1500)));   // let any stray boot fetches settle or fail
  const boot = { ms: Date.now() - t0, failed: failed.length, warned: warned.length, req: Object.fromEntries(requested) };
  if (failed.length) fail(`boot: ${failed.length} failed requests, e.g. ${failed.slice(0, 5).join(' | ')}`);
  if (warned.length) fail(`boot: ${warned[0]}`);
  ok(`boot: room 0's ${LAYERS} cover layers loaded, 0 failed requests (${boot.ms} ms); cover requests by room ${JSON.stringify(boot.req)}`);
  if (peak > MAX_IN_FLIGHT) fail(`boot: ${peak} cover requests in flight at once (a storm; the queue should hold it to ${MAX_IN_FLIGHT})`);
  ok(`boot: at most ${peak} cover requests in flight at once`);
  const far = ROOMS - 1;
  if (requested.get(far)) fail(`dormant room ${far}'s covers were fetched at boot (${requested.get(far)} requests)`);
  ok(`far dormant room ${far}'s covers were not fetched at boot`);

  // ---- through the portal to room 1: its covers stream in --------------------------------------
  const av = regions['Avatar 0'], door = regions['Door 0 to 1'];
  await P.evaluate(([e, d]) => Module._bliss_cmd_game(250, e, d, -1, 0, 0), [av, door]);
  await waitFor(([r0, r1]) => Module._bliss_region_awake(r1) === 1 && Module._bliss_region_awake(r0) === 0, [R[0], R[1]], 'room 1 awake, room 0 asleep');
  await waitFor(n => { const m = BlissWebGPU.material('room1_covers'); return m && m.baseLayers === n; }, LAYERS, "room 1's covers stream in");
  // the room beyond is now one portal away: its covers stream in behind the traveller
  await waitFor(n => { const m = BlissWebGPU.material('room2_covers'); return m && m.baseLayers === n; }, LAYERS, "room 2's covers stream in (one portal beyond)");
  await P.evaluate(() => new Promise(r => setTimeout(r, 1000)));
  if (requested.get(3)) fail(`room 3 (two portals away) was fetched: ${requested.get(3)} requests`);
  if (failed.length) fail(`after the portal: ${failed.length} failed requests, e.g. ${failed.slice(0, 5).join(' | ')}`);
  if (warned.length) fail(`after the portal: ${warned[0]}`);
  if (peak > MAX_IN_FLIGHT) fail(`after the portal: ${peak} cover requests in flight at once`);
  ok(`through the portal: room 1's ${LAYERS} cover layers in place, room 2's (now one portal away) streamed in, room 3 untouched; still 0 failed requests, peak in flight ${peak}; requests by room ${JSON.stringify(Object.fromEntries(requested))}`);

  if (errors.length) fail('page errors:\n' + errors.join('\n'));
  console.log('E2E cover streaming (many rooms x large cover arrays x portals): ALL PASS');
  for (const x of browsers) await x.close().catch(() => {});
  proj.cleanup();
  process.exit(0);
})().catch(e => { console.error('FAIL(exception): ' + e.stack); process.exit(1); });
