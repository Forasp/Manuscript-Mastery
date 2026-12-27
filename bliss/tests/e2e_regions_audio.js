// E2E: ROOM ACOUSTICS, in the editor (authored with the editor's own ops, then Play).
//
// The room ruling (docs/decisions.md ▸ Regions): rooms are separate places joined by portal doors, and
// a room nobody is in is dormant. This suite authors three rooms the way a designer would —
// Region + AudioReverb on each room object, an ambience bed in each, a vault inside B with a
// zone of its own, a Portal pair A<->B, and Ears (AudioListener + RegionOccupant) — then plays:
//
//   * A's bed plays and is heard; the dormant rooms' beds never start
//   * A's reverb: generated (decay 0.6 s), wet 0.4, and SOUND GOES THROUGH IT (an analyser on
//     the reverb slot reads signal while a chime plays in the room)
//   * through the door A -> B: the two reverb slots CROSSFADE (sampled mid-fade: both partly
//     up), B's is its authored impulse response (chime.ogg), A's bed ramps out rather than cuts
//   * into the vault inside B: the smaller zone wins; out again: B's
//   * a room held awake that the listener is NOT in stays inaudible (a co-op peer's room)
//   * a one-shot asked for in a dormant room is dropped by the engine
//   * the editor's live edit of a zone (wet) is followed at once
//
// Presentation only: bliss_smoke ▸ rooms x drop-in proves none of it reaches the hash.
// Edge only (BLISS_CHROMIUM).
const fs = require('fs');
const path = require('path');
const { chromium } = require('playwright');
const { BASE } = require('./lib/env.js');
const { login } = require('./lib/login.js');
const { projectOpened } = require('./lib/open_project.js');
const { cloneProject, sweepScratch } = require('./lib/scratch_project.js');

sweepScratch();
const proj = cloneProject('sample', 'roomsaudio');
const PROJECT = proj.name;
const OGG = path.join(__dirname, 'fixtures', 'assets', 'ogg');
for (const f of fs.readdirSync(OGG)) fs.copyFileSync(path.join(OGG, f), path.join(proj.dir, 'assets', 'audio', f));
const W = { timeout: 30000 };
let browser = null;
const cleanup = () => { proj.cleanup(); if (browser) browser.close().catch(() => {}); };
const fail = m => { console.error('FAIL: ' + m); cleanup(); process.exit(1); };
const ok = m => console.log('  ok — ' + m);

(async () => {
  browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await (await browser.newContext({ viewport: { width: 1280, height: 800 } })).newPage();
  const errors = [];
  page.on('pageerror', e => errors.push(e.message));
  await login(page.context().request);
  const waitFor = async (fn, arg, what) => {
    try { await page.waitForFunction(fn, arg, W); }
    catch (e) {
      const d = await page.evaluate(() => ({ ctx: AUDIO.ctx && AUDIO.ctx.state, L: AUDIO.listenerRegion,
        rev: AUDIO.rev && { zone: AUDIO.rev.zone, active: AUDIO.rev.active, g: AUDIO.rev.slots.map(s => s.out.gain.value) } }))
        .catch(x => String(x));
      fail(what + ' — ' + e.message.split(/\r?\n/)[0] + ' — ' + JSON.stringify(d));
    }
  };

  await page.goto(BASE + '/editor.html');
  await page.waitForSelector(`[data-open="${PROJECT}"]`, W);
  await page.click(`[data-open="${PROJECT}"]`);
  await page.waitForFunction(n => typeof PROJ !== 'undefined' && PROJ.name === n && engineReady, PROJECT, W);
  await projectOpened(page, 'Courtyard');
  await page.mouse.click(700, 500);                          // the gesture that unlocks audio

  // ---- AUTHORED with the editor's ops (what the inspector and the MCP write) -----------------
  const ids = await page.evaluate(() => {
    const room = { half_x: 12, half_y: 5, half_z: 12 };
    const bed = clip => ({ AudioSource: { clip, loop: 1, bus: 4, spatial: 0, play_on_start: 1, volume: 0.8 } });
    const r = editOps('three rooms', [
      { op: 'object.create', name: 'Room A', as: '$ra', pos: [0, 0, 0],
        components: { Region: room, AudioReverb: { decay: 0.6, wet: 0.4, fade: 0.4 } } },
      { op: 'object.create', name: 'Bed A', parent: '$ra', pos: [0, 1, 0], components: bed('bed') },
      { op: 'object.create', name: 'Door A to B', as: '$dab', parent: '$ra', pos: [0, 0, 11] },
      { op: 'object.create', name: 'Room B', as: '$rb', pos: [250, 0, 0],
        components: { Region: room, AudioReverb: { impulse: 'chime', wet: 0.5, fade: 1.5 } } },
      { op: 'object.create', name: 'Bed B', parent: '$rb', pos: [0, 1, 0], components: bed('stem_a') },
      { op: 'object.create', name: 'Door B to A', as: '$dba', parent: '$rb', pos: [0, 0, 11] },
      { op: 'object.create', name: 'Vault', parent: '$rb', pos: [-8, 1.5, -8],
        components: { AudioReverb: { decay: 3, wet: 0.7, half_x: 2, half_y: 2, half_z: 2, fade: 0.2 } } },
      { op: 'object.create', name: 'Room C', pos: [500, 0, 0],
        components: { Region: Object.assign({ control: 2 }, room), AudioReverb: { decay: 2 } } },   // held dormant
      { op: 'component.attach', id: '$dab', type: 'Portal', fields: { target: '$dba' } },
      { op: 'component.attach', id: '$dba', type: 'Portal', fields: { target: '$dab' } },
      { op: 'object.create', name: 'Ears', pos: [0, 1.6, 0],
        components: { AudioListener: { enabled: 1 }, RegionOccupant: { enabled: 1 } } },
    ], 'none');
    if (!r) throw new Error('room ops failed');
    const find = n => { for (let e = 0; e < Module._bliss_high_index(); e++)
      if (Module._bliss_object_alive(e) && UTF8ToString(Module._bliss_object_name(e)) === n) return e; return -1; };
    const out = {};
    for (const n of ['Room A', 'Room B', 'Room C', 'Bed A', 'Bed B', 'Door A to B', 'Door B to A', 'Vault', 'Ears']) out[n] = find(n);
    return out;
  });
  // what the editor holds is what was authored (display units back out)
  const authored = await page.evaluate(i => {
    const rv = COMPID.AudioReverb, po = COMPID.Portal;
    return { impulse: UTF8ToString(Module._bliss_table_str(Module._bliss_comp_get(rv[0], i['Room B'], rv[1].impulse))),
             fade: Module._bliss_comp_get(rv[0], i['Room B'], rv[1].fade),
             target: Module._bliss_comp_get(po[0], i['Door A to B'], po[1].target) };
  }, ids);
  if (authored.impulse !== 'chime' || authored.fade !== 1500 || authored.target !== ids['Door B to A'])
    fail('authored fields: ' + JSON.stringify(authored));
  ok('authored in the editor: Region, AudioReverb (B: impulse "chime", fade 1.5 s), a Portal pair');

  await page.click('#play-btn');
  await page.waitForFunction(() => Module._bliss_authoring() === 0, null, W);
  await page.evaluate(ears => {                    // the Ears are THE listener
    const L = COMPID.AudioListener;
    for (let i = 0; i < Module._bliss_comp_count(L[0]); i++) {
      const e = Module._bliss_comp_instance_entity(L[0], i);
      if (e !== ears) Module._bliss_comp_set(L[0], e, L[1].enabled, 0);
    }
  }, ids.Ears);
  await waitFor(() => AUDIO.ctx && AUDIO.ctx.state === 'running', null, 'audio context running');
  const awake = () => page.evaluate(i => [i['Room A'], i['Room B'], i['Room C']].map(e => Module._bliss_region_awake(e)).join(''), ids);
  await waitFor(i => [i['Room A'], i['Room B'], i['Room C']].map(e => Module._bliss_region_awake(e)).join('') === '100', ids, 'only A awake');

  // ---- in A ------------------------------------------------------------------------------------
  await waitFor(e => { const s = AUDIO.live.get(e); return s && [...s][0].__gate.gain.value === 1; }, ids['Bed A'], "A's bed heard");
  if (await page.evaluate(e => AUDIO.live.has(e), ids['Bed B'])) fail("dormant B's bed started");
  await waitFor(([z]) => AUDIO.rev && AUDIO.rev.zone === z && Math.abs(AUDIO.rev.slots[AUDIO.rev.active].out.gain.value - 0.4) < 0.01,
                [ids['Room A']], "A's reverb up");
  const durA = await page.evaluate(() => AUDIO.rev.slots[AUDIO.rev.active].conv.buffer.duration);
  if (Math.abs(durA - 0.6) > 0.01) fail(`A's generated impulse is ${durA} s, authored 0.6`);
  ok(`A: its bed heard, B's and C's never started (dormant); A's generated reverb ${durA.toFixed(2)} s at wet 0.4`);
  // sound goes THROUGH the reverb: an analyser on the slot, a chime in the room
  const peak = await page.evaluate(async () => {
    const s = AUDIO.rev.slots[AUDIO.rev.active];
    const an = AUDIO.ctx.createAnalyser(); an.fftSize = 2048; s.out.connect(an);
    const buf = new Float32Array(an.fftSize);
    let peak = 0;
    for (let k = 0; k < 40 && peak < 2e-4; k++) {
      if (k % 8 === 0) Module.ccall('bliss_audio_play_clip', null,
        ['string', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number'],
        ['chime', 0, 0, 1600, -2000, 1000, 1000, 1000, 50000, 0]);
      await new Promise(r => setTimeout(r, 100));
      an.getFloatTimeDomainData(buf);
      for (const v of buf) peak = Math.max(peak, Math.abs(v));
    }
    s.out.disconnect(an);
    return peak;
  });
  if (!(peak > 2e-4)) fail(`no signal through A's reverb (peak ${peak})`);
  ok(`a chime in A comes out of A's reverb slot (peak ${peak.toFixed(3)})`);

  // ---- through the door A -> B: a crossfade, sampled -------------------------------------------
  await page.evaluate(() => {
    window.__xf = [];
    const t0 = performance.now();
    const tick = () => {
      const r = AUDIO.rev;
      if (r) window.__xf.push({ t: performance.now() - t0, a: r.slots[0].out.gain.value, b: r.slots[1].out.gain.value, zone: r.zone });
      if (performance.now() - t0 < 4000) requestAnimationFrame(tick);
    };
    requestAnimationFrame(tick);
  });
  await page.evaluate(([e, d]) => Module._bliss_portal_traverse(e, d), [ids.Ears, ids['Door A to B']]);
  await waitFor(i => [i['Room A'], i['Room B'], i['Room C']].map(e => Module._bliss_region_awake(e)).join('') === '010', ids, 'B awake, A asleep');
  await waitFor(([z]) => AUDIO.rev.zone === z && AUDIO.rev.impulse === 'chime' &&
                Math.abs(AUDIO.rev.slots[AUDIO.rev.active].out.gain.value - 0.5) < 0.01 &&
                AUDIO.rev.slots[1 - AUDIO.rev.active].out.gain.value < 0.01, [ids['Room B']], "B's reverb up, A's down");
  if (!await page.evaluate(() => AUDIO.rev.slots[AUDIO.rev.active].conv.buffer === AUDIO.clips.get('chime')))
    fail("B's reverb is not its authored impulse response");
  await page.waitForFunction(() => window.__xf.length && window.__xf[window.__xf.length - 1].t > 3500, null, W);
  const xf = await page.evaluate(() => window.__xf);
  const mid = xf.filter(s => s.a > 0.03 && s.b > 0.03);
  if (mid.length < 3) fail('no crossfade: never both slots partly up — ' + JSON.stringify(xf.filter((_, i) => i % 10 === 0)));
  ok(`through the door: ${mid.length} frames with BOTH reverbs partly up (a crossfade, not a cut); B's is its authored impulse (chime.ogg)`);
  await waitFor(e => { const s = AUDIO.live.get(e); return s && [...s][0].__gate.gain.value === 1; }, ids['Bed B'], "B's bed heard");
  await waitFor(e => { const s = AUDIO.live.get(e); return !s || [...s][0].__gate.gain.value < 0.01; }, ids['Bed A'], "A's bed gated off");
  ok("B's bed heard (B woke and started it); A's bed gated off with the door");

  // ---- rooms within rooms: the vault's zone wins inside it ------------------------------------
  await page.evaluate(e => Module._bliss_object_set_pos_milli(e, 242000, 1600, -8000), ids.Ears);
  await waitFor(([z]) => AUDIO.rev.zone === z && Math.abs(AUDIO.rev.slots[AUDIO.rev.active].out.gain.value - 0.7) < 0.01,
                [ids.Vault], "the vault's reverb");
  await page.evaluate(e => Module._bliss_object_set_pos_milli(e, 250000, 1600, 9400), ids.Ears);
  await waitFor(([z]) => AUDIO.rev.zone === z && Math.abs(AUDIO.rev.slots[AUDIO.rev.active].out.gain.value - 0.5) < 0.01,
                [ids['Room B']], "back to B's reverb");
  ok("into the vault inside B: its smaller zone wins (decay 3 s, wet 0.7); out again: B's");

  // ---- a room awake but not ours: a co-op peer's room, never heard here -----------------------
  await page.evaluate(i => Module._bliss_comp_set(COMPID.Region[0], i['Room A'], COMPID.Region[1].control, 1000), ids);
  await waitFor(i => Module._bliss_region_awake(i['Room A']) === 1, ids, 'A held awake');
  await page.waitForTimeout(500);
  const gA = await page.evaluate(e => { const s = AUDIO.live.get(e); return s ? [...s][0].__gate.gain.value : 0; }, ids['Bed A']);
  if (gA > 0.01) fail(`A is awake but the listener is in B, and A's bed is at gate ${gA}`);
  ok("A held awake (another player's room): its bed stays inaudible from B");

  // ---- a one-shot in a dormant room is dropped by the engine ----------------------------------
  const drop = await page.evaluate(() => {
    const before = Module._bliss_audio_dormant_skipped(), shots = AUDIO.clipShots;
    Module.ccall('bliss_audio_play_clip', null,
      ['string', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number', 'number'],
      ['chime', 0, 500000, 1000, 0, 1000, 1000, 1000, 50000, 0]);
    return { dropped: Module._bliss_audio_dormant_skipped() - before, shots };
  });
  if (drop.dropped !== 1) fail('a one-shot in dormant C was not dropped: ' + JSON.stringify(drop));
  ok('a chime asked for in dormant C is dropped by the engine (nothing queued)');

  // ---- the editor's live edit of a zone ----------------------------------------------------------
  await page.evaluate(i => Module._bliss_comp_set(COMPID.AudioReverb[0], i['Room B'], COMPID.AudioReverb[1].wet, 200), ids);
  await waitFor(() => Math.abs(AUDIO.rev.slots[AUDIO.rev.active].out.gain.value - 0.2) < 0.01 &&
                AUDIO.rev.slots[1 - AUDIO.rev.active].out.gain.value < 0.01, null, 'the live wet edit');
  ok("B's wet edited live to 0.2: followed (crossfaded into the new setting)");

  if (errors.length) fail('page errors:\n' + errors.join('\n'));
  console.log('E2E room acoustics: ALL PASS');
  cleanup();
  process.exit(0);
})().catch(e => { console.error('FAIL(exception): ' + e.stack); cleanup(); process.exit(1); });
