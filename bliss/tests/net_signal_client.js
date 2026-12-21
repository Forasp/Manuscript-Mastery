// Bliss Engine — co-op by room code, the shell's half, against the real signaling server (node, no browser).
//
//   node tests/net_signal_client.js
//
// Starts server/signal_server.py on 127.0.0.1 (a spare port; this test's own process, stopped at
// the end) and drives shell/bliss_net.js with fake engines and a fake RTCPeerConnection:
//   * a host asks for a code (NET_HOSTING, the code in the engine's buffer for the game)
//   * joiners: a malformed code and an unknown one (BAD_CODE), another build (VERSION), a code
//     whose host has gone quiet (NO_ANSWER), a 5th player once three have said hello (FULL),
//     a server that cannot be reached from a static bundle (NO_SERVER)
//   * a server that cannot be reached from a page on the dev server: the dev server's mailbox
//   * the host leaving closes its room (the code no longer looks up)
//   * a server that hands out ICE servers (--ice-servers): the host's and a joiner's connections use them
//   * a host waiting alone reads its main box slowly (IDLE_POLL_MS), not every 300 ms
// The WebRTC half (offer, answer, channel, package) is the Edge e2e's (tests/e2e_signal_static.js).
'use strict';
const cp = require('child_process');
const fs = require('fs');
const path = require('path');
const vm = require('vm');

let failed = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.log('  FAIL — ' + m); failed++; };
const check = (c, m) => (c ? ok(m) : bad(m));
const sleep = ms => new Promise(r => setTimeout(r, ms));

const ROOT = path.join(__dirname, '..');
const NET = fs.readFileSync(path.join(ROOT, 'shell', 'bliss_net.js'), 'utf8');

class FakePC {
  constructor(cfg) { this.connectionState = 'new'; this.localDescription = null; FakePC.configs.push(cfg); }
  createDataChannel() { return { readyState: 'connecting', send() {}, close() {} }; }
  async createOffer() { return { type: 'offer', sdp: 'v=0 fake' }; }
  async createAnswer() { return { type: 'answer', sdp: 'v=0 fake' }; }
  async setLocalDescription(d) { this.localDescription = d; }
  async setRemoteDescription() {}
  async addIceCandidate() {}
  close() {}
}
FakePC.configs = [];

// one page: its own globals (BLISS_SIGNAL_URL, BLISS_STATIC) and its own fake engine
function page({ signalUrl, staticBundle, build = 'aaaaaaaaaaaaaaaa', devMailbox, polls, iceServers }) {
  const strings = { 1: build, 2: '' };
  const M = {
    HEAPU8: new Uint8Array(1024),
    UTF8ToString: p => strings[p] || '',
    _bliss_build_fingerprint: () => 1, _bliss_snapshot_error: () => 2,
    _bliss_net_shell_state: (st, err) => { M.st = st; M.err = err; },
    _bliss_net_shell_code_buffer: () => 100, _bliss_net_shell_text_buffer: () => 200,
    _bliss_net_active: () => 0, _bliss_net_member: () => 0, _bliss_net_pending: () => 0, _bliss_net_stop: () => {},
    _bliss_net_out_count: () => 0, _bliss_net_out_clear: () => {}, _bliss_current_tick: () => 0,
    _bliss_net_local_slot: () => 0, _bliss_net_desync_tick: () => -1, _bliss_net_behind: () => 0,
  };
  const str = p => { let s = ''; for (let i = p; M.HEAPU8[i]; i++) s += String.fromCharCode(M.HEAPU8[i]); return s; };
  // a page's fetch: absolute URLs go out; its own origin ("/api/signal") is a dev server or nothing
  const pageFetch = async (url, init) => {
    if (polls && (!init || !init.method) && /[?&]room=/.test(url)) polls.push(url);
    if (/^https?:/.test(url)) return fetch(url, init);
    if (devMailbox) return devMailbox(url, init);
    throw new TypeError('fetch failed (no such origin)');
  };
  const g = { console, setInterval, clearInterval, setTimeout, clearTimeout, performance, TextEncoder, crypto: globalThis.crypto,
              fetch: pageFetch, RTCPeerConnection: FakePC, Math, JSON, Uint8Array, ArrayBuffer, Promise, Date, encodeURIComponent,
              AbortController };   // a page has one: the polls time out with it
  g.globalThis = g;
  if (signalUrl) g.BLISS_SIGNAL_URL = signalUrl;
  if (staticBundle) g.BLISS_STATIC = { dir: 'data/dir.json', packs: [] };
  vm.createContext(g);
  vm.runInContext(NET, g);
  const logs = [];
  const net = g.BlissNet.create({ Module: M, log: t => logs.push(t), status: t => logs.push(t), noAnswerMs: 1500, ...(iceServers ? { iceServers } : {}) });
  return { net, M, code: () => str(100), text: () => str(200), logs };
}

// THE SERVER, this test's own child (restarted once, on the same port)
let base = null;
const startServer = port => {
  const s = cp.spawn('python', [path.join(ROOT, 'server', 'signal_server.py'), '--port', String(port), '--quiet'], { stdio: ['ignore', 'pipe', 'inherit'] });
  s.stdout.on('data', d => { const m = String(d).match(/(http:\/\/127\.0\.0\.1:\d+\/api\/signal)/); if (m) base = m[1]; });
  return s;
};
let srv = startServer(0);
const ICE = [{ urls: ['stun:stun.example.org:3478'] }, { urls: ['turn:turn.example.org:3478'], username: 'u', credential: 'c' }];
let iceBase = null;
const iceSrv = cp.spawn('python', [path.join(ROOT, 'server', 'signal_server.py'), '--port', '0', '--quiet', '--ice-servers', JSON.stringify(ICE)],
                        { stdio: ['ignore', 'pipe', 'inherit'] });
iceSrv.stdout.on('data', d => { const m = String(d).match(/(http:\/\/127\.0\.0\.1:\d+\/api\/signal)/); if (m) iceBase = m[1]; });

(async () => {
  for (let i = 0; i < 100 && !base; i++) await sleep(100);
  if (!base) { bad('the signal server did not start'); srv.kill(); process.exit(1); }
  ok(`signal server up at ${base}`);
  const ST = { IDLE: 0, OPENING: 1, HOSTING: 2, JOINING: 3, PLAYING: 4, FAILED: 5 };
  const E = { NO_SERVER: 1, BAD_CODE: 2, FULL: 3, VERSION: 4, NO_ANSWER: 5 };

  // ---- the host: a code ----
  const H = page({ signalUrl: base, staticBundle: true });
  await H.net.host('');
  const code = H.code();
  check(H.M.st === ST.HOSTING && /^[A-HJ-NP-Z2-9]{6}$/.test(code) && H.net.info().code === code && H.net.info().signal === 'server',
        `host("") → NET_HOSTING with code ${code}, in the engine's buffer for world_net_room_code`);

  // ---- joiners that cannot join ----
  const J1 = page({ signalUrl: base, staticBundle: true });
  await J1.net.join('ab');
  check(J1.M.st === ST.FAILED && J1.M.err === E.BAD_CODE && /not a room code/.test(J1.text()), 'a malformed code: BAD_CODE, said in words');
  await J1.net.join('ZZZZ-ZZ');
  check(J1.M.err === E.BAD_CODE && /No game has the code ZZZZZZ/.test(J1.text()), 'an unknown code (typed with a dash): BAD_CODE');
  const Jv = page({ signalUrl: base, staticBundle: true, build: 'bbbbbbbbbbbbbbbb' });
  await Jv.net.join(code.toLowerCase());
  check(Jv.M.st === ST.FAILED && Jv.M.err === E.VERSION && /different version/.test(Jv.text()), 'another build (typed in lower case): VERSION, before any WebRTC');
  const Jn = page({ signalUrl: 'http://127.0.0.1:9/api/signal', staticBundle: true });
  await Jn.net.join(code);
  check(Jn.M.st === ST.FAILED && Jn.M.err === E.NO_SERVER && /can't be reached/.test(Jn.text()), 'no server, from a static bundle: NO_SERVER');
  const Hn = page({ signalUrl: 'http://127.0.0.1:9/api/signal', staticBundle: true });
  await Hn.net.host('');
  check(Hn.M.st === ST.FAILED && Hn.M.err === E.NO_SERVER, 'a host with no server: NO_SERVER');

  // ---- three joiners say hello: the room is full for a fifth player ----
  const Js = [page({ signalUrl: base, staticBundle: true }), page({ signalUrl: base, staticBundle: true }), page({ signalUrl: base, staticBundle: true })];
  for (const j of Js) await j.net.join(code);
  check(Js.every(j => j.M.st === ST.JOINING && j.code() === code), 'three joiners look the code up: NET_JOINING, the code theirs too');
  for (let i = 0; i < 40 && H.net.info().conns.length < 3; i++) await sleep(100);
  check(H.net.info().conns.length === 3, `the host heard their hellos and offered each a channel (${H.net.info().conns.length})`);
  await sleep(300);
  const J5 = page({ signalUrl: base, staticBundle: true });
  await J5.net.join(code);
  check(J5.M.st === ST.FAILED && J5.M.err === E.FULL && /full \(4 players\)/.test(J5.text()), 'a fifth player: FULL');
  for (const j of Js) j.net.leave();

  // ---- a code whose host has gone quiet (a closed tab: the room is there, nobody polls it) ----
  const opened = await (await fetch(base + '/open', { method: 'POST', body: JSON.stringify({ build: 'aaaaaaaaaaaaaaaa' }) })).json();
  const Jq = page({ signalUrl: base, staticBundle: true });
  await Jq.net.join(opened.code);
  await sleep(2200);
  check(Jq.M.st === ST.FAILED && Jq.M.err === E.NO_ANSWER && /didn't answer/.test(Jq.text()), 'a room nobody answers in: NO_ANSWER');

  // ---- the host leaves: its room is gone ----
  H.net.leave();
  await sleep(300);
  check(H.M.st === ST.IDLE && H.code() === '', 'the host left: NET_IDLE, no code');
  const r = await (await fetch(`${base}/room?code=${code}&build=aaaaaaaaaaaaaaaa`)).json();
  check(r.ok === false && r.error === 'no such room', 'and the server forgot the room at once');

  // ---- the server restarts: a host reopens under a new code, a waiting joiner is told ----
  const H3 = page({ signalUrl: base, staticBundle: true });
  await H3.net.host('');
  const before = H3.code();
  const opened2 = await (await fetch(base + '/open', { method: 'POST', body: JSON.stringify({ build: 'aaaaaaaaaaaaaaaa' }) })).json();
  const Jw = page({ signalUrl: base, staticBundle: true });
  await Jw.net.join(opened2.code);                 // waiting on a host that never answers…
  const port = new URL(base).port;
  srv.kill();
  await sleep(500);
  srv = startServer(port);
  for (let i = 0; i < 100 && !(await fetch(base + '/health').then(x => x.ok, () => false)); i++) await sleep(100);
  for (let i = 0; i < 40 && (H3.code() === before || Jw.M.st !== ST.FAILED); i++) await sleep(100);
  check(Jw.M.st === ST.FAILED && Jw.M.err === E.NO_ANSWER && /has closed/.test(Jw.text()),
        'the server restarted: a joiner waiting on its room is told the game has closed');
  const after = H3.code();
  const look = await (await fetch(`${base}/room?code=${after}&build=aaaaaaaaaaaaaaaa`)).json();
  check(H3.M.st === ST.HOSTING && after !== before && /^[A-HJ-NP-Z2-9]{6}$/.test(after) && look.ok &&
        H3.logs.some(l => /the room code is now/.test(l)), `…and its host opened a new room by itself: ${before} → ${after}`);
  H3.net.leave();

  // ---- the fallback: no server, but this page is on the dev server ----
  let devPosts = 0;
  const devMailbox = async (url, init) => {
    if (init && init.method === 'POST') devPosts++;
    return { status: 200, ok: true, json: async () => ({ msgs: [], n: 0 }) };
  };
  const Hd = page({ signalUrl: 'http://127.0.0.1:9/api/signal', devMailbox });
  await Hd.net.host('');
  check(Hd.M.st === ST.HOSTING && Hd.net.info().signal === 'dev' && /^[A-HJ-NP-Z2-9]{6}$/.test(Hd.code()) && devPosts > 0 &&
        Hd.logs.some(l => /signaling through this dev server/.test(l)),
        `the project's server unreachable from a dev-server page: the dev server's mailbox, a code made here (${Hd.code()})`);
  Hd.net.leave();
  const Hp = page({ devMailbox });
  await Hp.net.host('ab12');
  check(Hp.M.st === ST.HOSTING && Hp.net.info().room === 'ab12' && Hp.net.info().signal === 'dev', 'no signal_url: a named room on the dev server, as before');
  Hp.net.leave();

  // ---- a server that hands out ICE servers: every connection after them uses them ----
  for (let i = 0; i < 100 && !iceBase; i++) await sleep(100);
  if (!iceBase) bad('the second signal server (--ice-servers) did not start');
  else {
    const polls = [];
    const Hi = page({ signalUrl: iceBase, staticBundle: true, polls });
    await Hi.net.host('');
    const ic = Hi.code();
    // alone: the main box is read about every 1.2 s, not every 300 ms
    const n0 = polls.length;
    await sleep(3000);
    const alone = polls.length - n0;
    check(alone >= 1 && alone <= 4, `a host waiting alone reads its main box slowly (${alone} reads in 3 s; 10 at 300 ms)`);
    FakePC.configs.length = 0;
    const Ji = page({ signalUrl: iceBase, staticBundle: true });
    await Ji.net.join(ic);
    for (let i = 0; i < 40 && FakePC.configs.length < 2; i++) await sleep(100);
    const same = c => c && JSON.stringify(c.iceServers) === JSON.stringify(ICE);
    check(FakePC.configs.length >= 2 && FakePC.configs.every(same),
          `the host's and the joiner's connections use the server's ICE servers (${FakePC.configs.length} made: ${JSON.stringify(FakePC.configs.map(c => c && c.iceServers && c.iceServers.length))})`);
    Ji.net.leave(); Hi.net.leave();
    // a list the caller passed is its own: the server's never replaces it
    const OWN = [{ urls: 'stun:own.example.org:3478' }];
    FakePC.configs.length = 0;
    const Ho = page({ signalUrl: iceBase, staticBundle: true, iceServers: OWN });
    await Ho.net.host('');
    const Jo = page({ signalUrl: iceBase, staticBundle: true, iceServers: OWN });
    await Jo.net.join(Ho.code());
    for (let i = 0; i < 40 && FakePC.configs.length < 2; i++) await sleep(100);
    check(FakePC.configs.length >= 2 && FakePC.configs.every(c => c && JSON.stringify(c.iceServers) === JSON.stringify(OWN)),
          'opts.iceServers given: kept, whatever the server names');
    Jo.net.leave(); Ho.net.leave();
  }
  const Hl = page({ signalUrl: base, staticBundle: true });
  FakePC.configs.length = 0;
  await Hl.net.host('');
  const Jl = page({ signalUrl: base, staticBundle: true });
  await Jl.net.join(Hl.code());
  for (let i = 0; i < 40 && FakePC.configs.length < 2; i++) await sleep(100);
  check(FakePC.configs.length >= 2 && FakePC.configs.every(c => c && Array.isArray(c.iceServers) && c.iceServers.length === 0),
        'a server with none: the page\'s own list ([] here, LAN only)');
  Jl.net.leave(); Hl.net.leave();

  iceSrv.kill();
  srv.kill();
  console.log(failed ? `NET SIGNAL CLIENT: ${failed} FAILED` : 'NET SIGNAL CLIENT: ALL PASS');
  process.exit(failed ? 1 : 0);
})().catch(e => { console.error('FAIL: ' + (e && e.stack || e)); srv.kill(); iceSrv.kill(); process.exit(1); });
