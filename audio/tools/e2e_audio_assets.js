// E2E: OUR AUDIO FILES PLAY THROUGH BLISS — against the engine's audio layer (engine main).
//
// What it proves, on Edge, in the editor's Play, with Manuscript Mastery's real files:
//
//   1. every game-ready .ogg DECODES, with the channels and length report.json gives,
//      fetched as the project's own clip (no staging: the editor hears project clips)
//   2. a room tone on the AMBIENCE bus (AudioSource bus 4000) starts from play_on_start
//   3. a room's four stems (the Scriptorium: two of them pitch-shifted into the key) start
//      as a START GROUP — one context time — with the LOOP POINTS from loop_points.json
//   4. loops loop: a 3.5 s loop is the same live voice after 8 s
//   5. LIVE VOLUME: a playing loop ramped to 0 and back
//   6. POSITIONAL one-shots with FALLOFF (world_audio_play_clip): the same clip measured
//      at 1 m and at 20 m on the sfx bus (1 world unit = 1 m, game core's scale)
//   7. the AMBIENCE MIX is its own: at 0 the ambience tap goes silent, music plays on
//   8. DUCKING: the music bus ducked under a stinger, then released
//   9. DRIVEN BY project/data/audio_cues.json: every variant of every one-shot event and
//      every room's puzzle stingers plays as the data says (its bus; positioned with the
//      preset's distances, or unpositioned), and every attached (looping) event's clip
//      loops on an AudioSource on its bus (portal doors, the fold and room scatter included);
//      every room's tone for each season and state starts on the ambience bus and is heard,
//      and every room names a reverb preset
//  10. REVERB: every impulse response in audio_cues.json "reverb" decodes through the engine's
//      clip loader and, run through a WebAudio ConvolverNode, decays at the RT60 it claims
//  11. no clip fetch 404s; Stop silences everything
//
// WebAudio is unobservable from outside the page, so this reads the shell's own book-
// keeping (AUDIO.live, voices, loops, clipShots, ducks) and MEASURES bus output with
// AnalyserNodes tapped after each bus's duck gain.
//
// Run (a server for bliss/build/web built at the pinned engine; see audio-pipeline.md §4):
//   BLISS_BASE=http://127.0.0.1:8327 node audio/tools/e2e_audio_assets.js
'use strict';
const fs = require('fs');
const path = require('path');

const ROOT = path.join(__dirname, '..', '..');
const BLISS = path.join(ROOT, 'bliss');
process.chdir(BLISS);
const { chromium } = require(path.join(BLISS, 'node_modules', 'playwright'));
const { BASE, shotPath } = require(path.join(BLISS, 'tests', 'lib', 'env.js'));
const { login } = require(path.join(BLISS, 'tests', 'lib', 'login.js'));
const { projectOpened } = require(path.join(BLISS, 'tests', 'lib', 'open_project.js'));
const EDGE = require(path.join(BLISS, 'tests', 'chromium_path.js'));

const ENGINE = path.join(BLISS, 'build', 'web', 'bliss.js');
const AUDIO_SRC = path.join(ROOT, 'project', 'assets', 'audio');
const REPORT = require(path.join(__dirname, 'report.json'));
const LOOPS_AT = require(path.join(__dirname, 'loop_points.json'));
// MM_AUDIO_CUES: another cue file (e.g. one built for a raised clip cap) to drive the same checks
const CUES = require(process.env.MM_AUDIO_CUES || path.join(ROOT, 'project', 'data', 'audio_cues.json'));
const PROJECT = 'mm_audio_e2e_' + process.pid;
const PROJECT_DIR = path.join(BLISS, 'projects', PROJECT);
const SCENE_TITLE = 'Audio Check';
const U = 1;                                   // world units per metre (game core: 1 unit = 1 m)

let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { failures++; console.error('  FAIL — ' + m); };

const ROOM = 'scriptorium';
const BED = CUES.rooms[ROOM].beds.winter.ruined;
const STEMS = CUES.rooms[ROOM].layers.map(l => l.clip);
const LOOP = 'sfx_possession_loop_01';
// 9: every variant of every one-shot event, and every room's puzzle stingers, as the data says
const SHOTS = [];
for (const [id, ev] of Object.entries(CUES.events)) if (ev.clip && ev.where !== 'attached')
  for (const v of ev.variants) SHOTS.push({ id, clip: v, bus: CUES.buses[ev.bus].play_clip_bus,
    pos: ev.where === 'position' ? CUES.presets[ev.preset] : null });
for (const room of Object.values(CUES.rooms)) for (const [pid, p] of Object.entries(room.puzzles))
  if (p.stinger) for (const v of p.variants) SHOTS.push({ id: pid, clip: v, bus: CUES.buses[p.bus].play_clip_bus, pos: null });
// attached (looping) events: an AudioSource each, authored from the data
const ATTACHED = Object.entries(CUES.events).filter(([, ev]) => ev.where === 'attached')
  .map(([id, ev]) => ({ id, name: 'att_' + id, clip: ev.variants[0], bus: CUES.buses[ev.bus].play_clip_bus,
                        spatial: ev.spatial === false ? 0 : 1, preset: ev.preset ? CUES.presets[ev.preset] : null }));

async function authorScene() {
  const { openSession } = require(path.join(BLISS, 'tools', 'scene_api.js'));
  fs.rmSync(PROJECT_DIR, { recursive: true, force: true });
  fs.mkdirSync(path.join(PROJECT_DIR, 'scenes'), { recursive: true });
  fs.mkdirSync(path.join(PROJECT_DIR, 'assets', 'audio'), { recursive: true });
  for (const f of fs.readdirSync(AUDIO_SRC)) if (f.endsWith('.ogg'))
    fs.copyFileSync(path.join(AUDIO_SRC, f), path.join(PROJECT_DIR, 'assets', 'audio', f));
  fs.writeFileSync(path.join(PROJECT_DIR, 'project.json'), JSON.stringify({
    name: PROJECT, title: 'MM audio e2e', default_scene: 'audio_check.bscene',
    scenes: ['audio_check.bscene'], sim_hz: 10, owner: process.env.BLISS_TEST_USER || 'e2e',
  }, null, 2) + '\n');
  // ops take real units (seconds for loop_start; the field is ms)
  const ls = n => (LOOPS_AT[n] ? LOOPS_AT[n].loop_start_ms : 0) / 1000;
  const ops = [
    { op: 'scene.new', name: SCENE_TITLE },
    { op: 'object.create', name: 'Camera', pos: [0, 2, 6],
      components: { Camera: { enabled: 1, player: 0, dist: 6, height: 2 } } },
    { op: 'object.create', name: 'Ears', pos: [0, 0, 0], components: { AudioListener: { enabled: 1 } } },
    { op: 'object.create', name: 'Bed', pos: [0, 0, 0], components: { AudioSource: {
      clip: BED, volume: 1, pitch: 1, loop: 1, bus: 4, play_on_start: 1, spatial: 0, loop_start: ls(BED) } } },
    { op: 'object.create', name: 'Loop', pos: [0, 0, 0], components: { AudioSource: {
      clip: LOOP, volume: 1, pitch: 1, loop: 1, bus: 0, play_on_start: 1, spatial: 0, loop_start: ls(LOOP) } } },
    ...STEMS.map(c => ({ op: 'object.create', name: c, pos: [0, 0, 0], components: { AudioSource: {
      clip: c, volume: 1, pitch: 1, loop: 1, bus: 1, play_on_start: 0, loop_start: ls(c) } } })),
    ...ATTACHED.map(a => ({ op: 'object.create', name: a.name, pos: [0, 0, -2], components: { AudioSource: Object.assign({
      clip: a.clip, volume: 1, pitch: 1, loop: 1, bus: a.bus, play_on_start: 0, spatial: a.spatial, loop_start: ls(a.clip) },
      a.preset && a.spatial ? { ref_distance: a.preset.ref_m * U, max_distance: a.preset.max_m * U, rolloff: a.preset.rolloff / 1000 } : {}) } })),
  ];
  const s = await openSession({ engine: ENGINE, project: PROJECT, scene: 'audio_check', create: SCENE_TITLE });
  s.apply(ops);
  const r = s.save();
  console.log(`  scene authored: ${r.objects} objects; ${fs.readdirSync(path.join(PROJECT_DIR, 'assets', 'audio')).length} project clips`);
}

(async () => {
  console.log('E2E AUDIO ASSETS against ' + BASE + (EDGE ? ' (browser: ' + EDGE + ')' : ''));
  await authorScene();
  process.on('exit', () => fs.rmSync(PROJECT_DIR, { recursive: true, force: true }));

  const browser = await chromium.launch({ executablePath: EDGE, headless: true,
    args: ['--autoplay-policy=no-user-gesture-required', '--enable-unsafe-webgpu'] });
  const page = await (await browser.newContext({ viewport: { width: 1400, height: 900 } })).newPage();
  const errs = [], misses = [];
  page.on('pageerror', e => errs.push(String(e.message || e).slice(0, 200)));
  page.on('response', r => { if (r.status() === 404 && /\/audio\/|project_audio/.test(r.url())) misses.push(r.url()); });
  try {
    await login(page.context().request);
    await page.goto(BASE + '/editor.html');
    await page.waitForSelector(`[data-open="${PROJECT}"]`, { timeout: 30000 });
    await page.click(`[data-open="${PROJECT}"]`);
    await page.waitForFunction(n => typeof PROJ !== 'undefined' && PROJ.name === n && engineReady, PROJECT, { timeout: 60000 });
    await projectOpened(page, SCENE_TITLE);
    await page.mouse.click(700, 500);                  // the gesture that unlocks the AudioContext
    await page.waitForFunction(() => AUDIO.ctx && AUDIO.ctx.state === 'running', null, { timeout: 15000 });

    // ---- 1. every file decodes, as the project's own clip --------------------------
    const IRS = Object.values(CUES.reverb.presets).map(p => p.ir);
    const names = REPORT.map(r => r.name).concat(IRS);
    const dec = await page.evaluate(async names => {
      const out = {};
      for (let i = 0; i < names.length; i += 16)
        await Promise.all(names.slice(i, i + 16).map(n => Promise.resolve(audioLoad(n)).then(b => {
          out[n] = b ? { ch: b.numberOfChannels, sec: b.duration } : null; })));
      return out;
    }, names);
    const failed = names.filter(n => !dec[n]);
    const wrong = REPORT.filter(r => dec[r.name] && (dec[r.name].ch !== r.channels || Math.abs(dec[r.name].sec - r.seconds) > 0.05));
    if (failed.length) bad(`${failed.length} file(s) did not decode: ${failed.slice(0, 8).join(', ')}`);
    else ok(`all ${names.length} .ogg files decode as project clips, ${IRS.length} impulse responses included (no staging into the build)`);
    if (wrong.length) bad('channels/duration differ from report.json: ' + wrong.slice(0, 5).map(r => r.name).join(', '));
    else ok('decoded channel counts and durations match report.json');

    // analysers after each bus's duck gain: they see the mix, the player's mix and the duck
    await page.evaluate(() => {
      window.__taps = AUDIO.ducks.map(g => { const a = AUDIO.ctx.createAnalyser(); a.fftSize = 2048; g.connect(a); return a; });
      window.__rms = i => { const a = window.__taps[i], d = new Float32Array(a.fftSize); a.getFloatTimeDomainData(d);
                            let s = 0; for (const v of d) s += v * v; return Math.sqrt(s / d.length); };
      window.__avg = async (i, ms) => { let s = 0, n = 0; const end = performance.now() + ms;
        while (performance.now() < end) { s += window.__rms(i); n++; await new Promise(r => setTimeout(r, 25)); } return s / n; };
      window.__peak = async (i, ms) => { let m = 0; const end = performance.now() + ms;
        while (performance.now() < end) { m = Math.max(m, window.__rms(i)); await new Promise(r => setTimeout(r, 20)); } return m; };
      window.__ent = n => { for (let e = 0; e < Module._bliss_high_index(); e++)
        if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === n) return e; return -1; };
    });
    const db = v => (20 * Math.log10(Math.max(v, 1e-9))).toFixed(1);
    const settle = () => page.waitForTimeout(350);

    // ---- 2. Play: the bed on the ambience bus, the loop on sfx -----------------------
    await page.click('#play-btn');
    await page.waitForFunction(() => Module._bliss_authoring() === 0, null, { timeout: 15000 });
    await page.waitForFunction(() => AUDIO.loops >= 2, null, { timeout: 30000 }).catch(() => {});
    const voice = clip => page.evaluate(c => { for (const set of AUDIO.live.values()) for (const s of set)
      if (s.__clip === c) return { bus: s.__bus, busName: AUDIO.BUS_NAMES[s.__bus], loop: s.loop, ls: s.loopStart,
                                   le: s.loopEnd, dur: s.buffer ? s.buffer.duration : 0, startAt: s.__startAt, id: s.__id || (s.__id = Math.random()),
                                   panner: !!s.__panner, gain: s.__gain.gain.value };
      return null; }, clip);
    const bed = await voice(BED);
    if (!bed) bad(`the room tone '${BED}' is not playing`);
    else if (bed.bus !== 4 || bed.busName !== 'ambience') bad(`room tone on bus ${bed.bus} (${bed.busName})`);
    else ok(`room tone '${BED}' plays from play_on_start on the AMBIENCE bus (4000), unpositioned (spatial 0)`);
    // AUTHORED VOLUME must reach the voice (regression guard for E1: on mm/audio d8dc943 the
    // runtime live_volume was 0 after attach, so every authored source played at gain 0; fixed
    // in engine 483e30b). If it regresses, report it and work around it so the rest still runs.
    if (bed && Math.abs(bed.gain - 1) > 0.01) {
      bad(`ENGINE BUG (E1 regressed): authored volume 1000 reached the voice as gain ${bed.gain}. ` +
          'AudioSourceState.live_volume must start at -1 ("unset"). Working around it with ' +
          'world_audio_set_volume for the rest of this run.');
      await page.evaluate(names => names.forEach(n => Module._bliss_audio_set_volume(window.__ent(n), 1000, 0)),
                          ['Bed', 'Loop', ...STEMS]);
    } else if (bed) ok('authored volume reaches the voice (gain 1.0)');
    await settle();
    const amb = await page.evaluate(() => window.__avg(4, 1200));
    if (amb > 1e-4) ok(`ambience tap measures ${db(amb)} dBFS`);
    else bad('no signal on the ambience bus: ' + JSON.stringify(await page.evaluate(() => ({
      buses: AUDIO.buses.map(g => g.gain.value), ducks: AUDIO.ducks.map(g => g.gain.value), master: AUDIO.master.gain.value,
      mix: AUDIO.mix, rms: window.__taps.map((t, i) => window.__rms(i)), sameCtx: window.__taps[4].context === AUDIO.ctx }))) +
      ' bed ' + JSON.stringify(bed));

    // ---- 3. the Bindery stems as one start group, with their loop points -------------
    const ids = await page.evaluate(stems => stems.map(n => window.__ent(n)), STEMS);
    await page.evaluate(ids => { const p = Module._bliss_audio_group_buffer() >> 2;
      ids.forEach((e, i) => { Module.HEAP32[p + i] = e; }); Module._bliss_audio_play_group(p << 2, ids.length, 3000); }, ids);
    await page.waitForFunction(ids => ids.every(e => AUDIO.live.get(e) && AUDIO.live.get(e).size), ids, { timeout: 30000 })
      .catch(() => {});
    const stems = [];
    for (const c of STEMS) stems.push([c, await voice(c)]);
    const t0 = stems[0][1] && stems[0][1].startAt;
    if (stems.some(([, v]) => !v)) bad('not every stem started: ' + stems.filter(([, v]) => !v).map(([c]) => c).join(', '));
    else if (stems.some(([, v]) => v.startAt !== t0)) bad('stems started at different times: ' + stems.map(([, v]) => v.startAt).join(', '));
    else ok(`start group: the 4 ${ROOM} stems started at one context time (${t0.toFixed(3)} s), 3 s fade-in`);
    const lpBad = stems.filter(([c, v]) => v && (Math.abs(v.ls - LOOPS_AT[c].loop_start_ms / 1000) > 1e-3 || !(v.le === 0 || v.le >= v.dur - 0.01) || !v.loop));
    if (lpBad.length) bad('loop points wrong on: ' + lpBad.map(([c, v]) => `${c} ${v.ls}-${v.le}`).join(', '));
    else ok('every stem voice loops from its loop_start (' + stems.map(([c]) => LOOPS_AT[c].loop_start_ms + ' ms').join(', ') +
            ') to the clip end: the intro plays once');
    if (stems.some(([, v]) => v && (v.bus !== 1 || v.panner))) bad('a stem is not on the music bus, or is positioned');
    else ok('stems on the music bus, never positioned');

    // ---- 4. loops loop -----------------------------------------------------------------
    const l1 = await voice(LOOP);
    await page.waitForTimeout(8000);
    const l2 = await voice(LOOP);
    if (l1 && l2 && l1.id === l2.id && l2.loop) ok(`after 8 s the 3.5 s '${LOOP}' is the same live voice: it looped`);
    else bad(`looping not proven for ${LOOP}: ${JSON.stringify([l1, l2])}`);

    // ---- 5. live volume ----------------------------------------------------------------
    const loopEnt = await page.evaluate(() => window.__ent('Loop'));
    await page.evaluate(e => Module._bliss_audio_set_volume(e, 0, 300), loopEnt);
    await page.waitForTimeout(600);
    const off = await voice(LOOP);
    if (off && off.gain < 0.01) ok('live volume: the playing loop ramped to 0 over 300 ms (and stays alive)');
    else bad('live volume did not reach 0: ' + JSON.stringify(off));

    // ---- 6. positional one-shots with falloff --------------------------------------------
    // listener at the origin facing -Z; the same clip at 1 m and at 20 m in front, ref 1 m,
    // natural rolloff. Inverse distance: 1 / (1 + (20 - 1)) = 0.05, about -26 dB.
    const shoot = (m) => page.evaluate(async ([m, U]) => {
      const before = AUDIO.clipShots;
      Module.ccall('bliss_audio_play_clip', null,
        ['string', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number'],
        ['sfx_place_correct_01', 0, 0, 0, -m * U * 1000, 1000, 1000, U * 1000, 100 * U * 1000, 1000]);
      let pan = null;                              // read it while the voice is alive
      for (let k = 0; k < 30 && !pan; k++) {
        await new Promise(r => requestAnimationFrame(r));
        for (const s of (AUDIO.live.get(-1) || [])) if (s.__clip === 'sfx_place_correct_01' && s.__panner)
          pan = { z: s.__panner.positionZ.value, ref: s.__panner.refDistance, roll: s.__panner.rolloffFactor };
      }
      const pk = await window.__peak(0, 1300);
      return { started: AUDIO.clipShots > before, pk, pan };
    }, [m, U]);
    const near = await shoot(1);
    await page.waitForTimeout(400);
    const far = await shoot(20);
    console.log(`  one-shot peak RMS on sfx: at 1 m ${db(near.pk)} dBFS, at 20 m ${db(far.pk)} dBFS`);
    if (!near.started || !far.started) bad('a positional one-shot did not start');
    else if (!near.pan) bad('the one-shot was not positioned');
    else if (!(far.pk < near.pk * 0.2)) bad(`no falloff: far/near = ${(far.pk / near.pk).toFixed(3)}`);
    else ok(`positional one-shot with falloff: 20 m is ${(20 * Math.log10(far.pk / near.pk)).toFixed(1)} dB under 1 m ` +
            `(expected about -26 dB); placed at z ${near.pan.z} with ref ${near.pan.ref}`);
    await page.evaluate(e => Module._bliss_audio_set_volume(e, 1000, 300), loopEnt);

    // ---- 7. the ambience mix is its own ------------------------------------------------
    // Through the shell's mixer (the sound-settings path). world_audio_set_bus_volume reaches
    // the shell as a REQ_BUS shell request, which game.html drains and the editor does not, so
    // in the editor's Play the engine call has no effect (engine suite covers it in game.html).
    const musOn = await page.evaluate(() => window.__avg(1, 1000));
    await page.evaluate(() => audioSetBus('ambience', 0, 0.1)); await settle();
    const ambOff = await page.evaluate(() => window.__avg(4, 800));
    const musMeanwhile = await page.evaluate(() => window.__avg(1, 800));
    await page.evaluate(() => audioSetBus('ambience', 1, 0.1));
    console.log(`  ambience mix 0: ambience ${db(ambOff)} dBFS; music ${db(musOn)} -> ${db(musMeanwhile)} dBFS`);
    if (ambOff < amb * 0.01 && musMeanwhile > musOn * 0.2) ok('ambience mix at 0 silences room tones and leaves music playing');
    else bad('the ambience mix did not isolate the ambience bus');

    // ---- 8. ducking under a stinger ----------------------------------------------------
    await page.evaluate(() => { Module._bliss_audio_duck_bus(1, 400, 200);
      Module.ccall('bliss_audio_play_clip_2d', null, ['string', 'number', 'number', 'number'], ['stg_turning_01', 1, 1000, 1000]); });
    await page.waitForTimeout(400);
    const duck = await page.evaluate(() => ({ g: AUDIO.ducks[1].gain.value, mix: AUDIO.buses[1].gain.value }));
    await page.evaluate(() => Module._bliss_audio_duck_bus(1, 1000, 800));
    if (Math.abs(duck.g - 0.4) < 0.02) ok(`music ducked to ${duck.g.toFixed(2)} under the Turning stinger, player mix untouched (${duck.mix.toFixed(2)})`);
    else bad('duck: ' + JSON.stringify(duck));

    // ---- 9. driven by audio_cues.json ----------------------------------------------------
    // one-shots: positioned 3 m in front with the preset's ref/max (milli units), or 2D
    const fired = await page.evaluate(async ([list, U]) => {
      const res = [];
      for (const s of list) {
        const before = AUDIO.clipShots, seen = new Set(AUDIO.live.get(-1) || []);
        if (s.pos) Module.ccall('bliss_audio_play_clip', null,
          ['string', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number'],
          [s.clip, s.bus, 0, 0, -3 * U * 1000, 1000, 1000, s.pos.ref_m * U * 1000, s.pos.max_m * U * 1000, s.pos.rolloff]);
        else Module.ccall('bliss_audio_play_clip_2d', null, ['string', 'number', 'number', 'number'], [s.clip, s.bus, 1000, 1000]);
        let v = null;
        for (let k = 0; k < 40 && !v; k++) {
          await new Promise(r => requestAnimationFrame(r));
          for (const x of (AUDIO.live.get(-1) || [])) if (!seen.has(x) && x.__clip === s.clip) v = x;
        }
        res.push({ id: s.id, clip: s.clip, started: AUDIO.clipShots > before && !!v, bus: v ? v.__bus : -1, want: s.bus,
                   panner: v ? !!v.__panner : null, ref: v && v.__panner ? v.__panner.refDistance : null,
                   max: v && v.__panner ? v.__panner.maxDistance : null, pos: s.pos });
        if (v) try { v.stop(); } catch (e) {}       // keep the shot list from piling up
      }
      return res;
    }, [SHOTS, U]);
    const notStarted = fired.filter(f => !f.started);
    const wrongBus = fired.filter(f => f.started && f.bus !== f.want);
    const wrongPos = fired.filter(f => f.started && (f.pos ? !(f.panner && Math.abs(f.ref - f.pos.ref_m * U) < 1e-3 &&
                                                             Math.abs(f.max - f.pos.max_m * U) < 1e-3) : f.panner));
    if (notStarted.length) bad('cues that did not start: ' + notStarted.slice(0, 10).map(f => f.id + ':' + f.clip).join(', '));
    else ok(`audio_cues.json: all ${fired.length} one-shot and stinger variants (${new Set(fired.map(f => f.id)).size} events and puzzles) start`);
    if (wrongBus.length) bad('wrong bus: ' + wrongBus.slice(0, 8).map(f => `${f.clip} ${f.bus}!=${f.want}`).join(', '));
    else ok('every one of them plays on the bus the data names');
    if (wrongPos.length) bad('positioning differs from the data: ' + wrongPos.slice(0, 8).map(f => `${f.clip} panner=${f.panner} ref=${f.ref} max=${f.max}`).join(', '));
    else ok(`positioned ones carry the preset's distances (${fired.filter(f => f.pos).length} plays); listener ones are unpositioned`);
    // attached events: each loop on its AudioSource, on its bus, positioned unless spatial false
    const attIds = await page.evaluate(list => list.map(a => window.__ent(a.name)), ATTACHED);
    await page.evaluate(ids => { const p = Module._bliss_audio_group_buffer() >> 2;
      ids.forEach((e, i) => { Module.HEAP32[p + i] = e; }); Module._bliss_audio_play_group(p << 2, ids.length, 200); }, attIds);
    await page.waitForFunction(ids => ids.every(e => AUDIO.live.get(e) && AUDIO.live.get(e).size), attIds, { timeout: 30000 }).catch(() => {});
    const att = await page.evaluate(([list, ids]) => list.map((a, i) => { const set = AUDIO.live.get(ids[i]);
      const v = set && [...set][0]; return { id: a.id, ok: !!v && v.loop && v.__bus === a.bus && !!v.__panner === !!a.spatial,
                                             got: v ? [v.loop, v.__bus, !!v.__panner] : null }; }), [ATTACHED, attIds]);
    const attBad = att.filter(a => !a.ok);
    if (attBad.length) bad('attached loops wrong: ' + JSON.stringify(attBad));
    else ok(`all ${att.length} attached events loop on an AudioSource with their bus and positioning (${att.map(a => a.id).join(', ')})`);
    // every room's tones, each season and state, as the data names them: started on the ambience
    // bus, unpositioned, and heard (the authored Scriptorium bed is held at 0 so the tap hears only
    // the bed under test)
    const BEDS = [...new Set(Object.values(CUES.rooms).flatMap(r =>
      Object.values(r.beds).flatMap(s => [s.ruined, s.restored])))];
    const bedEnt = await page.evaluate(() => window.__ent('Bed'));
    await page.evaluate(e => Module._bliss_audio_set_volume(e, 0, 0), bedEnt);
    await page.waitForTimeout(300);
    const heard = await page.evaluate(async ([list, clips]) => {
      const res = [];
      for (const c of list) {
        const seen = new Set(AUDIO.live.get(-1) || []);
        Module.ccall('bliss_audio_play_clip_2d', null, ['string', 'number', 'number', 'number'], [clips[c].variants[0], 4, 1000, 1000]);
        let v = null;
        for (let k = 0; k < 60 && !v; k++) {
          await new Promise(r => requestAnimationFrame(r));
          for (const x of (AUDIO.live.get(-1) || [])) if (!seen.has(x) && x.__clip === clips[c].variants[0]) v = x;
        }
        const rms = v ? await window.__avg(4, 250) : 0;
        res.push({ c, started: !!v, bus: v ? v.__bus : -1, panner: v ? !!v.__panner : null, rms,
                   dur: v && v.buffer ? v.buffer.duration : 0, want: clips[c].duration_ms[0] / 1000 });
        if (v) try { v.stop(); } catch (e) {}
        await new Promise(r => setTimeout(r, 60));
      }
      return res;
    }, [BEDS, CUES.clips]);
    await page.evaluate(e => Module._bliss_audio_set_volume(e, 1000, 300), bedEnt);
    const bedBad = heard.filter(h => !h.started || h.bus !== 4 || h.panner || h.rms < 1e-4 || Math.abs(h.dur - h.want) > 0.05);
    const quietest = heard.reduce((a, h) => h.rms < a.rms ? h : a, heard[0]);
    console.log(`  room tones: ${heard.length} beds across ${Object.keys(CUES.rooms).length} rooms; quietest ${quietest.c} ${db(quietest.rms)} dBFS`);
    if (bedBad.length) bad('room tones wrong: ' + JSON.stringify(bedBad.slice(0, 6)));
    else {
      const rooms = Object.values(CUES.rooms);
      const seasonal = rooms.filter(r => r.seasonal_beds !== false).length;
      ok(`all ${heard.length} room tones (${seasonal} rooms x 4 seasons x ruined/restored, ` +
         `${rooms.length - seasonal} season-neutral rooms one per state, some shared) start on the ambience bus, ` +
         `unpositioned, at their full length, and are heard on the ambience tap`);
    }
    const noVerb = Object.entries(CUES.rooms).filter(([, r]) => !CUES.reverb.presets[r.reverb]);
    if (noVerb.length) bad('rooms without a reverb preset: ' + noVerb.map(([id]) => id).join(', '));
    else ok('every room names one of the ' + Object.keys(CUES.reverb.presets).length + ' reverb presets (' +
            Object.entries(CUES.rooms).map(([id, r]) => `${id} ${r.reverb}`).join(', ') + ')');

    // ---- 10. reverb: each IR through a ConvolverNode, an impulse in, the decay measured --------
    const rv = await page.evaluate(async presets => {
      const out = {};
      for (const [name, p] of Object.entries(presets)) {
        const ir = await audioLoad(p.ir);
        const n = ir.length + 4096, ctx = new OfflineAudioContext(2, n, ir.sampleRate);
        const imp = ctx.createBuffer(1, 1, ir.sampleRate); imp.getChannelData(0)[0] = 1;
        const src = ctx.createBufferSource(); src.buffer = imp;
        const conv = ctx.createConvolver(); conv.normalize = false; conv.buffer = ir;
        src.connect(conv); conv.connect(ctx.destination); src.start(0);
        const y = await ctx.startRendering();
        const a = y.getChannelData(0), b = y.getChannelData(1), e = new Float64Array(n);
        let acc = 0; for (let i = n - 1; i >= 0; i--) { acc += (a[i] * a[i] + b[i] * b[i]) / 2; e[i] = acc; }
        const db = i => 10 * Math.log10(e[i] / e[0] + 1e-30);
        let i5 = 0; while (db(i5) > -5) i5++; let i35 = i5; while (i35 < n - 1 && db(i35) > -35) i35++;
        out[name] = { t30: 2 * (i35 - i5) / ir.sampleRate, want: p.measured_rt60_s.broadband, ch: ir.numberOfChannels };
      }
      return out;
    }, CUES.reverb.presets);
    const rvBad = Object.entries(rv).filter(([, r]) => !(r.ch === 2 && Math.abs(r.t30 - r.want) <= 0.15 * r.want));
    console.log('  reverb RT60 through a ConvolverNode: ' + Object.entries(rv).map(([n, r]) => `${n} ${r.t30.toFixed(2)} s`).join(', '));
    if (rvBad.length) bad('impulse responses off their RT60: ' + JSON.stringify(rvBad));
    else ok(`all ${Object.keys(rv).length} reverb impulse responses convolve in the page and decay at their stated RT60 (within 15%)`);

    await page.screenshot({ path: shotPath('mm-audio-assets.png') });

    // ---- 11. no 404s; Stop silences ------------------------------------------------------
    if (misses.length) bad(`${misses.length} clip fetch(es) 404ed: ${misses.slice(0, 3).join(' ')}`);
    else ok('no clip fetch 404ed (each clip fetched as the file the index names)');
    await page.click('#play-btn');
    await page.waitForFunction(() => Module._bliss_authoring() === 1, null, { timeout: 15000 });
    const quiet = await page.waitForFunction(() => AUDIO.loops === 0, null, { timeout: 10000 }).then(() => true, () => false);
    if (quiet) ok('Stop → silence (loops back to 0)'); else bad('Stop left loops playing');
    if (errs.length) bad('page errors: ' + errs.join(' | '));
  } finally {
    await browser.close();
  }
  if (failures) { console.error(`\n${failures} failure(s)`); process.exit(1); }
  console.log('\nE2E AUDIO ASSETS: ALL PASS');
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e.stack || e.message)); process.exit(1); });
