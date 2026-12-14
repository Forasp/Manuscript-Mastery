// Bliss Engine — Photon Realtime transport adapter.
//
// The lockstep engine (engine/net/lockstep.cpp) speaks to ANY transport
// through the same contract the WebRTC path uses: an object shaped like a
// DataChannel (send / readyState / onopen / onmessage / onclose). This file
// provides that object over Photon Realtime, for play beyond the LAN.
//
// ── STATUS: UNTESTED ─────────────────────────────────────────────────────
// Written against the documented Photon Realtime JS API (photon-javascript-
// sdk, Photon.LoadBalancing.LoadBalancingClient). We cannot exercise it
// without a Photon account/AppId, so treat it as a reviewed starting point,
// not a verified path. The lockstep protocol on top is fully tested (see
// tests/e2e_lockstep.js) and transport-independent by construction.
//
// ── SETUP ────────────────────────────────────────────────────────────────
// 1. Create a "Photon Realtime" app at dashboard.photonengine.com → AppId.
// 2. Download the Photon JavaScript SDK and serve Photon-Javascript_SDK.js
//    next to editor.html (or any script tag before this file).
// 3. In the editor console or a script tag:
//        window.BLISS_PHOTON_APP_ID = '<your-app-id>';
//    Then load this file. The Network menu picks it up automatically when
//    both window.Photon and the AppId are present.
//
// ── DESIGN NOTES ─────────────────────────────────────────────────────────
// * Events: code 1 = JSON control string, code 2 = binary engine packet.
//   Both sent reliable; Photon orders reliable events per-sender, which is
//   exactly what lockstep needs (each player's command stream is ordered;
//   cross-player ordering is irrelevant — blobs are per-player slots).
// * Roles: first actor in the room hosts (player 0); the second joiner is
//   player 1. Same host-sends-scene-then-start flow as WebRTC.
// * The dev server is NOT involved: Photon's cloud does matchmaking, so
//   this also works from the single-file build once the SDK + AppId exist.
'use strict';

(function () {
  function makePhotonChannel(client, actorFilter) {
    const chan = {
      readyState: 'connecting',
      onopen: null, onmessage: null, onclose: null,
      send(data) {
        if (typeof data === 'string') {
          client.raiseEvent(1, data, { receivers: 1 /* Others */ });
        } else {
          // data is ArrayBuffer or a view; Photon takes typed arrays
          const bytes = data instanceof Uint8Array ? data : new Uint8Array(data);
          client.raiseEvent(2, bytes, { receivers: 1 });
        }
      },
      close() {
        chan.readyState = 'closed';
        try { client.disconnect(); } catch (e) { /* already down */ }
      },
      _deliver(code, content, actorNr) {
        if (actorFilter && actorNr === actorFilter()) return;   // own echo
        if (!chan.onmessage) return;
        if (code === 1) chan.onmessage({ data: String(content) });
        else if (code === 2) {
          const bytes = content instanceof Uint8Array
            ? content : new Uint8Array(content);
          // hand over a real ArrayBuffer slice (mirrors DataChannel binaryType)
          chan.onmessage({ data: bytes.slice().buffer });
        }
      },
      _open() { chan.readyState = 'open'; if (chan.onopen) chan.onopen(); },
      _close() {
        if (chan.readyState !== 'closed') {
          chan.readyState = 'closed';
          if (chan.onclose) chan.onclose();
        }
      },
    };
    return chan;
  }

  // Connect and hand the editor a channel. `opts`:
  //   { appId, appVersion?, room, host: bool,
  //     onStatus(text), onChannel(chan, isHost) }
  function blissPhotonConnect(opts) {
    if (typeof Photon === 'undefined')
      throw new Error('Photon SDK not loaded (see shell/photon_adapter.js header)');
    const LBC = Photon.LoadBalancing.LoadBalancingClient;
    const client = new LBC(
      Photon.ConnectionProtocol.Wss, opts.appId, opts.appVersion || 'bliss-0.1');
    const chan = makePhotonChannel(client, () => client.myActor().actorNr);
    const status = t => { if (opts.onStatus) opts.onStatus('[photon] ' + t); };

    client.onStateChange = state => {
      const S = LBC.State;
      if (state === S.ConnectedToMaster) {
        status('connected to master — joining room "' + opts.room + '"');
        client.joinRoom(opts.room, { createIfNotExists: true });
      } else if (state === S.Joined) {
        const actors = Object.keys(client.myRoomActors()).length;
        status('joined room (' + actors + ' player(s) present)');
        // Host = the actor that created/owns the room (first in).
        const isHost = client.myRoomMasterActorNr() === client.myActor().actorNr;
        if (actors >= 2) {
          chan._open();
          opts.onChannel(chan, isHost);
        } else {
          status('waiting for a second player…');
        }
      } else if (state === S.Disconnected) {
        chan._close();
      }
    };
    client.onActorJoin = () => {
      const actors = Object.keys(client.myRoomActors()).length;
      if (actors >= 2 && chan.readyState !== 'open') {
        const isHost = client.myRoomMasterActorNr() === client.myActor().actorNr;
        chan._open();
        opts.onChannel(chan, isHost);
      }
    };
    client.onActorLeave = () => chan._close();
    client.onEvent = (code, content, actorNr) => chan._deliver(code, content, actorNr);
    client.onError = (code, msg) => status('error ' + code + ': ' + msg);

    status('connecting…');
    client.connectToRegionMaster(opts.region || 'us');
    return { client, chan };
  }

  window.blissPhotonConnect = blissPhotonConnect;
})();
