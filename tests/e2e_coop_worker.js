// SPDX-License-Identifier: CC-BY-NC-4.0
// E2E: CO-OP THROUGH THE SITE WORKER (docs/multiplayer.md), the way manuscriptmastery.app runs it, on this machine only.
//
//   node tests/e2e_coop_worker.js [--bundle build/web-export/bundle]
//
// The exported bundle and the site Worker's own code (deploy/web/api.js) are served together, on one 127.0.0.1 origin, by
// workerd (Cloudflare's runtime, from the pinned cf package: `npm install --no-save cf@<pinned>` in deploy/web, or
// BLISS_WORKERD=<workerd binary>). A small router plays the site's part: /api/* to api.js (runWorkerFirst), every other path
// a file of the bundle. Each room is api.js's real Durable Object (SignalRoom, in memory), reached as ctx.exports.SignalRoom.
// Its ICE servers are set to a local address (ICE_SERVERS): nothing leaves the machine, and peers connect by host candidates.
//
//   1. the host's page (the bundle's play page, play.html?host=new) opens a room: its code comes from the Worker's /api/signal/open, whose answer
//      carries the ICE servers;
//   2. a second player, its own Edge, joins by the code typed in lower case, and plays: both pages agree on 16 ticks of
//      hashes, the desync tripwire silent; the Worker knows the room (another build is told "version");
//   3. the joiner says goodbye: the host sees its slot go;
//   4. the host leaves: the Worker forgets the room at once;
//   5. every page: no console error, page error, failed request or HTTP error (tests/lib/e2e_game.js), and every signaling
//      request went to the Worker on the page's own origin.
// MICROSOFT EDGE headless (BLISS_CHROMIUM), the pointer-lock stub and ?nolock=1 (tests/lib/e2e_game.js).
// The page's signal_url is set to /api/signal before its first script when the bundle names none (a bundle from before
// project.json had export.signal_url).
'use strict';
const cp = require('child_process');
const fs = require('fs');
const net = require('net');
const os = require('os');
const path = require('path');
const L = require('./lib/e2e_game.js');

const BUNDLE = path.resolve(L.arg('bundle', path.join(L.ROOT, 'build', 'web-export', 'bundle')));
const WEB = path.join(L.ROOT, 'deploy', 'web');
const EDGE = L.edge();
const r = L.reporter();
const ICE = [{ urls: 'stun:127.0.0.1:9' }];            // nothing answers there: host candidates carry the test, all on this machine
const W = { timeout: 180000 };

function workerd() {
  if (process.env.BLISS_WORKERD) return process.env.BLISS_WORKERD;
  const exe = process.platform === 'win32' ? 'workerd.exe' : 'workerd';
  for (const base of [path.join(WEB, 'node_modules', '@cloudflare'), path.join(WEB, 'node_modules', 'cf', 'node_modules', '@cloudflare')]) {
    if (!fs.existsSync(base)) continue;
    for (const d of fs.readdirSync(base)) if (/^workerd-/.test(d) && fs.existsSync(path.join(base, d, 'bin', exe))) return path.join(base, d, 'bin', exe);
  }
  return null;
}
const freePort = () => new Promise(res => { const s = net.createServer().listen(0, '127.0.0.1', () => { const p = s.address().port; s.close(() => res(p)); }); });

// the router: the site's part (runWorkerFirst ["/api/*"]; everything else a static file)
const ROUTER = `
const TYPES = { html: 'text/html; charset=utf-8', js: 'text/javascript', mjs: 'text/javascript', wasm: 'application/wasm',
  json: 'application/json', css: 'text/css', png: 'image/png', jpg: 'image/jpeg', jpeg: 'image/jpeg', svg: 'image/svg+xml',
  webp: 'image/webp', ogg: 'audio/ogg', mp3: 'audio/mpeg', woff2: 'font/woff2', woff: 'font/woff', ttf: 'font/ttf', txt: 'text/plain' };
export default {
  async fetch(req, env) {
    const u = new URL(req.url);
    if (u.pathname === '/api' || u.pathname.startsWith('/api/')) return env.API.fetch(req);
    if (req.method !== 'GET' && req.method !== 'HEAD') return new Response('not here', { status: 405 });
    const p = u.pathname.endsWith('/') ? u.pathname + 'index.html' : u.pathname;
    const res = await env.ASSETS.fetch('http://assets' + p, { method: req.method });
    if (!res.ok) return new Response('not found', { status: 404 });
    const ext = ((p.match(/\\.([A-Za-z0-9]+)$/) || [])[1] || '').toLowerCase();
    return new Response(res.body, { status: 200, headers: { 'content-type': TYPES[ext] || 'application/octet-stream', 'cache-control': 'no-store' } });
  },
};`;

(async () => {
  const t0 = Date.now();
  // the page that plays: an export with the browser gate has it as play.html (index.html is the gate), one without as index.html
  const PAGE = ['play.html', 'index.html'].find(f => fs.existsSync(path.join(BUNDLE, f)));
  if (!PAGE) { r.fail(`no exported bundle at ${BUNDLE} (--bundle): neither play.html nor index.html`); process.exit(1); }
  const bin = workerd();
  if (!bin) { r.fail('workerd not found: run `npm install --no-save --no-audit --no-fund --ignore-scripts cf@<CF_VERSION of .github/workflows/deploy-web.yml>` in deploy/web, or set BLISS_WORKERD'); process.exit(1); }
  const cfg = fs.readFileSync(path.join(WEB, 'cloudflare.config.ts'), 'utf8');
  const compat = (cfg.match(/compatibilityDate:\s*"([0-9-]+)"/) || [])[1];
  if (!compat) { r.fail('no compatibilityDate in deploy/web/cloudflare.config.ts'); process.exit(1); }

  // ---- workerd: the router, api.js and its rooms, the bundle's files ----
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'mm-e2e-worker-'));
  fs.copyFileSync(path.join(WEB, 'api.js'), path.join(tmp, 'api.js'));
  fs.writeFileSync(path.join(tmp, 'site.js'), ROUTER);
  const port = await freePort();
  const q = s => JSON.stringify(s);
  fs.writeFileSync(path.join(tmp, 'site.capnp'), `using Workerd = import "/workerd/workerd.capnp";
const config :Workerd.Config = (
  services = [
    (name = "site", worker = .site),
    (name = "api", worker = .api),
    (name = "assets", disk = (path = ${q(BUNDLE.replace(/\\/g, '/'))}, writable = false)),
  ],
  sockets = [ (name = "http", address = "127.0.0.1:${port}", http = (), service = "site") ],
);
const site :Workerd.Worker = (
  modules = [ (name = "site.js", esModule = embed "site.js") ],
  compatibilityDate = ${q(compat)},
  bindings = [ (name = "API", service = "api"), (name = "ASSETS", service = "assets") ],
);
const api :Workerd.Worker = (
  modules = [ (name = "api.js", esModule = embed "api.js") ],
  compatibilityDate = ${q(compat)},
  bindings = [ (name = "ICE_SERVERS", text = ${q(JSON.stringify(ICE))}) ],
  durableObjectNamespaces = [ (className = "SignalRoom", uniqueKey = "mm-e2e-signal-room", enableSql = true) ],
  durableObjectStorage = (inMemory = void),
);
`);
  const wd = cp.spawn(bin, ['serve', path.join(tmp, 'site.capnp')], { cwd: tmp, stdio: ['ignore', 'pipe', 'pipe'] });
  let wdLog = '';
  wd.stdout.on('data', d => { wdLog += d; });
  wd.stderr.on('data', d => { wdLog += d; });
  const base = `http://127.0.0.1:${port}`;
  const browsers = [];
  // the browsers closed, workerd stopped AND GONE (Windows keeps its files locked until the process has exited), then its
  // folder removed, with retries; a folder that still will not go is reported, not failed on
  const exited = new Promise(res => { if (wd.exitCode !== null) res(); else wd.once('exit', res); });
  const stop = async () => {
    await Promise.all(browsers.map(b => b.close().catch(() => {})));
    try { wd.kill(); } catch (e) { /* gone */ }
    await Promise.race([exited, new Promise(res => setTimeout(res, 10000))]);
    try { fs.rmSync(tmp, { recursive: true, force: true, maxRetries: 10, retryDelay: 300 }); }
    catch (e) { console.log(`  note: could not remove ${tmp} (${e.code}); it is safe to delete`); }
  };
  const getJSON = async url => { try { return await (await fetch(url)).json(); } catch (e) { return null; } };
  try {
    let health = null;
    for (let i = 0; i < 100 && !(health && health.ok); i++) { await new Promise(res => setTimeout(res, 100)); health = await getJSON(base + '/api/signal/health'); }
    if (!(health && health.ok && health.protocol === 1)) throw new Error('workerd did not answer /api/signal/health: ' + wdLog.slice(0, 600));
    r.ok(`workerd ${path.basename(path.dirname(path.dirname(bin)))} serves the bundle and api.js on ${base} (compatibility ${compat})`);

    const named = fs.readFileSync(path.join(BUNDLE, PAGE), 'utf8').includes('BLISS_SIGNAL_URL');
    const init = () => { if (!window.BLISS_SIGNAL_URL) window.BLISS_SIGNAL_URL = '/api/signal'; };
    const signals = { host: [], joiner: [] };
    const watchSignals = (p, tag) => {
      p.on('request', q2 => { if (q2.url().includes('/api/signal')) signals[tag].push(q2.url()); });
    };
    const waitFor = async (p, fn, arg, what) => {
      try { await p.waitForFunction(fn, arg, W); return true; }
      catch (e) { r.fail(`${p.tag}: ${what} (${JSON.stringify(await p.evaluate(() => window.netInfo && netInfo()).catch(() => '(gone)'))})`); return false; }
    };

    // ---- 1. the host: a room code from the Worker ----
    const b1 = await L.launch(EDGE); browsers.push(b1);
    let opened = null;
    const H = await L.watchedPage(b1, base, '?host=new', 'host', r, { init, page: PAGE });
    H.tag = 'host';
    watchSignals(H, 'host');
    H.on('response', async res => { if (/\/api\/signal\/open$/.test(res.url())) opened = await res.json().catch(() => null); });
    if (!await waitFor(H, () => typeof inGame !== 'undefined' && inGame && window.netInfo && netInfo().status === 2 && /^[A-HJ-NP-Z2-9]{6}$/.test(netInfo().code),
                       null, 'boot and open a room')) throw new Error('no room');
    const info = await H.evaluate(() => netInfo());
    const code = info.code;
    for (let i = 0; i < 50 && !opened; i++) await H.waitForTimeout(100);
    if (info.signal === 'server' && opened && opened.code === code) r.ok(`the host opened room ${code} through the Worker's /api/signal/open (signal_url ${named ? 'from the bundle' : 'set by the test'})`);
    else r.fail(`the host's room: signal ${info.signal}, the Worker's answer ${JSON.stringify(opened)}`);
    if (opened && JSON.stringify(opened.ice_servers) === JSON.stringify(ICE)) r.ok('the Worker\'s answer carries its ICE servers (ICE_SERVERS: a local address)');
    else r.fail(`ice_servers in /open: ${JSON.stringify(opened && opened.ice_servers)}`);

    // ---- 2. a second player, by code ----
    const b2 = await L.launch(EDGE); browsers.push(b2);
    const J = await L.watchedPage(b2, base, '?join=' + code.slice(0, 3).toLowerCase() + '-' + code.slice(3).toLowerCase(), 'joiner', r, { init, page: PAGE });
    J.tag = 'joiner';
    watchSignals(J, 'joiner');
    if (await waitFor(J, () => window.netInfo && netInfo().phase === 'playing' && netInfo().status === 4, null, 'join by code')) {
      const slot = await J.evaluate(() => netInfo().slot);
      r.ok(`the joiner typed the code in lower case and is playing as slot ${slot}`);
    }
    const peers = [H, J];
    const top = Math.max(...await Promise.all(peers.map(p => p.evaluate(() => Module._bliss_current_tick())))) + 16;
    for (const p of peers) await waitFor(p, t => Module._bliss_current_tick() >= t, top, 'reach tick ' + top);
    const rows = await Promise.all(peers.map(p => p.evaluate(t => {
      const out = [];
      for (let k = t - 15; k <= t; k++) out.push(Module._bliss_tick_hash_hi(k) + ':' + Module._bliss_tick_hash_lo(k));
      return out.join(',');
    }, top)));
    const desync = await Promise.all(peers.map(p => p.evaluate(() => netInfo().desync)));
    if (rows[0] === rows[1] && desync.every(d => d === -1)) r.ok(`two players, ticks ${top - 15}..${top} hash-identical, tripwires silent`);
    else r.fail(`hashes differ or a tripwire: ${desync}`);
    const v = await getJSON(`${base}/api/signal/room?code=${code}&build=another-build`);
    if (v && v.ok === false && v.error === 'version') r.ok('the Worker holds the room (another build is told "version")');
    else r.fail(`the Worker's room lookup: ${JSON.stringify(v)}`);

    // ---- 3. the joiner says goodbye ----
    const js = await J.evaluate(() => netInfo().slot);
    await J.evaluate(() => netSession().leave());
    if (await waitFor(H, s => !Module._bliss_net_member(s), js, "see the joiner leave")) r.ok('the joiner said goodbye: the host saw its slot go');

    // ---- 4. the host leaves: the Worker forgets the room ----
    await H.evaluate(() => netSession().leave());
    let gone = null;
    for (let i = 0; i < 30; i++) { gone = await getJSON(`${base}/api/signal/room?code=${code}&build=x`); if (gone && gone.error === 'no such room') break; await H.waitForTimeout(100); }
    if (gone && gone.error === 'no such room') r.ok('the host left: the Worker forgot the room at once');
    else r.fail(`after the host left the Worker answers ${JSON.stringify(gone)}`);

    // ---- 5. the signaling: all to the Worker, on the page's own origin ----
    for (const tag of ['host', 'joiner']) {
      const off = signals[tag].filter(u => !u.startsWith(base + '/api/signal'));
      if (signals[tag].length && !off.length) r.ok(`${tag}: ${signals[tag].length} signaling requests, every one to the Worker on its own origin`);
      else r.fail(`${tag}: signaling requests ${signals[tag].length}, elsewhere: ${off.slice(0, 3).join(', ')}`);
    }
  } catch (e) {
    r.fail('aborted: ' + (e && e.message || e));
  } finally {
    await stop();
  }
  console.log(`e2e_coop_worker: ${r.failures.length ? r.failures.length + ' failure(s)' : 'clean'} in ${((Date.now() - t0) / 1000).toFixed(0)} s`);
  process.exit(r.failures.length ? 1 : 0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
