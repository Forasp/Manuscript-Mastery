// THE DOWNLOADS: one pool of exactly MAX (64) slots that every network request the page makes goes through.
//
// Loaded first (before anything that fetches), it puts its own fetch() in place of the page's, so every caller,
// queued or not, is one of its callers: the wasm, the data, the scenes, the textures, the meshes, the sounds, the
// fonts, a static bundle's pack reads (shell/static_fetch.js wraps this one, so a pack member answered from memory
// takes no slot and the pack's own read does). An <img> takes its slot through imageSrc().
//
// ONE WAITING QUEUE, FIFO. A request with a priority (a number, higher sooner; 0 when none is given; a fetch's own
// priority hint 'high' / 'low' counts as 1 / -1) goes in before the first waiting request of a LOWER priority, so
// equal priorities keep their order. NOTHING IN FLIGHT IS EVER PRE-EMPTED, cancelled or paused for a higher one: it
// waits for the next free slot like the rest, and the lower ones behind it wait longer.
//
// A SLOT IS HELD UNTIL THE BODY HAS ARRIVED, not only the headers: the response handed back reads its body through
// the pool, and the slot frees when that read ends (done, failed or cancelled). A response with no body (HEAD, 204,
// an opaque reply) frees at its headers, and so does an error status (its few bytes are not worth a wait). A body
// nobody starts reading in UNREAD_MS frees its slot too, counted (stats().unread) and logged: a caller to fix.
//
// A retry is a new request: it waits in the queue like any other, in no extra slot. An aborted request (its init's
// signal) leaves the queue if it is waiting and frees its slot if it is in flight.
//
// stats(): inFlight, peak, queued, and the in-flight requests by source at the peak; with the log on (?dllog=1,
// window.BLISS_DOWNLOAD_LOG, or log(true)), entries() lists every request: queued, started and ended times, its
// source, priority, status, bytes, and whether it repeated an earlier request: a retry (the earlier one failed) or
// a duplicate (it had succeeded, or was still under way).
(function () {
  'use strict';
  if (typeof window === 'undefined' || window.BlissDownloads) return;           // once, however many pages include it
  // FIRST IN LINE: a keepalive request (one meant to outlive the page) and anything its caller marks TOP wait for the
  // next free slot ahead of every other waiting request; still within the 64, still pre-empting nothing
  const TOP = 1e9;
  const MAX = 64, UNREAD_MS = +window.BLISS_DOWNLOAD_UNREAD_MS || 15000;   // (the knob: tests)
  const netFetch = window.fetch.bind(window);
  const now = () => performance.now();
  const queue = [];                                     // waiting, in start order
  const active = new Set();
  let seq = 0;
  const st = { inFlight: 0, peak: 0, peakAt: 0, peakQueued: 0, peakBySource: {}, queued: 0, maxQueued: 0,
               started: 0, finished: 0, failed: 0, aborted: 0, unread: 0, retries: 0, duplicates: 0, direct: 0 };
  // a request's key -> { n: times started, bad: whether the last one to end failed }. A repeat of one that failed or
  // was aborted is a RETRY; a repeat of one that succeeded, or is still under way, is a DUPLICATE (a caller asking
  // again for what it already has: a cache to add, not a fault of the network)
  const tries = new Map();
  let logOn = false;
  try { logOn = !!window.BLISS_DOWNLOAD_LOG || /[?&]dllog=1\b/.test(location.search); } catch (e) {}
  const log = [];
  const LOG_MAX = 20000;

  function sourceOf(url, init) {
    if (init && init.blissSource) return String(init.blissSource);
    let p = url;
    try { const u = new URL(url, document.baseURI); p = (u.origin !== location.origin ? u.host + ' ' : '') + u.pathname; } catch (e) {}
    const parts = p.split('/').filter(Boolean);
    const file = parts.length ? parts[parts.length - 1] : '';
    const dot = file.lastIndexOf('.');
    const ext = dot > 0 ? file.slice(dot + 1).toLowerCase() : '';
    const dir = parts.length > 1 ? parts[0] : '';
    return (dir ? dir + '/' : '') + (ext ? '*.' + ext : file || '/');
  }
  function prioOf(init, priority) {
    if (typeof priority === 'number' && isFinite(priority)) return priority;
    if (init && typeof init.blissPriority === 'number' && isFinite(init.blissPriority)) return init.blissPriority;
    if (init && init.keepalive) return TOP;
    if (init && init.priority === 'high') return 1;
    if (init && init.priority === 'low') return -1;
    return 0;
  }
  // before the first waiting item of a lower priority (equal priorities keep their order): from the back, past
  // every lower one
  function enqueue(it) {
    let i = queue.length;
    while (i > 0 && queue[i - 1].prio < it.prio) i--;
    queue.splice(i, 0, it);
    st.queued = queue.length; if (st.queued > st.maxQueued) st.maxQueued = st.queued;
  }
  function pump() {
    while (active.size < MAX && queue.length) {
      const it = queue.shift();
      st.queued = queue.length;
      start(it);
    }
  }
  function start(it) {
    active.add(it);
    st.inFlight = active.size; st.started++;
    it.ts = now();
    const t = tries.get(it.key) || { n: 0, bad: false };
    t.n++; tries.set(it.key, t);
    if (t.n > 1) { it.repeat = t.n - 1; if (t.bad) { it.retry = true; st.retries++; } else st.duplicates++; }
    if (st.inFlight > st.peak) {
      st.peak = st.inFlight; st.peakAt = Math.round(it.ts); st.peakQueued = queue.length;
      const by = {};
      for (const a of active) by[a.src] = (by[a.src] || 0) + 1;
      st.peakBySource = by;
    }
    if (logOn && log.length < LOG_MAX) log.push(it.rec = { id: it.id, url: it.url, src: it.src, prio: it.prio,
      tq: Math.round(it.tq), ts: Math.round(it.ts), te: null, status: null, bytes: 0, repeat: it.repeat || 0, retry: !!it.retry });
    it.go();
  }
  function release(it, how) {
    if (it.freed) return;
    it.freed = true;
    if (it.timer) { clearTimeout(it.timer); it.timer = 0; }
    active.delete(it);
    st.inFlight = active.size;
    if (how === 'failed') st.failed++; else if (how === 'aborted') st.aborted++; else st.finished++;
    if (how === 'unread') st.unread++;
    const t = tries.get(it.key); if (t) t.bad = how === 'failed' || how === 'aborted';
    if (it.rec) { it.rec.te = Math.round(now()); it.rec.end = how; it.rec.bytes = it.bytes || 0; }
    pump();
  }
  // a slot of the pool: resolves to the started item once a slot is free (rejects if the signal aborts it while it
  // waits); release(it, how) frees it
  function acquire(url, init, priority) {
    return new Promise((resolve, reject) => {
      const it = { id: ++seq, url: String(url), key: String(url) + rangeOf(init), src: sourceOf(String(url), init),
                   prio: prioOf(init, priority), tq: now(), freed: false };
      const signal = init && init.signal;
      if (signal && signal.aborted) { reject(abortError(signal)); return; }
      const onAbort = () => {
        const i = queue.indexOf(it);
        if (i >= 0) { queue.splice(i, 1); st.queued = queue.length; st.aborted++; reject(abortError(signal)); }
      };
      if (signal) signal.addEventListener('abort', onAbort, { once: true });
      it.go = () => { if (signal) signal.removeEventListener('abort', onAbort); resolve(it); };
      enqueue(it);
      pump();
    });
  }
  function rangeOf(init) {
    const h = init && init.headers;
    if (!h) return '';
    try { const r = h instanceof Headers ? h.get('Range') : (h.Range || h.range); return r ? ' ' + r : ''; } catch (e) { return ''; }
  }
  function abortError(signal) {
    return signal && signal.reason !== undefined ? signal.reason : new DOMException('The operation was aborted.', 'AbortError');
  }
  const NO_BODY = new Set([101, 103, 204, 205, 304]);
  function local(url) { return /^(data|blob|about):/i.test(url); }
  function urlOf(input) { return typeof input === 'string' ? input : input instanceof URL ? input.href : (input && input.url) || String(input); }

  // THE PAGE'S fetch, in the pool
  async function managedFetch(input, init, priority) {
    const url = urlOf(input);
    if (local(url)) { st.direct++; return netFetch(input, init); }        // no network: no slot
    const it = await acquire(url, init, priority);
    let r;
    try { r = await netFetch(input, init); }
    catch (e) { release(it, init && init.signal && init.signal.aborted ? 'aborted' : 'failed'); throw e; }
    if (it.rec) it.rec.status = r.status;
    if (!r.body || !r.ok || r.type === 'opaque' || r.type === 'opaqueredirect' || NO_BODY.has(r.status)) {
      release(it, r.ok ? 'done' : 'failed'); return r;
    }
    let touched = false;
    const ts = new TransformStream({ transform(chunk, c) { touched = true; it.bytes = (it.bytes || 0) + chunk.byteLength; c.enqueue(chunk); } });
    r.body.pipeTo(ts.writable).then(() => release(it, 'done'),
                                    () => release(it, init && init.signal && init.signal.aborted ? 'aborted' : 'failed'));
    it.timer = setTimeout(() => {
      it.timer = 0;
      if (!touched && !it.freed) {
        console.warn('[bliss] a download\'s body was not read in ' + (UNREAD_MS / 1000) + ' s; its slot is freed: ' + url);
        release(it, 'unread');
      }
    }, UNREAD_MS);
    const out = new Response(ts.readable, { status: r.status, statusText: r.statusText, headers: r.headers });
    for (const k of ['url', 'redirected', 'type']) { try { Object.defineProperty(out, k, { value: r[k] }); } catch (e) {} }
    return out;
  }
  // an <img>'s load, in the pool: the src is set once a slot is free, and the slot frees on its load or error
  function imageSrc(img, url, priority) {
    url = String(url);
    if (local(url)) { st.direct++; img.src = url; return; }
    const want = img.__blissWant = (img.__blissWant || 0) + 1;
    acquire(url, null, priority).then(it => {
      if (img.__blissWant !== want) { release(it, 'aborted'); return; }  // a newer src took its place while it waited
      const done = ev => { img.removeEventListener('load', done); img.removeEventListener('error', done);
                           if (it.rec) it.rec.status = ev.type === 'load' ? 200 : 0;
                           release(it, ev.type === 'load' ? 'done' : 'failed'); };
      img.addEventListener('load', done); img.addEventListener('error', done);
      img.src = url;
    });
  }
  // a slot for anything else that uses the network (named by its url, for the log): resolves to its release()
  // once a slot is free
  function slot(url, priority, signal) {
    return acquire(String(url), signal ? { signal } : null, priority).then(it => how => release(it, how || 'done'));
  }
  function stats() {
    return Object.assign({}, st, { max: MAX, peakBySource: Object.assign({}, st.peakBySource),
      inFlightBySource: [...active].reduce((m, a) => (m[a.src] = (m[a.src] || 0) + 1, m), {}) });
  }
  window.fetch = managedFetch;
  window.BlissDownloads = {
    MAX, TOP, fetch: managedFetch, download: managedFetch, slot, imageSrc, stats,
    log(on) { logOn = on !== false; return logOn; },
    entries() { return log.slice(); },
    // tests: the queue's order of waiting ids and priorities
    _queue() { return queue.map(q => ({ id: q.id, prio: q.prio, url: q.url })); },
  };
})();
