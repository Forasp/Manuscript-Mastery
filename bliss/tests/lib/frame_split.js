// WHERE A SLOW FRAME'S TIME WENT (docs/lighting.md > Where a slow frame's time goes). A measuring tool for tests: nothing of it is
// in the player page. install() is injected before the page loads and wraps the page's own stages from outside:
//   the page      the engine's frame (with the profiler's C++ zones), each stage of the drawing, the sound, the files...
//   the graphics  pipelines made, textures and buffers made and filled, the submit; the GPU's own time per pass
//   the counts    ticks run, shadow faces redrawn, draws, uploads, the script heap, the render scale
// and trace() adds what a page cannot see: garbage collection, the main thread's other tasks, the browser's GPU process.
// split() then gives every slow frame's EXTRA time (over the ordinary frames' median) to those parts. What no part
// explains is reported as "unaccounted", never left out.
//
//   const FS = require('./lib/frame_split.js');
//   await ctx.addInitScript(FS.install);  ...  await FS.start(page); walk; const rec = await FS.stop(page);
//   console.log(FS.text(FS.split(rec)));
'use strict';

// ---- in the page -------------------------------------------------------------------------------
const install = () => {
  if (window.__fs) return;
  const MAXF = 60000, MAXP = 64, MAXZ = 220, MAXG = 16, FIX = 24, MAXW = 3;
  const fs = window.__fs = { on: false, armed: false, n: 0, base: 1000, parts: [], zones: [], passes: [], events: [], marks: [], skipped: [], rafs: [], watch: [] };
  const now = () => performance.now();
  let T = null, F = null, B = null, Z = null, G = null, W7 = null;      // fixed columns; in-frame, between-frame parts; zones; GPU passes
  // the open record's parts; the rAF callback owns `cur`, anything outside it goes to `out`
  const cur = new Float64Array(MAXP), out = new Float64Array(MAXP), cnt = new Float64Array(8);
  const C = { uploads: 0, bytes: 1, pipes: 2, textures: 3, buffers: 4, meshes: 5, asks: 6, submits: 7 };
  const stack = new Int32Array(64), from = new Float64Array(64);
  let sp = 0, inLoop = false, drew = false, raf0 = 0;
  const id = name => { let i = fs.parts.indexOf(name); if (i < 0) { i = fs.parts.length; if (i >= MAXP) throw new Error('frame_split: too many parts'); fs.parts.push(name); } return i; };
  // EXCLUSIVE time: entering a part stops the one around it, so the parts of a frame add up to the frame
  const enter = i => {
    const t = now();
    if (sp) (inLoop ? cur : out)[stack[sp - 1]] += t - from[sp - 1];
    stack[sp] = i; from[sp] = t; sp++;
  };
  const leave = () => {
    const t = now(); sp--;
    (inLoop ? cur : out)[stack[sp]] += t - from[sp];
    if (sp) from[sp - 1] = t;
  };
  const wrap = (o, k, name, after) => {
    const f = o && o[k];
    if (typeof f !== 'function') { fs.skipped.push(k); return; }
    const i = id(name);
    const g = function () {
      if (!fs.on || sp > 60) return f.apply(this, arguments);
      const t0 = after ? now() : 0;
      enter(i);
      try { return f.apply(this, arguments); } finally { leave(); if (after) after(arguments, now() - t0); }
    };
    try { o[k] = g; } catch (e) { fs.skipped.push(k); return; }
    if (o[k] !== g) fs.skipped.push(k);
  };
  const event = (kind, what, ms) => { if (fs.events.length < 20000) fs.events.push([fs.n, +now().toFixed(1), kind, String(what || '').slice(0, 80), +ms.toFixed(2)]); };

  const arm = () => {
    const L = id('loop, the rest');
    // the engine's frame, and its zones as the profiler's ring holds them right after it
    const bf = Module._bliss_frame, iF = id('engine frame'), iT = id('this tool');
    Module._bliss_frame = function (dt) {
      if (!fs.on) return bf(dt);
      const t0 = Module._bliss_current_tick();
      enter(iF); drew = true;
      try { return bf(dt); } finally {
        leave(); enter(iT);
        const o = fs.n * FIX;
        T[o + 5] = Module._bliss_current_tick() - t0;
        if (Module._bliss_capture_read(1) > 0) {
          const p = Module._bliss_capture_buffer() >> 2, H = Module.HEAPF32, n = Math.min(MAXZ, Module._bliss_capture_zone_count());
          T[o + 6] = H[p + 3];
          for (let z = 0; z < n; z++) Z[fs.n * MAXZ + z] = H[p + 5 + z * 2 + 1];
        }
        leave();
      }
    };
    for (const [k, name] of [['_bliss_render_instance_count', 'draw: instance list (C++)'], ['_bliss_render_instances', 'draw: instance list (C++)'], ['_bliss_render_draw_list', 'draw: instance list (C++)'],
      ['_bliss_render_lights', 'draw: light list (C++)'], ['_bliss_render_light_count', 'draw: light list (C++)'],
      ['_bliss_render_sprite_count', 'draw: sprites'], ['_bliss_render_sprites', 'draw: sprites'], ['_bliss_ui_draw_list', 'UI: layout (C++)'],
      ['_bliss_stream_wants', 'asset streaming']])
      if (typeof Module[k] === 'function') wrap(Module, k, name);
    for (const [k, name] of [['streamTick', 'asset streaming'], ['materialSync', 'asset streaming'], ['meshTexDrawn', 'asset streaming'],
      ['viewJudge', 'asset streaming'], ['viewJudgeSync', 'asset streaming'],
      ['refreshCamera', 'draw: the rest'], ['renderViewport', 'draw: the rest'], ['renderGL', 'draw: the rest'], ['buildSpriteBatch', 'draw: sprites'],
      ['renderBlissUI', 'UI: painting'], ['drawCaptions', 'UI: painting'], ['gfxFrame', 'graphics settings'], ['resize', 'graphics settings: resize'],
      ['audioDrain', 'sound'], ['audioLoad', 'sound'], ['shellServices', 'shell services'], ['persistFlush', 'files and saves'],
      ['pumpUiEvents', 'input'], ['pollPads', 'input'], ['loadBmesh', 'mesh parsing']])
      wrap(window, k, name);
    if (typeof BlissLighting !== 'undefined') {
      wrap(BlissLighting, 'frameInputs', 'draw: light list (C++)');
      wrap(BlissLighting, 'stream', 'asset streaming');
      wrap(BlissLighting, 'render', 'draw: passes (JS)');
      wrap(BlissLighting, 'sendSockets', 'draw: the rest');
    }
    if (typeof BlissWebGPU !== 'undefined') {
      const W = BlissWebGPU;
      wrap(W, 'render', 'draw: passes (JS)');
      wrap(W, 'outlines', 'draw: passes (JS)');
      wrap(W, 'registerMesh', 'upload: meshes', (a, ms) => { cnt[C.meshes]++; event('mesh', a[0], ms); });
      wrap(W, 'setMaterial', 'upload: materials', (a, ms) => event('material', a[0], ms));
      if (W.setGpuTiming) {                        // (a device without timestamps: the passes stay empty)
        // every frame is timed; the page's own timing (dynamic resolution) goes on getting the frames it asked for
        const set = W.setGpuTiming, begin = W.beginGpuFrame, render = W.render;
        let theirs = null, asked = -1;
        const wants = new Map();
        W.setGpuTiming = fn => { theirs = fn; };
        W.beginGpuFrame = tag => { asked = tag; };
        if (typeof GFX !== 'undefined') GFX.gpuHooked = false;      // the page hands its own timing over again
        set((tag, t) => {
          if (wants.has(tag)) { const a = wants.get(tag); wants.delete(tag); if (theirs) theirs(a, t); }
          if (!fs.on || tag < fs.base || tag - fs.base >= MAXF) return;
          for (const k in t) { let i = fs.passes.indexOf(k); if (i < 0 && fs.passes.length < MAXG) { i = fs.passes.length; fs.passes.push(k); } if (i >= 0) G[(tag - fs.base) * MAXG + i] = t[k]; }
        });
        W.render = function () {
          const tag = fs.base + fs.n;
          if (asked >= 0) { if (wants.size > 64) wants.clear(); wants.set(tag, asked); asked = -1; }
          begin(tag);
          return render.apply(this, arguments);
        };
      }
    }
    if (typeof GPUDevice !== 'undefined') {
      const D = GPUDevice.prototype, Q = GPUQueue.prototype;
      for (const k of ['createRenderPipeline', 'createComputePipeline', 'createShaderModule'])
        wrap(D, k, 'GPU: pipelines made', (a, ms) => { cnt[C.pipes]++; event('pipeline', k + ' ' + ((a[0] && a[0].label) || ''), ms); });
      for (const k of ['createRenderPipelineAsync', 'createComputePipelineAsync'])
        wrap(D, k, 'GPU: pipelines made', (a, ms) => { cnt[C.pipes]++; event('pipeline', k, ms); });
      wrap(D, 'createTexture', 'GPU: textures made', (a, ms) => { cnt[C.textures]++; const s = a[0].size; event('texture', (s.width || s[0]) + 'x' + (s.height || s[1]) + ' ' + a[0].format, ms); });
      wrap(D, 'createBuffer', 'GPU: buffers made', () => { cnt[C.buffers]++; });
      wrap(Q, 'writeTexture', 'GPU: texture uploads', a => { cnt[C.uploads]++; cnt[C.bytes] += (a[1] && a[1].byteLength) || 0; });
      wrap(Q, 'copyExternalImageToTexture', 'GPU: texture uploads', a => { cnt[C.uploads]++; const s = a[2]; cnt[C.bytes] += 4 * (s.width || s[0]) * (s.height || s[1]); });
      wrap(Q, 'writeBuffer', 'GPU: buffer writes');
      wrap(Q, 'submit', 'GPU: submit', () => { cnt[C.submits]++; });
    }
    // the loop's own callback is the frame
    const raf = window.requestAnimationFrame;
    let last = 0;
    window.requestAnimationFrame = cb => raf.call(window, cb.name !== 'loop' ? cb : ts => {
      if (!fs.on || fs.n >= MAXF) return cb(ts);
      if (raf0 && fs.rafs.length < 200000) fs.rafs.push(ts - raf0);
      raf0 = ts;
      sp = 0; inLoop = true; drew = false; cur.fill(0); enter(L);
      const start = now();
      try { cb(ts); } finally {
        while (sp) leave();
        inLoop = false;
        // a callback the frame cap skipped is not a frame: its little time lies between two frames
        if (!drew) for (let k = 0; k < MAXP; k++) out[k] += cur[k];
        else {
        const n = fs.n, o = n * FIX, end = now(), st = (typeof BlissLighting !== 'undefined' && BlissLighting.stats) || {};
        T[o] = ts; T[o + 1] = last ? ts - last : 0; T[o + 2] = start; T[o + 3] = end; last = ts;
        T[o + 7] = st.cubeFaces || 0; T[o + 8] = st.shadowDraws || 0; T[o + 9] = typeof drawCalls === 'number' ? drawCalls : 0;
        T[o + 10] = performance.memory ? performance.memory.usedJSHeapSize : 0;
        T[o + 11] = window.blissGraphics ? blissGraphics.scale : 0;
        const e = Module._bliss_camera_eye() >> 2, v = Module._bliss_camera_vp() >> 2, H = Module.HEAPF32;
        T[o + 12] = H[e]; T[o + 13] = H[e + 1]; T[o + 14] = H[e + 2]; T[o + 15] = Math.atan2(H[v + 3], H[v + 11]);   // where it looks
        for (let k = 0; k < 8; k++) T[o + 16 + k] = cnt[k];
        cnt.fill(0);
        for (let k = 0; k < MAXP; k++) { F[n * MAXP + k] = cur[k]; B[n * MAXP + k] = out[k]; }
        out.fill(0);
        for (let k = 0; k < fs.watch.length && k < MAXW; k++) { const p = Module._bliss_render_drawn_pose(fs.watch[k]) >> 2, H2 = Module.HEAPF32; for (let j = 0; j < 7; j++) W7[(n * MAXW + k) * 7 + j] = H2[p + j]; }
        fs.n = n + 1;
        }
      }
    });
    fs.reset = () => {
      T = new Float64Array(MAXF * FIX); F = new Float32Array(MAXF * MAXP); B = new Float32Array(MAXF * MAXP);
      Z = new Float32Array(MAXF * MAXZ); G = new Float32Array(MAXF * MAXG); W7 = new Float32Array(MAXF * MAXW * 7);
      fs.base += fs.n + 100;                       // a timing still on its way is not a new frame's
      fs.n = 0; fs.events = []; fs.marks = []; fs.rafs = []; raf0 = 0; last = 0; out.fill(0); cnt.fill(0);
    };
    fs.take = () => {
      const n = fs.n, z = Math.min(MAXZ, Module._bliss_capture_zone_count()), names = [], S = Module.UTF8ToString;
      for (let i = 0; i < z; i++) names.push(S(Module._bliss_capture_zone_name(i)));
      const cut = (A, w, m) => { const r = []; for (let i = 0; i < n; i++) { const q = []; for (let k = 0; k < m; k++) q.push(+A[i * w + k].toFixed(3)); r.push(q); } return r; };
      const q = fs.rafs.slice().sort((a, b) => a - b);
      return { version: 2, refresh: q[Math.floor(q.length * 0.1)] || 0, cap: typeof GFX !== 'undefined' ? GFX.cap : 0, watched: cut(W7, MAXW * 7, 7 * Math.min(MAXW, fs.watch.length)), parts: fs.parts.slice(), zones: names, passes: fs.passes.slice(), events: fs.events, marks: fs.marks, skipped: fs.skipped,
               frames: cut(T, FIX, FIX), inside: cut(F, MAXP, fs.parts.length), between: cut(B, MAXP, fs.parts.length),
               zone: cut(Z, MAXZ, z), gpu: cut(G, MAXG, fs.passes.length) };
    };
    fs.armed = true;
  };
  const t = setInterval(() => {
    if (typeof renderViewport !== 'function' || typeof Module === 'undefined' || !Module._bliss_frame || !Module._bliss_capture_read) return;
    if (typeof GL === 'undefined' || !GL.backend || (GL.backend === 'webgpu' && !BlissWebGPU.device)) return;   // the backend is chosen
    clearInterval(t); arm();
  }, 20);
};

// watch: up to three entities whose drawn poses are written down with each frame (rec.watched)
async function start(page, watch = []) {
  await page.waitForFunction(() => window.__fs && window.__fs.armed, null, { timeout: 240000 });
  await page.evaluate(w => {
    __fs.watch = w; __fs.reset(); Module._bliss_set_profiling(1); __fs.on = true;
    performance.mark('frame_split:sync'); __fs.sync = performance.getEntriesByName('frame_split:sync').pop().startTime;
  }, watch);
}
const mark = (page, name) => page.evaluate(m => { __fs.marks.push([__fs.n, performance.now(), m]); }, name);
async function stop(page) {
  return page.evaluate(() => { __fs.on = false; Module._bliss_set_profiling(0); const r = __fs.take(); r.sync = __fs.sync; return r; });
}

// ---- what the page cannot see: a browser trace over the same stretch ----
const CATEGORIES = ['blink.user_timing', 'devtools.timeline', 'disabled-by-default-devtools.timeline', 'v8', '__metadata'];
const traceStart = (browser, page) => browser.startTracing(page, { categories: CATEGORIES });
// the trace's spans on the page's clock: { gc, main, gpuProcess }, each [start, ms, name]
async function traceStop(browser, rec) {
  const ev = JSON.parse((await browser.stopTracing()).toString('utf8')).traceEvents;
  return rec ? (rec.trace = readTrace(ev, rec.sync)) : null;
}
function readTrace(ev, sync) {
  const s = ev.find(e => e.name === 'frame_split:sync' && /user_timing/.test(e.cat));
  if (!s) throw new Error('frame_split: the trace has no sync mark');
  const off = s.ts / 1000 - sync, names = new Map();
  for (const e of ev) if (e.name === 'thread_name') names.set(e.pid + ':' + e.tid, e.args.name);
  const R = { gc: [], main: [], gpuProcess: [] };
  for (const e of ev) {
    if (e.ph !== 'X' || !(e.dur > 0)) continue;
    const span = [e.ts / 1000 - off, e.dur / 1000, e.name];
    if (e.pid === s.pid && e.tid === s.tid) {
      if (e.name === 'MinorGC' || e.name === 'MajorGC') R.gc.push(span);
      else if (/RunTask$/.test(e.name)) R.main.push(span);
    } else if (names.get(e.pid + ':' + e.tid) === 'CrGpuMain' && /RunTask$/.test(e.name)) R.gpuProcess.push(span);
  }
  for (const k in R) R[k].sort((a, b) => a[0] - b[0]);
  return R;
}

// ---- the split ---------------------------------------------------------------------------------
const median = a => { if (!a.length) return 0; const b = a.slice().sort((x, y) => x - y); return b[b.length >> 1]; };
const pct = (a, p) => { if (!a.length) return 0; const b = a.slice().sort((x, y) => x - y); return b[Math.min(b.length - 1, Math.floor(b.length * p))]; };
const overlap = (spans, a, b) => {                        // the ms of sorted spans inside [a, b], nested ones counted once
  let lo = 0, hi = spans.length;
  while (lo < hi) { const m = (lo + hi) >> 1; if (spans[m][0] < a - 400) lo = m + 1; else hi = m; }
  let sum = 0, done = a;
  for (let i = lo; i < spans.length && spans[i][0] < b; i++) {
    const s = Math.max(done, spans[i][0]), e = Math.min(b, spans[i][0] + spans[i][1]);
    if (e > s) { sum += e - s; done = e; }
  }
  return sum;
};
const FIXED = { ts: 0, gap: 1, start: 2, end: 3, ticks: 5, cost: 6, faces: 7, shadowDraws: 8, draws: 9, heap: 10, scale: 11, x: 12, y: 13, z: 14, look: 15,
                uploads: 16, bytes: 17, pipes: 18, textures: 19, buffers: 20, meshes: 21 };

// slow: a gap over `times` the ordinary gap. range: [from, to) record numbers (a lap).
// A gap is what happened between two frames' starts: frame i-1's callback, then whatever ran until frame i's began.
function split(rec, o = {}) {
  const X = FIXED, fr = rec.frames, P = rec.parts, [a, b] = o.range || [0, fr.length], tr = rec.trace;
  const refresh = o.refresh || rec.refresh || pct(fr.slice(1).map(f => f[X.gap]).filter(g => g > 1), 0.1);
  const interval = Math.max(refresh, rec.cap ? 1000 / rec.cap : 0);     // the display's step, or the page's own frame cap
  const rows = [];
  for (let i = Math.max(1, a + 1); i < b; i++) {
    const f = fr[i - 1], g = fr[i], t0 = f[X.start], t1 = g[X.start], gap = t1 - t0, cb = f[X.end] - t0, part = {};
    P.forEach((n, k) => { const v = rec.inside[i - 1][k]; if (v) part[n] = (part[n] || 0) + v; });
    let gcIn = 0, gcOut = 0, other = 0, outside = 0;
    P.forEach((n, k) => { const v = rec.between[i][k]; if (v) { part[n + ' (between frames)'] = v; outside += v; } });
    if (tr) {
      gcIn = overlap(tr.gc, t0, f[X.end]); gcOut = overlap(tr.gc, f[X.end], t1);
      other = Math.max(0, overlap(tr.main, f[X.end], t1) - outside - gcOut);
    }
    if (gcIn) {                                            // it ran inside some part: out of the largest, so it counts once
      let big = null; for (const n in part) if (!/between/.test(n) && (!big || part[n] > part[big])) big = n;
      if (big) part[big] = Math.max(0, part[big] - gcIn);
    }
    part['garbage collection'] = gcIn + gcOut;
    part['other browser tasks'] = other;
    const idle = Math.max(0, gap - cb - outside - gcOut - other);
    // the main thread had nothing to do: the GPU process was still at work, or the next display step had not come
    const wait = tr ? Math.min(idle, overlap(tr.gpuProcess, f[X.end], t1)) : 0;
    part["waiting on the browser's GPU process"] = wait;
    part['waiting for the display or the cap'] = Math.min(idle - wait, interval);
    part.unaccounted = Math.max(0, idle - wait - interval);
    const pass = {}; let gpu = 0;
    rec.passes.forEach((n, k) => { const v = rec.gpu[i - 1][k]; pass[n] = v; gpu += v; });
    const zone = {}; rec.zones.forEach((n, k) => { const v = rec.zone[i - 1][k]; if (v && !/^(render|view)\./.test(n)) zone[n] = v; });   // (those run after the ring is read: the parts have them)
    rows.push({ i, t: t1, gap, cb, part, pass, gpu, zone, gcMs: gcIn + gcOut, ticks: f[X.ticks], faces: f[X.faces], shadowDraws: f[X.shadowDraws], draws: f[X.draws],
                uploads: f[X.uploads], bytes: f[X.bytes], pipes: f[X.pipes], textures: f[X.textures], meshes: f[X.meshes], scale: f[X.scale],
                rescaled: i > 1 && f[X.scale] !== fr[i - 2][X.scale], x: f[X.x], y: f[X.y], z: f[X.z], look: f[X.look] });
  }
  // the graphics' work shows up some frames after its cause: what happened in this frame or the three before it
  rows.forEach((r, k) => { r.back = { uploads: 0, textures: 0, faces: 0, pipes: 0, gcMs: 0, gpu: 0 }; for (let j = Math.max(0, k - 3); j <= k; j++) for (const n in r.back) r.back[n] += n === 'gpu' ? Math.max(0, rows[j].gpu - refresh) : rows[j][n]; });
  const ordinary = median(rows.map(r => r.gap)), limit = o.over || Math.max(1.7 * ordinary, 2.5 * refresh);
  const slow = rows.filter(r => r.gap > limit), calm = rows.filter(r => r.gap <= limit);
  const names = new Set(); for (const r of rows) for (const n in r.part) names.add(n);
  const excess = slow.reduce((s, r) => s + r.gap - ordinary, 0) || 1;
  const parts = [...names].map(n => {
    const base = median(calm.map(r => r.part[n] || 0)), x = slow.map(r => (r.part[n] || 0) - base);
    return { name: n, ordinary: base, slow: x.reduce((s, v) => s + v, 0) / (x.length || 1) + base, share: x.reduce((s, v) => s + v, 0) / excess,
             leads: 0 };
  });
  const by = new Map(parts.map(p => [p.name, p]));
  for (const r of slow) { let best = null, v = -1; for (const p of parts) { if (p.name === 'waiting for the display or the cap') continue; const e = (r.part[p.name] || 0) - p.ordinary; if (e > v) { v = e; best = p; } } if (best) { best.leads++; r.lead = best.name; } }
  const cmp = (get) => ({ ordinary: calm.reduce((s, r) => s + get(r), 0) / (calm.length || 1), slow: slow.reduce((s, r) => s + get(r), 0) / (slow.length || 1) });
  const zn = new Set(); for (const r of slow) for (const n in r.zone) zn.add(n);
  const said = (name, f) => ({ name, slow: slow.filter(f).length / (slow.length || 1), ordinary: calm.filter(f).length / (calm.length || 1) });
  return { refresh, cap: rec.cap || 0, ordinary, limit, frames: rows.length, seconds: rows.reduce((s, r) => s + r.gap, 0) / 1000, slowCount: slow.length, longest: rows.reduce((m, r) => Math.max(m, r.gap), 0),
           parts: parts.filter(p => Math.abs(p.share) >= 0.004 || p.leads).sort((p, q) => q.share - p.share),
           zones: [...zn].map(n => ({ name: n, ...cmp(r => r.zone[n] || 0) })).sort((p, q) => (q.slow - q.ordinary) - (p.slow - p.ordinary)).slice(0, 25),
           passes: rec.passes.map(n => ({ name: n, ...cmp(r => r.pass[n] || 0) })), gpu: cmp(r => r.gpu), gpuOver: said('the GPU itself over one display step', r => r.gpu > refresh),
           facts: [said('a tick ran', r => r.ticks > 0), said('two ticks or more', r => r.ticks > 1), said('shadow faces redrawn', r => r.faces > 0), said('a texture upload', r => r.uploads > 0),
                   said('a texture made', r => r.textures > 0), said('a mesh registered', r => r.meshes > 0), said('a pipeline made', r => r.pipes > 0),
                   said('garbage collected', r => r.gcMs > 0.2), said('the render scale changed', r => r.rescaled),
                   said('... and here or up to 3 frames before: shadows', r => r.back.faces > 0), said('    a texture upload', r => r.back.uploads > 0), said('    a texture made', r => r.back.textures > 0),
                   said('    a pipeline made', r => r.back.pipes > 0), said('    garbage collected', r => r.back.gcMs > 0.2), said('    a GPU frame over one display step', r => r.back.gpu > 0)],
           counts: { faces: cmp(r => r.faces), shadowDraws: cmp(r => r.shadowDraws), draws: cmp(r => r.draws), uploadKB: cmp(r => r.bytes / 1024) },
           slow, worst: slow.slice().sort((p, q) => q.gap - p.gap).slice(0, 15), traced: !!tr };
}

function text(s, title) {
  const f = (v, w = 7, d = 2) => v.toFixed(d).padStart(w), pc = v => (100 * v).toFixed(0).padStart(4) + ' %', L = [];
  L.push(`${title ? title + ': ' : ''}${s.frames} frames in ${s.seconds.toFixed(1)} s; ordinary ${s.ordinary.toFixed(1)} ms (display step ${s.refresh.toFixed(1)}, ${s.cap ? 'capped at ' + s.cap : 'no cap'}); ${s.slowCount} slow (over ${s.limit.toFixed(1)} ms, ${(100 * s.slowCount / (s.frames || 1)).toFixed(1)} %), longest ${s.longest.toFixed(1)} ms${s.traced ? '' : '; NO TRACE: garbage collection and the GPU process are not told apart'}`);
  L.push('  share of the extra time    led   ordinary      slow (ms)');
  for (const p of s.parts) L.push(`  ${pc(p.share)}  ${p.name.padEnd(42)} ${String(p.leads).padStart(4)} ${f(p.ordinary)} ${f(p.slow)}`);
  L.push('  in how many frames         slow  ordinary');
  for (const p of [...s.facts, s.gpuOver]) L.push(`  ${p.name.padEnd(42)} ${pc(p.slow)} ${pc(p.ordinary)}`);
  L.push('  the GPU, ms per pass   ordinary      slow'); for (const p of [...s.passes, { name: 'all', ...s.gpu }]) L.push(`  ${p.name.padEnd(42)} ${f(p.ordinary)} ${f(p.slow)}`);
  L.push('  the engine\'s zones (each includes the zones inside it), ms'); for (const p of s.zones.slice(0, 14)) L.push(`  ${p.name.padEnd(42)} ${f(p.ordinary)} ${f(p.slow)}`);
  L.push('  counts'); for (const k in s.counts) L.push(`  ${k.padEnd(42)} ${f(s.counts[k].ordinary, 7, 1)} ${f(s.counts[k].slow, 7, 1)}`);
  L.push('  the longest'); for (const r of s.worst.slice(0, 10)) L.push(`  ${f(r.gap, 6, 1)} ms  ${(r.lead || '').padEnd(38)} ticks ${r.ticks}, faces ${r.faces}, GPU ${r.gpu.toFixed(1)} ms, at ${r.x.toFixed(1)} ${r.z.toFixed(1)}`);
  return L.join('\n');
}

module.exports = { install, start, mark, stop, traceStart, traceStop, readTrace, split, text };
