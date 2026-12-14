// E2E: CO-OP FROM A STATIC PAGE, BY ROOM CODE (docs/signaling.md). No dev server anywhere:
//
//   * server/signal_server.py on 127.0.0.1 (a spare port; this test's own process)
//   * the fixture project exported as a static bundle (tools/export_static.js, from
//     BLISS_EXPORT_ENGINE, default build/web-fx) with export.signal_url naming that server
//   * tools/static_server.js serving the bundle on another port: the page and the signaling
//     server are different origins, so every signaling call is a CORS one
//   * the host opens index.html?host=new and gets a room code (netInfo().code, and the engine's
//     buffer the game reads with world_net_room_code); two joiners, each its own Edge, open
//     index.html?join=<code typed in lower case>, play, and agree on 16 ticks of hashes
//   * errors, as a player meets them: an unknown code (BAD_CODE), another build (VERSION), a
//     server that cannot be reached (NO_SERVER) — each before any WebRTC
//   * the host leaves: the server forgets the room at once
//   * A LOST ANSWER (2026-12-07): the second joiner's WebRTC answer is dropped on the way (bliss_net.js's
//     window.__sigFault, set before its page joins); the handshake repeats it (HANDSHAKE) and the join completes
//   * the static host is never asked for /api, and no request fails
// Edge only (BLISS_CHROMIUM).
'use strict';
const cp = require('child_process');
const fs = require('fs');
const os = require('os');
const path = require('path');
const http = require('http');
const { chromium } = require('playwright');
const { noPointerLock, withNoLock } = require('./lib/no_pointer_lock.js');
const { cloneProject } = require('./lib/scratch_project.js');
const { exportStatic } = require('../tools/export_static.js');
const { startStaticServer } = require('../tools/static_server.js');

const ok = m => console.log('  ok — ' + m);
let cleanups = [];
const fail = m => { console.error('FAIL: ' + m); for (const c of cleanups.reverse()) { try { c(); } catch (e) { /* best effort */ } } process.exit(1); };
const getJSON = url => new Promise(res => {
  http.get(url, r => { let s = ''; r.on('data', d => { s += d; }); r.on('end', () => { try { res(JSON.parse(s)); } catch (e) { res(null); } }); })
    .on('error', () => res(null));
});
const W = { timeout: 90000 };

(async () => {
  // ---- the signaling server ----
  const sig = cp.spawn('python', [path.join(__dirname, '..', 'server', 'signal_server.py'), '--port', '0', '--quiet'],
                       { stdio: ['ignore', 'pipe', 'inherit'] });
  cleanups.push(() => sig.kill());
  let signalUrl = null;
  sig.stdout.on('data', d => { const m = String(d).match(/(http:\/\/127\.0\.0\.1:\d+\/api\/signal)/); if (m) signalUrl = m[1]; });
  for (let i = 0; i < 100 && !signalUrl; i++) await new Promise(r => setTimeout(r, 100));
  if (!signalUrl) fail('the signaling server did not start');
  ok(`signaling server at ${signalUrl}`);

  // ---- the bundle, told where to signal ----
  const proj = cloneProject('sample', 'signal');
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'bliss-e2e-signal-'));
  cleanups.push(() => { proj.cleanup(); fs.rmSync(tmp, { recursive: true, force: true }); });
  const pjPath = path.join(proj.dir, 'project.json');
  const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
  pj.export = { title: 'Signal Sample', signal_url: signalUrl };
  fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
  const engineDir = process.env.BLISS_EXPORT_ENGINE || path.join(__dirname, '..', 'build', 'web-fx');
  const out = path.join(tmp, 'bundle');
  const rep = await exportStatic({ project: proj.name, engineDir, out, log: () => {} });
  const page0 = fs.readFileSync(path.join(out, 'index.html'), 'utf8');
  if (!page0.includes(JSON.stringify(signalUrl)) || !/BLISS_BUILD_ID = "[0-9a-f]{12,40}"/.test(page0)) fail('the page does not carry signal_url and a build id');
  const srv = await startStaticServer({ root: out, port: 0, range: true });
  cleanups.push(() => srv.close());
  ok(`exported "${rep.title}" (${rep.files} files) with signal_url; served from ${srv.url} (another origin than the signaling server)`);

  // a port nothing listens on (taken and let go), for the "no server" case
  const dead = await new Promise(res => { const s = require('net').createServer().listen(0, '127.0.0.1', () => { const p = s.address().port; s.close(() => res(p)); }); });
  const deadUrl = `http://127.0.0.1:${dead}/api/signal`;
  const isDead = u => u.includes(`127.0.0.1:${dead}/`);

  // ---- the pages: each player's own Edge ----
  const browsers = [];
  cleanups.push(() => { for (const b of browsers) b.close().catch(() => {}); });
  const problems = [];
  async function open(tag, query, fault) {
    const b = await chromium.launch({ executablePath: require('./chromium_path.js'),
      args: ['--disable-background-timer-throttling', '--disable-renderer-backgrounding', '--disable-backgrounding-occluded-windows'] });
    browsers.push(b);
    // no real pointer lock: a hidden Edge window would clip the desktop's cursor (tests/lib/no_pointer_lock.js)
    const ctx = await noPointerLock(await b.newContext({ viewport: { width: 640, height: 400 } }));
    if (fault) await ctx.addInitScript(f => { window.__sigFault = f; }, fault);   // before the page joins
    const p = await ctx.newPage();
    p.tag = tag;
    p.on('pageerror', e => problems.push(`${tag}: page error: ${e.message}`));
    // (the "no server" case below asks a dead port on purpose; a closing host's /close may be cut off)
    p.on('requestfailed', r => { if (!/\/close$/.test(r.url()) && !isDead(r.url())) problems.push(`${tag}: request failed: ${r.url()} (${r.failure() && r.failure().errorText})`); });
    p.on('console', m => {
      const at = (m.location() && m.location().url) || '';
      if (m.type() === 'error' && !isDead(at) && !isDead(m.text())) problems.push(`${tag}: console error: ${m.text().slice(0, 200)} ${at}`);
    });
    await p.goto(withNoLock(srv.url + 'index.html' + query));
    await p.waitForFunction(() => typeof Module === 'object' && Module._bliss_current_tick && Module._bliss_current_tick() > 10 && window.netInfo, null, W);
    return p;
  }
  const waitFor = async (p, fn, arg, what) => {
    try { await p.waitForFunction(fn, arg, W); }
    catch (e) { fail(`${p.tag}: ${what} — ${JSON.stringify(await p.evaluate(() => netInfo()).catch(() => '(gone)'))}`); }
  };

  // ---- the host: a room code ----
  const H = await open('host', '?host=new');
  await waitFor(H, () => netInfo().status === 2 && /^[A-HJ-NP-Z2-9]{6}$/.test(netInfo().code), null, 'a room code');
  const code = await H.evaluate(() => netInfo().code);
  const inEngine = await H.evaluate(() => [Module._bliss_net_shell_status(), UTF8ToString(Module._bliss_net_shell_code_buffer())]);
  if (inEngine[0] !== 2 || inEngine[1] !== code) fail(`the engine's account: status ${inEngine[0]}, code "${inEngine[1]}"`);
  ok(`the host opened room ${code} (NET_HOSTING; world_net_room_code reads it; signaling: ${await H.evaluate(() => netInfo().signal)})`);

  // ---- A PAUSE HOLDS ONLY ALONE: hosting with nobody in yet, the host's pause is real ----
  await H.evaluate(() => Module._bliss_set_sim_paused(1));
  const alone0 = await H.evaluate(() => Module._bliss_current_tick());
  await H.waitForTimeout(600);
  const alone1 = await H.evaluate(() => [Module._bliss_current_tick(), Module._bliss_sim_held(), Module._bliss_sim_hold_allowed()]);
  if (alone1[0] !== alone0 || alone1[1] !== 1 || alone1[2] !== 1) fail(`alone, the host's pause did not hold: tick ${alone0} → ${alone1}`);

  // ---- two joiners, by code (typed in lower case, with a dash); the first one ends that pause ----
  const typed = code.slice(0, 3).toLowerCase() + '-' + code.slice(3).toLowerCase();
  const J1 = await open('j1', '?join=' + typed);
  await waitFor(J1, () => netInfo().phase === 'playing' && netInfo().status === 4, null, 'join by code');
  if (await H.evaluate(() => Module._bliss_sim_held())) fail("a joiner arrived and the host's pause still held");
  await waitFor(H, t => Module._bliss_current_tick() > t + 5, alone0, 'tick again once someone joined');
  ok(`alone, the host's pause held (tick ${alone0}); the first joiner released it and the house ran on`);
  const t2 = Date.now();
  const J2 = await open('j2', '?join=' + typed, { vanish: { answer: 1 } });
  await waitFor(J2, () => netInfo().phase === 'playing' && netInfo().status === 4, null, 'join by code, its first answer lost');
  {
    const js = await J2.evaluate(() => netInfo().stats), hs = await H.evaluate(() => netInfo().stats);
    if (js.sigVanished !== 1) fail(`the lost answer was not lost (sigVanished ${js.sigVanished}): the fault hook did not take`);
    if (js.reanswers + hs.reoffers < 1) fail('the join completed with its answer lost, yet nothing was repeated: the counts are wrong');
    ok(`the second joiner's answer was lost on the way: the handshake repeated it (joiner re-answers ${js.reanswers}, host re-offers ${hs.reoffers}) and it joined, ${((Date.now() - t2) / 1000).toFixed(1)} s from opening its page`);
  }
  const slots = await Promise.all([J1, J2].map(p => p.evaluate(() => netInfo().slot)));
  ok(`two joiners typed "${typed}" and are playing (slots ${slots.join(', ')}; NET_PLAYING)`);
  const all = [H, J1, J2];
  const top = Math.max(...await Promise.all(all.map(p => p.evaluate(() => Module._bliss_current_tick())))) + 16;
  for (const p of all) await waitFor(p, t => Module._bliss_current_tick() >= t, top, 'reach tick ' + top);
  const rows = await Promise.all(all.map(p => p.evaluate(t => {
    const out = [];
    for (let k = t - 15; k <= t; k++) out.push(Module._bliss_tick_hash_hi(k) + ':' + Module._bliss_tick_hash_lo(k));
    return out.join(',');
  }, top)));
  if (rows[1] !== rows[0] || rows[2] !== rows[0]) fail('the three peers\' hashes differ');
  for (const p of all) if (await p.evaluate(() => netInfo().desync) !== -1) fail(`${p.tag}: the desync tripwire`);
  ok(`three peers, ticks ${top - 15}..${top} hash-identical, tripwires silent`);

  // ---- what a player can get wrong, each answered before any WebRTC ----
  const X = await open('x', '');
  const tryJoin = (p, room, init) => p.evaluate(async ([room, init]) => {
    if (init.build) window.BLISS_BUILD_ID = init.build;
    const net = BlissNet.create({ Module, log: () => {}, status: () => {}, ...(init.url ? { signalUrl: init.url } : {}) });
    await net.join(room);
    const i = net.info();
    return { status: i.status, err: i.errorCode, text: i.error };
  }, [room, init]);
  let r = await tryJoin(X, 'QQQQQQ', {});
  if (r.status !== 5 || r.err !== 2) fail('an unknown code: ' + JSON.stringify(r));
  ok(`an unknown code: NET_FAILED, NET_ERR_BAD_CODE ("${r.text}")`);
  r = await tryJoin(X, code, { build: 'another-build' });
  if (r.status !== 5 || r.err !== 4) fail('another build: ' + JSON.stringify(r));
  ok(`another build: NET_ERR_VERSION ("${r.text}")`);
  r = await tryJoin(X, code, { url: deadUrl });
  if (r.status !== 5 || r.err !== 1) fail('no server: ' + JSON.stringify(r));
  ok(`no server (a static page: nothing to fall back to): NET_ERR_NO_SERVER ("${r.text}")`);

  // ---- SESSION RULES: with others here nobody's pause stops the clock (design ruling, 2026-11-29) ----
  for (const p of all) await p.evaluate(() => Module._bliss_set_sim_paused(1));
  const held = await Promise.all(all.map(p => p.evaluate(() => [Module._bliss_sim_held(), Module._bliss_sim_hold_allowed(), Module._bliss_net_host_paused()])));
  if (held.some(h => h[0] || h[1] || h[2])) fail(`a pause held with others present: ${JSON.stringify(held)}`);
  const run0 = await Promise.all(all.map(p => p.evaluate(() => Module._bliss_current_tick())));
  for (const [i, p] of all.entries()) await waitFor(p, t => Module._bliss_current_tick() > t + 20, run0[i], 'run on under a pause menu');
  ok(`with others present every pause was refused (host and joiners): the house ran on for all (from ticks ${run0.join(' / ')})`);

  // ---- departures: a goodbye and a lost connection, the same reason on every peer ----
  const slotOf = p => p.evaluate(() => netInfo().slot);
  const s2 = await slotOf(J2), s1 = await slotOf(J1);
  await J2.evaluate(() => netSession().leave());
  for (const p of [H, J1]) await waitFor(p, s => !Module._bliss_net_member(s), s2, 'see j2 leave');
  const r2 = await Promise.all([H, J1].map(p => p.evaluate(s => Module._bliss_net_leave_reason(s), s2)));
  if (r2.some(x => x !== 0)) fail(`j2's goodbye read as reason ${r2}`);
  await J1.context().browser().close();                              // j1's machine just goes
  browsers.splice(browsers.indexOf(J1.context().browser()), 1);
  await waitFor(H, s => !Module._bliss_net_member(s), s1, 'see j1 vanish');
  const r1 = await H.evaluate(s => Module._bliss_net_leave_reason(s), s1);
  if (r1 !== 1) fail(`j1's vanishing read as reason ${r1}`);
  ok('a joiner said goodbye: reason NET_LEFT_GOODBYE on the host and the other joiner; one vanished: NET_LEFT_LOST');

  // ---- the host leaves; the code is gone ----
  const J3 = await open('j3', '?join=' + code);
  await waitFor(J3, () => netInfo().phase === 'playing', null, 'join again');
  await H.evaluate(() => netSession().leave());
  for (const p of [J3]) await waitFor(p, () => netInfo().status === 5 && netInfo().errorCode === 8, null, 'see the host leave');
  const gone = async () => ((await getJSON(`${signalUrl}/room?code=${code}&build=x`)) || {}).error === 'no such room';
  for (let i = 0; i < 20 && !await gone(); i++) await new Promise(r => setTimeout(r, 100));
  if (!await gone()) fail('the server still has the room after the host left');
  ok('the host left: the joiner plays on alone (NET_ERR_HOST_LEFT), and the server forgot the room');

  // ---- the static host: files only ----
  const api = srv.requests.filter(q => q.path.startsWith('/api/'));
  if (api.length) fail(`the static host was asked for an API: ${api.map(q => q.path).join(', ')}`);
  if (problems.length) fail(problems.slice(0, 10).join('; '));
  ok(`the static host served ${srv.requests.length} requests, none to /api; no page error, no failed request`);
  console.log('E2E signal static (co-op by room code from a static bundle, a host and two joiners): ALL PASS');
  for (const c of cleanups.reverse()) { try { c(); } catch (e) { /* best effort */ } }
  process.exit(0);
})().catch(e => fail(e && e.stack || String(e)));
