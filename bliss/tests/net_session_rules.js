// Bliss Engine — the session rules' shell half (node, no browser):  node tests/net_session_rules.js
//
// shell/bliss_net.js driven with fake engines and fake DataChannels (docs/networking.md ▸ Session
// rules):
//   * A PAUSE HOLDS ONLY ALONE (design ruling, 2026-11-29): the host's shell tells its engine how many joiners
//     are on the way in (bliss_net_shell_arriving), BEFORE their package, so a pause the host made
//     alone ends as someone joins; no 'pause' goes to anyone. A joiner still takes a 'pause' from a
//     host that sends one (the flag world_net_host_paused reads).
//   * WHY A PEER LEFT: a goodbye drops its slot with reason 0, a closed channel with reason 1
//     (bliss_net_drop_reason: the reason rides in the leave command, to every peer's hook)
//   * THE HOST LEAVING: a joiner gets NET_ERR_HOST_LEFT (not "lost"), its pause flag cleared
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');

let failed = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.log('  FAIL — ' + m); failed++; };
const check = (c, m) => (c ? ok(m) : bad(m));

const src = fs.readFileSync(path.join(__dirname, '..', 'shell', 'bliss_net.js'), 'utf8');
const sandbox = { console, setInterval: () => 0, clearInterval: () => {}, setTimeout: () => 0, clearTimeout: () => {},
                  performance: { now: () => 0 }, fetch: async () => ({ json: async () => ({}) }), Math, JSON, Uint8Array,
                  ArrayBuffer, TextEncoder };
sandbox.globalThis = sandbox;
vm.createContext(sandbox);
vm.runInContext(src, sandbox);

function engine() {
  const M = {
    HEAPU8: new Uint8Array(4096), held: 0, drops: [], hostPausedFlag: -1, st: 0, err: 0,
    _bliss_net_in_buffer: () => 2048, _bliss_net_packet_in: () => 1, _bliss_net_desync_clear: () => {},
    // slots are free while joiners are accepted; members once they are in (so a leave is dropped)
    members: 0, _bliss_net_active: () => 1, _bliss_net_member: () => M.members, _bliss_net_pending: () => 0, _bliss_net_host: () => 1,
    _bliss_net_scene_hold: () => 0, _bliss_net_delay: () => 2, _bliss_net_package_write: () => 64, _bliss_net_package_ptr: () => 0,
    _bliss_net_package_base: () => 0, _bliss_net_package_reserve: () => 0, _bliss_net_package_load: () => 1,
    _bliss_net_out_count: () => 0, _bliss_net_out_clear: () => {}, _bliss_net_behind: () => 0, _bliss_net_local_slot: () => 1,
    _bliss_net_local_member: () => 0, _bliss_net_member_count: () => 3, _bliss_net_desync_mask: () => 0, _bliss_current_tick: () => 0,
    _bliss_net_stop: () => {}, _bliss_net_desync_tick: () => -1,
    _bliss_sim_held: () => M.held,
    _bliss_net_drop: s => M.drops.push([s, 'old']),
    _bliss_net_drop_reason: (s, r) => M.drops.push([s, r]),
    _bliss_net_shell_host_paused: on => { M.hostPausedFlag = on; },
    // the engine's side of a pause holding only alone: anyone arriving releases a hold
    arriving: 0, order: [],
    _bliss_net_shell_arriving: n => { M.arriving = n; if (n > 0 && M.held) { M.held = 0; M.order.push('released'); } },
    _bliss_net_shell_state: (st, err) => { M.st = st; M.err = err; },
    _bliss_net_shell_code_buffer: () => 3000, _bliss_net_shell_text_buffer: () => 3100,
  };
  return M;
}
const chan = () => ({ readyState: 'open', binaryType: '', bufferedAmount: 0, sent: [], send(x) { this.sent.push(x); }, close() { if (this.onclose) this.onclose(); } });
const ctl = c => c.sent.filter(x => typeof x === 'string').map(x => JSON.parse(x)).filter(m => m.t !== 'ka');

// ---- the host ----
const H = engine();
const host = sandbox.BlissNet.create({ Module: H, log: () => {}, status: () => {} });
const C = chan(), D = chan();
H.held = 1;                                // the host paused alone: a real hold
host.pump();
check(H.held === 1 && H.arriving === 0, 'alone: the hold stands, nobody arriving');
const csend = C.send.bind(C);
C.send = x => { H.order.push(typeof x === 'string' ? JSON.parse(x).t : 'bytes'); csend(x); };
host.hostAdopt(C);                         // slot 1, its package out
check(H.held === 0 && H.order[0] === 'released' && H.order.indexOf('pkg') > 0,
      `someone joining releases the hold before their package (${H.order.slice(0, 3).join(', ')})`);
host.hostAdopt(D);                         // slot 2
host.pump();
check(H.arriving === 2, `both joiners reported on their way in (${H.arriving})`);
H.held = 1; host.pump();                   // (an engine would refuse this; the shell says nothing either way)
check(![C, D].some(c => ctl(c).some(m => m.t === 'pause')), "no 'pause' goes to a joiner: nobody's pause stops the others");
H.held = 0;
check(host.info().hostPaused === false, "the host's info: not paused");
H.members = 1;                              // they are in now
C.onmessage({ data: JSON.stringify({ t: 'bye' }) });
D.close();
check(JSON.stringify(H.drops.filter(d => d[0] !== 3)) === JSON.stringify([[1, 0], [2, 1]]),
      `a goodbye drops slot 1 with reason 0, a closed channel slot 2 with reason 1 (${JSON.stringify(H.drops)})`);
host.pump();
check(H.arriving === 0, 'both gone: nobody arriving, so a pause holds again');

// ---- a joiner ----
const J = engine();
const joiner = sandbox.BlissNet.create({ Module: J, log: () => {}, status: () => {} });
J._bliss_net_package_reserve = () => 100;
const U = chan();
joiner.joinAdopt(U);
U.onmessage({ data: JSON.stringify({ t: 'pkg', total: 4, slot: 1, resync: 0 }) });
U.onmessage({ data: new Uint8Array([1, 2, 3, 4]).buffer });
U.onmessage({ data: JSON.stringify({ t: 'pause', on: 1 }) });
check(J.hostPausedFlag === 1 && joiner.info().hostPaused === true, "a host that still sends 'pause' 1: the joiner's engine flag (world_net_host_paused) and info say so");
U.onmessage({ data: JSON.stringify({ t: 'pause', on: 0 }) });
check(J.hostPausedFlag === 0 && joiner.info().hostPaused === false, "'pause' 0: cleared");
U.onmessage({ data: JSON.stringify({ t: 'pause', on: 1 }) });
U.onmessage({ data: JSON.stringify({ t: 'end' }) });
check(J.st === 5 && J.err === 8 && J.hostPausedFlag === 0 && joiner.info().role === 'idle',
      'the host ended the session: NET_FAILED, NET_ERR_HOST_LEFT (not "lost"), the pause flag cleared');

console.log(failed ? `NET SESSION RULES: ${failed} FAILED` : 'NET SESSION RULES: ALL PASS');
process.exit(failed ? 1 : 0);
