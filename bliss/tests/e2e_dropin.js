// E2E: drop-in co-op — three joiners drop into a RUNNING host at different times.
//
// Four real browsers, WebRTC DataChannels in a star around the host (shell/bliss_net.js),
// signaling through the dev server. The host builds a scene, presses Play and plays on
// alone; then opens it to joiners. Each joiner arrives later than the one before, while the
// host keeps playing, receives a snapshot of the host's world plus the command stream after
// it, catches up and is admitted. The fixture game's peer hook gives every admitted slot an
// avatar ("Avatar N", a TestMover) inside the tick it joins at. Checked, every time on
// CONDITIONS (never a clock — HANDOFF.md ▸ Running the suite):
//
//   (a) each joiner reaches 'playing' with its own slot, and its world is the host's
//   (b) every peer's tick hashes are IDENTICAL over a run of common ticks, the tripwire silent
//   (c) every peer has the same avatars, under the same entity ids
//   (d) every member's commands drive every sim (each joiner walks its own avatar)
//   (e) a polite leave and an abrupt one (the tab closes): the avatar goes everywhere, and
//       nobody stops — the host speaks for the vanished peer until its leave executes
//   (f) the freed slot is taken again by a new joiner (generation 2)
//   (g) a member whose world is corrupted is RESYNCED by the host, and agrees again
//   (h) the host leaving ends the session; the joiners play on locally
//
// Needs a FIXTURE build (-DBLISS_TEST_FIXTURES=ON: TestMover + the avatar hook).
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { gridScene } = require('./lib/fixture_scene.js');

(async () => {
  // ONE BROWSER PROCESS PER PEER, as on four machines. Four peers' WebRTC stacks in one
  // headless browser process took the whole process down at random points on Windows.
  const browsers = [];
  let done = false;
  const errors = [];
  const fail = msg => { console.error('FAIL: ' + msg); process.exit(1); };
  const ok = msg => console.log('  ok — ' + msg);
  const room = 'dropin' + Math.floor(Math.random() * 1e8);
  const W = { timeout: 30000 };

  async function open(tag) {
    const browser = await chromium.launch({
      executablePath: require('./chromium_path.js'),
      args: ['--allow-insecure-localhost'],
    });
    browsers.push(browser);
    browser.on('disconnected', () => { if (!done && !browser.closing) console.error(`  !! ${tag}: the browser process went away`); });
    const ctx = await browser.newContext({ viewport: { width: 960, height: 600 } });
    ctx.browser_ = browser;
    const p = await ctx.newPage();
    p.tag = tag; p.ctx = ctx;
    p.on('pageerror', e => errors.push(tag + ': ' + e.message));
    p.on('crash', () => console.error(`  !! ${tag}: the page CRASHED`));
    p.on('close', () => { if (!p.closing && !done) console.error(`  !! ${tag}: the page closed`); });
    await p.goto(BASE + '/editor.html?home=0');
    await p.waitForFunction(() => window.Module && Module._bliss_object_count &&
      (() => { try { return Module._bliss_object_count() > 0; } catch (e) { return false; } })(), null, W);
    return p;
  }
  async function play(p) {
    await p.click('#play-btn');
    await p.waitForFunction(() => Module._bliss_authoring() === 0, null, W);
  }
  async function waitFor(p, fn, arg, what) {
    try { await p.waitForFunction(fn, arg, W); }
    catch (e) {
      const info = await p.evaluate(() => netInfo()).catch(() => '(page gone)');
      fail(`${p.tag}: ${what} — ${e.message.split(/\r?\n/)[0]} — ` + JSON.stringify(info));
    }
  }
  const tickOf = p => p.evaluate(() => Module._bliss_current_tick());
  const avatars = p => p.evaluate(() => {
    const out = [];
    for (let e = 0; e < Module._bliss_high_index(); e++) {
      if (!Module._bliss_object_alive(e)) continue;
      const n = UTF8ToString(Module._bliss_object_name(e));
      if (/^Avatar \d$/.test(n)) out.push(n + '@' + e);
    }
    return out.sort().join(',');
  });

  // (b): a run of ticks every peer has executed, inside every peer's 64-deep hash ring
  async function hashesAgree(peers, label) {
    // sixteen ticks from NOW, so every one of them was run by every peer (a joiner has no
    // hashes from before its snapshot), and all of them are still inside every ring
    const top = Math.max(...await Promise.all(peers.map(tickOf))) + 16;
    for (const p of peers) await waitFor(p, t => Module._bliss_current_tick() >= t, top, 'reach tick ' + top);
    const span = [];
    for (let t = top - 15; t <= top; t++) span.push(t);
    const rows = await Promise.all(peers.map(p => p.evaluate(ts =>
      ts.map(t => Module._bliss_tick_hash_hi(t).toString(16) + ':' + Module._bliss_tick_hash_lo(t).toString(16)), span)));
    for (let i = 0; i < span.length; i++) {
      const ref = rows[0][i];
      if (ref === '0:0') fail(`${label}: host has no hash for tick ${span[i]}`);
      for (let k = 1; k < peers.length; k++)
        if (rows[k][i] !== ref)
          fail(`${label}: HASH MISMATCH at tick ${span[i]}: ${peers[0].tag}=${ref} ${peers[k].tag}=${rows[k][i]}`);
    }
    for (const p of peers) {
      const d = await p.evaluate(() => netInfo().desync);
      if (d !== -1) fail(`${label}: ${p.tag} desync tripwire at ${d}`);
    }
    ok(`${label}: ${peers.length} peers, ticks ${span[0]}..${top} hash-identical (${rows[0][span.length - 1]}), tripwire silent`);
  }
  async function avatarsAgree(peers, want, label) {
    // the change executes at a tick; a peer a little behind gets there a moment later
    for (const p of peers) await waitFor(p, w => {
      const out = [];
      for (let e = 0; e < Module._bliss_high_index(); e++)
        if (Module._bliss_object_alive(e) && /^Avatar \d$/.test(UTF8ToString(Module._bliss_object_name(e))))
          out.push(UTF8ToString(Module._bliss_object_name(e)));
      return out.sort().join(',') === w;
    }, want, `avatars ${want}`);
    const sets = await Promise.all(peers.map(avatars));
    for (let k = 1; k < sets.length; k++)
      if (sets[k] !== sets[0]) fail(`${label}: avatars differ: ${peers[0].tag}=${sets[0]} ${peers[k].tag}=${sets[k]}`);
    ok(`${label}: same avatars, same ids everywhere (${sets[0] || 'none'})`);
  }

  // ---- the host: a game already running, played alone ---------------------------------
  const A = await open('A');
  await gridScene(A, { name: 'Drop-in', groups: 3, perGroup: 6, mover: true });
  await play(A);
  if (!await A.evaluate(() => GAME_COMPONENTS.some(c => c.name === 'TestMover')))
    fail('no TestMover: run against an engine built with -DBLISS_TEST_FIXTURES=ON');
  // the host's "player": an order every few hundred ms, for the whole run
  await A.evaluate(() => {
    const kids = [];
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && /^Group \d-\d\d$/.test(UTF8ToString(Module._bliss_object_name(e)))) kids.push(e);
    let k = 0;
    window.__hostPlayer = setInterval(() => {
      const e = kids[k++ % kids.length];
      Module._bliss_cmd_game(240, e, ((k * 37) % 300) * 1000, 0, ((k * 53) % 300) * 1000, 0);
    }, 250);
  });
  const t0 = await tickOf(A);
  await waitFor(A, t => Module._bliss_current_tick() > t + 20, t0, 'host ticking alone');
  await A.evaluate(r => netHost(r), room);
  const openedAt = await tickOf(A);
  ok(`host playing alone, then opened room ${room} at tick ${openedAt} (no reload, no clock reset)`);

  // ---- three joiners, each arriving while the game runs ----------------------------------
  async function joiner(tag, label) {
    const p = await open(tag);
    // a world of its own first (it must be replaced, not merged)
    await gridScene(p, { name: 'Elsewhere ' + tag, groups: 1, perGroup: 2, mover: true });
    await play(p);
    await p.evaluate(r => netJoin(r), room);
    await waitFor(p, () => netInfo().phase === 'playing', null, 'reach playing');
    const info = await p.evaluate(() => netInfo());
    const scene = await p.evaluate(() => UTF8ToString(Module._bliss_object_name(
      (() => { for (let e = 0; e < Module._bliss_high_index(); e++)
        if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === 'Group 3') return e; return 0; })())));
    if (scene !== 'Group 3') fail(`${tag}: its world is not the host's`);
    ok(`${label}: ${tag} joined at host tick ${await tickOf(A)} as Player ${info.slot + 1} (slot ${info.slot})`);
    return p;
  }
  const B = await joiner('B', '1st joiner');
  await avatarsAgree([A, B], 'Avatar 1', 'after B');
  let t = await tickOf(A);
  await waitFor(A, t => Module._bliss_current_tick() > t + 25, t, 'keep playing');
  const C = await joiner('C', '2nd joiner');
  t = await tickOf(A);
  await waitFor(A, t => Module._bliss_current_tick() > t + 40, t, 'keep playing');
  const D = await joiner('D', '3rd joiner');
  const all = [A, B, C, D];
  await avatarsAgree(all, 'Avatar 1,Avatar 2,Avatar 3', 'four peers');
  await hashesAgree(all, 'four peers');

  // (d) every joiner walks its own avatar; every sim sees every walk
  for (const p of [B, C, D])
    await p.evaluate(() => {
      const me = Module._bliss_net_local_slot();
      for (let e = 0; e < Module._bliss_high_index(); e++)
        if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === 'Avatar ' + me)
          Module._bliss_cmd_game(240, e, me * 10000, 0, 90000, 0);
    });
  for (const p of all) await waitFor(p, () => {
    const v = Module._bliss_entity_view() >> 2;
    let n = 0;
    for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && /^Avatar \d$/.test(UTF8ToString(Module._bliss_object_name(e))) &&
          Math.abs(Module.HEAPF32[v + e * 10 + 2] - 90) < 0.01) n++;
    return n === 3;
  }, null, 'see all three avatars walk to z=90');
  ok("every joiner's orders moved its avatar on all four sims");
  await hashesAgree(all, 'after joiners commanded');

  // (e) D leaves politely; C's tab just closes
  await D.evaluate(() => netLeave());
  await waitFor(A, () => !Module._bliss_net_member(3), null, 'see D leave');
  await avatarsAgree([A, B, C], 'Avatar 1,Avatar 2', 'D left politely');
  const dAfter = await D.evaluate(() => ({ active: netInfo().active, tick: Module._bliss_current_tick() }));
  await waitFor(D, t => Module._bliss_current_tick() > t + 5, dAfter.tick, 'play on alone');
  if (dAfter.active) fail('D still in a session after leaving');
  ok('D plays on locally after leaving');
  C.closing = true; C.ctx.browser_.closing = true;
  await C.ctx.browser_.close();             // the tab, the browser, the lot: no goodbye
  await waitFor(A, () => !Module._bliss_net_member(2), null, 'see C vanish');
  t = await tickOf(A);
  await waitFor(A, t => Module._bliss_current_tick() > t + 20, t, 'keep ticking after C vanished');
  await avatarsAgree([A, B], 'Avatar 1', 'C vanished');
  await hashesAgree([A, B], 'after two leaves');

  // (f) the freed slot, taken again
  const E = await joiner('E', 'rejoin');
  const eSlot = await E.evaluate(() => Module._bliss_net_local_slot());
  // the admission runs at a tick E can reach before the host does (peers run up to D ticks apart,
  // and inputs are fed the moment they arrive): read the host's generation once the host is there
  await waitFor(A, s => Module._bliss_net_member(s), eSlot, 'see E admitted on the host');
  const gen = await A.evaluate(s => Module._bliss_net_generation(s), eSlot);
  if (eSlot !== 2 || gen !== 2) fail(`rejoin: slot ${eSlot}, generation ${gen} (want slot 2, generation 2)`);
  await avatarsAgree([A, B, E], 'Avatar 1,Avatar 2', 'slot 2 rejoined');
  await hashesAgree([A, B, E], 'after rejoin');

  // (g) B's world goes wrong; the host notices and resyncs it
  await B.evaluate(() => {
    const mv = GAME_COMPONENTS.find(c => c.name === 'TestMover');
    Module._bliss_comp_set(mv.id, Module._bliss_comp_instance_entity(mv.id, 0), 0, 77777);
  });
  await waitFor(A, () => netInfo().stats.resyncs >= 1, null, 'resync B');
  await waitFor(B, () => netInfo().stats.resyncsHere >= 1, null, 'be resynced');
  for (const p of [A, B, E]) await waitFor(p, () => netInfo().desync === -1, null, 'tripwire clear after resync');
  t = await tickOf(A);
  await waitFor(A, t => Module._bliss_current_tick() > t + 20, t, 'keep ticking after resync');
  await hashesAgree([A, B, E], 'after resync');

  // (h) the host leaves: everyone plays on, alone
  await A.evaluate(() => { clearInterval(window.__hostPlayer); netLeave(); });
  for (const p of [B, E]) {
    await waitFor(p, () => !netInfo().active, null, 'leave the session the host ended');
    const t = await tickOf(p);
    await waitFor(p, t => Module._bliss_current_tick() > t + 5, t, 'play on alone');
  }
  ok('host left: the joiners play on locally');

  const relayed = await A.evaluate(() => netInfo().stats);
  ok(`host stats: ${JSON.stringify(relayed)}`);
  if (errors.length) fail('page errors:\n' + errors.join('\n'));
  console.log('E2E drop-in: ALL PASS');
  done = true;
  for (const b of browsers) { b.closing = true; await b.close().catch(() => {}); }
  process.exit(0);
})().catch(e => { console.error('FAIL(exception): ' + e.stack); process.exit(1); });
