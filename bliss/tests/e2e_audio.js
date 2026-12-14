// E2E: THE ENGINE'S AUDIO CONTRACT — stop, don't stack, follow the scene.
//
// WHY THIS SUITE EXISTS
//
// A click starting a voice was the whole of what the audio system used to be
// able to do. Everything ADDED for BE-52 is about what happens next:
//
//   * a LOOP can be stopped at all (world_audio_stop reached nothing before)
//   * replacing a scene silences the scene that went away, so two scenes in a
//     row with music do not STACK — which is the failure that would have made
//     "the tracks follow the screen" mean "the tracks pile up"
//   * a scene's own AudioSource with play_on_start actually starts, which needs
//     the deferred start (its clip is still decoding when on_start fires) AND
//     the autoplay replay (the first request is dropped into a suspended
//     context)
//
// HOW IT MEASURES. WebAudio is unobservable from outside a page — there is no
// "is anything playing" to read back — so the shells keep two counters.
// AUDIO.voices only goes up and answers "did anything ever start". AUDIO.loops
// goes BOTH ways and answers "is a track playing right now", which is the only
// one that can catch stacking or a failure to stop.
//
// Play / Stop in the editor is the cheapest true instance of a scene change:
// Stop restores the scene you were editing, which is a scene REPLACEMENT, so a
// track started by the run must not outlive the run. If it does, it shows up
// here as loops climbing across cycles.
'use strict';
const { chromium } = require('playwright');
const { BASE, shotPath } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { projectOpened } = require('./lib/open_project.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

// a scratch copy of the fixture project: its music room is one looping AudioSource
sweepScratch();
const scratch = cloneProject('sample', 'audio');
process.on('exit', () => scratch.cleanup());
const PROJECT = scratch.name;
const SCENE = 'music_room.bscene';
const SCENE_NAME = 'Music Room';
const CYCLES = 3;

let failures = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { failures++; console.error('  FAIL — ' + m); };

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const ctx = await browser.newContext({ viewport: { width: 1400, height: 900 } });
  const page = await ctx.newPage();
  const errs = [];
  page.on('pageerror', e => errs.push(String(e.message || e).slice(0, 200)));
  try {
    await login(page.context().request);
    await page.goto(BASE + '/editor.html');
    await page.waitForSelector(`[data-open="${PROJECT}"]`, { timeout: 20000 });
    await page.click(`[data-open="${PROJECT}"]`);
    await page.waitForFunction(n => typeof PROJ !== 'undefined' && PROJ.name === n && engineReady,
      PROJECT, { timeout: 30000 });
    // The project is not open when PROJ.name is set — see
    // tests/lib/open_project.js. Without this the scene chosen below
    // races project.json's default_scene and sometimes loses.
    await projectOpened(page, 'Courtyard');      // the project's default scene

    // The AudioContext starts suspended and every request before the first
    // gesture is dropped, so the gesture has to come before anything is asked
    // for — exactly as it does for a player, whose first tap is the click that
    // opened the project.
    await page.mouse.click(700, 500);

    await page.click('#m-file > button');
    await page.click(`[data-srvscene="${SCENE}"]`);
    await page.waitForFunction(n => UTF8ToString(Module._bliss_scene_name()) === n,
      SCENE_NAME, { timeout: 20000 });

    // ---- 1. the scene declares its own track ------------------------------
    // Read it off the COMPONENT rather than trusting the builder: this is the
    // integration contract other scenes will copy, so it is worth stating.
    const src = await page.evaluate(() => {
      const def = COMPID['AudioSource'];
      if (!def) return { error: 'no AudioSource component type' };
      const [t, f] = def;
      const n = Module._bliss_comp_count(t);
      const out = [];
      for (let i = 0; i < n; i++) {
        const e = Module._bliss_comp_instance_entity(t, i);
        if (e < 0) continue;
        out.push({ clip: tableStr(Module._bliss_comp_get(t, e, f.clip)),
                   loop: Module._bliss_comp_get(t, e, f.loop),
                   bus: Module._bliss_comp_get(t, e, f.bus),
                   pos: Module._bliss_comp_get(t, e, f.play_on_start) });
      }
      return { out };
    });
    if (src.error) bad(src.error);
    const music = (src.out || []).filter(s => s.loop > 500 && s.pos > 500);
    if (music.length !== 1)
      bad(`expected exactly one looping play_on_start source, found ${music.length}`);
    else if (music[0].bus !== 1000)
      bad(`the track is on bus ${music[0].bus}, not the music bus (1000)`);
    else
      ok(`the scene owns its track: clip '${music[0].clip}', loop, music bus, ` +
         'play_on_start — no switching code anywhere');

    // ---- 2. Play starts it, Stop silences it, and it never stacks ---------
    let peak = 0;
    for (let c = 1; c <= CYCLES; c++) {
      await page.click('#play-btn');
      await page.waitForFunction(() => Module._bliss_authoring() === 0, null, { timeout: 15000 });
      // The track has to WAIT for its clip on the first cycle: play_on_start
      // fires on the first tick and the prewarm fetch has not landed yet. That
      // wait is the point, so the timeout is generous and the failure message
      // says what it means.
      const started = await page.waitForFunction(
        () => AUDIO.loops >= 1, null, { timeout: 20000 }).then(() => true, () => false);
      const live = await page.evaluate(() => {
        const clips = [];
        for (const set of AUDIO.live.values())
          for (const s of set) if (s.__loop) clips.push(s.__clip);
        return { loops: AUDIO.loops, voices: AUDIO.voices, clips };
      });
      if (!started)
        bad(`cycle ${c}: Play started no looping voice (loops=${live.loops}, ` +
            `voices=${live.voices}). A scene's own music was dropped — most ` +
            'likely the clip had not decoded and the request was not held.');
      else if (live.loops !== 1)
        bad(`cycle ${c}: ${live.loops} looping voices are live, expected 1 — ` +
            'tracks are STACKING across scene changes');
      // "A loop is playing" and "the scene's track is playing" are not the same
      // claim, and only the second one is the feature. Without this the suite
      // would pass on any looping clip at all.
      else if (music.length === 1 && live.clips[0] !== music[0].clip)
        bad(`cycle ${c}: the live track is '${live.clips[0]}' but the scene ` +
            `names '${music[0].clip}'`);
      else
        ok(`cycle ${c}: Play → exactly 1 looping voice, and it is the clip the ` +
           `scene names ('${live.clips[0]}'; ${live.voices} total starts)`);
      peak = Math.max(peak, live.loops);

      await page.click('#play-btn');                 // Stop: scene is replaced
      await page.waitForFunction(() => Module._bliss_authoring() === 1, null, { timeout: 15000 });
      const after = await page.waitForFunction(
        () => AUDIO.loops === 0, null, { timeout: 8000 }).then(() => true, () => false);
      const rest = await page.evaluate(() => AUDIO.loops);
      if (!after)
        bad(`cycle ${c}: Stop left ${rest} looping voice(s) playing. A scene that ` +
            'went away is still making noise, and its entity ids now mean other ' +
            'objects.');
      else ok(`cycle ${c}: Stop → silence (loops back to 0)`);
    }
    if (peak > 1) bad(`loops peaked at ${peak} across ${CYCLES} cycles`);

    // ---- 3. muting is one flag, and the engine owns it --------------------
    await page.click('#play-btn');
    await page.waitForFunction(() => AUDIO.loops >= 1, null, { timeout: 20000 }).catch(() => {});
    await page.evaluate(() => Module._bliss_audio_set_muted(1));
    await page.waitForFunction(() => AUDIO.muted === true, null, { timeout: 5000 })
      .catch(() => {});
    const muted = await page.evaluate(() => ({ gain: AUDIO.master.gain.value,
                                               loops: AUDIO.loops }));
    if (muted.gain !== 0) bad(`muted, but the master gain is ${muted.gain}`);
    else ok('mute reaches the master gain from the engine flag');
    // Muting must not KILL the track — the whole reason it is a gain and not a
    // refusal to start voices is that unmuting should resume, not restart.
    if (muted.loops !== 1)
      bad(`muting stopped the track (loops=${muted.loops}); it should keep ` +
          'playing silently so unmuting resumes rather than restarts');
    else ok('the track keeps its place while muted — unmuting resumes it');
    await page.evaluate(() => { Module._bliss_audio_set_muted(0);
                                try { localStorage.removeItem('bliss:audio:muted'); } catch (e) {} });

    await page.screenshot({ path: shotPath('audio-playing.png') });
    if (errs.length) bad('page errors: ' + errs.join(' | '));
  } finally {
    await browser.close();
  }
  if (failures) { console.error(`\n${failures} failure(s)`); process.exit(1); }
  console.log('\nE2E AUDIO: ALL PASS');
  process.exit(0);
})().catch(e => { console.error('FAIL: ' + (e.stack || e.message)); process.exit(1); });
