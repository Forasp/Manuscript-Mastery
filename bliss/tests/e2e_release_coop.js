// E2E: A SHIPPING BUILD AND A DEV BUILD PLAY TOGETHER (2026-11-28; docs/shipping.md ▸ The build ID).
//
//   BLISS_CHROMIUM=<edge> node tests/e2e_release_coop.js [--dev build/web] [--ship build/web-ship]
//
// The same project exported twice: from the dev server's Release build and from the shipping build
// (BLISS_SHIP: LTO, the release optimiser, a minified shell) of the SAME source. Their wasm differs;
// their build ID (tools/build_id.py: a hash of the source) does not. Both are served as static
// bundles from their own servers, with one signaling server (server/signal_server.py):
//   1. the bundles' BLISS_BUILD_ID are equal, their bliss.wasm are not, and the shipping bundle's
//      shell is the minified one;
//   2. a SHIPPING host opens a room; a DEV joiner joins it by code, plays, and the two agree on 16
//      ticks of hashes with the desync tripwire silent;
//   3. the other way round: a dev host and a shipping joiner;
//   4. a page claiming another build ID is refused (NET_ERR_VERSION).
// Both builds must be made with -DBLISS_TEST_FIXTURES=ON (the sample project's scenes use them).
'use strict';
const cp = require('child_process');
const crypto = require('crypto');
const fs = require('fs');
const os = require('os');
const path = require('path');
const { chromium } = require('playwright');
const { cloneProject } = require('./lib/scratch_project.js');
const { exportStatic } = require('../tools/export_static.js');
const { startStaticServer } = require('../tools/static_server.js');

const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const REPO = path.join(__dirname, '..');
const DEV = path.resolve(arg('dev', path.join(REPO, 'build', 'web')));
const SHIP = path.resolve(arg('ship', path.join(REPO, 'build', 'web-ship')));
const ok = m => console.log('  ok — ' + m);
const cleanups = [];
const fail = m => { console.error('FAIL: ' + m); for (const c of cleanups.reverse()) { try { c(); } catch (e) { /* best effort */ } } process.exit(1); };
const W = { timeout: 90000 };

(async () => {
  for (const d of [DEV, SHIP]) if (!fs.existsSync(path.join(d, 'bliss.wasm'))) fail('no web build at ' + d);
  const sig = cp.spawn('python', [path.join(REPO, 'server', 'signal_server.py'), '--port', '0', '--quiet'], { stdio: ['ignore', 'pipe', 'inherit'] });
  cleanups.push(() => sig.kill());
  let signalUrl = null;
  sig.stdout.on('data', d => { const m = String(d).match(/(http:\/\/127\.0\.0\.1:\d+\/api\/signal)/); if (m) signalUrl = m[1]; });
  for (let i = 0; i < 100 && !signalUrl; i++) await new Promise(r => setTimeout(r, 100));
  if (!signalUrl) fail('the signaling server did not start');

  // ---- the project, exported from each build ----
  const proj = cloneProject('sample', 'relcoop');
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'bliss-e2e-relcoop-'));
  cleanups.push(() => { proj.cleanup(); fs.rmSync(tmp, { recursive: true, force: true }); });
  const pjPath = path.join(proj.dir, 'project.json');
  const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
  pj.export = { title: 'Release Co-op', signal_url: signalUrl };
  fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n');
  const bundles = {};
  for (const [tag, eng] of [['dev', DEV], ['ship', SHIP]]) {
    const out = path.join(tmp, tag);
    await exportStatic({ project: proj.name, engineDir: eng, out, log: () => {} });
    const page = fs.readFileSync(path.join(out, 'index.html'), 'utf8');
    const id = (page.match(/BLISS_BUILD_ID = "([0-9a-f]+)"/) || [])[1];
    const wasm = crypto.createHash('sha256').update(fs.readFileSync(path.join(eng, 'bliss.wasm'))).digest('hex').slice(0, 12);   // the build's (a bundle packs it)
    const srv = await startStaticServer({ root: out, port: 0, range: true });
    cleanups.push(() => srv.close());
    bundles[tag] = { out, id, wasm, srv, minified: page.includes('<!-- bliss:minified -->') };
  }
  const { dev, ship } = bundles;
  if (!dev.id || dev.id !== ship.id) fail(`the build IDs: dev ${dev.id}, ship ${ship.id} (want equal: the same source)`);
  if (dev.wasm === ship.wasm) fail('the two builds\' wasm are the same file: not a dev and a shipping build');
  if (!ship.minified || dev.minified) fail(`the shipping page should be the minified one (dev ${dev.minified}, ship ${ship.minified})`);
  ok(`two bundles of one source: build ID ${dev.id} on both; wasm ${dev.wasm} (dev) / ${ship.wasm} (ship); the shipping shell minified`);

  // ---- the pages ----
  const browsers = [];
  cleanups.push(() => { for (const b of browsers) b.close().catch(() => {}); });
  const problems = [];
  async function open(tag, bundle, query) {
    const b = await chromium.launch({ executablePath: require('./chromium_path.js'),
      args: ['--disable-background-timer-throttling', '--disable-renderer-backgrounding', '--disable-backgrounding-occluded-windows'] });
    browsers.push(b);
    const p = await (await b.newContext({ viewport: { width: 640, height: 400 } })).newPage();
    p.tag = tag;
    p.on('pageerror', e => problems.push(`${tag}: page error: ${e.message}`));
    await p.goto(bundle.srv.url + 'index.html' + query);
    await p.waitForFunction(() => typeof Module === 'object' && Module._bliss_current_tick && Module._bliss_current_tick() > 10 && window.netInfo, null, W);
    return p;
  }
  const waitFor = async (p, fn, a, what) => {
    try { await p.waitForFunction(fn, a, W); }
    catch (e) { fail(`${p.tag}: ${what} — ${JSON.stringify(await p.evaluate(() => netInfo()).catch(() => '(gone)'))}`); }
  };
  const agree = async (peers, label) => {
    const top = Math.max(...await Promise.all(peers.map(p => p.evaluate(() => Module._bliss_current_tick())))) + 16;
    for (const p of peers) await waitFor(p, t => Module._bliss_current_tick() >= t, top, 'reach tick ' + top);
    const rows = await Promise.all(peers.map(p => p.evaluate(t => {
      const out = [];
      for (let k = t - 15; k <= t; k++) out.push(Module._bliss_tick_hash_hi(k) + ':' + Module._bliss_tick_hash_lo(k));
      return out.join(',');
    }, top)));
    if (rows.some(r => r !== rows[0]) || rows[0].includes('0:0')) fail(`${label}: the hashes differ (or are missing)`);
    for (const p of peers) if (await p.evaluate(() => netInfo().desync) !== -1) fail(`${p.tag}: the desync tripwire`);
    return top;
  };
  const session = async (hostB, joinB, label) => {
    const H = await open(label + ' host', hostB, '?host=new');
    await waitFor(H, () => netInfo().status === 2 && /^[A-HJ-NP-Z2-9]{6}$/.test(netInfo().code), null, 'a room code');
    const code = await H.evaluate(() => netInfo().code);
    const J = await open(label + ' joiner', joinB, '?join=' + code);
    await waitFor(J, () => netInfo().phase === 'playing' && netInfo().status === 4, null, 'join by code');
    const top = await agree([H, J], label);
    return { H, J, code, top };
  };
  const a = await session(ship, dev, 'ship-hosts');
  ok(`a SHIPPING host (room ${a.code}) and a DEV joiner play: ticks ${a.top - 15}..${a.top} hash-identical, tripwire silent`);
  // a page claiming another build is refused, before any WebRTC
  const r = await a.J.evaluate(async code => {
    window.BLISS_BUILD_ID = 'another-build';
    const net = BlissNet.create({ Module, log: () => {}, status: () => {} });
    await net.join(code);
    const i = net.info();
    return { status: i.status, err: i.errorCode };
  }, a.code);
  if (r.status !== 5 || r.err !== 4) fail('another build ID was not refused: ' + JSON.stringify(r));
  ok('a page with another build ID is refused at the room code (NET_ERR_VERSION)');
  for (const b of browsers.splice(0)) await b.close().catch(() => {});
  const b2 = await session(dev, ship, 'dev-hosts');
  ok(`a DEV host (room ${b2.code}) and a SHIPPING joiner play: ticks ${b2.top - 15}..${b2.top} hash-identical, tripwire silent`);
  if (problems.length) fail(problems.slice(0, 8).join('; '));
  ok('no page errors');
  console.log('e2e_release_coop: PASS');
  for (const c of cleanups.reverse()) { try { c(); } catch (e) { /* best effort */ } }
  process.exit(0);
})().catch(e => fail(e && e.stack || String(e)));
