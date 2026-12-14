// E2E: CO-OP ACROSS PORTAL DOORS, in the player shell (shell/game.html), three browsers.
//
// The room ruling (docs/decisions.md ▸ Regions, 2026-11-26): rooms are big, separate places in ONE
// scene, joined by portal doors, and only occupied rooms simulate. A scratch copy of the fixture
// project gets a three-room scene: rooms A, B and C, 250 m apart, each a Region with a
// clock (a TestMover creeping along), an ambience bed and its own reverb (A and C generated, B an
// authored impulse response). Doors A<->B and B<->C are Portals. Then, waiting on conditions only:
//
//   * the host stands in A: only A is awake; B's and C's clocks stand still
//   * J1 drops in and goes A -> B by a GAME command (the fixture's op 250): A and B awake on
//     every peer at the same tick; each peer HEARS ITS OWN ROOM (the other's bed is gated off,
//     though its room is awake) and has its own room's reverb
//   * J1 goes B -> C by the ENGINE's portal command: B goes dormant, its clock stops
//   * J2 drops in WHILE B IS DORMANT: it arrives with B asleep and B's clock where it stopped
//   * the host's cat ("Pet": a Follower of the host, moved by the fixture's TestPet) walks to the
//     host by game code; every peer, J2 included, has it in the same place
//   * the host carries a book A -> B: B wakes (its clock carries on from the same value), A
//     sleeps, the book now belongs to B on every peer, the CAT comes through beside the host;
//     the host's reverb crossfades to B's
//   * at every step every peer has the same tick hashes, and the desync tripwire stays silent
//
// Regions: rooms that sleep (docs/regions.md). Needs a FIXTURE build. Edge only.
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject } = require('./lib/scratch_project.js');

// ---- the library scene, authored as a designer would save it -------------------------------
function libraryScene() {
  const out = [];
  let serial = 0;
  const ids = {};
  const o = (name, pos, comps, kids) => ({ name, pos, comps, kids: kids || [] });
  const rooms = [
    o('Room A', [0, 0, 0], { Region: { half_x: 12000, half_y: 5000, half_z: 12000 },
      AudioReverb: { decay: 600, wet: 400, fade: 400 } }, [
      o('Bed A', [0, 1000, 0], { AudioSource: { clip: 'bed', loop: 1000, bus: 4000, spatial: 0, play_on_start: 1000, volume: 800 } }),
      o('Clock A', [0, 3000, 0], { TestMover: { speed: 500, moving: 1000, target_x: 1000000 } }),
      o('Door A to B', [0, 0, 11000], { Portal: { target: '@Door B to A' } }),
      o('Book', [2000, 1000, 3000], {}),
    ]),
    o('Room B', [250000, 0, 0], { Region: { half_x: 12000, half_y: 5000, half_z: 12000 },
      AudioReverb: { impulse: 'chime', wet: 500, fade: 1000 } }, [
      o('Bed B', [0, 1000, 0], { AudioSource: { clip: 'stem_a', loop: 1000, bus: 4000, spatial: 0, play_on_start: 1000, volume: 800 } }),
      o('Clock B', [0, 3000, 0], { TestMover: { speed: 500, moving: 1000, target_x: 1000000 } }),
      o('Door B to A', [0, 0, 11000], { Portal: { target: '@Door A to B' } }),
      o('Door B to C', [6000, 0, 11000], { Portal: { target: '@Door C to B' } }),
    ]),
    o('Room C', [500000, 0, 0], { Region: { half_x: 12000, half_y: 5000, half_z: 12000 },
      AudioReverb: { decay: 2500, wet: 300, fade: 600 } }, [
      o('Bed C', [0, 1000, 0], { AudioSource: { clip: 'stem_b', loop: 1000, bus: 4000, spatial: 0, play_on_start: 1000, volume: 800 } }),
      o('Clock C', [0, 3000, 0], { TestMover: { speed: 500, moving: 1000, target_x: 1000000 } }),
      o('Door C to B', [0, 0, 11000], { Portal: { target: '@Door B to C' } }),
    ]),
  ];
  const top = [
    o('Camera', [0, 20000, 30000], { Camera: { enabled: 1000, player: 0, dist: 30000, height: 20000 } }),
    o('Ears', [0, 0, 0], { TestEars: { enabled: 1000 } }),
    // the host's own avatar (a solo game's player): slot 0
    o('Avatar 0', [0, 1600, 0], { RegionOccupant: { enabled: 1000 }, AudioListener: { enabled: 1000 } }),
    // the host's cat, 4 m off: it pads to the host (TestPet) and goes through doors with it (Follower)
    o('Pet', [3000, 300, 3000], { Follower: { leader: '@Avatar 0' }, TestPet: { speed: 2000, stop: 1200 } }),
    ...rooms,
  ];
  const number = n => { ids[n.name] = ++serial; n.kids.forEach(number); };
  top.forEach(number);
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
  out.push('<?xml version="1.0" encoding="UTF-8"?>', '<scene format="3" name="Library" speed_milli="1000">');
  top.forEach(n => emit(n, '  '));
  out.push('</scene>', '');
  return out.join('\n');
}

(async () => {
  const W = { timeout: 30000 };
  const fail = msg => { console.error('FAIL: ' + msg); cleanup(); process.exit(1); };
  const ok = msg => console.log('  ok — ' + msg);
  const room = 'rc' + Math.floor(Math.random() * 1e8);
  const browsers = [];
  const errors = [];
  let cleanup = () => {};

  const proj = cloneProject('sample', 'roomscoop');
  cleanup = () => { proj.cleanup(); for (const b of browsers) b.close().catch(() => {}); };
  const OGG = path.join(__dirname, 'fixtures', 'assets', 'ogg');
  for (const f of fs.readdirSync(OGG)) fs.copyFileSync(path.join(OGG, f), path.join(proj.dir, 'assets', 'audio', f));
  fs.writeFileSync(path.join(proj.dir, 'scenes', 'library.bscene'), libraryScene());
  const pjPath = path.join(proj.dir, 'project.json');
  const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
  pj.scenes.push('library.bscene');
  pj.default_scene = 'library.bscene';
  fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
  const admin = await chromium.launch({ executablePath: require('./chromium_path.js') });
  browsers.push(admin);
  const api = (await admin.newContext()).request;
  await login(api);
  const pub = await api.post(BASE + '/api/publish', { data: { project: proj.name } });
  if (!pub.ok()) fail('publish: ' + pub.status() + ' ' + await pub.text());
  ok(`published ${proj.name} with the three-room library scene`);

  async function page(tag, query) {
    const b = await chromium.launch({ executablePath: require('./chromium_path.js'),
                                      args: ['--allow-insecure-localhost', '--autoplay-policy=no-user-gesture-required'] });
    browsers.push(b);
    const p = await (await b.newContext({ viewport: { width: 800, height: 500 } })).newPage();
    p.tag = tag;
    p.on('pageerror', e => errors.push(tag + ': ' + e.message));
    if (process.env.RC_DEBUG) p.on('console', m => console.log(`  [${tag}] ${m.text()}`));
    await p.goto(`${BASE}/game.html?${query}`);
    return p;
  }
  async function waitFor(p, fn, arg, what) {
    try { await p.waitForFunction(fn, arg, W); }
    catch (e) {
      const info = await p.evaluate(() => ({ net: window.netInfo && netInfo(), tick: Module._bliss_current_tick(),
        L: AUDIO.listenerRegion, ctx: AUDIO.ctx && AUDIO.ctx.state, zone: AUDIO.rev && AUDIO.rev.zone })).catch(() => '(page gone)');
      fail(`${p.tag}: ${what} — ${e.message.split(/\r?\n/)[0]} — ${JSON.stringify(info)}`);
    }
  }
  const tickOf = p => p.evaluate(() => Module._bliss_current_tick());
  // every object id by name (they are the host's on every peer: the package carries them)
  const idsOf = p => p.evaluate(() => {
    const m = {};
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e)) m[UTF8ToString(Module._bliss_object_name(e))] = e;
    return m;
  });
  const awakeOf = (p, ids) => p.evaluate(r => r.map(e => Module._bliss_region_awake(e)).join(''), ids);
  async function roomsAre(peers, ids, want, label) {
    for (const p of peers) await waitFor(p, ([r, w]) => r.map(e => Module._bliss_region_awake(e)).join('') === w,
                                         [ids, want], `rooms awake ${want}`);
    ok(`${label}: rooms A B C awake = ${want.split('').join(' ')} on ${peers.map(p => p.tag).join(', ')}`);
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
    ok(`${label}: ${peers.length} pages, ticks ${span[0]}..${top} hash-identical, tripwire silent`);
  }
  async function joiner(tag) {
    const t = await tickOf(H);
    await waitFor(H, t => Module._bliss_current_tick() > t + 15, t, 'keep playing');
    const J = await page(tag, 'join=' + room);
    await waitFor(J, () => window.netInfo && netInfo().phase === 'playing', null, 'drop in');
    await J.mouse.click(400, 250);                 // a gesture, for the AudioContext
    ok(`${tag} dropped in at host tick ${await tickOf(H)} as slot ${await J.evaluate(() => netInfo().slot)}`);
    return J;
  }
  const clockX = (p, e) => p.evaluate(e => Module._bliss_object_get_pos_milli(e, 0), e);
  // what THIS peer hears: is the voice of bed `e` gated on, and is the listener in room `r`
  async function hears(p, beds, label) {
    await waitFor(p, ([on, off, L]) => {
      if (!AUDIO.ctx || AUDIO.ctx.state !== 'running' || AUDIO.listenerRegion !== L) return false;
      const v = e => { const s = AUDIO.live.get(e); return s && [...s][0]; };
      const a = v(on);
      if (!a || Math.abs(a.__gate.gain.value - 1) > 0.01) return false;
      for (const e of off) { const b = v(e); if (b && b.__gate.gain.value > 0.01) return false; }
      return true;
    }, [beds.on, beds.off, beds.room], label);
  }
  async function reverbIs(p, zone, wet, what) {
    await waitFor(p, ([z, w]) => {
      const r = AUDIO.rev;
      if (!r || r.zone !== z) return false;
      const s = r.slots[r.active];
      const o = r.slots[1 - r.active];
      return Math.abs(s.out.gain.value - w) < 0.01 && o.out.gain.value < 0.01;
    }, [zone, wet], what);
  }

  // ---- the host, alone in room A -------------------------------------------------------------
  const H = await page('host', 'host=' + room);
  await waitFor(H, () => window.netInfo && netInfo().role === 'host' && Module._bliss_current_tick() > 20, null, 'boot and host');
  await H.mouse.click(400, 250);
  const id = await idsOf(H);
  for (const n of ['Room A', 'Room B', 'Room C', 'Avatar 0', 'Door A to B', 'Door B to C', 'Book', 'Clock B', 'Bed A', 'Bed B', 'Bed C', 'Pet'])
    if (id[n] === undefined) fail(`the library scene has no "${n}"`);
  const R = [id['Room A'], id['Room B'], id['Room C']];
  await roomsAre([H], R, '100', 'the host alone in A');
  const cb0 = await clockX(H, id['Clock B']);
  const cc0 = await clockX(H, id['Clock C']);
  const ca0 = await clockX(H, id['Clock A']);
  await waitFor(H, ([e, x]) => Module._bliss_object_get_pos_milli(e, 0) > x + 200, [id['Clock A'], ca0], 'A clock runs');
  if (await clockX(H, id['Clock B']) !== cb0 || await clockX(H, id['Clock C']) !== cc0) fail('a dormant room\'s clock moved');
  ok(`A's clock runs; B's and C's stand still (dormant rooms do not tick)`);
  // a dormant room's bed never started: it is not heard
  if (await H.evaluate(e => AUDIO.live.has(e), id['Bed B'])) fail("dormant B's bed is playing");
  await hears(H, { on: id['Bed A'], off: [id['Bed B'], id['Bed C']], room: R[0] }, "the host hears A's bed");
  await reverbIs(H, R[0], 0.4, "the host has A's reverb");
  ok("the host hears A's bed and has A's generated reverb (0.6 s, wet 0.4); B's bed never started");

  // ---- J1 drops in and goes A -> B by a GAME command ------------------------------------------
  const J1 = await joiner('J1');
  await waitFor(H, () => {
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === 'Avatar 1') return true;
    return false;
  }, null, 'Avatar 1');
  const av1 = (await idsOf(H))['Avatar 1'];
  if ((await idsOf(J1))['Avatar 1'] !== av1) fail('Avatar 1 has another id on J1');
  await J1.evaluate(([e, d]) => Module._bliss_cmd_game(250, e, d, -1, 0, 0), [av1, id['Door A to B']]);
  await roomsAre([H, J1], R, '110', 'J1 went A -> B (op 250, a game command)');
  // each peer hears its OWN room: B is awake, but the host is not in it
  await hears(H, { on: id['Bed A'], off: [id['Bed B']], room: R[0] }, "the host still hears only A");
  await hears(J1, { on: id['Bed B'], off: [id['Bed A']], room: R[1] }, "J1 hears only B");
  await reverbIs(J1, R[1], 0.5, "J1 has B's reverb");
  const irOk = await J1.evaluate(() => AUDIO.rev.impulse === 'chime' &&
    AUDIO.rev.slots[AUDIO.rev.active].conv.buffer === AUDIO.clips.get('chime'));
  if (!irOk) fail("B's reverb is not its authored impulse response");
  ok("two awake rooms: the host hears A, J1 hears B (the other's bed gated off); J1's reverb is B's authored impulse (chime.ogg)");
  await hashesAgree([H, J1], 'two players in two rooms');

  // ---- J1 goes B -> C by the ENGINE's portal command; B sleeps --------------------------------
  await J1.evaluate(([e, d]) => Module._bliss_portal_traverse(e, d), [av1, id['Door B to C']]);
  await roomsAre([H, J1], R, '101', 'J1 went B -> C (CMD_PORTAL, the engine command)');
  const cbStop = await clockX(H, id['Clock B']);
  if (cbStop <= cb0) fail("B's clock never ran while J1 was in B");

  // ---- J2 drops in while B is dormant ------------------------------------------------------------
  const J2 = await joiner('J2');
  const all = [H, J1, J2];
  await roomsAre(all, R, '101', 'J2 arrived while B is dormant');
  for (const p of all) {
    const x = await clockX(p, id['Clock B']);
    if (x !== cbStop) fail(`${p.tag}: B's clock is at ${x}, stopped at ${cbStop}`);
  }
  ok(`B's clock stands at ${cbStop} on all three (J2 arrived with B asleep, exactly as it was)`);
  await hashesAgree(all, 'three peers, one room dormant');
  // the cat walked to the host by game code; it stands still once 1.2 m off, the same everywhere
  const catAt = p => p.evaluate(e => [0, 1, 2].map(a => Module._bliss_object_get_pos_milli(e, a)).join(' '), id.Pet);
  const cats = await Promise.all(all.map(catAt));
  if (new Set(cats).size !== 1) fail('the cat stands in different places: ' + cats.join(' | '));
  const [cx0, , cz0] = cats[0].split(' ').map(Number);
  if (Math.abs(Math.hypot(cx0, cz0) - 1200) > 2) fail(`the cat stopped at ${cats[0]}, not 1.2 m from the host`);
  ok(`the host's cat walked to it (game code) and sits at (${cats[0]}) on all three pages, J2 included`);

  // ---- the host carries the book A -> B (a game command with a carried object) ----------------
  const moves0 = await H.evaluate(() => AUDIO.roomMoves || 0);
  await H.evaluate(([e, d, b]) => Module._bliss_cmd_game(250, e, d, b, 0, 0), [id['Avatar 0'], id['Door A to B'], id['Book']]);
  await roomsAre(all, R, '011', 'the host went A -> B with the book');
  for (const p of all) await waitFor(p, ([b, r]) => Module._bliss_region_of(b) === r, [id['Book'], R[1]], 'the book is B\'s');
  ok('the book now belongs to room B on every peer');
  for (const p of all) await waitFor(p, e => Module._bliss_object_get_pos_milli(e, 0) === 250600 &&
    Module._bliss_object_get_pos_milli(e, 1) === 300 && Module._bliss_object_get_pos_milli(e, 2) === 10200, id.Pet,
    'the cat beside the host in B');
  ok('the cat came through the door with the host: 0.6 m to its right, 0.8 m behind, in B, on every peer');
  for (const p of all) await waitFor(p, ([e, x]) => Module._bliss_object_get_pos_milli(e, 0) > x + 100,
                                     [id['Clock B'], cbStop], "B's clock carries on");
  ok("B's clock carries on from where it stopped, on all three");
  // the host's ears went through the door: its rooms crossfade and its reverb is B's
  await waitFor(H, m => (AUDIO.roomMoves || 0) > m, moves0, 'the host changed rooms');
  await hears(H, { on: id['Bed B'], off: [id['Bed A']], room: R[1] }, 'the host hears B now');
  await reverbIs(H, R[1], 0.5, "the host's reverb crossfaded to B's");
  ok("the host's ears went through the door: A's bed faded out, B's in, reverb crossfaded to B's impulse");
  await hashesAgree(all, 'after the carried book');

  if (errors.length) fail('page errors:\n' + errors.join('\n'));
  console.log('E2E rooms co-op (portals, dormant rooms, per-peer room audio): ALL PASS');
  for (const b of browsers) await b.close().catch(() => {});
  proj.cleanup();
  process.exit(0);
})().catch(e => { console.error('FAIL(exception): ' + e.stack); process.exit(1); });
