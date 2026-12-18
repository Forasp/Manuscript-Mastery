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
  const MAXF = 60000, MAXP = 80, MAXZ = 220, MAXG = 16, FIX = 40, MAXW = 3, MAXC = 4;
  const fs = window.__fs = { on: false, armed: false, n: 0, base: 1000, parts: [], zones: [], passes: [], events: [], marks: [], skipped: [], rafs: [], watch: [], counters: [], counterNames: [] };
  const now = () => performance.now();
  let T = null, F = null, B = null, Z = null, G = null, W7 = null;      // fixed columns; in-frame, between-frame parts; zones; GPU passes
  // the open record's parts; the rAF callback owns `cur`, anything outside it goes to `out`
  const cur = new Float64Array(MAXP), out = new Float64Array(MAXP), cnt = new Float64Array(16);
  const C = { uploads: 0, bytes: 1, pipes: 2, textures: 3, buffers: 4, meshes: 5, asks: 6, submits: 7,
              layout: 8, lock: 9, events: 10, workerMsgs: 11, decodes: 12, timers: 13 };
  // the test's own counters (start(page, watch, counters)): expressions read once a frame, each frame given its change
  const said = new Float64Array(MAXC);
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
  // ---- WHAT RUNS OUTSIDE THE LOOP'S OWN STAGES, patched before the page's scripts so their handlers are caught too ----
  // Each is timed as a part (exclusive, as the rest) and counted: between two frames it is a "(between frames)" part,
  // so a main thread's busy time between frames is not left to the trace's anonymous tasks.
  const timed = (o, k, name, c) => {
    const f = o && o[k];
    if (typeof f !== 'function') return;
    const i = id(name);
    try { o[k] = function () { if (!fs.on || sp > 60) return f.apply(this, arguments); enter(i); if (c >= 0) cnt[c]++; try { return f.apply(this, arguments); } finally { leave(); } }; } catch (e) {}
  };
  const timedGet = (P, keys, name, c) => {
    const i = id(name);
    for (const k of keys) {
      const d = P && Object.getOwnPropertyDescriptor(P, k);
      if (!d || !d.get) continue;
      try { Object.defineProperty(P, k, { ...d, get() { if (!fs.on || sp > 60) return d.get.call(this); enter(i); cnt[c]++; try { return d.get.call(this); } finally { leave(); } } }); } catch (e) {}
    }
  };
  {
    // a handler, by what it answers: input, the pointer lock's changes, the window's, a worker's replies, the rest
    const groupOf = (t, w) => w ? 'worker replies' : /^pointerlock/.test(t) ? 'events: pointer lock' :
      /^(mouse|pointer|key|wheel|touch|click|dblclick|contextmenu|focus|blur|gotpointercapture|lostpointercapture)/.test(t) ? 'events: input' :
      /^(resize|visibilitychange|fullscreenchange|orientationchange|pagehide|pageshow)$/.test(t) ? 'events: window' : 'events: other';
    const run = (fn, self, ev, w) => {
      if (!fs.on || sp > 60) return typeof fn === 'function' ? fn.call(self, ev) : fn.handleEvent(ev);
      enter(id(groupOf(ev && ev.type || '', w))); cnt[w ? C.workerMsgs : C.events]++;
      try { return typeof fn === 'function' ? fn.call(self, ev) : fn.handleEvent(ev); } finally { leave(); }
    };
    const isWorker = t => typeof Worker !== 'undefined' && t instanceof Worker;
    const LW = new WeakMap(), ET = EventTarget.prototype, add = ET.addEventListener, rem = ET.removeEventListener;
    ET.addEventListener = function (type, fn, opt) {
      if (typeof fn !== 'function' && !(fn && typeof fn.handleEvent === 'function')) return add.call(this, type, fn, opt);
      let m = LW.get(fn); if (!m) LW.set(fn, m = new Map());
      const key = type + (isWorker(this) ? ':w' : '');
      let g = m.get(key); if (!g) { const w = isWorker(this); g = function (ev) { return run(fn, this, ev, w); }; m.set(key, g); }
      return add.call(this, type, g, opt);
    };
    ET.removeEventListener = function (type, fn, opt) { const m = fn && LW.get(fn); return rem.call(this, type, (m && m.get(type + (isWorker(this) ? ':w' : ''))) || fn, opt); };
    // on... handlers set as properties: a worker's onmessage (the decode worker's replies), the window's and the document's
    const onProp = (P, k, w) => {
      let q = P, d = null; while (q && !(d = Object.getOwnPropertyDescriptor(q, k))) q = Object.getPrototypeOf(q);
      if (!d || !d.set) return;
      try { Object.defineProperty(P, k, { configurable: true, enumerable: d.enumerable, get() { return d.get.call(this); },
        set(fn) { d.set.call(this, typeof fn === 'function' ? function (ev) { return run(fn, this, ev, w); } : fn); } }); } catch (e) {}
    };
    if (typeof Worker !== 'undefined') { onProp(Worker.prototype, 'onmessage', true); onProp(Worker.prototype, 'onerror', true); }
    for (const k of ['onresize', 'onkeydown', 'onkeyup', 'onmousemove', 'onmousedown', 'onmouseup', 'onwheel', 'onblur', 'onfocus']) onProp(Window.prototype, k, false);
    for (const k of ['onpointerlockchange', 'onpointerlockerror', 'onvisibilitychange']) onProp(Document.prototype, k, false);
    // timers: their callbacks, wherever they run
    for (const k of ['setTimeout', 'setInterval']) {
      const f = window[k], i = id('timers');
      window[k] = function (cb, ...rest) {
        if (typeof cb !== 'function') return f.call(window, cb, ...rest);
        return f.call(window, function () { if (!fs.on || sp > 60) return cb.apply(this, arguments); enter(i); cnt[C.timers]++; try { return cb.apply(this, arguments); } finally { leave(); } }, ...rest);
      };
    }
    // layout read back from the page (a forced reflow when something changed): the usual reads
    timed(Element.prototype, 'getBoundingClientRect', 'layout: forced reads', C.layout);
    timed(Element.prototype, 'getClientRects', 'layout: forced reads', C.layout);
    timed(window, 'getComputedStyle', 'layout: forced reads', C.layout);
    if (typeof HTMLElement !== 'undefined') timedGet(HTMLElement.prototype, ['offsetWidth', 'offsetHeight', 'offsetTop', 'offsetLeft', 'innerText'], 'layout: forced reads', C.layout);
    timedGet(Element.prototype, ['clientWidth', 'clientHeight', 'scrollWidth', 'scrollHeight'], 'layout: forced reads', C.layout);
    // the pointer lock asked for and let go (the browser's own work for it is not the page's: the trace has it)
    timed(Element.prototype, 'requestPointerLock', 'pointer lock: asked, let go', C.lock);
    timed(Document.prototype, 'exitPointerLock', 'pointer lock: asked, let go', C.lock);
    // images decoded on the page: the calls' own time (the decode itself runs off the thread; what the page does
    // with the result runs in promise callbacks, which the trace counts as the main thread's other tasks)
    if (typeof ImageDecoder !== 'undefined') timed(ImageDecoder.prototype, 'decode', 'decode: on the page', C.decodes);
    if (typeof VideoFrame !== 'undefined') { timed(VideoFrame.prototype, 'copyTo', 'decode: on the page', C.decodes); timed(VideoFrame.prototype, 'close', 'decode: on the page', -1); }
    timed(window, 'createImageBitmap', 'decode: on the page', C.decodes);
  }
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
      ['pumpUiEvents', 'input'], ['pollPads', 'input'], ['loadBmesh', 'mesh parsing'],
      ['plockSync', 'pointer lock: the page'], ['plockRequest', 'pointer lock: the page'], ['plockExit', 'pointer lock: the page']])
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
    const iRaf = id('other animation-frame callbacks');
    window.requestAnimationFrame = cb => raf.call(window, cb.name !== 'loop' ? (typeof cb !== 'function' ? cb : ts => {
      if (!fs.on || sp > 60) return cb(ts);
      enter(iRaf); try { return cb(ts); } finally { leave(); }
    }) : ts => {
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
        for (let k = 0; k < 16; k++) T[o + 16 + k] = cnt[k];
        cnt.fill(0);
        for (let k = 0; k < MAXC && k < fs.counters.length; k++) { let v = 0; try { v = +fs.counters[k]() || 0; } catch (e) {} T[o + 32 + k] = v - said[k]; said[k] = v; }
        for (let k = 0; k < MAXP; k++) { F[n * MAXP + k] = cur[k]; B[n * MAXP + k] = out[k]; }
        out.fill(0);
        for (let k = 0; k < fs.watch.length && k < MAXW; k++) { const p = Module._bliss_render_drawn_pose(fs.watch[k]) >> 2, H2 = Module.HEAPF32; for (let j = 0; j < 7; j++) W7[(n * MAXW + k) * 7 + j] = H2[p + j]; }
        fs.n = n + 1;
        }
      }
    });
    fs.reset = () => {
      for (let k = 0; k < MAXC && k < fs.counters.length; k++) { try { said[k] = +fs.counters[k]() || 0; } catch (e) { said[k] = 0; } }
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
      return { version: 3, counters: fs.counterNames.slice(), refresh: q[Math.floor(q.length * 0.1)] || 0, cap: typeof GFX !== 'undefined' ? GFX.cap : 0, watched: cut(W7, MAXW * 7, 7 * Math.min(MAXW, fs.watch.length)), parts: fs.parts.slice(), zones: names, passes: fs.passes.slice(), events: fs.events, marks: fs.marks, skipped: fs.skipped,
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
// counters: up to four [name, expression] the test reads in the page once a frame (each frame is given its change):
//   a game's own count of something, say, which this tool cannot know
async function start(page, watch = [], counters = []) {
  await page.waitForFunction(() => window.__fs && window.__fs.armed, null, { timeout: 240000 });
  await page.evaluate(([w, cs]) => {
    __fs.counterNames = cs.map(c => c[0]); __fs.counters = cs.map(c => new Function('return (' + c[1] + ');'));
    __fs.watch = w; __fs.reset(); Module._bliss_set_profiling(1); __fs.on = true;
    performance.mark('frame_split:sync'); __fs.sync = performance.getEntriesByName('frame_split:sync').pop().startTime;
  }, [watch, counters.slice(0, 4)]);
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
                uploads: 16, bytes: 17, pipes: 18, textures: 19, buffers: 20, meshes: 21, submits: 23,
                layout: 24, lock: 25, events: 26, workerMsgs: 27, decodes: 28, timers: 29, counter: 32 };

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

// ---- WHAT THE MAIN THREAD DID, stretch by stretch: counted and attributed, no frame called slow ----
// ranges: [[name, from, to)] in record numbers (a stretch after a mark, say), from one record or several:
// [[name, from, to, rec]] takes that stretch from its own record. For each stretch, per frame: the main thread's busy ms
// (the loop's callback, what ran between it and the next, garbage collection and the browser's other tasks on the
// thread, from the trace), split into parts; the counts (uploads, layout reads, handlers, decodes...); the engine's zones.
// Waiting (for the display, the cap or the GPU process) is not busy time and is given apart.
function attribute(rec, ranges) {
  const X = FIXED, out = [];
  for (const [name, a0, b0, own] of ranges) {
    const R = own || rec, fr = R.frames, P = R.parts, tr = R.trace;
    const a = Math.max(1, a0), b = Math.min(fr.length, b0), part = {}, zone = {}, busy = [], counts = {}, wait = [];
    const CN = ['uploads', 'bytes', 'textures', 'pipes', 'meshes', 'submits', 'layout', 'lock', 'events', 'workerMsgs', 'decodes', 'timers', 'ticks', 'faces'];
    const own2 = (R.counters || []).map((n, k) => [n, X.counter + k]);
    for (const n of CN) counts[n] = 0; for (const [n] of own2) counts[n] = 0;
    for (let i = a; i < b; i++) {
      const f = fr[i - 1], g = fr[i], t0 = f[X.start], t1 = g[X.start], here = {};
      let cb = 0, between = 0;
      P.forEach((n, k) => { const v = R.inside[i - 1][k]; if (v) { here[n] = (here[n] || 0) + v; cb += v; } });
      P.forEach((n, k) => { const v = R.between[i][k]; if (v) { here[n + ' (between frames)'] = v; between += v; } });
      let gcIn = 0, gcOut = 0, other = 0;
      if (tr) {
        gcIn = overlap(tr.gc, t0, f[X.end]); gcOut = overlap(tr.gc, f[X.end], t1);
        other = Math.max(0, overlap(tr.main, f[X.end], t1) - between - gcOut);
        if (gcIn) { let big = null; for (const n in here) if (!/between/.test(n) && (!big || here[n] > here[big])) big = n; if (big) here[big] = Math.max(0, here[big] - gcIn); }
        here['garbage collection'] = gcIn + gcOut;
        here["the main thread's other tasks (trace: promise callbacks, the browser's own)"] = other;
      }
      for (const n in here) part[n] = (part[n] || 0) + here[n];
      busy.push(cb + between + gcOut + other);
      wait.push(Math.max(0, t1 - t0 - (cb + between + gcOut + other)));
      for (const n of CN) counts[n] += f[X[n]] || 0;
      for (const [n, c] of own2) counts[n] += f[c] || 0;
      R.zones.forEach((n, k) => { const v = R.zone[i - 1][k]; if (v && !/^(render|view)\./.test(n)) zone[n] = (zone[n] || 0) + v; });
    }
    const n = Math.max(1, b - a), sorted = busy.slice().sort((x, y) => x - y);
    for (const k in part) part[k] /= n;
    for (const k in zone) zone[k] /= n;
    out.push({ name, frames: b - a, seconds: b > a ? (fr[b - 1][X.start] - fr[a - 1][X.start]) / 1000 : 0, traced: !!tr,
               busy: { mean: busy.reduce((s, v) => s + v, 0) / n, p95: sorted[Math.floor(sorted.length * 0.95)] || 0, max: sorted[sorted.length - 1] || 0,
                       total: busy.reduce((s, v) => s + v, 0) }, waiting: wait.reduce((s, v) => s + v, 0) / n,
               part, zone, counts });
  }
  return out;
}
// the stretches side by side: ms per frame of each part, the counts per stretch (and per second)
function attributeText(list, title) {
  const W = 12, f = v => (v >= 100 ? v.toFixed(0) : v >= 10 ? v.toFixed(1) : v.toFixed(2)).padStart(W), L = [];
  if (title) L.push(title);
  L.push('  ' + ''.padEnd(52) + list.map(s => s.name.slice(0, W - 1).padStart(W)).join(''));
  L.push('  ' + 'frames, seconds'.padEnd(52) + list.map(s => `${s.frames} ${s.seconds.toFixed(1)}s`.padStart(W)).join(''));
  L.push('  ' + 'MAIN THREAD BUSY, ms per frame: mean'.padEnd(52) + list.map(s => f(s.busy.mean)).join(''));
  L.push('  ' + '  95th percentile'.padEnd(52) + list.map(s => f(s.busy.p95)).join(''));
  L.push('  ' + '  longest'.padEnd(52) + list.map(s => f(s.busy.max)).join(''));
  L.push('  ' + '(waiting: the display, the cap, the GPU process)'.padEnd(52) + list.map(s => f(s.waiting)).join(''));
  const names = new Set(); for (const s of list) for (const n in s.part) names.add(n);
  const rows = [...names].map(n => [n, list.map(s => s.part[n] || 0)]).filter(([, v]) => v.some(x => x >= 0.005)).sort((p, q) => Math.max(...q[1]) - Math.max(...p[1]));
  L.push('  where the busy time went, ms per frame');
  for (const [n, v] of rows) L.push('    ' + n.slice(0, 50).padEnd(50) + v.map(f).join(''));
  L.push('  counts in the stretch (per second)');
  const cn = new Set(); for (const s of list) for (const n in s.counts) cn.add(n);
  for (const n of cn) {
    const v = list.map(s => s.counts[n] || 0); if (!v.some(Boolean)) continue;
    L.push('    ' + (n === 'bytes' ? 'upload KB' : n).padEnd(50) + list.map((s, k) => { const c = n === 'bytes' ? v[k] / 1024 : v[k]; return `${c.toFixed(0)} (${(c / Math.max(0.001, s.seconds)).toFixed(1)})`.padStart(W); }).join(''));
  }
  const zn = new Set(); for (const s of list) for (const n in s.zone) zn.add(n);
  const zr = [...zn].map(n => [n, list.map(s => s.zone[n] || 0)]).sort((p, q) => (Math.max(...q[1]) - Math.min(...q[1])) - (Math.max(...p[1]) - Math.min(...p[1]))).slice(0, 12);
  if (zr.length) { L.push("  the engine's zones that differ most, ms per frame (each includes those inside it)"); for (const [n, v] of zr) L.push('    ' + n.slice(0, 50).padEnd(50) + v.map(f).join('')); }
  if (list.some(s => !s.traced)) L.push('  NO TRACE for some: garbage collection and the other tasks are not in their busy time');
  return L.join('\n');
}
// the record numbers from `secs` seconds after record `at` (a mark's) to `secs2`
const after = (rec, at, secs, secs2) => {
  const F = rec.frames, t = F[Math.min(at, F.length - 1)][0];
  let a = at; while (a < F.length && F[a][0] - t < secs * 1000) a++;
  let b = a; while (b < F.length && F[b][0] - t < secs2 * 1000) b++;
  return [a, b];
};

module.exports = { install, start, mark, stop, traceStart, traceStop, readTrace, split, text, attribute, attributeText, after };
