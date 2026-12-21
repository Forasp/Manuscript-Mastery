// EVERY ROOM, SEEN AND EDITED IN THE EDITOR (design ruling, 2026-12-08: every merge gate; fp-memory). Headless Edge only
// (BLISS_CHROMIUM), the pointer-lock stub (tests/lib/no_real_pointer_lock.js) and ?nolock=1, a dev server of our
// own on 127.0.0.1. Built to run in a gate: one open, no reload per room, about 5 min for all rooms.
//
//   1. the bliss editor (editor.html?project=ManuscriptMastery) opens the project and its default scene;
//   2. the scene's rooms (each room's group with MMRoom; a scene from before: a "Room: <name>" marker), BY ID, against the game's room catalogue:
//      writing's rooms (<web>/../generated/writing_data/rooms.json) and the authored ones in
//      <project>/data/rooms/*.json, test rooms ("test": true, the graybox's three, which live in graybox.bscene)
//      left out. FAIL for a catalogue room the scene lacks and for a scene room no catalogue names;
//   3. EDIT, every room in one pass with no frame waits: one of its objects selected, moved (one object.set
//      through the op protocol), checked changed, Ctrl+Z, checked restored; one numeric inspector field typed,
//      checked in the engine, Ctrl+Z, checked restored;
//   4. SEE, every room: the camera framed inside it, --frames frames (default 2; the lead, 2026-12-11), a screenshot to
//      <shots>/<room>.png; FAIL when its root (MMRoom.root) is missing, holds no visible mesh, or the view is
//      blank or near-uniform;
//   5. (unless --no-save) the scene saved under a temporary name and loaded back, the object count, the room
//      roots and the UI-band count compared. The save lands in a TEMPORARY PROJECT, never the real one: the
//      server's only project entry (BLISS_PROJECTS_DIR, via --projects-dir) is a temp folder holding a copy of
//      project.json and of scenes/, every other folder of the project junctioned in (the editor writes only
//      scenes/). The real project's scenes/ is checked untouched; the temp project is removed (junctions
//      unlinked first, and nothing removed if one will not unlink). KNOWN FAILURE until fp-engine's
//      mm/scene-ui-band (gap 1) lands: the UI-band count, reported as such. Every other folder of the real project
//      (the junctioned ones: assets/, data/, export/, sprites/) is snapshotted file by file (size, mtime) before
//      and after; any change FAILS the run;
//   6. (unless --no-graybox) graybox.bscene opened in the same editor: its three test rooms (gb.hall, gb.annex,
//      gb.vault) present, one object moved and Ctrl+Z restored.
//
// Every failed request is reported once per method + path + status with its count, the phase, the first URL and
// the server's reply; on any, the spawned server's error lines follow. Timings per phase are printed.
//
// The editor's server projects need an account. With --bliss DIR (an engine with mm/default-admin 8c041b3) the
// server is that checkout's serve.py on a FRESH user store (DIR/server/users.json must not exist: the test refuses
// to touch one it did not make), which bootstraps the documented default admin; that checkout's tests/lib/login.js
// logs in with it (BLISS_TEST_USER / BLISS_TEST_PASS must be unset), and the store the run made is removed at the
// end. No --reset-admin, no existing store touched. Without --bliss: this checkout's server and login.js.
//
//   node tests/e2e_editor_rooms.js [--web DIR] [--project DIR] [--bliss DIR] [--rooms a,b] [--no-save]
//                                  [--shots DIR] [--frames N] [--no-graybox]
// --web: the web build (default build/web/bliss). --project: the project to copy (default project/ of this
// checkout; a gate passes its own). Exit 0 when every check passes; 1 otherwise.
'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const zlib = require('zlib');
const L = require('./lib/e2e_game.js');

const ROOT = L.ROOT;
const WEB = path.resolve(L.arg('web', path.join(ROOT, 'build', 'web', 'bliss')));
const PROJ_SRC = path.resolve(L.arg('project', path.join(ROOT, 'project')));
const SHOTS = path.resolve(L.arg('shots', path.join(ROOT, 'build', 'review-shots', 'editor-rooms')));
const ONLY = (L.arg('rooms', '') || '').split(',').map(s => s.trim().toLowerCase()).filter(Boolean);
const FRAMES = Math.max(1, +L.arg('frames', '2') || 2);
const SAVE = !L.flag('no-save');
const BLISS = path.resolve(L.arg('bliss', path.join(ROOT, 'bliss')));
const FRESH = !!L.arg('bliss', '');                     // a fresh, temporary user store in that checkout
const TMP_SCENE = 'e2e_editor_rooms_tmp';                 // saved as e2e_editor_rooms_tmp.bscene in the temp project

// ---- a PNG, decoded (8-bit RGB / RGBA, as Playwright writes them): luminance spread and the commonest colour
function pngStats(buf) {
  if (buf.readUInt32BE(0) !== 0x89504e47) throw new Error('not a PNG');
  let i = 8, w = 0, h = 0, ct = 0, bd = 0; const idat = [];
  while (i < buf.length) {
    const len = buf.readUInt32BE(i), type = buf.toString('ascii', i + 4, i + 8), d = buf.subarray(i + 8, i + 8 + len);
    if (type === 'IHDR') { w = d.readUInt32BE(0); h = d.readUInt32BE(4); bd = d[8]; ct = d[9]; }
    else if (type === 'IDAT') idat.push(d);
    else if (type === 'IEND') break;
    i += 12 + len;
  }
  if (bd !== 8 || (ct !== 2 && ct !== 6)) throw new Error(`PNG bit depth ${bd} colour type ${ct} not handled`);
  const bpp = ct === 6 ? 4 : 3, stride = w * bpp, raw = zlib.inflateSync(Buffer.concat(idat));
  const px = Buffer.alloc(h * stride);
  for (let y = 0; y < h; y++) {
    const f = raw[y * (stride + 1)], src = raw.subarray(y * (stride + 1) + 1, (y + 1) * (stride + 1)), o = y * stride;
    for (let x = 0; x < stride; x++) {
      const a = x >= bpp ? px[o + x - bpp] : 0, b = y ? px[o - stride + x] : 0, c = x >= bpp && y ? px[o - stride + x - bpp] : 0;
      let v = src[x];
      if (f === 1) v += a; else if (f === 2) v += b; else if (f === 3) v += (a + b) >> 1;
      else if (f === 4) { const p = a + b - c, pa = Math.abs(p - a), pb = Math.abs(p - b), pc = Math.abs(p - c); v += pa <= pb && pa <= pc ? a : pb <= pc ? b : c; }
      px[o + x] = v & 255;
    }
  }
  let n = 0, s = 0, s2 = 0; const hist = new Map();
  for (let y = 0; y < h; y += 2) for (let x = 0; x < w; x += 2) {
    const o = y * stride + x * bpp, l = 0.2126 * px[o] + 0.7152 * px[o + 1] + 0.0722 * px[o + 2];
    n++; s += l; s2 += l * l;
    const k = (px[o] >> 3) << 10 | (px[o + 1] >> 3) << 5 | (px[o + 2] >> 3);
    hist.set(k, (hist.get(k) || 0) + 1);
  }
  const mean = s / n, sd = Math.sqrt(Math.max(0, s2 / n - mean * mean));
  return { w, h, mean, sd, top: Math.max(...hist.values()) / n, colours: hist.size };
}

// ---- the game's room catalogue: writing's rooms and the authored ones, test rooms left out
function catalogue(web, proj) {
  const ids = new Map();                                  // id -> where it comes from
  const wr = path.join(web, '..', 'generated', 'writing_data', 'rooms.json');
  if (!fs.existsSync(wr)) throw new Error(`no room catalogue: ${wr} (the web build's writing data)`);
  for (const r of JSON.parse(fs.readFileSync(wr, 'utf8')).rooms || []) if (r && r.id && !r.test) ids.set(r.id, 'writing');
  const dd = path.join(proj, 'data', 'rooms');
  if (fs.existsSync(dd)) for (const f of fs.readdirSync(dd).filter(f => f.endsWith('.json')).sort()) {
    let j; try { j = JSON.parse(fs.readFileSync(path.join(dd, f), 'utf8')); } catch (e) { throw new Error(`data/rooms/${f}: ${e.message}`); }
    for (const r of j.rooms || []) if (r && r.id && !r.test && !ids.has(r.id)) ids.set(r.id, 'data/rooms/' + f);
  }
  return ids;
}

// ---- a temporary project: project.json and scenes/ copied, every other folder junctioned in. It lives in
// <os tmp>/mm-edrooms-XXXXXX/project, with owner.pid beside it naming the run that made it.
const TMP_PREFIX = 'mm-edrooms-';

// every link (junction or symlink) under a folder, found with lstat and never followed
function linksUnder(dir) {
  const out = [];
  const walk = d => {
    let es; try { es = fs.readdirSync(d); } catch (e) { return; }
    for (const n of es) {
      const q = path.join(d, n); let st; try { st = fs.lstatSync(q); } catch (e) { continue; }
      if (st.isSymbolicLink()) out.push(q); else if (st.isDirectory()) walk(q);
    }
  };
  walk(dir);
  return out;
}

// the one way a temp project is removed (this run's, or a stale one's): every link under it unlinked by itself
// first, then the folder searched again, and the recursive remove ONLY when no link is left anywhere under it.
// Returns null when removed, or why it was kept.
function removeTempBase(base) {
  if (!path.basename(base).startsWith(TMP_PREFIX) || path.dirname(path.resolve(base)) !== path.resolve(os.tmpdir()))
    return `not a temp project of this test, left alone: ${base}`;
  if (!fs.existsSync(base)) return null;
  for (const l of linksUnder(base)) { try { fs.unlinkSync(l); } catch (e) { try { fs.rmdirSync(l); } catch (e2) {} } }
  const left = linksUnder(base);
  if (left.length) return `temp project kept (${left.length} link(s) would not unlink, e.g. ${left[0]}): ${base}`;
  fs.rmSync(base, { recursive: true, force: true });
  return null;
}

// at startup: temp projects left by runs that crashed or were killed (their owner.pid no longer running)
function sweepStale(report) {
  let es; try { es = fs.readdirSync(os.tmpdir()); } catch (e) { return; }
  for (const n of es.filter(n => n.startsWith(TMP_PREFIX))) {
    const base = path.join(os.tmpdir(), n);
    let pid = 0; try { pid = +fs.readFileSync(path.join(base, 'owner.pid'), 'utf8') || 0; } catch (e) {}
    if (pid && pid !== process.pid) { try { process.kill(pid, 0); continue; } catch (e) { /* not running: stale */ } }
    const why = removeTempBase(base);
    report(why ? `stale temp project: ${why}` : `stale temp project from an earlier run removed: ${base}`, !!why);
  }
}

function tempProject(src) {
  if (!fs.existsSync(path.join(src, 'project.json'))) throw new Error(`${src} holds no project.json`);
  const base = fs.mkdtempSync(path.join(os.tmpdir(), TMP_PREFIX));
  fs.writeFileSync(path.join(base, 'owner.pid'), String(process.pid));
  const dir = path.join(base, 'project');
  try {
    fs.mkdirSync(dir);
    for (const ent of fs.readdirSync(src, { withFileTypes: true })) {
      const s = path.join(src, ent.name), d = path.join(dir, ent.name);
      if (ent.name === 'scenes' && ent.isDirectory()) {
        fs.mkdirSync(d);
        for (const f of fs.readdirSync(s, { withFileTypes: true })) if (f.isFile()) fs.copyFileSync(path.join(s, f.name), path.join(d, f.name));
      } else if (ent.name === 'assets' && ent.isDirectory()) {
        // assets/ a real folder of junctions, but fonts/ COPIED: the server serves a project font only when its
        // realpath stays inside the project (serve.py ▸ /api/project_font), and a junction's realpath is the real one
        fs.mkdirSync(d);
        for (const a of fs.readdirSync(s, { withFileTypes: true })) {
          const sa = path.join(s, a.name), da = path.join(d, a.name);
          if (a.isDirectory() && a.name === 'fonts') fs.cpSync(sa, da, { recursive: true });
          else if (a.isDirectory()) fs.symlinkSync(sa, da, 'junction');
          else if (a.isFile()) fs.copyFileSync(sa, da);
        }
      } else if (ent.isDirectory()) fs.symlinkSync(s, d, 'junction');
      else if (ent.isFile()) fs.copyFileSync(s, d);
    }
  } catch (e) { const why = removeTempBase(base); throw new Error(`temp project: ${e.message}${why ? '; ' + why : ''}`); }
  return { dir, base };
}

// every file under a folder (links not followed): path, size, mtime. The real project's junctioned folders are
// snapshotted before and after the run; any difference FAILS it
function snapshot(dir) {
  const out = [];
  const walk = d => { for (const e of fs.readdirSync(d, { withFileTypes: true })) {
    const p = path.join(d, e.name);
    if (e.isSymbolicLink()) out.push(p + ':link');
    else if (e.isDirectory()) walk(p);
    else { const st = fs.lstatSync(p); out.push(`${p}:${st.size}:${st.mtimeMs}`); } } };
  walk(dir);
  return out.sort();
}

// a dev server of our own from a given bliss checkout, on 127.0.0.1 only, the temp project its ONLY project entry
async function serveFrom(blissDir, web, projDir) {
  const cp = require('child_process'), http = require('http');
  const get = url => new Promise(res => { const q = http.get(url, rs => { rs.resume(); res(rs.statusCode); }); q.on('error', () => res(0)); q.setTimeout(2000, () => { q.destroy(); res(0); }); });
  const kill = c => { if (!c || c.exitCode !== null) return; if (process.platform === 'win32') { try { cp.execFileSync('taskkill', ['/PID', String(c.pid), '/T', '/F'], { stdio: 'ignore' }); } catch (e) {} } else c.kill(); };
  const env = { ...process.env }; delete env.BLISS_PROJECTS_DIR;        // nothing else resolves the project's name
  let err = '';
  for (let attempt = 0; attempt < 5; attempt++) {
    const port = 8400 + Math.floor(Math.random() * 500);
    const srv = cp.spawn('python', [path.join(blissDir, 'server', 'serve.py'), '--root', web, '--projects-dir', projDir,
                                    '--port', String(port), '--bind', '127.0.0.1'], { cwd: blissDir, env, stdio: ['ignore', 'ignore', 'pipe'] });
    err = ''; srv.stderr.on('data', d => { err += d; if (err.length > 4e6) err = err.slice(-2e6); });
    const base = `http://127.0.0.1:${port}`;
    for (let i = 0; i < 360 && srv.exitCode === null; i++) {
      if (await get(base + '/editor.html') === 200) return { base, stop: () => kill(srv), log: () => err };
      await new Promise(res => setTimeout(res, 250));
    }
    kill(srv);
    await new Promise(res => setTimeout(res, 200));
    if (!/server_bind|address already in use|10048/i.test(err)) break;
  }
  throw new Error('the dev server did not come up: ' + err.slice(-400));
}

(async () => {
  const r = L.reporter();
  const known = [];
  const T0 = Date.now(), times = [];
  const lap = (() => { let t = Date.now(); return name => { const n = Date.now(); times.push(`${name} ${((n - t) / 1000).toFixed(1)} s`); t = n; }; })();
  if (!fs.existsSync(path.join(WEB, 'editor.html'))) { console.error(`FAIL: no web build (${WEB}\\editor.html)`); process.exit(1); }
  fs.mkdirSync(SHOTS, { recursive: true });
  const EDGE = L.edge();
  const store = path.join(BLISS, 'server', 'users.json');
  if (FRESH) {
    if (process.env.BLISS_TEST_USER || process.env.BLISS_TEST_PASS) { console.error("FAIL: --bliss uses the fresh store's default admin: unset BLISS_TEST_USER / BLISS_TEST_PASS"); process.exit(1); }
    if (fs.existsSync(store)) { console.error(`FAIL: ${store} exists: --bliss needs a checkout with no user store (an existing one is never touched)`); process.exit(1); }
  }
  const CAT = catalogue(WEB, PROJ_SRC);
  const realScenes = path.join(PROJ_SRC, 'scenes');
  const listScenes = () => fs.readdirSync(realScenes).map(f => { const st = fs.statSync(path.join(realScenes, f)); return `${f}:${st.size}:${st.mtimeMs}`; }).sort().join('|');
  const scenesBefore = listScenes();
  const guarded = fs.readdirSync(PROJ_SRC, { withFileTypes: true }).filter(e => e.isDirectory() && e.name !== 'scenes').map(e => path.join(PROJ_SRC, e.name));
  const snapBefore = new Map(guarded.map(d => [d, snapshot(d)]));
  let srv = null, browser = null, phase = 'login';
  sweepStale((m, bad) => (bad ? r.fail : r.ok)(m));
  let tp = null, tmpFile = null;                         // made inside the try, after the handlers are in place
  // cleanup on EVERY path: the finally below, an uncaught error (exit), Ctrl+C and kill signals. A hard kill
  // (taskkill /F) runs none of these: the next run's sweepStale removes what it left, the same way
  let cleanedWhy;                                         // undefined until cleaned; then null or why kept
  const cleanupTemp = () => {
    if (cleanedWhy !== undefined) return cleanedWhy;
    try { if (srv) srv.stop(); } catch (e) {}
    cleanedWhy = tp ? removeTempBase(tp.base) : null;
    return cleanedWhy;
  };
  process.on('exit', () => { const why = cleanupTemp(); if (why) console.log('  FAIL ' + why); });
  for (const sig of ['SIGINT', 'SIGTERM', 'SIGBREAK', 'SIGHUP'])
    process.on(sig, () => { const why = cleanupTemp(); console.log(`  FAIL interrupted (${sig})` + (why ? '; ' + why : '; temp project removed')); process.exit(1); });
  const bad = new Map(), spriteOk = new Set();
  // THE EDITOR'S SPRITES: it reads a project's sprites from <web root>/projects/<name>/sprites (editor.html ▸
  // spriteProjectSrc), which a per-project publish stages; the game's web build has none. Staged here from the
  // project's sprites/ when missing (as the game's e2es publish into <web>/published), and removed at the end.
  const spriteStage = path.join(WEB, 'projects', L.PROJECT, 'sprites');
  let staged = null;
  // an engine whose server has /api/psprites (bliss 148e8d1) serves them itself: then nothing is staged, so the
  // editor's own fallback is what the run exercises
  const serverSprites = (() => { try { return fs.readFileSync(path.join(BLISS, 'server', 'serve.py'), 'utf8').includes('/api/psprites/'); } catch (e) { return false; } })();
  if (!serverSprites && !fs.existsSync(spriteStage) && fs.existsSync(path.join(PROJ_SRC, 'sprites'))) {
    // the highest folder this run makes: only what it made is removed
    let top = spriteStage;
    while (!fs.existsSync(path.dirname(top)) && path.dirname(top) !== WEB) top = path.dirname(top);
    fs.mkdirSync(spriteStage, { recursive: true });
    for (const f of fs.readdirSync(path.join(PROJ_SRC, 'sprites'), { withFileTypes: true }))
      if (f.isFile()) fs.copyFileSync(path.join(PROJ_SRC, 'sprites', f.name), path.join(spriteStage, f.name));
    staged = top;
  }
  try {
    if (staged) r.ok(`the project's sprites staged for the editor in ${spriteStage} (removed at the end)`);
    tp = tempProject(PROJ_SRC);
    tmpFile = path.join(tp.dir, 'scenes', TMP_SCENE + '.bscene');
    lap('setup (temp project)');
    srv = await serveFrom(BLISS, WEB, tp.dir);
    browser = await L.launch(EDGE);
    const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 } });
    const { login } = require(path.join(BLISS, 'tests', 'lib', 'login.js'));
    await login(ctx.request, srv.base);
    r.ok(FRESH ? "logged in as the fresh store's documented default admin" : 'logged in to the dev server (the e2e harness account)');
    r.ok(`the server's only project: a temporary copy of ${PROJ_SRC} (${tp.dir})`);
    const page = await ctx.newPage();
    page.on('pageerror', e => r.fail('page error: ' + e.message));
    // a failed request is reported once per method + path + status (at the end, with its URL and reply), not per console line
    page.on('console', m => { if (m.type() === 'error' && !/^Failed to load resource/.test(m.text())) r.fail('console error: ' + m.text().slice(0, 240)); });
    page.on('response', async rs => {
      // a sprite served by the editor's later tries (GET /api/psprites, then the engine's own sprites/): a 404 on the
      // staged path before it is the editor's first try, not a failure (editor.html ▸ spriteProjectSrc, then the live route)
      if (rs.status() < 300) { const m = /\/(?:api\/psprites|sprites)\/([^/?]+)\.png$/.exec(new URL(rs.url()).pathname); if (m) spriteOk.add(decodeURIComponent(m[1])); return; }
      if (rs.status() < 400) return;
      const u = new URL(rs.url()), req = rs.request();
      if (u.pathname === '/favicon.ico') return;
      const k = `${req.method()} ${u.pathname} -> ${rs.status()}`;
      const b = bad.get(k) || { n: 0, url: rs.url(), body: '', phase };
      b.n++; bad.set(k, b);
      if (b.n === 1) { try { b.body = (await rs.text()).slice(0, 300).replace(/\s+/g, ' '); } catch (e) {} }
    });
    page.on('requestfailed', rq => {
      const u = new URL(rq.url()); if (u.pathname === '/favicon.ico') return;
      const k = `${rq.method()} ${u.pathname} -> ${rq.failure() ? rq.failure().errorText : 'failed'}`;
      const b = bad.get(k) || { n: 0, url: rq.url(), body: '', phase }; b.n++; bad.set(k, b);
    });
    lap('server, browser, login');

    // ---- 1. the project and its scene ----
    phase = 'open';
    const t0 = Date.now();
    await page.goto(L.withQuery(srv.base + '/editor.html?project=' + L.PROJECT + '&nolock=1'));
    // the editor may reload itself booted for the project's caps (openProjectFrom): wait for the project's scene
    await page.waitForFunction(() => typeof PROJ !== 'undefined' && PROJ.name && window.Module && Module._bliss_comp_find &&
      Module.ccall('bliss_comp_find', 'number', ['string'], ['MMRoom']) >= 0 &&
      Module._bliss_comp_count(Module.ccall('bliss_comp_find', 'number', ['string'], ['MMRoom'])) > 0,
      null, { timeout: 600000, polling: 500 });
    await L.game.frames(page, 2);
    const scene = await page.evaluate(() => ({ name: typeof sceneName !== 'undefined' ? sceneName : '?', objects: Module._bliss_object_count() }));
    r.ok(`the editor opened ${L.PROJECT} with "${scene.name}": ${scene.objects} objects (${((Date.now() - t0) / 1000).toFixed(0)} s)`);
    lap('open');

    // what the scene holds, by the engine's own exports
    const census = () => page.evaluate(() => {
      const T = n => Module.ccall('bliss_comp_find', 'number', ['string'], [n]);
      const comps = JSON.parse(UTF8ToString(Module._bliss_components_json())).components;
      const fi = (c, f) => comps.find(x => x.name === c).fields.findIndex(x => x.name === f);
      const tRoom = T('MMRoom'), tMesh = T('MeshRenderer');
      const fRoot = fi('MMRoom', 'root'), fId = fi('MMRoom', 'room_id'), fhx = fi('MMRoom', 'half_x'), fhy = fi('MMRoom', 'half_y'), fhz = fi('MMRoom', 'half_z');
      // (the room is its own group, its box's middle authored: MMRoom centred / centre_x..z; a scene from before has neither field)
      const fCentred = fi('MMRoom', 'centred'), fC = ['centre_x', 'centre_y', 'centre_z'].map(f => fi('MMRoom', f));
      const fVis = fi('MeshRenderer', 'visible');
      const name = e => UTF8ToString(Module._bliss_object_name(e));
      const str = i => (typeof tableStr === 'function' ? tableStr(i) : '');
      const rooms = [];
      for (let i = 0; i < Module._bliss_comp_count(tRoom); i++) {
        const e = Module._bliss_comp_instance_entity(tRoom, i);
        const rootField = Module._bliss_comp_get(tRoom, e, fRoot);
        const root = rootField > 0 ? rootField : e;                // (no root: the room's own object is its subtree)
        const centred = fCentred >= 0 && Module._bliss_comp_get(tRoom, e, fCentred) > 0;
        let meshes = 0, objs = 0, pick = -1;
        if (root > 0 && Module._bliss_object_alive(root)) {
          const stack = [root];
          while (stack.length) {
            const o = stack.pop(); objs++;
            if (Module._bliss_comp_has(tMesh, o) && Module._bliss_comp_get(tMesh, o, fVis) > 0) {
              meshes++;
              if (pick < 0 && Module._bliss_object_parent(o) === root) pick = o;
            }
            for (let c = Module._bliss_object_first_child(o); c > 0; c = Module._bliss_object_next_sibling(c)) stack.push(c);
          }
        }
        rooms.push({ marker: e, name: name(e).replace(/^Room: /, ''), id: str(Module._bliss_comp_get(tRoom, e, fId)), root,
                     rootName: root > 0 && Module._bliss_object_alive(root) ? name(root) : null, objs, meshes, pick,
                     pos: centred ? fC.map(f => Module._bliss_comp_get(tRoom, e, f) / 1000) : [0, 1, 2].map(a => Module._bliss_object_get_pos_milli(e, a) / 1000),
                     half: [fhx, fhy, fhz].map(f => Module._bliss_comp_get(tRoom, e, f) / 1000) });
      }
      let ui = 0;
      for (let e = 1; e <= Module._bliss_high_index(); e++) if (Module._bliss_object_alive(e) && Module._bliss_ui_alive(e)) ui++;
      return { objects: Module._bliss_object_count(), rooms, ui };
    });
    const before = await census();
    r.ok(`${before.rooms.length} rooms in the scene, ${before.ui} UI-band objects`);

    // ---- 2. the scene's rooms against the catalogue, by id ----
    const sceneIds = new Set(before.rooms.map(x => x.id));
    const missing = [...CAT.keys()].filter(id => !sceneIds.has(id));
    const extra = before.rooms.filter(x => !CAT.has(x.id));
    const nWriting = [...CAT.values()].filter(v => v === 'writing').length;
    (missing.length ? r.fail : r.ok)(`the catalogue's ${CAT.size} rooms (writing ${nWriting}, authored ${CAT.size - nWriting}; test rooms left out): ` +
      (missing.length ? `${missing.length} NOT in the scene: ${missing.join(', ')}` : 'every one in the scene'));
    for (const x of extra) r.fail(`the scene's room "${x.name}" (${x.id || 'no room_id'}) is in no catalogue`);
    const work = before.rooms.filter(room => !ONLY.length || ONLY.some(o => room.name.toLowerCase().includes(o) || room.id.includes(o)));
    if (ONLY.length) r.ok(`--rooms: ${work.length} of ${before.rooms.length} rooms checked`);
    lap('census');

    // ---- 3. EDIT: every room, no frame waits ----
    phase = 'edit';
    const usable = [], EDIT_MS = {};
    for (const room of work) {
      const tag = `${room.name} (${room.id})`;
      if (!room.rootName) { r.fail(`${tag}: its root (MMRoom.root ${room.root}) is missing`); continue; }
      if (!room.meshes) { r.fail(`${tag}: its root "${room.rootName}" holds no visible mesh (${room.objs} objects)`); continue; }
      usable.push(room);
      const obj = room.pick >= 0 ? room.pick : room.root;
      const st = {}, tick = (() => { let t = Date.now(); return k => { const n = Date.now(); st[k] = n - t; t = n; }; })();
      // move one object, Ctrl+Z
      const mv = await page.evaluate(o => {
        Module._bliss_select_single(o); pollSelection(true);
        const p0 = localPos(o).slice();
        // as the gizmo commits a drag (commitGesture: editOps with no refresh, 'none'); Ctrl+Z below refreshes 'all'
        const res = editOps('Move (e2e)', [{ op: 'object.set', id: o, pos: [p0[0] + 0.5, p0[1] + 0.25, p0[2] - 0.5] }]);
        const p1 = localPos(o).slice();
        document.activeElement && document.activeElement.blur && document.activeElement.blur();
        return { name: UTF8ToString(Module._bliss_object_name(o)), p0, p1, ok: !!res };
      }, obj);
      const moved = mv.ok && Math.abs(mv.p1[0] - mv.p0[0] - 0.5) < 1e-3 && Math.abs(mv.p1[2] - mv.p0[2] + 0.5) < 1e-3;
      tick('move');
      await page.keyboard.press('Control+z');
      await page.waitForTimeout(20);
      const back = await page.evaluate(o => localPos(o).slice(), obj);
      tick('undo1');
      const restored = back.every((v, k) => Math.abs(v - mv.p0[k]) < 1e-3);
      (moved && restored ? r.ok : r.fail)(`${tag}: "${mv.name}" moved (${mv.p0.map(v => v.toFixed(2)).join(',')} -> ${mv.p1.map(v => v.toFixed(2)).join(',')}) ` +
        `${moved ? 'and' : 'but NOT'} changed; Ctrl+Z ${restored ? 'restored it' : 'did NOT restore it: ' + back.map(v => v.toFixed(2)).join(',')}`);

      // one numeric field in the inspector, Ctrl+Z
      await page.evaluate(o => { Module._bliss_select_single(o); pollSelection(true); }, obj);
      const field = await page.waitForFunction(() => {
        const inp = [...document.querySelectorAll('input[type="number"].compfield')].find(x => x.offsetParent !== null);
        if (!inp) return null;
        const c = +inp.dataset.c, f = +inp.dataset.f, e = [...selection][0];
        return { c, f, e, before: Module._bliss_comp_get(c, e, f), val: inp.value, sel: `input[type="number"].compfield[data-c="${c}"][data-f="${f}"]` };
      }, null, { timeout: 3000 * L.SLOW, polling: 50 }).then(h => h.jsonValue()).catch(() => null);
      tick('inspector');
      if (!field) { r.fail(`${tag}: the inspector shows no numeric component field for "${mv.name}"`); continue; }
      const next = String(Math.round((+field.val + (Math.abs(+field.val) > 0.5 ? -0.25 : 0.25)) * 1000) / 1000);
      await page.locator(field.sel).first().fill(next);
      await page.dispatchEvent(field.sel, 'change');
      const wrote = await page.evaluate(x => { const v = Module._bliss_comp_get(x.c, x.e, x.f);
        document.activeElement && document.activeElement.blur && document.activeElement.blur(); return v; }, field);
      tick('type');
      await page.keyboard.press('Control+z');
      await page.waitForTimeout(20);
      const undone = await page.evaluate(x => Module._bliss_comp_get(x.c, x.e, x.f), field);
      tick('undo2');
      (wrote !== field.before && undone === field.before ? r.ok : r.fail)(`${tag}: inspector field c${field.c}.f${field.f} ` +
        `${field.before} -> typed ${next} -> ${wrote}${wrote === field.before ? ' (DID NOT CHANGE)' : ''}; Ctrl+Z -> ${undone}${undone === field.before ? '' : ' (NOT RESTORED)'}` +
        ` [ms: ${Object.entries(st).map(([k, v]) => k + ' ' + v).join(', ')}]`);
      for (const [k, v] of Object.entries(st)) (EDIT_MS[k] = EDIT_MS[k] || []).push(v);
    }
    const med = a => { const s2 = a.slice().sort((x, y) => x - y); return s2[s2.length >> 1]; };
    if (Object.keys(EDIT_MS).length) r.ok(`edit steps, median ms per room: ${Object.entries(EDIT_MS).map(([k, a]) => `${k} ${med(a)}`).join(', ')}`);
    lap(`edit (${usable.length} rooms)`);

    // ---- 4. SEE: every room, a few frames each ----
    phase = 'see';
    const viewMs = [];
    for (const room of usable) {
      const tag = `${room.name} (${room.id})`;
      const tv = Date.now();
      await page.evaluate(([p, h]) => {
        const d = Math.max(1.5, Math.min(h[0], h[2]) * 0.8);
        Module._bliss_camera_look_at(p[0], p[1] - h[1] * 0.2, p[2], 0.7, 0.18, d);
      }, [room.pos, room.half]);
      await L.game.frames(page, FRAMES);
      const file = path.join(SHOTS, room.name.replace(/[^\w]+/g, '_') + '.png');
      const png = await page.locator('#viewwrap').screenshot({ path: file, timeout: 30000 * L.SLOW });
      viewMs.push(Date.now() - tv);
      const st = pngStats(png);
      const blank = st.sd < 6 || st.top > 0.9 || st.colours < 24;
      (blank ? r.fail : r.ok)(`${tag}: seen — ${room.meshes} visible meshes under "${room.rootName}"; view luminance sd ${st.sd.toFixed(1)}, ` +
        `commonest colour ${(st.top * 100).toFixed(0)} %, ${st.colours} colours${blank ? ' — BLANK OR NEAR-UNIFORM' : ''} (${path.basename(file)}, ${viewMs[viewMs.length - 1]} ms)`);
    }
    if (viewMs.length) { const s = viewMs.slice().sort((a, b) => a - b);
      r.ok(`views: ${FRAMES} frames each, median ${s[s.length >> 1]} ms, max ${s[s.length - 1]} ms`); }
    lap(`see (${usable.length} rooms)`);

    // ---- 5. save to a temporary scene in the temporary project, load it back, compare ----
    if (SAVE) {
      phase = 'save';
      const sv = await page.evaluate(async tmp => {
        const name = tmp.replace(/\W+/g, '_').toLowerCase() + '.bscene';
        // the editor's own save (saveSceneToServer's request), made here so its reply can be reported
        const url = '/api/scenes/' + encodeURIComponent(name) + projQ();
        let status = 0, reply = '';
        try { const rs = await fetch(url, { method: 'PUT', body: buildSceneXml() }); status = rs.status; reply = (await rs.text()).slice(0, 400); }
        catch (e) { reply = String(e); }
        return { saved: name, url, status, reply };
      }, TMP_SCENE);
      if (!fs.existsSync(tmpFile)) r.fail(`save: ${sv.saved} did not reach the temp project (${tmpFile}): PUT ${sv.url} -> ${sv.status} ${sv.reply}`);
      else {
        r.ok(`saved to the temp project's ${sv.saved} (${(fs.statSync(tmpFile).size / 1048576).toFixed(1)} MB)`);
        phase = 'reload';
        await page.evaluate(async n => { await loadServerScene(n); }, sv.saved);
        await L.game.frames(page, 2);
        const after = await census();
        const roots = a => a.rooms.map(x => `${x.id}:${x.rootName}:${x.objs}`).sort().join('|');
        (after.objects === before.objects ? r.ok : r.fail)(`reloaded: ${after.objects} objects against ${before.objects}`);
        (roots(after) === roots(before) ? r.ok : r.fail)(`reloaded: the ${after.rooms.length} room roots and their object counts ${roots(after) === roots(before) ? 'match' : 'DIFFER'}`);
        if (after.ui === before.ui) r.ok(`reloaded: ${after.ui} UI-band objects, as before`);
        else { const m = `reloaded: ${after.ui} UI-band objects against ${before.ui} (KNOWN until fp-engine's mm/scene-ui-band, gap 1)`; known.push(m); r.fail(m); }
      }
      lap('save and reload');
    } else r.ok('save/reload skipped (--no-save)');

    // ---- 6. the graybox scene (its three test rooms): opened, one object moved and undone ----
    if (!L.flag('no-graybox') && fs.existsSync(path.join(tp.dir, 'scenes', 'graybox.bscene'))) {
      phase = 'graybox';
      await page.evaluate(async () => { await loadServerScene('graybox.bscene'); });
      await L.game.frames(page, 2);
      const gb = await census();
      const want = ['gb.hall', 'gb.annex', 'gb.vault'], have = new Set(gb.rooms.map(x => x.id));
      const lack = want.filter(x => !have.has(x));
      (lack.length ? r.fail : r.ok)(`graybox.bscene opened: ${gb.objects} objects, rooms ${gb.rooms.map(x => x.id).join(', ')}` + (lack.length ? `; MISSING ${lack.join(', ')}` : ''));
      const ed = await page.evaluate(() => {
        const tMesh = Module.ccall('bliss_comp_find', 'number', ['string'], ['MeshRenderer']);
        let o = -1;
        for (let i = 0; i < Module._bliss_comp_count(tMesh) && o < 0; i++) { const e = Module._bliss_comp_instance_entity(tMesh, i); if (Module._bliss_object_alive(e)) o = e; }
        if (o < 0) return null;
        Module._bliss_select_single(o); pollSelection(true);
        const p0 = localPos(o).slice();
        const ok = !!editOps('Move (e2e)', [{ op: 'object.set', id: o, pos: [p0[0] + 0.5, p0[1], p0[2]] }]);
        const p1 = localPos(o).slice();
        document.activeElement && document.activeElement.blur && document.activeElement.blur();
        return { o, name: UTF8ToString(Module._bliss_object_name(o)), p0, p1, ok };
      });
      if (!ed) r.fail('graybox.bscene: no mesh object to edit');
      else {
        await page.keyboard.press('Control+z');
        await page.waitForTimeout(20);
        const back = await page.evaluate(o => localPos(o).slice(), ed.o);
        const moved = ed.ok && Math.abs(ed.p1[0] - ed.p0[0] - 0.5) < 1e-3, restored = back.every((v, k) => Math.abs(v - ed.p0[k]) < 1e-3);
        (moved && restored ? r.ok : r.fail)(`graybox.bscene: "${ed.name}" ${moved ? 'moved' : 'NOT moved'}; Ctrl+Z ${restored ? 'restored it' : 'did NOT restore it'}`);
      }
      lap('graybox');
    }
  } catch (e) {
    r.fail(`exception (during ${phase}): ` + (e && e.stack || e));
  } finally {
    const fellBack = [];
    for (const [k, b] of bad) {
      const sp = /^GET \/projects\/[^/]+\/sprites\/([^/]+)\.png -> 404$/.exec(k);
      if (sp && spriteOk.has(decodeURIComponent(sp[1]))) { fellBack.push(decodeURIComponent(sp[1])); continue; }
      r.fail(`request ${k} x${b.n} (first during ${b.phase}): ${b.url}${b.body ? ' :: ' + b.body : ''}` +
        (sp ? ' (a sprite neither the staged path nor the server\'s /api/psprites served)' : ''));
    }
    if (fellBack.length) r.ok(`${fellBack.length} sprite(s) not staged under the web root came from the editor's fallback (/api/psprites), as designed: ${fellBack.slice(0, 4).join(', ')}${fellBack.length > 4 ? ' ...' : ''}`);
    if (srv && (bad.size || r.failures.some(f => /^save:/.test(f)))) {
      const tail = (srv.log() || '').split(/\r?\n/).filter(l => /" [45]\d\d |Error|Traceback/.test(l)).slice(-25);
      if (tail.length) console.log('  server stderr (errors, last 25):\n    ' + tail.join('\n    '));
    }
    if (browser) await browser.close().catch(() => {});
    if (srv) srv.stop();
    const kept = cleanupTemp();
    if (staged) { try { fs.rmSync(staged, { recursive: true, force: true }); } catch (e) { r.fail(`could not remove the sprite stage ${staged}: ${e.message}`); } }
    if (kept) r.fail(kept);
    const same = listScenes() === scenesBefore;
    (same ? r.ok : r.fail)(`the real project's scenes/ ${same ? 'untouched' : 'CHANGED during the run'}`);
    for (const d of guarded) {
      const a = snapBefore.get(d), b = fs.existsSync(d) ? snapshot(d) : [];
      const A = new Set(a), B = new Set(b), diff = [...a.filter(x => !B.has(x)), ...b.filter(x => !A.has(x))];
      (diff.length ? r.fail : r.ok)(`the real project's ${path.basename(d)}/ (${a.length} files) ` +
        (diff.length ? `CHANGED: ${diff.length} entries differ, e.g. ${diff.slice(0, 3).join(' ; ')}` : 'untouched'));
    }
    // the fresh store this run made (and its siblings), so the next run starts fresh too
    if (FRESH) for (const f of [store, store + '.tmp', store + '.bak']) { try { if (fs.existsSync(f)) fs.unlinkSync(f); } catch (e) {} }
  }
  lap('teardown');
  const other = r.failures.filter(f => !known.includes(f));
  console.log(`\ntimes: ${times.join(', ')}; total ${((Date.now() - T0) / 1000).toFixed(0)} s`);
  console.log(`${r.failures.length ? 'FAILED' : 'PASSED'}: ${r.failures.length} failure(s)` + (known.length ? `, ${known.length} of them KNOWN (gap 1)` : '') +
              `; screenshots in ${SHOTS}`);
  if (known.length && !other.length) console.log('ONLY KNOWN FAILURES (gap 1: mm/scene-ui-band)');
  process.exit(r.failures.length ? 1 : 0);
})();
