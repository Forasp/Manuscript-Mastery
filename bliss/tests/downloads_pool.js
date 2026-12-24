// THE DOWNLOADS' POOL (shell/bliss_downloads.js; Node only, no browser): every request in exactly 64 slots, one
// waiting queue in which a priority only changes a request's place, and nothing in flight ever pre-empted.
//   node bliss/tests/downloads_pool.js
// The pool's fetch is driven against a fake network whose every request is held until the test answers it, so the
// counts are exact: the cap, FIFO among equals, insertion by priority, a slot held until the BODY is read, an error
// status freed at its headers, an abort while waiting and while in flight, a retry in no extra slot, a body nobody
// reads, a data: URI with no slot, and an <img> through imageSrc.
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const src = fs.readFileSync(path.join(__dirname, '..', 'shell', 'bliss_downloads.js'), 'utf8');
let fails = 0;
const ok = (c, m) => { if (c) console.log('  ok   ' + m); else { fails++; console.log('  FAIL ' + m); } };
const tick = () => new Promise(r => setTimeout(r, 0));
const ticks = async n => { for (let i = 0; i < (n || 6); i++) await tick(); };

// A FAKE NETWORK: each request waits for answer(url, status, body); started[] keeps the order they reached it
function makePage(extra) {
  const net = { started: [], pending: new Map() };
  const window = Object.assign({
    fetch(input, init) {
      const url = typeof input === 'string' ? input : input.url;
      net.started.push(url);
      return new Promise((resolve, reject) => {
        const sig = init && init.signal;
        if (sig) sig.addEventListener('abort', () => reject(new DOMException('aborted', 'AbortError')));
        net.pending.set(url, { resolve, reject });
      });
    },
  }, extra || {});
  // answer a request: its headers now, its body as a stream the test closes (or not)
  net.answer = (url, status, bodyText, keepOpen) => {
    const p = net.pending.get(url); net.pending.delete(url);
    let ctl;
    const body = status === 204 ? null : new ReadableStream({ start(c) { ctl = c; } });
    p.resolve(new Response(body, { status }));
    if (body) {
      if (bodyText) ctl.enqueue(new TextEncoder().encode(bodyText));
      if (!keepOpen) ctl.close();
    }
    return ctl;
  };
  const ctx = { window, performance, location: { search: '', origin: 'http://h' }, document: { baseURI: 'http://h/' },
                URL, Response, Headers, TransformStream, ReadableStream, DOMException, setTimeout, clearTimeout,
                TextEncoder, console: { warn() {}, log: console.log } };
  vm.createContext(ctx);
  vm.runInContext(src, ctx);
  return { D: window.BlissDownloads, fetch: window.fetch, net, window };
}

(async () => {
  console.log('DOWNLOADS POOL');

  // 1. THE CAP: 100 at once -> 64 reach the network, 36 wait; the peak is 64
  {
    const { D, fetch, net } = makePage();
    const all = [];
    for (let i = 0; i < 100; i++) all.push(fetch('http://h/a/' + i + '.bin'));
    await ticks();
    const s = D.stats();
    ok(net.started.length === 64 && s.inFlight === 64 && s.queued === 36, `the cap: 64 in flight, 36 waiting (${net.started.length}, ${s.inFlight}, ${s.queued})`);
    // the first to finish (its body read) lets exactly the next one in
    net.answer('http://h/a/0.bin', 200, 'x');
    const r0 = await all[0]; await r0.arrayBuffer(); await ticks();
    ok(net.started.length === 65 && net.started[64] === 'http://h/a/64.bin' && D.stats().inFlight === 64,
       `one done, the head of the queue starts (${net.started[64]})`);
    ok(D.stats().peak === 64, `the peak stays 64 (${D.stats().peak})`);
    ok(D.stats().peakBySource['a/*.bin'] === 64, 'the peak names its source: a/*.bin x 64');
  }

  // 2. FIFO AMONG EQUALS, AND A PRIORITY ONLY CHANGES THE PLACE IN THE QUEUE
  {
    const { D, fetch, net } = makePage();
    for (let i = 0; i < 64; i++) fetch('http://h/fill/' + i);
    await ticks();
    fetch('http://h/w/a'); fetch('http://h/w/b');                       // priority 0
    fetch('http://h/w/c', undefined, 5);                                  // 5: before a and b
    fetch('http://h/w/d', undefined, 5);                                  // 5: after c (equal: FIFO)
    fetch('http://h/w/e', { blissPriority: 2 });                          // 2: after c, d; before a, b
    fetch('http://h/w/f', { priority: 'low' });                           // -1: last
    fetch('http://h/w/g', { priority: 'high' });                          // 1: after e, before a
    fetch('http://h/w/k', { method: 'POST', keepalive: true });           // keepalive: first in line
    await ticks();
    const order = D._queue().map(q => q.url.slice(-1)).join('');
    ok(order === 'kcdegabf', `the waiting order by priority, FIFO among equals, a keepalive first: ${order} (want kcdegabf)`);
    ok(net.started.length === 64 && D.stats().inFlight === 64, 'no request in flight was pre-empted: still the same 64');
    // a slot frees: the highest waiting goes, never one already running
    net.answer('http://h/fill/7', 500);
    await ticks();
    ok(net.started[64] === 'http://h/w/k', `a free slot goes to the head: ${net.started[64]}`);
  }

  // 3. A SLOT IS HELD UNTIL THE BODY HAS ARRIVED; AN ERROR STATUS AND A BODILESS ONE FREE AT THEIR HEADERS
  {
    const { D, fetch, net } = makePage();
    const p = fetch('http://h/big');
    await ticks();
    const ctl = net.answer('http://h/big', 200, 'part', true);
    const r = await p; await ticks();
    ok(D.stats().inFlight === 1, 'the headers in, the body still coming: the slot is held');
    const body = r.arrayBuffer();
    ctl.enqueue(new TextEncoder().encode('-rest')); ctl.close();
    const buf = await body; await ticks();
    ok(new TextDecoder().decode(buf) === 'part-rest' && D.stats().inFlight === 0, 'the body read through the pool, whole; then the slot is free');
    const q = fetch('http://h/missing'); await ticks(); net.answer('http://h/missing', 404, 'nope');
    const r404 = await q; await ticks();
    ok(r404.status === 404 && D.stats().inFlight === 0, 'an error status frees its slot at the headers (its body unread)');
    const e = fetch('http://h/empty'); await ticks(); net.answer('http://h/empty', 204);
    await e; await ticks();
    ok(D.stats().inFlight === 0, 'a 204 frees at its headers');
  }

  // 4. ABORTS: a waiting one leaves the queue; an in-flight one frees its slot
  {
    const { D, fetch, net } = makePage();
    for (let i = 0; i < 64; i++) fetch('http://h/fill/' + i).catch(() => {});
    await ticks();
    const ac = new AbortController();
    const w = fetch('http://h/wait', { signal: ac.signal });
    await ticks();
    ok(D.stats().queued === 1, 'one waiting');
    ac.abort();
    let threw = false; try { await w; } catch (e) { threw = e && e.name === 'AbortError'; }
    ok(threw && D.stats().queued === 0, 'aborted while waiting: it leaves the queue, rejected as an abort');
    ok(!net.started.includes('http://h/wait'), 'and it never reached the network');
    const ac2 = new AbortController();
    const { D: D2, fetch: f2 } = makePage();
    const x = f2('http://h/x', { signal: ac2.signal }); await ticks();
    ok(D2.stats().inFlight === 1, 'in flight');
    ac2.abort();
    try { await x; } catch (e) {}
    await ticks();
    ok(D2.stats().inFlight === 0 && D2.stats().aborted === 1, 'aborted in flight: the slot is free');
  }

  // 5. A RETRY IS A NEW REQUEST: it waits in the queue like any other, in no extra slot, and is counted
  {
    const { D, fetch, net } = makePage();
    const a = fetch('http://h/r'); await ticks(); net.answer('http://h/r', 503); await a; await ticks();
    for (let i = 0; i < 64; i++) fetch('http://h/fill/' + i);
    await ticks();
    fetch('http://h/r'); await ticks();
    ok(D.stats().inFlight === 64 && D.stats().queued === 1, 'the retry waits behind the full pool (no extra slot)');
    net.answer('http://h/fill/0', 500); await ticks();
    ok(net.started[net.started.length - 1] === 'http://h/r' && D.stats().retries === 1 && D.stats().duplicates === 0, 'it starts in the freed slot, counted as a retry');
    // the same file asked for again after it came: a duplicate, not a retry
    const { D: D3, fetch: f3, net: n3 } = makePage();
    const g1 = f3('http://h/dup'); await ticks(); n3.answer('http://h/dup', 200, 'a'); await (await g1).arrayBuffer(); await ticks();
    f3('http://h/dup'); await ticks();
    ok(D3.stats().duplicates === 1 && D3.stats().retries === 0, 'a file asked for again after it came: a duplicate');
  }

  // 6. A BODY NOBODY READS frees its slot after the unread time, counted
  {
    const { D, fetch, net } = makePage({ BLISS_DOWNLOAD_UNREAD_MS: 400 });
    const p = fetch('http://h/ignored'); await ticks();
    net.answer('http://h/ignored', 200, 'zzz', true);
    await p; await ticks();
    ok(D.stats().inFlight === 1, 'unread: held at first');
    await new Promise(r => setTimeout(r, 500)); await ticks();
    ok(D.stats().inFlight === 0 && D.stats().unread === 1, 'unread past its time: freed and counted');
  }

  // 7. NO NETWORK, NO SLOT: a data: URI; AN <img> THROUGH imageSrc holds a slot until its load
  {
    const { D, fetch, net } = makePage();
    const listeners = {};
    const img = { set src(v) { this._src = v; }, get src() { return this._src; },
                  addEventListener(t, f) { (listeners[t] = listeners[t] || []).push(f); },
                  removeEventListener(t, f) { listeners[t] = (listeners[t] || []).filter(g => g !== f); } };
    D.imageSrc(img, 'http://h/s/a.png', 1);
    await ticks();
    ok(img.src === 'http://h/s/a.png' && D.stats().inFlight === 1, 'the image\'s src set once it had a slot');
    (listeners.load || []).slice().forEach(f => f({ type: 'load' }));
    ok(D.stats().inFlight === 0, 'its load frees the slot');
    D.imageSrc(img, 'data:image/png;base64,AAAA');
    ok(img.src.startsWith('data:') && D.stats().direct === 1, 'a data: URI: set at once, no slot');
    ok(net.started.length === 0, 'and the fake network saw nothing');
  }

  console.log(fails ? `DOWNLOADS POOL: FAIL (${fails})` : 'DOWNLOADS POOL: PASS');
  process.exit(fails ? 1 : 0);
})();
