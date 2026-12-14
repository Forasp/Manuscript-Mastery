// E2E: Phase 4 — two browsers, WebRTC DataChannel lockstep, hash-verified.
//
// Page A hosts, page B joins (signaling via the dev server). Since drop-in
// sessions (docs/networking.md) the host opens its running game and B receives
// a join package — the host's world snapshot plus the stream after it — rather
// than a .bsb and a tick reset; every check below is unchanged and still holds.
// The host orders a group of
// movers across the map; both sims must (a) keep ticking in lockstep, (b) agree
// on the state hash at the same tick, (c) show the SAME movement, and
// (d) never trip the desync tripwire.
//
// The movers are the fixture game's TestMover (tests/fixtures/game: game command
// op 240 = move to a point), so the server must run an engine built with
// -DBLISS_TEST_FIXTURES=ON.
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { gridScene } = require('./lib/fixture_scene.js');

(async () => {
  const browser = await chromium.launch({
    executablePath: require('./chromium_path.js'),
    args: ['--allow-insecure-localhost'],
  });
  const ctxA = await browser.newContext({ viewport: { width: 1280, height: 800 } });
  const ctxB = await browser.newContext({ viewport: { width: 1280, height: 800 } });
  const A = await ctxA.newPage(), B = await ctxB.newPage();
  const errors = [];
  for (const [p, tag] of [[A, 'A'], [B, 'B']])
    p.on('pageerror', e => errors.push(tag + ': ' + e.message));

  const fail = msg => { console.error('FAIL: ' + msg); process.exit(1); };
  const ok = msg => console.log('  ok — ' + msg);
  const room = 'e2e' + Math.floor(Math.random() * 1e9);
  const FX = {};

  for (const p of [A, B]) {
    await p.goto(BASE + '/editor.html?home=0');
    await p.waitForFunction(() => window.Module && Module._bliss_object_count &&
                                  (() => { try { return Module._bliss_object_count() > 0; } catch (e) { return false; } })(), null, { timeout: 20000 });
    // The fixture: groups of movers to order across the map. The editor boots
    // onto an empty scene, so each peer builds the same fixture — deterministically,
    // in the same order, from a freshly reset pool, which is why an id means the
    // same object on both sides before the .bsb hand-off replaces the guest's copy
    // wholesale anyway.
    FX[p === A ? 'A' : 'B'] = await gridScene(p, { name: 'Lockstep', groups: 4, perGroup: 8, mover: true });
    // A lockstep session is the game RUNNING, on two peers. Movement is game
    // code and stays parked while the editor is authoring, so both peers press
    // Play — otherwise the movers correctly refuse to go anywhere.
    await p.click('#play-btn');
    await p.waitForFunction(() => Module._bliss_authoring() === 0, null, { timeout: 5000 });
  }
  await A.waitForTimeout(500);

  if (!await A.evaluate(() => GAME_COMPONENTS.some(c => c.name === 'TestMover')))
    fail('no TestMover: run against an engine built with -DBLISS_TEST_FIXTURES=ON');
  const T = FX.A.kids[0][0];                          // the object the checks follow
  const G0 = FX.A.kids[0], G3 = FX.A.kids[3];
  // distinguishing mark: host renames a mover + sets a speed — the guest must
  // receive it via the .bsb hand-off
  await A.evaluate(t => {
    Module.ccall('bliss_object_set_name', null, ['string', 'number'], ['Net Mover', t]);
    const mv = GAME_COMPONENTS.find(c => c.name === 'TestMover');
    Module._bliss_comp_set(mv.id, t, 0, 61000);
  }, T);

  await A.evaluate(r => netHost(r), room);
  await B.evaluate(r => netJoin(r), room);

  // wait for both to reach 'playing'
  for (const [p, tag] of [[A, 'A'], [B, 'B']]) {
    try {
      await p.waitForFunction(() => netInfo().phase === 'playing', null, { timeout: 20000 });
    } catch {
      const info = await p.evaluate(() => netInfo());
      fail(`${tag} never reached playing: ` + JSON.stringify(info));
    }
  }
  ok(`WebRTC session up (room ${room})`);

  // guest got the host's scene
  const guestScene = await B.evaluate(t => ({
    nameT: UTF8ToString(Module._bliss_object_name(t)),
    speedT: Module._bliss_comp_get(
      GAME_COMPONENTS.find(c => c.name === 'TestMover').id, t, 0),
  }), T);
  if (guestScene.nameT !== 'Net Mover' || guestScene.speedT !== 61000)
    fail('scene hand-off: ' + JSON.stringify(guestScene));
  ok('scene hand-off via .bsb (guest sees host names + tuning)');

  // both tick
  await A.waitForTimeout(1500);
  const t1 = await A.evaluate(() => netInfo().tick);
  const t2 = await B.evaluate(() => netInfo().tick);
  if (t1 < 5 || t2 < 5) fail(`sims not ticking: A@${t1} B@${t2}`);
  if (Math.abs(t1 - t2) > 6) fail(`sims drifted apart: A@${t1} B@${t2}`);
  ok(`both sims ticking in lockstep window (A@${t1}, B@${t2})`);

  // HOST orders a far move for the first group; the GUEST must see it
  const moving = `e => Module._bliss_comp_get(GAME_COMPONENTS.find(c => c.name === 'TestMover').id, e, 1) > 500`;
  const posOf = `e => { const v = Module._bliss_entity_view() >> 2;
    return { x: Module.HEAPF32[v + e * 10], z: Module.HEAPF32[v + e * 10 + 2] }; }`;
  const target = await A.evaluate(([g, t, po]) => {
    for (const e of g) Module._bliss_cmd_game(240, e, 500000, 0, 500000, 0);
    return eval(po)(t);
  }, [G0, T, posOf]);
  await A.waitForTimeout(2500);
  const posA = await A.evaluate(([t, po, mv]) => ({ ...eval(po)(t), moving: eval(mv)(t) }), [T, posOf, moving]);
  const posB = await B.evaluate(([t, po, mv]) => ({ ...eval(po)(t), moving: eval(mv)(t) }), [T, posOf, moving]);
  const moved = Math.hypot(posA.x - target.x, posA.z - target.z);
  if (moved < 5) fail('host mover never moved: ' + JSON.stringify({ target, posA }));
  const gap = Math.hypot(posA.x - posB.x, posA.z - posB.z);
  // both sims run the same commands; small gap allowed only for tick skew
  if (gap > 25) fail(`guest sim diverged: A=${JSON.stringify(posA)} B=${JSON.stringify(posB)}`);
  ok(`host's move order executed on BOTH sims (moved ${moved.toFixed(0)}u, skew ${gap.toFixed(1)}u)`);

  // hash agreement at an identical tick + tripwire silent
  const tA = await A.evaluate(() => netInfo().tick);
  const tB = await B.evaluate(() => netInfo().tick);
  const t = Math.min(tA, tB) - 4;
  const hA = await A.evaluate(t => [Module._bliss_tick_hash_hi(t), Module._bliss_tick_hash_lo(t)], t);
  const hB = await B.evaluate(t => [Module._bliss_tick_hash_hi(t), Module._bliss_tick_hash_lo(t)], t);
  if (!hA[0] && !hA[1]) fail('hash ring empty on A at tick ' + t);
  if (hA[0] !== hB[0] || hA[1] !== hB[1])
    fail(`STATE HASH MISMATCH at tick ${t}: A=${hA} B=${hB}`);
  const dA = await A.evaluate(() => netInfo().desync);
  const dB = await B.evaluate(() => netInfo().desync);
  if (dA !== -1 || dB !== -1) fail(`desync tripwire fired: A=${dA} B=${dB}`);
  ok(`state hash IDENTICAL at tick ${t} (${hA[0].toString(16)}${hA[1].toString(16)}); tripwire silent`);

  // guest issues an order too — bidirectional commands
  await B.evaluate(g => { for (const e of g) Module._bliss_cmd_game(240, e, -400000, 0, -400000, 0); }, G3);
  await B.waitForTimeout(1800);
  const mvA = await A.evaluate(([e, mv]) => eval(mv)(e), [G3[0], moving]);
  const dA2 = await A.evaluate(() => netInfo().desync);
  if (!mvA) fail("guest's order did not reach the host sim");
  if (dA2 !== -1) fail('desync after guest order');
  ok("guest's orders drive the host sim too (bidirectional)");

  // leaving cleanly: host leaves, guest detects close and keeps running
  await A.evaluate(() => netLeave());
  await B.waitForTimeout(1200);
  const bAfter = await B.evaluate(() => ({ phase: netInfo().phase, active: netInfo().active,
                                           tick: Module._bliss_current_tick() }));
  await B.waitForTimeout(600);
  const bTick2 = await B.evaluate(() => Module._bliss_current_tick());
  if (bAfter.active || bTick2 <= bAfter.tick)
    fail('guest did not resume local sim after host left: ' + JSON.stringify({ bAfter, bTick2 }));
  ok('clean teardown: guest resumes local sim after host leaves');

  if (errors.length) fail('page errors:\n' + errors.join('\n'));
  console.log('E2E lockstep: ALL PASS');
  await browser.close();
  process.exit(0);
})().catch(e => { console.error('FAIL(exception): ' + e.stack); process.exit(1); });
