// remainder_probe.js [--web DIR] [--rooms 8] [--dwell 15] [--network] [--out DIR]: what the GH walk's REMAINDERS are made
// of (fp-memory, 2026-12-11; the lead: renderer 818 / GPU 1251 MB that BlissDiag does not account for, diagnose first:
// every candidate and what is left, in one run).
//
// WHY NOT PLAYWRIGHT: Playwright switches on DevTools' Network domain on every page (Network.enable, its default
// buffers), and DevTools then keeps each response's body in the renderer for its Network panel (blink's "buffer"
// partition: 244 MB in GH 20261211-2023's 12-minute dump, beside 7,840 NetworkResourcesData records, one per fetch).
// A player has no DevTools. So this probe drives Edge over the raw DevTools protocol (node's own WebSocket), with
// Network OFF; --network switches it on exactly as Playwright does, for the A/B.
//
// One run: the game booted (?memdiag=1, the walk's own accounting; ?nolock=1 and the pointer-lock stub), the keeper
// taken with OP_GOTO into --rooms rooms in authoring order, --dwell s each; every 10 s the processes' private bytes
// (this probe's own Edge only) with BlissDiag.mem()'s sum; after rooms 2, 5 and the last, at each CHECKPOINT:
//   * memory-infra (Chromium's own per-allocator accounting) for the renderer and the GPU process, summed by family;
//   * vmmap.py (VirtualQueryEx: committed memory by kind and allocation size) for the same two processes;
//   * BlissDiag.mem(): ours (wasm, JS, textures and buffers at D3D size ...).
// Printed per checkpoint: private bytes = ours + named by memory-infra + the rest, and the rest's shape (vmmap).
// <out>/remainder.json holds everything.
//
// EDGE ONLY (BLISS_CHROMIUM = msedge.exe), headless, ?nolock=1 and the stub (tests/lib/no_real_pointer_lock.js STUB)
// in every document before its first script; its own server on 127.0.0.1; its own temp profile, removed after.
// Only the Edge this probe spawns, and that Edge's children, are read or stopped.
'use strict';
const fs = require('fs'), os = require('os'), path = require('path'), cp = require('child_process');
const L = require(path.join(__dirname, '..', '..', 'tests', 'lib', 'e2e_game.js'));
const { STUB } = require(path.join(__dirname, '..', '..', 'tests', 'lib', 'no_real_pointer_lock.js'));
const WEB = path.resolve(L.arg('web', path.join(L.ROOT, 'build', 'web', 'bliss')));
const ROOMS = +L.arg('rooms', 8), DWELL = +L.arg('dwell', 15) * 1000, NETWORK = L.flag('network');
// --query 'a=1&b=2': more of the page's URL flags, after memdiag=1&nolock=1 (an A/B on one build, e.g. tex_renderable=0)
const QUERY = (L.arg('query', '') || '').replace(/^[?&]+/, '');
// --edge-arg '--enable-dawn-features=x,y' (repeatable): more switches for the probe's own Edge (a Dawn toggle A/B; test only,
// never a player's browser). Only --enable-dawn-features / --disable-dawn-features / --enable-features / --disable-features.
const EDGE_ARGS = process.argv.flatMap((a, i) => a === '--edge-arg' ? [process.argv[i + 1]] : []).filter(Boolean);
for (const a of EDGE_ARGS) if (!/^--(enable|disable)-(dawn-)?features=[\w,-]+$/.test(a)) { console.error('--edge-arg not allowed: ' + a); process.exit(2); }
const OUT = path.resolve(L.arg('out', path.join(L.ROOT, 'build', 'test-results', 'remainder-' + (NETWORK ? 'net' : 'plain'))));
const EDGE = L.edge();
const sleep = ms => new Promise(r => setTimeout(r, ms));
const T0 = Date.now(), now = () => Date.now() - T0;

// ---- raw CDP over node's WebSocket ----
function cdpConnect(url) {
  return new Promise((res, rej) => {
    const ws = new WebSocket(url);
    let id = 0; const wait = new Map(), on = new Map(), subs = new Map();
    const c = {
      send: (method, params = {}, sessionId) => new Promise((ok, no) => {
        const m = { id: ++id, method, params }; if (sessionId) m.sessionId = sessionId;
        wait.set(m.id, { ok, no, method }); ws.send(JSON.stringify(m));
      }),
      once: (method, sessionId) => new Promise(ok => { const k = method + '|' + (sessionId || ''); (on.get(k) || on.set(k, []).get(k)).push(ok); }),
      on: (method, fn) => { (subs.get(method) || subs.set(method, []).get(method)).push(fn); },   // every event of a kind
      close: () => { try { ws.close(); } catch (e) {} },
    };
    ws.onopen = () => res(c);
    ws.onerror = e => rej(new Error('CDP socket: ' + (e && e.message || e)));
    ws.onmessage = ev => {
      const m = JSON.parse(typeof ev.data === 'string' ? ev.data : Buffer.from(ev.data).toString());
      if (m.id && wait.has(m.id)) { const w = wait.get(m.id); wait.delete(m.id); m.error ? w.no(new Error(w.method + ': ' + m.error.message)) : w.ok(m.result); return; }
      for (const fn of subs.get(m.method) || []) { try { fn(m.params); } catch (e) {} }
      const k = m.method + '|' + (m.sessionId || ''), l = on.get(k);
      if (l && l.length) l.shift()(m.params);
    };
  });
}

// ---- this probe's Edge and its children only (filtered by parent pid in the query itself) ----
// PROOF A PID IS OURS (the lead, 2026-12-11): the browser is the process this probe spawned (its pid, still running:
// edge.exitCode null, so the pid cannot have been reused) AND its command line carries this probe's own temp profile;
// the renderer and GPU process are that browser's children (ParentProcessId). Never by image name. Anything that does
// not prove out is skipped: no query, no vmmap, no kill.
let edgePid = 0, edgeProc = null, PROF = '';
const ours = () => !!(edgePid > 0 && edgeProc && edgeProc.exitCode === null && edgeProc.signalCode === null);
const procs = () => !ours() ? Promise.resolve(null) : new Promise(res => cp.execFile('powershell.exe', ['-NoProfile', '-NonInteractive', '-Command',
  `@(Get-CimInstance Win32_Process -Filter "ProcessId=${edgePid | 0}") + @(Get-CimInstance Win32_Process -Filter "ParentProcessId=${edgePid | 0}") | ` +
  `Select-Object ProcessId,ParentProcessId,PrivatePageCount,CommandLine | ConvertTo-Json -Compress`],
  { windowsHide: true, maxBuffer: 64 << 20 }, (err, out) => {
    if (err) return res(null);
    let all; try { all = JSON.parse(out); } catch (e) { return res(null); }
    if (!Array.isArray(all)) all = [all];
    const self = all.find(p => p.ProcessId === edgePid);
    if (!ours() || !self || !(self.CommandLine || '').includes(PROF)) return res(null);   // not provably ours: skip
    const ty = p => (/--type=([\w-]+)/.exec(p.CommandLine || '') || [, 'browser'])[1];
    const kids = all.filter(p => p.ParentProcessId === edgePid);
    const rend = kids.filter(p => ty(p) === 'renderer').sort((x, y) => y.PrivatePageCount - x.PrivatePageCount)[0];
    const gpu = kids.find(p => ty(p) === 'gpu-process');
    const mb = b => Math.round(b / 104857.6) / 10;
    res({ renderer_pid: rend && rend.ProcessId, gpu_pid: gpu && gpu.ProcessId, renderer_mb: rend ? mb(rend.PrivatePageCount) : null, gpu_mb: gpu ? mb(gpu.PrivatePageCount) : null });
  }));
// WHERE THE GPU PROCESS'S BYTES LIVE (fp-engine, 2026-12-12): Windows' GPU Process Memory counters for the probe's own GPU
// process only (its pid in the instance name, proved ours as vmmap is): Dedicated (VRAM) and Shared (system memory the GPU
// uses), Local / Non Local, per adapter (luid), in MB. Says whether the GPU process's private bytes are VRAM accounted
// there or textures really held in system memory.
const gpuCounters = pid => !ours() || !(pid > 0) ? Promise.resolve(null) : new Promise(res => cp.execFile('powershell.exe', ['-NoProfile', '-NonInteractive', '-Command',
  `$c = '\\GPU Process Memory(pid_${pid | 0}_*)\\'; ` +
  `(Get-Counter -ErrorAction SilentlyContinue -Counter @(($c + 'Dedicated Usage'), ($c + 'Shared Usage'), ($c + 'Local Usage'), ($c + 'Non Local Usage'), ($c + 'Total Committed'))).CounterSamples | ` +
  `Select-Object InstanceName, Path, CookedValue | ConvertTo-Json -Compress`], { windowsHide: true, maxBuffer: 8 << 20 }, (err, out) => {
    let all; try { all = JSON.parse(out); } catch (e) { return res(null); }
    if (!Array.isArray(all)) all = [all];
    const r = {};
    for (const s of all) {
      if (!new RegExp('^pid_' + (pid | 0) + '_').test(s.InstanceName || '')) continue;      // only our own pid's instances
      const luid = (/luid_(0x[0-9a-f]+_0x[0-9a-f]+)/i.exec(s.InstanceName) || [, '?'])[1];
      const k = (/\\([^\\]+)$/.exec(s.Path) || [, '?'])[1].replace(/ usage$/i, '').replace(/\s+/g, '_').toLowerCase();
      (r[luid] = r[luid] || {})[k] = Math.round(((r[luid] || {})[k] || 0) + s.CookedValue / 1048576);
    }
    res(r);
  }));
const vmmap = pids => !ours() || !pids.length ? Promise.resolve([]) : new Promise(res => cp.execFile('python', ['-I', path.join(__dirname, 'vmmap.py'), ...pids.map(String)],
  { windowsHide: true, maxBuffer: 16 << 20 }, (err, out) => { try { res(JSON.parse(out)); } catch (e) { res([{ err: String(err || e) }]); } }));

// ---- memory-infra: one detailed dump, summed by allocator family per process ----
async function infra(bc, file) {
  const done = bc.once('Tracing.tracingComplete');
  await bc.send('Tracing.start', { transferMode: 'ReturnAsStream',
    traceConfig: { includedCategories: ['disabled-by-default-memory-infra'], excludedCategories: ['*'], memoryDumpConfig: { triggers: [] } } });
  const d = await bc.send('Tracing.requestMemoryDump', { deterministic: false, levelOfDetail: 'detailed' });
  await bc.send('Tracing.end');
  const { stream } = await done; const parts = [];
  for (;;) { const c = await bc.send('IO.read', { handle: stream, size: 1 << 20 }); parts.push(c.base64Encoded ? Buffer.from(c.data, 'base64') : Buffer.from(c.data)); if (c.eof) break; }
  await bc.send('IO.close', { handle: stream }).catch(() => {});
  const buf = Buffer.concat(parts); fs.writeFileSync(file, buf);
  const j = JSON.parse(buf.toString()), ev = Array.isArray(j) ? j : j.traceEvents;
  const out = {};
  const size = v => v && v.attrs && v.attrs.size ? parseInt(v.attrs.size.value, 16) / 1048576 : 0;
  const eff = v => v && v.attrs && v.attrs.effective_size ? parseInt(v.attrs.effective_size.value, 16) / 1048576 : size(v);
  // the families that hold bytes (effective size: a shared or owned part counted once), and the leaves the remainder hunt names
  const PICK = ['malloc', 'partition_alloc/partitions/array_buffer', 'partition_alloc/partitions/buffer', 'partition_alloc/partitions/fast_malloc',
                'partition_alloc/partitions/layout', 'v8', 'blink_gc', 'gpu', 'gpu/dawn', 'gpu/shared_images', 'gpu/transfer_memory', 'gpu/mapped_memory',
                'gpu/transfer_buffer_memory', 'skia', 'cc', 'canvas', 'discardable', 'shared_memory', 'web_cache', 'font_caches', 'mojo', 'media', 'webaudio', 'site_storage'];
  for (const e of ev) {
    if (e.ph !== 'v' || !e.args || !e.args.dumps || !e.args.dumps.allocators) continue;
    const a = e.args.dumps.allocators, row = {};
    for (const k of PICK) if (a[k]) row[k] = Math.round(eff(a[k]) * 10) / 10;
    // the DevTools records (one per response kept for the Network panel)
    for (const [k, v] of Object.entries(a)) if (/NetworkResourcesData/.test(k)) row['devtools_records_mb'] = Math.round(size(v) * 10) / 10;
    out[e.pid] = row;
  }
  return { ok: !!d.success, byPid: out };
}

(async () => {
  fs.mkdirSync(OUT, { recursive: true });
  const srv = await L.serve(WEB);
  const prof = fs.mkdtempSync(path.join(os.tmpdir(), 'mm-remainder-'));
  const edge = cp.spawn(EDGE, ['--headless=new', '--remote-debugging-port=0', '--user-data-dir=' + prof, '--no-first-run', '--no-default-browser-check',
    '--allow-insecure-localhost', '--enable-unsafe-webgpu', '--enable-gpu', '--ignore-gpu-blocklist', '--use-angle=d3d11',
    '--disable-background-timer-throttling', '--disable-renderer-backgrounding', '--disable-backgrounding-occluded-windows', ...EDGE_ARGS, 'about:blank'],
    { stdio: 'ignore', windowsHide: true });
  edgePid = edge.pid | 0; edgeProc = edge; PROF = prof;
  const stop = () => { if (!ours()) return; try { cp.execFileSync('taskkill', ['/T', '/F', '/PID', String(edgePid)], { stdio: 'ignore' }); } catch (e) {} };
  const rows = [], checks = [];
  let code = 0, adapter = null;
  try {
    let port = 0;
    for (let i = 0; i < 120 && !port; i++) { await sleep(250); try { port = +fs.readFileSync(path.join(prof, 'DevToolsActivePort'), 'utf8').split('\n')[0]; } catch (e) {} }
    if (!port) throw new Error('Edge gave no DevTools port');
    const ver = await (await fetch(`http://127.0.0.1:${port}/json/version`)).json();
    const bc = await cdpConnect(ver.webSocketDebuggerUrl);
    // THE PAGE IN FRONT (2026-12-12, fp-tests: the first run never came up): a tab made with createTarget beside Edge's own
    // about:blank is a BACKGROUND tab, and a hidden page gets no animation frames, so the game's frame loop never ran. Use
    // the window's own page (the one Edge opened), brought to front, with focus emulated, as Playwright's page is.
    const { targetInfos } = await bc.send('Target.getTargets');
    let targetId = ((targetInfos || []).find(t => t.type === 'page') || {}).targetId;
    if (!targetId) targetId = (await bc.send('Target.createTarget', { url: 'about:blank', newWindow: true })).targetId;
    const { sessionId: S } = await bc.send('Target.attachToTarget', { targetId, flatten: true });
    await bc.send('Page.bringToFront', {}, S).catch(() => {});
    await bc.send('Emulation.setFocusEmulationEnabled', { enabled: true }, S).catch(() => {});
    // the page's console and exceptions, to <out>/console.log (what the page said if it does not come up)
    await bc.send('Runtime.enable', {}, S);
    const conLog = path.join(OUT, 'console.log');
    bc.on('Runtime.consoleAPICalled', p => { try { fs.appendFileSync(conLog, `${p.type}: ${(p.args || []).map(a => a.value !== undefined ? a.value : a.description).join(' ')}\n`); } catch (e) {} });
    bc.on('Runtime.exceptionThrown', p => { try { fs.appendFileSync(conLog, `EXCEPTION: ${(p.exceptionDetails.exception || {}).description || p.exceptionDetails.text}\n`); } catch (e) {} });
    await bc.send('Emulation.setDeviceMetricsOverride', { width: 1280, height: 720, deviceScaleFactor: 1, mobile: false }, S);
    await bc.send('Page.enable', {}, S);
    await bc.send('Page.addScriptToEvaluateOnNewDocument', { source: `(${STUB.toString()})();` +
      `try { localStorage.setItem('bliss:persist:mm.title', 'skip'); } catch (e) {} window.BLISS_MEMDIAG = 1;` }, S);
    if (NETWORK) await bc.send('Network.enable', {}, S);                // as Playwright does: DevTools keeps the bodies
    const ev = async (expr, timeout = 60000) => {
      const r = await bc.send('Runtime.evaluate', { expression: expr, awaitPromise: true, returnByValue: true, timeout }, S);
      if (r.exceptionDetails) throw new Error('page: ' + (r.exceptionDetails.exception && r.exceptionDetails.exception.description || r.exceptionDetails.text));
      return r.result.value;
    };
    console.log(`remainder_probe: ${NETWORK ? 'WITH' : 'WITHOUT'} DevTools Network; ${ROOMS} rooms x ${DWELL / 1000} s; query ${QUERY || '-'}; edge args ${EDGE_ARGS.join(' ') || '-'}; out ${OUT}`);
    await bc.send('Page.navigate', { url: srv.base + '/game.html?memdiag=1&nolock=1' + (QUERY ? '&' + QUERY : '') }, S);
    // the game up: its exports, the lighting's stats, in the game, and the game ready (BLISS_BOOT.game_ready; GAME_READY_SINCE
    // is only the wait for it and goes back to 0 once it is marked: 2 of 3 runs missed that window, fp-tests 20261212-2030)
    for (let i = 0; i < 240; i++) {
      await sleep(500);
      const ok = await ev(`typeof Module !== 'undefined' && !!Module._bliss_high_index && typeof BlissLighting !== 'undefined' && typeof inGame !== 'undefined' && inGame && ((window.BLISS_BOOT && BLISS_BOOT.game_ready !== undefined) || (typeof GAME_READY_SINCE !== 'undefined' && GAME_READY_SINCE > 0))`).catch(() => false);
      if (ok) break;
      if (i === 239) {                                                // say where it stood, and keep a picture of it
        const st = await ev(`JSON.stringify({ vis: document.visibilityState, focus: document.hasFocus(), gpu: !!navigator.gpu, module: typeof Module !== 'undefined',
          exports: typeof Module !== 'undefined' && !!Module._bliss_high_index, lighting: typeof BlissLighting !== 'undefined',
          ready: typeof GAME_READY_SINCE !== 'undefined' ? GAME_READY_SINCE : 'undef', inGame: typeof inGame !== 'undefined' ? inGame : 'undef',
          hold: typeof BOOT_HOLD !== 'undefined' ? BOOT_HOLD : 'undef', boot: window.BLISS_BOOT || null,
          note: (document.getElementById('loadnote') || {}).innerText || null })`).catch(e => 'state unreadable: ' + e.message);
        console.log('  page state: ' + st);
        try { const s = await bc.send('Page.captureScreenshot', { format: 'png' }, S); fs.writeFileSync(path.join(OUT, 'not_up.png'), Buffer.from(s.data, 'base64')); } catch (e) {}
        throw new Error('the game did not come up in 120 s (page state above; console.log and not_up.png in the out folder)');
      }
    }
    console.log(`  game ready at ${(now() / 1000).toFixed(1)} s`);
    // WHICH GPU (the test box has two: an NVIDIA RTX and an AMD iGPU, whose memory is the system's): the adapter the page's
    // device would get, as the shell asks for it (high-performance); Dawn's defaults and what 'GPU process private' holds differ
    adapter = await ev(`navigator.gpu ? navigator.gpu.requestAdapter({ powerPreference: 'high-performance' }).then(a => a && a.info ? JSON.stringify({ vendor: a.info.vendor, architecture: a.info.architecture, description: a.info.description }) : 'no adapter') : 'no navigator.gpu'`).catch(e => 'unreadable: ' + e.message);
    console.log('  webgpu adapter: ' + adapter);
    const sample = async tag => {
      const [pr, m] = await Promise.all([procs(), ev(`(typeof BlissDiag !== 'undefined' && BlissDiag.mem) ? BlissDiag.mem() : null`).catch(() => null)]);
      const row = { t: now(), tag, proc: pr, sum: m && m.sum, wasm_mb: m && m.wasm && m.wasm.reserved_mb, js: m && m.js, gpu: m && m.gpu && { tex: m.gpu.textures, buf: m.gpu.buffers }, live: m && m.live };
      if (pr && m && m.sum) row.rest = { renderer_mb: Math.round(pr.renderer_mb - m.sum.renderer_mb), gpu_mb: Math.round(pr.gpu_mb - m.sum.gpu_mb) };
      rows.push(row); return row;
    };
    const timer = setInterval(() => sample('').catch(() => {}), 10000);
    await sleep(20000);
    const rooms = await ev(`(() => { const out = []; const c = COMPID.MMRoom; for (let i = 0, k = Module._bliss_comp_count(c[0]); i < k; i++) { const e = Module._bliss_comp_instance_entity(c[0], i); out.push({ e, name: UTF8ToString(Module._bliss_object_name(e)).replace(/^Room: /, '') }); } return out.sort((a, b) => a.e - b.e); })()`);
    const pl = await ev(`(() => { for (let e = 0; e <= Module._bliss_high_index(); e++) if (UTF8ToString(Module._bliss_object_name(e)) === 'Librarian') return e; return -1; })()`);
    if (pl < 0 || !rooms.length) throw new Error(`no Librarian (${pl}) or no rooms (${rooms.length})`);
    const CHECK = new Set([2, 5, Math.min(ROOMS, rooms.length) - 1]);
    // AFTER BOOT, before any room walked (fp-engine: do the big GPU-process blocks come with the device?)
    { const s = await sample('check boot');
      const vm = s.proc ? await vmmap([s.proc.renderer_pid, s.proc.gpu_pid].filter(Boolean)) : [];
      const gc = s.proc ? await gpuCounters(s.proc.gpu_pid) : null;
      checks.push({ room: '(boot)', before: s, after: s, infra: null, vmmap: vm, gpu_counters: gc });
      const v = vm.find(x => s.proc && x.pid === s.proc.gpu_pid) || {};
      console.log(`  boot checkpoint: GPU private ${s.proc && s.proc.gpu_mb} MB, ours ${s.sum && s.sum.gpu_mb}; GPU counters ${JSON.stringify(gc)}` +
        (v.private_by_size ? '; vmmap private by size: ' + Object.entries(v.private_by_size).map(([b2, x]) => `${b2} ${x.mb} (${x.n})`).join(', ') : '')); }
    for (let k = 0; k < Math.min(ROOMS, rooms.length); k++) {
      const room = rooms[k];
      await ev(`(() => { const H = typeof HEAPF32 !== 'undefined' ? HEAPF32 : Module.HEAPF32; let v = H.subarray(Module._bliss_entity_view() / 4 + ${room.e} * 10);
        const c = COMPID.MMRoom;   // (the room's group: its box's middle authored)
        if (c[1].centred !== undefined && Module._bliss_comp_get(c[0], ${room.e}, c[1].centred) > 0) v = ['centre_x', 'centre_y', 'centre_z'].map(k => Module._bliss_comp_get(c[0], ${room.e}, c[1][k]) / 1000);
        const y = v[1] > 2.6 ? 3 * Math.floor((v[1] + 0.4) / 3) : 0;
        return Module._bliss_cmd_game(${L.OP.GOTO}, ${pl}, Math.round(v[0] * 1000), Math.round(y * 1000), Math.round(v[2] * 1000), 0); })()`);
      console.log(`  ${(now() / 1000).toFixed(0)} s  room ${k + 1}: ${room.name}`);
      await sleep(DWELL);
      if (!CHECK.has(k)) continue;
      // CHECKPOINT: private bytes, ours, memory-infra, vmmap: one moment, as close together as the dump allows
      const s = await sample('check ' + room.name);
      const inf = await infra(bc, path.join(OUT, `infra-room${k + 1}.json`)).catch(e => ({ ok: false, err: String(e) }));
      const vm = s.proc ? await vmmap([s.proc.renderer_pid, s.proc.gpu_pid].filter(Boolean)) : [];
      const gc = s.proc ? await gpuCounters(s.proc.gpu_pid) : null;
      const s2 = await sample('after ' + room.name);
      const one = { room: room.name, before: s, after: s2, infra: inf, vmmap: vm, gpu_counters: gc };
      console.log(`    GPU counters (MB per adapter): ${JSON.stringify(gc)}`);
      checks.push(one);
      const named = pid => (inf.byPid && inf.byPid[pid]) || {};
      for (const [what, pid, priv, ours] of [['renderer', s.proc.renderer_pid, s.proc.renderer_mb, s.sum && s.sum.renderer_mb], ['GPU', s.proc.gpu_pid, s.proc.gpu_mb, s.sum && s.sum.gpu_mb]]) {
        const n = named(pid), v = vm.find(x => x.pid === pid) || {};
        console.log(`    ${what.padEnd(8)} private ${priv} MB = ours ${ours} + rest ${Math.round(priv - ours)};  memory-infra: ` +
          Object.entries(n).filter(([, mb]) => mb >= 1).map(([k2, mb]) => `${k2} ${mb}`).join(', '));
        if (v.private_mb != null) console.log(`             vmmap: private ${v.private_mb}, mapped ${v.mapped_mb}, image ${v.image_mb}; private by allocation size: ` +
          Object.entries(v.private_by_size).map(([b, x]) => `${b} ${x.mb} (${x.n})`).join(', ') + '; mapped: ' + Object.entries(v.mapped_by_size).map(([b, x]) => `${b} ${x.mb} (${x.n})`).join(', '));
      }
    }
    clearInterval(timer);
    const peak = k => Math.max(...rows.filter(r => r.rest).map(r => r.rest[k]));
    console.log(`  rest peaks over ${rows.length} samples: renderer ${peak('renderer_mb')} MB, GPU ${peak('gpu_mb')} MB (${NETWORK ? 'with' : 'without'} DevTools Network)`);
    bc.close();
  } catch (e) { console.log('FAIL: ' + (e && e.stack || e)); code = 1; }
  finally {
    fs.writeFileSync(path.join(OUT, 'remainder.json'), JSON.stringify({ network: NETWORK, query: QUERY, edge_args: EDGE_ARGS, adapter, rooms: ROOMS, dwell_ms: DWELL, samples: rows, checkpoints: checks }, null, 1));
    stop(); srv.stop();
    await sleep(1500); try { fs.rmSync(prof, { recursive: true, force: true }); } catch (e) {}
  }
  process.exit(code);
})();
