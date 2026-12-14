// E2E: frame capture — the tool that answers "why was THAT frame slow?".
//
// A frame has four parts and they live in three places: C++ zones in the
// engine's ring, JS phases in the page, GPU pass timings in the driver, and
// the counters that say how much work was handed to each. This suite proves
// all three sources land in ONE document, that the panel renders it, and that
// an agent gets the same document through both doors — headless (engine half
// only) and live (the whole frame, GPU included).
const { chromium } = require('playwright');

const { BASE } = require('./lib/env.js');

const { login } = require('./lib/login.js');
const { gridScene } = require('./lib/fixture_scene.js');
// The GPU half of a capture the panel holds, checked for honesty on any backend:
// no timer → no passes, no samples, no distribution, and the panel SAYS so.
async function checkGpu(pg) {
  const g = await pg.evaluate(() => ({
    backend: GL.backend,
    available: FCAP.taken.gpu_available,
    timing: FCAP.taken.gpu_timing,
    passes: FCAP.taken.gpu_passes,
    samples: FCAP.taken.records.filter(r => r.gpu_ms !== undefined).length,
    dist: FCAP.taken.summary.gpu_ms,
    statusText: $('cap-status').textContent,
  }));
  const fail = msg => { console.error('FAIL: ' + msg); process.exit(1); };
  if (g.available !== !!g.timing) fail('gpu_available and gpu_timing disagree: ' + JSON.stringify(g));
  if (g.timing && g.timing !== (g.backend === 'webgpu' ? 'webgpu-timestamp-query' : 'webgl2-timer-query'))
    fail(`the ${g.backend} backend reported the wrong timer: ${g.timing}`);
  if (!g.available) {
    if (g.passes !== null) fail(`no GPU timer on ${g.backend}, yet gpu_passes was populated: ` + JSON.stringify(g.passes));
    if (g.samples || g.dist) fail('no GPU timer, yet frames carry GPU samples');
    if (!/unavailable/.test(g.statusText))
      fail('GPU timing missing but the panel did not say so: ' + g.statusText);
  }
  return g;
}

(async () => {
  const browser = await chromium.launch({ executablePath: require('./chromium_path.js') });
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error') errors.push('console: ' + m.text()); });

  const fail = msg => { console.error('FAIL: ' + msg); process.exit(1); };
  const ok = msg => console.log('  ok — ' + msg);
  const sleep = ms => new Promise(r => setTimeout(r, ms));
  const api = page.context().request;

  await login(api);

  // ---- headless door: the engine half, and honest about being only that ----
  const hr = await api.post(BASE + '/api/capture',
    { data: { target: 'headless', frames: 120, run: 200 } });
  const hj = await hr.json();
  if (!hj.ok || hj.target !== 'headless') fail('headless capture failed: ' + JSON.stringify(hj).slice(0, 300));
  const hc = hj.capture;
  if (hc.format !== 'bliss-frame-capture') fail('wrong document format: ' + hc.format);
  if (hc.frames !== 120) fail('asked for 120 frames, got ' + hc.frames);
  if (hc.realtime !== false) fail('a tight-loop capture must not claim to be realtime');
  if (hc.gpu_passes !== null || hc.phases.length)
    fail('headless invented rendering data it cannot have: ' + JSON.stringify(hc.gpu_passes));
  if (!hc.zones.includes('sim.tick') || !hc.zones.includes('scene.update_world'))
    fail('engine zones missing from a headless capture: ' + hc.zones.join(','));
  if (!hc.summary.frame_ms || !hc.summary.engine_ms || !hc.summary.worst_frame)
    fail('summary is incomplete: ' + JSON.stringify(hc.summary).slice(0, 200));
  if (!(hc.summary.top_zones.length > 3)) fail('top_zones did not rank the engine zones');
  if ('records' in hc) fail('records must be opt-in — they are large');
  ok('headless capture: engine zones + summary, no invented GPU/JS data');

  // The sim runs at 10 Hz inside a 60 Hz frame feed, so a sim zone appears on
  // roughly one frame in six. That ratio is the proof the ring keeps frames
  // SEPARATELY rather than averaging them into a smear.
  const simZone = hc.summary.top_zones.find(z => z.name === 'sim.tick');
  if (!simZone) fail('sim.tick missing from the ranking');
  if (simZone.frames >= hc.frames * 0.5 || simZone.frames < 5)
    fail(`sim.tick appeared on ${simZone.frames}/${hc.frames} frames — expected ~1 in 6`);
  ok(`per-frame fidelity: sim.tick on ${simZone.frames}/${hc.frames} frames (10 Hz in a 60 Hz feed)`);

  const rr = await api.post(BASE + '/api/capture',
    { data: { target: 'headless', frames: 30, run: 60, records: true } });
  const rj = await rr.json();
  if (!Array.isArray(rj.capture.records) || rj.capture.records.length !== 30)
    fail('records:true did not return the per-frame records');
  const r0 = rj.capture.records[0];
  for (const k of ['frame', 'tick', 'dt_ms', 'cost_ms', 't_ms', 'zones'])
    if (!(k in r0)) fail('record is missing "' + k + '": ' + JSON.stringify(r0).slice(0, 200));
  ok('records:true returns whole frames, each with its own zone slice');

  // ---- the editor panel ----------------------------------------------------
  await page.goto(BASE + '/editor.html?home=0');
  await page.waitForFunction(() => window.Module && Module._bliss_object_count &&
    (() => { try { return Module._bliss_object_count() > 0; } catch (e) { return false; } })(),
    null, { timeout: 20000 });
  await page.waitForFunction(() => serverMode === true && isAdmin(), null, { timeout: 10000 });
  // A profiler needs something to profile. The editor boots onto an empty
  // scene, which would measure an idle frame and prove nothing about the
  // rendering half — so this suite builds its own: 16 groups of 64 meshes.
  await gridScene(page, { name: 'Capture', groups: 16, perGroup: 64, spacing: 4 });
  await page.waitForTimeout(300);

  await page.click('#tabs button[data-tab="perf"]');
  if (!await page.evaluate(() => $('cap-view').hidden)) fail('capture view showed before any capture');
  if (!await page.evaluate(() => $('cap-export').disabled)) fail('export enabled with nothing captured');
  if (!/profiler off/.test(await page.textContent('#cap-status')))
    fail('status did not say the ring is idle: ' + await page.textContent('#cap-status'));
  ok('Performance tab: capture panel present and idle until armed');

  // The profiler toggle is the ONE switch — engine ring, JS phases and GPU
  // queries all ride it, so there is no half-recorded state.
  await page.click('#prof-toggle');
  await page.waitForFunction(() => FCAP.on && Module._bliss_profiling() === 1,
    null, { timeout: 5000 });
  ok('one switch arms the engine ring and the JS/GPU recording together');

  // Headless Chromium renders this scene through SwiftShader, so filling the
  // ring is slow here.
  // 40 frames is plenty to prove the machinery; the wait is generous.
  await page.waitForFunction(() => Module._bliss_capture_frames_available() >= 40 &&
                                   FCAP.ring.size >= 40, null, { timeout: 90000 });
  await page.click('#cap-take');
  await page.waitForFunction(() => FCAP.taken && FCAP.taken.frames > 0, null, { timeout: 5000 });

  const panel = await page.evaluate(() => {
    const c = FCAP.taken, cv = $('cap-timeline');
    const px = cv.getContext('2d').getImageData(0, 0, cv.width, cv.height).data;
    let painted = 0;
    for (let i = 3; i < px.length; i += 4) if (px[i] > 0) painted++;
    return {
      frames: c.frames, source: c.source, realtime: c.realtime,
      phases: c.phases, gpuPasses: c.gpu_passes, counters: c.counters,
      // every frame the panel shows must carry BOTH halves, or the join broke
      joined: c.records.filter(r => r.phases && r.js_ms !== undefined).length,
      viewShown: !$('cap-view').hidden,
      painted,
      summaryTables: $('cap-summary').querySelectorAll('table').length,
      frameHeading: ($('cap-frame').querySelector('h4') || {}).textContent || '',
      exportEnabled: !$('cap-export').disabled,
      // the panel opens the WORST frame, not the last one
      selIsWorst: c.records[FCAP.sel].frame === c.summary.worst_frame.frame,
    };
  });

  if (!panel.viewShown || !panel.exportEnabled) fail('panel did not open after Capture');
  if (panel.source !== 'editor' || panel.realtime !== true)
    fail('an editor capture must be marked realtime: ' + JSON.stringify(panel));
  if (panel.painted < 1000) fail('timeline canvas drew nothing (' + panel.painted + ' px)');
  if (panel.summaryTables < 3) fail('summary did not render its ranking tables');
  if (!/^frame \d+/.test(panel.frameHeading)) fail('frame detail did not render: ' + panel.frameHeading);
  if (!panel.selIsWorst) fail('the panel should open on the worst frame, not the newest');
  ok(`panel: timeline painted, ${panel.summaryTables} tables, opened on the worst frame`);

  for (const p of ['js.wasm', 'js.gl', 'js.overlay'])
    if (!panel.phases.includes(p)) fail('JS phase "' + p + '" was never recorded');
  for (const c of ['draw_calls', 'upload_bytes', 'live_instances', 'mesh_tris'])
    if (!panel.counters.includes(c)) fail('counter "' + c + '" was never recorded');
  if (panel.joined < panel.frames * 0.9)
    fail(`only ${panel.joined}/${panel.frames} frames joined their JS half`);
  ok(`JS phases + counters recorded and joined onto ${panel.joined}/${panel.frames} engine frames`);

  // GPU timing is a browser privilege, not a guarantee. Present → it must be
  // real; absent → the capture must SAY so rather than report zeros, because a
  // zero that means "not measured" reads as "free". Each backend has its own
  // timer and its own pass names: WebGL2's EXT_disjoint_timer_query_webgl2
  // times gpu.meshes; WebGPU's timestamp-query times gpu.scene (sky + meshes).
  const gpu = await checkGpu(page);
  const meshPass = gpu.timing === 'webgl2-timer-query' ? 'gpu.meshes' : 'gpu.scene';
  if (gpu.available) {
    if (!gpu.passes || !gpu.passes.includes(meshPass))
      fail(`GPU timing available (${gpu.timing}) but ${meshPass} never recorded: ` + JSON.stringify(gpu.passes));
    if (!gpu.samples) fail('GPU passes declared but no frame carried a sample');
    if (!gpu.dist || !(gpu.dist.max > 0)) fail('GPU distribution is empty: ' + JSON.stringify(gpu.dist));
    ok(`GPU pass timing (${gpu.backend}, ${gpu.timing}): ${gpu.passes.join(', ')} on ${gpu.samples} frames`);
  } else {
    ok(`no GPU timer on ${gpu.backend} — the panel says "unavailable" instead of showing zeros`);
  }

  // ---- exports -------------------------------------------------------------
  const trace = await page.evaluate(() => {
    const t = JSON.parse(fcapTraceJson(FCAP.taken));
    const names = t.traceEvents.filter(e => e.ph === 'M' && e.name === 'thread_name')
                               .map(e => e.args.name);
    return { events: t.traceEvents.length, unit: t.displayTimeUnit, names,
             // durations must be sane and timestamps monotonic from zero
             minTs: Math.min(...t.traceEvents.filter(e => e.ph === 'X').map(e => e.ts)),
             negDur: t.traceEvents.filter(e => e.ph === 'X' && e.dur < 0).length };
  });
  if (trace.unit !== 'ms' || trace.events < 100) fail('trace export looks empty: ' + JSON.stringify(trace));
  if (trace.negDur) fail(trace.negDur + ' trace events have negative durations');
  if (trace.minTs < 0) fail('trace timestamps start before zero: ' + trace.minTs);
  if (!trace.names.some(n => n.startsWith('engine:')) ||
      !trace.names.some(n => n.startsWith('js:')))
    fail('trace has no per-source tracks: ' + trace.names.join(','));
  ok(`Chrome trace: ${trace.events} events across ${trace.names.length} tracks, no negative time`);

  // ---- the live door: an agent asking THIS page ----------------------------
  await page.click('#m-project > button');
  await page.click('#mi-agentctl');
  await page.waitForFunction(() => AGENT.on === true, null, { timeout: 5000 });
  for (let i = 0; i < 50; i++) {
    const s = await (await api.get(BASE + '/api/editor/status')).json();
    if (s.attached) break;
    await sleep(200);
  }

  const before = await page.evaluate(() => $('tree').textContent.length);
  const lr = await api.post(BASE + '/api/capture', { data: { target: 'live', frames: 100 } });
  const lj = await lr.json();
  if (!lj.ok || lj.target !== 'live') fail('live capture failed: ' + JSON.stringify(lj).slice(0, 300));
  const lc = lj.capture;
  if (lc.source !== 'editor') fail('live capture did not come from the editor: ' + lc.source);
  if (lc.realtime !== true) fail('a live capture must be marked realtime');
  if (!lc.phases.includes('js.gl'))
    fail('the live door lost the JS half — that is the whole reason it exists');
  if (gpu.available && (!lc.gpu_passes || !lc.gpu_passes.includes(meshPass)))
    fail('the live door lost the GPU half: ' + JSON.stringify(lc.gpu_passes));
  if ('records' in lc) fail('live records must be opt-in too');
  ok('live door: an agent gets the WHOLE frame — engine + JS' +
     (gpu.available ? ' + GPU' : '') + ' — out of the running editor');

  // Observation must not disturb what it observes: a capture batch is not an
  // edit, so it must not rebuild the chrome or land on the undo stack.
  const after = await page.evaluate(() => ({
    tree: $('tree').textContent.length,
    undo: HISTORY.undo.length,
  }));
  if (after.tree !== before) fail('a capture rebuilt the scene tree');
  if (after.undo !== 0) fail('a capture pushed ' + after.undo + ' entries onto the undo stack');
  ok('a capture leaves no trace: no chrome rebuild, no undo entry');

  // ---- clearing -------------------------------------------------------------
  await page.click('#cap-clear');
  if (!await page.evaluate(() => $('cap-view').hidden && $('cap-export').disabled))
    fail('Clear did not reset the panel');
  ok('Clear resets the panel and empties the ring');

  await page.click('#m-project > button');
  await page.click('#mi-agentctl');
  await page.waitForFunction(() => AGENT.on === false, null, { timeout: 5000 });

  // ---- degrading: the same editor with every GPU timer withheld ---------------
  // Browsers withhold GPU timers as a timing side channel, and the run above may
  // well have had one. So withhold both here, before the page runs: the WebGPU
  // adapter loses 'timestamp-query' and WebGL2 loses its timer extension. The
  // page must still draw, and the capture must say "unavailable", not zeros.
  // (a second context carrying the same login; the first page leaves the editor so there
  // is one editor open at a time)
  const ctx2 = await browser.newContext({ storageState: await page.context().storageState(),
                                          viewport: { width: 1280, height: 800 } });
  await page.close();
  const p2 = await ctx2.newPage();
  p2.on('pageerror', e => errors.push('pageerror (no timers): ' + e.message));
  p2.on('console', m => { if (m.type() === 'error') errors.push('console (no timers): ' + m.text()); });
  await p2.addInitScript(() => {
    if (typeof GPUSupportedFeatures !== 'undefined') {
      const has = GPUSupportedFeatures.prototype.has;
      GPUSupportedFeatures.prototype.has = function (f) { return f === 'timestamp-query' ? false : has.call(this, f); };
    }
    if (typeof WebGL2RenderingContext !== 'undefined') {
      const get = WebGL2RenderingContext.prototype.getExtension;
      WebGL2RenderingContext.prototype.getExtension = function (n) {
        return /disjoint_timer_query/i.test(n) ? null : get.call(this, n);
      };
    }
  });
  await p2.goto(BASE + '/editor.html?home=0');
  await p2.waitForFunction(() => window.Module && engineReady &&
    (GL.backend === 'webgpu' || GL.backend === 'webgl2'), null, { timeout: 20000 });
  await p2.click('#tabs button[data-tab="perf"]');
  await p2.click('#prof-toggle');
  await p2.waitForFunction(() => FCAP.on && Module._bliss_capture_frames_available() >= 20 &&
                                 FCAP.ring.size >= 20, null, { timeout: 60000 });
  await p2.click('#cap-take');
  await p2.waitForFunction(() => FCAP.taken && FCAP.taken.frames > 0, null, { timeout: 5000 });
  const nogpu = await checkGpu(p2);
  if (nogpu.available || nogpu.timing !== null)
    fail(`timers withheld, yet the capture claims GPU timing on ${nogpu.backend}: ${nogpu.timing}`);
  if (!await p2.evaluate(() => FCAP.taken.phases.includes('js.wasm')))
    fail('with no GPU timer the JS half went missing too');
  ok(`timers withheld: ${nogpu.backend} still draws, and the capture says "unavailable" (no zeros)`);
  await p2.click('#prof-toggle');

  const real = errors.filter(e => !e.includes('favicon') && !e.includes('Failed to load resource'));
  if (real.length) fail('page errors:\n  ' + real.join('\n  '));
  ok('no console/page errors');
  console.log('E2E CAPTURE: ALL PASS');
  await browser.close();
})();
