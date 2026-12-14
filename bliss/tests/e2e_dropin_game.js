// E2E: drop-in co-op in the PLAYER shell (shell/game.html), where a game actually ships —
// with ROOMS: sub-scenes loaded and unloaded beside the base scene while the session runs.
//
// e2e_dropin proves the protocol with four editors. This proves the player shell carries
// it, and that "one scene, many rooms" survives co-op. A published game opened with
// ?host=<room> hosts its running world. The host's game loads two rooms ADDITIVELY, from
// inside ticks (the fixture game's ops 245/246 — a game command whose handler asks for the
// load, which is how a game must do it in a session). A joiner arrives with those two rooms
// loaded; then the host loads a third and unloads the first; a second joiner arrives with
// the new set. At every step every peer has the same rooms and the same tick hashes. The
// shell fetches each room's bytes itself, so without the engine holding the tick until the
// load is performed, every peer would apply it at whatever tick its fetch finished.
//
// Waits on conditions only. Needs a FIXTURE build (the avatar peer hook, the room ops).
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject } = require('./lib/scratch_project.js');

(async () => {
  const W = { timeout: 30000 };
  const fail = msg => { console.error('FAIL: ' + msg); cleanup(); process.exit(1); };
  const ok = msg => console.log('  ok — ' + msg);
  const room = 'dg' + Math.floor(Math.random() * 1e8);
  const browsers = [];
  const errors = [];
  let cleanup = () => {};

  // a scratch copy of the fixture project, with a third room ("attic", a copy of the hall
  // under its own name) added to the COPY only, published for the player page
  const proj = cloneProject('sample', 'dropin');
  cleanup = proj.cleanup;
  const scenes = path.join(proj.dir, 'scenes');
  fs.writeFileSync(path.join(scenes, 'attic.bscene'),
    fs.readFileSync(path.join(scenes, 'hall.bscene'), 'utf8').replace(/name="Hall"/, 'name="Attic"'));
  fs.rmSync(path.join(scenes, 'attic.bsb'), { force: true });
  const pjPath = path.join(proj.dir, 'project.json');
  const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
  pj.scenes.push('attic.bscene');
  fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
  const admin = await chromium.launch({ executablePath: require('./chromium_path.js') });
  browsers.push(admin);
  const api = (await admin.newContext()).request;
  await login(api);
  const pub = await api.post(BASE + '/api/publish', { data: { project: proj.name } });
  if (!pub.ok()) fail('publish: ' + pub.status() + ' ' + await pub.text());
  ok(`published ${proj.name} (courtyard + rooms hall, music_room, attic)`);

  async function page(tag, query) {
    const b = await chromium.launch({ executablePath: require('./chromium_path.js'),
                                      args: ['--allow-insecure-localhost'] });
    browsers.push(b);
    const p = await (await b.newContext({ viewport: { width: 800, height: 500 } })).newPage();
    p.tag = tag;
    p.on('pageerror', e => errors.push(tag + ': ' + e.message));
    if (process.env.DG_DEBUG) p.on('console', m => console.log(`  [${tag}] ${m.text()}`));
    await p.goto(`${BASE}/game.html?${query}`);
    return p;
  }
  async function waitFor(p, fn, arg, what) {
    try { await p.waitForFunction(fn, arg, W); }
    catch (e) {
      const info = await p.evaluate(() => window.netInfo && netInfo()).catch(() => '(page gone)');
      fail(`${p.tag}: ${what} — ${e.message.split(/\r?\n/)[0]} — ${JSON.stringify(info)}`);
    }
  }
  const tickOf = p => p.evaluate(() => Module._bliss_current_tick());
  // the loaded rooms, by the id each was loaded under (the base scene excluded)
  const roomsOf = p => p.evaluate(() => {
    const out = [];
    for (let i = 0; i < Module._bliss_scene_loaded_count(); i++) out.push(UTF8ToString(Module._bliss_scene_loaded_id(i)));
    return out.filter(s => s !== 'courtyard').sort().join(',');
  });
  async function roomsAre(peers, want, label) {
    for (const p of peers) await waitFor(p, w => {
      const out = [];
      for (let i = 0; i < Module._bliss_scene_loaded_count(); i++) out.push(UTF8ToString(Module._bliss_scene_loaded_id(i)));
      return out.filter(s => s !== 'courtyard').sort().join(',') === w;
    }, want, `rooms ${want}`);
    ok(`${label}: every peer has rooms [${want}]`);
  }
  const roomCmd = (p, op, i) => p.evaluate(([op, i]) => Module._bliss_cmd_game(op, 0, i, 0, 0, 0), [op, i]);
  const HALL = 0, MUSIC = 1, ATTIC = 2, LOAD = 245, UNLOAD = 246;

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
    ok(`${label}: ${peers.length} player pages, ticks ${span[0]}..${top} hash-identical, tripwire silent`);
  }
  async function joiner(tag) {
    const t = await tickOf(H);
    await waitFor(H, t => Module._bliss_current_tick() > t + 15, t, 'keep playing');
    const J = await page(tag, 'join=' + room);
    await waitFor(J, () => window.netInfo && netInfo().phase === 'playing', null, 'drop in');
    ok(`game.html?join=${room}: ${tag} dropped in at host tick ${await tickOf(H)} as slot ` +
       (await J.evaluate(() => netInfo().slot)) + `, arriving with rooms [${await roomsOf(J)}]`);
    return J;
  }

  const H = await page('host', 'host=' + room);
  await waitFor(H, () => window.netInfo && netInfo().role === 'host' && Module._bliss_current_tick() > 20, null, 'boot and host');
  ok(`game.html?host=${room} hosts its running game (tick ${await tickOf(H)})`);

  // two rooms, loaded by the game from inside ticks
  await roomCmd(H, LOAD, HALL);
  await roomCmd(H, LOAD, MUSIC);
  await roomsAre([H], 'hall,music_room', 'host');

  // a joiner arrives while both are loaded: the snapshot carries them, registry and all
  const J1 = await joiner('J1');
  await roomsAre([H, J1], 'hall,music_room', 'J1 arrived');
  await hashesAgree([H, J1], 'two rooms, two peers');

  // the host's game loads a third room and unloads the first, mid-session
  await roomCmd(H, LOAD, ATTIC);
  await roomCmd(H, UNLOAD, HALL);
  await roomsAre([H, J1], 'attic,music_room', 'a third loaded, the first unloaded');
  await hashesAgree([H, J1], 'after the room changes');

  // (a room asked for from OUTSIDE the sim is refused in a session: bliss_smoke ▸ drop-in)

  // a second joiner arrives with the NEW set
  const J2 = await joiner('J2');
  const all = [H, J1, J2];
  await roomsAre(all, 'attic,music_room', 'J2 arrived');

  // the avatars the fixture game's peer hook made, the same everywhere
  const avatars = p => p.evaluate(() => {
    const out = [];
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && /^Avatar \d$/.test(UTF8ToString(Module._bliss_object_name(e))))
        out.push(UTF8ToString(Module._bliss_object_name(e)) + '@' + e);
    return out.sort().join(',');
  });
  for (const p of all) await waitFor(p, () => {
    let n = 0;
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && /^Avatar \d$/.test(UTF8ToString(Module._bliss_object_name(e)))) n++;
    return n === 2;
  }, null, 'two avatars');
  const sets = await Promise.all(all.map(avatars));
  if (new Set(sets).size !== 1) fail('avatars differ: ' + sets.join(' | '));
  ok('same avatars under the same ids on all three: ' + sets[0]);
  await hashesAgree(all, 'three peers, rooms changed mid-session');

  // and once more with everyone in: a room in, a room out
  await roomCmd(H, LOAD, HALL);
  await roomCmd(H, UNLOAD, MUSIC);
  await roomsAre(all, 'attic,hall', 'rooms changed with three peers');
  await hashesAgree(all, 'after the second change');

  // a joiner's world is the host's: it may not write saves over its own
  if (await J1.evaluate(() => Module._bliss_net_foreign_world()) !== 1) fail("the joiner does not know its world is the host's");
  ok("a joiner's world is marked as the host's (its file store refuses writes)");

  if (errors.length) fail('page errors:\n' + errors.join('\n'));
  console.log('E2E drop-in (player shell, rooms): ALL PASS');
  for (const b of browsers) await b.close().catch(() => {});
  cleanup();
  process.exit(0);
})().catch(e => { console.error('FAIL(exception): ' + e.stack); process.exit(1); });
