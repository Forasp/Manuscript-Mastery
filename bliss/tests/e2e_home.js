// E2E: home state, admin login, server gating, and the guest local-folder
// project store.
//
// Guest storage rides the File System Access API, which Playwright can't
// drive through the native picker — so this test installs an in-memory fake
// of showDirectoryPicker() that implements the same handle interface the
// editor uses (entries / getDirectoryHandle / getFileHandle / createWritable
// / removeEntry). The editor code path is identical either way; only the
// picker is faked.
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login, loginAsFreshUser, credentials } = require('./lib/login.js');

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage({ viewport: { width: 1500, height: 900 } });
  const errors = [];
  const unauth = [];
  page.on('pageerror', e => errors.push(e.message));
  page.on('response', r => { if (r.status() === 401) unauth.push(r.url()); });
  const fail = m => { console.error('FAIL: ' + m); process.exit(1); };
  const ok = m => console.log('  ok — ' + m);

  // ---- waiting on conditions instead of on the clock (BE-17) ---------------
  //
  // Every step in this file used to `waitForTimeout(n)` and then assert. That
  // is a guess about how long a chain of round trips takes, and the guess was
  // measured too tight: step 3 clicks login and gave the sequence 600 ms, but
  // `doLogin()` is `fetch('/api/login')` → `await refreshSession()` →
  // `fetch('/api/session')` → `applyRoleUI()` → `renderHome()`, and
  // `SESSION.role` is not assigned until the SECOND round trip resolves. On an
  // idle box that chain measured 395 ms (median, click → asserted condition) —
  // a 1.5x margin with nothing else running. Under a full 20-suite run, with
  // twenty browser launches and a stream of node subprocesses against one
  // GIL-bound ThreadingHTTPServer, it lost. That is the whole of "e2e_home
  // fails perhaps one run in two"; docs/status.md's diagnosis (refreshSession
  // *reporting* guest) was an inference from the only observable, which was
  // that SESSION.role still read 'guest' when the test looked.
  //
  // So: wait for the condition the step already asserts, then assert it
  // unchanged. `waitFor` deliberately SWALLOWS its timeout rather than
  // throwing, so that the assertion below it — the same assertion, with the
  // same diagnostic dump — is still the thing that fails and still prints the
  // actual state. The wait makes the test fast and load-insensitive; it never
  // becomes the thing that decides pass or fail.
  const waitFor = async (what, fn, arg = null, timeout = 20000) => {
    try { await page.waitForFunction(fn, arg, { timeout, polling: 100 }); }
    catch (e) { console.error(`  (gave up after ${timeout}ms waiting for ${what})`); }
  };
  // The same idea for conditions only the SERVER can answer. Polls the API
  // rather than the page, for the same reason: the assertion that follows is
  // the judge.
  const waitForServer = async (what, probe, timeout = 20000) => {
    const t0 = Date.now();
    for (;;) {
      try { if (await probe()) return; } catch (e) { /* mid-write; poll again */ }
      if (Date.now() - t0 > timeout) {
        console.error(`  (gave up after ${timeout}ms waiting for ${what})`);
        return;
      }
      await page.waitForTimeout(50);
    }
  };
  const projects = async () =>
    (await (await page.context().request.get(BASE + '/api/projects')).json());

  await page.goto(BASE + '/editor.html');
  await page.waitForFunction(() => window.Module && Module._bliss_object_count &&
                                   (() => { try { return Module._bliss_object_count() > 0; } catch (e) { return false; } })(), null, { timeout: 20000 });
  // `#home` is hidden until boot's own `await refreshSession()` resolves and
  // showHome() runs, so this waits out the boot session round trip too —
  // which is what the flat 1000 ms here was standing in for.
  await waitFor('the guest home state', () => !$('home').hidden &&
    !$('home-login').hidden && SESSION.role === 'guest');

  // ---- 1. home shows for a fresh (guest) visitor ---------------------------
  const h = await page.evaluate(() => ({
    visible: !$('home').hidden, login: !$('home-login').hidden, role: SESSION.role,
  }));
  if (!h.visible || !h.login || h.role !== 'guest') fail('guest home: ' + JSON.stringify(h));
  ok('home state shows for guests, login card offered');

  // ---- 2. server persistence is locked for guests --------------------------
  const gate = await page.evaluate(async () => {
    const r1 = await fetch('/api/projects');
    const r2 = await fetch('/api/scenes/x.bscene', { method: 'PUT', body: '<x/>' });
    const r3 = await fetch('/api/rebuild', { method: 'POST' });
    return [r1.status, r2.status, r3.status];
  });
  if (gate.some(s => s !== 401)) fail('guest gating: ' + gate);
  ok('projects/scene-save/rebuild all 401 without admin login');

  // ---- 3. login: wrong password rejected, right one lands ------------------
  //
  // The suite's admin (tests/lib/login.js): by default the documented default
  // admin / password a fresh store has (design ruling, 2026-12-08; auth-model.md
  // section 8), else BLISS_TEST_USER / BLISS_TEST_PASS.
  const CRED = credentials();
  await page.fill('#login-user', CRED.user);
  await page.fill('#login-pass', 'definitely-not-the-password');
  await page.click('#login-btn');
  // doLogin() blanks #login-err before it fetches, so non-empty means the
  // rejection has come back and been rendered.
  await waitFor('the bad-login error', () => $('login-err').textContent.trim() !== '');
  const err = await page.evaluate(() => $('login-err').textContent);
  if (!/wrong/i.test(err)) fail('bad-login error missing: ' + err);

  // The refusal must not distinguish a real username from an invented one.
  // With open registration, being able to enumerate who has an account is the
  // whole prize, and identical status + identical text is the mitigation the
  // ruling requires. (Timing is equalised server-side, in users.authenticate,
  // which verifies an unknown name against a dummy hash rather than returning
  // early — not observable from here, but asserted in the direct store tests.)
  const noSuch = await page.evaluate(async () => {
    const r = await fetch('/api/login', { method: 'POST',
      body: JSON.stringify({ user: 'nobody-by-this-name', pass: 'whatever12' }) });
    return { status: r.status, body: (await r.json()).error };
  });
  if (noSuch.status !== 403 || noSuch.body !== err.trim())
    fail('unknown user is distinguishable from wrong password: '
         + JSON.stringify(noSuch) + ' vs ' + JSON.stringify(err.trim()));
  ok('unknown username and wrong password are indistinguishable');

  await page.fill('#login-pass', CRED.pass);
  await page.click('#login-btn');
  // THE flake (BE-17): two sequential round trips, formerly given a flat
  // 600 ms. Identical condition to the assertion three lines down.
  await waitFor('admin login to land', () => SESSION.role === 'admin' &&
    /SERVER/.test($('home-projhead').textContent));
  const a = await page.evaluate(() => ({
    role: SESSION.role, head: $('home-projhead').textContent,
  }));
  if (a.role !== 'admin' || !/SERVER/.test(a.head)) fail('admin home: ' + JSON.stringify(a));
  ok(CRED.user === 'admin' && CRED.pass === 'password'
     ? 'the documented default admin / password logs in through the form; server projects listed'
     : 'admin login works; server projects listed');

  // ---- 4. admin create → open → save-to-server round trip ------------------
  await page.evaluate(async () => {
    try { await fetch('/api/projects/home-e2e', { method: 'DELETE' }); } catch (e) {}
  });
  await waitForServer('the leftover home-e2e to be gone',
    async () => !(await projects()).some(p => /^home-e2e/.test(p.name)));
  await page.fill('#home-newname', 'home-e2e');
  await page.click('#home-create');
  // createProjectHome() is create → openProjectFrom() → newEmptyScene('Main') →
  // clear the name field, and only the FIRST of those satisfies the assertion
  // below. Waiting on PROJ.name alone therefore races the scene swap, and the
  // save two steps down would write `untitled.bscene` — which is exactly what
  // happened the first time this wait was made condition-based. Wait for the
  // last thing the handler does, so the step is over when the handler is.
  await waitFor('the new project to open on a fresh "Main" scene',
    () => PROJ.name === 'home-e2e' && $('home').hidden && !LOCAL.on &&
          sceneName === 'Main' && $('home-newname').value === '');
  const created = await page.evaluate(() => ({
    proj: PROJ.name, hidden: $('home').hidden, local: LOCAL.on,
    brand: document.querySelector('#menubar .brand').textContent,
  }));
  if (created.proj !== 'home-e2e' || !created.hidden || created.local)
    fail('admin create/open: ' + JSON.stringify(created));
  await page.evaluate(() => saveSceneToServer());
  await waitForServer('main.bscene to appear on the server', async () =>
    (await (await page.context().request.get(
      BASE + '/api/scenes?project=home-e2e')).json()).includes('main.bscene'));
  const srvScenes = await (await page.context().request.get(
    BASE + '/api/scenes?project=home-e2e')).json();
  if (!srvScenes.includes('main.bscene')) fail('server save: ' + JSON.stringify(srvScenes));
  ok('admin project created on server; scene saved server-side');

  // ---- 4b. A LOGGED-IN USER CANNOT REACH SOMEBODY ELSE'S PROJECT ----------
  //
  // The sibling that step 2 was always missing. Step 2 proves a GUEST is
  // refused, which was the whole of the old model: logged in or not. BE-38
  // adds a second question to ~30 routes — "is this yours?" — and a route that
  // forgets it fails OPEN. A test that only proves an owner gets in would pass
  // against a server with no ownership checks at all, so this proves the
  // refusal instead, across every shape of route that takes a project:
  // query-string reads, query-string writes, body writes, and the endpoints
  // that resolve the project inside agent_ops rather than in serve.py.
  //
  // The account is created through OPEN REGISTRATION (the design ruling), from the
  // suite, at run time — so this also exercises the registration path and
  // proves a freshly registered account is a plain `user` and not an admin.
  //
  // 'home-e2e' exists at this point and is owned by the admin test account.
  {
    const outsider = await loginAsFreshUser(() => browser.newContext());
    const R = outsider.request;
    const P = 'home-e2e';
    const probes = [
      ['GET  scenes',      () => R.get(`${BASE}/api/scenes?project=${P}`)],
      ['GET  tree',        () => R.get(`${BASE}/api/tree?project=${P}&scene=main.bscene`)],
      ['GET  collections', () => R.get(`${BASE}/api/collections?project=${P}`)],
      ['GET  passets',     () => R.get(`${BASE}/api/passets?project=${P}`)],
      ['GET  roster',      () => R.get(`${BASE}/api/roster_check?project=${P}`)],
      ['PUT  scene',       () => R.put(`${BASE}/api/scenes/main.bscene?project=${P}`,
                                       { data: '<scene/>' })],
      ['POST author',      () => R.post(`${BASE}/api/author`,
                                        { data: { project: P, scene: 'main.bscene', ops: [] } })],
      ['POST scene_new',   () => R.post(`${BASE}/api/scene_new`,
                                        { data: { project: P, name: 'sneaky' } })],
      ['POST publish',     () => R.post(`${BASE}/api/publish`, { data: { project: P } })],
      ['POST build',       () => R.post(`${BASE}/api/build`,
                                        { data: { project: P, scene: 'main.bscene' } })],
      ['POST compile',     () => R.post(`${BASE}/api/compile`,
                                        { data: { project: P, scene: 'main.bscene' } })],
      ['POST simulate',    () => R.post(`${BASE}/api/simulate`,
                                        { data: { project: P, scene: 'main.bscene' } })],
      ['POST render',      () => R.post(`${BASE}/api/render`, { data: { project: P } })],
      ['POST capture',     () => R.post(`${BASE}/api/capture`, { data: { project: P } })],
      ['POST reopen',      () => R.post(`${BASE}/api/projects`, { data: { name: P } })],
      ['DEL  project',     () => R.delete(`${BASE}/api/projects/${P}`)],
    ];
    const leaked = [];
    for (const [label, run] of probes) {
      const st = (await run()).status();
      // 404 (not 403) is the intended answer for "somebody else's project":
      // a 403 would confirm that a project by that name exists, which turns
      // guessing names into a directory of everyone's work. Either refusal is
      // acceptable to this assertion; a 2xx is not.
      if (st < 400) leaked.push(`${label} -> ${st}`);
    }
    if (leaked.length)
      fail("a logged-in non-owner reached another user's project: "
           + leaked.join(', '));
    ok(`non-owner refused on all ${probes.length} project routes`);

    // The box-level capabilities, which are about the machine rather than any
    // project: a plain user may not recompile the engine everyone is running,
    // may not write shared engine source, and may not manage accounts.
    const boxed = [
      ['rebuild',        () => R.post(`${BASE}/api/rebuild`)],
      ['script upload',  () => R.put(`${BASE}/api/scripts/pwn.cpp`, { data: '//x' })],
      ['shared asset',   () => R.put(`${BASE}/api/assets/pwn.bmesh`, { data: 'x' })],
      ['list users',     () => R.get(`${BASE}/api/users`)],
      ['create admin',   () => R.post(`${BASE}/api/users`,
                                      { data: { user: 'mole', pass: 'molepassword1', role: 'admin' } })],
      ['self-promote',   () => R.post(`${BASE}/api/users/role`,
                                      { data: { user: outsider.user, role: 'admin' } })],
      ['steal project',  () => R.post(`${BASE}/api/project_owner`,
                                      { data: { project: P, owner: outsider.user } })],
    ];
    const escalated = [];
    for (const [label, run] of boxed) {
      const st = (await run()).status();
      if (st < 400) escalated.push(`${label} -> ${st}`);
    }
    if (escalated.length)
      fail('a plain user escalated: ' + escalated.join(', '));
    ok(`plain user refused on all ${boxed.length} admin-only capabilities`);

    // …and the same account CAN do all of this in a project of its own, so the
    // refusals above are about ownership and not about the account being
    // broken. Without this control, a server that refused everything would
    // pass every assertion above.
    const own = 'home-e2e-own-' + process.pid;
    const mk = await R.post(`${BASE}/api/projects`, { data: { name: own } });
    const mkBody = await mk.json();
    if (!mk.ok() || mkBody.owner !== outsider.user)
      fail('user could not create their own project: ' + JSON.stringify(mkBody));
    const sn = await R.post(`${BASE}/api/scene_new`,
                            { data: { project: own, name: 'mine' } });
    if (!sn.ok()) fail('owner refused in their own project: ' + sn.status());
    // and it is invisible to the ADMIN's listing only in the sense of being
    // owned elsewhere — admins see everything, which is the documented rule.
    const mineList = await (await R.get(`${BASE}/api/projects`)).json();
    if (!mineList.some(p => p.name === own && p.access === 'owner'))
      fail('own project missing from own listing');
    if (mineList.some(p => p.name === P))
      fail("another user's project appeared in the listing: " + P);
    await R.delete(`${BASE}/api/projects/${own}`);
    ok('same user creates, authors in, lists and deletes their OWN project');
    await outsider.context.close();
  }

  // ---- 5. rename + delete from home ----------------------------------------
  await page.evaluate(() => showHome());
  page.once('dialog', d => d.accept('home-e2e-b'));
  await page.evaluate(() => renameProjectHome('home-e2e'));
  await waitForServer('the rename to land server-side',
    async () => (await projects()).some(p => p.name === 'home-e2e-b'));
  page.once('dialog', d => d.accept('home-e2e-b'));
  await page.evaluate(() => deleteProjectHome('server', 'home-e2e-b'));
  await waitForServer('the delete to land server-side',
    async () => !(await projects()).some(p => /^home-e2e/.test(p.name)));
  const gone = await (await page.context().request.get(
    BASE + '/api/projects')).json();
  if (gone.some(p => /^home-e2e/.test(p.name))) fail('rename/delete: ' + JSON.stringify(gone));
  ok('project rename + delete from home page work');

  // ---- 6. logout, install the fake FS, go guest-local ----------------------
  await page.click('#logout-btn');
  // doLogout() ends in refreshSession() + showHome(); both are observable.
  await waitFor('the logout to take effect',
    () => SESSION.role === 'guest' && !$('home').hidden);
  const unauthBefore = unauth.length;      // gated calls before guest phase are fine
  await page.evaluate(() => {
    function fakeFS(name) {
      const dir = {
        kind: 'directory', name, _files: new Map(), _dirs: new Map(),
        async *entries() {
          for (const [n, d] of dir._dirs) yield [n, d];
          for (const n of dir._files.keys()) yield [n, fileHandle(dir, n)];
        },
        async getDirectoryHandle(n, o) {
          if (!dir._dirs.has(n)) {
            if (!o || !o.create) throw new DOMException('not found', 'NotFoundError');
            dir._dirs.set(n, fakeFS(n));
          }
          return dir._dirs.get(n);
        },
        async getFileHandle(n, o) {
          if (!dir._files.has(n)) {
            if (!o || !o.create) throw new DOMException('not found', 'NotFoundError');
            dir._files.set(n, new Blob([]));
          }
          return fileHandle(dir, n);
        },
        async removeEntry(n) { dir._dirs.delete(n); dir._files.delete(n); },
        async requestPermission() { return 'granted'; },
      };
      const fileHandle = (d, n) => ({
        kind: 'file', name: n,
        async getFile() { return new File([d._files.get(n)], n); },
        async createWritable() {
          const chunks = [];
          return { async write(x) { chunks.push(x); },
                   async close() { d._files.set(n, new Blob(chunks)); } };
        },
      });
      return dir;
    }
    window.__fakeRoot = fakeFS('family-projects');
    window.showDirectoryPicker = async () => window.__fakeRoot;
    window.open = () => null;               // guest build opens a tab — mute it
  });
  await page.click('#home-localbtn');
  await waitFor('the local folder to be adopted',
    () => /LOCAL PROJECTS/.test($('home-projhead').textContent));
  const localHead = await page.evaluate(() => $('home-projhead').textContent);
  if (!/LOCAL PROJECTS/.test(localHead)) fail('local head: ' + localHead);
  ok('guest picked a local folder; home lists local projects');

  // ---- 7. guest create + save + compile — all into the local folder --------
  await page.fill('#home-newname', 'space-camp');
  await page.click('#home-create');
  await waitFor('the guest project to open on a fresh "Main" scene',
    () => PROJ.name === 'space-camp' && LOCAL.on && SESSION.role === 'guest' &&
          sceneName === 'Main' && $('home-newname').value === '');
  const g = await page.evaluate(() => ({ proj: PROJ.name, local: LOCAL.on, role: SESSION.role }));
  if (g.proj !== 'space-camp' || !g.local || g.role !== 'guest')
    fail('guest create: ' + JSON.stringify(g));
  await page.evaluate(() => saveSceneToServer());        // branches to local
  await page.evaluate(() => compileOnServer());          // client-side .bsb
  await waitFor('the .bscene and .bsb to be written into the fake folder', () => {
    const scenes = window.__fakeRoot._dirs.get('space-camp')?._dirs.get('scenes');
    if (!scenes) return false;
    const b = scenes._files.get('main.bscene'), c = scenes._files.get('main.bsb');
    return !!b && b.size > 50 && !!c && c.size > 20;
  });
  const files = await page.evaluate(async () => {
    const proj = window.__fakeRoot._dirs.get('space-camp');
    const scenes = proj._dirs.get('scenes');
    const out = {};
    for (const [n, b] of scenes._files) out[n] = b.size;
    return out;
  });
  if (!(files['main.bscene'] > 50)) fail('local .bscene missing: ' + JSON.stringify(files));
  if (!(files['main.bsb'] > 20)) fail('local .bsb missing: ' + JSON.stringify(files));
  ok(`guest scene + compile landed locally: ${JSON.stringify(files)}`);

  // ---- 8. guest build: anon server compute, output into local dist/ --------
  await page.evaluate(() => buildGame());
  await page.waitForFunction(async () => {
    const proj = window.__fakeRoot._dirs.get('space-camp');
    const dist = proj._dirs.get('dist');
    return dist && dist._files.get('main.html') && dist._files.get('main.html').size > 500000;
  }, null, { timeout: 120000 });
  const dist = await page.evaluate(() => {
    const d = window.__fakeRoot._dirs.get('space-camp')._dirs.get('dist');
    return { size: d._files.get('main.html').size };
  });
  ok(`guest build → local dist/main.html (${(dist.size / 1024 / 1024).toFixed(1)} MB, server kept nothing)`);

  // nothing anon-built may appear in server projects (fresh admin peek —
  // the page itself stays logged out)
  await login(page.context().request);
  const leak = await page.context().request.get(BASE + '/api/projects');
  const leakList = await leak.json();
  await page.context().request.post(BASE + '/api/logout');
  if (leakList.some(p => p.name === 'space-camp')) fail('guest project leaked to server!');
  ok('guest project never touched server storage');

  // ---- 9. guest reload from the local folder --------------------------------
  await page.evaluate(() => loadServerScene('main.bscene'));   // local branch
  await waitFor('the reloaded local scene to populate',
    () => Module._bliss_object_count() >= 2);
  // the saved empty project scene holds 2 top-level camera objects (there is
  // no visible root object anymore)
  const count = await page.evaluate(() => Module._bliss_object_count());
  if (count < 2) fail('local scene reload: ' + count);
  ok('guest scene reloads from the local folder');

  const newUnauth = unauth.slice(unauthBefore);
  if (newUnauth.length) fail('guest phase hit gated endpoints: ' + newUnauth.join(', '));
  ok('guest phase made zero unauthorized server calls');

  if (errors.length) fail('page errors: ' + errors.join(' | '));
  console.log('E2E HOME/AUTH/LOCAL: ALL PASS');
  await browser.close();
  process.exit(0);
})();
