// E2E: PRESENTATION STRINGS NEVER PART THE PEERS, in the player shell (shell/game.html), three
// browsers (Edge only, BLISS_CHROMIUM).
//
// The scene's string table is SIMULATION: FIELD_STRING values are its indices, hashed state holds
// them, and every peer must intern the same strings in the same order. Each peer here draws its
// own world every frame, under names no other peer uses:
//   * the fixture's TestNames plays an animation clip and swaps a material named after this peer's
//     slot and frame (world_anim_play, world_mesh_material, from on_frame);
//   * the page itself keeps a UI label of its own, its text and font changed every animation
//     frame, and syncs the label into the table every frame (bliss_ui_sync_strings, the editor's
//     inspector path), as no two peers ever would alike.
// Meanwhile the SIM names something new every 10 ticks: TestNames.tag, a hashed string field,
// becomes "sim name <n>" (W_table().add_str from on_tick). J1 drops in, then J2 drops in while J1
// plays (the host writes J2's package, with its labels in it). At every step all peers have the
// same tick hashes, the tripwire stays silent, and `tag` holds the same index and the same name on
// every peer. Before the presentation side table (engine/core/datatable.h ▸ DATATABLE_SIDE_BIT),
// each peer's names took the next sim indices, `tag` held a different number on each, and the
// session desynced at once.
//
// Waits on conditions only. Needs a FIXTURE build (TestNames, the avatar peer hook).
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject } = require('./lib/scratch_project.js');

const SCENE = `<?xml version="1.0" encoding="UTF-8"?>
<scene format="3" name="Names" speed_milli="1000">
  <o name="Camera" pos="0 8000 20000" rot="0 0 0 1000" scale="1000">
    <c n="Camera" enabled="1000" player="0" dist="20000" height="8000"/>
  </o>
  <o name="Avatar 0" pos="0 1600 0" rot="0 0 0 1000" scale="1000"/>
  <o name="Namer" pos="0 0 0" rot="0 0 0 1000" scale="1000">
    <c n="MeshRenderer" mesh="crate"/>
    <c n="TestNames" every="10"/>
  </o>
</scene>
`;

(async () => {
  const W = { timeout: 30000 };
  const fail = msg => { console.error('FAIL: ' + msg); cleanup(); process.exit(1); };
  const ok = msg => console.log('  ok — ' + msg);
  const room = 'ps' + Math.floor(Math.random() * 1e8);
  const browsers = [];
  const errors = [];
  let cleanup = () => {};

  const proj = cloneProject('sample', 'presentstr');
  cleanup = () => { proj.cleanup(); for (const b of browsers) b.close().catch(() => {}); };
  fs.writeFileSync(path.join(proj.dir, 'scenes', 'names.bscene'), SCENE);
  const pjPath = path.join(proj.dir, 'project.json');
  const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
  pj.scenes.push('names.bscene');
  pj.default_scene = 'names.bscene';
  fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
  const admin = await chromium.launch({ executablePath: require('./chromium_path.js') });
  browsers.push(admin);
  const api = (await admin.newContext()).request;
  await login(api);
  const pub = await api.post(BASE + '/api/publish', { data: { project: proj.name } });
  if (!pub.ok()) fail('publish: ' + pub.status() + ' ' + await pub.text());
  ok(`published ${proj.name} with the names scene`);

  async function page(tag, query) {
    const b = await chromium.launch({ executablePath: require('./chromium_path.js'), args: ['--allow-insecure-localhost'] });
    browsers.push(b);
    const p = await (await b.newContext({ viewport: { width: 800, height: 500 } })).newPage();
    p.tag = tag;
    p.on('pageerror', e => errors.push(tag + ': ' + e.message));
    if (process.env.PS_DEBUG) p.on('console', m => console.log(`  [${tag}] ${m.text()}`));
    await p.goto(`${BASE}/game.html?${query}`);
    return p;
  }
  async function waitFor(p, fn, arg, what) {
    try { await p.waitForFunction(fn, arg, W); }
    catch (e) {
      const info = await p.evaluate(() => ({ net: window.netInfo && netInfo(), tick: Module._bliss_current_tick() })).catch(() => '(page gone)');
      fail(`${p.tag}: ${what} — ${e.message.split(/\r?\n/)[0]} — ${JSON.stringify(info)}`);
    }
  }
  const tickOf = p => p.evaluate(() => Module._bliss_current_tick());
  const namerOf = p => p.evaluate(() => {
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === 'Namer') return e;
    return -1;
  });
  // this page's OWN label: text and font changed every animation frame, synced into the table
  // every frame, never alike on two peers
  const ownLabel = (p, namer) => p.evaluate(([tag, namer]) => {
    const cv = Module._bliss_ui_add(-1, 0), label = Module._bliss_ui_add(cv, 2);
    const T = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestNames']);
    window.__tags = {};                                  // count -> "index:name", as this peer saw it
    let f = 0;
    const step = () => {
      const idx = Module._bliss_comp_get(T, namer, 0), n = Module._bliss_comp_get(T, namer, 2);
      window.__tags[n] = idx + ':' + UTF8ToString(Module._bliss_table_str(idx));
      Module.ccall('bliss_ui_set_text', null, ['string', 'number'], [`${tag} says ${f}`, label]);
      Module.ccall('bliss_ui_set_font', null, ['string', 'number'], [`${tag} Font ${f}`, label]);
      Module._bliss_ui_sync_strings();
      f++;
      requestAnimationFrame(step);
    };
    requestAnimationFrame(step);
    window.__labelFrames = () => f;
    return label;
  }, [p.tag, namer]);
  // TestNames.tag on this peer: its index and its name
  const tagOf = (p, e) => p.evaluate(e => {
    const t = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestNames']);
    const idx = Module._bliss_comp_get(t, e, 0), n = Module._bliss_comp_get(t, e, 2);
    return { idx, name: UTF8ToString(Module._bliss_table_str(idx)), n };
  }, e);
  async function hashesAgree(peers, label) {
    const top = Math.max(...await Promise.all(peers.map(tickOf))) + 16;
    for (const p of peers) await waitFor(p, t => Module._bliss_current_tick() >= t, top, 'reach ' + top);
    const span = []; for (let t = top - 15; t <= top; t++) span.push(t);
    const rows = await Promise.all(peers.map(p => p.evaluate(ts =>
      ts.map(t => Module._bliss_tick_hash_hi(t) + ':' + Module._bliss_tick_hash_lo(t)), span)));
    for (let i = 0; i < span.length; i++) {
      if (rows[0][i] === '0:0') fail(`${label}: host has no hash for tick ${span[i]}`);
      for (let k = 1; k < rows.length; k++)
        if (rows[k][i] !== rows[0][i]) fail(`${label}: HASH MISMATCH at tick ${span[i]}: host=${rows[0][i]} ${peers[k].tag}=${rows[k][i]}`);
    }
    for (const p of peers) if (await p.evaluate(() => netInfo().desync) !== -1) fail(`${label}: ${p.tag} desync tripwire`);
    ok(`${label}: ${peers.length} pages, ticks ${span[0]}..${top} hash-identical, tripwire silent`);
  }
  // every count of TestNames that two peers both saw holds the same sim index and name on both
  async function tagsAgree(peers, label) {
    const maps = await Promise.all(peers.map(p => p.evaluate(() => window.__tags)));
    let shared = 0;
    for (const n of Object.keys(maps[0])) {
      const v0 = maps[0][n];
      if (Number(n) > 0 && !/^\d+:sim name \d+$/.test(v0)) fail(`${label}: the host's tag ${n} reads "${v0}"`);
      if (Number(v0.split(':')[0]) & (1 << 23)) fail(`${label}: the host's sim tag ${n} is a presentation index (${v0})`);
      for (let k = 1; k < maps.length; k++) {
        if (!(n in maps[k])) continue;
        if (maps[k][n] !== v0) fail(`${label}: count ${n}: host has ${v0}, ${peers[k].tag} has ${maps[k][n]}`);
        shared++;
      }
    }
    if (shared < peers.length - 1) fail(`${label}: the peers saw no TestNames count in common`);
    ok(`${label}: ${shared} (count, peer) pairs of TestNames.tag agree on sim index and name, e.g. ${Object.entries(maps[0]).slice(-1).map(([n, v]) => n + ' -> ' + v)}`);
  }
  async function joiner(tag) {
    const t = await tickOf(H);
    await waitFor(H, t => Module._bliss_current_tick() > t + 15, t, 'keep playing');
    const J = await page(tag, 'join=' + room);
    await waitFor(J, () => window.netInfo && netInfo().phase === 'playing', null, 'drop in');
    ok(`${tag} dropped in at host tick ${await tickOf(H)} as slot ${await J.evaluate(() => netInfo().slot)}`);
    return J;
  }

  // ---- the host, drawing its own names -------------------------------------------------------
  const H = await page('host', 'host=' + room);
  await waitFor(H, () => window.netInfo && netInfo().role === 'host' && Module._bliss_current_tick() > 20, null, 'boot and host');
  const namer = await namerOf(H);
  if (namer < 0) fail('the names scene has no "Namer"');
  await ownLabel(H, namer);
  await waitFor(H, () => window.__labelFrames() > 30, null, 'the host label churns');
  // the presentation names really are this peer's and really are drawn under their names
  await H.waitForFunction(e => {
    const A = Module.ccall('bliss_comp_find', 'number', ['string'], ['Animator']);
    return A >= 0 && Module._bliss_comp_has(A, e) && UTF8ToString(Module._bliss_table_str(Module._bliss_comp_get(A, e, 1))) !== '';
  }, namer, W).catch(async () => fail('the host never played a clip: ' + JSON.stringify(await H.evaluate(e => {
    const A = Module.ccall('bliss_comp_find', 'number', ['string'], ['Animator']), T = Module.ccall('bliss_comp_find', 'number', ['string'], ['TestNames']);
    return { A, T, hasA: A >= 0 && Module._bliss_comp_has(A, e), hasT: T >= 0 && Module._bliss_comp_has(T, e),
             clip: A >= 0 ? Module._bliss_comp_get(A, e, 1) : null, count: T >= 0 ? Module._bliss_comp_get(T, e, 2) : null,
             tick: Module._bliss_current_tick() };
  }, namer))));
  const hostSide = await H.evaluate(e => {
    const A = Module.ccall('bliss_comp_find', 'number', ['string'], ['Animator']);
    const idx = Module._bliss_comp_get(A, e, 1);            // Animator: on, clip, ...
    return { idx, name: UTF8ToString(Module._bliss_table_str(idx)) };
  }, namer);
  if (!/^clip 0 \d+$/.test(hostSide.name)) fail(`the host's clip reads "${hostSide.name}"`);
  if (!(hostSide.idx & (1 << 23))) fail(`the host's clip "${hostSide.name}" took a sim index (${hostSide.idx})`);
  ok(`the host plays "${hostSide.name}" from on_frame under a presentation index (${hostSide.idx}); its own label churns every frame`);

  // ---- J1 drops in and draws names of its own ---------------------------------------------------
  const J1 = await joiner('J1');
  await ownLabel(J1, namer);
  await waitFor(J1, () => window.__labelFrames() > 30, null, 'J1 label churns');
  await hashesAgree([H, J1], 'host and J1, each drawing its own names');
  await tagsAgree([H, J1], 'host and J1');

  // ---- J2 drops in while J1 plays: the host writes J2's package, its labels in it ----------------
  const J2 = await joiner('J2');
  await ownLabel(J2, namer);
  await waitFor(J2, () => window.__labelFrames() > 30, null, 'J2 label churns');
  const all = [H, J1, J2];
  await hashesAgree(all, 'three peers, each drawing its own names');
  await tagsAgree(all, 'three peers');
  // and on, past many more sim names and many more frames
  const n0 = (await tagOf(H, namer)).n;
  for (const p of all) await waitFor(p, ([e, n]) => Module._bliss_comp_get(Module.ccall('bliss_comp_find', 'number', ['string'], ['TestNames']), e, 2) >= n + 10,
                                     [namer, n0], 'ten more sim names');
  await hashesAgree(all, 'ten sim names later');
  await tagsAgree(all, 'ten sim names later');
  const sizes = await Promise.all(all.map(p => p.evaluate(() => Module._bliss_table_count())));
  ok(`sim string tables: ${sizes.join(' / ')} entries (host / J1 / J2)`);

  if (errors.length) fail('page errors:\n' + errors.join('\n'));
  console.log('E2E presentation strings (per-peer labels, fonts, clips and materials beside hashed sim names): ALL PASS');
  for (const b of browsers) await b.close().catch(() => {});
  proj.cleanup();
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
