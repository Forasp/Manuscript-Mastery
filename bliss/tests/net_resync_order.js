// Bliss Engine — the resync clear lands AFTER the packets it covers (node, no browser).
//
//   node tests/net_resync_order.js
//
// shell/bliss_net.js queues binary packets for the next frame's feed but handles a control
// message the moment it arrives. A resync's clear ("forget what slot s told you") is a
// control message ('resync-ack' at the host, 'resynced' at a joiner) that follows slot s's
// bad-timeline packets on the same ordered channel, so a clear handled at once could run
// BEFORE those packets were fed, and the next feed tripped the desync tripwire all over
// again (e2e_dropin step (g), on a slow machine: frames paused while messages kept coming).
// This drives BlissNet with a fake engine and a fake DataChannel and checks the ORDER the
// engine sees: every packet ahead of the clear on the channel is fed before the clear, at
// the host and at a joiner, including behind a packet the engine defers.
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');

let failed = 0;
const ok = m => console.log('  ok — ' + m);
const bad = m => { console.log('  FAIL — ' + m); failed++; };

const src = fs.readFileSync(path.join(__dirname, '..', 'shell', 'bliss_net.js'), 'utf8');
const sandbox = { console, setInterval: () => 0, clearInterval: () => {}, performance: { now: () => 0 },
                  fetch: async () => ({ json: async () => ({}) }), Math, JSON, Uint8Array, ArrayBuffer };
sandbox.globalThis = sandbox;
vm.createContext(sandbox);
vm.runInContext(src, sandbox);

// The engine, as bliss_net.js sees it: packets are one byte (their id), recorded in order.
function fakeEngine(defer) {
  const seen = [];
  const deferred = new Set(defer || []);
  const M = {
    HEAPU8: new Uint8Array(1 << 12),
    _bliss_net_in_buffer: () => 0,
    _bliss_net_packet_in: () => {
      const id = M.HEAPU8[0];
      if (deferred.has(id)) { deferred.delete(id); return -1; }   // "give it back later"
      seen.push('pkt ' + id); return 1;
    },
    _bliss_net_desync_clear: s => seen.push('clear ' + s),
    _bliss_net_active: () => 1, _bliss_net_member: () => 0, _bliss_net_pending: () => 0,
    _bliss_net_host: () => 1, _bliss_net_scene_hold: () => 0, _bliss_net_delay: () => 2,
    _bliss_net_package_write: () => 2, _bliss_net_package_ptr: () => 100, _bliss_net_package_base: () => 0,
    _bliss_net_package_reserve: () => 100, _bliss_net_package_load: () => 1,
    _bliss_net_out_count: () => 0, _bliss_net_out_clear: () => {}, _bliss_net_behind: () => 0,
    _bliss_net_local_slot: () => 2, _bliss_net_local_member: () => 1, _bliss_net_member_count: () => 2,
    _bliss_net_desync_mask: () => 0, _bliss_current_tick: () => 0, _bliss_net_drop: () => {},
    _bliss_net_stop: () => {}, _bliss_net_desync_tick: () => -1,
  };
  return { M, seen };
}
const chan = () => ({ readyState: 'open', binaryType: '', sent: [], send(b) { this.sent.push(b); }, close() {} });
const bin = id => new Uint8Array([id]).buffer;
const str = o => JSON.stringify(o);

function expectOrder(label, seen, want) {
  const got = seen.join(', ');
  if (got === want.join(', ')) ok(`${label}: ${got}`);
  else bad(`${label}: engine saw [${got}], want [${want.join(', ')}]`);
}

// ---- a joiner: B's packets (relayed by the host), then the host's 'resynced' for B ----------
{
  const { M, seen } = fakeEngine();
  const net = sandbox.BlissNet.create({ Module: M, log: () => {}, status: () => {} });
  const dc = chan();
  net.joinAdopt(dc);
  dc.onmessage({ data: str({ t: 'pkg', total: 2, slot: 2, resync: 0 }) });
  dc.onmessage({ data: new Uint8Array([0, 0]).buffer });         // the join package, loaded
  // no frame in between: the messages arrive while the page draws nothing
  dc.onmessage({ data: bin(7) });
  dc.onmessage({ data: bin(8) });
  dc.onmessage({ data: str({ t: 'resynced', slot: 1 }) });
  dc.onmessage({ data: bin(9) });                                // B's first packet after its resync
  net.pump();
  expectOrder('joiner: clear after the bad packets ahead of it', seen, ['pkt 7', 'pkt 8', 'clear 1', 'pkt 9']);
}

// ---- a joiner whose engine defers a packet: the clear waits behind it ------------------------
{
  const { M, seen } = fakeEngine([7]);
  const net = sandbox.BlissNet.create({ Module: M, log: () => {}, status: () => {} });
  const dc = chan();
  net.joinAdopt(dc);
  dc.onmessage({ data: str({ t: 'pkg', total: 1, slot: 2, resync: 0 }) });
  dc.onmessage({ data: new Uint8Array([0]).buffer });
  dc.onmessage({ data: bin(7) });                                // deferred on its first feed
  dc.onmessage({ data: bin(8) });
  dc.onmessage({ data: str({ t: 'resynced', slot: 1 }) });       // its feed stops at 7 (deferred)
  net.pump();                                                    // the next frame takes 7
  expectOrder('joiner: clear after a deferred packet', seen, ['pkt 7', 'pkt 8', 'clear 1']);
}

// ---- the host: B's bad-timeline packets, then B's 'resync-ack' --------------------------------
{
  const { M, seen } = fakeEngine();
  const net = sandbox.BlissNet.create({ Module: M, log: () => {}, status: () => {} });
  const dc = chan();
  net.hostAdopt(dc);                                             // B, as slot 1, package sent
  dc.onmessage({ data: bin(7) });
  dc.onmessage({ data: bin(8) });
  dc.onmessage({ data: str({ t: 'resync-ack' }) });
  dc.onmessage({ data: bin(9) });
  net.pump();
  expectOrder('host: clear after the bad packets ahead of the ack', seen, ['pkt 7', 'pkt 8', 'clear 1', 'pkt 9']);
}

console.log(failed ? `NET RESYNC ORDER: ${failed} FAILED` : 'NET RESYNC ORDER: ALL PASS');
process.exit(failed ? 1 : 0);
