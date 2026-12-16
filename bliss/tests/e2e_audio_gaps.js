// E2E: the audio gaps a first-person game found (G1–G11), in both shells.
//
// A scratch copy of the fixture project gets four Ogg Vorbis clips of its own
// (tests/fixtures/assets/ogg). Then, waiting on conditions only:
//
//   EDITOR (the project open, Play pressed)
//     G8  a clip only the PROJECT has plays in the editor (it used to fetch the library only)
//     G9  no clip fetch 404s: the server's index says which file each clip is
//     G10 a fire-and-forget one-shot plays with no object behind it, placed in 3D
//     G6  the listener follows the AudioListener's position AND facing (a 90° turn
//         swings forward from -Z to -X); a positioned voice has a PannerNode with its falloff
//     G1  an AudioSource on bus 4000 plays on the ambience bus
//     G5  a looping source carries its loop points onto the voice
//     G2  a playing voice's volume ramps to a new value
//     G3  a start group's two stems start at ONE context time
//     G4  ducking a bus ramps its game gain (the player's mix untouched)
//     G13 a looping clip with a handle: one voice through a re-ask, carried, ramped, stopped
//     G14 one long sound by its handle: told where it is, held, taken up again, ended, stopped
//   PLAYER SHELL (published)
//     G7  .ogg clips are published (staged, and in the index); the page plays one
//     G9  the page fetches exactly the indexed file (no 404s)
//     G4  the player's bus volume set from the engine ramps and is saved
//   BUILT PAGE (tools/build_game.py with project.json audio_boot)
//     G11 only the boot set is embedded; the rest ships beside the page and plays from there
//
// G12 (Vorbis on Safari) is a manual check: docs/audio.md.
const fs = require('fs');
const path = require('path');
const cp = require('child_process');
const { chromium } = require('playwright');
const { BASE, REPO, SINGLE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { projectOpened } = require('./lib/open_project.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

sweepScratch();
const proj = cloneProject('sample', 'audiogaps');
const PROJECT = proj.name;
const OGG = path.join(__dirname, 'fixtures', 'assets', 'ogg');
for (const f of fs.readdirSync(OGG)) fs.copyFileSync(path.join(OGG, f), path.join(proj.dir, 'assets', 'audio', f));
const W = { timeout: 30000 };
const browsers = [];
const cleanup = () => { proj.cleanup(); };
const fail = m => { console.error('FAIL: ' + m); cleanup(); process.exit(1); };
const ok = m => console.log('  ok — ' + m);

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  browsers.push(browser);
  const ctx = await browser.newContext({ viewport: { width: 1280, height: 800 } });
  const page = await ctx.newPage();
  const errors = [], misses = [];
  page.on('pageerror', e => errors.push(e.message));
  page.on('response', r => { if (r.status() === 404 && /\/audio\/|project_audio/.test(r.url())) misses.push(r.url()); });
  await login(page.context().request);
  const waitFor = async (fn, arg, what) => {
    try { await page.waitForFunction(fn, arg, W); }
    catch (e) {
      const d = await page.evaluate(() => ({ state: AUDIO.ctx && AUDIO.ctx.state, shots: AUDIO.clipShots,
        chime: AUDIO.clips.has('chime') ? String(AUDIO.clips.get('chime')) : 'not loaded', misses: AUDIO.fetchMisses,
        urls: audioUrls('chime'), man: typeof EDITOR_AUDIO !== 'undefined' ? EDITOR_AUDIO : null })).catch(x => String(x));
      fail(what + ' — ' + e.message.split(/\r?\n/)[0] + ' — ' + JSON.stringify(d) + ' 404s: ' + misses.join(' '));
    }
  };

  // ---------------- EDITOR ----------------
  await page.goto(BASE + '/editor.html');
  await page.waitForSelector(`[data-open="${PROJECT}"]`, W);
  await page.click(`[data-open="${PROJECT}"]`);
  await page.waitForFunction(n => typeof PROJ !== 'undefined' && PROJ.name === n && engineReady, PROJECT, W);
  await projectOpened(page, 'Courtyard');
  await page.mouse.click(700, 500);                          // the gesture that unlocks audio
  // the fixture objects: an ambience bed with loop points, two stems, a listener turned 90°
  const ids = await page.evaluate(() => {
    const r = editOps('audio gaps fixture', [
      { op: 'object.create', name: 'Ears', as: '$ears', pos: [0, 0, 0], rot: [0, 0.70710678, 0, 0.70710678],
        components: { AudioListener: { enabled: 1 } } },
      { op: 'object.create', name: 'Bed', as: '$bed', pos: [0, 0, -10],
        components: { AudioSource: { clip: 'bed', loop: 1, bus: 4, volume: 0.8, loop_start: 0.5, loop_end: 1.5, rolloff: 1, ref_distance: 2 } } },
      { op: 'object.create', name: 'Stem A', as: '$sa', components: { AudioSource: { clip: 'stem_a', loop: 1, bus: 1 } } },
      { op: 'object.create', name: 'Stem B', as: '$sb', components: { AudioSource: { clip: 'stem_b', loop: 1, bus: 1 } } },
    ], 'none');
    if (!r) throw new Error('fixture ops failed');
    const find = n => { for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === n) return e; return -1; };
    return { ears: find('Ears'), bed: find('Bed'), sa: find('Stem A'), sb: find('Stem B') };
  });
  await page.click('#play-btn');
  await page.waitForFunction(() => Module._bliss_authoring() === 0, null, W);
  // the Ears are THE listener: any other the scene carries is switched off for this
  await page.evaluate(ears => {
    const L = COMPID.AudioListener;
    for (let i = 0; i < Module._bliss_comp_count(L[0]); i++) {
      const e = Module._bliss_comp_instance_entity(L[0], i);
      if (e !== ears) Module._bliss_comp_set(L[0], e, L[1].enabled, 0);
    }
  }, ids.ears);
  await waitFor(() => AUDIO.ctx && AUDIO.ctx.state === 'running', null, 'audio context running');

  // G10 + G8: a project-only clip, fire-and-forget, positioned. First ask decodes, a later one plays.
  await waitFor(() => {
    if (AUDIO.clipShots < 1) Module.ccall('bliss_audio_play_clip', null,
      ['string', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number'],
      ['chime', 0, 4000, 0, -2000, 900, 1000, 1000, 50000, 1000]);
    return AUDIO.clipShots >= 1;
  }, null, 'a fire-and-forget one-shot of a project-only .ogg');
  const shot = await page.evaluate(() => {
    const set = AUDIO.live.get(-1);
    const src = set && [...set].find(s => s.__clip === 'chime');
    return src ? { panner: !!src.__panner, x: src.__panner && src.__panner.positionX.value,
                   z: src.__panner && src.__panner.positionZ.value, rolloff: src.__panner && src.__panner.rolloffFactor } : null;
  });
  if (!shot || !shot.panner || Math.abs(shot.x - 4) > 1e-3 || Math.abs(shot.z + 2) > 1e-3 || shot.rolloff !== 1)
    fail('one-shot voice: ' + JSON.stringify(shot));
  ok(`G10+G8: 'chime' (only the PROJECT has it, .ogg) played with no object, placed at (4, 0, -2) with falloff`);

  // G6: the listener faces where its object faces
  await waitFor(() => AUDIO.ear && Math.abs(AUDIO.ear.fx + 1) < 1e-3 && Math.abs(AUDIO.ear.fz) < 1e-3, null, 'listener turned 90°');
  const L = await page.evaluate(() => { const l = AUDIO.ctx.listener;
    return l.forwardX ? [l.forwardX.value, l.forwardZ.value] : null; });
  if (L && (Math.abs(L[0] + 1) > 1e-3 || Math.abs(L[1]) > 1e-3)) fail('WebAudio listener forward: ' + L);
  ok('G6: the listener follows the AudioListener object — a 90° turn swings forward from -Z to -X');

  // G1 + G5: the bed, on the ambience bus, with its loop points
  await page.evaluate(e => Module._bliss_audio_play(e), ids.bed);
  await waitFor(e => { const s = AUDIO.live.get(e); return s && s.size > 0; }, ids.bed, 'the ambience bed playing');
  const bed = await page.evaluate(e => { const s = [...AUDIO.live.get(e)][0];
    return { bus: s.__bus, ls: s.loopStart, le: s.loopEnd, loop: s.loop, ref: s.__panner && s.__panner.refDistance,
             busName: AUDIO.BUS_NAMES[s.__bus] }; }, ids.bed);
  if (bed.bus !== 4 || bed.busName !== 'ambience' || !bed.loop || Math.abs(bed.ls - 0.5) > 1e-3 ||
      Math.abs(bed.le - 1.5) > 1e-3 || bed.ref !== 2) fail('bed voice: ' + JSON.stringify(bed));
  // AUTHORED volume, not 0: the attach zero-fill once silenced every authored source
  const g0 = await page.evaluate(e => [...AUDIO.live.get(e)][0].__gain.gain.value, ids.bed);
  if (Math.abs(g0 - 0.8) > 0.01) fail(`the bed started at gain ${g0}, authored 0.8`);
  ok('G1+G5: bus 4000 plays on the ambience bus at its authored 0.8; loop points 0.5–1.5 s; ref distance 2');

  // G2: its volume, live, ramped
  await page.evaluate(e => Module._bliss_audio_set_volume(e, 200, 300), ids.bed);
  await waitFor(e => { const s = [...(AUDIO.live.get(e) || [])][0]; return s && Math.abs(s.__gain.gain.value - 0.2) < 0.01; },
                ids.bed, 'the bed ramped to 0.2');
  ok('G2: a playing voice ramped from 0.8 to 0.2');

  // G3: two stems, one instant
  await page.evaluate(([a, b]) => {
    const p = Module._bliss_audio_group_buffer() >> 2;
    Module.HEAP32[p] = a; Module.HEAP32[p + 1] = b;
    Module._bliss_audio_play_group(p << 2, 2, 0);
  }, [ids.sa, ids.sb]);
  await waitFor(([a, b]) => AUDIO.live.get(a) && AUDIO.live.get(b), [ids.sa, ids.sb], 'both stems playing');
  const t = await page.evaluate(([a, b]) => [[...AUDIO.live.get(a)][0].__startAt, [...AUDIO.live.get(b)][0].__startAt, AUDIO.groups],
                                [ids.sa, ids.sb]);
  if (t[0] !== t[1] || t[2] < 1) fail('stems started apart: ' + t);
  ok(`G3: a start group's two stems started at one context time (${t[0].toFixed(3)} s)`);

  // G4: ducking the music bus (mixer 1) ramps its game gain; the player's mix is untouched
  const mixBefore = await page.evaluate(() => AUDIO.buses[1].gain.value);   // (checked before the mix change below)
  await page.evaluate(() => Module._bliss_audio_duck_bus(1, 300, 200));
  await waitFor(() => Math.abs(AUDIO.ducks[1].gain.value - 0.3) < 0.01, null, 'music ducked to 0.3');
  if (await page.evaluate(() => AUDIO.buses[1].gain.value) !== mixBefore) fail('ducking moved the player mix');
  ok('G4: ducking the music bus ramped its game gain to 0.3; the player mix did not move');
  // and the EDITOR performs the player's mix too (it used to ignore the request)
  await page.evaluate(() => Module._bliss_audio_set_bus_volume(1, 500, 200));
  await waitFor(() => Math.abs(AUDIO.buses[1].gain.value - 0.5) < 0.01, null, 'the editor applied the music mix');
  ok("G4: the editor performs the player's mix too (world_audio_set_bus_volume → 0.5, ramped)");

  // G13: a LOOPING CLIP WITH A HANDLE — no object behind it; started, re-asked (not twice),
  // carried, turned down and stopped by its handle alone
  const h = await page.evaluate(() => Module.ccall('bliss_audio_loop_clip', 'number',
    ['string', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number'],
    ['bed', 0, 3000, 0, -1000, 700, 1000, 1000, 50000, 1000, 0]));
  if (!(h > 0)) fail('G13: world_audio_loop_clip returned ' + h);
  const key = -1 - h;
  await waitFor(k => { const s = AUDIO.live.get(k); return s && [...s].some(v => v.loop && !v.__retired); }, key, 'the looping clip sounding');
  const lp = await page.evaluate(k => { const s = [...AUDIO.live.get(k)][0];
    return { clip: s.__clip, loop: s.loop, x: s.__panner && s.__panner.positionX.value, z: s.__panner && s.__panner.positionZ.value,
             g: s.__gain.gain.value, n: AUDIO.clipLoops }; }, key);
  if (lp.clip !== 'bed' || !lp.loop || Math.abs(lp.x - 3) > 1e-3 || Math.abs(lp.z + 1) > 1e-3 || Math.abs(lp.g - 0.7) > 0.01 || lp.n < 1)
    fail('G13: looping clip voice ' + JSON.stringify(lp));
  // the autoplay gate's re-ask names it again: it is not started twice
  await page.evaluate(() => Module._bliss_audio_replay_loops());
  await page.waitForTimeout(300);
  const twice = await page.evaluate(k => [...AUDIO.live.get(k)].filter(v => !v.__retired).length, key);
  if (twice !== 1) fail(`G13: a re-ask started the looping clip again (${twice} voices)`);
  await page.evaluate(hh => { Module._bliss_audio_move_clip(hh, 6000, 0, -4000); Module._bliss_audio_set_clip_volume(hh, 200, 150); }, h);
  await waitFor(k => { const s = [...(AUDIO.live.get(k) || [])][0];
    return s && Math.abs(s.__panner.positionX.value - 6) < 1e-3 && Math.abs(s.__panner.positionZ.value + 4) < 1e-3 &&
           Math.abs(s.__gain.gain.value - 0.2) < 0.01; }, key, 'the looping clip carried to (6, 0, -4) and turned down to 0.2');
  const loopsBefore = await page.evaluate(() => AUDIO.loops);
  await page.evaluate(hh => Module._bliss_audio_stop_clip(hh, 200), h);
  await waitFor(([k, n]) => { const s = AUDIO.live.get(k); return (!s || s.size === 0) && AUDIO.loops === n - 1; },
                [key, loopsBefore], 'the looping clip stopped by its handle');
  if (await page.evaluate(() => Module._bliss_audio_clip_loop_count()) !== 0) fail('G13: the engine still holds the stopped loop');
  ok(`G13: a looping clip with no object (handle ${h}) played once through a re-ask, followed a move to (6, 0, -4), ramped to 0.2 and stopped by its handle`);

  // G14: ONE LONG SOUND BY ITS HANDLE -- it sounds, tells the engine where it is, holds its place, goes on from a point,
  // ends by itself, and says so when there is no such clip
  const sh = await page.evaluate(() => Module.ccall('bliss_audio_shot_2d', 'number', ['string', 'number', 'number', 'number'], ['bed', 3, 800, 0]));
  if (!(sh > 0)) fail('G14: world_audio_shot_2d returned ' + sh);
  await waitFor(h => Module._bliss_audio_shot_state(h) === 2 && Module._bliss_audio_shot_ms(h) > 200, sh, 'the long sound sounding');
  if (await page.evaluate(() => AUDIO.clips.has('bed') && [...AUDIO.shots.values()].some(s => s.buf === AUDIO.clips.get('bed')))) fail('G14: it shares the clip cache');
  await page.evaluate(h => Module._bliss_audio_shot_pause(h, 1, 50, -1), sh);
  await waitFor(h => Module._bliss_audio_shot_state(h) === 3 && ![...AUDIO.shots.values()][0].src, sh, 'the long sound held');
  const heldAt = await page.evaluate(h => Module._bliss_audio_shot_ms(h), sh);
  await page.waitForTimeout(400);
  if (await page.evaluate(h => Module._bliss_audio_shot_ms(h), sh) !== heldAt) fail('G14: a held sound moved on');
  await page.evaluate(h => Module._bliss_audio_shot_pause(h, 0, 0, 100), sh);
  await waitFor(h => Module._bliss_audio_shot_state(h) === 2, sh, 'the long sound taken up again');
  await waitFor(h => Module._bliss_audio_shot_state(h) === 0, sh, 'the long sound ended');
  const none = await page.evaluate(() => Module.ccall('bliss_audio_shot_2d', 'number', ['string', 'number', 'number', 'number'], ['chime', 3, 800, 0]));
  await page.evaluate(h => Module._bliss_audio_shot_stop(h, 0), none);
  await waitFor(h => Module._bliss_audio_shot_state(h) === 0 && !AUDIO.shots.size, none, 'a stopped one gone');
  ok('G14: one long sound by its handle: sounded, held its place, went on from 0.1 s, ended by itself; a second stopped before it began');

  if (misses.length) fail('G9: clip fetches 404ed in the editor:\n' + misses.join('\n'));
  ok('G9: every clip fetched as the file the index names — no 404s');
  await page.click('#play-btn').catch(() => {});

  // ---------------- PLAYER SHELL (published) ----------------
  const api = page.context().request;
  const pub = await api.post(BASE + '/api/publish', { data: { project: PROJECT } });
  if (!pub.ok()) fail('publish: ' + pub.status() + ' ' + (await pub.text()).slice(0, 800));
  const index = await (await api.get(BASE + '/published/index.json')).json();
  if (!index.audio || index.audio.chime !== 'chime.ogg' || index.audio.tone !== 'tone.wav')
    fail('G7: index.audio ' + JSON.stringify(index.audio));
  const staged = await api.get(BASE + '/audio/chime.ogg');
  if (!staged.ok()) fail('G7: chime.ogg not staged');
  ok('G7: .ogg clips are published — staged beside the build, and named in the index');
  const g = await ctx.newPage();
  g.on('pageerror', e => errors.push('game: ' + e.message));
  g.on('response', r => { if (r.status() === 404 && /\/audio\//.test(r.url())) misses.push(r.url()); });
  await g.goto(BASE + '/game.html');
  await g.waitForFunction(() => typeof engineReady !== 'undefined' && engineReady && Module._bliss_current_tick() > 5, null, W);
  await g.mouse.click(400, 300);
  await g.waitForFunction(() => AUDIO.ctx && AUDIO.ctx.state === 'running', null, W);
  await g.waitForFunction(() => {
    if (AUDIO.clipShots < 1) Module.ccall('bliss_audio_play_clip_2d', null, ['string', 'number', 'number', 'number'], ['chime', 2, 1000, 1000]);
    return AUDIO.clipShots >= 1;
  }, null, W).catch(() => fail('G7: the published page did not play chime.ogg'));
  ok('G7: the published page played the .ogg');
  // the player's mix, set from the engine, ramps and is saved
  await g.evaluate(() => Module._bliss_audio_set_bus_volume(5, 400, 250));     // ambience, mixer index 5
  await g.waitForFunction(() => Math.abs(AUDIO.buses[4].gain.value - 0.4) < 0.01 && Math.abs(AUDIO.mix.ambience - 0.4) < 1e-4, null, W)
    .catch(() => fail('G4: the ambience mix did not ramp to 0.4'));
  ok('G4: the player mix of the ambience bus, set from the engine, ramped to 0.4 and was kept');
  if (misses.length) fail('G9: clip fetches 404ed:\n' + misses.join('\n'));
  ok('G9: the player shell fetched exactly the indexed file — no 404s');

  // ---------------- BUILT PAGE: the boot set ----------------
  const outDir = path.join(REPO, 'build', 'web-fx', 'e2e-built-' + process.pid);
  fs.mkdirSync(outDir, { recursive: true });
  const pjPath = path.join(proj.dir, 'project.json');
  const pj = JSON.parse(fs.readFileSync(pjPath, 'utf8'));
  pj.audio_boot = ['tone'];
  fs.writeFileSync(pjPath, JSON.stringify(pj, null, 2));
  const audioFiles = fs.readdirSync(path.join(proj.dir, 'assets', 'audio')).map(f => path.join(proj.dir, 'assets', 'audio', f));
  const out = path.join(outDir, 'game.html');
  const built = cp.spawnSync('python', [path.join(REPO, 'tools', 'build_game.py'), path.resolve(REPO, SINGLE),
    path.join(REPO, 'shell', 'game.html'), out, '--start', 'courtyard',
    '--scenes', path.join(proj.dir, 'scenes', 'courtyard.bsb'),
    '--audio', ...audioFiles, '--project-json', pjPath], { encoding: 'utf8' });
  if (built.status !== 0) fail('build_game: ' + built.stdout + built.stderr);
  const html = fs.readFileSync(out, 'utf8');
  const emb = JSON.parse((html.match(/window\.BLISS_EMBEDDED_AUDIO = (\{.*?\});/) || [])[1] || '{}');
  const files = JSON.parse((html.match(/window\.BLISS_AUDIO_FILES = (\{.*?\});/) || [])[1] || '{}');
  if (Object.keys(emb).join() !== 'tone' || files.chime !== 'chime.ogg' || !fs.existsSync(path.join(outDir, 'audio', 'chime.ogg')))
    fail(`G11: embedded ${Object.keys(emb)}, beside ${JSON.stringify(files)}`);
  ok(`G11: audio_boot ['tone'] embeds one clip; ${Object.keys(files).length} ship beside the page (${built.stdout.trim().split('\n').pop()})`);
  const b = await ctx.newPage();
  b.on('pageerror', e => errors.push('built: ' + e.message));
  await b.goto(`${BASE}/e2e-built-${process.pid}/game.html`);
  await b.waitForFunction(() => typeof engineReady !== 'undefined' && engineReady, null, W);
  await b.mouse.click(400, 300);
  await b.waitForFunction(() => AUDIO.ctx && AUDIO.ctx.state === 'running', null, W);
  await b.waitForFunction(() => {
    if (AUDIO.clipShots < 1) Module.ccall('bliss_audio_play_clip_2d', null, ['string', 'number', 'number', 'number'], ['chime', 2, 1000, 1000]);
    return AUDIO.clipShots >= 1 && AUDIO.fetchMisses === 0;
  }, null, W).catch(() => fail('G11: the built page did not play a clip shipped beside it'));
  ok('G11: the built page played a clip from beside itself, first try');
  fs.rmSync(outDir, { recursive: true, force: true });

  if (errors.length) fail('page errors:\n' + errors.join('\n'));
  console.log('E2E AUDIO GAPS: ALL PASS');
  for (const br of browsers) await br.close().catch(() => {});
  cleanup();
  process.exit(0);
})().catch(e => { console.error('FAIL(exception): ' + e.stack); cleanup(); process.exit(1); });
