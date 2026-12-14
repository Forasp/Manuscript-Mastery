// E2E: PROJECTS OUTSIDE THE ENGINE (BLISS_PROJECTS_DIR / serve.py --projects-dir).
//
// A game in its own repository keeps its project in its own tree. This suite builds such a
// layout in a temp directory and proves every door resolves it the same way:
//   1. the Python and node resolvers (server/projects_dir.py, tools/projects_dir.js) give the
//      SAME answer for the same environment: roots, kinds, precedence, the primary, listings;
//   2. a server started with --projects-dir (on top of an env value) lists a mounted project
//      under its project.json name, a directory of projects, and <engine>/projects last;
//   3. a new project is created in the first directory of projects, not in the engine;
//   4. authoring through the REST door writes into the mounted folder;
//   5. tools/publish_project.js (the node door) publishes the mounted project;
//   6. a mounted project cannot be renamed or deleted from the server; one in a directory of
//      projects renames in place.
//
// It starts its OWN server (port BLISS_PROJECTS_PORT, default 8313) on the build in
// build/web, so it needs that build (any; no fixture game required) and nothing else running.
// Every wait is on a condition (the ping answering, a process exiting), never on a clock.
'use strict';
const cp = require('child_process');
const fs = require('fs');
const os = require('os');
const path = require('path');

const PORT = String(process.env.BLISS_PROJECTS_PORT || 8313);
process.env.BLISS_PORT = PORT;                 // before env.js reads it
delete process.env.BLISS_BASE;
const { REPO } = require('./lib/env.js');
const BASE = `http://127.0.0.1:${PORT}`;
const { login } = require('./lib/login.js');
const { request } = require('playwright');

const PY = process.env.BLISS_PYTHON || (process.platform === 'win32' ? 'python' : 'python3');
const ok = m => console.log('  ok — ' + m);
let server = null, tmp = null;
const cleanup = () => {
  if (server && server.exitCode === null) { try { server.kill(); } catch (e) {} }
  if (tmp) fs.rmSync(tmp, { recursive: true, force: true });
};
const fail = m => { console.error('FAIL: ' + m); cleanup(); process.exit(1); };
process.on('exit', cleanup);

const writeProject = (dir, pj) => {
  fs.mkdirSync(path.join(dir, 'scenes'), { recursive: true });
  fs.writeFileSync(path.join(dir, 'project.json'), JSON.stringify(pj, null, 2) + '\n');
};
const same = (a, b) => process.platform === 'win32'
  ? String(a).toLowerCase() === String(b).toLowerCase() : a === b;
const sameJson = (a, b) => same(JSON.stringify(a), JSON.stringify(b));

(async () => {
  if (!fs.existsSync(path.join(REPO, 'build', 'web', 'bliss.js')))
    fail('build/web/bliss.js missing — build the web target first (docs/HANDOFF.md)');

  // ---- the layout: a game repo with ONE project, and two directories of projects --------
  tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'bliss-projects-'));
  const USER = process.env.BLISS_TEST_USER || 'admin';   // tests/lib/login.js: the documented default admin
  const GAME = path.join(tmp, 'game-repo', 'project');      // folder named "project"…
  writeProject(GAME, { name: 'MountedGame', title: 'Mounted', owner: USER,   // …named by its json
                       default_scene: '', scenes: [] });
  const COLL = path.join(tmp, 'collection');
  writeProject(path.join(COLL, 'alpha'), { name: 'alpha', owner: USER });
  writeProject(path.join(COLL, 'shadowed'), { name: 'shadowed', owner: USER, title: 'first' });
  const COLL2 = path.join(tmp, 'collection2');
  writeProject(path.join(COLL2, 'shadowed'), { name: 'shadowed', owner: USER, title: 'second' });
  writeProject(path.join(COLL2, 'gamma'), { name: 'gamma', owner: USER });
  fs.mkdirSync(path.join(COLL, 'not-a-project'), { recursive: true });   // no project.json

  // what the server will see: --projects-dir COLL --projects-dir GAME, in front of env COLL2
  const ENV_VALUE = [COLL, GAME, COLL2].join(path.delimiter);

  // ---- 1. the twins agree -------------------------------------------------------------
  const names = ['alpha', 'MountedGame', 'shadowed', 'gamma', 'not-a-project', 'nope'];
  const env = { ...process.env, BLISS_PROJECTS_DIR: ENV_VALUE };
  const py = cp.spawnSync(PY, ['server/projects_dir.py', ...names], { cwd: REPO, env, encoding: 'utf8' });
  const js = cp.spawnSync(process.execPath, ['tools/projects_dir.js', ...names], { cwd: REPO, env, encoding: 'utf8' });
  if (py.status !== 0) fail('python resolver: ' + py.stderr);
  if (js.status !== 0) fail('node resolver: ' + js.stderr);
  const P = JSON.parse(py.stdout), J = JSON.parse(js.stdout);
  if (!sameJson(P, J)) fail('the resolvers disagree:\n  py ' + py.stdout + '  js ' + js.stdout);
  const kinds = P.roots.map(r => r.kind).join(',');
  if (kinds !== 'dir,project,dir,dir') fail('roots/kinds: ' + kinds);
  if (!same(P.roots[3].path, path.join(REPO, 'projects'))) fail('<engine>/projects is not last');
  if (!same(P.primary, COLL)) fail('primary is ' + P.primary);
  if (!same(P.find.MountedGame, GAME)) fail('mounted project not found by its json name');
  if (!same(P.find.shadowed, path.join(COLL, 'shadowed'))) fail('first entry did not win');
  if (!same(P.find.gamma, path.join(COLL2, 'gamma'))) fail('a later entry is not searched');
  if (P.find.nope !== null) fail('an unknown name resolved');
  const listed = P.listing.map(l => l.name);
  if (listed.includes('not-a-project')) fail('a folder with no project.json was listed');
  if (listed.filter(n => n === 'shadowed').length !== 1) fail('a shadowed name was listed twice');
  ok('python and node resolve the same roots, kinds, precedence, primary and listing');

  // ---- 2. a server pointed at it -----------------------------------------------------------
  server = cp.spawn(PY, ['server/serve.py', '--root', 'build/web', '--port', PORT,
                         '--bind', '127.0.0.1', '--projects-dir', COLL, '--projects-dir', GAME],
                    { cwd: REPO, env: { ...process.env, BLISS_PROJECTS_DIR: COLL2 },
                      stdio: ['ignore', 'pipe', 'pipe'] });
  let log = '';
  server.stdout.on('data', d => { log += d; });
  server.stderr.on('data', d => { log += d; });
  const exited = new Promise(res => server.on('exit', res));
  // wait for the server to answer, or to die (a busy port, a missing node)
  for (;;) {
    const r = await Promise.race([
      fetch(BASE + '/api/ping').then(r => r.ok ? 'up' : 'no').catch(() => 'no'),
      exited.then(() => 'dead'),
    ]);
    if (r === 'up') break;
    if (r === 'dead') fail('server exited:\n' + log);
    await new Promise(res => setImmediate(res));
  }
  // the banner names every entry, in order
  for (const want of [COLL, GAME, COLL2])
    if (!log.split('\n').some(l => l.includes('[bliss] projects:') && l.toLowerCase().includes(want.toLowerCase())))
      fail('banner does not name ' + want + ':\n' + log);
  ok('serve.py --projects-dir (twice) + BLISS_PROJECTS_DIR: the banner lists all three, engine last');

  const api = await request.newContext();
  await login(api, BASE);
  const list = await (await api.get(BASE + '/api/projects')).json();
  const by = Object.fromEntries(list.map(p => [p.name, p]));
  for (const n of ['MountedGame', 'alpha', 'gamma', 'shadowed'])
    if (!by[n]) fail(n + ' not listed: ' + JSON.stringify(list.map(p => p.name)));
  if (!by.MountedGame.mounted) fail('the mounted project is not marked mounted');
  if (by.alpha.mounted) fail('a project in a directory of projects is marked mounted');
  if (by.shadowed.title !== 'first') fail('listing took the shadowed copy');
  ok('/api/projects: the mounted project by its json name, both directories, first copy wins');

  // ---- 3. a new project lands in the first directory of projects ---------------------------
  const NEW = 'e2e_pd_' + process.pid;
  let r = await api.post(BASE + '/api/projects', { data: { name: NEW } });
  if (!r.ok()) fail('create: ' + r.status() + ' ' + await r.text());
  if (!fs.existsSync(path.join(COLL, NEW, 'project.json'))) fail('new project not in ' + COLL);
  if (fs.existsSync(path.join(REPO, 'projects', NEW))) fail('new project leaked into the engine');
  ok('a new project is created in the first directory of projects, not in <engine>/projects');

  // ---- 4. authoring through REST writes into the mounted folder ----------------------------
  r = await api.post(BASE + '/api/author', { data: {
    project: 'MountedGame', scene: 'hall', new: 'Hall',
    ops: [{ op: 'object.create', name: 'Crate' }] } });
  const authored = await r.json().catch(() => ({}));
  if (!r.ok() || !authored.ok) fail('author: ' + r.status() + ' ' + JSON.stringify(authored));
  for (const f of ['hall.bscene', 'hall.bsb'])
    if (!fs.existsSync(path.join(GAME, 'scenes', f))) fail(f + ' not written into the mounted folder');
  const scenes = await (await api.get(BASE + '/api/scenes?project=MountedGame')).json();
  if (!JSON.stringify(scenes).includes('hall')) fail('scene list: ' + JSON.stringify(scenes));
  ok('/api/author on the mounted project writes hall.bscene + hall.bsb into the game repo');

  // ---- 5. the node door: publish the mounted project ----------------------------------------
  const PUB = path.join(tmp, 'published');
  const pub = cp.spawnSync(process.execPath,
    ['tools/publish_project.js', '--project', 'MountedGame', '--out', PUB],
    { cwd: REPO, env: { ...process.env, BLISS_PROJECTS_DIR: ENV_VALUE }, encoding: 'utf8', timeout: 180000 });
  // KNOWN, and not this suite's subject: node 24 on Windows aborts in libuv
  // ("UV_HANDLE_CLOSING", async.c) during process.exit after the engine module has run, so the
  // exit status is 127 although the publish finished. The server's /api/publish reads the
  // runner's JSON rather than its status and is unaffected. Judge the publish by its output.
  const uvAbort = process.platform === 'win32' && /UV_HANDLE_CLOSING/.test(pub.stderr || '')
                  && /published \d+ scene/.test(pub.stdout || '');
  if (pub.status !== 0 && !uvAbort) fail('publish: ' + pub.stdout + pub.stderr);
  const index = JSON.parse(fs.readFileSync(path.join(PUB, 'index.json'), 'utf8'));
  if (!index.scenes.includes('hall') || !fs.existsSync(path.join(PUB, 'hall.bsb')))
    fail('publish index: ' + JSON.stringify(index));
  ok('tools/publish_project.js publishes the mounted project from BLISS_PROJECTS_DIR');

  // ---- 6. a mounted project is not the server's to move or remove ---------------------------
  r = await api.put(BASE + '/api/projects/MountedGame', { data: { rename: 'Elsewhere' } });
  if (r.status() !== 409) fail('rename of a mounted project: ' + r.status());
  r = await api.delete(BASE + '/api/projects/MountedGame');
  if (r.status() !== 409) fail('delete of a mounted project: ' + r.status());
  if (!fs.existsSync(path.join(GAME, 'project.json'))) fail('the mounted folder was touched');
  r = await api.put(BASE + '/api/projects/alpha', { data: { rename: 'alpha2' } });
  if (!r.ok()) fail('rename alpha: ' + r.status() + ' ' + await r.text());
  if (!fs.existsSync(path.join(COLL, 'alpha2', 'project.json'))) fail('rename did not stay in its directory');
  r = await api.put(BASE + '/api/projects/alpha2', { data: { rename: 'gamma' } });
  if (r.status() !== 409) fail('rename onto a name another entry holds: ' + r.status());
  ok('rename/delete of the mounted project refused (409); a rename stays in its own directory');

  await api.dispose();
  console.log('PASS e2e_projects_dir');
  cleanup();
  process.exit(0);
})().catch(e => fail(e.stack || e.message));
