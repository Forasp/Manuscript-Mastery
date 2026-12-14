// Bliss Engine — co-op signaling under lost and failed posts: a join must still complete (node, no browser).
//
//   node tests/net_signal_faults.js
//
// 2026-12-07, e2e_hands on c5a61fd3: the joiner's WebRTC answer never reached the dev server's mailbox and
// nothing said it again, so the drop-in waited out its 240 s. shell/bliss_net.js now retries a failed post
// and repeats the handshake (HANDSHAKE there); this proves it, a host and a joiner each running the real
// bliss_net.js against a mailbox that behaves as server/serve.py's /api/signal does (one append-only list per
// room, wiped by an "offer"), with a fake WebRTC pair that opens its channel ONLY when the offer, the answer
// and at least one ICE candidate each way have all arrived. Faults come in through the pages' own hook,
// window.__sigFault ('vanish': a post reports success and never arrives; 'fail': it throws):
//   (a) no faults: the baseline join time
//   (b) the joiner's answer lost once            (c) the host's offer lost once
//   (d) the first three ICE posts lost            (e) every post fails its first three tries (the retry)
//   (f) the answer lost three times: the joiner starts the handshake over with a new attempt
//   (g) createAnswer throws once: said loudly on the console, and started over
//   (h) the joiner's own stall (e2e_hands on e6318f93: join() mid-boot, the page busy past its no-answer time):
//       its polls answered only after that time; the host's offer is waiting, so it must join, not give up
//   (i) and the verdict still comes when the host really has gone: NO_ANSWER, soon after the deadline
// BOUND: one lost message costs at most one repeat: BASE + HANDSHAKE_MS (6 s) + 3 s. A message lost k times
// costs k repeats: (d) loses the host's only candidate twice (its first post and its first repeat), so
// BASE + 2 × HANDSHAKE_MS + 3 s; (f) up to two re-answers and a restart, BASE + 4 × HANDSHAKE_MS + 3 s.
// Ignored repeats (a duplicate answer, duplicate ICE) are counted.
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');

let failed = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.log('  FAIL — ' + m); failed++; };
const check = (c, m) => (c ? ok(m) : bad(m));
const sleep = ms => new Promise(r => setTimeout(r, ms));
const NET = fs.readFileSync(path.join(__dirname, '..', 'shell', 'bliss_net.js'), 'utf8');
const HANDSHAKE_MS = 6000;

// ---- the mailbox: server/serve.py's /api/signal, in this process ----
const rooms = new Map();
async function mailbox(url, init) {
  const reply = j => ({ status: 200, ok: true, json: async () => j });
  if (init && init.method === 'POST') {
    const { room, msg } = JSON.parse(init.body);
    if (!rooms.has(room)) rooms.set(room, []);
    const box = rooms.get(room);
    if (msg && msg.t === 'offer') box.length = 0;   // a new offer = a new session: stale contents die here
    box.push(JSON.parse(JSON.stringify(msg)));
    return reply({ ok: true, n: box.length });
  }
  const q = new URLSearchParams(url.split('?')[1] || '');
  const box = rooms.get(q.get('room')) || [];
  return reply({ msgs: box.slice(+q.get('since') || 0), n: box.length });
}

// ---- a fake WebRTC pair: the channel opens only when everything has arrived ----
const pcs = new Map();            // offer sdp → the host's pc
let pcSeq = 0;
class FakePC {
  constructor() { this.id = ++pcSeq; this.localDescription = null; this.remoteDescription = null; this.connectionState = 'new';
                  this.iceIn = 0; this.peer = null; this.dc = null; this.opened = false; }
  createDataChannel() { this.dc = { readyState: 'connecting', send() {}, close() { this.readyState = 'closed'; } }; return this.dc; }
  async createOffer() { return { type: 'offer', sdp: 'offer-' + this.id }; }
  async createAnswer() {
    if (this.g.__answerThrows > 0) { this.g.__answerThrows--; const e = new Error('(test) createAnswer refused'); e.name = 'OperationError'; throw e; }
    return { type: 'answer', sdp: 'answer-' + this.id + '-to-' + this.remoteDescription.sdp };
  }
  async setLocalDescription(d) {
    this.localDescription = d;
    if (d.type === 'offer') pcs.set(d.sdp, this);
    // one host candidate each, a moment after (as gathering does)
    setTimeout(() => this.onicecandidate && this.onicecandidate({ candidate: { candidate: 'cand-' + this.id, sdpMid: '0', sdpMLineIndex: 0 } }), 20);
  }
  async setRemoteDescription(d) {
    if (this.remoteDescription) throw Object.assign(new Error('already have one'), { name: 'InvalidStateError' });
    this.remoteDescription = d;
    if (d.type === 'offer') { this.peer = pcs.get(d.sdp); }
    else if (d.type === 'answer') {
      const j = [...joinerPCs].find(p => p.localDescription && p.localDescription.sdp === d.sdp);
      if (j) this.peer = j;
    }
    this.tryOpen();
  }
  async addIceCandidate(c) {
    if (!this.remoteDescription) throw Object.assign(new Error('no remote description'), { name: 'InvalidStateError' });
    this.iceIn++; this.tryOpen(); if (this.peer) this.peer.tryOpen();
  }
  tryOpen() {
    const h = this.dc ? this : this.peer, j = this.dc ? this.peer : this;
    if (!h || !j || h.opened || h.connectionState === 'closed' || j.connectionState === 'closed') return;
    if (!h.remoteDescription || !j.remoteDescription || h.iceIn < 1 || j.iceIn < 1) return;
    if (h.remoteDescription.sdp !== j.localDescription.sdp || j.remoteDescription.sdp !== h.localDescription.sdp) return;
    h.opened = true;
    setTimeout(() => {
      h.dc.readyState = 'open';
      const jdc = { readyState: 'open', send() {}, close() {} };
      j.ondatachannel && j.ondatachannel({ channel: jdc });
      jdc.onopen && jdc.onopen();
      h.dc.onopen && h.dc.onopen();
    }, 10);
  }
  close() { this.connectionState = 'closed'; }
}
const joinerPCs = new Set();

function page(tag, { noAnswerMs, stallMs = 0 } = {}) {
  const M = new Proxy({ HEAPU8: new Uint8Array(1024), UTF8ToString: () => 'aaaaaaaaaaaaaaaa' },
                      { get: (t, k) => (k in t ? t[k] : (typeof k === 'string' && k.startsWith('_bliss') ? () => 0 : undefined)) });
  const logs = [], errors = [];
  const stallUntil = Date.now() + stallMs;
  const con = { log: t => logs.push(String(t)), warn: t => logs.push(String(t)), error: t => { errors.push(String(t)); logs.push('ERROR ' + t); } };
  const g = { console: con, setInterval, clearInterval, setTimeout, clearTimeout, performance, TextEncoder, crypto: globalThis.crypto,
              fetch: (u, i) => {          // a stalled page: its requests come back only after the stall
                const left = stallUntil - Date.now();
                return left > 0 ? sleep(left).then(() => mailbox(u, i)) : mailbox(u, i);
              }, Math, JSON, Uint8Array, ArrayBuffer, Promise, Date, encodeURIComponent, AbortController, URLSearchParams };
  g.RTCPeerConnection = class extends FakePC { constructor() { super(); this.g = g; if (tag !== 'host') joinerPCs.add(this); } };
  g.globalThis = g;
  vm.createContext(g);
  vm.runInContext(NET, g);
  const net = g.BlissNet.create({ Module: M, log: t => logs.push('[net] ' + t), status: t => logs.push('[status] ' + t), noAnswerMs });
  return { net, g, logs, errors };
}

let roomN = 0;
async function scenario(name, faults, { answerThrows = 0, limitMs, joiner = {} }) {
  const room = 'faults' + (++roomN);
  const H = page('host');
  await H.net.host(room);
  const J = page('joiner', joiner);
  if (faults) J.g.__sigFault = JSON.parse(JSON.stringify(faults.joiner || {}));
  if (faults && faults.host) H.g.__sigFault = JSON.parse(JSON.stringify(faults.host));
  J.g.__answerThrows = answerThrows;
  const t0 = Date.now();
  await J.net.join(room);
  const opened = () => J.logs.some(l => /channel to the host open/.test(l));
  while (!opened() && Date.now() - t0 < limitMs + 15000) await sleep(50);
  const ms = Date.now() - t0;
  const hs = H.net.info().stats, js = J.net.info().stats;
  const said = `${ms} ms; host re-offers ${hs.reoffers}, dup answers ${hs.dupAnswers}, dup ICE ${hs.dupIce}, retries ${hs.sigRetries}; ` +
               `joiner re-answers ${js.reanswers}, restarts ${js.restarts}, retries ${js.sigRetries}, lost ${js.sigVanished + hs.sigVanished}`;
  check(opened() && ms <= limitMs, `${name}: the channel opened in ${said} (bound ${limitMs} ms)`);
  if (!opened()) console.log('    joiner: ' + J.logs.slice(-12).join(' | ') + '\n    host: ' + H.logs.slice(-12).join(' | '));
  H.net.leave(); J.net.leave();
  return { ms, H, J };
}

(async () => {
  const base = (await scenario('(a) no faults', null, { limitMs: 5000 })).ms;
  const B = base + HANDSHAKE_MS + 3000;
  const b = await scenario("(b) the joiner's answer lost once", { joiner: { vanish: { answer: 1 } } }, { limitMs: B });
  check(b.J.net.info().stats.reanswers + b.H.net.info().stats.reoffers > 0, '(b) …recovered by a repeat (a re-answer or a re-offer), not by luck');
  await scenario("(c) the host's offer lost once", { host: { vanish: { offer: 1 } } }, { limitMs: B });
  await scenario('(d) the first three ICE posts lost', { joiner: { vanish: { ice: 1 } }, host: { vanish: { ice: 2 } } }, { limitMs: B + HANDSHAKE_MS });
  const e = await scenario('(e) every post fails its first three tries', { joiner: { fail: { any: 3 } }, host: { fail: { any: 3 } } }, { limitMs: B });
  check(e.J.net.info().stats.sigRetries >= 3 && e.H.net.info().stats.sigRetries >= 3, '(e) …by the post retry (both sides retried)');
  const f = await scenario('(f) the answer lost three times', { joiner: { vanish: { answer: 3 } } }, { limitMs: base + 4 * HANDSHAKE_MS + 3000 });
  check(f.J.net.info().stats.restarts >= 1 || f.H.net.info().stats.reoffers >= 1, '(f) …the handshake repeated past the lost answers');
  const g = await scenario('(g) createAnswer throws once', null, { answerThrows: 1, limitMs: B + 1500 });
  check(g.J.errors.some(x => /answering the host's offer failed: OperationError/.test(x)),
        "(g) …and it was said loudly on the console ('answering the host's offer failed'), not lost in silence");
  check(g.J.net.info().stats.restarts === 1, `(g) …and the joiner started over once (${g.J.net.info().stats.restarts})`);
  await scenario("(h) the joiner's own stall outlasts its no-answer time", null,
                 { joiner: { noAnswerMs: 1500, stallMs: 4000 }, limitMs: 4000 + base + 3000 });
  {
    const J = page('joiner', { noAnswerMs: 1500 });
    const t0 = Date.now();
    await J.net.join('faults-nobody-' + Date.now());
    while (J.net.info().status !== 5 && Date.now() - t0 < 8000) await sleep(50);
    const ms = Date.now() - t0;
    check(J.net.info().status === 5 && J.net.info().errorCode === 5 && ms < 1500 + 1000,
          `(i) a host that has really gone: NO_ANSWER in ${ms} ms (no-answer time 1500 ms; the mailbox read after it)`);
    J.net.leave();
  }
  console.log(failed ? `NET SIGNAL FAULTS: ${failed} FAILED` : 'NET SIGNAL FAULTS: ALL PASS');
  process.exit(failed ? 1 : 0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); process.exit(1); });
