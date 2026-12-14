// E2E: the ENGINE PROGRAMMER loop.
//
// "If an engine issue exists, the engine programmer should be able to edit the
// engine code directly and validate it by running the editor, loading up a
// scene where the bug exists, and testing it."
//
// This drives that loop for real: edit a C++ built-in component's FieldDef
// default, hit the editor's own "Rebuild Engine" button (POST /api/rebuild →
// cmake --build build/web, the same thing the human clicks), let the editor
// reload onto the fresh wasm, open a project scene, attach the component to an
// object and read the new default straight out of the engine.
//
// The source edit is ALWAYS reverted and rebuilt back, pass or fail (finally),
// and the revert is asserted — the tree must be identical afterwards.
const { chromium } = require('playwright');
const fs = require('fs');
const path = require('path');

const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
sweepScratch();
const scratch = cloneProject('sample', 'engineer');
process.on('exit', () => scratch.cleanup());
const PROJECT = scratch.name;
// An engine built-in, in the shell: Collider.radius's attach-time default.
const SRC = path.join(__dirname, '..', 'shell', 'main.cpp');
const OLD_LINE = '    { "radius", 1000, 1, 100000, 100 },';
const NEW_LINE = '    { "radius", 1300, 1, 100000, 100 },';
const OLD_DEF = 1000, NEW_DEF = 1300;

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error') errors.push('console: ' + m.text()); });

  const api = page.context().request;
  await login(api);

  const ORIGINAL = fs.readFileSync(SRC, 'utf8');
  const ok = msg => console.log('  ok — ' + msg);
  let failure = null;
  const fail = msg => { throw new Error(msg); };

  // open a project scene and report Collider.radius's default, read
  // from a component attached to a FRESH object (so it is the FieldDef's
  // default, not a value the scene happened to store)
  const defaultOnFreshObject = async () => {
    await page.goto(BASE + '/editor.html');
    await page.waitForSelector(`[data-open="${PROJECT}"]`, { timeout: 20000 });
    await page.click(`[data-open="${PROJECT}"]`);
    await page.waitForFunction(n => typeof PROJ !== 'undefined' &&
      PROJ.name === n && engineReady, PROJECT, { timeout: 30000 });
    await page.click('#m-file > button');
    await page.click('[data-srvscene="courtyard.bscene"]');
    await page.waitForFunction(() =>
      UTF8ToString(Module._bliss_scene_name()) === 'Courtyard',
      null, { timeout: 20000 });
    await page.waitForTimeout(400);
    return page.evaluate(() => {
      const t = compId('Collider');
      if (t < 0) return { err: 'Collider not registered' };
      const e = Module._bliss_object_new(-1);
      Module.ccall('bliss_object_set_name', null, ['string', 'number'],
                   ['e2e probe', e]);
      if (Module._bliss_attach(t, e) < 0) return { err: 'attach failed' };
      const v = Module._bliss_comp_get(t, e, 0);
      // the inspector's generated field must show the same number
      Module._bliss_select_single(e); pollSelection(true);
      const inp = document.querySelector(
        `input[type=number].compfield[data-c="${t}"][data-f="0"]`);
      const shown = inp ? +inp.value : null;
      Module._bliss_object_destroy(e);
      refreshStructure();
      return { v, shown, schema: (GAME_COMPONENTS.find(c => c.id === t)
                                  .fields[0] || {}).name };
    });
  };

  try {
    // ---- 1. baseline: the engine as committed -----------------------------
    if (!ORIGINAL.includes(OLD_LINE))
      fail(`shell/main.cpp no longer contains the line under test:\n${OLD_LINE}`);
    const before = await defaultOnFreshObject();
    if (before.err) fail(before.err);
    if (before.v !== OLD_DEF)
      fail(`baseline Collider.radius default is ${before.v}, expected ${OLD_DEF}`);
    if (before.shown !== OLD_DEF / 1000)
      fail(`inspector shows ${before.shown} for the baseline default`);
    ok(`baseline: a freshly attached Collider reads radius=${before.v} ` +
       `(inspector: ${before.shown})`);

    // ---- 2. the engineer edits ENGINE C++ ---------------------------------
    // (a human would do this in their editor; the test does the same write)
    fs.writeFileSync(SRC, ORIGINAL.replace(OLD_LINE, NEW_LINE));
    if (fs.readFileSync(SRC, 'utf8') === ORIGINAL) fail('the source edit did not apply');
    ok(`engine edit: Collider.radius default ${OLD_DEF} → ${NEW_DEF} ` +
       'in shell/main.cpp');

    // ---- 3. rebuild FROM THE EDITOR ---------------------------------------
    // Console tab ▸ "Rebuild Engine" — the real button, which POSTs
    // /api/rebuild (cmake --build build/web) and reloads the page onto the
    // fresh wasm when it succeeds.
    await page.click('[data-tab="console"]');
    await page.waitForSelector('#rebuild-btn:not([hidden])', { timeout: 10000 });
    const nav = page.waitForNavigation({ waitUntil: 'load', timeout: 300000 });
    await page.click('#rebuild-btn');
    await nav;
    ok('Console ▸ Rebuild Engine rebuilt the engine and reloaded the editor');

    // ---- 4. the new engine behaviour is visible in the editor -------------
    const after = await defaultOnFreshObject();
    if (after.err) fail(after.err);
    if (after.v !== NEW_DEF)
      fail(`after the rebuild the default is ${after.v}, expected ${NEW_DEF}`);
    if (after.shown !== NEW_DEF / 1000)
      fail(`the inspector still shows ${after.shown} after the rebuild`);
    ok(`project scene reopened on the new build: Collider.radius ` +
       `default is ${after.v} (inspector: ${after.shown}) — the C++ edit is live`);

    const real = errors.filter(e => !e.includes('favicon') &&
                                    !e.includes('Failed to load resource'));
    if (real.length) fail('page errors:\n' + real.join('\n'));
    ok('no console/page errors');
  } catch (e) {
    failure = e;
  } finally {
    // ---- 5. ALWAYS put the engine back ------------------------------------
    fs.writeFileSync(SRC, ORIGINAL);
    let rb = { ok: false, log: '' };
    try {
      // A full emscripten rebuild is well past Playwright's 30s request
      // default — the button path above already allows 300s for exactly this.
      // The restore was timing out and failing an otherwise green run.
      rb = await (await api.post(BASE + '/api/rebuild', { timeout: 300000 })).json();
    } catch (e) { rb = { ok: false, log: e.message }; }
    const restored = fs.readFileSync(SRC, 'utf8') === ORIGINAL;
    if (!restored) {
      console.error('FAIL: shell/main.cpp was NOT restored');
      process.exitCode = 1;
    } else if (!rb.ok) {
      console.error('FAIL: rebuild back to the original engine failed:\n' +
                    (rb.log || '').split('\n').slice(-8).join('\n'));
      process.exitCode = 1;
    } else {
      // prove the restore reached the wasm the editor serves
      const back = await defaultOnFreshObject().catch(e => ({ err: e.message }));
      if (back.err || back.v !== OLD_DEF) {
        console.error(`FAIL: restored engine reports radius default ` +
                      `${back.v || back.err}, expected ${OLD_DEF}`);
        process.exitCode = 1;
      } else {
        ok(`restored: shell/main.cpp back to its committed text, engine rebuilt, ` +
           `default is ${back.v} again`);
      }
    }
    await browser.close();
  }
  if (failure) { console.error('FAIL: ' + failure.message); process.exit(1); }
  if (process.exitCode) process.exit(process.exitCode);
  console.log('PASS');
})();
