// E2E: A PAGE LEFT OPEN ACROSS A RELEASE (docs/shipping.md ▸ A page open across a release).
//
//   BLISS_CHROMIUM=<edge> node tests/e2e_stale_bundle.js
//
// Exports the fixture project twice, the second time with another scene in "hall" (BLISS_EXPORT_ENGINE, a
// FIXTURE build: its page hook autosaves), boots the first from a plain static server, puts the second in its
// place as a release does, and then asks the open page for the scene it has not read:
//   * the same input exports the same names; pack_salt changes every pack's name and nothing else;
//   * the engine is never given another build's bytes: the load fails, the world is untouched (its tick hash,
//     its objects), and so is a save already in the store;
//   * the notice comes up over the page with the pointer let go, can be clicked, takes the keys from the game
//     and never reloads by itself; "Save and reload" writes the save and arrives in the new release; a store that
//     refuses the write is said so, and the page stays;
//   * a pack missing for a moment, a host answering 500, or a pack served empty, is not a release: no notice, and
//     what it held loads once the host sends it.
// Every wait is on a condition, except the one that shows nothing happens by itself.
'use strict';
const fs = require('fs');
const os = require('os');
const path = require('path');
const { spawnSync } = require('child_process');
const { chromium } = require('playwright');
const { cloneProject } = require('./lib/scratch_project.js');
const { bundleDirFile } = require('../tools/export_static.js');
const { startStaticServer } = require('../tools/static_server.js');

const ENGINE = path.resolve(process.env.BLISS_EXPORT_ENGINE || path.join(__dirname, '..', 'build', 'web-fx'));
const HALL = 'published/hall.bsb', W = { timeout: 60000 };
const ok = m => console.log('  ok — ' + m);
const check = (c, m) => { if (!c) throw new Error(m); };

(async () => {
  const proj = cloneProject('sample', 'stale');
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), 'bliss-e2e-stale-'));
  let browser = null;
  const servers = [];
  try {
    // ---- the exports (each in a process of its own) ----
    const pjPath = path.join(proj.dir, 'project.json'), hall = path.join(proj.dir, 'scenes', 'hall.bscene');
    const setExport = ex => { const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8')); pj.export = ex; fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2) + '\n'); };
    const make = (name, ...more) => {
      const out = path.join(tmp, name);
      const r = spawnSync(process.execPath, [path.join(__dirname, '..', 'tools', 'export_static.js'), '--project', proj.name,
                                             '--engine-dir', ENGINE, '--out', out, ...more], { encoding: 'utf8' });
      check(r.status === 0, `export ${name}: ${r.stdout}${r.stderr}`);
      return out;
    };
    const dirOf = b => JSON.parse(fs.readFileSync(bundleDirFile(b), 'utf8'));
    // the hall in a pack of its own, read by no boot (without Range, a pack a boot reads is in memory whole)
    const ex = { first_load: 'first_load.json' };
    setExport({ title: 'Release A' });
    const probe = dirOf(make('probe', '--no-gzip'));
    fs.writeFileSync(path.join(proj.dir, 'first_load.json'), JSON.stringify({ files: Object.keys(probe.files).filter(f => f !== HALL) }));
    setExport({ ...ex, title: 'Release A' });
    // (uncompressed members: another build's bytes are then read without any error, the worst case)
    const a = make('a', '--no-gzip'), again = make('again', '--no-gzip');
    check(path.basename(bundleDirFile(a)) === path.basename(bundleDirFile(again)), 'the same input exported other names');
    setExport({ ...ex, title: 'Release A', pack_salt: 'two' });
    const salted = make('salted', '--no-gzip');
    const da = dirOf(a), ds = dirOf(salted);
    check(da.packs.length === ds.packs.length && !ds.packs.some(p => da.packs.includes(p)), 'pack_salt left a pack with its name');
    check(JSON.stringify(da.files) === JSON.stringify(ds.files), 'pack_salt changed the members');
    da.packs.forEach((p, i) => check(fs.statSync(path.join(a, p)).size === da.sizes[i], `${p}: not the size listed`));
    setExport({ ...ex, title: 'Release B' });
    const keep = fs.readFileSync(hall);
    fs.copyFileSync(path.join(proj.dir, 'scenes', 'music_room.bscene'), hall);
    const b = make('b', '--no-gzip');
    fs.writeFileSync(hall, keep);
    const db = dirOf(b);
    check(da.packs[da.files[HALL][0]] !== db.packs[db.files[HALL][0]], 'release B has the same pack: the test proves nothing');
    ok(`exports: the same input, the same names; a salt renames all ${da.packs.length} packs and moves no member`);

    browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
    // release A, booted; go(mode) then changes what the host serves
    const open = async ({ range = true, init = null, root = a } = {}) => {
      const live = fs.mkdtempSync(path.join(tmp, 'live-'));
      const put = from => { for (const f of fs.readdirSync(live)) fs.rmSync(path.join(live, f), { recursive: true, force: true }); fs.cpSync(from, live, { recursive: true }); };
      put(root);
      const host = { answer: null };
      const srv = await startStaticServer({ root: live, range, answer: p => host.answer && host.answer(p) });
      servers.push(srv);
      const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 } });
      // (the pointer lock is a stand-in: a real one would take the desktop's own pointer)
      await ctx.addInitScript(() => {
        let el = null;
        const tell = () => document.dispatchEvent(new Event('pointerlockchange'));
        Object.defineProperty(Document.prototype, 'pointerLockElement', { get: () => el, configurable: true });
        Element.prototype.requestPointerLock = function () { el = this; setTimeout(tell, 0); return Promise.resolve(); };
        Document.prototype.exitPointerLock = function () { if (el) { el = null; setTimeout(tell, 0); } };
      });
      if (init) await ctx.addInitScript(init);
      const page = await ctx.newPage();
      await page.goto(srv.url + '?lock=1');
      await page.waitForFunction(() => typeof Module === 'object' && Module._bliss_current_tick && inGame && Module._bliss_current_tick() > 10, null, W);
      return { page, srv, host, put, close: () => ctx.close() };
    };
    // a game that wants the pointer, and goes on wanting it: the shell takes the lock, and takes it back when it can
    const wantLock = async p => {
      await p.evaluate(() => { Module._bliss_pointer_lock_wanted = () => 1; PLOCK.gesture = performance.now(); });
      await p.waitForFunction(() => document.pointerLockElement === canvas, null, W);
    };
    // the shell's own additive load of "hall", with the world held still around it
    const loadHall = p => p.evaluate(async () => {
      Module._bliss_set_sim_paused(1);
      const look = () => [Module._bliss_object_count(), Module._bliss_state_hash_hi(), Module._bliss_state_hash_lo()].join(' ');
      const before = look();
      await sceneRequestApply([{ op: 1, name: 'hall' }]);
      const after = look();
      Module._bliss_set_sim_paused(0);
      return { same: before === after, before, after };
    });
    const shown = p => p.evaluate(() => BlissDiag.shown);

    // ---- 0. nothing released: it loads ----
    { const t = await open(); const r = await loadHall(t.page); check(!r.same, 'the hall did not load from its own release'); await t.close(); }

    // ---- 1. released: never B's bytes, the world and the save untouched, the notice ----
    for (const [range, mode] of [[true, 'release B'], [false, 'release B'], [true, 'its packs answered by a page']]) {
      const t = await open({ range });
      const p = t.page;
      // a save in the store, and what it holds
      await p.evaluate(() => { const b = Module._bliss_save_io_buffer(5); Module.HEAPU8.set([1, 2, 3, 4, 5], b); Module.ccall('bliss_save_write_buffer', 'number', ['string', 'string'], ['slot1', 'before']); });
      await p.waitForFunction(() => Module.ccall('bliss_save_status', 'number', ['string'], ['slot1']) === 2, null, W);
      if (mode === 'release B') t.put(b);
      else { const gone = new Set([...da.packs, 'data/' + path.basename(bundleDirFile(a))].map(x => '/' + x)); t.host.answer = q => (gone.has(q) ? { status: 200, body: '<html>not here</html>' } : null); }
      await p.evaluate(() => { window.__here = 1; });
      await wantLock(p);
      const r = await loadHall(p);
      check(r.same, `${mode}, range ${range}: the world changed (${r.before} -> ${r.after})`);
      check(await shown(p) === 'build-gone', `${mode}, range ${range}: no notice (${await shown(p)})`);
      const save = await p.evaluate(() => { const n = Module.ccall('bliss_save_read_buffer', 'number', ['string'], ['slot1']); return [...Module.HEAPU8.slice(Module._bliss_save_io_data(), Module._bliss_save_io_data() + n)].join(); });
      check(save === '1,2,3,4,5', `${mode}: the save is ${save}`);
      ok(`${mode}, range ${range}: the scene is refused, the world and the save are as they were, the notice is up`);
      await t.close();
    }

    // ---- 2. the notice itself ----
    {
      const t = await open();
      const p = t.page;
      t.put(b);
      await p.evaluate(() => { window.__here = 1; window.__keys = 0; addEventListener('keydown', () => window.__keys++); });
      await wantLock(p);
      await loadHall(p);
      await p.waitForFunction(() => document.pointerLockElement === null, null, W);
      const top = await p.evaluate(() => [...document.querySelectorAll('#bliss-diag button')].map(x => { const q = x.getBoundingClientRect();
        return [x.dataset.action, document.elementFromPoint(q.x + q.width / 2, q.y + q.height / 2) === x]; }));
      check(top.length >= 3 && top.every(x => x[1]), 'a button is covered: ' + JSON.stringify(top));
      await p.keyboard.press('KeyW');
      check(await p.evaluate(() => window.__keys) === 0, 'a key went on to the game');
      await p.waitForTimeout(3000);
      check(await p.evaluate(() => window.__here) === 1 && await shown(p) === 'build-gone', 'the page did not wait for the player');
      check(await p.evaluate(() => document.pointerLockElement) === null, 'the pointer was taken back under the notice');
      if (process.env.STALE_SHOT) await p.screenshot({ path: process.env.STALE_SHOT });
      // a store that refuses the write
      await p.evaluate(() => { window.__filesFail = 'QuotaExceededError'; });
      await p.click('#bliss-diag button[data-action=save]');
      await p.waitForFunction(() => /could not be saved/.test((document.getElementById('bliss-diag') || {}).textContent || ''), null, W);
      check(await p.evaluate(() => window.__here) === 1, 'reloaded without a save');
      ok('the notice: the pointer is let go, its buttons can be clicked, the game hears no key, nothing reloads by itself, a save that fails is said so and the page stays');
      // ...and one that takes it
      // (the game is asked once: by the button, and not again by the page going away)
      await p.evaluate(() => { window.__filesFail = ''; const now = Module._bliss_page_save_asked; sessionStorage.setItem('asked', 0);
        Module._bliss_page_save_asked = () => { sessionStorage.setItem('asked', +sessionStorage.getItem('asked') + 1); now(); }; });
      await p.waitForTimeout(600);                                  // (the notice ignores its first half second)
      await Promise.all([p.waitForNavigation({ timeout: 60000 }), p.click('#bliss-diag button[data-action=save]')]);
      await p.waitForFunction(() => typeof Module === 'object' && Module._bliss_current_tick && Module._bliss_current_tick() > 5, null, W);
      const now = await p.evaluate(() => ({ title: document.title, asked: sessionStorage.getItem('asked'), files: [...Array(Module._bliss_files_total()).keys()].map(i => UTF8ToString(Module._bliss_file_name_at(i))) }));
      check(now.title === 'Release B' && now.asked === '1' && now.files.includes('autosave.sav'), 'after the reload: ' + JSON.stringify(now));
      check(!(await loadHall(p)).same && await shown(p) === null, 'release B does not load its own hall');
      ok('Save and reload: the game\'s save is in the store, and the page is the new release');
      await t.close();
    }

    // ---- 2b. Keep playing: the notice goes, the game has the pointer again, and it is not told twice ----
    {
      const t = await open();
      const p = t.page;
      t.put(b);
      await wantLock(p);
      await loadHall(p);
      await p.waitForTimeout(600);
      await p.click('#bliss-diag button[data-action=continue]');
      await p.waitForFunction(() => document.pointerLockElement === canvas && BlissDiag.shown === null, null, W);
      check((await loadHall(p)).same && await shown(p) === null, 'the player was told twice');
      ok('Keep playing: the notice goes, the pointer is the game\'s again, and a later failed load says nothing more');
      await t.close();
    }

    // ---- 3. not a release ----
    {
      const t = await open();
      const pack = '/' + da.packs[da.files[HALL][0]];
      let no = 1;
      t.host.answer = q => (q === pack && no-- > 0 ? { status: 404 } : null);
      check(!(await loadHall(t.page)).same && await shown(t.page) === null, 'a pack missing once: it did not load, or a notice came up');
      await t.close();
      const u = await open();
      u.host.answer = q => (q === pack ? { status: 500 } : null);
      check((await loadHall(u.page)).same && await shown(u.page) === null, 'a host answering 500 was taken for a release');
      u.host.answer = null;
      await u.page.waitForFunction(() => BLISS_STATIC_STATS.packsBack > 0, null, W);      // (asked for in the background)
      check(!(await loadHall(u.page)).same, 'the pack was not asked for again once the host recovered');
      ok('a pack missing for a moment loads on the next try; HTTP 500 fails without a notice, and loads once the host recovers');
      await u.close();
    }
    // ---- 4. packs served empty for a while (a host not ready with a fresh file): no notice, the rest of the game
    // goes on loading, and what they held comes back by itself, with no reload ----
    {
      const t = await open();
      const p = t.page;
      const mesh = Object.keys(da.files).find(f => f.endsWith('.bmesh')), clip = 'audio/ui_click.wav';
      check(mesh && da.files[clip], 'the fixture has no mesh or clip');
      const name = path.basename(mesh, '.bmesh'), empty = new Set([mesh, clip].map(f => '/' + da.packs[da.files[f][0]]));
      let asked = 0;
      t.host.answer = q => (empty.has(q) && ++asked ? { status: 200, body: '' } : null);
      // as when its room first wants it; the page's own slow retry put out of the way, so that only the pack's return is seen
      await p.evaluate(([n, c]) => { STREAM.retryMs = 1e9; delete meshIds[n]; STREAM.state.delete('1:' + n);
        fetch(c).catch(() => AUDIO.clips.set('ui_click', null)); }, [name, clip]);
      await p.waitForFunction(n => (STREAM.state.get('1:' + n) || {}).failed && AUDIO.clips.get('ui_click') === null, name, { timeout: 90000 });
      const t0 = Date.now();
      await p.evaluate(m => fetch(m).catch(() => 0), mesh);
      check(Date.now() - t0 < 500, 'a read of a pack known not to be ready waited ' + (Date.now() - t0) + ' ms');
      check(await shown(p) === null, 'an empty pack raised the notice');
      t.host.answer = null;
      await p.waitForFunction(n => meshIds[n] !== undefined && !AUDIO.clips.has('ui_click'), name, { timeout: 90000 });
      check(await shown(p) === null, 'the packs came back with a notice');
      ok(`packs served empty (${asked} answers): no notice, reads of them fail at once, and the mesh and the clip come back by themselves`);
      // a map that failed: the material that names it is loaded again, and no other
      const left = await p.evaluate(() => {
        STREAM.defs.set('t_a', { base_map: 'a.png' }); STREAM.defs.set('t_b', { normal_maps: ['b0.png', 'b1.png'] }); STREAM.defs.set('t_c', { orm_map: 'c.png' });
        for (const n of ['t_a', 't_b', 't_c']) STREAM.state.set('0:' + n, { promise: Promise.resolve(false), tries: 0, retryAt: 0 });
        dispatchEvent(new CustomEvent('bliss:pack-back', { detail: { files: ['published/assets/a.png', 'published/assets/b1.png'] } }));
        return ['t_a', 't_b', 't_c'].filter(n => STREAM.state.has('0:' + n));
      });
      check(left.join() === 't_c', 'a map that came back: still remembered as loaded: ' + left);
      await t.close();
      // ...and on a host without Range, where a whole pack is one answer
      const u = await open({ range: false });
      const pack = '/' + da.packs[da.files[HALL][0]];
      u.host.answer = q => (q === pack ? { status: 200, body: '' } : null);
      check((await loadHall(u.page)).same && await shown(u.page) === null, 'no Range: an empty pack was taken for a scene, or raised the notice');
      u.host.answer = null;
      await u.page.waitForFunction(() => BLISS_STATIC_STATS.packsBack > 0, null, W);
      check(!(await loadHall(u.page)).same, 'no Range: the pack came back and its scene did not load');
      ok('the same on a host without Range; and a map that comes back has its material loaded again');
      await u.close();
    }
    console.log('E2E stale bundle: ALL PASS');
  } catch (e) { console.error('FAIL: ' + (e && e.stack || e)); process.exitCode = 1; }
  finally {
    if (browser) await browser.close().catch(() => {});
    for (const s of servers) await s.close();
    proj.cleanup();
    fs.rmSync(tmp, { recursive: true, force: true, maxRetries: 10, retryDelay: 200 });
  }
  process.exit(process.exitCode || 0);
})();
