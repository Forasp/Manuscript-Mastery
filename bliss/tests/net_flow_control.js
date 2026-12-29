// Bliss Engine — the host never overfills a joiner's channel, and never reorders it (node, no browser).
//
//   node tests/net_flow_control.js
//
// A DataChannel keeps what it has not sent yet in its own buffer, and Chromium CLOSES a channel
// whose buffer passes 16 MB. A large scene's join package is megabytes and grows with the scene, and the
// live stream (every other player's packets, relayed by the host) keeps coming while it goes out.
// shell/bliss_net.js sends everything for one joiner through one ordered queue, handing the channel
// at most SEND_HIGH at a time (docs/networking.md ▸ Flow control). This drives BlissNet with a fake
// engine and fake channels that THROW past 16 MB, sends a 20 MB package, relays another joiner's
// packets and a resync notice while it is going out, and checks: the channel never held more than
// the cap, and the joiner gets the package header, every package byte, the relayed packets, then the
// notice, in exactly that order (a notice that overtook the packets ahead of it would break the
// resync order, tests/net_resync_order.js).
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

const MB = 1 << 20;
const BIG = 20 * MB;
const lens = [64, BIG];                         // the first joiner's package, then the second's
const M = {
  HEAPU8: new Uint8Array(BIG + MB),
  _bliss_net_in_buffer: () => BIG,              // packets fed in land past the package
  _bliss_net_packet_in: () => 1,
  _bliss_net_desync_clear: () => {},
  _bliss_net_active: () => 1, _bliss_net_member: () => 0, _bliss_net_pending: () => 0,
  _bliss_net_host: () => 1, _bliss_net_scene_hold: () => 0, _bliss_net_delay: () => 2,
  _bliss_net_package_write: () => lens.shift(), _bliss_net_package_ptr: () => 0, _bliss_net_package_base: () => 0,
  _bliss_net_out_count: () => 0, _bliss_net_out_clear: () => {}, _bliss_net_behind: () => 0,
  _bliss_net_local_slot: () => 0, _bliss_net_member_count: () => 3, _bliss_net_desync_mask: () => 0,
  _bliss_current_tick: () => 0, _bliss_net_drop: () => {}, _bliss_net_stop: () => {}, _bliss_net_desync_tick: () => -1,
};
const CHROMIUM_LIMIT = 16 * MB;
function chan(tag) {
  return {
    tag, readyState: 'open', binaryType: '', bufferedAmount: 0, bufferedAmountLowThreshold: 0, sent: [], peak: 0,
    send(x) {
      this.bufferedAmount += x.length;
      if (this.bufferedAmount > CHROMIUM_LIMIT) throw new Error(`${tag}: send queue past 16 MB (Chromium closes the channel)`);
      if (this.bufferedAmount > this.peak) this.peak = this.bufferedAmount;
      this.sent.push(x);
    },
    // the network carries n bytes; crossing the low mark fires the event, as a browser does
    drain(n) {
      const before = this.bufferedAmount;
      this.bufferedAmount = Math.max(0, before - n);
      if (before > this.bufferedAmountLowThreshold && this.bufferedAmount <= this.bufferedAmountLowThreshold && this.onbufferedamountlow)
        this.onbufferedamountlow();
    },
    close() {},
  };
}

const net = sandbox.BlissNet.create({ Module: M, log: () => {}, status: () => {} });
const C = chan('C'), B = chan('B');
try {
  net.hostAdopt(C);                              // the first joiner (slot 1), its small package out
  net.hostAdopt(B);                              // the second (slot 2): 20 MB of package
  if (B.peak > CHROMIUM_LIMIT) bad('B overfilled at once');
  // while B's package is going out: C's packets arrive (relayed to B), then C's resync-ack (a
  // 'resynced' notice to B), then the network carries B's bytes a megabyte at a time
  for (let i = 0; i < 5; i++) C.onmessage({ data: new Uint8Array([200 + i]).buffer });
  C.onmessage({ data: JSON.stringify({ t: 'resync-ack' }) });
  for (let i = 5; i < 8; i++) C.onmessage({ data: new Uint8Array([200 + i]).buffer });
  for (let round = 0; round < 60; round++) { B.drain(MB); net.pump(); }   // 20 MB + the rest, a MB a frame
} catch (e) { bad(e.message); }

// what B was handed, in order
const items = B.sent;
const kinds = [];
let pkgBytes = 0, i = 0;
const isStr = x => typeof x === 'string';
if (!isStr(items[0]) || JSON.parse(items[0]).t !== 'pkg') bad('the first thing B got is not the package header');
for (i = 1; i < items.length && !isStr(items[i]) && pkgBytes < BIG; i++) pkgBytes += items[i].length;
if (pkgBytes === BIG) ok(`B got its whole package first: ${BIG / MB} MB in ${i - 1} chunks, the channel never past ${(B.peak / MB).toFixed(1)} MB (Chromium's limit 16)`);
else bad(`B's package: ${pkgBytes} of ${BIG} bytes before anything else`);
for (; i < items.length; i++) kinds.push(isStr(items[i]) ? JSON.parse(items[i]).t : 'pkt ' + items[i][0]);
const want = ['pkt 200', 'pkt 201', 'pkt 202', 'pkt 203', 'pkt 204', 'resynced', 'pkt 205', 'pkt 206', 'pkt 207'];
const got = kinds.filter(k => k !== 'ka');
if (got.join(', ') === want.join(', ')) ok(`then, in arrival order: ${got.join(', ')}`);
else bad(`after the package B got [${got.join(', ')}], want [${want.join(', ')}]`);
if (B.peak <= 4 * MB + 64 * 1024) ok(`at most ${(B.peak / MB).toFixed(1)} MB in B's channel at once (SEND_HIGH 4 MB)`);
else bad(`B's channel held ${(B.peak / MB).toFixed(1)} MB at once`);
const st = net.info().stats;
if (st.queuedPeak > 0) ok(`the rest waited in the host's queue (at most ${(st.queuedPeak / MB).toFixed(1)} MB)`);
else bad('nothing waited in the host queue: the test did not exercise flow control');

console.log(failed ? `NET FLOW CONTROL: ${failed} FAILED` : 'NET FLOW CONTROL: ALL PASS');
process.exit(failed ? 1 : 0);
