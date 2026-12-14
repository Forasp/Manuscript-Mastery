// E2E: ROOM-BY-ROOM ASSET STREAMING in the player shell (shell/game.html), Edge only
// (docs/lighting.md ▸ Room-by-room streaming).
//
// Three rooms in a row, A <-> B <-> C by Portal doors, each drawing a mesh of its own (rs_a, rs_b,
// rs_c: copies of the fixture crate under new names), the player in A. Waiting on conditions only:
//   * boot fetches A's mesh before the first frame; B's (one portal away) follows behind it; C's
//     is never asked for;
//   * the player goes A -> B by the engine's portal command: C is one portal away now and its mesh
//     is fetched; every room's mesh is then in and drawn;
//   * the sim never waited: the tick advanced throughout, and a second page that joins later (its
//     own loads, at its own pace) has the host's tick hashes.
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject } = require('./lib/scratch_project.js');

function scene() {
  const rooms = ['A', 'B', 'C'];
  const out = ['<?xml version="1.0" encoding="UTF-8"?>', '<scene format="3" name="Streaming" speed_milli="1000">'];
  let id = 0;
  const ids = {};
  const plan = [];
  const o = (name, pos, comps, kids) => ({ name, pos, comps, kids: kids || [] });
  plan.push(o('Camera', [0, 20000, 30000], { Camera: { enabled: 1000, player: 0, dist: 30000, height: 20000 } }));
  plan.push(o('Avatar 0', [0, 1600, 0], { RegionOccupant: { enabled: 1000 } }));
  rooms.forEach((r, i) => plan.push(o('Room ' + r, [i * 250000, 0, 0], { Region: { half_x: 12000, half_y: 5000, half_z: 12000 } }, [
    o('Prop ' + r, [0, 0, 0], { MeshRenderer: { mesh: 'rs_' + r.toLowerCase() } }),
    ...(i > 0 ? [o(`Door ${r} to ${rooms[i - 1]}`, [-6000, 0, 11000], { Portal: { target: `@Door ${rooms[i - 1]} to ${r}` } })] : []),
    ...(i < 2 ? [o(`Door ${r} to ${rooms[i + 1]}`, [6000, 0, 11000], { Portal: { target: `@Door ${rooms[i + 1]} to ${r}` } })] : []),
  ])));
  const number = n => { ids[n.name] = ++id; n.kids.forEach(number); };
  plan.forEach(number);
  const emit = (n, ind) => {
    out.push(`${ind}<o name="${n.name}" pos="${n.pos.join(' ')}" rot="0 0 0 1000" scale="1000">`);
    for (const [cn, f] of Object.entries(n.comps))
      out.push(`${ind}  <c n="${cn}" ${Object.entries(f).map(([k, v]) => `${k}="${typeof v === 'string' && v[0] === '@' ? ids[v.slice(1)] : v}"`).join(' ')}/>`);
    n.kids.forEach(k => emit(k, ind + '  '));
    out.push(`${ind}</o>`);
  };
  plan.forEach(n => emit(n, '  '));
  out.push('</scene>', '');
  return out.join('\n');
}

(async () => {
  const W = { timeout: 30000 };
  const browsers = [];
  const proj = cloneProject('sample', 'streaming');
  const cleanup = () => { proj.cleanup(); for (const b of browsers) b.close().catch(() => {}); };
  const fail = msg => { console.error('FAIL: ' + msg); cleanup(); process.exit(1); };
  const ok = msg => console.log('  ok — ' + msg);
  const errors = [];
  try {
    for (const m of ['rs_a', 'rs_b', 'rs_c'])
      fs.copyFileSync(path.join(proj.dir, 'assets', 'crate.bmesh'), path.join(proj.dir, 'assets', m + '.bmesh'));
    fs.writeFileSync(path.join(proj.dir, 'scenes', 'streaming.bscene'), scene());
    const pjPath = path.join(proj.dir, 'project.json');
    const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
    pj.scenes.push('streaming.bscene');
    pj.default_scene = 'streaming.bscene';
    fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
    const admin = await chromium.launch({ executablePath: require('./chromium_path.js') });
    browsers.push(admin);
    const api = (await admin.newContext()).request;
    await login(api);
    const pub = await api.post(BASE + '/api/publish', { data: { project: proj.name } });
    if (!pub.ok()) fail('publish: ' + pub.status() + ' ' + await pub.text());
    ok(`published ${proj.name} with three rooms in a row, a mesh each`);

    const room = 'st' + Math.floor(Math.random() * 1e8);
    async function page(tag, query) {
      const b = await chromium.launch({ executablePath: require('./chromium_path.js'), args: ['--allow-insecure-localhost'] });
      browsers.push(b);
      const p = await (await b.newContext({ viewport: { width: 800, height: 500 } })).newPage();
      p.tag = tag; p.asked = [];
      p.on('pageerror', e => errors.push(tag + ': ' + e.message));
      p.on('request', r => { const m = /\/(rs_[abc])\.bmesh/.exec(r.url()); if (m) p.asked.push(m[1]); });
      await p.goto(`${BASE}/game.html?${query}`);
      return p;
    }
    const H = await page('host', 'host=' + room);
    await H.waitForFunction(() => window.BLISS_STREAM && BLISS_STREAM.bootDone && !document.getElementById('loadnote') &&
                            Module._bliss_current_tick() > 3, null, W);
    const atBoot = await H.evaluate(() => ({ a: meshIds.rs_a !== undefined, c: meshIds.rs_c !== undefined }));
    if (!atBoot.a) fail("A's mesh was not in for the first frame: " + JSON.stringify(await H.evaluate(() => ({
      stats: BLISS_STREAM.stats, bootWanted: BLISS_STREAM.bootWanted, idx: BLISS_STREAM.idx && BLISS_STREAM.idx.assets,
      owned: [...BLISS_STREAM.owned], meshes: Object.keys(meshIds),
      wants: (() => { const p = Module._bliss_render_asset_wants() >> 2, H = Module.HEAP32, o = [];
        for (let k = 0; k < H[p]; k++) o.push(UTF8ToString(Module._bliss_table_str(H[p + 1 + 3 * k])) + ':' + H[p + 2 + 3 * k] + ':' + H[p + 3 + 3 * k]);
        return o; })() }))) + ' asked ' + H.asked.join(','));
    if (!H.asked.includes('rs_a')) fail("A's mesh was never requested");
    ok(`boot fetched A's mesh before the first frame (asked: ${H.asked.join(', ')})`);
    await H.waitForFunction(() => meshIds.rs_b !== undefined, null, W);
    if (H.asked.includes('rs_c')) fail(`C's mesh was asked for while C is two portals away (asked: ${H.asked.join(', ')})`);
    const t0 = await H.evaluate(() => Module._bliss_current_tick());
    await H.waitForTimeout(1500);
    if (H.asked.includes('rs_c')) fail("C's mesh was asked for while the player stayed in A");
    ok("B's mesh (one portal away) came in behind it; C's (two away) was never asked for");

    // through the door into B: C is one portal away now
    const id = await H.evaluate(() => {
      const m = {};
      for (let e = 0; e < Module._bliss_high_index(); e++)
        if (Module._bliss_object_alive(e)) m[UTF8ToString(Module._bliss_object_name(e))] = e;
      return m;
    });
    await H.evaluate(([b, d]) => Module._bliss_portal_traverse(b, d), [id['Avatar 0'], id['Door A to B']]);
    await H.waitForFunction(r => Module._bliss_region_awake(r) === 1, id['Room B'], W);
    await H.waitForFunction(() => meshIds.rs_c !== undefined, null, W);
    ok(`through the door into B: C's mesh fetched now (asked: ${H.asked.join(', ')})`);
    const t1 = await H.evaluate(() => Module._bliss_current_tick());
    if (t1 <= t0) fail('the sim did not advance while assets streamed');

    // a peer that joins later loads at its own pace; the tick hashes agree
    const J = await page('J1', 'join=' + room);
    await J.waitForFunction(() => window.netInfo && netInfo().phase === 'playing', null, W);
    const top = Math.max(await H.evaluate(() => Module._bliss_current_tick()), await J.evaluate(() => Module._bliss_current_tick())) + 16;
    for (const p of [H, J]) await p.waitForFunction(t => Module._bliss_current_tick() >= t, top, W);
    const span = []; for (let t = top - 15; t <= top; t++) span.push(t);
    const rows = await Promise.all([H, J].map(p => p.evaluate(ts => ts.map(t => Module._bliss_tick_hash_hi(t) + ':' + Module._bliss_tick_hash_lo(t)), span)));
    for (let i = 0; i < span.length; i++) if (rows[0][i] !== rows[1][i]) fail(`HASH MISMATCH at tick ${span[i]}`);
    if (await H.evaluate(() => netInfo().desync) !== -1 || await J.evaluate(() => netInfo().desync) !== -1) fail('desync tripwire');
    ok(`a joiner streaming at its own pace (asked: ${J.asked.join(', ') || 'nothing yet'}) has the host's hashes for ticks ${span[0]}..${top}`);
    if (errors.length) fail('page errors:\n' + errors.join('\n'));
    console.log('E2E room-by-room streaming (boot fetches the start room, neighbours behind, far rooms on demand): ALL PASS');
    cleanup();
    process.exit(0);
  } catch (e) { fail(e && e.stack || String(e)); }
})();
