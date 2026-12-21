// E2E: EVERY ROOM'S LOUDNESS IN THE GAME — the published game (/game.html?nolock=1) in headless MICROSOFT
// EDGE, the keeper walked into each room ("Room: <name>") with the game's own OP_GOTO, and each bus measured
// as the player hears it: after the bus gain, the player's mix and the duck, K-weighted (BS.1770: the
// high shelf +4 dB at 1681 Hz, the high-pass at 38 Hz), both channels, in 400 ms blocks, gated (-70 LUFS
// absolute, -10 LU relative) into an integrated loudness.
//
// Per room, twice: as a New Game finds it (ruined; the stems unlocked at 0 %), then shelved to 100 % with
// the debug door (OP_DEBUG_SHELVE: the restored bed, all four stems) once its stingers have passed.
// What it checks (docs/audio-bible.md §3, the files normalised: beds -30, each stem -26):
//
//   * the AMBIENCE bus: each room within ±TOL LU of the rooms' median, ruined and restored, and present
//   * the MUSIC bus: the same, for the rooms with stems (restored: the four together)
//   * nothing on any bus past -14 LUFS (a stuck stinger, a doubled bed)
//
// EDGE ONLY, the pointer-lock stub loaded (tests/lib/e2e_game.js launch) and ?nolock=1 (watchedPage):
//
//   $env:BLISS_CHROMIUM = "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe"
//   $env:NODE_PATH = "<a bliss checkout>\node_modules"
//   node audio/tools/e2e_room_loudness.js [--no-publish] [--base URL] [--tol 3] [--rooms a,b] [--json out.json]
//
// Exit code 0 = every room within tolerance; 1 = an outlier or a failure (each printed).
'use strict';
// LOCAL (web-textures session, 2026-12-06): mem_walk = loud_probe's walk (same rooms, same timing as walks C
// and D) plus the full memory accounting: BlissDiag.mem() (engine mm/mem-accounting) and the processes' private
// bytes every 10 s to NET_LOG + '.acct', with the unaccounted remainders; heap snapshots at --snap minutes;
// --audio-mb N for the decoded-clip budget; --shots DIR for one screenshot per room (and the meshes drawn white); --infra minutes for Chromium memory-infra dumps (every process).
const fs = require('fs');
const path = require('path');
const L = require(path.join(__dirname, '..', '..', 'tests', 'lib', 'e2e_game.js'));
const { game } = L;

const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const TOL = +L.arg('tol', 3);
const ONLY = (L.arg('rooms', '') || '').split(',').filter(Boolean);
const JSON_OUT = L.arg('json', null);
const OP_DEBUG_SHELVE = 121;
const EDGE = L.edge();
const r = L.reporter();

// The page side: per bus, a K-weighting chain into a splitter and two analysers; a sampler that reads
// both every 100 ms (an fftSize of 4096 at 48 kHz is 85 ms: windows barely overlap) into mean squares.
const INSTALL = () => {
  if (window.__lk) return true;
  if (typeof AUDIO === 'undefined' || !AUDIO.ctx || !AUDIO.ducks.length) return false;
  const ctx = AUDIO.ctx;
  const taps = AUDIO.ducks.map(g => {
    const shelf = ctx.createBiquadFilter(); shelf.type = 'highshelf'; shelf.frequency.value = 1681; shelf.gain.value = 4;
    const hp = ctx.createBiquadFilter(); hp.type = 'highpass'; hp.frequency.value = 38; hp.Q.value = 0.5;
    const sp = ctx.createChannelSplitter(2);
    const an = [0, 1].map(() => { const a = ctx.createAnalyser(); a.fftSize = 4096; return a; });
    g.connect(shelf); shelf.connect(hp); hp.connect(sp); sp.connect(an[0], 0); sp.connect(an[1], 1);
    return an;
  });
  const buf = new Float32Array(4096);
  window.__lk = { taps, names: AUDIO.BUS_NAMES.slice(), blocks: null };
  window.__lkSample = async ms => {          // a list per bus of ~100 ms mean squares (L + R summed, BS.1770)
    const out = taps.map(() => []);
    const end = performance.now() + ms;
    while (performance.now() < end) {
      taps.forEach((an, b) => {
        let s = 0;
        for (const a of an) { a.getFloatTimeDomainData(buf); let q = 0; for (const v of buf) q += v * v; s += q / buf.length; }
        out[b].push(s);
      });
      await new Promise(res => setTimeout(res, 100));
    }
    return out;
  };
  return true;
};

// 400 ms blocks (four samples, 75 % overlap as BS.1770 asks, near enough), gated: the integrated loudness
function lufs(ms) {
  const blocks = [];
  for (let i = 0; i + 4 <= ms.length; i++) blocks.push((ms[i] + ms[i + 1] + ms[i + 2] + ms[i + 3]) / 4);
  const L_ = z => -0.691 + 10 * Math.log10(z);
  const abs = blocks.filter(z => z > 0 && L_(z) > -70);
  if (!abs.length) return -Infinity;
  const rel = L_(abs.reduce((a, b) => a + b, 0) / abs.length) - 10;
  const g = abs.filter(z => L_(z) > rel);
  return L_(g.reduce((a, b) => a + b, 0) / g.length);
}
// MESH TEXTURE RESIDENCY (engine mm/mesh-release): its counts, the mesh textures resident, and the meshes
// DRAWN UNTEXTURED right now: streamed meshes in the last 0.5 s of draw lists that have a texture of their
// own but none on the GPU (released and coming back, or not landed yet: they show white). null on a build without it.
const MESHTEX_PROBE = () => {
  const M = window.BLISS_STREAM && BLISS_STREAM.meshTex;
  if (!M || typeof BlissWebGPU === 'undefined' || !BlissWebGPU.meshTexStats) return null;
  const now = performance.now(), white = [];
  M.drawn.forEach((t, slot) => {
    if (now - t > 500) return;
    const name = M.nameOf[slot], m = GL.meshes[slot];
    // texGen > 0: a texture of its own was given (landing, landed or released); no .tex: none drawn now
    if (name !== undefined && m && m.texGen > 0 && !m.tex) white.push(name);
  });
  const res = BlissWebGPU.meshTexStats();
  return { ...M.stats, releasedNow: M.released.size, resident: res.n, residentMB: +(res.bytes / 1048576).toFixed(1),
           whiteDrawn: white.length, whiteNames: white.slice(0, 8) };
};
const f1 = v => (Number.isFinite(v) ? v.toFixed(1) : ' -inf');
const median = a => { const s = a.filter(Number.isFinite).sort((x, y) => x - y); return s.length ? s[s.length >> 1] : NaN; };

(async () => {
  const writing = L.checkWriting(WEB, r);
  if (!L.flag('no-publish')) L.publish(WEB, r);
  void writing;
  const srv = await L.serve(WEB);
  // --cdp: THE WALK OVER RAW CDP (tools/diag/cdp_page.js): no Playwright, so no DevTools Network domain keeping every
  // response in the renderer (the remainder probe, 20261212-2042: +200 MB renderer rest, peak +440). Same Edge flags,
  // ?nolock=1, the pointer-lock stub, own-PID-only stop. Without --cdp, Playwright as before.
  const CDP = L.flag('cdp');
  const CP = CDP ? require('./cdp_page.js') : null;
  const browser = CDP ? await CP.launch(EDGE) : await L.launch(EDGE);
  console.log(`  walk driver: ${CDP ? 'raw CDP (no Network domain)' : 'Playwright (DevTools Network on)'}`);
  const rows = [];
  try {
    // audio's failures fail the walk; any other (a texture Edge refused in a burst) is counted and named, not ours
    const others = new Map();
    const pr = { ok: r.ok, fail: m => {
      if (/\.(ogg|wav|mp3|flac)\b|audio/i.test(m)) return r.fail(m);
      const k = m.replace(/\s*\(net::[A-Z_]+\)$/, '').replace(/^request failed: .*\/(assets\/)?/, 'request failed: ');
      others.set(k, (others.get(k) || 0) + 1);
    } };
    process.on('exit', () => { if (others.size) console.log(`  (not audio, not counted: ${[...others.values()].reduce((a, b) => a + b, 0)} page/network errors, e.g. ${[...others.keys()].slice(0, 3).join('; ')})`); });
    // MEMORY ACCOUNTING (web-textures session, 2026-12-06): the engine's own (BlissDiag.mem, bliss_diag.js on
    // mm/mem-accounting) switched on before the page loads; --audio-mb N sets the decoded-clip budget
    // (100000 = no cap in effect). Sampled with the processes' private bytes every 10 s to NET_LOG + '.acct'.
    const AUDIO_MB = L.arg('audio-mb', '');
    const INIT = `window.BLISS_MEMDIAG = 1;${AUDIO_MB ? ` window.BLISS_AUDIO_CLIP_MB = ${+AUDIO_MB};` : ''}`;
    // ?memdiag=1 switches the hooks on (bliss_diag.js reads it before anything is made): today's tests/lib/e2e_game.js
    // watchedPage has no init option (mm-gc's had a local one), so GH3's first run counted no GPU object or AudioBuffer
    const page = CDP ? await CP.watchedPage(browser, srv.base, '?memdiag=1', '', pr, { init: INIT })
                     : await L.watchedPage(browser, srv.base, '?memdiag=1', '', pr, { init: INIT });
    // NET PROBE (local): every request and failure, timed
    { const T0 = Date.now(); globalThis.__memT0 = T0; const seen = new Map(); let inflight = 0; const log = [];
      page.on('request', q => { inflight++; const u = q.url(); seen.set(u, (seen.get(u) || 0) + 1); });
      setInterval(() => { page.evaluate(() => ({ js: performance.memory ? Math.round(performance.memory.usedJSHeapSize / 1048576) : -1, wasm: Math.round(Module.HEAPU8.length / 1048576) })).then(m => require('fs').appendFileSync(process.env.NET_LOG + '.mem', JSON.stringify({ t: Date.now() - T0, ...m }) + '\n')).catch(() => {}); }, 10000);
      // the texture queue's stats every 10 s (texture-refusal A/B, 2026-12-06): NET_LOG + '.tex', one JSON line each
      const texStats = () => page.evaluate(() => { try { const s = BlissLighting.streamStats(); return { ...s, resident: s.resident.length, loading: s.loading.length }; } catch (e) { return { err: String(e) }; } })
        .then(m => require('fs').appendFileSync((process.env.NET_LOG || 'net_fail.json') + '.tex', JSON.stringify({ t: Date.now() - T0, ...m }) + '\n')).catch(() => {});
      setInterval(texStats, 10000);
      // the processes: this walk's Edge (the browser is node's child; its children the renderers, the GPU process)
      const { execFile } = require('child_process');
      const procs = () => new Promise(res => execFile('powershell.exe', ['-NoProfile', '-NonInteractive', '-Command',
        // ONLY THIS WALK'S OWN EDGE (2026-12-10, fp-tests: no process inspection of the director's Edge): the browser is node's
        // child, filtered by parent in the query itself; then only that browser's children. Nothing else is read.
        `$b = @(Get-CimInstance Win32_Process -Filter "Name='msedge.exe' AND ParentProcessId=${process.pid | 0}"); ` +
        `if ($b.Count -eq 0) { '[]' } else { @($b[0]) + @(Get-CimInstance Win32_Process -Filter "ParentProcessId=$($b[0].ProcessId)") | ` +
        `Select-Object ProcessId,ParentProcessId,PrivatePageCount,WorkingSetSize,CommandLine | ConvertTo-Json -Compress }`],
        { windowsHide: true, maxBuffer: 64 << 20 }, (err, out) => {
          if (err) return res(null);
          let all; try { all = JSON.parse(out); } catch (e) { return res(null); }
          if (!Array.isArray(all)) all = [all];
          const browser = all.find(p => p.ParentProcessId === process.pid && !/--type=/.test(p.CommandLine || ''));
          if (!browser) return res(null);
          const kids = all.filter(p => p.ParentProcessId === browser.ProcessId);
          const ty = p => (/--type=([\w-]+)/.exec(p.CommandLine || '') || [, 'browser'])[1];
          const mbp = b => Math.round(b / 104857.6) / 10;
          const rend = kids.filter(p => ty(p) === 'renderer').sort((x, y) => y.PrivatePageCount - x.PrivatePageCount)[0];
          const gpu = kids.find(p => ty(p) === 'gpu-process');
          res({ browser_mb: mbp(browser.PrivatePageCount), renderer_mb: rend ? mbp(rend.PrivatePageCount) : null, renderer_ws_mb: rend ? mbp(rend.WorkingSetSize) : null,
                gpu_mb: gpu ? mbp(gpu.PrivatePageCount) : null, gpu_ws_mb: gpu ? mbp(gpu.WorkingSetSize) : null,
                others_mb: mbp(kids.filter(p => p !== rend && p !== gpu).reduce((t, p) => t + p.PrivatePageCount, 0)) });
        }));
      const cdp = await page.context().newCDPSession(page);
      globalThis.__cdp = cdp;                                    // the room walk's --cpu-room profile uses it
      // BOOT CPU PROFILE (fp-memory, 2026-12-11: in every GH3 run the page did not answer for ~30 s after its first
      // texture requests, 0 maps decoded until then): the first 60 s sampled to <run>/boot.cpuprofile, the top self
      // time printed; at 90 s the boot's own timeline (BlissLighting popIn.boot: first view / start room textured,
      // the long tasks, BLISS_BOOT's marks)
      { const dir0 = path.dirname(path.resolve(process.env.NET_LOG || 'net_fail.json'));
        cdp.send('Profiler.enable').then(() => cdp.send('Profiler.setSamplingInterval', { interval: 1000 })).then(() => cdp.send('Profiler.start'))
          .then(() => new Promise(r => setTimeout(r, 60000))).then(() => cdp.send('Profiler.stop')).then(({ profile }) => {
            require('fs').writeFileSync(path.join(dir0, 'boot.cpuprofile'), JSON.stringify(profile));
            const byId = new Map(profile.nodes.map(n => [n.id, n])), self = new Map(), dt = profile.timeDeltas || [];
            for (let i = 0; i < profile.samples.length; i++) {
              const cf = byId.get(profile.samples[i]).callFrame;
              const k = `${cf.functionName || '(anonymous)'} ${(cf.url || '').split('/').pop()}:${cf.lineNumber + 1}`;
              self.set(k, (self.get(k) || 0) + (dt[i + 1] || 0));
            }
            console.log('  boot CPU profile (first 60 s of the page), self time:');
            for (const [k, v] of [...self.entries()].sort((a, b) => b[1] - a[1]).slice(0, 25)) console.log(`    ${(v / 1000).toFixed(0).padStart(7)} ms  ${k}`);
          }).catch(e => console.log('  boot CPU profile failed: ' + (e && e.message || e)));
        setTimeout(() => page.evaluate(() => { try { return BlissLighting.streamStats().popIn.boot; } catch (e) { return { err: String(e) }; } })
          .then(b => console.log('  boot textures: ' + JSON.stringify(b))).catch(() => {}), 90000);
      }
      const acct = async () => {
        try {
          const [m, pr, dom] = await Promise.all([page.evaluate(() => (typeof BlissDiag !== 'undefined' && BlissDiag.mem) ? BlissDiag.mem() : null),
            procs(), cdp.send('Memory.getDOMCounters').catch(() => null)]);
          const row = { t: Date.now() - T0, proc: pr, dom, mem: m };
          row.meshTex = await page.evaluate(MESHTEX_PROBE).catch(() => null);
          if (m && m.sum && pr) row.unaccounted = { renderer_mb: Math.round(pr.renderer_mb - m.sum.renderer_mb), gpu_mb: Math.round(pr.gpu_mb - m.sum.gpu_mb),
                                                   browser_mb: Math.round(pr.browser_mb - m.sum.browser_blob_mb) };
          fs.appendFileSync((process.env.NET_LOG || 'net_fail.json') + '.acct', JSON.stringify(row) + '\n');
        } catch (e) { fs.appendFileSync((process.env.NET_LOG || 'net_fail.json') + '.acct', JSON.stringify({ t: Date.now() - T0, err: String(e) }) + '\n'); }
      };
      setInterval(acct, 10000);
      // HEAP SNAPSHOTS at --snap minutes (e.g. 5,20,40), beside NET_LOG: heap-<m>m.heapsnapshot
      const SNAP = (L.arg('snap', '') || '').split(',').filter(Boolean).map(Number);
      const snapDir = path.dirname(path.resolve(process.env.NET_LOG || 'net_fail.json'));
      for (const mins of SNAP) setTimeout(async () => {
        const file = path.join(snapDir, `heap-${mins}m.heapsnapshot`), fd = fs.openSync(file, 'w');
        const onChunk = c => fs.writeSync(fd, c.chunk);
        cdp.on('HeapProfiler.addHeapSnapshotChunk', onChunk);
        const t0 = Date.now();
        try { await cdp.send('HeapProfiler.takeHeapSnapshot', { reportProgress: false, captureNumericValue: false }); }
        catch (e) { console.log(`  heap snapshot at ${mins} min failed: ${e.message}`); }
        cdp.off('HeapProfiler.addHeapSnapshotChunk', onChunk); fs.closeSync(fd);
        console.log(`  heap snapshot at ${mins} min: ${(fs.statSync(file).size / 1048576).toFixed(0)} MB in ${((Date.now() - t0) / 1000).toFixed(1)} s`);
      }, mins * 60000);
      // MEMORY-INFRA DUMPS at --infra minutes (e.g. 5,20,40; 30 s after a heap snapshot of the same minute):
      // Chromium's own per-allocator accounting in every process (renderer: v8, partition_alloc, blink_gc,
      // malloc, web audio; GPU process: gpu/dawn, shared_image, ...), the part BlissDiag cannot see.
      // A browser-wide trace with only the memory-infra category, one detailed dump, written beside NET_LOG
      // as infra-<m>m.json (Chrome trace JSON). Absent flag = no tracing at all.
      const INFRA = (L.arg('infra', '') || '').split(',').filter(Boolean).map(Number);
      // A dump fails (success false, ~15 s) when a process doesn't answer in time: walk F's 20 min dump lost
      // the page's renderer, whose main thread was busy in a room change. So up to 3 tries, 20 s apart; a
      // failed try is kept as infra-<m>m-try<n>.json.
      const infraOnce = async (mins, file) => {
        const t0 = Date.now();
        let bs = null, ok = false;
        try {
          bs = await browser.newBrowserCDPSession();
          const done = new Promise(res => bs.once('Tracing.tracingComplete', res));
          await bs.send('Tracing.start', { transferMode: 'ReturnAsStream',
            traceConfig: { includedCategories: ['disabled-by-default-memory-infra'], excludedCategories: ['*'], memoryDumpConfig: { triggers: [] } } });
          const d = await bs.send('Tracing.requestMemoryDump', { deterministic: false, levelOfDetail: 'detailed' });
          await bs.send('Tracing.end');
          const { stream } = await done;
          const fd = fs.openSync(file, 'w');
          for (;;) { const c = await bs.send('IO.read', { handle: stream, size: 1 << 20 }); fs.writeSync(fd, c.base64Encoded ? Buffer.from(c.data, 'base64') : c.data); if (c.eof) break; }
          fs.closeSync(fd); await bs.send('IO.close', { handle: stream }).catch(() => {});
          ok = !!d.success;
          console.log(`  memory-infra dump at ${mins} min: ${ok ? 'ok' : 'FAILED'}, ${(fs.statSync(file).size / 1048576).toFixed(1)} MB in ${((Date.now() - t0) / 1000).toFixed(1)} s`);
        } catch (e) { console.log(`  memory-infra dump at ${mins} min failed: ${e.message}`); }
        finally { if (bs) bs.detach().catch(() => {}); }
        return ok;
      };
      for (const mins of INFRA) setTimeout(async () => {
        const file = path.join(snapDir, `infra-${mins}m.json`);
        for (let n = 1; n <= 3; n++) {
          if (await infraOnce(mins, file)) return;
          if (fs.existsSync(file)) fs.renameSync(file, path.join(snapDir, `infra-${mins}m-try${n}.json`));
          if (n < 3) { console.log(`  memory-infra dump at ${mins} min: retry ${n + 1} in 20 s`); await new Promise(r => setTimeout(r, 20000)); }
        }
      }, mins * 60000 + 30000);
      page.on('requestfinished', () => { inflight--; });
      page.on('requestfailed', q => { inflight--; const u = q.url(); require('fs').appendFileSync(process.env.NET_LOG + '.jsonl', JSON.stringify({ t: Date.now() - T0, at: new Date().toISOString(), url: u.replace(srv.base, ''), err: (q.failure() || {}).errorText, nth: seen.get(u), inflight }) + '\n'); log.push({ t: Date.now() - T0, url: u.replace(srv.base, ''), err: (q.failure() || {}).errorText, nth: seen.get(u), inflight, timing: q.timing() }); });
      process.on('exit', () => { require('fs').writeFileSync(process.env.NET_LOG || 'net_fail.json', JSON.stringify({ requests: [...seen.values()].reduce((a, b) => a + b, 0), distinct: seen.size, refetched: [...seen.values()].filter(v => v > 1).length, failed: log }, null, 1)); }); }
    await page.waitForFunction(() => typeof inGame !== 'undefined' && inGame, null, { timeout: 180000 });
    if (!await game.waitHud(page, /teja/, 60)) r.fail('no HUD after 60 s');
    await page.keyboard.press('Shift');                         // a user gesture: the context may run
    await page.evaluate(() => AUDIO.ctx && AUDIO.ctx.resume());
    await page.waitForFunction(INSTALL, null, { timeout: 30000, polling: 250 });
    const names = await page.evaluate(() => window.__lk.names);
    const AMB = names.indexOf('ambience'), MUS = names.indexOf('music');
    const pl = (await game.ids(page, ['Librarian'])).Librarian;
    // every room (its MMRoom: the room's own group, or a "Room: <name>" marker in a scene from before), in authoring order
    const rooms = await page.evaluate(() => {
      const out = [], c = COMPID.MMRoom;
      for (let i = 0, n = Module._bliss_comp_count(c[0]); i < n; i++) {
        const e = Module._bliss_comp_instance_entity(c[0], i);
        out.push({ e, name: UTF8ToString(Module._bliss_object_name(e)).replace(/^Room: /, '') });
      }
      return out.sort((a, b) => a.e - b.e);
    });
    console.log(`  ${rooms.length} rooms; buses ${names.join(', ')}; tolerance ±${TOL} LU of the median`);
    const measure = async () => {
      const ms = await page.evaluate(() => window.__lkSample(8000));
      return ms.map(lufs);
    };
    // THE PORTAL LEG (the lead, 2026-12-12): before the teleports, the keeper WALKS from the first room through its DOORS
    // (the game's MMDoor: used as a player uses one, OP_GRAB on the door within its reach; the engine's Portal component is
    // not this game's) into the next rooms, as a player meets rooms: each room's neighbours are prefetched while the keeper
    // is in it (prio 1), so the room walked into after a dwell is the "warm" pop-in (popIn.warm), measured here and on
    // gh_check's line 12. --leg "Vestibule,Reading Room" names the rooms wanted (a door that leads elsewhere is still walked
    // through); --leg-rooms how many doors (2); --leg-dwell seconds in each room before walking on (20); --no-leg skips it.
    if (!L.flag('no-leg')) try {                                 // a leg that fails says so; the teleport walk still runs
      const LEG = (L.arg('leg', 'Vestibule,Reading Room') || '').split(',').map(s => s.trim()).filter(Boolean);
      const NDOORS = +L.arg('leg-rooms', 2), DW = +L.arg('leg-dwell', 20) * 1000;
      const pop = () => page.evaluate(() => { try { const s = BlissLighting.streamStats().popIn || {}; return { warm: s.warm || null, screen: s.screen || null }; } catch (e) { return {}; } });
      const doors = await page.evaluate(() => {                 // [door entity, its room's region]
        const T = COMPID.MMDoor && COMPID.MMDoor[0]; if (T === undefined || T < 0) return [];
        const out = [];
        for (let i = 0, n = Module._bliss_comp_count(T); i < n; i++) { const e = Module._bliss_comp_instance_entity(T, i); out.push({ e, r: Module._bliss_region_of(e) }); }
        return out;
      });
      const regionOf = e => page.evaluate(e => Module._bliss_region_of(e), e);
      const byName = n => rooms.find(x => x.name.toLowerCase() === n.toLowerCase()) || rooms.find(x => x.name.toLowerCase().includes(n.toLowerCase()));
      const reg = new Map();
      for (const x of rooms) reg.set(x.e, await regionOf(x.e));
      const roomOfRegion = r => rooms.find(x => reg.get(x.e) === r);
      const yOf = p => p[1] > 2.6 ? 3 * Math.floor((p[1] + 0.4) / 3) : 0;
      const stepTo = async (a, b, stopShort = 0) => {            // walking pace: 1.4 m/s in 0.14 m steps every 100 ms
        let dx = b[0] - a[0], dz = b[2] - a[2]; const d0 = Math.hypot(dx, dz), d = Math.max(0, d0 - stopShort);
        if (d0 > 0) { dx *= d / d0; dz *= d / d0; }
        const n = Math.max(1, Math.ceil(d / 0.14)), y = yOf(a);
        for (let k = 1; k <= n; k++) {
          await game.cmd(page, L.OP.GOTO, pl, Math.round((a[0] + dx * k / n) * 1000), Math.round(y * 1000), Math.round((a[2] + dz * k / n) * 1000));
          await page.waitForTimeout(100);
        }
      };
      let cur = byName(LEG[0] || rooms[0].name);
      const walked = [];
      if (!cur || !doors.length) console.log(`  portal leg: skipped (${!cur ? 'no room ' + LEG[0] : 'no MMDoor'})`);
      else {
        const p0 = await game.where(page, cur.e);
        await game.cmd(page, L.OP.GOTO, pl, Math.round(p0[0] * 1000), Math.round(yOf(p0) * 1000), Math.round(p0[2] * 1000));
        await game.frames(page, 10);
        await page.waitForTimeout(DW);                           // the room in, its neighbours prefetched (prio 1)
        walked.push(cur.name);
        // THE ROOM'S DOORS, NEAREST FIRST (797d1def walk: matching the door's region to the room marker's found none in the
        // Vestibule): every MMDoor within 15 m of the room's marker on its floor, nearest first, up to 8 tried
        const posOf = async e => await game.where(page, e);
        const dpos = new Map();
        for (const q of doors) dpos.set(q.e, await posOf(q.e));
        for (let k = 0; k < NDOORS; k++) {
          const here = reg.get(cur.e), c = await posOf(cur.e);
          const mine = doors.map(q => ({ ...q, d: Math.hypot(dpos.get(q.e)[0] - c[0], dpos.get(q.e)[2] - c[2]), dy: Math.abs(dpos.get(q.e)[1] - c[1]) }))
            .filter(q => q.d < 15 && q.dy < 2.5).sort((a, b) => a.d - b.d).slice(0, 8);
          if (!mine.length) console.log(`  portal leg: no MMDoor within 15 m of ${cur.name} (of ${doors.length})`);
          let moved = null, tried = 0;
          for (const door of mine) {                             // the doors of this room, until one takes the keeper on
            const before = await pop(), t0 = Date.now() - (globalThis.__memT0 || 0);
            await stepTo(await game.where(page, pl), await game.where(page, door.e), 0.5);
            await game.cmd(page, L.OP.GRAB, pl, door.e);
            await game.frames(page, 6);
            tried++;
            // through? the keeper moved more than 3 m at once (the door's teleport to the far threshold); the room it is in now is
            // the one whose marker is nearest on that floor (a region lookup is not to be trusted here: see above)
            const at = await game.where(page, pl), was = dpos.get(door.e);
            if (Math.hypot(at[0] - was[0], at[2] - was[2]) < 3) continue;   // locked, sealed, or not finished: the next door
            let next = null, nd = Infinity;
            for (const x of rooms) { const p2 = await posOf(x.e); const d2 = Math.hypot(p2[0] - at[0], p2[2] - at[2]); if (Math.abs(p2[1] - at[1]) < 2.5 && d2 < nd) { nd = d2; next = x; } }
            if (!next || next === cur) continue;
            await stepTo(await game.where(page, pl), await game.where(page, next.e));
            await page.waitForTimeout(DW);
            const after = await pop();
            const dn = (a, b, key) => ((b[key] || {}).n || 0) - ((a[key] || {}).n || 0);
            console.log(`  portal leg: ${cur.name} -> ${next.name} through a door on foot (t ${t0} ms, door ${tried} of ${mine.length}): ` +
                        `warm +${dn(before, after, 'warm')} (${(after.warm || {}).zero || 0} already in so far; warm p95 ${(after.warm || {}).p95_ms} ms over the run), ` +
                        `on screen +${dn(before, after, 'screen')}`);
            walked.push(next.name); cur = next; moved = { next }; break;
          }
          if (!moved) { console.log(`  portal leg: no door out of ${cur.name} took the keeper on (${tried} tried)`); break; }
        }
        console.log(`  portal leg walked: ${walked.join(' -> ')}`);
      }
    } catch (e) { console.log('  portal leg FAILED (the teleport walk goes on): ' + (e.message || e)); }
    for (const room of rooms) {
      if (ONLY.length && !ONLY.some(o => room.name.toLowerCase().includes(o.toLowerCase()))) continue;
      const tEnter = Date.now() - (globalThis.__memT0 || 0);   // ms on the .acct clock, for per-room peak/steady
      const p = await game.where(page, room.e);
      const y = p[1] > 2.6 ? 3 * Math.floor((p[1] + 0.4) / 3) : 0;
      // --cpu-room NAME (fp-engine, 2026-12-12: the frame path in a teleport burst): the main thread sampled (250 us) for
      // 20 s from 2 s before the teleport into that room, to <run>/room-<name>.cpuprofile. Best on a --profiling-funcs
      // wasm (named functions). Off unless asked: the profiler's own cost lands on that room's pop-in.
      const CPU_ROOM = L.arg('cpu-room', '');
      if (CPU_ROOM && room.name.toLowerCase().includes(CPU_ROOM.toLowerCase()) && globalThis.__cdp && !globalThis.__cpuDone) {
        globalThis.__cpuDone = true;
        const cdp = globalThis.__cdp, dirP = path.dirname(path.resolve(process.env.NET_LOG || 'net_fail.json'));
        const file = path.join(dirP, 'room-' + room.name.replace(/[^\w]+/g, '_') + '.cpuprofile');
        try {
          await cdp.send('Profiler.enable'); await cdp.send('Profiler.setSamplingInterval', { interval: 250 }); await cdp.send('Profiler.start');
          const tStart = Date.now() - (globalThis.__memT0 || 0);
          console.log(`  cpu profile: ${room.name}, from t ${tStart} ms (the teleport at +2 s), 20 s -> ${file}`);
          setTimeout(() => cdp.send('Profiler.stop').then(({ profile }) => { fs.writeFileSync(file, JSON.stringify(profile)); console.log(`  cpu profile written: ${file}`); })
            .catch(e => console.log('  cpu profile stop failed: ' + e.message)), 20000);
          await page.waitForTimeout(2000);
        } catch (e) { console.log('  cpu profile failed to start: ' + e.message); }
      }
      await game.cmd(page, L.OP.GOTO, pl, Math.round(p[0] * 1000), Math.round(y * 1000), Math.round(p[2] * 1000));
      await game.frames(page, 10);
      await page.waitForTimeout(7500);                           // the room's enter fade (3 s), its layers' (4 s)
      const ruined = await measure();
      // --shots DIR: the room as the keeper arrived (after the fades and one measure: 15 s in), and the meshes
      // drawn white at that moment (mesh texture residency)
      const shotDir = L.arg('shots', '');
      let arrived = null;
      if (shotDir) {
        fs.mkdirSync(shotDir, { recursive: true });
        await page.screenshot({ path: path.join(shotDir, room.name.replace(/[^\w]+/g, '_') + '.png') }).catch(() => {});
        arrived = await page.evaluate(MESHTEX_PROBE).catch(() => null);
        if (arrived && arrived.whiteDrawn) console.log(`  ${room.name}: ${arrived.whiteDrawn} mesh(es) drawn white 15 s after arriving: ${arrived.whiteNames.join(', ')}`);
      }
      await game.cmd(page, OP_DEBUG_SHELVE, pl, 0, 100);         // the room restored: its bed and all four stems
      await game.frames(page, 10);
      await page.waitForTimeout(14000);                          // the stingers (up to 8 s ducked) gone, the layers in
      const restored = await measure();
      const row = { room: room.name, x: +p[0].toFixed(1), ruined, restored, meshTex: arrived, t_enter: tEnter, t_leave: Date.now() - (globalThis.__memT0 || 0) };
      rows.push(row);
      console.log(`  ${room.name.padEnd(28)} ruined: amb ${f1(ruined[AMB])} mus ${f1(ruined[MUS])}   ` +
                  `restored: amb ${f1(restored[AMB])} mus ${f1(restored[MUS])}`);
    }
    // the rooms against each other
    const check = (label, pick, need) => {
      const vals = rows.map(pick), med = median(vals);
      console.log(`  ${label}: median ${f1(med)} LUFS`);
      rows.forEach((row, i) => {
        const v = vals[i];
        if (!Number.isFinite(v)) { if (need(row)) r.fail(`${row.room}: ${label} silent`); return; }
        if (Math.abs(v - med) > TOL) r.fail(`${row.room}: ${label} ${f1(v)} LUFS, ${f1(v - med)} LU from the median`);
      });
      return med;
    };
    const summary = {
      amb_ruined: check('ambience, ruined', x => x.ruined[AMB], () => true),
      amb_restored: check('ambience, restored', x => x.restored[AMB], () => true),
      mus_restored: check('music, restored', x => x.restored[MUS], () => false),
    };
    for (const row of rows) for (const [k, v] of [['ruined', row.ruined], ['restored', row.restored]])
      v.forEach((l, b) => { if (l > -14) r.fail(`${row.room} ${k}: the ${names[b]} bus at ${f1(l)} LUFS (over -14)`); });
    if (JSON_OUT) fs.writeFileSync(JSON_OUT, JSON.stringify({ buses: names, tol: TOL, summary, rooms: rows }, null, 1));
  } catch (e) {
    r.fail('error: ' + (e.stack || e));
  } finally {
    await browser.close();
    srv.stop();
  }
  console.log(r.failures.length ? `ROOM LOUDNESS: ${r.failures.length} FAILURE(S)` : 'ROOM LOUDNESS: ALL WITHIN TOLERANCE');
  process.exit(r.failures.length ? 1 : 0);
})();
