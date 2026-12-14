// E2E: A STANDALONE BUILD IS ACTUALLY STANDALONE — art and sound included.
//
// WHY THIS SUITE EXISTS
//
// tools/build_game.py promises "one self-contained .html … it needs nothing
// else". That was true of a 3D game and quietly false of a 2D one: meshes and
// scenes were embedded, sprites were not mentioned in the builder at all, and a
// built page still fetched `sprites/<name>.png` RELATIVE to wherever it was
// served from. Audio had the same shape. So the same file rendered its sprites
// out of build/web/ — where a publish had staged them for other reasons — and
// nothing out of /api/dist/, with a 400 on every texture.
//
// One file, two behaviours, decided by a directory the file was never told
// about. That is exactly the kind of bug that a passing test suite can coexist
// with for a long time, because every existing suite happened to load the game
// from somewhere the assets were.
//
// So the assertion here is not "the builder emitted a BLISS_EMBEDDED_SPRITES
// key" — that is checking our own homework. It is:
//
//   * serve the built file from a URL WHERE NO SPRITE OR AUDIO DIRECTORY
//     EXISTS (/api/dist/ serves a single .html and nothing beside it), and
//   * assert that not one request for sprites/ or audio/ was made at all, and
//   * assert the sprites are on the glass IN THEIR OWN COLOURS, by sampling
//     the canvas, and
//   * assert the music is audible, by the voice counters: the scene carries its
//     own looping AudioSource.
//
// The page is built from the fixture project (tests/fixtures/projects/sample):
// its courtyard has sixteen full-colour "tile" sprites and a looping track.
//
// AND IT PROVES THE TEST CAN FAIL. A second build is made deliberately WITHOUT
// --sprites/--audio, served from the same place, and the same checks are run
// against it expecting the opposite result. A packaging test that has never
// been shown to fail is a test that might be asserting nothing; this one
// reproduces the original bug on demand and requires it to still be a bug.
'use strict';
const fs = require('fs');
const path = require('path');
const cp = require('child_process');
const { chromium } = require('playwright');
const { BASE, REPO, SINGLE, shotPath } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');
const { projectDir } = require('../tools/projects_dir.js');   // wherever the project lives

sweepScratch();
const scratch = cloneProject('sample', 'standalone');
process.on('exit', () => scratch.cleanup());
const PROJECT = scratch.name;
const SCENE = 'courtyard';
// Sixteen tiles plus the marker. Anything near zero means nothing was drawn.
const MIN_SPRITES = 16;

let failures = 0;
const ok = m => console.log('  ok  ' + m);
function bad(m) { failures++; console.error('  FAIL  ' + m); }

function die(m) { console.error('FAIL: ' + m); process.exit(1); }

(async () => {
  // ---- 1. build the standalone, through the server's own endpoint ----------
  // Through the API rather than by shelling out to build_game.py directly,
  // because the thing under test includes WHAT THE SERVER PASSES. A builder
  // that accepts --sprites and a server that never sends any is the same empty
  // empty page with a nicer excuse.
  // ONE browser context for everything, and the login goes through ITS request
  // object rather than a standalone one. That is not tidiness: the session
  // cookie is HttpOnly, so the only way a PAGE ends up authenticated is by
  // sharing the context's cookie jar. Logging in on a separate API context
  // builds the game happily and then serves the page `{"error":"login
  // required"}`, which arrives as "the engine never booted".
  // the suite's one answer to "which browser" (BLISS_CHROMIUM), like every other suite
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const ctx = await browser.newContext({ viewport: { width: 1400, height: 900 } });
  const api = ctx.request;
  await login(api, BASE);
  console.log('[build] bundling ' + PROJECT + '/' + SCENE + ' …');
  const r = await api.post(BASE + '/api/build',
                           { data: { project: PROJECT, scene: SCENE + '.bscene' },
                             timeout: 300000 });
  const j = await r.json();
  if (!j.ok) die('/api/build failed: ' + JSON.stringify(j).slice(0, 600));
  ok(`built ${j.out} via /api/build`);

  const distDir = projectDir(PROJECT, 'dist');
  const builtPath = path.join(distDir, path.basename(j.out));
  const builtBytes = fs.statSync(builtPath).size;

  // The built page must not merely CONTAIN the packs; it must contain them and
  // still work. This is the cheap half of that and it localises a failure fast.
  const head = fs.readFileSync(builtPath, 'utf8').slice(0, 4 * 1024 * 1024);
  for (const key of ['BLISS_EMBEDDED_SPRITES', 'BLISS_EMBEDDED_AUDIO'])
    if (!head.includes(key)) bad(`the built page has no ${key}`);
  ok(`built page is ${(builtBytes / 1048576).toFixed(1)} MB and declares both packs`);

  // ---- 2. the CONTROL: the same build with the packs left out --------------
  // Made here, by the same builder, so it cannot drift from the real one.
  const ctlName = SCENE + '-nopack.html';
  const ctl = cp.spawnSync('python', [
    'tools/build_game.py', SINGLE, 'shell/editor.html',
    path.join(distDir, ctlName),
    '--start', SCENE,
    '--scenes', projectDir(PROJECT, 'scenes', SCENE + '.bsb'),
    '--project-json', projectDir(PROJECT, 'project.json'),
  ], { cwd: REPO, encoding: 'utf8', timeout: 300000 });
  if (ctl.status !== 0)
    die('control build failed: ' + (ctl.stdout || '') + (ctl.stderr || ''));
  ok('control build (no --sprites, no --audio) made with the same builder');

  try {
    const real = await inspect(ctx, ctlUrl(path.basename(j.out)), 'packed');
    const ctlRes = await inspect(ctx, ctlUrl(ctlName), 'control');

    // ---- 3. the packed build: everything on the glass, nothing off-page ----
    if (real.pageErrors.length)
      bad('page errors in the packed build: ' + real.pageErrors.join(' | '));
    if (real.assetRequests.length)
      bad('the packed build still went to the network for its assets: ' +
          real.assetRequests.slice(0, 8).join(', ') +
          ' — an embedded pack that is still fetched is not embedded');
    else
      ok('not one request for sprites/ or audio/ — the page carried them');

    if (real.sprites < MIN_SPRITES)
      bad(`only ${real.sprites} sprites emitted; the scene should draw at least ` +
          `${MIN_SPRITES}. The scene did not build.`);
    else ok(`scene built: ${real.sprites} sprites emitted`);

    for (const s of real.samples) {
      if (s.error) { bad(`${s.name}: ${s.error}`); continue; }
      if (s.dist > 24)
        bad(`${s.name} drawn as rgb(${s.got}) against art rgb(${s.src}) — ` +
            `distance ${s.dist.toFixed(0)} over ${s.n} tiles`);
      else
        ok(`${s.name} is on the glass in its own colour: rgb(${s.got}) vs art ` +
           `rgb(${s.src}), distance ${s.dist.toFixed(1)} (median of ${s.n})`);
    }

    // ---- 4. the music -----------------------------------------------------
    // The scene authors one looping AudioSource on the music bus with
    // play_on_start. Nothing switches it on; it is a property of the scene, and
    // that is the whole mechanism by which a game's tracks follow its screens.
    // Two counters, because they answer different questions: `voices`
    // is "did anything ever start", `loops` is "is the track playing NOW".
    if (real.audio.voices < 1)
      bad('no voice ever started in the packed build — the music is silent');
    else ok(`music started: ${real.audio.voices} voice(s)`);
    if (real.audio.loops < 1)
      bad('no LOOPING voice is live — a background track that stopped after ' +
          'one pass, or one that was dropped because its clip had not decoded');
    else ok(`a looping track is live: AUDIO.loops = ${real.audio.loops}`);
    if (real.audio.muted !== false)
      bad('the build came up muted');

    // ---- 4b. the mute is SHARED and PERSISTED ------------------------------
    // "Shared" means one flag, not one per screen: game code toggles the
    // engine's flag and the shell follows it to the master gain within a frame.
    // "Persisted" means it survives a reload, which is the only part a player
    // would ever notice, and the only part that cannot be checked without
    // loading the page twice — so this does.
    const mute = await muteRoundTrip(ctx, ctlUrl(path.basename(j.out)));
    if (mute.error) bad('mute: ' + mute.error);
    else {
      if (mute.gainAfterMute !== 0)
        bad(`muting left the master gain at ${mute.gainAfterMute}, not 0`);
      else ok('toggling the ENGINE flag muted the master gain within a frame');
      if (!mute.survivedReload)
        bad('the mute did not survive a reload — it is not persisted');
      else ok('the mute survived a page reload (engine flag and gain both back)');
      if (mute.gainAfterUnmute <= 0)
        bad('unmuting did not restore the master gain');
      else ok(`unmuting restored the gain to ${mute.gainAfterUnmute}`);
    }

    // ---- 5. the control must FAIL, or this suite proves nothing ------------
    // Served from the same place, so the only difference is the packs.
    const ctlBroken = ctlRes.assetRequests.length > 0 &&
                      (ctlRes.samples.every(s => s.error || s.dist > 24) ||
                       ctlRes.sprites < MIN_SPRITES);
    if (!ctlBroken)
      bad('THE CONTROL PASSED. A build with no embedded packs rendered anyway ' +
          '(' + ctlRes.assetRequests.length + ' asset requests, ' +
          ctlRes.sprites + ' sprites), which means this URL does have assets ' +
          'beside it after all and the whole comparison is worthless.');
    else
      ok('control reproduces the original bug: ' +
         `${ctlRes.assetRequests.length} failed asset request(s), sprites not ` +
         'in their own colours — so the packed result above is meaningful');
  } finally {
    await browser.close();
    try { fs.unlinkSync(path.join(distDir, ctlName)); } catch (e) {}
  }

  if (failures) { console.error(`\n${failures} failure(s)`); process.exit(1); }
  console.log('\ne2e_standalone: PASS');
  process.exit(0);
})().catch(e => die(e.stack || e.message));

// Mute it through the ENGINE export (which is what a game's mute button will
// call), reload, and see whether it comes back muted. Deliberately not by
// poking AUDIO.muted from JavaScript: that would test the shell talking to
// itself, and the flag's whole design is that the engine owns it.
async function muteRoundTrip(ctx, url) {
  const page = await ctx.newPage();
  try {
    await page.goto(url, { waitUntil: 'domcontentloaded', timeout: 120000 });
    await page.waitForFunction(
      () => typeof AUDIO !== 'undefined' && AUDIO.master, null, { timeout: 120000 });
    await page.mouse.click(700, 450);
    await page.waitForTimeout(500);
    await page.evaluate(() => Module._bliss_audio_set_muted(1));
    // audioSyncMute runs from audioDrain, once a frame
    await page.waitForFunction(() => AUDIO.muted === true, null, { timeout: 5000 })
      .catch(() => {});
    const gainAfterMute = await page.evaluate(() => AUDIO.master.gain.value);

    await page.reload({ waitUntil: 'domcontentloaded', timeout: 120000 });
    await page.waitForFunction(
      () => typeof AUDIO !== 'undefined' && AUDIO.master, null, { timeout: 120000 });
    const back = await page.evaluate(() => ({
      shell: AUDIO.muted, gain: AUDIO.master.gain.value,
      engine: !!Module._bliss_audio_muted() }));
    const survivedReload = back.shell === true && back.gain === 0 && back.engine;

    await page.evaluate(() => Module._bliss_audio_set_muted(0));
    await page.waitForFunction(() => AUDIO.muted === false, null, { timeout: 5000 })
      .catch(() => {});
    const gainAfterUnmute = await page.evaluate(() => AUDIO.master.gain.value);
    return { gainAfterMute, survivedReload, gainAfterUnmute, back };
  } catch (e) {
    return { error: String(e.message || e).slice(0, 300) };
  } finally {
    // Leave the origin unmuted, or every later run of this suite starts muted
    // and the voice assertions above become a coin toss.
    await page.evaluate(() => { try { localStorage.removeItem('bliss:audio:muted'); } catch (e) {} })
      .catch(() => {});
    await page.close();
  }
}

function ctlUrl(name) {
  // /api/dist/ serves ONE .html and nothing beside it — no sprites/, no audio/.
  // That property is the whole experiment, so it is stated here rather than
  // left implicit in a URL string somewhere below.
  return `${BASE}/api/dist/${name}?project=${PROJECT}`;
}

// Load a built page and report everything the assertions above need. One
// function for both builds, so the packed run and the control cannot
// accidentally be measured differently.
async function inspect(ctx, url, label) {
  const page = await ctx.newPage();
  const pageErrors = [], assetRequests = [];
  page.on('pageerror', e => pageErrors.push(String(e.message || e).slice(0, 200)));
  // Any request for sprites/ or audio/ is the failure, whether it 200s or 400s:
  // a self-contained page has no business asking a server for its own art.
  page.on('request', q => {
    const u = q.url();
    if (/\/(sprites|audio)\/[^/]+\.(png|wav)(\?|$)/.test(u))
      assetRequests.push(u.replace(BASE, ''));
  });
  await page.goto(url, { waitUntil: 'domcontentloaded', timeout: 120000 });

  // A built page boots straight into play mode. Wait for the engine, then for
  // the sprites — a sprite is fetched the first time its NAME is drawn, so the
  // engine's list is complete seconds before the glass is; waiting on the list
  // and THEN on the clock is what that implies.
  await page.waitForFunction(
    () => typeof Module !== 'undefined' && !!Module._bliss_render_sprite_count,
    null, { timeout: 120000 });
  await page.waitForTimeout(500);
  await page.waitForFunction(
    () => Module._bliss_render_sprite_count() > 0, null, { timeout: 60000 })
    .catch(() => {});             // the control legitimately may never get here

  // A gesture: browsers refuse to start an AudioContext without one, and the
  // engine re-requests its loops when the context finally resumes.
  await page.mouse.click(700, 450);
  await page.waitForTimeout(2500);

  const sprites = await page.evaluate(() => Module._bliss_render_sprite_count());
  const audio = await page.evaluate(() => (typeof AUDIO === 'undefined'
    ? { voices: -1, loops: -1, muted: null }
    : { voices: AUDIO.voices, loops: AUDIO.loops, muted: AUDIO.muted }));

  // Sample the canvas at tile centres and compare against the sprite's own
  // pixels — taken from the EMBEDDED pack when there is one, because on a
  // standalone page there is no sprites/ directory to read the reference from
  // and fetching one would quietly reintroduce the dependency being tested.
  const list = await page.evaluate(() => {
    const p = Module._bliss_render_sprites() >> 2;
    const n = Module._bliss_render_sprite_count();
    const st = Module._bliss_render_sprite_stride();
    const F = Module.HEAPF32;
    const out = [];
    // layout: x y z size r g b name — the name is LAST, and the stride is read
    // from the engine rather than assumed (shell/main.cpp: SPRITE_FLOATS)
    for (let i = 0; i < n; i++) {
      const o = p + i * st;
      out.push({ name: UTF8ToString(Module._bliss_table_str(F[o + 7] | 0)),
                 x: F[o], y: F[o + 1], z: F[o + 2] });
    }
    return out;
  }).catch(() => []);

  const samples = [];
  for (const name of ['tile']) {
    const pts = list.filter(s => s.name === name).map(s => [s.x, s.y, s.z]);
    if (pts.length < 4) { samples.push({ name, error: `only ${pts.length} tiles to sample` }); continue; }
    samples.push({ name, ...await page.evaluate(sampleCanvas, [name, pts]) });
  }

  await page.screenshot({ path: shotPath(`standalone-${label}.png`) });
  console.log(`  [${label}] ${url}`);
  console.log(`  [${label}] sprites=${sprites} voices=${audio.voices} ` +
              `loops=${audio.loops} assetRequests=${assetRequests.length} ` +
              `pageErrors=${pageErrors.length}`);
  await page.close();
  return { sprites, audio, samples, assetRequests, pageErrors };
}

// Runs IN THE PAGE. Kept as a named function rather than a string of JS so it
// is syntax-checked by node before it is ever shipped to a browser.
async function sampleCanvas([name, pts]) {
  const emb = window.BLISS_EMBEDDED_SPRITES;
  const src0 = emb && emb[name] ? (emb[name].startsWith('UklGR') ? 'data:image/webp;base64,' : 'data:image/png;base64,') + emb[name]
                                : 'sprites/' + name + '.png';
  const img = await new Promise(r => {
    const i = new Image(); i.onload = () => r(i); i.onerror = () => r(null);
    i.src = src0;
  });
  if (!img) return { error: 'reference art for ' + name + ' did not load' };
  const s = document.createElement('canvas');
  s.width = img.naturalWidth; s.height = img.naturalHeight;
  const sx = s.getContext('2d'); sx.drawImage(img, 0, 0);
  const sd = sx.getImageData(0, 0, s.width, s.height).data;
  let sr = 0, sg = 0, sb = 0, sn = 0;
  for (let i = 0; i < sd.length; i += 4)
    if (sd[i + 3] > 250) { sr += sd[i]; sg += sd[i + 1]; sb += sd[i + 2]; sn++; }
  if (!sn) return { error: name + ' reference art is fully transparent' };
  const ref = [sr / sn, sg / sn, sb / sn];

  // A complete frame first: the overlay is cleared and repainted every rAF, so
  // copying mid-callback samples the cleared canvas.
  await new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)));
  const el = document.getElementById('viewport');
  if (!el) return { error: 'no #viewport canvas' };
  const p = Module._bliss_camera_vp() >> 2;
  const V = Module.HEAPF32.subarray(p, p + 16);
  const g = document.createElement('canvas');
  g.width = el.width; g.height = el.height;
  const gx = g.getContext('2d');
  gx.drawImage(el, 0, 0);
  const kx = el.width / el.clientWidth, ky = el.height / el.clientHeight;
  const hits = [];
  for (const [x, y, z] of pts) {
    const cw = V[0] * x + V[4] * y + V[8] * z + V[12];
    const ch = V[1] * x + V[5] * y + V[9] * z + V[13];
    const w = V[3] * x + V[7] * y + V[11] * z + V[15];
    const px = Math.round((cw / w * 0.5 + 0.5) * el.clientWidth * kx);
    const py = Math.round((0.5 - ch / w * 0.5) * el.clientHeight * ky);
    if (px < 0 || py < 0 || px >= g.width || py >= g.height) continue;
    const d = gx.getImageData(px, py, 1, 1).data;
    if (d[3] < 250) continue;
    hits.push([d[0], d[1], d[2]]);
  }
  if (!hits.length) return { error: 'no ' + name + ' tile landed on a painted pixel' };
  const med = k => { const v = hits.map(h => h[k]).sort((a, b) => a - b);
                     return v[v.length >> 1]; };
  const got = [med(0), med(1), med(2)];
  return { src: ref.map(Math.round), got, n: hits.length,
           dist: Math.hypot(got[0] - ref[0], got[1] - ref[1], got[2] - ref[2]) };
}
