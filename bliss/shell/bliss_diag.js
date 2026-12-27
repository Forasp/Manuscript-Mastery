// Bliss Engine — THE PLAYER PAGE'S DIAGNOSTICS (2026-11-28; docs/shipping.md ▸ Robustness).
//
// What a player sees when something goes wrong in a released game, and what they can send back:
//   * a styled MESSAGE over the page (no graphics, the device lost, the game failed to load, an
//     uncaught error), themable by the project (project.json "web": { "theme": {...} });
//   * a "Copy details" button: the build, the browser and its version, the GPU, the renderer, the
//     memory, and the last few hundred log lines. Scrubbed: no query strings (room codes), no
//     e-mail addresses, nothing typed. Never sent anywhere: the player copies it;
//   * with project.json "web": { "report" }, a button that opens a new issue on the project's tracker with the
//     same report filled in (cut to fit a URL), the whole report on the clipboard too (reportLink);
//   * fetchRetry: a fetch that retries a dropped or refused request with backoff;
//   * in a release page (window.BLISS_SHIPPED, or ?diag=1), an uncaught error or rejected promise
//     shows the error message instead of leaving a stopped game behind.
// Loaded first by shell/game.html, before anything can fail. No engine needed.
(function (global) {
  'use strict';
  const MAX_LINES = 300, MAX_LINE = 400;
  const lines = [];
  const errors = [];
  const facts = { gpu: null, backend: null, webgl: null, notes: {} };
  // ---- scrubbing: what leaves the page is the game's state, never the player's ----
  function scrub(s) {
    return String(s)
      .replace(/(https?:\/\/[^\s?#"'<>]*)[?#][^\s"'<>]*/g, '$1')                    // query strings, fragments
      .replace(/[\w.+-]+@[\w-]+\.[\w.-]+/g, '[email]')                              // addresses
      .replace(/\b[0-9a-f]{32,}\b/gi, '[hex]')                                       // tokens
      .slice(0, MAX_LINE);
  }
  function note(level, args) {
    let text;
    try { text = Array.from(args).map(a => a instanceof Error ? (a.stack || a.message) : typeof a === 'object' ? JSON.stringify(a) : String(a)).join(' '); }
    catch (e) { text = String(args[0]); }
    lines.push(new Date().toISOString().slice(11, 23) + ' ' + level + ' ' + scrub(text));
    if (lines.length > MAX_LINES) lines.splice(0, lines.length - MAX_LINES);
  }
  for (const level of ['log', 'info', 'warn', 'error']) {
    const orig = console[level].bind(console);
    console[level] = function () { note(level, arguments); return orig.apply(null, arguments); };
  }
  // ---- what the page is running on ----
  function browser() {
    const d = navigator.userAgentData;
    if (d && d.brands) {
      const b = d.brands.filter(x => !/not.a.brand/i.test(x.brand)).map(x => x.brand + ' ' + x.version);
      return b.join(', ') + (d.platform ? ' on ' + d.platform : '') + (d.mobile ? ' (mobile)' : '');
    }
    const ua = navigator.userAgent;
    const m = /(Edg|Firefox|Chrome|Version)\/(\d+)/.exec(ua);
    const name = !m ? 'unknown' : m[1] === 'Edg' ? 'Edge' : m[1] === 'Version' ? 'Safari' : m[1];
    return name + (m ? ' ' + m[2] : '') + (/Windows/.test(ua) ? ' on Windows' : /Mac OS X/.test(ua) ? ' on macOS' :
           /Android/.test(ua) ? ' on Android' : /Linux/.test(ua) ? ' on Linux' : /iPhone|iPad/.test(ua) ? ' on iOS' : '');
  }
  function webglInfo() {
    if (facts.webgl) return facts.webgl;
    try {
      const gl = document.createElement('canvas').getContext('webgl2');
      if (!gl) return (facts.webgl = 'none');
      const ext = gl.getExtension('WEBGL_debug_renderer_info');
      facts.webgl = ext ? gl.getParameter(ext.UNMASKED_RENDERER_WEBGL) : gl.getParameter(gl.RENDERER);
      const lose = gl.getExtension('WEBGL_lose_context'); if (lose) lose.loseContext();
    } catch (e) { facts.webgl = 'unknown'; }
    return facts.webgl;
  }
  function details() {
    const M = global.Module;
    const b = global.BLISS_BUILD || {};
    const out = [];
    out.push('Game: ' + (global.BLISS_GAME_TITLE || document.title || '?'));
    out.push('Build: ' + (b.project ? b.project + ' ' : '') + (b.project_commit ? '(' + b.project_commit + ') ' : '') +
             'engine ' + (b.engine_commit || 'dev') + (b.exported ? ', exported ' + b.exported : ''));
    out.push('Time: ' + new Date().toISOString());
    out.push('Browser: ' + browser());
    out.push('Screen: ' + screen.width + 'x' + screen.height + ' @' + (global.devicePixelRatio || 1) +
             ', page ' + innerWidth + 'x' + innerHeight);
    out.push('Renderer: ' + (facts.backend || (global.GL && GL.backend) || 'none'));
    out.push('WebGPU: ' + (!navigator.gpu ? 'not in this browser' : facts.gpu ? Object.entries(facts.gpu).filter(e => e[1]).map(e => e[0] + '=' + e[1]).join(' ') : 'no adapter yet'));
    out.push('WebGL2: ' + webglInfo());
    if (performance.memory) out.push('JS heap: ' + Math.round(performance.memory.usedJSHeapSize / 1048576) + ' / ' +
                                     Math.round(performance.memory.jsHeapSizeLimit / 1048576) + ' MB');
    try { if (M && M.HEAPU8) out.push('Engine heap: ' + Math.round(M.HEAPU8.length / 1048576) + ' MB'); } catch (e) { /* not up */ }
    try { if (M && M._bliss_current_tick) out.push('Tick: ' + M._bliss_current_tick()); } catch (e) { /* not up */ }
    for (const [k, v] of Object.entries(facts.notes)) out.push(k + ': ' + scrub(v));
    if (errors.length) { out.push('', 'Errors:'); for (const e of errors.slice(-10)) out.push('  ' + e); }
    out.push('', 'Log (last ' + lines.length + ' lines):');
    return out.concat(lines).join('\n');
  }
  // ---- the message ----
  let shown = null;
  function css() {
    if (document.getElementById('bliss-diag-css')) return;
    const st = document.createElement('style');
    st.id = 'bliss-diag-css';
    st.textContent = `
#bliss-diag { position: fixed; inset: 0; z-index: 2147483000; display: flex; align-items: center; justify-content: center;
  background: var(--bliss-msg-backdrop, rgba(8, 8, 12, 0.86)); font: 15px/1.5 var(--bliss-msg-font, system-ui, sans-serif); }
#bliss-diag .box { max-width: 560px; margin: 24px; padding: 28px 32px; border-radius: 10px;
  background: var(--bliss-msg-bg, #1b1d24); color: var(--bliss-msg-fg, #e8e6e1); box-shadow: 0 12px 48px rgba(0,0,0,.5); }
#bliss-diag .game { opacity: .7; font-size: 13px; letter-spacing: .08em; text-transform: uppercase; margin-bottom: 6px; }
#bliss-diag h1 { font-size: 22px; margin: 0 0 10px; font-weight: 600; }
#bliss-diag p { margin: 0 0 10px; }
#bliss-diag ul { margin: 0 0 12px; padding-left: 20px; }
#bliss-diag .row { display: flex; gap: 10px; flex-wrap: wrap; margin-top: 16px; }
#bliss-diag button { font: inherit; padding: 8px 16px; border-radius: 6px; cursor: pointer;
  border: 1px solid var(--bliss-msg-accent, #c9a45c); background: transparent; color: var(--bliss-msg-fg, #e8e6e1); }
#bliss-diag button.primary { background: var(--bliss-msg-accent, #c9a45c); color: var(--bliss-msg-bg, #1b1d24); }
#bliss-diag .copied { opacity: .75; font-size: 13px; align-self: center; }
#bliss-diag textarea { width: 100%; height: 120px; margin-top: 12px; font: 12px/1.4 ui-monospace, monospace; display: none; }`;
    document.head.appendChild(st);
  }
  // kind: a short id for tests ('nogpu', 'nowebgpu', 'device-lost', 'load-failed', 'error', ...)
  // actions: [{ label, primary, run }]; Copy details is always added
  function show(kind, o) {
    if (!document.body) { addEventListener('DOMContentLoaded', () => show(kind, o)); return; }
    css();
    hide();
    const el = document.createElement('div');
    el.id = 'bliss-diag';
    el.dataset.kind = kind;
    const box = document.createElement('div'); box.className = 'box';
    const t = document.createElement('div'); t.className = 'game'; t.textContent = global.BLISS_GAME_TITLE || document.title || '';
    const h = document.createElement('h1'); h.textContent = o.title || 'Something went wrong';
    box.append(t, h);
    for (const para of [].concat(o.message || [])) { const p = document.createElement('p'); p.textContent = para; box.appendChild(p); }
    if (o.hints && o.hints.length) {
      const ul = document.createElement('ul');
      for (const s of o.hints) { const li = document.createElement('li'); li.textContent = s; ul.appendChild(li); }
      box.appendChild(ul);
    }
    const row = document.createElement('div'); row.className = 'row';
    const ta = document.createElement('textarea'); ta.readOnly = true;
    const said = document.createElement('span'); said.className = 'copied';
    for (const a of (o.actions || [])) {
      const btn = document.createElement('button'); btn.textContent = a.label; if (a.primary) btn.className = 'primary';
      btn.dataset.action = a.id || a.label;
      btn.onclick = () => a.run(el);
      row.appendChild(btn);
    }
    const copy = document.createElement('button'); copy.textContent = 'Copy details'; copy.dataset.action = 'copy';
    copy.onclick = async () => {
      const text = details();
      try { await navigator.clipboard.writeText(text); said.textContent = 'Copied. Paste it into your report.'; }
      catch (e) { ta.value = text; ta.style.display = 'block'; ta.select(); said.textContent = 'Select all and copy the text below.'; }
    };
    row.append(copy);
    if (reportCfg) {                                     // (project.json "web": { "report" }: none, no button)
      const rep = document.createElement('button'); rep.textContent = reportCfg.label || 'Report a bug'; rep.dataset.action = 'report';
      rep.onclick = () => report(kind === 'details' ? '' : 'Bug: ' + (o.title || 'Something went wrong'), ta, said);
      row.appendChild(rep);
    }
    row.appendChild(said);
    box.append(row, ta);
    el.appendChild(box);
    document.body.appendChild(el);
    shown = { kind, el };
    note('warn', ['[diag] showing "' + kind + '": ' + (o.title || '')]);
    return el;
  }
  function hide() { if (shown) { shown.el.remove(); shown = null; } }
  const reload = { id: 'reload', label: 'Reload', primary: true, run: () => location.reload() };
  // ---- A REPORT TO THE PROJECT'S TRACKER (project.json "web": { "report": { "url", "template", "label" } }) ----
  // A link to a new issue, its form's `details` field filled from the query (as GitHub's issue forms are), opened in a
  // new tab: the player signs in there, says what happened and submits. Nothing is sent from here, and the link holds
  // nothing Copy details doesn't (the same scrubbed report). A URL past about 8 KB is refused, so the report is cut to
  // REPORT_MAX characters encoded: the header and the errors whole, then the log from its newest line back, and a line
  // saying how many were left out. The whole report goes on the clipboard at the same moment.
  const REPORT_MAX = 6000;
  let reportCfg = null;
  function reportTo(cfg) {
    reportCfg = cfg && typeof cfg === 'object' && typeof cfg.url === 'string' && /^https:\/\//.test(cfg.url) ? cfg : null;
  }
  function reportLink(title, text) {
    if (!reportCfg) return null;
    const full = text === undefined ? details() : String(text);
    const u = reportCfg.url;
    const base = u + (u.includes('?') ? '&' : '?') + (reportCfg.template ? 'template=' + encodeURIComponent(reportCfg.template) + '&' : '') +
                 (title ? 'title=' + encodeURIComponent(title) + '&' : '') + 'details=';
    const at = full.indexOf('\nLog (last ');
    let head = at < 0 ? full : full.slice(0, at);
    const log = at < 0 ? [] : full.slice(at + 1).split('\n').slice(1);
    const enc = x => encodeURIComponent(x).length;
    const tail = n => '\n\n(' + n + ' older log lines left out here; the full report is on the clipboard)';
    let room = REPORT_MAX - base.length - enc(tail(log.length)) - enc('\n\nLog (newest 000 of 000 lines):');
    while (head.length && enc(head) > room) head = head.slice(0, Math.floor(head.length * 0.9));   // (only ten long errors do this)
    room -= enc(head);
    const kept = [];
    for (let i = log.length - 1; i >= 0; i--) {
      const c = enc('\n' + log[i]);
      if (c > room) break;
      room -= c; kept.unshift(log[i]);
    }
    let body = head;
    if (log.length) {
      body += '\n\nLog (newest ' + kept.length + ' of ' + log.length + ' lines):' + (kept.length ? '\n' + kept.join('\n') : '');
      if (kept.length < log.length) body += tail(log.length - kept.length);
    }
    return base + encodeURIComponent(body);
  }
  // open the link (from a message's button, or from the game: BlissDiag.report() with no message up)
  function report(title, ta, said) {
    if (!reportCfg) return false;
    const text = details(), url = reportLink(title || '', text);
    try { const c = navigator.clipboard && navigator.clipboard.writeText(text); if (c && c.catch) c.catch(() => {}); } catch (e) { /* refused */ }
    let w = null;
    try { w = global.open(url, '_blank'); } catch (e) { w = null; }
    if (w) { try { w.opener = null; } catch (e) { /* cross-origin already */ } }
    if (said) said.textContent = w ? 'The report opens in a new tab. The full report is on your clipboard too.'
                                   : 'The new tab was blocked. Open the address below to report it.';
    if (!w && ta) { ta.value = url; ta.style.display = 'block'; ta.select(); }
    note('warn', ['[diag] report link opened: ' + (w ? 'yes' : 'blocked') + ', ' + url.length + ' characters']);
    return !!w;
  }
  // THE PROJECT'S LOOK: project.json "web": { "theme": { "background", "text", "accent", "backdrop", "font" } }
  function theme(t) {
    if (!t || typeof t !== 'object') return;
    const r = document.documentElement.style, map = { background: '--bliss-msg-bg', text: '--bliss-msg-fg',
      accent: '--bliss-msg-accent', backdrop: '--bliss-msg-backdrop', font: '--bliss-msg-font' };
    for (const [k, v] of Object.entries(map)) if (typeof t[k] === 'string' && t[k]) r.setProperty(v, t[k]);
  }
  // ---- a fetch that retries: dropped, refused or overloaded (no status, 408, 429, 5xx) ----
  async function fetchRetry(url, init, opts) {
    const tries = (opts && opts.tries) || 5, base = (opts && opts.baseMs) || 300, label = (opts && opts.label) || url;
    let last = null;
    for (let i = 0; i < tries; i++) {
      try {
        const r = await fetch(url, init);
        if (r.ok || !(r.status === 408 || r.status === 429 || r.status >= 500)) return r;
        last = new Error('HTTP ' + r.status);
      } catch (e) { last = e; if (e && e.buildGone) throw e; }      // (shell/static_fetch.js: asking again cannot help)
      if (i + 1 < tries) {
        console.warn(`[diag] ${scrub(label)}: ${last && last.message}; retry ${i + 1} of ${tries - 1}`);
        await new Promise(r => setTimeout(r, base * (1 << i)));
      }
    }
    const err = new Error(`${scrub(label)} could not be loaded (${last && last.message || last}) after ${tries} tries`);
    err.retriesFailed = true;
    throw err;
  }
  // ---- uncaught errors, in a release page ----
  const release = () => !!(global.BLISS_SHIPPED || /[?&]diag=1\b/.test(location.search));
  function record(msg) {
    errors.push(new Date().toISOString().slice(11, 19) + ' ' + scrub(msg));
    if (errors.length > 50) errors.shift();
  }
  function fatal(kind, o) {
    record((o && o.title) || kind);
    if (shown && shown.kind !== 'error') return shown.el;     // a specific message stays
    return show(kind, Object.assign({ actions: [reload] }, o || {}));
  }
  addEventListener('error', e => {
    const msg = e.error ? (e.error.stack || e.error.message) : (e.message || 'error');
    record(msg); note('error', ['[uncaught] ' + msg]);
    if (release() && !shown) show('error', { title: 'The game stopped with an error',
      message: ['Something unexpected went wrong. Reloading usually gets you going again.',
                'If it keeps happening, use Copy details and send it with your report.'], actions: [reload,
      { id: 'continue', label: 'Keep playing', run: () => hide() }] });
  });
  addEventListener('unhandledrejection', e => {
    const r = e.reason;
    const msg = r instanceof Error ? (r.stack || r.message) : String(r);
    record(msg); note('error', ['[unhandled rejection] ' + msg]);
    if (release() && !shown) show('error', { title: 'The game stopped with an error',
      message: ['Something unexpected went wrong. Reloading usually gets you going again.',
                'If it keeps happening, use Copy details and send it with your report.'], actions: [reload,
      { id: 'continue', label: 'Keep playing', run: () => hide() }] });
  });
  // ---- MEMORY ACCOUNTING (2026-12-06; the web build's renderer grew 1.8 -> 5.6 GB on a long walk) ----
  // BlissDiag.cache(name, getter): an engine cache names itself (always on; it costs a Map entry).
  // BlissDiag.mem(): every category the page holds memory in, bytes and live count, each sample. The
  // HOOKS that count what was made and freed (GPU textures and buffers by call site, mapped buffers,
  // AudioBuffers, ImageBitmaps, VideoFrames, fetched ArrayBuffers and Blobs, canvases, workers) are
  // installed only when window.BLISS_MEMDIAG is set before this file runs (or the URL has ?memdiag=1):
  // a diagnostic build, never a player's. What can be read without hooks (wasm, the engine's heaps,
  // the JS heap, the registered caches) is read either way. Live = made and not yet freed: closed,
  // destroyed, terminated, or collected (a FinalizationRegistry; collection is lazy, so "live" can
  // run ahead of what the browser still holds, never behind).
  const memCaches = new Map();
  function cache(name, get) { if (typeof get === 'function') memCaches.set(String(name), get); }
  const memOn = !!(global.BLISS_MEMDIAG || (global.location && /[?&]memdiag=1\b/.test(global.location.search || '')));
  // GPU objects are held WEAKLY (a WeakMap and a FinalizationRegistry): a texture the engine drops without
  // destroy() must still be collectable while the hooks run, and one that is collected that way is counted
  // (per site: "collected", the leak signal: its memory waited for the collector)
  const MEM = { on: memOn, cls: {}, gpuLive: new WeakMap(), gpuSite: {}, mapped: new WeakMap(), mappedN: 0, mappedB: 0,
                gpuFin: typeof FinalizationRegistry === 'function' ? new FinalizationRegistry(rec => gpuGone(rec, true)) : null,
                traffic: { writeBuffer: 0, writeTexture: 0, copyExternal: 0, secStart: 0, secBytes: 0, peakSec: 0 },
                counts: {}, fetched: new WeakSet(),
                canvases: [], workers: new Set(), made: {} };
  const tally = (k, n, b) => { const c = MEM.cls[k] || (MEM.cls[k] = { n: 0, bytes: 0, made: 0 }); c.n += n; c.bytes += b; if (n > 0) c.made += n; };
  const memFin = typeof FinalizationRegistry === 'function'
    ? new FinalizationRegistry(h => { if (!h.gone) { h.gone = true; tally(h.k, -1, -h.b); } }) : null;
  // a made object: counted until free() (close/destroy) or until it is collected
  function track(obj, k, bytes) {
    const h = { k, b: bytes || 0, gone: false };
    tally(k, 1, h.b);
    if (memFin && obj && typeof obj === 'object') memFin.register(obj, h, h);
    return h;
  }
  function free(h) { if (h && !h.gone) { h.gone = true; tally(h.k, -1, -h.b); if (memFin) memFin.unregister(h); } }
  const BPP = { rgba8unorm: 4, 'rgba8unorm-srgb': 4, bgra8unorm: 4, 'bgra8unorm-srgb': 4, rgba16float: 8, rgba32float: 16,
    rg16float: 4, r16float: 2, r32float: 4, r8unorm: 1, rg8unorm: 2, depth24plus: 4, 'depth24plus-stencil8': 4,
    depth32float: 4, depth16unorm: 2, rgb10a2unorm: 4, rg11b10ufloat: 4, r32uint: 4, rg32float: 8, rg32uint: 8 };
  // where in the shells a GPU object was made: the first frame outside this file
  function memSite() {
    const st = (new Error().stack || '').split('\n');
    for (let i = 2; i < st.length; i++) { const m = /\/([\w.-]+\.(?:js|html)):(\d+)/.exec(st[i]); if (m && m[1] !== 'bliss_diag.js') return m[1] + ':' + m[2]; }
    return '?';
  }
  // the D3D12 placement Dawn makes: a texture or buffer rounds up to 64 KB (a 4 KB small-resource
  // placement exists, but only some textures get it; 64 KB is the honest upper estimate)
  const align64k = b => Math.ceil(b / 65536) * 65536;
  // ...and a multisampled texture to 4 MB (D3D12's MSAA placement alignment)
  const align4m = b => Math.ceil(b / 4194304) * 4194304;
  function bufClass(u) {
    const U = global.GPUBufferUsage || {};
    if (u & U.MAP_READ) return 'readback'; if (u & U.MAP_WRITE) return 'staging';
    if (u & U.QUERY_RESOLVE) return 'query'; if (u & U.INDEX) return 'index'; if (u & U.VERTEX) return 'vertex';
    if (u & U.UNIFORM) return 'uniform'; if (u & U.STORAGE) return 'storage'; if (u & U.INDIRECT) return 'indirect';
    return 'other';
  }
  function gpuAdd(obj, kind, bytes, info, msaa) {
    const key = kind + ' ' + memSite();
    const s = MEM.gpuSite[key] || (MEM.gpuSite[key] = { n: 0, bytes: 0, d3d: 0, made: 0, collected: 0, collectedB: 0, info });
    const rec = { key, bytes, d3d: msaa ? align4m(bytes) : align64k(bytes), gone: false };
    s.n++; s.made++; s.bytes += bytes; s.d3d += rec.d3d;
    MEM.gpuLive.set(obj, rec);
    if (MEM.gpuFin) MEM.gpuFin.register(obj, rec, rec);
  }
  function gpuGone(rec, collected) {
    if (rec.gone) return; rec.gone = true;
    const s = MEM.gpuSite[rec.key]; s.n--; s.bytes -= rec.bytes; s.d3d -= rec.d3d;
    if (collected) { s.collected++; s.collectedB += rec.bytes; }
  }
  function unmapped(obj) { const m = MEM.mapped.get(obj); if (m) { MEM.mapped.delete(obj); MEM.mappedN--; MEM.mappedB -= m; } }
  function mappedSet(obj, size) { if (MEM.mapped.has(obj)) return; MEM.mapped.set(obj, size); MEM.mappedN++; MEM.mappedB += size; }
  function gpuDrop(obj) {
    const rec = MEM.gpuLive.get(obj); if (!rec) return;
    MEM.gpuLive.delete(obj); unmapped(obj);
    if (MEM.gpuFin) MEM.gpuFin.unregister(rec);
    gpuGone(rec, false);
  }
  const count = k => { MEM.counts[k] = (MEM.counts[k] || 0) + 1; };
  function traffic(k, bytes) {
    const T = MEM.traffic, now = performance.now();
    T[k] += bytes;
    if (now - T.secStart > 1000) { T.secStart = now; T.secBytes = 0; }
    T.secBytes += bytes; if (T.secBytes > T.peakSec) T.peakSec = T.secBytes;
  }
  function memHooks() {
    // GPU: every texture and buffer, by call site; mapped buffers while mapped
    const gpuHook = () => {
      if (typeof GPUDevice === 'undefined' || GPUDevice.prototype.__memHooked) return;
      GPUDevice.prototype.__memHooked = true;
      const cb = GPUDevice.prototype.createBuffer, ct = GPUDevice.prototype.createTexture;
      GPUDevice.prototype.createBuffer = function (d) {
        const b = cb.call(this, d);
        try { gpuAdd(b, 'buffer ' + bufClass(d.usage), d.size, 'usage ' + d.usage); if (d.mappedAtCreation) mappedSet(b, d.size); } catch (e) {}
        return b;
      };
      GPUDevice.prototype.createTexture = function (d) {
        const t = ct.call(this, d);
        try {
          const sz = Array.isArray(d.size) ? d.size : [d.size.width, d.size.height || 1, d.size.depthOrArrayLayers || 1];
          const w = sz[0], h = sz[1] || 1, l = sz[2] || 1, mips = d.mipLevelCount || 1, bpp = BPP[d.format] || 4;
          let bytes = 0;
          for (let m = 0; m < mips; m++) bytes += Math.max(1, w >> m) * Math.max(1, h >> m) * (d.dimension === '3d' ? Math.max(1, l >> m) : l) * bpp;
          bytes *= d.sampleCount || 1;
          gpuAdd(t, 'texture', bytes, `${d.format} ${w}x${h}x${l} mips ${mips}${(d.sampleCount || 1) > 1 ? ' msaa ' + d.sampleCount : ''}`, (d.sampleCount || 1) > 1);
        } catch (e) {}
        return t;
      };
      const bd = GPUBuffer.prototype.destroy, td = GPUTexture.prototype.destroy;
      GPUBuffer.prototype.destroy = function () { gpuDrop(this); return bd.call(this); };
      GPUTexture.prototype.destroy = function () { gpuDrop(this); return td.call(this); };
      const ma = GPUBuffer.prototype.mapAsync, um = GPUBuffer.prototype.unmap;
      GPUBuffer.prototype.mapAsync = function (...a) { const b = this; return ma.apply(this, a).then(v => { if (MEM.gpuLive.has(b)) mappedSet(b, b.size); return v; }); };
      GPUBuffer.prototype.unmap = function () { unmapped(this); return um.call(this); };
      // query sets (8 bytes a query: timestamps, occlusion), tagged like buffers
      const cq = GPUDevice.prototype.createQuerySet;
      if (cq) GPUDevice.prototype.createQuerySet = function (d) { const q = cq.call(this, d); try { gpuAdd(q, 'queryset ' + d.type, (d.count || 0) * 8, d.type + ' x' + d.count); } catch (e) {} return q; };
      if (global.GPUQuerySet && GPUQuerySet.prototype.destroy) { const qd = GPUQuerySet.prototype.destroy; GPUQuerySet.prototype.destroy = function () { gpuDrop(this); return qd.call(this); }; }
      // UPLOAD TRAFFIC: what goes through Dawn's staging (writeBuffer, writeTexture, image copies): total
      // and the most in any second. Staging is Dawn's own memory in the GPU process, untagged otherwise.
      const Q = global.GPUQueue && GPUQueue.prototype;
      if (Q) {
        const wb = Q.writeBuffer, wt = Q.writeTexture, ce = Q.copyExternalImageToTexture;
        Q.writeBuffer = function (buf, off, data, dOff, size) {
          try { const bpe = data.BYTES_PER_ELEMENT || 1; traffic('writeBuffer', size !== undefined ? size * bpe : (data.byteLength - (dOff || 0) * bpe)); } catch (e) {}
          return wb.apply(this, arguments);
        };
        Q.writeTexture = function (dst, data, layout, size) {
          try { traffic('writeTexture', data.byteLength || 0); } catch (e) {}
          return wt.apply(this, arguments);
        };
        Q.copyExternalImageToTexture = function (src, dst, size) {
          try { const z = Array.isArray(size) ? size : [size.width, size.height || 1, size.depthOrArrayLayers || 1]; traffic('copyExternal', z[0] * (z[1] || 1) * (z[2] || 1) * 4); } catch (e) {}
          return ce.apply(this, arguments);
        };
      }
      // what holds GPU memory without a size the page can know: pipelines (compiled shaders), shader
      // modules, bind groups, views, samplers, command encoders. Counts made (no destroy for them).
      const D = GPUDevice.prototype;
      for (const k of ['createRenderPipeline', 'createRenderPipelineAsync', 'createComputePipeline', 'createComputePipelineAsync',
                       'createShaderModule', 'createBindGroup', 'createSampler', 'createCommandEncoder', 'createBindGroupLayout'])
        if (D[k]) { const f = D[k]; D[k] = function () { count(k.replace(/^create/, '')); return f.apply(this, arguments); }; }
      if (GPUTexture.prototype.createView) { const cv = GPUTexture.prototype.createView; GPUTexture.prototype.createView = function () { count('View'); return cv.apply(this, arguments); }; }
    };
    gpuHook();
    if (global.navigator && navigator.gpu && navigator.gpu.requestAdapter) {
      const ra = navigator.gpu.requestAdapter.bind(navigator.gpu);
      navigator.gpu.requestAdapter = (...a) => ra(...a).then(ad => { gpuHook(); return ad; });
    }
    // decoded audio: float PCM outside the JS heap
    const AC = global.BaseAudioContext || global.AudioContext;
    if (AC && AC.prototype.decodeAudioData) {
      const dad = AC.prototype.decodeAudioData, cbuf = AC.prototype.createBuffer;
      const ab = b => { try { track(b, 'audiobuffer', b.length * b.numberOfChannels * 4); } catch (e) {} return b; };
      AC.prototype.decodeAudioData = function (data, ok, bad) {
        const p = dad.call(this, data, ok ? b => ok(ab(b)) : undefined, bad);
        return p && p.then ? p.then(b => (ok ? b : ab(b))) : p;
      };
      AC.prototype.createBuffer = function (...a) { return ab(cbuf.apply(this, a)); };
    }
    // ImageBitmaps (decoded pixels until closed) and VideoFrames (ImageDecoder's output)
    if (global.createImageBitmap) {
      const cib = global.createImageBitmap;
      global.createImageBitmap = function (...a) {
        return cib.apply(this, a).then(b => { const h = track(b, 'imagebitmap', b.width * b.height * 4); const c = b.close;
          b.close = function () { free(h); return c.call(this); }; return b; });
      };
    }
    if (global.ImageDecoder) {
      const dec = ImageDecoder.prototype.decode;
      ImageDecoder.prototype.decode = function (...a) {
        return dec.apply(this, a).then(r => { const f = r && r.image; if (f) { const h = track(f, 'videoframe', (f.codedWidth * f.codedHeight * 4) || 0);
          const c = f.close; f.close = function () { free(h); return c.call(this); }; } return r; });
      };
    }
    // fetched bodies: ArrayBuffers (renderer, outside the JS heap) and Blobs (the browser process's blob store)
    if (global.Response) {
      const rab = Response.prototype.arrayBuffer, rbl = Response.prototype.blob;
      Response.prototype.arrayBuffer = function () { return rab.call(this).then(b => { track(b, 'fetch arraybuffer', b.byteLength); MEM.fetched.add(b); return b; }); };
      Response.prototype.blob = function () { return rbl.call(this).then(b => { track(b, 'blob', b.size); return b; }); };
    }
    // canvases with a context: their backing, read at each sample (their size can change)
    const ctxHook = C => {
      if (!C || !C.prototype.getContext) return;
      const gc = C.prototype.getContext;
      C.prototype.getContext = function (type, ...a) {
        const ctx = gc.call(this, type, ...a);
        if (ctx && !this.__memCtx) { this.__memCtx = String(type); MEM.canvases.push(new WeakRef(this)); }
        return ctx;
      };
    };
    if (typeof WeakRef === 'function') { ctxHook(global.HTMLCanvasElement); ctxHook(global.OffscreenCanvas); }
    // workers
    if (global.Worker) {
      const W = global.Worker;
      global.Worker = function (...a) { const w = new W(...a); MEM.workers.add(w); const t = w.terminate;
        w.terminate = function () { MEM.workers.delete(w); return t.call(this); }; return w; };
      global.Worker.prototype = W.prototype;
    }
  }
  if (memOn) { try { memHooks(); } catch (e) { note('warn', ['[mem] hooks failed: ' + e]); } }

  // A cache's size: entries, and bytes by where they live (js heap, off-heap ArrayBuffers not already
  // counted as fetched, decoded audio, pixels, GPU objects). Shallow (three levels) and sampled
  // (the first 4000 entries of a container, scaled up). Canvases (pixels) are already counted by
  // the canvas hook; decoded <img>s (img) are not, so only they join the sum.
  function sizeOf(v, depth, acc, seen) {
    if (v === null || v === undefined) return;
    const t = typeof v;
    if (t === 'string') { acc.js += 16 + v.length * 2; return; }
    if (t !== 'object' && t !== 'function') { acc.js += 8; return; }
    if (seen.has(v)) return; seen.add(v);
    // memory the page cannot reach (a worker's), as its owner counts it: { offHeapBytes }
    if (typeof v.offHeapBytes === 'number') { acc.abuf += v.offHeapBytes; acc.js += 32; return; }
    if (global.AudioBuffer && v instanceof AudioBuffer) { acc.audio += v.length * v.numberOfChannels * 4; return; }
    if (v instanceof ArrayBuffer) { if (!MEM.fetched.has(v)) acc.abuf += v.byteLength; acc.js += 32; return; }
    if (ArrayBuffer.isView(v)) { if (!seen.has(v.buffer)) { seen.add(v.buffer); if (!MEM.fetched.has(v.buffer)) acc.abuf += v.buffer.byteLength; } acc.js += 48; return; }
    const W = v.width, H = v.height;
    if ((global.ImageBitmap && v instanceof ImageBitmap) || (global.HTMLCanvasElement && v instanceof HTMLCanvasElement) ||
        (global.OffscreenCanvas && v instanceof OffscreenCanvas) || (global.ImageData && v instanceof ImageData)) { acc.pixels += (W * H * 4) || 0; return; }
    if (global.HTMLImageElement && v instanceof HTMLImageElement) { acc.img += (v.naturalWidth * v.naturalHeight * 4) || 0; return; }
    if (MEM.gpuLive.has(v)) { acc.gpu += MEM.gpuLive.get(v).bytes; return; }
    if (t === 'function' || depth <= 0) { acc.js += 32; return; }
    let items;
    if (v instanceof Map) items = v.entries(); else if (v instanceof Set || Array.isArray(v)) items = v.values();
    else { acc.js += 32; items = Object.entries(v).values(); }
    let k = 0, total = v instanceof Map || v instanceof Set ? v.size : Array.isArray(v) ? v.length : -1;
    const before = { ...acc };
    for (const it of items) {
      if (++k > 4000) break;
      sizeOf(it, depth - 1, acc, seen); acc.js += 16;
    }
    if (total > 4000) {                                   // the rest, like the first 4000
      const f = total / 4000 - 1;
      for (const key of Object.keys(acc)) acc[key] += (acc[key] - before[key]) * f;
    }
  }
  // the page's own globals that cache (game.html's top-level consts are script-scope bindings: read by name)
  const pageCaches = {
    'audio.clips': () => AUDIO.clips, 'audio.pending': () => AUDIO.pending, 'audio.impulses': () => AUDIO.impulses,
    'audio.live': () => AUDIO.live, 'audio.voiceQueue': () => AUDIO.voiceQueue, 'audio.pendingFetch': () => AUDIO.pendingFetch,
    'stream.state': () => STREAM.state, 'stream.lods': () => STREAM.lods, 'stream.rooms': () => STREAM.rooms, 'stream.known': () => STREAM.known,
    'sprite.img': () => SPRITE_IMG, 'sprite.tinted': () => SPRITE_TINTED, 'sprite.last': () => SPRITE_LAST,
    'sprite.silhouette': () => SPRITE_SILHOUETTE, 'sprite.mips': () => SPRITE_MIPS, 'sprite.patterns': () => SPRITE_PATTERNS,
    'spr.tex': () => SPR.tex, 'spr.last': () => SPR.last, 'persist.mem': () => PERSIST_MEM, 'rich.measure': () => RICH_MEASURE.cache,
    'diag.lines': () => lines,
  };
  const mb = x => Math.round(x / 104857.6) / 10;
  // One sample: every category, bytes (MB) and live counts, plus the sums the probe subtracts from
  // the renderer's and the GPU process's private bytes.
  function mem() {
    const out = { hooks: memOn };
    // wasm: the memory reserved (it never shrinks), the engine's arena carved from it and each heap's use
    try {
      const M = global.Module;
      out.wasm = { reserved_mb: mb(M.HEAPU8.length) };
      if (M._bliss_stats_json && global.UTF8ToString) {
        const s = JSON.parse(UTF8ToString(M._bliss_stats_json()));
        out.wasm.arena_mb = mb(s.arena_total || 0);
        out.wasm.heaps = (s.heaps || []).map(h => [h.name, mb(h.used || 0), mb(h.high_water || 0), mb(h.capacity || 0)]);
        out.wasm.outside_arena_mb = mb(M.HEAPU8.length - (s.arena_total || 0));   // malloc (std containers), statics, stack: at most
      }
      if (M._bliss_mem_stats) {                         // the allocator's own figures, where the build exports them
        const p = M._bliss_mem_stats() >> 2, H = M.HEAP32;
        out.wasm.malloc = { arena_mb: mb(H[p] >>> 0), in_use_mb: mb((H[p + 1] >>> 0) + (H[p + 3] >>> 0)), free_mb: mb(H[p + 2] >>> 0), sbrk_top_mb: mb(H[p + 4] >>> 0) };
      }
      if (M._bliss_physics_heap_bytes) out.wasm.physics_mb = mb(M._bliss_physics_heap_bytes());
      // the engine's own parts, by name (bliss_mem_report): the boot buffers the caps size, the sim heap's
      // pools, each component type's; MB, biggest first. Cheap: a few dozen numbers.
      if (M._bliss_mem_report && global.UTF8ToString) {
        const r = JSON.parse(UTF8ToString(M._bliss_mem_report()));
        const top = a => a.map(x => [x[0], mb(x[1])].concat(x.slice(2))).filter(x => x[1] >= 0.1).sort((a, b) => b[1] - a[1]);
        out.wasm.parts = { boot: top(r.boot), sim: top(r.sim), components: top(r.components).slice(0, 24),
                           boot_mb: mb(r.boot.reduce((t, x) => t + x[1], 0)), components_mb: mb(r.components.reduce((t, x) => t + x[1], 0)) };
      }
    } catch (e) { out.wasm = out.wasm || { err: String(e) }; }
    const pm = global.performance && performance.memory;
    out.js = pm ? { used_mb: mb(pm.usedJSHeapSize), total_mb: mb(pm.totalJSHeapSize) } : null;
    // what the hooks counted
    const cls = {};
    for (const [k, c] of Object.entries(MEM.cls)) cls[k] = { n: c.n, mb: mb(c.bytes), made: c.made };
    out.live = cls;                                     // n and mb live; made: all ever made
    const g = { texture: [0, 0, 0], buffer: [0, 0, 0] }, sites = [];
    for (const [k, s] of Object.entries(MEM.gpuSite)) {
      const kind = k.startsWith('texture') ? 'texture' : 'buffer';
      g[kind][0] += s.n; g[kind][1] += s.bytes; g[kind][2] += s.d3d;
      if (s.n > 0 || s.collected) sites.push([k, s.n, mb(s.bytes), mb(s.d3d), s.made, s.info, s.collected, mb(s.collectedB)]);
    }
    sites.sort((a, b) => b[2] - a[2]);
    const mappedB = MEM.mappedB;
    let collN = 0, collB = 0; for (const s of Object.values(MEM.gpuSite)) { collN += s.collected; collB += s.collectedB; }
    const T = MEM.traffic;
    out.gpu = { textures: { n: g.texture[0], mb: mb(g.texture[1]), d3d_mb: mb(g.texture[2]) },
                buffers: { n: g.buffer[0], mb: mb(g.buffer[1]), d3d_mb: mb(g.buffer[2]) },
                mapped: { n: MEM.mappedN, mb: mb(mappedB) },
                // live at destroy-less collection (a leak: memory held until the collector ran)
                collected_undestroyed: { n: collN, mb: mb(collB) },
                upload: { writeBuffer_mb: mb(T.writeBuffer), writeTexture_mb: mb(T.writeTexture), copyExternal_mb: mb(T.copyExternal), peak_mb_per_s: mb(T.peakSec) },
                made: MEM.counts,
                // sites: [key, live n, raw MB, D3D-placed MB, made, info, collected undestroyed n, its MB]
                sites: sites.slice(0, 30) };
    // canvases by context type, and the swap chain (a WebGPU canvas: ~3 frames of its size)
    const cv = {};
    MEM.canvases = MEM.canvases.filter(r => r.deref());
    for (const r of MEM.canvases) { const c = r.deref(); const k = c.__memCtx; const e = cv[k] || (cv[k] = { n: 0, bytes: 0 });
      e.n++; e.bytes += (c.width * c.height * 4) || 0; }
    out.canvases = Object.fromEntries(Object.entries(cv).map(([k, e]) => [k, { n: e.n, mb: mb(e.bytes) }]));
    out.workers = MEM.workers.size;
    // texture residency (rhi_lighting.js ▸ Mip residency): tiers, bytes against the budget
    try { if (typeof BlissLighting !== 'undefined' && BlissLighting.streamStats) { const t = BlissLighting.streamStats();
      out.texture = { resident: t.resident.length, loading: t.loading.length, tiers: t.tiers, mb: t.texMB, budget_mb: t.budgetMB,
                      mip_near: t.mipNear, evicted: t.evicted, tier_changes: t.tierChanges, near_dropped: t.nearDropped || 0, detail_near: t.detailNear, detail_tiers: t.detailTiers, detail_changes: t.detailChanges, failed: t.failed }; } } catch (e) {}
    // caches: the engine's registered ones and the page's own
    const caches = {};
    const read = (name, get) => {
      let v; try { v = get(); } catch (e) { return; }
      if (v === undefined || v === null) return;
      const acc = { js: 0, abuf: 0, audio: 0, pixels: 0, img: 0, gpu: 0 };
      try { sizeOf(v, 3, acc, new WeakSet()); } catch (e) {}
      const n = v instanceof Map || v instanceof Set ? v.size : Array.isArray(v) ? v.length : typeof v === 'object' ? Object.keys(v).length : 1;
      const row = { n }; for (const [k, b] of Object.entries(acc)) if (b >= 1024) row[k] = mb(b);
      caches[name] = row;
    };
    for (const [n, get] of Object.entries(pageCaches)) read(n, get);
    for (const [n, get] of memCaches) read(n, get);
    out.caches = caches;
    // the sums: what the renderer process and the GPU process hold that this page can name
    const C = k => (MEM.cls[k] ? MEM.cls[k].bytes : 0);
    let cacheAbuf = 0, cacheImg = 0;
    for (const r of Object.values(caches)) { cacheAbuf += (r.abuf || 0) * 1048576; cacheImg += (r.img || 0) * 1048576; }
    const c2d = (cv['2d'] ? cv['2d'].bytes : 0);
    const gpuCanvas = (cv.webgpu ? cv.webgpu.bytes : 0) + (cv.webgl2 ? cv.webgl2.bytes : 0) + (cv.webgl ? cv.webgl.bytes : 0);
    out.sum = {
      // renderer: wasm + JS heap + decoded audio + bitmaps + frames + fetched ArrayBuffers + other
      // ArrayBuffers caches hold + 2D canvases (software or not, counted here) + decoded <img>s caches hold
      // + mapped GPU buffers (shared memory in this process)
      renderer_mb: mb((out.wasm && out.wasm.reserved_mb || 0) * 1048576 + (pm ? pm.totalJSHeapSize : 0) + C('audiobuffer') +
                      C('imagebitmap') + C('videoframe') + C('fetch arraybuffer') + cacheAbuf + cacheImg + c2d + mappedB),
      // GPU process: textures and buffers as Dawn places them (64 KB rounding) + the swap chain (3 x the canvas)
      gpu_mb: mb(g.texture[2] + g.buffer[2] + gpuCanvas * 3),
      gpu_raw_mb: mb(g.texture[1] + g.buffer[1] + gpuCanvas * 3),
      browser_blob_mb: mb(C('blob')),
    };
    // the decoded clip cache against its budget (bliss_audio.js ▸ the clip cache has a budget)
    if (typeof AUDIO !== 'undefined' && AUDIO.clipBudget)
      out.audioCache = { mb: mb(AUDIO.clipBytes), inflight_mb: mb(AUDIO.clipInflight || 0), budget_mb: mb(AUDIO.clipBudget),
                         evicted: AUDIO.clipEvictions, evictedRecent: AUDIO.clipEvictionsRecent || 0,
                         deferred: AUDIO.clipDeferred || 0, ratio: Math.round((AUDIO.clipRatio || 0) * 10) / 10,
                         // streamed clips (bliss_audio.js): voices started, pieces placed, underruns and the time they lost
                         stream: AUDIO.streamStats ? { clips: AUDIO.streamStats.clips, voices: AUDIO.streamStats.voices, pieces: AUDIO.streamStats.pieces,
                                   underruns: AUDIO.streamStats.underruns, underrun_ms: AUDIO.streamStats.underrunMs || 0, fallback: AUDIO.streamStats.fallback,
                                   playing: typeof AUDIO_STREAMING !== 'undefined' ? AUDIO_STREAMING.size : null,
                                   // each worklet gap: [clip, ms, s into the voice, page ms it began] (the last 64)
                                   gaps: (AUDIO.streamStats.gaps || []).slice(),
                                   clockOdd: AUDIO.streamStats.clockOdd || 0, clockSteps: (AUDIO.streamStats.clockSteps || []).slice() } : null,
                         // plays that waited for their clip: count, mean and max ms, the worst eight [clip, ms, at ms]
                         waits: AUDIO.waitStats ? { n: AUDIO.waitStats.n, mean_ms: AUDIO.waitStats.n ? Math.round(AUDIO.waitStats.totalMs / AUDIO.waitStats.n) : 0,
                                  max_ms: AUDIO.waitStats.maxMs, worst: AUDIO.waitStats.worst.slice() } : null };
    return out;
  }

  // ---- THE APP'S MEMORY (2026-12-18): what this app holds, counted by its own code, against a cap ----
  // The measure is the app's own usage, never the browser's: no process totals and no JS heap size (the browser's,
  // with its own parts in it). Categories, MB: wasm (the memory reserved: it never shrinks), gpu_textures and
  // gpu_buffers (what this page created; the hooks count every one, else only the materials' and meshes'
  // textures are counted and complete is false), audio (decoded clips, and those decoding), packs (the static
  // bundle's whole packs and kept spans), caches (ArrayBuffers, pixels and images the page's and the engine's
  // caches hold). cap_mb: the argument, else window.BLISS_APP_MEM_CAP_MB, else none (no verdict). Each
  // category's own budget, where it has one, is listed under budgets.
  function appMemory(capMb) {
    const cat = {}, budgets = {}, uncounted = [];
    try { cat.wasm = global.Module && global.Module.HEAPU8 ? mb(global.Module.HEAPU8.length) : 0; } catch (e) { cat.wasm = 0; }
    let tex = null;
    try { if (typeof BlissLighting !== 'undefined' && BlissLighting.streamStats) tex = BlissLighting.streamStats(); } catch (e) {}
    if (tex && tex.budgetMB) budgets.gpu_textures = tex.budgetMB;
    if (memOn) {
      let tb = 0, bb = 0;
      for (const [k, s] of Object.entries(MEM.gpuSite)) { if (k.startsWith('texture')) tb += s.bytes; else bb += s.bytes; }
      cat.gpu_textures = mb(tb); cat.gpu_buffers = mb(bb);
    } else {
      cat.gpu_textures = tex ? tex.texMB || 0 : 0;
      cat.gpu_buffers = 0;
      uncounted.push('gpu textures other than materials\' and meshes\' (render targets, shadow maps): run with ?memdiag=1',
                     'gpu buffers: run with ?memdiag=1');
    }
    if (typeof AUDIO !== 'undefined' && AUDIO.clipBytes !== undefined) {
      cat.audio = mb((AUDIO.clipBytes || 0) + (AUDIO.clipInflight || 0));
      if (AUDIO.clipBudget) budgets.audio = mb(AUDIO.clipBudget);
    } else cat.audio = 0;
    const api = global.BLISS_STATIC_API;
    if (api && typeof api.heldBytes === 'function') {
      const h = api.heldBytes(); cat.packs = mb(h.packs + h.spans); budgets.pack_spans = mb(h.spanBudget);
    } else cat.packs = 0;
    let cb = 0;
    const add = get => { let v; try { v = get(); } catch (e) { return; } if (v === undefined || v === null) return;
      const acc = { js: 0, abuf: 0, audio: 0, pixels: 0, img: 0, gpu: 0 };
      try { sizeOf(v, 3, acc, new WeakSet()); } catch (e) {}
      cb += acc.abuf + acc.pixels + acc.img; };       // (audio and gpu are counted above)
    for (const get of Object.values(pageCaches)) add(get);
    for (const get of memCaches.values()) add(get);
    cat.caches = mb(cb);
    let total = 0; for (const v of Object.values(cat)) total += v;
    total = Math.round(total * 10) / 10;
    const cap = capMb !== undefined && capMb !== null ? +capMb : (global.BLISS_APP_MEM_CAP_MB !== undefined ? +global.BLISS_APP_MEM_CAP_MB : null);
    return { counted_by: 'app', complete: memOn, categories_mb: cat, total_mb: total,
             cap_mb: cap, over_cap: cap ? total > cap : null, budgets_mb: budgets, uncounted };
  }

  global.BlissDiag = {
    show, hide, fatal, details, fetchRetry, theme, record, reload, cache, mem, appMemory, reportTo, reportLink, report,
    get shown() { return shown ? shown.kind : null; },
    setGpu(info) { facts.gpu = info; },
    setBackend(b) { facts.backend = b; },
    setNote(k, v) { facts.notes[k] = String(v); },
    renderer: webglInfo,                 // the WebGL2 renderer string (names the GPU model), read once
    get release() { return release(); },
    lines,
  };
})(typeof window !== 'undefined' ? window : globalThis);
