// What the game's browser tests share (tests/e2e_boot.js, tests/e2e_coop.js): EDGE only, writing's
// data checked in the web build, the engine's publish, a dev server of our own, and a page watched
// for every console error, page error, failed request and HTTP error.
//
// Bodies are moved with the game's OP_GOTO command (in the tick), never with set_pos from a page:
// in a co-op session a page-side write is one peer's world only, and the next hash says so.
'use strict';
const cp = require('child_process');
const fs = require('fs');
const http = require('http');
const path = require('path');

const ROOT = path.join(__dirname, '..', '..');
const PROJECT = 'ManuscriptMastery';
const SLICE_ROOMS = ['vestibule', 'reading-room', 'bindery', 'long-stair', 'map-gallery', 'chandlery', 'scriptorium', 'chronicle-stacks'];
const OP = { GRAB: 101, PLACE: 102, GOTO: 120 };

const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const flag = n => process.argv.includes('--' + n);

function reporter() {
  const failures = [];
  return {
    failures,
    fail: m => { failures.push(m); console.log('  FAIL ' + m); },
    ok: m => console.log('  ok   ' + m),
  };
}

function edge() {
  const e = process.env.BLISS_CHROMIUM;
  if (!e || !/msedge|microsoft-edge/i.test(e) || !fs.existsSync(e)) {
    console.error('FAIL: set BLISS_CHROMIUM to Microsoft Edge (msedge.exe, or /usr/bin/microsoft-edge on Linux). Edge only: never a downloaded Chromium.');
    process.exit(1);
  }
  return e;
}

async function launch(EDGE) {
  require('./no_real_pointer_lock.js');   // no automated Edge ever takes a REAL pointer lock (the user's mouse)
  const { chromium } = require('playwright');
  // BLISS_CHROMIUM_ARGS: extra flags, space-separated (CI: a software WebGPU adapter on a GPU-less runner,
  // .github/workflows/e2e.yml). A flag given there replaces a default of the same name (e.g. --use-angle).
  const extra = (process.env.BLISS_CHROMIUM_ARGS || '').split(/\s+/).filter(Boolean);
  const name = a => a.split('=')[0];
  // BLISS_E2E_HEADED=1 (Linux only: CI under Xvfb): headless Edge on Linux never composites a WebGPU canvas (the 3D view
  // is black in the page and in every screenshot); a headed one on a virtual display does (tools/ci/webgpu_probe.js)
  const headed = process.platform === 'linux' && process.env.BLISS_E2E_HEADED === '1';
  return chromium.launch({
    executablePath: EDGE, headless: !headed,
    // a page that is not in front keeps its frames (a co-op peer must keep ticking)
    args: ['--allow-insecure-localhost', '--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11',
           '--disable-background-timer-throttling', '--disable-renderer-backgrounding', '--disable-backgrounding-occluded-windows']
      .filter(a => !extra.some(x => name(x) === name(a))).concat(extra)
      .concat(process.platform === 'linux' && process.getuid && process.getuid() === 0 ? ['--no-sandbox'] : []),   // a CI container runs as root
  });
}

// WRITING'S DATA IN THE WEB BUILD, checked before anything boots: without it the game starts with no
// books, rooms or doors and the page only shows "no HUD". The web build imports writing (tools/
// import_writing.py, at configure time, with the Python CMake found: PyYAML needed) into
// build/web/generated/writing_data and packs it (game_data.bdp beside bliss.js; a build without a
// pack embeds it, mm_data_embed.cpp). Say plainly what is missing.
function checkWriting(WEB, r) {
  const gen = path.join(WEB, '..', 'generated');
  const dir = path.join(gen, 'writing_data');
  const problems = [];
  if (!fs.existsSync(dir)) problems.push(`${dir} does not exist`);
  else {
    for (const f of ['rooms.json', 'doors.json', 'facts.json', 'curses.json']) {
      const p = path.join(dir, f);
      if (!fs.existsSync(p) || fs.statSync(p).size < 64) problems.push(`${f} is missing or empty`);
    }
    for (const room of SLICE_ROOMS) {
      const p = path.join(dir, 'books', room + '.json');
      let n = 0;
      try { n = (JSON.parse(fs.readFileSync(p, 'utf8')).books || []).length; } catch (e) { /* missing or bad */ }
      if (!n) problems.push(`books/${room}.json has no books`);
    }
  }
  // the data reaches the game one of two ways: a web build ships it beside the wasm in the engine's
  // data pack (game_data.bdp, gzipped; CMakeLists.txt, the host's 25 MiB cap), a native one embeds it.
  // THE PACK IS CHECKED CURRENT, file by file: every project/data and writing_data file is in it under
  // the name the embed used ("1:" before writing's), byte for byte, with nothing else; and no writing
  // source is newer than the pack (an edit CMake has not re-imported: re-configure).
  const pack = path.join(WEB, 'game_data.bdp');
  const embed = path.join(gen, 'mm_data_embed.cpp');
  if (fs.existsSync(pack)) problems.push(...checkPack(pack, dir));
  else {
    const embedded = fs.existsSync(embed) && fs.readFileSync(embed, 'utf8').includes('books/vestibule.json');
    if (!embedded) problems.push(`${embed} does not embed writing's books, and there is no ${pack} (the build has none)`);
  }
  if (problems.length) {
    console.error('FAIL: THE WEB BUILD HAS NO WRITING DATA, so the game would boot without its books, rooms and doors:\n  ' +
                  problems.join('\n  ') + '\n  Re-configure build/web with a Python that has PyYAML ' +
                  '(tools/dev-env.ps1 exports MM_PYTHON; CMake takes Python3_EXECUTABLE from it), then rebuild.');
    process.exit(1);
  }
  r.ok(`writing's data is in the web build (${SLICE_ROOMS.length} rooms' books, the door graph, facts, curses)`);
  return dir;
}

// THE DATA PACK'S MEMBERS (bliss/tools/data_pack.py: a save_file container, BSV1, its body a BDP1
// index of names and lengths then the bodies, each followed by a 0), gunzipped when gzipped
function readPack(file) {
  let b = fs.readFileSync(file);
  if (b[0] === 0x1f && b[1] === 0x8b) b = require('zlib').gunzipSync(b);
  if (b.toString('latin1', 0, 4) !== 'BSV1') throw new Error('not a data pack (no BSV1)');
  if (b.readUInt16LE(6) & 1) throw new Error('a packed (lz) body: this check reads stored packs only');
  const bodyLen = b.readUInt32LE(20);
  let o = 24;
  o += 2 + b.readUInt16LE(o);                        // the game's id
  o += 2 + b.readUInt16LE(o);                        // the label
  const pl = b.subarray(o, o + bodyLen);
  if (pl.toString('latin1', 0, 4) !== 'BDP1') throw new Error('no BDP1 payload');
  const n = pl.readUInt32LE(4);
  const names = [];
  let q = 8;
  for (let i = 0; i < n; i++) {
    const nl = pl.readUInt16LE(q); q += 2;
    names.push([pl.toString('utf8', q, q + nl), pl.readUInt32LE(q + nl)]); q += nl + 4;
  }
  const members = new Map();
  for (const [name, len] of names) { members.set(name, pl.subarray(q, q + len)); q += len + 1; }
  return members;
}
function checkPack(pack, writingDir) {
  const problems = [];
  let members;
  try { members = readPack(pack); } catch (e) { return [`${pack} cannot be read: ${e.message}`]; }
  const want = new Map();
  const add = (base, prefix) => {
    const walk = rel => {
      for (const e of fs.readdirSync(path.join(base, rel), { withFileTypes: true })) {
        const r = rel ? rel + '/' + e.name : e.name;
        if (e.isDirectory()) walk(r); else if (e.name.endsWith('.json')) want.set(prefix + r, path.join(base, r));
      }
    };
    if (fs.existsSync(base)) walk('');
  };
  add(path.join(ROOT, 'project', 'data'), '');
  add(writingDir, '1:');
  for (const [name, file] of want) {
    const m = members.get(name);
    if (!m) problems.push(`${pack} lacks ${name}`);
    else if (!m.equals(fs.readFileSync(file))) problems.push(`${pack} has an old ${name} (it differs from ${file})`);
  }
  for (const name of members.keys()) if (!want.has(name)) problems.push(`${pack} carries ${name}, which is no longer a data file`);
  if (!members.has('1:books/vestibule.json')) problems.push(`${pack} does not carry writing's books (the build has none)`);
  // writing's sources newer than the pack: imported by configure, so CMake has not seen the edit
  const packTime = fs.statSync(pack).mtimeMs;
  const W = path.join(ROOT, 'writing');
  const sources = ['facts.yaml', 'rooms.md', 'works/volumes.json', 'look-texts.yaml', 'panel-texts.yaml', 'teaching.yaml']
    .map(f => path.join(W, f));
  const books = rel => {
    const d = path.join(W, 'books', rel);
    if (!fs.existsSync(d)) return;
    for (const e of fs.readdirSync(d, { withFileTypes: true })) {
      const r = rel ? rel + '/' + e.name : e.name;
      if (e.isDirectory()) books(r); else if (e.name.endsWith('.yaml')) sources.push(path.join(W, 'books', r));
    }
  };
  books('');
  const newer = sources.filter(f => fs.existsSync(f) && fs.statSync(f).mtimeMs > packTime + 1000);
  if (newer.length) problems.push(`${newer.length} writing source(s) are newer than ${pack} (e.g. ${path.relative(ROOT, newer[0])}): re-configure build/web`);
  return problems.slice(0, 12).concat(problems.length > 12 ? [`... and ${problems.length - 12} more`] : []);
}

// the engine's publish (tools/publish_project.js), compiling the scenes with OUR engine build
function publish(WEB, r) {
  const out = cp.spawnSync('node', [path.join(ROOT, 'bliss', 'tools', 'publish_project.js'), '--project', PROJECT,
                                    '--out', path.join(WEB, 'published'), '--engine', path.join(WEB, 'bliss.js')],
                           { cwd: path.join(ROOT, 'bliss'), encoding: 'utf8',
                             env: Object.assign({}, process.env, { BLISS_PROJECTS_DIR: path.join(ROOT, 'project') }) });
  if (out.status !== 0) throw new Error('publish failed: ' + (out.stderr || out.stdout || '').slice(-800));
  r.ok('published: ' + (out.stdout.trim().split('\n').pop() || '').slice(0, 140));
}

function get(url) {
  return new Promise(res => {
    const q = http.get(url, rs => { rs.resume(); res(rs.statusCode); });
    q.on('error', () => res(0));
    q.setTimeout(2000, () => { q.destroy(); res(0); });
  });
}

// a dev server of our own on a spare port (or --base / BLISS_BASE: one already running)
// STOP THE WHOLE SERVER (late-join's soak, 2026-11-30: on Windows `python` is a launcher, and kill() ended it alone, leaving
// the real python.exe serving; 26 piled up across runs): the process tree, by its own pid only
function killTree(child) {
  if (!child || child.exitCode !== null) return;
  if (process.platform === 'win32') {
    try { cp.execFileSync('taskkill', ['/PID', String(child.pid), '/T', '/F'], { stdio: 'ignore' }); } catch (e) {}
  } else child.kill();
}

async function serve(WEB) {
  const given = arg('base', process.env.BLISS_BASE || '');
  if (given) return { base: given.replace(/\/$/, ''), stop: () => {} };
  // Other sessions' servers share this range, so a random port can be taken: if the server
  // exits before it answers (a bind error), try again on another port.
  let err = '';
  for (let attempt = 0; attempt < 5; attempt++) {
    const port = 8400 + Math.floor(Math.random() * 500);
    const srv = cp.spawn('python', [path.join(ROOT, 'bliss', 'server', 'serve.py'), '--root', WEB, '--projects-dir', path.join(ROOT, 'project'),
                                    '--port', String(port), '--bind', '127.0.0.1'],
                         { cwd: path.join(ROOT, 'bliss'), stdio: ['ignore', 'ignore', 'pipe'] });
    err = '';
    srv.stderr.on('data', d => { err += d; });
    const base = `http://127.0.0.1:${port}`;
    for (let i = 0; i < 360 && srv.exitCode === null; i++) {          // up to 90 s: a loaded machine starts slowly
      if (await get(base + '/game.html') === 200) return { base, stop: () => killTree(srv) };
      await new Promise(res => setTimeout(res, 250));
    }
    killTree(srv);
    await new Promise(res => setTimeout(res, 200));                    // let stderr finish
    if (!/server_bind|address already in use|10048/i.test(err)) break;   // not a port clash: report it
  }
  throw new Error('the dev server did not come up: ' + err.slice(-400));
}

// The Short Key and its home: the key is the MMItem whose id is a-short-key-to-the-order, its home any
// MMSlot whose rule is its bay's (a lone book in a run is in order, so any slot of the run is home).
// Found by COMPONENT, never by object name (book objects and shelf slots share names).
// VOLUMES: the Short Key is cut into volumes (writing/works/volumes.json): `ids` are all of them, in series
// order, and the door opens when every one is shelved; `id` is the first (a lone book: itself).
function keyHome(writing) {
  const books = JSON.parse(fs.readFileSync(path.join(writing, 'books', 'vestibule.json'), 'utf8'));
  const vols = (books.books || []).filter(b => b.id === 'a-short-key-to-the-order' || b.book === 'a-short-key-to-the-order')
    .sort((a, b) => ((a.set || {}).index || 0) - ((b.set || {}).index || 0));
  if (!vols.length) throw new Error('no a-short-key-to-the-order in the writing data');
  const [stratum, , , form] = vols[0].call.split('·').map(s => s.trim()).concat(['']);
  const row = ['q', 'c'].includes(form) ? 'q' : 'o';
  return { id: vols[0].id, ids: vols.map(v => v.id), rule: `shelf:vestibule/${stratum.replace('h', '')}/${row}` };
}

// A PAGE, WATCHED: every console error, page error, failed request and HTTP error is a failure
// (tagged), a texture array with missing layers too; the network's in-flight peak is kept.
// opts.title: show the title and main menu (src/mm_player.cpp); by default a page skips it (the pref mm.title=skip, set
// before the page's first script: the shell hands the engine its prefs before the first scene)
// opts.lock: THE LOCK PATH RUN, STUBBED (tests/e2e_ui_pointer.js): the page opened with ?lock=1, not ?nolock=1, so the
// shell and the game ask for the pointer as they do for a player; the lock they get is LOCK_STUB's (counted, granted only
// to a page with the user's activation, as Chrome) laid over no_real_pointer_lock.js's, and the page is refused outright
// if requestPointerLock is the platform's (the user's mouse: never a real lock under a driver)
const LOCK_STUB = () => {
  let el = null;
  window.__pl = { requests: 0, exits: 0, granted: 0, refused: 0 };
  const fire = t => setTimeout(() => document.dispatchEvent(new Event(t)), 0);
  Object.defineProperty(Document.prototype, 'pointerLockElement', { configurable: true, get() { return el; } });
  Element.prototype.requestPointerLock = function () {
    window.__pl.requests++;
    const ua = navigator.userActivation;
    if (!ua || ua.isActive) { el = this; window.__pl.granted++; fire('pointerlockchange'); } else { window.__pl.refused++; fire('pointerlockerror'); }
    return Promise.resolve();
  };
  const release = () => setTimeout(() => { el = null; document.dispatchEvent(new Event('pointerlockchange')); }, 0);
  Document.prototype.exitPointerLock = function () { window.__pl.exits++; if (el) release(); };
  // a trusted Escape under a lock is the browser's first (registered before any page script): it ends the lock
  addEventListener('keydown', e => { if (e.code === 'Escape' && el) release(); }, true);
};
// BLISS_E2E_SLOW: a factor on the waits a suite sizes for a desktop GPU (default 1; CI's CPU renderer: 10)
const SLOW = Math.max(1, +process.env.BLISS_E2E_SLOW || 1);
// BLISS_E2E_QUERY: more query for every game and editor page a suite opens (CI: "gpu=webgl2", the engine's WebGL2
// renderer, ~20x faster than WebGPU on a GPU-less runner's software adapter; .github/workflows/e2e.yml)
function withQuery(url) {
  const extra = String(process.env.BLISS_E2E_QUERY || '').replace(/^[?&]+/, '');
  return extra ? url + (url.includes('?') ? '&' : '?') + extra : url;
}
async function watchedPage(browser, base, query, tag, r, opts = {}) {
  const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 } });
  if (opts.lock) await ctx.addInitScript(LOCK_STUB);
  if (opts.init) await ctx.addInitScript(opts.init);   // (a script of the test's own, before the page's first: e2e_coop_worker.js)
  if (!opts.title) await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {} });
  // (the first-visit notice over the title, src/mm_player.cpp g_title_notice: seen, so the title's keys and clicks are the title's;
  //  opts.notice keeps it, for a test of the notice itself)
  else if (!opts.notice) await ctx.addInitScript(() => { try { localStorage.setItem('bliss:persist:mm.notice.seen', '1'); } catch (e) {} });
  // the downloads' pool keeps its log (shell/bliss_downloads.js): what filled its slots, against what the network saw
  await ctx.addInitScript(() => { window.BLISS_DOWNLOAD_LOG = true; });
  const page = await ctx.newPage();
  const t = tag ? tag + ': ' : '';
  // every request the network saw: its url, kind and times; at the peak, the ones in flight
  const net = { inflight: 0, peak: 0, last: Date.now(), t0: Date.now(), open: new Map(), seen: [], peakOpen: [] };
  const netEnd = q => { const e = net.open.get(q); if (e) { e.te = Date.now() - net.t0; net.open.delete(q); } };
  page.on('pageerror', e => r.fail(t + 'page error: ' + e.message));
  page.on('console', m => {
    const s = m.text();
    if (m.type() === 'error') r.fail(t + 'console error: ' + s.slice(0, 240));
    else if (/layers failed to load/.test(s)) r.fail(t + 'texture array incomplete: ' + s.slice(0, 240));
  });
  if (opts.console) page.on('console', m => opts.console(m.text()));   // (every line, from before the page's first script)
  // OPEN AT ONCE, BY THE BROWSER'S OWN CLOCK (the DevTools protocol: requestWillBeSent .. loadingFinished / loadingFailed, each
  // with the browser's timestamp). The counts above use when each event REACHED this script, which is 31 ms (p95 82, max 371)
  // after the browser's own time: a request already finished still counted while the next one began, and a full pool of 64
  // read 66 (tools/probe_net_timing.js: of 7,245 requests, none ended after its pool slot was freed). net.browserPeak() is
  // the most open at once by the browser's timestamps, and which ones then.
  net.cdp = new Map();
  try {
    const cdp = await ctx.newCDPSession(page);
    await cdp.send('Network.enable');
    cdp.on('Network.requestWillBeSent', e => { const x = net.cdp.get(e.requestId); if (x) return;      // (a redirect: the same request)
      net.cdp.set(e.requestId, { url: e.request.url, s: e.timestamp * 1000, e: null }); });
    const end = e => { const x = net.cdp.get(e.requestId); if (x && x.e == null) x.e = e.timestamp * 1000; };
    cdp.on('Network.loadingFinished', end); cdp.on('Network.loadingFailed', end);
  } catch (e) { net.cdpError = String(e && e.message || e); }
  net.browserPeak = () => {
    const list = [...net.cdp.values()].filter(x => !/^(data|blob):/.test(x.url));
    const ev = []; for (const x of list) { ev.push([x.s, 1]); ev.push([x.e != null ? x.e : Infinity, -1]); }
    ev.sort((a, b) => a[0] - b[0] || a[1] - b[1]);                  // (an end at the same instant as a start closes first)
    let c = 0, peak = 0, at = null; for (const [t, d] of ev) { c += d; if (c > peak) { peak = c; at = t; } }
    return { peak, open: at == null ? [] : list.filter(x => x.s <= at && (x.e == null || x.e > at)).map(x => x.url), requests: list.length };
  };
  page.on('request', q => {
    net.inflight++; net.last = Date.now();
    const e = { url: q.url(), type: q.resourceType(), ts: Date.now() - net.t0, te: null };
    net.open.set(q, e); net.seen.push(e);
    if (net.inflight > net.peak) { net.peak = net.inflight; net.peakAt = e.ts; net.peakOpen = [...net.open.values()].map(x => x.url); }
  });
  page.on('requestfinished', q => { net.inflight--; net.last = Date.now(); netEnd(q); });
  const polls = require('./signal_polls.js')(page, t, r);   // (a signal poll the game gave up itself: let off, counted)
  page.on('requestfailed', q => { net.inflight--; net.last = Date.now(); netEnd(q); if (!polls(q)) r.fail(`${t}request failed: ${q.url().replace(base, '')} (${(q.failure() || {}).errorText})`); });
  page.on('response', q => { if (q.status() >= 400) r.fail(`${t}HTTP ${q.status()}: ${q.url().replace(base, '')}`); });
  page.net = net;
  page.quiet = async (ms, cap = 120000) => {
    const start = Date.now();
    while ((net.inflight > 0 || Date.now() - net.last < ms) && Date.now() - start < cap) await page.waitForTimeout(200);
  };
  // (nolock=1: no pointer lock, ever, under a driver: design ruling 2026-11-28; opts.lock: lock=1, under LOCK_STUB only)
  const q = query || '';
  // (opts.page: another page than the dev server's game.html -- an exported bundle's play page, e2e_coop_worker.js)
  await page.goto(withQuery(base + '/' + (opts.page || 'game.html') + q + (q.includes('?') ? '&' : '?') + (opts.lock ? 'lock=1' : 'nolock=1')));
  if (opts.lock) {
    const real = await page.evaluate(() => !window.__pl || /\[native code\]/.test(Element.prototype.requestPointerLock.toString()) ||
                                           /\[native code\]/.test(Document.prototype.exitPointerLock.toString()));
    if (real) {
      await ctx.close();
      throw new Error('opts.lock: requestPointerLock is the platform API here, not the stub: refusing to run (a real lock holds the real mouse)');
    }
  }
  return page;
}

// ---- the game in a page (all through the engine's exports) ----
const game = {
  // N GAME FRAMES, not N browser animation frames: the page's frame cap (the graphics settings) skips game frames while
  // the browser keeps calling requestAnimationFrame, and headless Edge calls it far faster than the cap -- so a wait of
  // N animation frames could pass with no game frame at all, and a mouse press and its release could both land between
  // two of them, unseen (e2e_novel's intermittent Resume click). The engine's own frame counter is read instead; a build
  // without it, or a loop held up (a boot hold), falls back to animation frames after a generous time
  frames: (page, n) => page.evaluate(k => new Promise(res => {
    const count = typeof Module !== 'undefined' && Module._bliss_frame_number ? () => Module._bliss_frame_number() : null;
    let i = 0;
    const start = count ? count() : 0, t0 = performance.now(), limit = 2000 + k * 100;
    const f = () => {
      ++i;
      const done = count ? (count() - start >= k || (performance.now() - t0 > limit && i >= k)) : i >= k;
      if (done) res(); else requestAnimationFrame(f);
    };
    requestAnimationFrame(f);
  }), n),
  // a UI node shown (UIF_VISIBLE, field 0) and every parent with it
  shown: (page, e) => page.evaluate(e => {
    for (let k = e; k > 0 && k !== 0xFFFFFFFF; k = Module._bliss_ui_parent ? Module._bliss_ui_parent(k) : -1) {
      if (Module._bliss_ui_get(k, 0) < 0.5) return false;
      if (!Module._bliss_ui_parent) break;
    }
    return true;
  }, e),
  // WHAT IS UP BUT CANNOT BE SEEN: every UI node that is shown, every parent with it, and says something or takes the
  // pointer, yet has no size on the screen -- or sits in a parent that has none -- or takes the pointer wholly off the
  // screen. A panel like that holds the keys while the player sees nothing, and its text and its visible flag both say it is
  // there (the live Settings freeze; a card no test noticed was missing). [] is right; call it with each menu open
  unsized: page => page.evaluate(() => {
    const M = Module, out = [], c = document.querySelector('canvas').getBoundingClientRect();
    const rect = e => [0, 1, 2, 3].map(k => M._bliss_ui_rect(e, k)), none = q => !(q[2] >= 1 && q[3] >= 1);
    const name = e => (M._bliss_object_name ? UTF8ToString(M._bliss_object_name(e)) : '') || '#' + e;
    for (let i = 0, e; (e = M._bliss_ui_at(i)) >= 0 && i < 100000; i++) {
      const p = M._bliss_ui_text(e), text = p ? UTF8ToString(p).trim() : '', takes = M._bliss_ui_get(e, 1) >= 0.5;
      if (!text && !takes) continue;
      let shown = true, hollow = -1;
      for (let k = e; k > 0 && k !== 0xFFFFFFFF && shown; k = M._bliss_ui_parent(k)) {
        if (M._bliss_ui_get(k, 0) < 0.5) shown = false;
        else if (hollow < 0 && none(rect(k))) hollow = k;
      }
      if (!shown) continue;
      const q = rect(e), off = takes && (q[0] >= c.width || q[1] >= c.height || q[0] + q[2] <= 0 || q[1] + q[3] <= 0);
      if (hollow >= 0 || off) out.push(`${name(e)}${text ? ` "${text.slice(0, 40)}"` : ''}: ` +
        (hollow >= 0 ? `${hollow === e ? 'no size' : `inside ${name(hollow)}, which has no size`} (${rect(hollow).map(v => Math.round(v)).join(' ')})` : `off the screen (${q.map(v => Math.round(v)).join(' ')})`));
    }
    return out;
  }),
  // ...as a check, for a test's reporter
  async drawn(page, r, what) {
    const bad = await game.unsized(page);
    if (!bad.length) r.ok(`${what}: everything that is up has a size on the screen`);
    else r.fail(`${what}: ${bad.length} up but not to be seen: ${bad.slice(0, 6).join('; ')}`);
  },
  // ...and OPENED ON THE SCREEN, not only in the layout: a panel can have its size, its place and its visible flag and still
  // not be drawn (inside a parent that is hidden, under something opaque). `open` opens panel `e`; the pixels inside its
  // rectangle, as a player sees them, must change: over a quarter of them by more than 24 in some channel
  async opens(page, r, what, e, open) {
    const before = await page.screenshot();
    await open();
    const q = await page.evaluate(e => { const c = document.querySelector('canvas').getBoundingClientRect();
      return [c.left + Module._bliss_ui_rect(e, 0), c.top + Module._bliss_ui_rect(e, 1), Module._bliss_ui_rect(e, 2), Module._bliss_ui_rect(e, 3)]; }, e);
    const after = await page.screenshot();
    const [share, flat] = await page.evaluate(async ([a, b, q]) => {
      const px = async s => { const i = await createImageBitmap(new Blob([Uint8Array.from(atob(s), c => c.charCodeAt(0))], { type: 'image/png' }));
        const x0 = Math.max(0, Math.floor(q[0])), y0 = Math.max(0, Math.floor(q[1])), w = Math.min(i.width, Math.ceil(q[0] + q[2])) - x0, h = Math.min(i.height, Math.ceil(q[1] + q[3])) - y0;
        if (w < 1 || h < 1) return null;
        const g = new OffscreenCanvas(i.width, i.height).getContext('2d'); g.drawImage(i, 0, 0); return g.getImageData(x0, y0, w, h).data; };
      const A = await px(a), B = await px(b);
      if (!A || !B) return [0, [0, 0]];
      const oneColour = d => {                                   // the share within 8 of the commonest colour
        const seen = new Map(); let best = 0, top = 0;
        for (let i = 0; i < d.length; i += 4) { const k = d[i] << 16 | d[i + 1] << 8 | d[i + 2], c = (seen.get(k) || 0) + 1; seen.set(k, c); if (c > top) { top = c; best = k; } }
        let n = 0;
        for (let i = 0; i < d.length; i += 4) if (Math.abs(d[i] - (best >> 16)) <= 8 && Math.abs(d[i + 1] - (best >> 8 & 255)) <= 8 && Math.abs(d[i + 2] - (best & 255)) <= 8) n++;
        return n / (d.length / 4);
      };
      let n = 0;
      for (let i = 0; i < A.length; i += 4) if (Math.max(Math.abs(A[i] - B[i]), Math.abs(A[i + 1] - B[i + 1]), Math.abs(A[i + 2] - B[i + 2])) > 24) n++;
      return [n / (A.length / 4), [oneColour(A), oneColour(B)]];
    }, [before.toString('base64'), after.toString('base64'), q]);
    if (share > 0.25) r.ok(`${what}: it is on the screen (${Math.round(share * 100)} % of its place changed as it opened)`);
    // (off WebGPU the room behind is dull and already dimmed: a dark panel over the dark pause card changes most pixels by
    //  less than 24. There its place must have become a panel: most of it one flat colour, as it was not before. Measured:
    //  a drawn panel 87-94 %, the room 1-40 %)
    else if (flat[1] >= 0.7 && flat[0] < 0.7 && await page.evaluate(() => GL.backend !== 'webgpu'))
      r.ok(`${what}: it is on the screen (${Math.round(flat[0] * 100)} -> ${Math.round(flat[1] * 100)} % of its place one flat colour as it opened)`);
    else r.fail(`${what}: opened, and not to be seen: ${Math.round(share * 100)} % of its place on the screen changed (${q.map(v => Math.round(v)).join(' ')})`);
  },
  // (THE UI BAND TOO, bliss 90f1abf: a scene whose HUD is marked ui="1" keeps it in [ui_base, ui_high), past high_index --
  //  mm_debug_ui_base / mm_debug_ui_high; every scan of names or HUD texts walks both ranges)
  hud: page => page.evaluate(() => {
    const out = [];
    const ends = [[0, Module._bliss_high_index ? Module._bliss_high_index() : 40000]].concat(Module._mm_debug_ui_high ? [[Module._mm_debug_ui_base(), Module._mm_debug_ui_high() - 1]] : []);
    // (the text in play's own nodes are skipped: they hold its words in pieces, and keep them when hidden; its lines come whole below)
    const play = Module._mm_debug_play_canvas ? Module._mm_debug_play_canvas() : -1;
    const inPlay = e => { for (let k = e, up = 0; play >= 0 && k >= 0 && k !== 0xFFFFFFFF && up < 4; k = Module._bliss_ui_parent(k), up++) if (k === play) return true; return false; };
    for (const [a, b] of ends) for (let e = a; e <= b; e++) {
      const p = Module._bliss_ui_text(e);
      if (p && !inPlay(e)) { const s = UTF8ToString(p); if (s) out.push(s); }
    }
    // (the text in play stands in pieces, a key on its cap: its lines as the game said them)
    if (Module._mm_debug_play_text) out.push(...UTF8ToString(Module._mm_debug_play_text()).split('\n').filter(s => s));
    return out;
  }),
  // WHAT IS PAINTED, not what the layout says: the share (0..1) of a screen rectangle's pixels, as a player sees them, within
  // `tol` of a colour. A panel can have its size, its place and its visible flag and still not be drawn
  painted: async (page, [x, y, width, height], rgb, tol = 16) => {
    const png = (await page.screenshot({ clip: { x, y, width, height } })).toString('base64');
    return page.evaluate(async ([png, rgb, tol]) => {
      const img = await createImageBitmap(new Blob([Uint8Array.from(atob(png), c => c.charCodeAt(0))], { type: 'image/png' }));
      const g = new OffscreenCanvas(img.width, img.height).getContext('2d');
      g.drawImage(img, 0, 0);
      const d = g.getImageData(0, 0, img.width, img.height).data;
      let n = 0;
      for (let i = 0; i < d.length; i += 4) if (Math.abs(d[i] - rgb[0]) <= tol && Math.abs(d[i + 1] - rgb[1]) <= tol && Math.abs(d[i + 2] - rgb[2]) <= tol) n++;
      return n / (d.length / 4);
    }, [png, rgb, tol]);
  },
  async waitHud(page, re, secs) {
    let lines = [];
    for (let i = 0; i < secs * 4 && !lines.some(s => re.test(s)); i++) { await page.waitForTimeout(250); lines = await game.hud(page); }
    return lines.find(s => re.test(s)) || null;
  },
  // the first entity of each name (or every active one with `active`)
  ids: (page, names) => page.evaluate(names => {
    const out = {};
    const ends = [[0, Module._bliss_high_index ? Module._bliss_high_index() : 40000]].concat(Module._mm_debug_ui_high ? [[Module._mm_debug_ui_base(), Module._mm_debug_ui_high() - 1]] : []);
    for (const [a, b] of ends) for (let e = a; e <= b; e++) {
      const n = UTF8ToString(Module._bliss_object_name(e));
      if (names.includes(n) && out[n] === undefined) out[n] = e;
    }
    // THE ROOM IS ITS OWN GROUP (MMRoom on the room's group, no "Room: <title>" marker): "Room: <title>" names the group of that title
    // with an MMRoom (game.where gives its box's middle)
    const c = typeof COMPID !== 'undefined' ? COMPID.MMRoom : null;
    for (const want of names) {
      if (out[want] !== undefined || !want.startsWith('Room: ') || !c) continue;
      for (let i = 0, k = Module._bliss_comp_count(c[0]); i < k; i++) {
        const e = Module._bliss_comp_instance_entity(c[0], i);
        if (UTF8ToString(Module._bliss_object_name(e)) === want.slice(6)) { out[want] = e; break; }
      }
    }
    return out;
  }, names),
  // the first entity whose component `type` has string field 0 equal to `value` (an MMItem's id, an
  // MMSlot's rule), or -1
  // (the shell's COMPID map gives a type's id: a JS string passed straight to an exported C function
  // does not marshal)
  // every instance whose first field is `value`, in instance (authoring) order: a run's slots, in order
  allByField0: (page, type, value) => page.evaluate(([type, value]) => {
    const c = typeof COMPID !== 'undefined' ? COMPID[type] : null;
    if (!c) return [];
    const t = c[0], out = [];
    for (let i = 0, n = Module._bliss_comp_count(t); i < n; i++) {
      const e = Module._bliss_comp_instance_entity(t, i);
      if (UTF8ToString(Module._bliss_table_str(Module._bliss_comp_get(t, e, 0))) === value) out.push(e);
    }
    return out;
  }, [type, value]),
  // THE SHORT KEY SHELVED: each of its volumes taken and set in the next slot of its run
  shelveKey: async (page, pl, home, centre) => {
    const slots = await game.allByField0(page, 'MMSlot', home.rule);
    for (let k = 0; k < home.ids.length; k++) {
      const v = await game.byField0(page, 'MMItem', home.ids[k]);
      await game.standBy(page, pl, v, centre);
      await game.cmd(page, OP.GRAB, pl, v);
      await game.frames(page, 20);
      await game.standBy(page, pl, slots[k], centre);
      await game.frames(page, 20);                              // the hold follows the keeper
      await game.cmd(page, OP.PLACE, pl, slots[k]);
      await game.frames(page, 20);
    }
  },
  byField0: (page, type, value) => page.evaluate(([type, value]) => {
    const c = typeof COMPID !== 'undefined' ? COMPID[type] : null;
    if (!c) return -1;
    const t = c[0];
    for (let i = 0, n = Module._bliss_comp_count(t); i < n; i++) {
      const e = Module._bliss_comp_instance_entity(t, i);
      if (UTF8ToString(Module._bliss_table_str(Module._bliss_comp_get(t, e, 0))) === value) return e;
    }
    return -1;
  }, [type, value]),
  activeNamed: (page, name) => page.evaluate(name => {
    const out = [];
    const ends = [[0, Module._bliss_high_index ? Module._bliss_high_index() : 40000]].concat(Module._mm_debug_ui_high ? [[Module._mm_debug_ui_base(), Module._mm_debug_ui_high() - 1]] : []);
    for (const [a, b] of ends) for (let e = a; e <= b; e++)
      if (UTF8ToString(Module._bliss_object_name(e)) === name && Module._bliss_object_active(e)) out.push(e);
    return out;
  }, name),
  where: (page, e) => page.evaluate(e => {
    // (a room: its box's middle, authored on its group -- MMRoom centred, centre_x..z -- or, in a scene from before, its marker's place)
    const c = typeof COMPID !== 'undefined' ? COMPID.MMRoom : null;
    if (c && c[1].centred !== undefined && Module._bliss_comp_has(c[0], e) && Module._bliss_comp_get(c[0], e, c[1].centred) > 0)
      return ['centre_x', 'centre_y', 'centre_z'].map(k => Module._bliss_comp_get(c[0], e, c[1][k]) / 1000);
    const H = typeof HEAPF32 !== 'undefined' ? HEAPF32 : Module.HEAPF32;
    const v = H.subarray(Module._bliss_entity_view() / 4 + e * 10);
    return [v[0], v[1], v[2]];
  }, e),
  cmd: (page, op, body, a = 0, b = 0, c = 0) => page.evaluate(([op, body, a, b, c]) => Module._bliss_cmd_game(op, body, a, b, c, 0), [op, body, a, b, c]),
  // stand `body` a step from entity `e`, toward `centre`, on e's floor (OP_GOTO: in the tick)
  async standBy(page, body, e, centre) {
    const p = await game.where(page, e);
    let dx = centre[0] - p[0], dz = centre[2] - p[2];
    const l = Math.hypot(dx, dz) || 1; dx /= l; dz /= l;
    const y = p[1] > 2.6 ? 3 * Math.floor((p[1] + 0.4) / 3) : 0;
    await game.cmd(page, OP.GOTO, body, Math.round((p[0] + dx * 0.9) * 1000), Math.round(y * 1000), Math.round((p[2] + dz * 0.9) * 1000));
    await game.frames(page, 8);
  },
  // WHAT THE PLAYER SEES: the page's own screenshot decoded in the page; the frame's mean luminance
  // (0-255, Rec. 709) and the brightest pixel in the HUD's ledger line (top left: is it readable?)
  async frameStats(page) {
    const png = (await page.screenshot()).toString('base64');
    return page.evaluate(async b64 => {
      const img = new Image();
      img.src = 'data:image/png;base64,' + b64;
      await img.decode();
      const c = document.createElement('canvas');
      c.width = img.width; c.height = img.height;
      const g = c.getContext('2d');
      g.drawImage(img, 0, 0);
      const px = g.getImageData(0, 0, c.width, c.height).data;
      const lum = i => 0.2126 * px[i] + 0.7152 * px[i + 1] + 0.0722 * px[i + 2];
      let sum = 0, hud = 0;
      for (let i = 0; i < px.length; i += 4) sum += lum(i);
      // the HUD readable: its brightest pixel where the almanac's clock stands (the director's HUD: top right; the old ledger
      // line, top left, is gone)
      for (let y = Math.round(c.height * 0.04); y < Math.round(c.height * 0.12); y++)
        for (let x = c.width - 420; x < c.width - 10; x++) hud = Math.max(hud, lum((y * c.width + x) * 4));
      return { mean: +(sum / (px.length / 4)).toFixed(1), hud: Math.round(hud) };
    }, png);
  },
  // EACH KEY IS THE GAME'S AGAIN once a menu is closed (a menu's own E once took Grab's): E picks up a book lying near, Q casts, R turns what
  // is held and G sets it down. The keeper's hands must be empty. `spell`: one to know, so that Q has something to cast
  playKeys: async (page, r, body, what, spell = 'kindle') => {
    const hands = () => page.evaluate(() => UTF8ToString(Module._mm_debug_hands_text())), held = async () => { const m = /held (-?\d+)/.exec(await hands()); return m ? +m[1] : -9; };
    const fnv = s => { let h = 0x811c9dc5; for (const b of Buffer.from(s, 'utf8')) { h ^= b; h = Math.imul(h, 0x01000193) >>> 0; } return h | 0; };
    const say = (ok, t) => (ok ? r.ok : r.fail)(`${what}: ${t}`);
    await game.cmd(page, 109, body, 3, fnv(spell)); await game.frames(page, 40);      // (OP_CARRY 3: a working known)
    // (a LEARNED CARD holds the keys while it is up -- mm_settings.cpp: "You remember: Mark Shelf" waits for every menu to close,
    //  then comes up over play; a test that learned it under a menu met it here, and Q, G and the pad went to it: #341)
    const cardUp = () => page.evaluate(() => { const M = Module;
      for (let i = 0, e; (e = M._bliss_ui_at(i)) >= 0 && i < 100000; i++) { const p = M._bliss_ui_text(e); if (!p || !/^Continue \(click or Enter\)$/.test(UTF8ToString(p).replace(/<[^>]*>/g, '').trim())) continue;
        let v = true; for (let k = e; k > 0 && k !== 0xFFFFFFFF && v; k = M._bliss_ui_parent(k)) if (M._bliss_ui_get(k, 0) < 0.5) v = false;
        if (v) return true; } return false; });
    const cardsAway = async () => { for (let k = 0; k < 6 && await cardUp(); k++) { await page.keyboard.press('Enter'); await game.frames(page, 8); } };
    await game.frames(page, 8); await cardsAway();
    for (const id of ['loop-diary-of-a-june-snow.v1', 'register-of-keepers-eighth', 'register-of-keepers-ninth', 'register-of-keepers-tenth']) {
      const e = await game.byField0(page, 'MMItem', id); if (!(e >= 0)) continue;
      const q = await game.where(page, e);
      await game.standBy(page, body, e, [q[0] + 1, 0, q[2]]); await game.frames(page, 20);
      const m = await game.where(page, body), dx = q[0] - m[0], dy = q[1] - (m[1] + 1.6), dz = q[2] - m[2];
      await page.evaluate(([y, p]) => Module._mm_debug_look(y, p), [Math.round(Math.atan2(dx, dz) * 1000), Math.round(Math.atan2(-dy, Math.hypot(dx, dz)) * 1000)]); await game.frames(page, 20);
      await page.keyboard.press('KeyE'); await game.frames(page, 50);
      if (await held() >= 0) break;
    }
    say(await held() >= 0, 'closed, E picks a book up');
    await game.frames(page, 8); await cardsAway();                  // (a card that came up as the book was taken)
    const book = await held();
    await page.keyboard.press('KeyR'); await game.frames(page, 20); say(await held() === book, 'R leaves it in the hands');
    let cast = false;
    await page.keyboard.press('KeyQ'); for (let k = 0; k < 40 && !cast; k += 2) { cast = /one-shot cast/.test(await hands()); await game.frames(page, 2); }
    // (not cast: what held the key -- the hands, and every drawn word -- in the failure's own line)
    const why = async () => cast ? '' : ` (hands: ${await hands()}; drawn: ${JSON.stringify((await page.evaluate(() => { const M = Module, o = [];
      for (let i = 0, e; (e = M._bliss_ui_at(i)) >= 0 && i < 100000; i++) { const p = M._bliss_ui_text(e); if (!p) continue;
        let v = true; for (let k = e; k > 0 && k !== 0xFFFFFFFF && v; k = M._bliss_ui_parent(k)) if (M._bliss_ui_get(k, 0) < 0.5) v = false;
        if (v) o.push(UTF8ToString(p).replace(/<[^>]*>/g, '').trim()); } return o; })).filter(s => s).slice(0, 40))})`;
    say(cast, 'Q casts' + await why()); await game.frames(page, 60);
    await page.keyboard.press('KeyG'); await game.frames(page, 40); say(await held() < 0, 'G sets it down');
  },
  regionAwake: (page, root) => page.evaluate(e => Module._bliss_region_awake(Module._bliss_region_of(e)) === 1, root),
  // the covers of a room: its octavo cover array (one material, a layer per book), loaded
  async covers(page, room, timeout, r, tag) {
    const t = tag ? tag + ': ' : '';
    const backend = await page.evaluate(() => (typeof GL !== 'undefined' && GL.backend) || 'none');
    if (backend !== 'webgpu') { console.log(`  skip ${t}covers of ${room}: no WebGPU here (the advanced model is WebGPU-side)`); return; }
    // VOLUMES: a room whose books are in art's bindings draws them from its atlas (bind_<room>), else the cover array
    const mats = ['bind_' + room, 'SM_Book_Octavo_covers_' + room];
    try {
      const mat = await (await page.waitForFunction(ms => {
        for (const m of ms) { const x = BlissWebGPU.material(m); if (x && x.baseLayers > 0) return m; }
        return null;
      }, mats, { timeout })).jsonValue();
      r.ok(`${t}${room}'s covers are loaded (${await page.evaluate(m => BlissWebGPU.material(m).baseLayers, mat)} layers in ${mat})`);
    } catch (e) {
      r.fail(`${t}${room}'s covers did not load within ${timeout / 1000} s (${mats.join(' or ')})`);
    }
  },
};

module.exports = { ROOT, PROJECT, SLICE_ROOMS, OP, arg, flag, reporter, edge, launch, checkWriting, checkPack, readPack, publish, serve, keyHome, SLOW, withQuery, watchedPage, game };
