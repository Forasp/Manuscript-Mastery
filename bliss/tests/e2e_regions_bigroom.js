// E2E (mm/integration2 cross-feature): ROOMS THAT SLEEP x BIG-ROOM RENDERING x ROOM AUDIO x DROP-IN.
//
// Four branches meet here: mm/regions (dormant rooms), mm/bigrooms (culling, LOD, shadow cache,
// the first active Environment), mm/room-audio-coop (portals, per-room reverb) and drop-in
// multiplayer. A scratch copy of the `bighall` fixture project (advanced lighting, books with a
// level-of-detail mesh) gets a two-room scene: rooms A and B, 250 m apart, each a Region with its
// own Environment, shadowed PointLights, books, an ambience bed and its own reverb. Then, waiting
// on conditions only, in the player shell (game.html), two browsers:
//
//   1. the host alone in A: B is dormant, so B's lights are not in the light list, its books are
//      not drawn, its Environment is not the one used, its bed never starts and its reverb is not
//      the one heard
//   2. a late joiner drops in WHILE B IS DORMANT: the same lights, instances, Environment and room
//      state as the host, B's bed silent there too, and the same tick hashes
//   3. the host walks A -> B through a portal (a game command): B wakes and its reverb is the one
//      it was authored with (a dormant room KEPT its reverb); B's lights join the list on both
//   4. the joiner's avatar follows: A sleeps, and on both peers only B's lights, B's books and B's
//      Environment remain
//   5. LOD on B's books after the portal: from one camera pose, both peers draw B's books at two
//      levels of detail, the same counts per level, and the same shadow passes
//   6. every step: tick hashes equal, the desync tripwire silent, no page errors
//
// Needs a FIXTURE build (op 250 portals, TestEars, avatars) served from build/web-fx, and an
// Edge with WebGPU (the advanced model's LOD and culling are WebGPU-side).
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject } = require('./lib/scratch_project.js');

const ROWS = 10, COLS = 20;                     // B's books: 200
const A_BODIES = 6;

function roomsScene() {
  let serial = 0;
  const ids = {};
  const o = (name, pos, comps, kids) => ({ name, pos, comps, kids: kids || [] });
  const body = (name, pos) => o(name, pos, { MeshRenderer: { mesh: 'SM_Slab_S', tint_r: 1000, tint_g: 1000, tint_b: 1000,
    vis_scale: 915, visible: 1000, material: 'hall_faces', cast_shadows: 1000, variant: 3000 } });
  const lamp = (name, pos) => o(name, pos, { PointLight: { on: 1000, intensity: 1400, col_r: 1000, col_g: 680, col_b: 400,
    range: 6000, flicker: 0, flicker_speed: 0, shadows: 1000, bounce: 250 } });
  const env = (r, amb) => ({ sky_r: 420, sky_g: 300, sky_b: 260, sky_texture: '', sky_tint_r: 1000, sky_tint_g: 1000, sky_tint_b: 1000,
    ambient_r: r, ambient_g: 360, ambient_b: 400, ground_r: 300, ground_g: 220, ground_b: 160, ambient: amb,
    fog_r: 220, fog_g: 160, fog_b: 130, fog_density: 0, fog_start: 3000, exposure: 1000, shafts: 0 });
  const aBodies = [], bBodies = [];
  for (let i = 0; i < A_BODIES; i++) aBodies.push(body(`A body ${i}`, [-2000 + i * 800, 1000, -3000]));
  for (let r = 0; r < ROWS; r++)
    for (let c = 0; c < COLS; c++) bBodies.push(body(`B body ${r}.${c}`, [-8000 + c * 800, 1000, -8000 + r * 1500]));
  const rooms = [
    o('Room A', [0, 0, 0], { Region: { half_x: 12000, half_y: 5000, half_z: 12000 }, Environment: env(900, 200),
      AudioReverb: { decay: 600, wet: 400, fade: 400 } }, [
      o('Bed A', [0, 1000, 0], { AudioSource: { clip: 'bed', loop: 1000, bus: 4000, spatial: 0, play_on_start: 1000, volume: 800 } }),
      lamp('Lamp A1', [-3000, 3000, 0]), lamp('Lamp A2', [3000, 3000, 0]),
      o('Door A to B', [0, 0, 11000], { Portal: { target: '@Door B to A' } }),
      ...aBodies,
    ]),
    o('Room B', [250000, 0, 0], { Region: { half_x: 12000, half_y: 5000, half_z: 12000 }, Environment: env(200, 500),
      AudioReverb: { decay: 2500, wet: 300, fade: 600 } }, [
      o('Bed B', [0, 1000, 0], { AudioSource: { clip: 'stem_a', loop: 1000, bus: 4000, spatial: 0, play_on_start: 1000, volume: 800 } }),
      lamp('Lamp B1', [-5000, 3000, -4000]), lamp('Lamp B2', [5000, 3000, -4000]), lamp('Lamp B3', [0, 3000, 4000]),
      o('Door B to A', [0, 0, 11000], { Portal: { target: '@Door A to B' } }),
      ...bBodies,
    ]),
  ];
  const top = [
    o('Ears', [0, 0, 0], { TestEars: { enabled: 1000 } }),
    o('Avatar 0', [0, 1600, 0], { RegionOccupant: { enabled: 1000 }, AudioListener: { enabled: 1000 } }),
    ...rooms,
  ];
  const number = n => { ids[n.name] = ++serial; n.kids.forEach(number); };
  top.forEach(number);
  const out = ['<?xml version="1.0" encoding="UTF-8"?>', '<scene format="3" name="Two Rooms" speed_milli="1000">'];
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
  const W = { timeout: 30000 };
  const ok = msg => console.log('  ok — ' + msg);
  const room = 'rb' + Math.floor(Math.random() * 1e8);
  const browsers = [];
  const errors = [];
  let cleanup = () => {};
  const fail = msg => { console.error('FAIL: ' + msg); cleanup(); process.exit(1); };

  const proj = cloneProject('bighall', 'roomsbig');
  cleanup = () => { proj.cleanup(); for (const b of browsers) b.close().catch(() => {}); };
  const OGG = path.join(__dirname, 'fixtures', 'assets', 'ogg');
  const AUD = path.join(proj.dir, 'assets', 'audio');
  fs.mkdirSync(AUD, { recursive: true });
  for (const f of fs.readdirSync(OGG)) fs.copyFileSync(path.join(OGG, f), path.join(AUD, f));
  fs.writeFileSync(path.join(proj.dir, 'scenes', 'rooms.bscene'), roomsScene());
  const pjPath = path.join(proj.dir, 'project.json');
  const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
  pj.scenes.push('rooms.bscene');
  pj.default_scene = 'rooms.bscene';
  fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
  const admin = await chromium.launch({ executablePath: require('./chromium_path.js') });
  browsers.push(admin);
  const api = (await admin.newContext()).request;
  await login(api);
  const pub = await api.post(BASE + '/api/publish', { data: { project: proj.name } });
  if (!pub.ok()) fail('publish: ' + pub.status() + ' ' + await pub.text());
  ok(`published ${proj.name} (bighall's LOD bodies, advanced lighting) with a two-room scene`);

  async function page(tag, query) {
    const b = await chromium.launch({ executablePath: require('./chromium_path.js'),
                                      args: ['--allow-insecure-localhost', '--autoplay-policy=no-user-gesture-required'] });
    browsers.push(b);
    const p = await (await b.newContext({ viewport: { width: 800, height: 500 } })).newPage();
    p.tag = tag;
    p.on('pageerror', e => errors.push(tag + ': ' + e.message));
    if (process.env.RB_DEBUG) p.on('console', m => console.log(`  [${tag}] ${m.text()}`));
    await p.goto(`${BASE}/game.html?${query}`);
    return p;
  }
  async function waitFor(p, fn, arg, what) {
    try { await p.waitForFunction(fn, arg, W); }
    catch (e) {
      const info = await p.evaluate(() => ({ net: window.netInfo && netInfo(), tick: Module._bliss_current_tick(),
        L: window.AUDIO && AUDIO.listenerRegion, zone: window.AUDIO && AUDIO.rev && AUDIO.rev.zone,
        model: window.BlissWebGPU && BlissWebGPU.lastModel, lod: window.BlissLighting && BlissLighting.stats.lodInstances }))
        .catch(() => '(page gone)');
      fail(`${p.tag}: ${what} — ${e.message.split(/\r?\n/)[0]} — ${JSON.stringify(info)}`);
    }
  }
  const frames = (p, n) => p.evaluate(n => new Promise(r => { let k = 0; const f = () => (++k >= n ? r() : requestAnimationFrame(f)); requestAnimationFrame(f); }), n);
  const tickOf = p => p.evaluate(() => Module._bliss_current_tick());
  const idsOf = p => p.evaluate(() => {
    const m = {};
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e)) m[UTF8ToString(Module._bliss_object_name(e))] = e;
    return m;
  });
  async function roomsAre(peers, R, want, label) {
    for (const p of peers) await waitFor(p, ([r, w]) => r.map(e => Module._bliss_region_awake(e)).join('') === w, [R, want], `rooms awake ${want}`);
    ok(`${label}: rooms A B awake = ${want.split('').join(' ')} on ${peers.map(p => p.tag).join(', ')}`);
  }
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
    ok(`${label}: ticks ${span[0]}..${top} hash-identical on ${peers.map(p => p.tag).join(', ')}, tripwire silent`);
  }
  // What this peer's C++ lists emit right now: the light entities in view LOOKING AT room A and
  // then AT room B (point lights are culled to the view, so each room is looked at directly),
  // the drawn instances and the Environment's ambient red.
  const POSE_A = [0, 1, -1, 0.35, 0.3, 11], POSE_B = [250, 1, -1, 0.35, 0.3, 11];
  const viewLights = async (p, pose) => {
    await p.evaluate(pose => { Module._bliss_camera_follow(-1); Module._bliss_camera_look_at(...pose); }, pose);
    await frames(p, 3);                                  // the view matrix is rebuilt by a frame
    return p.evaluate(pose => {
      Module._bliss_camera_look_at(...pose);
      const F = Module.HEAPF32, st = Module._bliss_render_light_stride();
      Module._bliss_render_lights_invalidate();
      const ptr = Module._bliss_render_lights(performance.now()) >> 2, n = Module._bliss_render_light_count();
      const out = [];
      for (let i = 0; i < n; i++) out.push(Math.round(F[ptr + i * st + 15]));
      return out.sort((a, b) => a - b).join(',');
    }, pose);
  };
  const listsOf = async p => {
    const inA = await viewLights(p, POSE_A), inB = await viewLights(p, POSE_B);
    const rest = await p.evaluate(() => {
      Module._bliss_render_instances();
      const env = Module._bliss_render_env() >> 2;
      return { instances: Module._bliss_rendered_instances(), ambient: Math.round(Module.HEAPF32[env] * 1000) };
    });
    return { inA, inB, ...rest };
  };
  const sorted = es => es.slice().sort((a, b) => a - b).join(',');
  async function listsAre(peers, want, label) {
    for (const p of peers) {
      let got;
      for (let i = 0; i < 40; i++) {                    // presentation catches up within a few frames
        got = await listsOf(p);
        if (got.inA === want.inA && got.inB === want.inB && got.instances === want.instances && got.ambient === want.ambient) break;
        await frames(p, 2);
      }
      if (got.inA !== want.inA) fail(`${label}: ${p.tag} looking at A lists lights [${got.inA}], want [${want.inA}]`);
      if (got.inB !== want.inB) fail(`${label}: ${p.tag} looking at B lists lights [${got.inB}], want [${want.inB}]`);
      if (got.instances !== want.instances) fail(`${label}: ${p.tag} drew ${got.instances} instances, want ${want.instances}`);
      if (got.ambient !== want.ambient) fail(`${label}: ${p.tag} Environment ambient ${got.ambient}, want ${want.ambient}`);
    }
    ok(`${label}: on ${peers.map(p => p.tag).join(', ')} looking at A lists lights [${want.inA}], at B [${want.inB}]; ${want.instances} instances drawn, Environment ambient ${want.ambient}`);
  }
  async function reverbIs(p, zone, wet, what) {
    await waitFor(p, ([z, w]) => {
      const r = AUDIO.rev;
      if (!r || r.zone !== z) return false;
      return Math.abs(r.slots[r.active].out.gain.value - w) < 0.01 && r.slots[1 - r.active].out.gain.value < 0.01;
    }, [zone, wet], what);
  }

  // ---- 1. the host alone in A ------------------------------------------------------------------
  const H = await page('host', 'host=' + room);
  await waitFor(H, () => window.netInfo && netInfo().role === 'host' && Module._bliss_current_tick() > 20, null, 'boot and host');
  await H.mouse.click(400, 250);
  await waitFor(H, () => typeof GL !== 'undefined' && GL.backend !== null && GL.backend !== undefined, null, 'a render backend');
  const backend = await H.evaluate(() => GL.backend);
  if (backend !== 'webgpu') fail(`the backend is ${backend}: the advanced model's LOD and culling need WebGPU`);
  await waitFor(H, () => BlissWebGPU.lastModel === 'advanced', null, 'an advanced frame');
  const id = await idsOf(H);
  for (const n of ['Room A', 'Room B', 'Avatar 0', 'Door A to B', 'Bed A', 'Bed B', 'Lamp A1', 'Lamp B1', 'B body 0.0'])
    if (id[n] === undefined) fail(`the scene has no "${n}"`);
  const R = [id['Room A'], id['Room B']];
  const lampsA = [id['Lamp A1'], id['Lamp A2']], lampsB = [id['Lamp B1'], id['Lamp B2'], id['Lamp B3']];
  const AMB_A = 180, AMB_B = 100;                         // ambient_r x ambient, milli
  await roomsAre([H], R, '10', 'the host alone in A');
  await listsAre([H], { inA: sorted(lampsA), inB: '', instances: A_BODIES, ambient: AMB_A }, "B dormant: only A's");
  if (await H.evaluate(e => AUDIO.live.has(e), id['Bed B'])) fail("dormant B's bed is playing");
  await reverbIs(H, R[0], 0.4, "the host has A's reverb");
  ok("dormant B: looking straight at it lists none of its lamps; no bodies, not its Environment, its bed never started; the host has A's reverb (wet 0.4)");

  // ---- 2. a late joiner while B is dormant -------------------------------------------------------
  const t0 = await tickOf(H);
  await waitFor(H, t => Module._bliss_current_tick() > t + 15, t0, 'keep playing');
  const J = await page('joiner', 'join=' + room);
  await waitFor(J, () => window.netInfo && netInfo().phase === 'playing', null, 'drop in');
  await J.mouse.click(400, 250);
  ok(`the joiner dropped in at host tick ${await tickOf(H)} as slot ${await J.evaluate(() => netInfo().slot)}, B still asleep`);
  const both = [H, J];
  await roomsAre(both, R, '10', 'late join while B is dormant');
  await waitFor(J, () => BlissWebGPU.lastModel === 'advanced', null, 'an advanced frame');
  await listsAre(both, { inA: sorted(lampsA), inB: '', instances: A_BODIES, ambient: AMB_A }, 'the joiner arrived with B dark');
  if (await J.evaluate(e => AUDIO.live.has(e), id['Bed B'])) fail("the joiner plays dormant B's bed");
  if (await J.evaluate(z => AUDIO.rev && AUDIO.rev.zone === z, R[1])) fail("the joiner has dormant B's reverb");
  ok("the joiner: B's bed silent and B's reverb not in use, as on the host");
  await hashesAgree(both, 'late join with B dormant');
  const av1 = (await idsOf(H))['Avatar 1'];
  if (av1 === undefined || (await idsOf(J))['Avatar 1'] !== av1) fail('Avatar 1 is missing or has another id on the joiner');

  // ---- 3. the host walks A -> B; B wakes with its own reverb -------------------------------------
  await H.evaluate(([e, d]) => Module._bliss_cmd_game(250, e, d, -1, 0, 0), [id['Avatar 0'], id['Door A to B']]);
  await roomsAre(both, R, '11', 'the host went A -> B (the joiner\'s avatar keeps A awake)');
  await reverbIs(H, R[1], 0.3, "the host's reverb is B's");
  ok("B kept its reverb through dormancy: the host now has B's (decay 2.5 s, wet 0.3)");
  await listsAre(both, { inA: sorted(lampsA), inB: sorted(lampsB), instances: A_BODIES + ROWS * COLS, ambient: AMB_A },
                 'both rooms awake (the first active Environment is A\'s)');
  await hashesAgree(both, 'two rooms awake');

  // ---- 4. the joiner's avatar follows; A sleeps ---------------------------------------------------
  await J.evaluate(([e, d]) => Module._bliss_cmd_game(250, e, d, -1, 0, 0), [av1, id['Door A to B']]);
  await roomsAre(both, R, '01', 'the joiner went A -> B: A sleeps');
  await listsAre(both, { inA: '', inB: sorted(lampsB), instances: ROWS * COLS, ambient: AMB_B }, 'A dormant: only B\'s');
  await reverbIs(J, R[1], 0.3, "the joiner's reverb is B's");
  ok("A dormant: its lamps, bodies and Environment are gone on both; the joiner's reverb crossfaded to B's");

  // ---- 5. LOD on B's books, after the portal -----------------------------------------------------
  const POSE = [246, 1, -7.5, 0.6, 0.15, 2];          // close over B's front rows, the far rows beyond
  const lodOf = async p => {
    await p.evaluate(pose => { Module._bliss_camera_follow(-1); Module._bliss_camera_look_at(...pose); }, POSE);
    await frames(p, 12);
    return p.evaluate(pose => { Module._bliss_camera_look_at(...pose);
      const s = BlissLighting.stats;
      return { model: BlissWebGPU.lastModel, lod: (s.lodInstances || []).slice(0, 3), cubes: s.cubes, sun: s.sunPasses }; }, POSE);
  };
  const LH = await lodOf(H), LJ = await lodOf(J);
  if (LH.model !== 'advanced' || LJ.model !== 'advanced') fail(`not advanced frames: ${JSON.stringify([LH, LJ])}`);
  if (!(LH.lod[0] > 0 && LH.lod[1] > 0)) fail(`the host's bodies are not at two levels of detail: ${JSON.stringify(LH.lod)}`);
  if (LH.lod[0] + LH.lod[1] + LH.lod[2] > ROWS * COLS) fail(`more bodies drawn than room B has: ${JSON.stringify(LH.lod)}`);
  if (LH.lod.join() !== LJ.lod.join()) fail(`LOD differs: host ${JSON.stringify(LH.lod)} joiner ${JSON.stringify(LJ.lod)}`);
  if (LH.cubes !== LJ.cubes) fail(`shadow cubes differ: host ${LH.cubes} joiner ${LJ.cubes}`);
  ok(`LOD in B after the portal: ${LH.lod[0]} bodies at level 0, ${LH.lod[1]} at level 1 on both peers; ${LH.cubes} shadow cubes each`);
  await hashesAgree(both, 'after the portal and the LOD views');

  if (errors.length) fail('page errors:\n' + errors.join('\n'));
  console.log('E2E rooms x big rooms (dormant lights/reverb, late join while dormant, LOD after a portal): ALL PASS');
  for (const b of browsers) await b.close().catch(() => {});
  proj.cleanup();
  process.exit(0);
})().catch(e => { console.error('FAIL(exception): ' + e.stack); process.exit(1); });
