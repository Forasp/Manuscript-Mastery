// Bliss Engine — drop-in lockstep sessions, the transport half (both shells).
//
// The engine owns every lockstep RULE (engine/net/lockstep.cpp: delay, gating,
// merge, membership, hash compare, catch-up). This file owns the CONNECTIONS:
// who is connected, which slot each holds, and moving bytes. docs/networking.md
// ▸ Drop-in sessions is the design; this is the shape:
//
//   * A STAR around the host. Every joiner holds one DataChannel, to the host.
//     The host relays every packet a joiner sends, verbatim and in arrival
//     order, to every other joiner, so everyone hears everything — and because
//     everything passes through one place, everyone hears it in a consistent
//     order (which is what lets the host speak for a peer that vanished).
//   * The host is slot 0 and is authoritative for membership: it assigns slots
//     1..3, decides when a joiner is admitted, and announces leaves. Both are
//     commands in its own blob, so they execute at a tick every peer agrees on.
//   * Joining: hello → offer/answer (signaling) → channel open → the host sends
//     a JOIN PACKAGE (its world snapshot at tick N + the session after N) and
//     from then on relays the live stream to the new channel → the joiner loads
//     the package, replays the stream as a spectator (the engine runs ticks
//     back to back while it is behind) → "ready" → the host admits it → it plays.
//   * Resync: when a member's hash disagrees with the host's, the host sends it
//     a package marked resync; it reloads, acks, and the host clears the
//     disagreement. Nobody else is interrupted beyond a short stall.
//
// Signaling for N peers over the dev server's mailbox (/api/signal), which keeps
// one append-only list per room and wipes a room when an "offer" is posted to it:
//   main room  <room>         joiners post {t:'hello', cid}; the host wipes it on open
//   sub-room   <room>-<cid>   one per joiner: the host's offer, the joiner's answer, ICE
// No server change was needed for N peers. LAN only: host candidates, no STUN/TURN.
//
// Usage (shell/editor.html, shell/game.html):
//   const net = BlissNet.create({ Module, log, status, onWorldReplaced, delay });
//   await net.host('room')  |  net.join('room')  |  net.leave()
//   net.pump()   // every frame, after bliss_frame
//   net.info()   // { role, phase, slot, members, tick, desync, ... }
'use strict';

(function (global) {
  const MAX_SLOTS = 4;
  const CHUNK = 16384;
  // LIVENESS. A peer whose process dies (a tab killed, a laptop lid shut) never closes its
  // DataChannel: SCTP just goes quiet, and the host would wait on it forever while everyone
  // else stalls behind. So both ends send a keepalive every second — from a timer, not the
  // frame loop, so a backgrounded tab still says it is there — and a channel silent for
  // TIMEOUT_MS is treated as gone (the host drops the peer; a joiner leaves the host).
  // Three things are NOT silence (2026-11-28: a 39.5k-object game's joiner was dropped as
  // it arrived, every time):
  //   * the time before the channel opened: the host's clock for a joiner starts at open, not
  //     at its hello (signaling, ICE and the joiner's own boot all come before);
  //   * a joiner the host has not admitted yet ('waiting' or 'spectator'): it gates nobody, so
  //     loading a large package and running its first ticks get JOIN_GRACE_MS;
  //   * our own stall: a frame that took longer than a keepalive left the peer's packets
  //     queued behind it, unread, so the verdict waits for the next frame, after they run.
  const KEEPALIVE_MS = 1000;
  const TIMEOUT_MS = 6000;
  const JOIN_GRACE_MS = 30000;
  // FLOW CONTROL, host → each joiner (2026-11-28: a large scene's package is megabytes and growing).
  // A DataChannel keeps what it has not sent yet in its own buffer, and Chromium CLOSES a channel
  // whose buffer passes 16 MB. So everything for one joiner — package chunks, the relayed stream,
  // our own packets, control messages — goes through ONE ordered queue of its own: at most
  // SEND_HIGH is handed to the channel at a time, the rest waits, and the channel's "buffer low"
  // event (and every frame) hands it more. One queue keeps one order, so a control message never
  // overtakes the packets queued before it (the resync order depends on that).
  const SEND_HIGH = 4 << 20, SEND_LOW = 1 << 20;
  // ROOM CODES (docs/signaling.md). A game on a static page signals through the project's own
  // server (project.json export.signal_url → window.BLISS_SIGNAL_URL; server/signal_server.py):
  // the host asks it for a code, a joiner's code is looked up there first, so "no such room",
  // "full" and "another build" are answered before any WebRTC. Six of these: no 0/O, 1/I/L.
  const CODE_ALPHABET = 'ABCDEFGHJKMNPQRSTUVWXYZ23456789';
  const CODE_RE = /^[ABCDEFGHJKMNPQRSTUVWXYZ23456789]{6}$/;
  const normCode = s => String(s || '').toUpperCase().replace(/[\s-]+/g, '');
  const NO_ANSWER_MS = 30000;      // a joiner whose hellos nobody answers (the host's page closed)
  const READY_EVERY = 1000, READY_RETRY = 100;   // a caught-up joiner's "ready": again each second, or soon after a "not yet"
  // what the game reads (game/world_api.h ▸ NetStatus, NetError): the same numbers
  const ST = { IDLE: 0, OPENING: 1, HOSTING: 2, JOINING: 3, PLAYING: 4, FAILED: 5 };
  const ERR = { OK: 0, NO_SERVER: 1, BAD_CODE: 2, FULL: 3, VERSION: 4, NO_ANSWER: 5, LOST: 6, REFUSED: 7, HOST_LEFT: 8 };

  function rid() {
    const a = 'abcdefghijklmnopqrstuvwxyz0123456789';
    let s = '';
    for (let i = 0; i < 8; i++) s += a[Math.floor(Math.random() * a.length)];
    return s;
  }

  function create(opts) {
    const M = opts.Module;
    const log = opts.log || (t => console.log('[net] ' + t));
    const status = opts.status || log;
    const onWorldReplaced = opts.onWorldReplaced || (() => {});
    // 0 = the project's (project.json net_input_delay_ticks → bliss_set_net_input_delay)
    const delay = opts.delay || 0;
    // WHERE TO SIGNAL. The project's server if it has one (room codes, CORS: another origin), else
    // the dev server's own mailbox on this page's origin (/api/signal). A project server that cannot
    // be reached falls back to the dev server's when this page is on one (never from a static
    // bundle, which has no /api at all).
    const configured = String(opts.signalUrl || global.BLISS_SIGNAL_URL || '').replace(/\/+$/, '');
    let signalUrl = configured || '/api/signal';
    let remote = !!configured;
    let resolved = !configured;
    // [] = LAN only (host candidates). A project's server may hand out its own (STUN, a TURN relay with short-lived
    // credentials) in its /open, /room and /state answers (`ice_servers`, docs/signaling.md): those replace the page's
    // list (BLISS_ICE_SERVERS) for every connection made after them, so a relay's credentials are renewed without a new
    // build -- the host's on every /state, i.e. as each joiner comes or goes. A list the caller passed (opts.iceServers:
    // a tool, a test) is kept: the server's never replaces it.
    let iceServers = opts.iceServers || global.BLISS_ICE_SERVERS || [];
    function adoptIce(j) {
      if (opts.iceServers) return;
      const list = j && j.ice_servers;
      if (Array.isArray(list) && list.length && list.every(x => x && typeof x === 'object' && (typeof x.urls === 'string' || Array.isArray(x.urls))))
        iceServers = list;
    }
    const noAnswerMs = opts.noAnswerMs || NO_ANSWER_MS;
    const u8s = p => (M.UTF8ToString || global.UTF8ToString)(p);
    // this build, as a join package will judge it (bliss_build_fingerprint) plus the page's own id
    const build = () => {
      const fp = M._bliss_build_fingerprint ? u8s(M._bliss_build_fingerprint()) : '0';
      return global.BLISS_BUILD_ID ? fp + '.' + String(global.BLISS_BUILD_ID).slice(0, 40) : fp;
    };

    const S = {
      role: 'idle',          // idle | host | joiner
      phase: 'idle',         // host: hosting | playing;  joiner: joining | loading | catching-up | admitting | playing
      room: '', cid: '',
      polls: new Map(),      // room → { seen, handler }
      pollTimer: 0,
      // host
      conns: new Map(),      // cid → conn
      // joiner
      up: null,              // the one conn, to the host
      helloTimer: 0,
      lastError: '',
      st: 0, error: 0, code: '', token: '', players: 1, answerTimer: 0,   // the game's view (shellState)
      kaTimer: 0,
      stats: { relayed: 0, resyncs: 0, admits: 0, drops: 0, queuedPeak: 0,
               sigRetries: 0, sigVanished: 0, reoffers: 0, reanswers: 0, restarts: 0, dupAnswers: 0, dupIce: 0 },   // (the handshake's repeats: HANDSHAKE)
      hsTimer: 0,            // HANDSHAKE: the repeats' clock (host and joiner)   // queuedPeak: bytes waiting for one joiner's channel, at most
    };

    // ---- what the game sees (world_net_status / _error / _room_code / _error_text) ----
    function putStr(ptr, cap, s) {
      if (!ptr) return;
      const b = new TextEncoder().encode(String(s || ''));
      const n = Math.min(b.length, cap - 1);
      M.HEAPU8.set(b.subarray(0, n), ptr);
      M.HEAPU8[ptr + n] = 0;
    }
    function shellState(st, err, text) {
      S.st = st; S.error = err;
      if (text !== undefined) S.lastError = text;
      if (!M._bliss_net_shell_state) return;
      M._bliss_net_shell_state(st, err);
      putStr(M._bliss_net_shell_code_buffer(), 16, S.code);
      putStr(M._bliss_net_shell_text_buffer(), 160, err ? S.lastError : '');
    }
    // A request that cannot go on: say why (a toast, info().error, the game's NetError), and
    // leave whatever was started.
    function fail(err, text) {
      status(text);
      leaveLocal();
      shellState(ST.FAILED, err, text);
      return false;
    }
    function newCode() {
      const r = new Uint8Array(6);
      if (global.crypto && global.crypto.getRandomValues) global.crypto.getRandomValues(r);
      else for (let i = 0; i < 6; i++) r[i] = Math.floor(Math.random() * 256);
      return Array.from(r, v => CODE_ALPHABET[v % CODE_ALPHABET.length]).join('');
    }
    // a typed code (any case, spaces, dashes) when it is one; a named room as it was given
    const roomOf = s => (CODE_RE.test(normCode(s)) ? normCode(s) : String(s || ''));
    // SIGNALLING FIRST IN LINE (shell/bliss_downloads.js): a poll or post waits for the next free slot of the page's
    // downloads ahead of every file still waiting, so a connection never stalls behind a burst of them
    const sigFetch = (url, init) => fetch(url, Object.assign({ blissPriority: 1e9 }, init));
    async function getJSON(url, init) {
      const r = await sigFetch(url, init);
      let j = null;
      try { j = await r.json(); } catch (e) { j = null; }
      return { status: r.status, ok: r.ok, j };
    }
    async function resolveSignal() {
      if (resolved) return true;
      try {
        const h = await getJSON(configured + '/health');
        if (h.ok && h.j && h.j.ok) { resolved = true; return true; }
      } catch (e) { /* unreachable */ }
      if (!global.BLISS_STATIC) {
        try {
          const d = await getJSON('/api/signal?room=probe&since=0');
          if (d.j && typeof d.j.n === 'number') {
            signalUrl = '/api/signal'; remote = false; resolved = true;
            log(`the co-op server ${configured} cannot be reached: signaling through this dev server instead`);
            return true;
          }
        } catch (e) { /* no dev server either */ }
      }
      return false;
    }

    // ---- signaling ------------------------------------------------------------
    // ONE LOST POST MUST NOT HANG A JOIN (2026-12-07, e2e_hands on c5a61fd3: the joiner's answer never reached
    // the mailbox, nothing sent it again, and the drop-in waited out its 240 s; the dev server had just reaped
    // the page's idle kept-alive sockets as the answer went out). A post is checked (res.ok) and retried with a
    // back-off; one that still fails is thrown to its caller, which says so loudly. Above this, the handshake
    // itself repeats what may have been lost (HANDSHAKE, below), so even a post that "succeeded" into nowhere
    // is recovered.
    // FAULT INJECTION (tests: e2e_signal_faults.js): window.__sigFault = { vanish: { answer: 1 }, fail: { any: 3 } }
    // — 'vanish': the next N posts of that type (or 'any') report success and are never sent (a post lost on
    // the way); 'fail': they throw as a dead connection would (the retry's case). Counts run down as used.
    const SIG_TRIES = 5, SIG_POST_TIMEOUT_MS = 10000;
    function sigFault(t) {
      const F = global.__sigFault;
      if (!F) return '';
      for (const kind of ['vanish', 'fail']) {
        const k = F[kind];
        if (!k) continue;
        for (const key of [t, 'any']) if (k[key] > 0) { k[key]--; return kind; }
      }
      return '';
    }
    async function sigPost(room, msg) {
      const body = { room, msg: { from: S.role === 'host' ? 'h' : S.cid, ...msg } };
      if (remote && S.token) body.token = S.token;        // the host's: a new session's "offer"
      let wait = 250, last = '';
      for (let k = 0; k < SIG_TRIES; k++) {
        if (k) { await new Promise(r => setTimeout(r, wait)); wait = Math.min(4000, wait * 2); }
        const fault = sigFault(msg.t);
        if (fault === 'vanish') { log(`(test) signal post '${msg.t}' to ${room} dropped`); S.stats.sigVanished++; return; }
        const ctl = typeof AbortController !== 'undefined' ? new AbortController() : null;
        const timer = ctl ? setTimeout(() => ctl.abort(), SIG_POST_TIMEOUT_MS) : 0;
        try {
          if (fault === 'fail') throw new Error('(test) injected failure');
          const res = await sigFetch(signalUrl, { method: 'POST', body: JSON.stringify(body), signal: ctl ? ctl.signal : undefined });
          if (res.ok) return;
          last = 'HTTP ' + res.status;
          // refused, not lost (a bad token, a malformed post): asking again gets the same answer
          if (res.status >= 400 && res.status < 500 && res.status !== 408 && res.status !== 429) break;
        } catch (e) { last = ctl && ctl.signal.aborted ? `no answer in ${SIG_POST_TIMEOUT_MS} ms` : e.message; }
        finally { if (timer) clearTimeout(timer); }
        S.stats.sigRetries++;
        log(`signal post '${msg.t}' to ${room} failed (${last})${k + 1 < SIG_TRIES ? `; again in ${wait} ms` : ''}`);
      }
      throw new Error(`signal post '${msg.t}' to ${room} failed ${SIG_TRIES} times (${last})`);
    }
    // a post whose loss the handshake recovers from (HANDSHAKE): its failure is said, loudly, not thrown
    const sigSend = (room, msg) => sigPost(room, msg).catch(e => console.error('[net] ' + e.message));
    // THE PROJECT'S SERVER NO LONGER HAS A ROOM WE POLL (it restarted, or the room expired). A
    // joiner still waiting for its host's offer is told the game has gone; a host whose own room
    // went opens a new one and shows the new code (the players already in are peer to peer and
    // notice nothing).
    function roomGone(room) {
      if (S.role === 'joiner' && S.up && !S.up.dc) {
        fail(ERR.NO_ANSWER, 'That game has closed — ask the host for a new code');
      } else if (S.role === 'host' && room === S.room && remote && !S.reopening) {
        S.reopening = true;
        (async () => {
          try {
            const r = await getJSON(signalUrl + '/open', { method: 'POST', body: JSON.stringify({ build: build() }) });
            if (S.role !== 'host') return;
            if (!r.ok || !r.j || !r.j.code) throw new Error('refused');
            sigForget(S.room);
            S.room = S.code = r.j.code; S.token = r.j.token; S.players = 0;
            adoptIce(r.j);
            await sigPost(S.room, { t: 'offer', open: 1 });
            sigListen(S.room, S.onHello);
            hostCount();
            shellState(ST.HOSTING, ERR.OK, '');
            status(`The co-op server lost the room — the room code is now ${S.room}`);
          } catch (e) {
            if (S.role !== 'host') return;
            sigForget(S.room);
            shellState(ST.FAILED, ERR.NO_SERVER, "The co-op server lost this game's code — new players can't join (players already in play on)");
            status(S.lastError);
          } finally { S.reopening = false; }
        })();
      }
    }
    // the host tells the project's server how many are in (its "full" for a 5th)
    function hostCount() {
      if (!remote || S.role !== 'host' || !S.token) return;
      const n = Math.min(MAX_SLOTS, 1 + [...S.conns.values()].filter(c => c.state !== 'gone').length);
      if (n === S.players) return;
      S.players = n;
      sigFetch(signalUrl + '/state', { method: 'POST', body: JSON.stringify({ code: S.code, token: S.token, players: n }) })
        .then(res => res.json()).then(adoptIce).catch(() => {});   // (fresh relay credentials, for the next joiner)
    }
    function sigListen(room, handler) {
      S.polls.set(room, { seen: 0, handler });
      if (!S.pollTimer) S.pollTimer = setInterval(sigPollAll, 300);
    }
    function sigForget(room) { S.polls.delete(room); }
    let polling = false;
    // A POLL THAT HANGS MUST NOT STOP POLLING (2026-12-03). With no timeout, one request that never answers
    // (a server killed mid-session, a pooled connection to it reused) kept `polling` set for good: no poll ran
    // again, and a joiner waiting on a room that had gone was never told. Each poll gives up after a timeout,
    // and the next one, 300 ms on, asks again.
    // THE TIMEOUT BACKS OFF (2026-12-03, e2e_coop4 hung with a fixed 2 s): a slow answer is not a dead one. A
    // loaded dev server (4 pages, 10-30 MB packages and snapshots through it) or a page's connections busy
    // with its own downloads (a fetch waits for one, on the timer) answered every poll in > 2 s; each was
    // aborted, none got through, and the host never heard its joiners again. It starts at POLL_TIMEOUT_MS,
    // doubles on each poll given up, to POLL_TIMEOUT_MAX_MS, and is back at the start after an answer.
    const POLL_TIMEOUT_MS = 5000, POLL_TIMEOUT_MAX_MS = 30000;
    let pollTimeout = POLL_TIMEOUT_MS;
    // A HOST WAITING ALONE POLLS SLOWLY (docs/signaling.md: what a room costs a project's server). Its main box only
    // ever brings hellos, which a joiner repeats every 1.5 s, so while no joiner is being connected it is read every
    // IDLE_POLL_MS, not every 300 ms; every joiner's own box, and a joiner's polls, keep the short beat.
    const IDLE_POLL_MS = 1200;
    const hostIdle = room => S.role === 'host' && room === S.room && ![...S.conns.values()].some(c => c.state === 'connecting');
    async function sigPollAll() {
      if (polling) return;
      polling = true;
      try {
        for (const [room, p] of [...S.polls]) {
          if (hostIdle(room) && p.asked && performance.now() - p.asked < IDLE_POLL_MS) continue;
          p.asked = performance.now();
          const ctl = typeof AbortController !== 'undefined' ? new AbortController() : null;
          const wait = pollTimeout;
          const timer = ctl ? setTimeout(() => ctl.abort(), wait) : 0;
          try {
            const res = await sigFetch(`${signalUrl}?room=${encodeURIComponent(room)}&since=${p.seen}`, ctl ? { signal: ctl.signal } : undefined);
            const j = await res.json();
            if (timer) clearTimeout(timer);
            pollTimeout = POLL_TIMEOUT_MS;                      // it answered: back to the short wait
            if (j && j.gone) { roomGone(room); continue; }   // the project's server no longer has the room
            if (typeof j.n !== 'number') continue;
            if (j.n < p.seen) { p.seen = 0; continue; }   // the room was wiped under us
            p.seen = j.n;
            p.at = performance.now();                           // read (NO ANSWER, OR OUR OWN STALL? in join)
            const me = S.role === 'host' ? 'h' : S.cid;
            for (const m of j.msgs || []) if (m && m.from !== me && S.polls.has(room)) await p.handler(m);
          } catch (e) {
            if (ctl && ctl.signal.aborted) {
              pollTimeout = Math.min(POLL_TIMEOUT_MAX_MS, pollTimeout * 2);
              log('signal poll: no answer in ' + wait + ' ms (the next waits ' + pollTimeout + ' ms)');
            } else log('signal poll: ' + e.message);
          }
          finally { if (timer) clearTimeout(timer); }
        }
      } finally { polling = false; }
    }
    function sigStopAll() {
      S.polls.clear();
      if (S.pollTimer) clearInterval(S.pollTimer);
      S.pollTimer = 0;
    }

    // HANDSHAKE (2026-12-07). Each side keeps what it said (its description, its ICE candidates) and says it
    // again until a channel opens, so any one message lost on the way only delays a join:
    //   * a side's ICE goes out only AFTER its own description has been posted: the host's offer wipes the
    //     sub-room (an ICE posted first was wiped with it), and a joiner's candidate read before its answer
    //     cannot be added (the host had no remote description yet; the error was swallowed);
    //   * the host offers again (the same offer, then its ICE) every HANDSHAKE_MS until it hears an answer
    //     and the channel opens, up to HANDSHAKE_REOFFERS times — as a 'reoffer', which the mailbox does NOT
    //     wipe on: a reader notices a wipe only when the count drops below what it has read, and a wiped room
    //     that refills past that before its next poll hid the new offer (or the answer) from it;
    //   * a joiner that has answered and has no channel HANDSHAKE_MS later posts its answer and ICE again; a
    //     repeated offer (the host did not hear it) is answered again the same way; after HANDSHAKE_RESENDS
    //     repeats it starts over: a new connection under a NEW client id (so a fresh sub-room, nothing of the
    //     last attempt in it), its hellos again, naming the id it replaces ('prev'), which the host lets go;
    //   * the host ignores an answer it already has, and both ends ignore an ICE candidate they already have
    //     (and keep one heard before the description it needs, for after it).
    // Bound: a join that loses any one signaling message completes within HANDSHAKE_MS (+ one poll) of when it
    // would have. (A host alone reads its main box every IDLE_POLL_MS, so its first hello may wait up to 1.2 s more.) A throw while answering is said loudly ('[net] answering the host's offer failed') and starts
    // over, so a lost post and a failed answer are told apart in the console.
    const HANDSHAKE_MS = 6000, HANDSHAKE_REOFFERS = 5, HANDSHAKE_RESENDS = 2, HANDSHAKE_RESTARTS = 4;
    // side: a host conn or the joiner's up — { sub, ice: [] (ours), said: false (our description posted),
    // seen: Set (theirs), early: [] (theirs before our remote description) }
    function makePC(room, side) {
      const pc = new RTCPeerConnection({ iceServers });
      side.sub = room; side.ice = []; side.said = false; side.seen = new Set(); side.early = [];
      pc.onicecandidate = e => {
        if (!e.candidate) return;
        side.ice.push(e.candidate);
        if (side.said && side.pc === pc) sigSend(room, { t: 'ice', c: e.candidate, att: side.att | 0 });
      };
      return pc;
    }
    // our description, then every ICE candidate we have (a first time, or again)
    async function sayAll(side, desc) {
      await sigPost(side.sub, desc);
      side.said = true;
      for (const c of side.ice) sigSend(side.sub, { t: 'ice', c, att: side.att | 0 });
    }
    async function theirIce(side, c) {
      const key = c && (c.candidate + '|' + c.sdpMid + '|' + c.sdpMLineIndex);
      if (!key || side.seen.has(key)) { S.stats.dupIce++; return; }
      if (!side.pc.remoteDescription) { side.early.push(c); return; }
      side.seen.add(key);
      await side.pc.addIceCandidate(c).catch(e => log('ICE candidate refused: ' + e.message));
    }
    async function earlyIce(side) {
      const q = side.early; side.early = [];
      for (const c of q) await theirIce(side, c);
    }

    // ---- engine plumbing ----------------------------------------------------------
    // Feed queued packets, in order, stopping at the first the engine defers.
    // A queue also holds { clear: slot } markers: "that slot's resync is done". A clear
    // wipes what we heard from the slot, so it must run AFTER every packet that slot sent
    // from its bad timeline, and those can still be waiting here (binary is queued, control
    // is handled at once). In the queue it lands exactly behind them.
    function feed(q) {
      while (q.length) {
        const b = q[0];
        if (b.clear !== undefined) { M._bliss_net_desync_clear(b.clear); q.shift(); continue; }
        M.HEAPU8.set(b, M._bliss_net_in_buffer());
        if (M._bliss_net_packet_in(b.length) < 0) return;   // deferred: try again next frame
        q.shift();
      }
    }
    function drainOutbox() {
      const out = [];
      const n = M._bliss_net_out_count();
      for (let i = 0; i < n; i++) {
        const p = M._bliss_net_out_ptr(i), l = M._bliss_net_out_len(i);
        out.push(M.HEAPU8.slice(p, p + l));
      }
      if (n) M._bliss_net_out_clear();
      return out;
    }
    function sendJSON(dc, o) { if (dc && dc.readyState === 'open') dc.send(JSON.stringify(o)); }
    // the ticks one frame at this page's pace brings in (its smoothed frame time × sim_hz), at most a second's
    function frameSlack() {
      const hz = M._bliss_sim_hz ? M._bliss_sim_hz() : 30;
      return Math.min(hz, Math.ceil(((S.frameMs || 16) / 1000) * hz));
    }
    // the host's sends to one joiner, in order, never more than SEND_HIGH in the channel
    // (a transport without bufferedAmount, an adopted channel, simply never waits)
    const buffered = dc => dc.bufferedAmount || 0;
    function connSend(conn, item) {            // a Uint8Array, or a string (a control message)
      const dc = conn.dc;
      if (!dc || dc.readyState !== 'open') return;
      if (!conn.outq.length && buffered(dc) < SEND_HIGH) { dc.send(item); return; }
      conn.outq.push(item);
      conn.queued += item.length;
      if (conn.queued > S.stats.queuedPeak) S.stats.queuedPeak = conn.queued;
    }
    function connFlush(conn) {
      const dc = conn.dc;
      if (!dc || dc.readyState !== 'open') return;
      let k = 0;
      while (k < conn.outq.length && buffered(dc) < SEND_HIGH) { const it = conn.outq[k++]; conn.queued -= it.length; dc.send(it); }
      if (k) conn.outq.splice(0, k);
    }
    const sendCtl = (conn, o) => connSend(conn, JSON.stringify(o));
    // THE PACKAGE AS A DELTA (docs/networking.md ▸ The package ▸ Delta): to a joiner whose
    // baseline (the published scene as it built it, its id in its hello) is ours, the world as what
    // play changed; to any other, the whole snapshot
    // (window.BLISS_NO_DELTA on a joiner asks for the whole package: tests comparing the two)
    const baselineId = () => (M._bliss_net_baseline_id && !global.BLISS_NO_DELTA ? u8s(M._bliss_net_baseline_id()) : '');
    function sendPackage(conn, resync) {
      const delta = !!(conn.base && M._bliss_net_package_write_delta && conn.base === baselineId());
      const len = delta ? M._bliss_net_package_write_delta(conn.slot, resync ? 1 : 0, 1)
                        : M._bliss_net_package_write(conn.slot, resync ? 1 : 0);
      if (len <= 0) { log('package write failed for slot ' + conn.slot); return false; }
      const p = M._bliss_net_package_ptr();
      const bytes = M.HEAPU8.slice(p, p + len);
      const isDelta = !!(M._bliss_net_package_delta && M._bliss_net_package_delta());
      sendCtl(conn, { t: 'pkg', total: len, slot: conn.slot, resync: resync ? 1 : 0,
                      base: M._bliss_net_package_base(), delta: isDelta ? 1 : 0 });
      for (let o = 0; o < len; o += CHUNK) connSend(conn, bytes.subarray(o, Math.min(o + CHUNK, len)));
      S.stats.lastPackage = { bytes: len, delta: isDelta, raw: M._bliss_net_package_raw_bytes ? M._bliss_net_package_raw_bytes() : 0 };
      if (delta && !isDelta) log('package: the delta was not smaller, sent whole');
      return true;
    }

    // ================================ HOST =========================================
    function slotFree(s) {
      for (const c of S.conns.values()) if (c.slot === s) return false;
      return !(M._bliss_net_active() && (M._bliss_net_member(s) || M._bliss_net_pending()));
    }
    function hostConn(cid) {
      return { cid, slot: 0, pc: null, dc: null, state: 'connecting', inq: [], resyncing: false,
               outq: [], queued: 0, born: performance.now(), heard: performance.now() };
    }

    function keepalive() {
      if (S.kaTimer) return;
      S.kaTimer = setInterval(() => {
        if (S.role === 'host') { for (const c of S.conns.values()) if (c.state !== 'connecting' && c.state !== 'gone') { connFlush(c); sendCtl(c, { t: 'ka' }); } }   // 'waiting' too
        else if (S.role === 'joiner' && S.up) sendJSON(S.up.dc, { t: 'ka' });
      }, KEEPALIVE_MS);
    }

    // the offer (again: HANDSHAKE), then its ICE; the sub-room is listened to once the offer has wiped it
    // (before, it can still hold a former attempt's messages)
    function hostOffer(conn, again) {
      sayAll(conn, { t: again ? 'reoffer' : 'offer', sdp: conn.pc.localDescription, att: conn.att })
        .then(() => {
          if (conn.state === 'gone' || S.polls.has(conn.sub)) return;
          sigListen(conn.sub, async r => {
            if (conn.state === 'gone') return;
            if (r.att !== undefined && (r.att | 0) !== conn.att) return;     // a former attempt's
            if (r.t === 'answer') {
              if (conn.pc.remoteDescription) { S.stats.dupAnswers++; return; }   // heard already: it says it again until a channel opens
              try { await conn.pc.setRemoteDescription(r.sdp); }
              catch (e) { console.error(`[net] the answer from joiner ${conn.cid} could not be used: ${e.name}: ${e.message}`); return; }
              await earlyIce(conn);
            } else if (r.t === 'ice') await theirIce(conn, r.c);
          });
        })
        .catch(e => console.error('[net] ' + e.message));
    }
    // a connection that never opened, let go quietly: it has no slot (slot 0 is ours) and nothing in the engine
    function hostForget(conn) {
      conn.state = 'gone';
      if (S.conns.get(conn.cid) === conn) S.conns.delete(conn.cid);
      if (conn.sub) sigForget(conn.sub);
      try { conn.dc && conn.dc.close(); } catch {}
      try { conn.pc && conn.pc.close(); } catch {}
      hostCount();
    }
    function hostHandshake() {
      const now = performance.now();
      for (const c of S.conns.values()) {
        if (c.state !== 'connecting' || (c.dc && c.dc.readyState === 'open') || !c.offerAt) continue;
        if (now - c.offerAt < HANDSHAKE_MS || c.reoffers >= HANDSHAKE_REOFFERS) continue;
        c.reoffers++; c.offerAt = now; S.stats.reoffers++;
        log(`no channel to joiner ${c.cid} yet: offering again (${c.reoffers}/${HANDSHAKE_REOFFERS})`);
        hostOffer(c, true);
      }
    }
    function hsStart() {
      if (S.hsTimer) return;
      S.hsTimer = setInterval(() => { if (S.role === 'host') hostHandshake(); else if (S.role === 'joiner') joinHandshake(); }, 1000);
    }

    // HOST: `room` "" = a fresh code (the project's server makes it; on the dev server, this page).
    async function host(room) {
      if (S.role !== 'idle') return false;
      S.role = 'host'; S.phase = 'opening'; S.code = ''; S.token = ''; S.players = 1;
      shellState(ST.OPENING, ERR.OK, '');
      if (!await resolveSignal())
        return fail(ERR.NO_SERVER, "The co-op server can't be reached — check the connection and try again");
      if (remote) {
        let r;
        try { r = await getJSON(signalUrl + '/open', { method: 'POST', body: JSON.stringify({ build: build() }) }); }
        catch (e) { return fail(ERR.NO_SERVER, "The co-op server can't be reached — check the connection and try again"); }
        if (!r.ok || !r.j || !r.j.code)
          return fail(ERR.NO_SERVER, r.status === 429 || r.status === 503 ? 'The co-op server is busy — try again in a minute'
                                                                         : `The co-op server refused (${r.status})`);
        room = r.j.code; S.token = r.j.token;
        adoptIce(r.j);
      } else room = room ? roomOf(room) : newCode();
      if (S.role !== 'host') return false;                 // left while asking
      S.room = room; S.code = room; S.phase = 'hosting';
      keepalive();
      // a new host = a new session: wipe the room's stale hellos (the server wipes on 'offer')
      try { await sigPost(room, { t: 'offer', open: 1 }); }
      catch (e) { console.error('[net] ' + e.message); return fail(ERR.NO_SERVER, "The co-op server can't be reached — check the connection and try again"); }
      sigListen(room, S.onHello = async m => {
        if (m.t !== 'hello' || !m.cid) return;
        // a joiner starting over under a new id (HANDSHAKE): the connection it gave up on goes
        const prev = m.prev && S.conns.get(m.prev);
        if (prev && prev.state === 'connecting' && !(prev.dc && prev.dc.readyState === 'open')) {
          log(`joiner ${m.prev} starts its handshake over as ${m.cid} (attempt ${m.att | 0})`);
          hostForget(prev);
        }
        const old = S.conns.get(m.cid);
        if (old) {
          // a joiner starting its handshake over (HANDSHAKE): a newer attempt replaces a connection still connecting
          const open = old.dc && old.dc.readyState === 'open';
          if (!((m.att | 0) > (old.att | 0) && old.state === 'connecting' && !open)) return;
          log(`joiner ${m.cid} starts its handshake over (attempt ${m.att | 0})`);
          hostForget(old);
        }
        // ANOTHER BUILD: its package would be refused after the whole download; say so now
        if (m.build && m.build !== build()) { sigSend(`${S.room}-${m.cid}`, { t: 'version', build: build() }); return; }
        const conn = hostConn(m.cid);
        conn.att = m.att | 0;
        conn.base = typeof m.base === 'string' ? m.base : '';   // its baseline id: a delta package if it is ours
        S.conns.set(m.cid, conn);
        hostCount();
        const sub = `${S.room}-${m.cid}`;
        conn.pc = makePC(sub, conn);
        conn.pc.onconnectionstatechange = () => {
          if (conn.pc.connectionState === 'failed' || conn.pc.connectionState === 'closed') hostDrop(conn, 'lost connection');
        };
        conn.dc = conn.pc.createDataChannel('bliss', { ordered: true });
        hostWire(conn);
        try {
          const offer = await conn.pc.createOffer();
          await conn.pc.setLocalDescription(offer);
        } catch (e) {
          console.error(`[net] making the offer for joiner ${m.cid} failed: ${e.name}: ${e.message}`);
          hostForget(conn);
          return;
        }
        conn.offerAt = performance.now(); conn.reoffers = 0;
        hostOffer(conn);
      });
      hsStart();
      shellState(ST.HOSTING, ERR.OK, '');
      status(`Hosting — room code ${room}: joiners drop in to your running game`);
      return true;
    }

    // An already-open channel from another transport (Photon): treat it as a joiner.
    function hostAdopt(chan) {
      if (S.role !== 'host') { S.role = 'host'; S.phase = 'hosting'; }
      keepalive();
      const conn = hostConn('adopt-' + rid());
      conn.dc = chan;
      S.conns.set(conn.cid, conn);
      hostWire(conn);
      if (chan.readyState === 'open') hostAccept(conn);
    }

    function hostWire(conn) {
      const dc = conn.dc;
      dc.binaryType = 'arraybuffer';
      dc.bufferedAmountLowThreshold = SEND_LOW;
      dc.onbufferedamountlow = () => connFlush(conn);
      dc.onopen = () => { conn.heard = performance.now(); hostAccept(conn); };   // silence counts from open
      dc.onclose = () => hostDrop(conn, 'disconnected');
      dc.onmessage = e => {
        conn.heard = performance.now();
        if (typeof e.data === 'string') { hostControl(conn, JSON.parse(e.data)); return; }
        if (!live(conn)) return;
        const bytes = new Uint8Array(e.data);
        // relay first, verbatim, to every other joiner — the star's whole job
        for (const o of S.conns.values())
          if (o !== conn && live(o) && o.dc.readyState === 'open') {
            connSend(o, bytes); S.stats.relayed++;
          }
        conn.inq.push(bytes);
        // ...and into our engine NOW (2026-11-30). Fed only after the next frame, an input that
        // came while we were stalled sat unread through that frame and stalled it too: a whole
        // frame per hop, and lockstep ran at ~10 ticks/s with four pages (tests/probe_coop_rate.js)
        if (M._bliss_net_active()) feed(conn.inq);
      };
    }

    // a joiner that has its package and hears the stream
    const live = c => c.state === 'spectator' || c.state === 'admitting' || c.state === 'member';
    // joiners on the way in (a package sent, not yet in the engine's roster): the engine counts
    // them as present, so a pause made alone ends and no new one holds (a pause holds only alone)
    function reportArriving() {
      if (!M._bliss_net_shell_arriving) return;
      let n = 0;
      for (const c of S.conns.values()) if (c.state === 'spectator' || c.state === 'admitting') n++;
      M._bliss_net_shell_arriving(n);
    }

    function hostAccept(conn) {
      if (conn.state !== 'connecting' && conn.state !== 'waiting') return;
      if (!conn.slot) {
        let slot = 0;
        for (let s = 1; s < MAX_SLOTS && !slot; s++) if (slotFree(s)) slot = s;
        if (!slot) { sendJSON(conn.dc, { t: 'full' }); conn.state = 'gone'; try { conn.dc.close(); } catch {} return; }
        conn.slot = slot;
      }
      // The session opens lazily, over the game exactly as it is: no reload, no clock reset.
      if (!M._bliss_net_active() && !M._bliss_net_host(delay)) { status('Could not open the session'); return; }
      // Never between a scene request (a room loading or unloading) and its performance: the
      // world would not have the change yet, and nothing would ever give it to the joiner.
      // The engine holds its tick meanwhile; this tries again every frame (hostPump).
      if (M._bliss_net_scene_hold()) { conn.state = 'waiting'; return; }
      // The package must be the cut between "before" and "after" on the new channel. Packets
      // other joiners sent that are still queued here were relayed before this channel
      // existed, so they go into our ring (and the package) now; our own outbox goes out first.
      for (const c of S.conns.values()) feed(c.inq);
      pumpHostOut();
      // someone is joining: a pause the host made alone ends now, before the package, so the
      // world it carries runs on (a pause holds only alone)
      conn.state = 'spectator';
      reportArriving();
      if (!sendPackage(conn, false)) { hostDrop(conn, 'package failed'); return; }
      S.phase = 'playing';
      if (conn.sub) sigForget(conn.sub);
      status(`A joiner is connecting as Player ${conn.slot + 1}…`);
    }

    function hostControl(conn, m) {
      if (m.t === 'ready' && conn.state === 'spectator') {
        // admit only a joiner that is close behind us; otherwise it will be asked again
        const lag = M._bliss_current_tick() - (m.tick | 0);
        // ...allowing for both pages' frame pace (a frame's worth of ticks each way), at most half a
        // second: the admission tick may then find the joiner a little behind, and the others wait
        // on its first inputs for that long at most
        const hz = M._bliss_sim_hz ? M._bliss_sim_hz() : 30;
        const pace = Math.min(Math.ceil(hz / 2), Math.max(0, m.slack | 0) + frameSlack());
        if (lag <= 2 * M._bliss_net_delay() + 2 + pace) {
          const at = M._bliss_net_admit(conn.slot);
          if (at) { conn.state = 'admitting'; conn.admitAt = at; S.stats.admits++; sendCtl(conn, { t: 'admit', at }); return; }
        }
        sendCtl(conn, { t: 'notyet', tick: M._bliss_current_tick() });
      } else if (m.t === 'resync-ack') {
        // Everything it sent from the bad timeline arrived before this, on this channel,
        // but may still be queued: clear behind it (feed), not now.
        conn.inq.push({ clear: conn.slot });
        feed(conn.inq);
        conn.resyncing = false;
        for (const o of S.conns.values())
          if (o !== conn && live(o)) sendCtl(o, { t: 'resynced', slot: conn.slot });
      } else if (m.t === 'bye') {
        hostDrop(conn, 'left');
      }   // 'ka': nothing to do — hearing it was the point
    }

    function hostDrop(conn, why) {
      if (conn.state === 'gone') return;
      const was = conn.state;
      conn.state = 'gone';
      S.conns.delete(conn.cid);
      hostCount();
      if (conn.sub) sigForget(conn.sub);
      try { conn.dc && conn.dc.close(); } catch {}
      try { conn.pc && conn.pc.close(); } catch {}
      if (S.role !== 'host' || !M._bliss_net_active()) return;
      // Admitted or admitting: the engine speaks for it until its leave executes.
      if (was === 'admitting' || was === 'member' || M._bliss_net_member(conn.slot)) {
        // why, for every peer's peer hook (world_net_leave_reason): a goodbye, or a lost connection
        if (M._bliss_net_drop_reason) M._bliss_net_drop_reason(conn.slot, why === 'left' ? 0 : 1);
        else M._bliss_net_drop(conn.slot);
        S.stats.drops++;
        status(`Player ${conn.slot + 1} ${why}`);
      }
    }

    function pumpHostOut() {
      const out = drainOutbox();
      if (!out.length) return;
      for (const c of S.conns.values()) {
        if (!live(c) || c.dc.readyState !== 'open') continue;
        for (const b of out) connSend(c, b);
      }
    }

    function hostPump() {
      for (const c of S.conns.values()) { connFlush(c); feed(c.inq); }
      if (!M._bliss_net_active()) return;
      pumpHostOut();
      // A PAUSE HOLDS ONLY ALONE (docs/networking.md ▸ Session rules): the engine refuses a hold
      // while anyone is in the roster or on the way in, so there is no pause to tell joiners about
      reportArriving();
      for (const c of S.conns.values())
        if (c.state === 'admitting' && M._bliss_net_member(c.slot)) {
          c.state = 'member';
          status(`Player ${c.slot + 1} joined`);
        }
      for (const c of [...S.conns.values()]) if (c.state === 'waiting') hostAccept(c);
      // a member whose hash disagreed with ours gets our world again (not mid scene request:
      // the mask stays set, so it is simply retried next frame)
      const mask = M._bliss_net_scene_hold() ? 0 : M._bliss_net_desync_mask();
      if (mask) for (const c of S.conns.values())
        if ((mask & (1 << c.slot)) && !c.resyncing &&
            (c.state === 'member' || c.state === 'admitting' || c.state === 'spectator')) {
          pumpHostOut();
          if (sendPackage(c, true)) { c.resyncing = true; S.stats.resyncs++; log(`resyncing Player ${c.slot + 1}`); }
        }
      // nobody here and nobody leaving: back to a one-player game with no input delay
      const now = performance.now();
      const stalled = S.stalled;
      for (const c of [...S.conns.values()]) {
        // (quietly: a connection that never opened has no slot; hostDrop's engine side would read slot 0, ours)
        if (c.state === 'connecting' && now - c.born > 30000) { log(`joiner ${c.cid} never connected`); hostForget(c); }
        else if (c.state !== 'connecting' && !stalled &&
                 now - c.heard > (c.state === 'waiting' || c.state === 'spectator' ? JOIN_GRACE_MS : TIMEOUT_MS))
          hostDrop(c, 'timed out');
      }
      if (!S.conns.size && M._bliss_net_member_count() === 1 && !M._bliss_net_pending()) {
        M._bliss_net_stop();
        S.phase = 'hosting';
        log('session closed: no joiners left (the room stays open)');
      }
    }

    // ================================ JOINER =======================================
    // JOINER: `room` is the code the player typed (any case, spaces and dashes), or a named room.
    async function join(room) {
      if (!room || S.role !== 'idle') return false;
      S.role = 'joiner'; S.phase = 'joining'; S.code = ''; S.token = '';
      shellState(ST.JOINING, ERR.OK, '');
      if (!await resolveSignal())
        return fail(ERR.NO_SERVER, "The co-op server can't be reached — check the connection and try again");
      room = roomOf(room);
      if (remote) {
        if (!CODE_RE.test(room)) return fail(ERR.BAD_CODE, `"${room}" is not a room code — it is six letters and digits`);
        let r;
        try { r = await getJSON(`${signalUrl}/room?code=${encodeURIComponent(room)}&build=${encodeURIComponent(build())}`); }
        catch (e) { return fail(ERR.NO_SERVER, "The co-op server can't be reached — check the connection and try again"); }
        const why = r.j && r.j.error;               // the player's answers are 200s with ok false
        if (why === 'no such room') return fail(ERR.BAD_CODE, `No game has the code ${room} — check it, or ask the host for a new one`);
        if (why === 'full') return fail(ERR.FULL, 'That game is full (4 players)');
        if (why === 'version') return fail(ERR.VERSION, 'That game runs a different version — both players need the same one');
        if (r.ok && r.j && r.j.ok) adoptIce(r.j);
        if (!r.ok || !r.j || !r.j.ok) return fail(ERR.NO_SERVER, r.status === 429 ? 'The co-op server is busy — try again in a minute'
                                                                                : `The co-op server refused (${r.status})`);
      }
      if (S.role !== 'joiner') return false;               // left while looking it up
      S.room = room; S.code = room; S.cid = rid();
      shellState(ST.JOINING, ERR.OK, '');
      keepalive();
      const sub = `${room}-${S.cid}`;
      const up = { pc: null, dc: null, inq: [], recv: null, loaded: false,
                   readyAt: 0, resyncs: 0, heard: performance.now(), att: 0 };
      S.up = up;
      joinConnect(up, sub);
      S.hello = () => sigSend(room, { t: 'hello', cid: S.cid, build: build(), base: baselineId(), att: up.att, prev: up.prev || '' });
      S.hello();
      S.helloTimer = setInterval(S.hello, 1500);
      hsStart();
      // nobody answers: the room's host has gone (a closed tab), or it never existed (the dev path)
      // NO ANSWER, OR OUR OWN STALL? (2026-12-07, e2e_hands on e6318f93: the joiner said "the host didn't answer"
      // with the host's offer waiting in its sub-room, never read: join() ran mid-boot, the page was busy ~30 s,
      // and on waking this timer came before the first poll.) The host is judged silent only once our mailbox
      // has been READ after the deadline and still holds no offer; until then the verdict waits (one poll, 300 ms).
      const deadline = performance.now() + noAnswerMs;
      const noAnswer = () => {
        S.answerTimer = 0;
        if (S.up !== up || up.dc || up.offer) return;
        const p = S.polls.get(up.sub);
        if (p && !(p.at > deadline)) { S.answerTimer = setTimeout(noAnswer, 250); return; }
        fail(ERR.NO_ANSWER, "The host didn't answer — is their game still open?");
      };
      S.answerTimer = setTimeout(noAnswer, noAnswerMs);
      status(`Joining ${room}…`);
      return true;
    }

    // the joiner's connection to the host, a first time or over again (HANDSHAKE)
    function joinConnect(up, sub) {
      if (up.pc) { const old = up.pc; old.ondatachannel = null; old.onconnectionstatechange = null; try { old.close(); } catch {} }
      const pc = up.pc = makePC(sub, up);
      up.offer = ''; up.answer = null; up.answeredAt = 0; up.resends = 0;
      pc.ondatachannel = e => { if (up.pc !== pc) return; up.dc = e.channel; joinWire(up); };
      pc.onconnectionstatechange = () => {
        if (S.up === up && up.pc === pc && (pc.connectionState === 'failed' || pc.connectionState === 'closed') && up.dc)
          fail(ERR.LOST, 'Lost the host — playing on alone');
      };
      sigListen(sub, async m => {
        if (S.up !== up || up.pc !== pc) return;
        if (m.att !== undefined && (m.att | 0) !== up.att) return;     // a former attempt's
        if ((m.t === 'offer' || m.t === 'reoffer') && m.sdp) {
          if (S.helloTimer) { clearInterval(S.helloTimer); S.helloTimer = 0; }
          if (S.answerTimer) { clearTimeout(S.answerTimer); S.answerTimer = 0; }
          if (up.offer === m.sdp.sdp) {                 // offered again: the host has not heard our answer
            if (!up.answer) return;                      // (still making it)
            S.stats.reanswers++; up.answeredAt = performance.now();
            log('the host offered again: answering again');
            sayAll(up, { t: 'answer', sdp: up.answer, att: up.att }).catch(e => console.error('[net] ' + e.message));
            return;
          }
          if (up.offer) { joinRestart(up, 'the host made a different offer'); return; }
          up.offer = m.sdp.sdp;
          try {
            await pc.setRemoteDescription(m.sdp);
            const ans = await pc.createAnswer();
            await pc.setLocalDescription(ans);
          } catch (e) {
            // LOUD (2026-12-07): told apart from an answer lost on the way, which says nothing here
            console.error(`[net] answering the host's offer failed: ${e.name}: ${e.message}`);
            joinRestart(up, 'the answer failed');
            return;
          }
          up.answer = pc.localDescription; up.answeredAt = performance.now();
          await earlyIce(up);
          sayAll(up, { t: 'answer', sdp: up.answer, att: up.att }).catch(e => console.error('[net] ' + e.message));
        } else if (m.t === 'ice') await theirIce(up, m.c);
        else if (m.t === 'version') fail(ERR.VERSION, 'That game runs a different version — both players need the same one');
      });
    }
    function joinRestart(up, why) {
      if (S.up !== up || up.dc) return;
      if (up.att >= HANDSHAKE_RESTARTS) { fail(ERR.NO_ANSWER, "The host didn't answer — is their game still open?"); return; }
      up.att++; S.stats.restarts++;
      up.prev = S.cid;
      S.cid = rid();
      log(`no channel to the host (${why}): starting the handshake over as ${S.cid} (attempt ${up.att})`);
      sigForget(up.sub);
      joinConnect(up, `${S.room}-${S.cid}`);
      if (!S.helloTimer && S.hello) { S.hello(); S.helloTimer = setInterval(S.hello, 1500); }
    }
    function joinHandshake() {
      const up = S.up;
      if (!up || up.dc || !up.answeredAt || performance.now() - up.answeredAt < HANDSHAKE_MS) return;
      if (up.resends < HANDSHAKE_RESENDS) {
        up.resends++; up.answeredAt = performance.now(); S.stats.reanswers++;
        log(`no channel ${HANDSHAKE_MS} ms after answering: answering again (${up.resends}/${HANDSHAKE_RESENDS})`);
        sayAll(up, { t: 'answer', sdp: up.answer, att: up.att }).catch(e => console.error('[net] ' + e.message));
      } else joinRestart(up, `no channel after answering ${up.resends + 1} times`);
    }

    function joinAdopt(chan) {
      S.role = 'joiner'; S.phase = 'joining';
      keepalive();
      S.up = { pc: null, dc: chan, inq: [], recv: null, loaded: false, readyAt: 0, resyncs: 0,
               heard: performance.now() };
      joinWire(S.up);
    }

    function joinWire(up) {
      const dc = up.dc;
      dc.binaryType = 'arraybuffer';
      dc.onopen = () => { log('channel to the host open'); sigStopAll(); up.heard = performance.now(); };
      dc.onclose = () => { if (S.role === 'joiner') fail(ERR.LOST, 'The host is gone — playing on alone'); };
      dc.onmessage = e => {
        up.heard = performance.now();
        if (typeof e.data === 'string') { joinControl(up, JSON.parse(e.data)); return; }
        const bytes = new Uint8Array(e.data);
        if (up.recv) {                         // package chunks, until the declared length
          up.recv.parts.push(bytes);
          up.recv.got += bytes.length;
          if (up.recv.got >= up.recv.total) joinLoad(up);
          return;
        }
        up.inq.push(bytes);
        // into the engine at once, as the host does (an input read a frame late stalls a frame)
        if (up.loaded && M._bliss_net_active()) feed(up.inq);
      };
    }

    function joinControl(up, m) {
      if (m.t === 'pkg') {
        up.recv = { total: m.total, got: 0, parts: [], resync: !!m.resync };
        if (!m.resync) { S.phase = 'loading'; S.joinT = { pkg: performance.now(), bytes: m.total, delta: !!m.delta }; }
      } else if (m.t === 'admit') {
        S.phase = 'admitting';
        if (S.joinT) S.joinT.admit = performance.now();
      } else if (m.t === 'notyet') {
        // still too far behind the host: "ready" goes again soon (not a second later: that second
        // was most of a join's wait once the package itself got quick)
        up.readyAt = performance.now() - READY_EVERY + READY_RETRY;
      } else if (m.t === 'resynced') {
        // The host relayed that slot's bad-timeline packets before this, so they are in
        // up.inq (or still on their way into it): clear behind them, never before.
        up.inq.push({ clear: m.slot | 0 });
        if (up.loaded) feed(up.inq);
      } else if (m.t === 'full') {
        sendJSON(up.dc, { t: 'bye' });
        fail(ERR.FULL, 'That game is full (4 players)');
      } else if (m.t === 'end') {
        fail(ERR.HOST_LEFT, 'The host ended the session — playing on alone');
      } else if (m.t === 'pause') {
        // the host held (or released) its sim: every peer stops with it, this one says why
        S.hostPaused = !!m.on;
        if (M._bliss_net_shell_host_paused) M._bliss_net_shell_host_paused(S.hostPaused ? 1 : 0);
        log(S.hostPaused ? 'the host paused the game' : 'the host resumed');
      }
    }

    function joinLoad(up) {
      const r = up.recv;
      up.recv = null;
      if (!r.resync && S.joinT) S.joinT.got = performance.now();
      const all = new Uint8Array(r.got);
      let o = 0;
      for (const p of r.parts) { all.set(p, o); o += p.length; }
      const dst = M._bliss_net_package_reserve(all.length);
      if (!dst) { sendJSON(up.dc, { t: 'bye' }); fail(ERR.REFUSED, "Couldn't join: the host's world is too large for this build"); return; }
      M.HEAPU8.set(all, dst);
      if (!M._bliss_net_package_load(all.length)) {
        const why = M._bliss_snapshot_error ? u8s(M._bliss_snapshot_error()) : 'refused';
        sendJSON(up.dc, { t: 'bye' });
        if (/another build/.test(why)) fail(ERR.VERSION, 'That game runs a different version — both players need the same one');
        else fail(ERR.REFUSED, "Couldn't load the host's world: " + why);
        return;
      }
      up.loaded = true;
      onWorldReplaced();
      if (r.resync) {
        up.resyncs++;
        sendJSON(up.dc, { t: 'resync-ack' });
        log('resynced from the host');
      } else {
        S.phase = 'catching-up';
        if (S.joinT) { S.joinT.loaded = performance.now(); S.joinT.behind = M._bliss_net_ready_ahead ? M._bliss_net_ready_ahead() : -1; }
        status(`Joined as Player ${M._bliss_net_local_slot() + 1} — catching up…`);
      }
      feed(up.inq);
    }

    function joinPump() {
      const up = S.up;
      const now = performance.now();
      // not yet admitted (loading the package, catching up): the host may be busy writing it,
      // and we may be busy running it, so the same grace the host gives us
      const limit = S.phase === 'playing' || S.phase === 'admitting' ? TIMEOUT_MS : JOIN_GRACE_MS;
      if (!S.stalled && up && up.dc && up.dc.readyState === 'open' && now - up.heard > limit) {
        fail(ERR.LOST, 'Lost the host — playing on alone'); return;
      }
      if (!up || !up.loaded) return;
      feed(up.inq);
      if (!M._bliss_net_active()) return;
      if (up.dc && up.dc.readyState === 'open') for (const b of drainOutbox()) up.dc.send(b);
      else drainOutbox();
      // CAUGHT UP, AT THIS PAGE'S PACE (2026-11-30). Packets are fed as they arrive, so after a frame
      // of F ms about F*hz ticks are waiting even for a page that is keeping up. Judged against
      // input_delay + 1 alone, a joiner whose frames ran long (a 54k-object scene, four pages on one
      // machine) never looked caught up, and spent 10-50 s in catch-up. The slack is told to the
      // host, whose admission check allows for it.
      const slack = frameSlack();
      if (S.phase === 'catching-up' && !up.inq.length &&
          (!M._bliss_net_behind() || (M._bliss_net_ready_ahead && M._bliss_net_ready_ahead() <= M._bliss_net_delay() + 1 + slack))) {
        const now = performance.now();
        if (!up.readyAt || now - up.readyAt > READY_EVERY) {
          up.readyAt = now;
          if (S.joinT && !S.joinT.ready) S.joinT.ready = now;
          sendJSON(up.dc, { t: 'ready', tick: M._bliss_current_tick(), slack });
        }
      }
      if ((S.phase === 'catching-up' || S.phase === 'admitting') && M._bliss_net_local_member()) {
        S.phase = 'playing';
        if (S.joinT) S.joinT.playing = performance.now();
        shellState(ST.PLAYING, ERR.OK, '');
        status(`You are Player ${M._bliss_net_local_slot() + 1}`);
      }
    }

    // ================================ both =========================================
    function leaveLocal() {
      const wasHost = S.role === 'host';
      sigStopAll();
      if (S.kaTimer) { clearInterval(S.kaTimer); S.kaTimer = 0; }
      if (S.helloTimer) { clearInterval(S.helloTimer); S.helloTimer = 0; }
      if (S.answerTimer) { clearTimeout(S.answerTimer); S.answerTimer = 0; }
      if (S.hsTimer) { clearInterval(S.hsTimer); S.hsTimer = 0; }
      S.hello = null;
      // the project's server forgets the room now rather than in half an hour (keepalive: a
      // closing page still sends it)
      if (wasHost && remote && S.token)
        sigFetch(signalUrl + '/close', { method: 'POST', keepalive: true,
                                      body: JSON.stringify({ code: S.code, token: S.token }) }).catch(() => {});
      S.token = ''; S.code = '';
      if (wasHost) {
        for (const c of S.conns.values()) {
          sendJSON(c.dc, { t: 'end' });
          c.state = 'gone';
          try { c.dc && c.dc.close(); } catch {}
          try { c.pc && c.pc.close(); } catch {}
        }
        S.conns.clear();
      }
      const up = S.up;
      S.up = null;
      S.role = 'idle'; S.phase = 'idle';
      if (up) { try { up.dc && up.dc.close(); } catch {} try { up.pc && up.pc.close(); } catch {} }
      if (M._bliss_net_active()) M._bliss_net_stop();
      S.hostPaused = false; S.hostHeld = false;
      if (M._bliss_net_shell_host_paused) M._bliss_net_shell_host_paused(0);
      shellState(ST.IDLE, ERR.OK, '');
    }
    function leave() {
      if (S.role === 'joiner' && S.up) sendJSON(S.up.dc, { t: 'bye' });
      leaveLocal();
    }

    function pump() {
      // OUR OWN STALL: more than a keepalive since the last pump (a long frame, a hidden tab)
      // means the peer's packets are still queued behind this task, unread. Silence is judged
      // next frame, once they have run (LIVENESS, at the top).
      const now = performance.now();
      S.stalled = !!S.pumpAt && now - S.pumpAt > KEEPALIVE_MS;
      // this page's frame time, smoothed: how many ticks a frame at its pace brings in (frameSlack)
      if (S.pumpAt && !S.stalled) S.frameMs = S.frameMs ? S.frameMs * 0.8 + (now - S.pumpAt) * 0.2 : now - S.pumpAt;
      S.pumpAt = now;
      if (S.role === 'host') hostPump();
      else if (S.role === 'joiner') joinPump();
      else if (M._bliss_net_active() && M._bliss_net_out_count()) M._bliss_net_out_clear();   // solo lockstep
    }

    function info() {
      const active = !!M._bliss_net_active();
      const slots = [];
      for (let s = 0; s < MAX_SLOTS; s++) slots.push(active ? !!M._bliss_net_member(s) : s === 0);
      return {
        role: S.role, phase: S.phase, room: S.room,
        slot: active ? M._bliss_net_local_slot() : (S.role === 'joiner' ? -1 : 0),
        active, tick: M._bliss_current_tick(),
        desync: active ? M._bliss_net_desync_tick() : -1,
        members: slots, conns: S.role === 'host' ? [...S.conns.values()].map(c => ({ slot: c.slot, state: c.state })) : [],
        behind: active ? !!M._bliss_net_behind() : false,
        error: S.lastError, stats: { ...S.stats, resyncsHere: S.up ? S.up.resyncs : 0 },
        // the game's view: NetStatus, NetError, the room code; the signaling in use
        status: S.st, errorCode: S.error, code: S.code, signal: remote ? 'server' : 'dev', signalUrl,
        hostPaused: S.role === 'host' ? !!(M._bliss_sim_held && M._bliss_sim_held()) : !!S.hostPaused,
        // a joiner's last join, ms on its own clock: the package's header, all its bytes, loaded,
        // caught up ("ready" sent), admitted, playing; its size, whether a delta, ticks behind at load
        join: S.joinT || null, baseline: baselineId(),
      };
    }

    return { host, join, leave, pump, info, hostAdopt, joinAdopt, get role() { return S.role; }, get phase() { return S.phase; },
             // the shell paces its own asset streaming while this is true (game.html, 2026-11-30): a joiner
             // loading its package or catching up, or a host with a package still going out to one
             get busy() {
               if (S.phase === 'loading' || S.phase === 'catching-up') return true;
               if (S.role === 'host') for (const c of S.conns.values()) if (c.state === 'spectator' && c.outq.length) return true;
               return false;
             } };
  }

  global.BlissNet = { create };
})(typeof window !== 'undefined' ? window : globalThis);
