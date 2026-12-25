// Bliss Engine — audio, the browser half (BOTH shells: editor.html and game.html).
//
// The engine decides WHEN a sound plays and hands over a queue of requests
// (shell/main.cpp ▸ audio event record); this is the part only a browser can do.
// It used to be two copies, one per shell, and they drifted: the editor's never
// learned the fades, the voice queue, or that a context which starts running on
// its own (Edge, headless) must re-ask for the scene's loops — so music authored
// on a scene played in the game and was silent in the editor's Play (e2e_audio).
// One copy now; a shell supplies only what differs (BLISS_AUDIO_HOOKS, below).
//
// WebAudio graph:
//
//     voice ─▶ [panner] ─▶ voice gain ─▶ bus mix gain ─▶ bus duck gain ─▶ master ─▶ speakers
//
//   * voice gain: the source's volume, ramped by fades and world_audio_set_volume
//   * panner: a PannerNode for a POSITIONED voice (AudioSource.spatial, or a
//     world_audio_play_clip one-shot), heard against the AudioListener's position
//     AND facing, with the source's distance falloff. Music and ui are never placed.
//   * bus mix gain: the PLAYER's mix (sound settings), saved per page
//   * bus duck gain: the GAME's ducking (world_audio_duck_bus), ramped, never saved
//
// ROOMS (2026-11-26; docs/portals.md). Rooms are separate places joined by portal doors, and
// only occupied ones are awake. Two more pieces:
//
//     voice -> ... -> voice gain -> ROOM GATE -> bus ...
//     sfx, voice (and some ambience) bus -> reverb in -> slot A | slot B -> master
//                       slot = pre-delay -> ConvolverNode -> lowpass (damping) -> wet gain
//
//   * room gate: a voice IN a room (event field 18; re-asked each frame for a voice with an
//     object, which may be carried through a portal) is heard only while that room is awake
//     and, when the listener is in a room, only in the listener's room. A co-op peer's room is
//     awake but is somewhere else. Ramped over the destination's crossfade when the listener
//     goes through a door.
//   * reverb: the listener's AudioReverb zone (the engine picks it), an authored impulse
//     response or a generated one, crossfaded between two slots when the zone changes.
//
// Buses (AudioSource numbering): 0 sfx, 1 music, 2 ui, 3 voice, 4 ambience.
// Mixer numbering (world_api.h ▸ BUS_*): 0 master, 1 music, 2 sfx, 3 voice, 4 ui, 5 ambience.
//
// CLIPS are .ogg (Vorbis/Opus), .wav or .mp3 under assets/audio/, resolved by NAME in
// three tiers: a page's embedded pack, then the open project's own clips, then the
// shared library beside the build. When the page knows which extension each clip
// has (a published index, a built page, the dev server's listing), it fetches exactly
// that file: no 404 per clip. Otherwise .ogg is tried first, then .wav, then .mp3.
//
// Autoplay: browsers refuse to start an AudioContext without a gesture. Requests
// before then are dropped — except a loop (re-asked on ANY road to 'running') and a
// voice line (the newest waits).
//
// A SHELL PROVIDES (all optional) window.BLISS_AUDIO_HOOKS = {
//   bases():    URL prefixes to fetch clips from, best first (default ['audio/'])
//   manifest(): { clipName: '.ogg' | '.wav' | '.mp3' } when known (default null)
//   held():     is the sim held (the voice bus pauses with it)
// }
// and the globals it already has: Module, engineReady, COMPID, entityView, UTF8ToString.
//
// UNITS: every time in THIS file is SECONDS (WebAudio's own unit: audioRamp, a req's fade).
// The engine's calls take milliseconds and its event record carries seconds; the one place
// milliseconds arrive here is a shell request's text (audioMixRequest converts).
'use strict';

const AUDIO = {
  // clips: name -> decoded AudioBuffer (or null, meaning "known missing").
  // pending: name -> the in-flight decode promise, so prewarm and a play request
  // for the same clip share one fetch.
  ctx: null, master: null, buses: [], ducks: [], clips: new Map(), pending: new Map(),
  // live: entity -> Set of AudioBufferSourceNodes sounding for it (one-shots with no
  // object are filed under -1). A stop names an ENTITY, because that is all the
  // engine knows about a voice.
  live: new Map(),
  voices: 0,                          // voices started this session (only goes up)
  loops: 0,                           // looping voices sounding RIGHT NOW
  clipShots: 0,                       // fire-and-forget one-shots started (world_audio_play_clip)
  clipLoops: 0,                       // looping clips with a handle started (world_audio_loop_clip)
  groups: 0,                          // start groups started together
  fetchMisses: 0,                     // clip fetches that 404'd on the way to a hit
  // Deferred starts in flight: one token per waiting loop/line/group member. A stop
  // or a scene change DROPS the tokens it owns.
  waiting: new Set(),
  muted: false,
  voiceLive: null, voiceQueue: [], voicePending: null,
  BUS_NAMES: ['sfx', 'music', 'ui', 'voice', 'ambience'],
  // mixer index (BUS_*) -> AudioSource bus index; master (0) is not a bus
  MIX_TO_BUS: [-1, 1, 0, 3, 2, 4],
  // THE MIX: master and per-bus gains a player can set, kept per page
  MIX_KEY: 'bliss:audio:mix:' + location.pathname,
  mix: { master: 0.9, sfx: 1.0, music: 0.55, ui: 1.0, voice: 1.0, ambience: 1.0 },
  MASTER_GAIN: 0.9,
  // per PAGE: the editor and a shipped game on the same origin must not share a mute
  MUTE_KEY: 'bliss:audio:muted:' + location.pathname,
};

function audioHooks() { return (typeof window !== 'undefined' && window.BLISS_AUDIO_HOOKS) || {}; }

function audioInit() {
  if (AUDIO.ctx) return;
  const AC = window.AudioContext || window.webkitAudioContext;
  if (!AC) return;                             // no WebAudio: stay silent, never throw
  try { AUDIO.muted = localStorage.getItem(AUDIO.MUTE_KEY) === '1'; } catch (e) {}
  if (engineOK()) Module._bliss_audio_set_muted(AUDIO.muted ? 1 : 0);
  AUDIO.ctx = new AC();
  AUDIO.master = AUDIO.ctx.createGain();
  AUDIO.master.gain.value = AUDIO.muted ? 0 : AUDIO.MASTER_GAIN;
  AUDIO.master.connect(AUDIO.ctx.destination);
  audioStreamWorkletInit(AUDIO.ctx);            // streamed clips off the main thread, where the browser can
  AUDIO.buses = AUDIO.BUS_NAMES.map(() => AUDIO.ctx.createGain());
  AUDIO.ducks = AUDIO.BUS_NAMES.map((n, i) => {
    const d = AUDIO.ctx.createGain();
    AUDIO.buses[i].connect(d);
    d.connect(AUDIO.master);
    return d;
  });
  try { const m = JSON.parse(localStorage.getItem(AUDIO.MIX_KEY) || 'null'); if (m) Object.assign(AUDIO.mix, m); } catch (e) {}
  audioApplyMix();
  const resume = () => {
    if (AUDIO.ctx.state !== 'suspended' && AUDIO.ctx.state !== 'interrupted') return;   // (iOS: a call, another app)
    AUDIO.ctx.resume().catch(() => {});        // the loops come back from onstatechange below
  };
  // ANY ROAD TO 'running' re-asks for the loops, not only our resume(): a browser that
  // lets the page play without a gesture (headless, Edge with media engagement) starts
  // the context on its own a moment after creation, and a loop requested in that moment
  // was dropped with nobody to ask again. Replays are idempotent (a loop already
  // sounding is not started twice).
  AUDIO.ctx.onstatechange = () => {
    if (AUDIO.ctx.state === 'running' && engineOK()) Module._bliss_audio_replay_loops();
    if (AUDIO.ctx.state === 'running') audioVoicePendingStart();
  };
  // CAPTURE PHASE: the BlissUI hit-test is a capture listener that stops propagation
  // on a widget press, so a bubble-phase unlock never saw a click on a BUTTON and a
  // game whose first gesture is a menu button stayed silent. A window capture listener
  // runs first, and `passive` keeps it out of the gesture's way.
  addEventListener('pointerdown', resume, { passive: true, capture: true });
  // a FINGER's press is not a gesture a browser starts sound for (HTML, user activation); lifting it is
  addEventListener('pointerup', resume, { passive: true, capture: true });
  addEventListener('keydown', resume, { passive: true, capture: true });
}

// `engineReady` is set after _bliss_init; audioInit runs just before it.
function engineOK() {
  return typeof Module !== 'undefined' && !!Module._bliss_audio_set_muted;
}

// The one shared mute. The ENGINE owns the flag; this owns the gain and the persistence.
function audioSetMuted(on) {
  if (on !== undefined) {
    AUDIO.muted = !!on;
    if (engineOK()) Module._bliss_audio_set_muted(AUDIO.muted ? 1 : 0);
  }
  if (AUDIO.master)
    AUDIO.master.gain.value = AUDIO.muted ? 0 : AUDIO.MASTER_GAIN;
  try { localStorage.setItem(AUDIO.MUTE_KEY, AUDIO.muted ? '1' : '0'); } catch (e) {}
}
// Once a frame: follow the engine's flag. A gain, not a refusal to start voices, so
// unmuting RESUMES a track instead of restarting it.
function audioSyncMute() {
  if (!engineOK()) return;
  const m = !!Module._bliss_audio_muted();
  if (m !== AUDIO.muted) audioSetMuted(m);
}

// Silence everything and forget it: the scene was REPLACED, so every entity id a live
// voice was filed under now means something else. In the editor it is also what makes
// Play/Stop honest.
function audioStopAll() {
  for (const set of Array.from(AUDIO.live.values()))
    for (const src of Array.from(set)) audioKill(src);
  AUDIO.live.clear();
  AUDIO.loops = 0;
  AUDIO.waiting.clear();
  AUDIO.voicePending = null;
  for (const s of Array.from(AUDIO.shots.values())) audioShotDrop(s, 0);
}

function audioLoopLive(e) {
  for (const t of AUDIO.waiting) if (t.ent === e) return true;
  const set = AUDIO.live.get(e);
  if (set) for (const src of set) if (src.__loop) return true;
  return false;
}
// A stop cancels a start that has not happened yet, as well as one that has.
function audioStopEntity(e, fade) {
  for (const t of Array.from(AUDIO.waiting))
    if (t.ent === e) AUDIO.waiting.delete(t);
  const set = AUDIO.live.get(e);
  if (!set) return;
  for (const src of Array.from(set)) {
    if (fade > 0) audioFadeOut(src, fade); else audioKill(src);
  }
}
// A STOP WITH A TAIL: out of the books at once, only the sound ramps down.
function audioFadeOut(src, fade) {
  const g = src.__gain;
  if (!g || !AUDIO.ctx) { audioKill(src); return; }
  audioRetire(src);
  const t = AUDIO.ctx.currentTime;
  try {
    g.gain.cancelScheduledValues(t);
    g.gain.setValueAtTime(g.gain.value, t);
    g.gain.linearRampToValueAtTime(0, t + fade);
    src.stop(t + fade + 0.05);
  } catch (e) { try { src.stop(); } catch (e2) {} }
}
// Ramp an AudioParam from where it is to `v` over `secs` (0 = at once). Linear, from an
// explicit start point: a ramp that starts from a stale scheduled value is a zip.
function audioRamp(param, v, secs) {
  if (!AUDIO.ctx) return;
  const t = AUDIO.ctx.currentTime;
  try {
    param.cancelScheduledValues(t);
    param.setValueAtTime(param.value, t);
    if (secs > 0) param.linearRampToValueAtTime(v, t + secs);
    else param.setValueAtTime(v, t);
  } catch (e) { param.value = v; }
}
// Take one voice out of the books, exactly once, and silence it (an explicit stop and
// the onended it causes both lead here).
function audioKill(src) {
  audioRetire(src);
  try { src.stop(); } catch (e) { /* already stopped, or context died */ }
}
function audioRetire(src) {
  if (!src.__retired) {
    src.__retired = 1;
    if (src.__loop) AUDIO.loops = Math.max(0, AUDIO.loops - 1);
    const set = AUDIO.live.get(src.__ent);
    if (set) {
      set.delete(src);
      if (!set.size) AUDIO.live.delete(src.__ent);
    }
  }
}

// ---- clips ---------------------------------------------------------------------
// The URL list for one clip, best first. With a manifest entry: exactly that file at
// each tier (the project's own tier first). Without: .ogg, .wav, .mp3 at each tier —
// .ogg first because that is what a game ships (G9); a .wav-only library pays one miss.
// A manifest value is a FILE name ("hall.ogg": tried at each base) or a URL with a path
// ("api/project_audio/p/hall.ogg": fetched as is). A built page's own (BLISS_AUDIO_FILES,
// BLISS_AUDIO_BASES) wins over the shell's.
function audioUrls(name) {
  const h = audioHooks();
  const bases = window.BLISS_AUDIO_BASES || (h.bases && h.bases()) || ['audio/'];
  const page = window.BLISS_AUDIO_FILES;
  const man = (page && page[name]) ? page : (h.manifest && h.manifest());
  const known = man && man[name];
  if (known && known.indexOf('/') >= 0) return [known];
  const files = known ? [known] : ['.ogg', '.wav', '.mp3'].map(x => name + x);
  const urls = [];
  for (const b of bases) for (const f of files) urls.push(b + f);
  return urls;
}
// ---- THE CLIP QUEUE (2026-11-26) --------------------------------------------------------
// Every clip fetch goes through one queue: at most AUDIO_FETCHES in flight, the most urgent
// first. A game's boot used to ask for every clip of every room at once (96 requests in flight
// in one game's level: music layers and seasonal beds), the kind of burst a browser refuses. Priority:
// 0 what is asked to PLAY (a play request, a group start) and what plays on start in a room that
// is drawn; 1 the rest of the drawn rooms; 2 everything else the scene names. A clip's whole
// extension guess (.ogg, then .wav, then .mp3, at each base) runs inside ONE slot. A refused,
// dropped or overloaded request (no status, 408, 429, 5xx) is tried again with backoff, up to 5
// times, and a clip that still fails is named in a warning; a clip with no file at all (every
// URL a 404) stays silent, as before.
const AUDIO_FETCHES = 6;
const AQ_AUDIO = { active: 0, queue: [], seq: 0, sorted: true, scheduled: false,
                   stats: { requested: 0, loaded: 0, retries: 0, failed: 0, maxInFlight: 0 } };
function audioFetchPump() {
  AQ_AUDIO.scheduled = false;
  const Q = AQ_AUDIO;
  while (Q.active < AUDIO_FETCHES && Q.queue.length) {
    if (!Q.sorted) { Q.queue.sort((x, y) => x.prio - y.prio || x.seq - y.seq); Q.sorted = true; }
    // ONLY WHAT THE WAIT IS FOR (rhi_lighting.js > holdExtras): a clip not wanted now (1: the rest of the drawn rooms, 2: the
    // rest) waits while the drawn rooms' own files are coming; 'bliss:extras-free' starts it (sorted: all after it wait too)
    if (Q.queue[0].prio >= 1 && typeof window !== 'undefined' && window.BLISS_HOLD_EXTRAS && window.BLISS_HOLD_EXTRAS()) break;
    const it = Q.queue.shift();
    Q.active++;
    if (Q.active > Q.stats.maxInFlight) Q.stats.maxInFlight = Q.active;
    it.started = true;
    let transient = false;
    const tryUrls = urls => urls.reduce((p, url) => p.catch(() =>
      fetch(url, { blissPriority: -(it.prio || 0) }).then(r => {      // (the downloads' pool: higher sooner)
        if (r.ok) return r.arrayBuffer();
        if (r.status === 408 || r.status === 429 || r.status >= 500) transient = true;
        else AUDIO.fetchMisses++;
        return Promise.reject(r.status);
      }, e => { transient = true; return Promise.reject(e); })), Promise.reject(0));
    tryUrls(it.urls).then(b => { Q.stats.loaded++; it.resolve(b); }, err => {
      if (transient && it.tries < 5) {
        it.tries++; Q.stats.retries++;
        setTimeout(() => { it.started = false; Q.queue.push(it); Q.sorted = false; audioFetchPump(); }, 250 * (1 << it.tries));
      } else {
        if (transient) {
          Q.stats.failed++;
          console.warn(`[bliss] audio clip "${it.name}" failed to load (${err && err.message || err}, after ${it.tries} retries)`);
        }
        it.reject(err);
      }
    }).finally(() => { Q.active--; audioFetchPump(); });
  }
}
// queued, not started at once: a scene's whole prewarm is in the queue (and sorted) before the
// first fetch goes out
function audioFetchQueued(name, urls, prio) {
  const it = { name, urls, prio, seq: AQ_AUDIO.seq++, tries: 0, started: false };
  it.promise = new Promise((res, rej) => { it.resolve = res; it.reject = rej; });
  AQ_AUDIO.stats.requested++;
  AQ_AUDIO.queue.push(it); AQ_AUDIO.sorted = false;
  if (!AQ_AUDIO.scheduled) { AQ_AUDIO.scheduled = true; Promise.resolve().then(audioFetchPump); }
  return it;
}
if (typeof window !== 'undefined' && window.addEventListener) window.addEventListener('bliss:extras-free', () => audioFetchPump());
function audioFetchStats() { return { ...AQ_AUDIO.stats, inFlight: AQ_AUDIO.active, queued: AQ_AUDIO.queue.length, fetches: AUDIO_FETCHES }; }

// Fetch + decode once per clip name; returns the in-flight promise. Nobody awaits this
// on the play path — see audioClip. prio: 0 (the default) = wanted now (see the clip queue).
function audioLoad(name, prio) {
  if (!AUDIO.ctx || !name) return null;
  prio = prio === undefined ? 0 : prio;
  if (AUDIO.clips.has(name)) { audioClipTouch(name); return Promise.resolve(AUDIO.clips.get(name)); }
  const already = AUDIO.pending.get(name);
  if (already) {
    const it = AUDIO.pendingFetch && AUDIO.pendingFetch.get(name);   // asked again, sooner: move it up
    if (it && !it.started && prio < it.prio) { it.prio = prio; AQ_AUDIO.sorted = false; }
    return already;
  }
  const emb = window.BLISS_EMBEDDED_AUDIO;
  // a shell whose clip index is still arriving (the editor asks the server) is waited for,
  // so an early load fetches the right file instead of guessing an extension (G9)
  const h = audioHooks();
  const ready = (h.ready && h.ready()) || Promise.resolve();
  if (!AUDIO.pendingFetch) AUDIO.pendingFetch = new Map();
  const bytes = emb && emb[name]
    ? Promise.resolve(Uint8Array.from(atob(emb[name]), c => c.charCodeAt(0)).buffer)
    : ready.then(() => {
        const it = audioFetchQueued(name, audioUrls(name), (AUDIO.pendingFetch.get(name) || {}).prio ?? prio);
        AUDIO.pendingFetch.set(name, it);
        return it.promise;
      });
  if (!(emb && emb[name])) AUDIO.pendingFetch.set(name, { prio, started: false });   // until the index is in
  // IN-FLIGHT DECODES COUNT (2026-12-06, walk E: 705 MB against a 512 MB cap, each room change decoding
  // the new room's clips before anything made room). A decode reserves its estimated PCM size first
  // (audioClipReserve); a far clip (prio 2) that would still not fit is not decoded now, and not
  // remembered as failed: it loads when it comes nearer or is first played.
  let res = 0;
  const p = bytes
    .then(b => {
      // a music stem or a long bed STREAMS (below): its bytes and a decoded second are kept, not its PCM.
      // A clip WebCodecs refuses falls back to a whole decode.
      if (audioStreamWanted(name, b)) {
        // (the parse only reads b and keeps none of it, so the fallback decodes b itself: no copy held meanwhile)
        // (a parse error, thrown before audioStreamClip's promise exists, takes the same fallback: inside the .then)
        return Promise.resolve().then(() => audioStreamClip(name, b)).catch(e => { AUDIO.streamStats.fallback++; console.warn('audio: streaming', name, 'failed, decoded whole:', e && e.message || e);
          res = audioClipReserve(b.byteLength); if (res < 0) res = 0; return AUDIO.ctx.decodeAudioData(b); });
      }
      res = audioClipReserve(b.byteLength);
      if (res < 0) { res = 0; if (prio >= 2) { AUDIO.clipDeferred++; return 'defer'; } }
      return AUDIO.ctx.decodeAudioData(b);
    })
    .then(buf => {
      AUDIO.clipInflight -= res; AUDIO.pending.delete(name); AUDIO.pendingFetch.delete(name);
      if (buf === 'defer') return null;
      audioClipLearn(res, buf); audioClipKeep(name, buf); return buf;
    })
    .catch(() => { AUDIO.clipInflight -= res; res = 0; AUDIO.clips.set(name, null); AUDIO.pending.delete(name); AUDIO.pendingFetch.delete(name); return null; });
  AUDIO.pending.set(name, p);
  return p;
}
// The PLAY path never waits: a decoded clip or nothing (first ask misses, the next hits).
function audioClip(name) {
  if (!AUDIO.ctx || !name) return null;
  if (AUDIO.clips.has(name)) { audioClipTouch(name); return AUDIO.clips.get(name); }
  audioLoad(name);
  return null;
}
// ---- STREAMED CLIPS (2026-12-08, the design ruling: stream the music) ------------------------------
// A decoded clip is float PCM: a 64 s music stem is ~23 MB, a room's four stems and its beds
// ~170-275 MB, the house's 4.5 GB. Music stems and long beds now STREAM: the cache keeps the
// clip's Ogg Vorbis bytes (~0.7 MB) and its first second decoded (the HEAD, so a start costs
// nothing it did not cost before), and a playing voice decodes the rest bit by bit with
// WebCodecs (AudioDecoder) a few seconds ahead of the context clock, as short AudioBuffers
// scheduled back to back at exact context times. A start group's members still start at ONE
// context time and stay in step: every piece of every stem is placed on the same clock.
// Short clips (effects, stingers, impulses) stay decoded whole.
//
// WHICH: an Ogg Vorbis clip of at least min_kb encoded (default 200 KB: every music stem and bed
// here, no effect or stinger), when the browser has AudioDecoder for Vorbis. The project says
// otherwise in project.json "audio_stream": false (never), or { "min_kb": n, "stream": [name
// prefixes always streamed], "decoded": [name prefixes never streamed] }.
// Loop points hold (an intro, then [loopStart, loopEnd] again and again: the decoder starts over
// and drops what comes before loopStart). playbackRate is read when each piece is placed.
// HEAD 2 s (2026-12-09, GH3's quiet first beds): a room change's texture uploads can hold the main thread past
// one second, and the voice must sound through it on what it has
const STREAM_HEAD_S = 2.0, STREAM_AHEAD_S = 3.0, STREAM_PIECE_S = 0.5;
AUDIO.streamStats = { clips: 0, voices: 0, pieces: 0, underruns: 0, headMs: [], fallback: 0 };
function audioStreamCfg() {
  const c = typeof projectCfg === 'function' ? projectCfg('audio_stream') : (typeof window !== 'undefined' ? window.BLISS_AUDIO_STREAM : undefined);
  return c === undefined || c === null ? {} : c;
}
function audioStreamWanted(name, bytes) {
  if (typeof AudioDecoder === 'undefined' || typeof EncodedAudioChunk === 'undefined') return false;
  const c = audioStreamCfg();
  if (c === false) return false;
  const u = new Uint8Array(bytes, 0, Math.min(64, bytes.byteLength));
  if (!(u[0] === 0x4f && u[1] === 0x67 && u[2] === 0x67 && u[3] === 0x53)) return false;   // OggS
  if (!(u[28] === 1 && u[29] === 0x76 && u[30] === 0x6f && u[31] === 0x72)) return false;  // \x01vor(bis): Vorbis, not Opus
  const pre = (list, n) => Array.isArray(list) && list.some(p => typeof p === 'string' && n.startsWith(p));
  if (pre(c.decoded, name)) return false;
  if (pre(c.stream, name)) return true;
  const kb = c.min_kb !== undefined ? +c.min_kb : 200;
  return bytes.byteLength >= kb * 1024;
}
// Ogg pages -> packets. The first three are Vorbis' headers; length = the last page's granule
// (the clip's true frame count: a decoder may hand back a few more at the end).
// COMPACT (2026-12-13, GH3cdp: the live JS heap grew 167 -> 367 MB over a walk, the most of it audioOggParse's):
// the audio packets are ONE byte array (`data`, the page headers left out) and a table of where each starts
// (`offs`, count + 1 entries; packet i is data[offs[i], offs[i+1])), not a Uint8Array per packet. A packet
// over 254 bytes spans lacing segments, so most of them were copies, and a clip kept thousands of small arrays
// as well as the whole fetched file (the single-segment packets were views into it). Now a clip keeps the two
// arrays and nothing of the file it was parsed from.
function audioOggParse(bytes) {
  const u = new Uint8Array(bytes), dv = new DataView(bytes);
  // pass 1: each packet's size, and the length
  const sizes = [];
  let i = 0, cur = 0, length = 0;
  while (i + 27 <= u.length) {
    if (u[i] !== 0x4f || u[i + 1] !== 0x67 || u[i + 2] !== 0x67 || u[i + 3] !== 0x53) throw new Error('Ogg: lost sync');
    const gLo = dv.getUint32(i + 6, true), gHi = dv.getInt32(i + 10, true);
    const nseg = u[i + 26];
    let p = i + 27 + nseg;
    for (let s = 0; s < nseg; s++) {
      const l = u[i + 27 + s];
      cur += l; p += l;
      if (l < 255) { sizes.push(cur); cur = 0; }
    }
    if (p > u.length) throw new Error('Ogg: truncated page');
    if (gHi >= 0 && !(gLo === 0xffffffff && gHi === -1)) length = gHi * 4294967296 + gLo;
    i = p;
  }
  if (sizes.length < 4) throw new Error('Ogg: no audio packets');
  // pass 2: every segment's bytes in order (a packet ends where its sizes say): the three headers to `hdr`,
  // the rest to `data`. A segment belongs to one packet, so none straddles the two.
  const nh = sizes[0] + sizes[1] + sizes[2];
  let total = 0; for (const s of sizes) total += s;
  const hdr = new Uint8Array(nh), data = new Uint8Array(total - nh);
  let w = 0; i = 0;
  while (i + 27 <= u.length) {
    const nseg = u[i + 26];
    let p = i + 27 + nseg;
    for (let s = 0; s < nseg; s++) {
      const l = u[i + 27 + s];
      // (a packet still open at the end, a cut file: past `total`, left out as pass 1 did; the pages are still walked)
      if (l && w + l <= total) { if (w < nh) hdr.set(u.subarray(p, p + l), w); else data.set(u.subarray(p, p + l), w - nh); }
      w += l; p += l;
    }
    i = p;
  }
  const count = sizes.length - 3, offs = new Uint32Array(count + 1);
  for (let k = 0; k < count; k++) offs[k + 1] = offs[k] + sizes[k + 3];
  const id = hdr.subarray(0, sizes[0]);
  if (id[0] !== 1) throw new Error('Ogg: not Vorbis');
  const channels = id[11], sampleRate = new DataView(hdr.buffer, 0, sizes[0]).getUint32(12, true);
  // WebCodecs' Vorbis description: the three headers in Xiph lacing (2, lengths of the first two, the three)
  const lace = n => { const a = []; while (n >= 255) { a.push(255); n -= 255; } a.push(n); return a; };
  const head = [2, ...lace(sizes[0]), ...lace(sizes[1])];
  const desc = new Uint8Array(head.length + nh);
  desc.set(head, 0); desc.set(hdr, head.length);
  return { data, offs, count, desc, channels, sampleRate, length };
}
// A decoder over the clip's packets from the start: frames come back in order and are counted
// from 0 (the clip's own timeline), those before `skip` dropped. onFrames(arrays, at) gets planar
// Float32Arrays starting at clip frame `at`. Returns { feed(n): packets fed, done, close() }.
function audioStreamDecoder(clip, skip, onFrames, onError) {
  let pos = 0, next = 0, closed = false;
  const dec = new AudioDecoder({
    output: d => {
      try {
        if (closed) return;
        const n = d.numberOfFrames, ch = clip.channels, out = [];
        for (let c = 0; c < ch; c++) { const a = new Float32Array(n); d.copyTo(a, { planeIndex: Math.min(c, d.numberOfChannels - 1), format: 'f32-planar' }); out.push(a); }
        const at = pos; pos += n;
        let from = Math.max(0, skip - at), to = Math.min(n, clip.length - at);
        if (to > from) onFrames(from === 0 && to === n ? out : out.map(a => a.subarray(from, to)), at + from);
      } finally { d.close(); }
    },
    error: e => { if (!closed) onError(e); },
  });
  dec.configure({ codec: 'vorbis', sampleRate: clip.sampleRate, numberOfChannels: clip.channels, description: clip.desc });
  const usPer = 1e6 / clip.sampleRate;
  return {
    feed(n) {
      let k = 0;
      for (; k < n && next < clip.count; k++, next++)      // (EncodedAudioChunk copies its data: a view is enough)
        dec.decode(new EncodedAudioChunk({ type: 'key', timestamp: Math.round(next * 256 * usPer),
                                           data: clip.data.subarray(clip.offs[next], clip.offs[next + 1]) }));
      return k;
    },
    get done() { return next >= clip.count; },
    get queued() { return dec.decodeQueueSize; },
    flush() { return closed ? Promise.resolve() : dec.flush(); },
    close() { if (!closed) { closed = true; try { dec.close(); } catch (e) {} } },
  };
}
// a streamed clip: the bytes parsed, the head decoded (resolves when the head is in)
function audioStreamClip(name, bytes) {
  const t0 = performance.now();
  const clip = audioOggParse(bytes);
  Object.assign(clip, { stream: true, name, bytes: clip.data.byteLength + clip.offs.byteLength + clip.desc.byteLength, duration: clip.length / clip.sampleRate,
                        numberOfChannels: clip.channels, head: null, headFrames: 0 });
  const want = Math.min(clip.length, Math.round(STREAM_HEAD_S * clip.sampleRate));
  return new Promise((res, rej) => {
    const parts = Array.from({ length: clip.channels }, () => new Float32Array(want));
    let got = 0;
    const d = audioStreamDecoder(clip, 0, (arrs, at) => {
      if (at >= want) return;
      const n = Math.min(arrs[0].length, want - at);
      for (let c = 0; c < clip.channels; c++) parts[c].set(arrs[c].subarray(0, n), at);
      got = Math.max(got, at + n);
    }, rej);
    // a second of Vorbis is ~20-40 packets; feed until the head is out, then flush
    const step = () => {
      if (got >= want || d.done) {
        d.flush().then(() => {
          d.close();
          clip.head = parts.map(a => a.subarray(0, got)); clip.headFrames = got;
          AUDIO.streamStats.clips++; AUDIO.streamStats.headMs.push(Math.round(performance.now() - t0));
          if (AUDIO.streamStats.headMs.length > 64) AUDIO.streamStats.headMs.shift();
          res(clip);
        }, rej);
        return;
      }
      d.feed(16);
      setTimeout(step, 0);
    };
    step();
  });
}
// A CONTINUOUS RESAMPLER (clip rate -> context rate), so the pieces are placed at the context's own
// rate and join sample-exactly. Placed as 44.1 kHz buffers, each piece was resampled on its own by
// its AudioBufferSourceNode and every join stepped (up to 8% of the peak, the stream probe). A
// windowed sinc (Blackman, 32 taps), polyphase when the ratio is small (44.1 -> 48 kHz: 160 phases).
function AudioResampler(inRate, outRate, channels) {
  const g = (a, b) => b ? g(b, a % b) : a, d = g(inRate, outRate);
  this.up = outRate / d; this.down = inRate / d; this.ch = channels; this.same = inRate === outRate;
  const T = 32, H = T / 2, cut = Math.min(1, outRate / inRate) * 0.97;
  this.T = T; this.H = H;
  const phases = this.up <= 2048 ? this.up : 0;
  const tap = (x) => { const s = x === 0 ? 1 : Math.sin(Math.PI * x * cut) / (Math.PI * x * cut);
                       const w = 0.42 + 0.5 * Math.cos(Math.PI * x / H) + 0.08 * Math.cos(2 * Math.PI * x / H); return Math.abs(x) >= H ? 0 : s * w * cut; };
  this.tap = tap;
  if (phases) {
    this.tab = new Float32Array(phases * T);
    for (let p = 0; p < phases; p++) { const f = p / phases; for (let k = 0; k < T; k++) this.tab[p * T + k] = tap(k - H + 1 - f); }
  }
  this.hist = Array.from({ length: channels }, () => new Float32Array(0));   // input not yet consumed (with H-1 behind)
  this.pos = 0;                         // output frames made
  this.base = -(H - 1);                 // the input frame index of hist[0]
  for (let c = 0; c < channels; c++) this.hist[c] = new Float32Array(H - 1);   // silence before the first frame
}
// input frames in (planar), output frames out: as many as the input so far fully supports
AudioResampler.prototype.push = function (arrs, last) {
  if (this.same) return arrs;
  const ch = this.ch, T = this.T, H = this.H;
  for (let c = 0; c < ch; c++) { const o = new Float32Array(this.hist[c].length + arrs[c].length); o.set(this.hist[c]); o.set(arrs[c], this.hist[c].length); this.hist[c] = o; }
  if (last) for (let c = 0; c < ch; c++) { const o = new Float32Array(this.hist[c].length + H); o.set(this.hist[c]); this.hist[c] = o; }
  const avail = this.base + this.hist[0].length;                      // input frames [base, avail) are here
  const out = [];
  // output frame j sits at input position j * down / up; it needs input up to floor(pos) + H
  const n0 = this.pos;
  let n = 0;
  while (true) { const j = n0 + n, num = j * this.down, i = Math.floor(num / this.up); if (i + H >= avail) break; n++; }
  for (let c = 0; c < ch; c++) out.push(new Float32Array(n));
  for (let m = 0; m < n; m++) {
    const j = n0 + m, num = j * this.down, i = Math.floor(num / this.up), p = num - i * this.up;
    const off = i - (H - 1) - this.base;
    if (this.tab) {
      const tb = p * T;
      for (let c = 0; c < ch; c++) { const h = this.hist[c]; let s = 0; for (let k = 0; k < T; k++) s += h[off + k] * this.tab[tb + k]; out[c][m] = s; }
    } else {
      const f = p / this.up;
      for (let c = 0; c < ch; c++) { const h = this.hist[c]; let s = 0; for (let k = 0; k < T; k++) s += h[off + k] * this.tap(k - H + 1 - f); out[c][m] = s; }
    }
  }
  this.pos += n;
  // keep what the next output still needs
  const need = Math.floor((this.pos * this.down) / this.up) - (H - 1);
  const drop = Math.max(0, Math.min(this.hist[0].length, need - this.base));
  if (drop) { for (let c = 0; c < ch; c++) this.hist[c] = this.hist[c].slice(drop); this.base += drop; }
  return out;
};

// THE VOICE: what audioStartVoice builds for a streamed clip, with the parts of an
// AudioBufferSourceNode the voice code uses (connect, start, stop, onended, loop points,
// playbackRate, buffer).
function AudioStreamVoice(ctx, clip) {
  this.ctx = ctx; this.clip = clip; this.buffer = clip;
  this.out = ctx.createGain();
  this.playbackRate = { value: 1 };
  this.loop = false; this.loopStart = 0; this.loopEnd = 0;
  this.onended = null;
  this.nodes = new Set(); this.queue = []; this.queued = 0;
  this.next = 0; this.at = 0; this.stopAt = Infinity; this.ended = false; this.dec = null; this.decAt = 0;
  this.endFrame = clip.length;
}
AudioStreamVoice.prototype.connect = function (n) { this.out.connect(n); return n; };
AudioStreamVoice.prototype.disconnect = function () { try { this.out.disconnect(); } catch (e) {} };
AudioStreamVoice.prototype.start = function (when) {
  const c = this.clip, sr = c.sampleRate, cr = this.ctx.sampleRate;
  this.t0 = Math.ceil(Math.max(when || 0, this.ctx.currentTime) * cr) / cr;   // on a frame: every piece after is too
  this.next = this.t0;
  this.rs = new AudioResampler(sr, cr, c.channels);
  this.loopA = this.loop ? Math.max(0, Math.min(c.length - 1, Math.round(this.loopStart * sr))) : 0;
  this.endFrame = this.loop && this.loopEnd > 0 ? Math.min(c.length, Math.round(this.loopEnd * sr)) : c.length;
  // the head, at once; the decoder takes over where it ends
  const hf = Math.min(c.headFrames, this.endFrame);
  if (hf > 0) this.place(c.head.map(a => a.subarray(0, hf)));
  this.restart(hf);
  AUDIO.streamStats.voices++;
  AUDIO_STREAMING.add(this);
  this.pump();
};
AudioStreamVoice.prototype.restart = function (from) {
  if (this.dec) this.dec.close();
  this.queue = []; this.queued = 0;
  this.decAt = from;
  const me = this, dec = audioStreamDecoder(this.clip, from, (arrs, at) => {
    if (me.dec !== dec) return;
    const lim = me.endFrame - at;                 // the loop's end (or the clip's)
    if (lim <= 0) return;
    const a = lim < arrs[0].length ? arrs.map(x => x.subarray(0, lim)) : arrs;
    me.queue.push(a); me.queued += a[0].length;
  }, () => { me.failed = true; });
  this.dec = dec;
};
// one piece on the clock, right after the last
AudioStreamVoice.prototype.place = function (arrs, last) {
  const ctx = this.ctx, sr = ctx.sampleRate;
  arrs = this.rs.push(arrs, last);
  const n = arrs[0].length;
  if (!n || this.next >= this.stopAt) return;
  const b = ctx.createBuffer(this.clip.channels, n, sr);
  for (let c = 0; c < this.clip.channels; c++) b.copyToChannel(arrs[c], c);
  const s = ctx.createBufferSource();
  s.buffer = b;
  const rate = Math.max(0.25, this.playbackRate.value || 1);
  s.playbackRate.value = rate;
  s.connect(this.out);
  // AN UNDERRUN RESYNCS (2026-12-09, GH3: the Vestibule's and the Long Stair's ruined beds measured 4-9 LU low).
  // A piece placed after its time used to keep the old timeline: it and every piece after it were scheduled in
  // the past, so they all started at once, piled on each other, until the decoder caught up. Now a late piece
  // starts a moment from now and the timeline carries on from there: a short gap, never a pile-up.
  if (this.placed && this.next < ctx.currentTime + 0.005) {          // (the first piece starts where start() put it)
    AUDIO.streamStats.underruns++;
    AUDIO.streamStats.underrunMs = (AUDIO.streamStats.underrunMs || 0) + Math.round((ctx.currentTime - this.next) * 1000);
    this.next = Math.ceil((ctx.currentTime + 0.03) * sr) / sr;
  }
  s.start(this.next);
  if (this.stopAt < Infinity) s.stop(this.stopAt);
  this.next += n / sr / rate;
  this.nodes.add(s); this.placed = true;
  s.onended = () => { this.nodes.delete(s); if (this.done && !this.nodes.size) this.finish(); };
  AUDIO.streamStats.pieces++;
};
// keep STREAM_AHEAD_S decoded and placed ahead of the clock; at the end, loop or finish
AudioStreamVoice.prototype.pump = function () {
  if (this.ended || this.done) return;
  const ctx = this.ctx, sr = this.clip.sampleRate, piece = Math.round(STREAM_PIECE_S * sr);
  // place what is decoded, in pieces of about half a second
  while (this.queued > 0 && (this.queued >= piece || this.dec.done) && this.next - ctx.currentTime < STREAM_AHEAD_S) {
    const take = [], ch = this.clip.channels; let n = 0;
    while (this.queue.length && n < piece) { const a = this.queue[0], k = Math.min(a[0].length, piece - n);
      take.push(k === a[0].length ? this.queue.shift() : (this.queue[0] = a.map(x => x.subarray(k)), a.map(x => x.subarray(0, k)))); n += k; }
    this.queued -= n;
    const arrs = []; for (let c = 0; c < ch; c++) { const o = new Float32Array(n); let k = 0; for (const t of take) { o.set(t[c], k); k += t[c].length; } arrs.push(o); }
    this.place(arrs);
  }
  if (this.failed) { this.done = true; if (!this.nodes.size) this.finish(); return; }
  // feed the decoder while what is placed and decoded is short of the lookahead
  const ahead = this.next - ctx.currentTime + this.queued / sr;
  if (ahead < STREAM_AHEAD_S + STREAM_PIECE_S && !this.dec.done && this.dec.queued < 8) this.dec.feed(12);
  else if (this.dec.done && !this.draining) {
    this.draining = true;
    const dec = this.dec;
    dec.flush().then(() => {
      if (this.dec !== dec) return;
      this.draining = false;
      this.dec.exhausted = true;
      this.pump();
    }, () => { this.draining = false; });
  }
  if (this.dec.exhausted && this.queued === 0) {
    if (this.loop && this.endFrame > this.loopA) { this.restart(this.loopA); }  // the loop again, from loopStart
    else { this.place(Array.from({ length: this.clip.channels }, () => new Float32Array(0)), true);   // the resampler's tail
           this.done = true; AUDIO_STREAMING.delete(this); if (!this.nodes.size) this.finish(); }
  }
};
AudioStreamVoice.prototype.stop = function (when) {
  const t = Math.max(when || 0, this.ctx.currentTime);
  this.stopAt = Math.min(this.stopAt, t);
  for (const s of this.nodes) { try { s.stop(t); } catch (e) {} }
  this.done = true; AUDIO_STREAMING.delete(this);
  if (this.dec) { this.dec.close(); this.queue = []; this.queued = 0; }
  if (!this.nodes.size) this.finish();
};
AudioStreamVoice.prototype.finish = function () {
  if (this.ended) return;
  this.ended = true; AUDIO_STREAMING.delete(this);
  if (this.dec) this.dec.close();
  const cb = this.onended;
  if (cb) setTimeout(() => cb(), 0);
};
// one timer for every streaming voice (four a second; STREAM_AHEAD_S covers a throttled page)
const AUDIO_STREAMING = new Set();
setInterval(() => { for (const v of Array.from(AUDIO_STREAMING)) { try { v.pump(); } catch (e) { v.failed = true; } } }, 250);

// ---- STREAMED CLIPS OFF THE MAIN THREAD (2026-12-09, GH3b) ------------------------------------
// GH3b measured the main-thread player above failing: the page's main thread stalls for seconds at boot
// and on a room change (texture uploads, the wasm's own work), and a player that decodes on a timer and
// places AudioBuffers from the main thread cannot sound through that: 346 underruns over the walk, 146 s
// of beds lost at boot alone, a room's first bed measuring up to 9 LU low. So, where the browser has
// AudioWorklet and Workers: a WORKER decodes (WebCodecs) and resamples (the same resampler) and posts
// pieces straight to an AUDIO WORKLET, which plays them on the audio thread. The main thread only starts
// and stops voices. Every piece carries its output frame, and the worklet places it by the context's own
// frame count from the voice's start frame: a start group's members stay sample-locked, and a piece that
// arrives late is cut to the frames still ahead (a gap, never a shift). The decoded head (the clip's
// first seconds, kept with the clip) is resampled here and handed to the worklet before the start, so a
// start costs nothing; the worker skips the frames it covers. Without AudioWorklet or Workers: the
// main-thread player above.
const STREAM_WL_AHEAD_S = 8;                    // decoded and posted ahead of the play position
function audioStreamWorkerSource() {
  return `'use strict';
const AudioResampler = ${AudioResampler.toString()};
AudioResampler.prototype.push = ${AudioResampler.prototype.push.toString()};
const audioStreamDecoder = ${audioStreamDecoder.toString()};
let V = null;
onmessage = ev => {
  const m = ev.data;
  if (m.go) {
    const c = m.go;
    const offs = new Uint32Array(c.offs);
    const clip = { data: new Uint8Array(c.data), offs, count: offs.length - 1, desc: new Uint8Array(c.desc), channels: c.channels, sampleRate: c.sampleRate, length: c.length };
    V = { clip, port: m.port, rs: new AudioResampler(c.sampleRate, c.outRate, c.channels), out: 0, skipOut: c.skipOut,
          loopA: c.loopA, end: c.endFrame, loop: c.loop, consumed: 0, ahead: Math.round(${STREAM_WL_AHEAD_S} * c.outRate), dec: null, stop: false };
    V.port.onmessage = e => {
      if (e.data.free) for (const a of e.data.free) if (FREE.length < 64) FREE.push(a);
      if (e.data.consumed !== undefined) { V.consumed = e.data.consumed; pump(); }
      if (e.data.stop) { V.stop = true; if (V.dec) V.dec.close(); }
    };
    restart(0);
    pump();
  }
};
// The pieces travel in a pool: each is copied into a buffer the worklet hands back once it has played it ({ free }).
// (Fresh buffers per piece piled up in the worklet's scope, which almost never collects: GH3c's renderer grew
// ~1.2 MB/s of streamed audio, 117,000 4-KB array buffers by minute 19.)
const FREE = [], PIECE_CAP = 4096;
function pooled(n) {
  for (let i = FREE.length - 1; i >= 0; i--) if (FREE[i].length >= n) { const a = FREE[i]; FREE[i] = FREE[FREE.length - 1]; FREE.pop(); return a; }
  return new Float32Array(Math.max(n, PIECE_CAP));
}
function post(arrs, last) {
  const o = V.rs.push(arrs, last), n = o[0].length;
  if (!n) return;
  const at = V.out; V.out += n;
  if (at + n <= V.skipOut) return;                          // the head the worklet already has
  const from = Math.max(0, V.skipOut - at), len = n - from;
  const parts = o.map(a => { const b = pooled(len); b.set(from ? a.subarray(from) : a); return b; });
  V.port.postMessage({ at: at + from, n: len, ch: parts }, parts.map(a => a.buffer));
}
function restart(from) {
  if (V.dec) V.dec.close();
  V.queued = []; V.exhausted = false;
  const dec = audioStreamDecoder(V.clip, from, (arrs, at) => {
    if (V.dec !== dec || V.stop) return;
    const lim = V.end - at; if (lim <= 0) return;
    V.queued.push(lim < arrs[0].length ? arrs.map(x => x.subarray(0, lim)) : arrs);
    pump();
  }, () => { V.failed = true; V.port.postMessage({ done: true, failed: true }); });
  V.dec = dec;
}
let flushing = false;
function pump() {
  if (!V || V.stop || V.failed) return;
  while (V.queued.length) post(V.queued.shift());
  if (V.out - V.consumed > V.ahead) return;                 // far enough ahead: wait for the worklet to play some
  if (!V.dec.done) { if (V.dec.queued < 16) V.dec.feed(24); return; }
  if (flushing) return;
  flushing = true;
  const dec = V.dec;
  dec.flush().then(() => {
    flushing = false;
    if (V.dec !== dec || V.stop) return;
    while (V.queued.length) post(V.queued.shift());
    if (V.loop && V.end > V.loopA) { restart(V.loopA); pump(); }
    else { post(Array.from({ length: V.clip.channels }, () => new Float32Array(0)), true); V.port.postMessage({ done: true }); }
  }, () => { flushing = false; });
}`;
}
function audioStreamWorkletSource() {
  return `'use strict';
class BlissStream extends AudioWorkletProcessor {
  constructor(o) {
    super();
    this.ch = o.processorOptions.channels; this.q = []; this.start = Infinity; this.stopAt = Infinity; this.done = false; this.ended = false;
    this.under = 0; this.lastReport = 0; this.pos = null;
    this.port.onmessage = e => {
      const m = e.data;
      if (m.worker) { this.w = m.worker; this.w.onmessage = ev => this.take(ev.data); }
      if (m.at !== undefined) this.take(m);
      if (m.start !== undefined) this.start = m.start;
      if (m.stop !== undefined) this.stopAt = Math.min(this.stopAt, m.stop);
    };
  }
  take(m) {
    if (m.done) { this.done = true; if (m.failed) this.port.postMessage({ failed: true }); return; }
    if (m.at !== undefined) this.q.push(m);
  }
  process(inputs, outputs) {
    const out = outputs[0], n = out[0].length;
    if (this.ended) return false;
    const f0 = currentFrame;
    for (let c = 0; c < out.length; c++) out[c].fill(0);
    if (f0 + n <= this.start) return true;
    if (f0 >= this.stopAt) return this.end();
    // (diagnostic) the context's frame should step by one quantum each call; the steps it did not, the first 16
    if (this.lastF0 !== undefined && f0 - this.lastF0 !== n) {
      this.odd = (this.odd || 0) + 1;
      if ((this.steps || (this.steps = [])).length < 16) this.steps.push([this.pos, f0 - this.lastF0]);
    }
    this.lastF0 = f0;
    // THE FRAMES OF THIS QUANTUM on the voice's own timeline: from the context's frame in the quantum it starts in,
    // then a quantum further each call. (2026-12-13, GH3cdp gaps 2: every gap was a hole that began exactly on the
    // quantum boundary, 29-93 frames to a queued piece, 8 s queued and nothing dropped late, which is the same quantum
    // processed twice: the pieces it had played were gone the second time. Read off currentFrame, a repeated frame
    // replayed the timeline and a skipped one jumped it; counted, the voice plays on whole. The stop stays on the
    // context's clock, which the fade's gain automation runs on.)
    const p0 = this.pos !== null ? this.pos : f0 - this.start;
    let wrote = 0;
    while (this.q.length) {
      const b = this.q[0], len = b.n !== undefined ? b.n : b.ch[0].length;
      if (b.at + len <= p0) { this.late = (this.late || 0) + 1; this.give(this.q.shift()); continue; }     // all behind the play position: late, dropped
      if (b.at >= p0 + n) break;
      const s = Math.max(p0, b.at), e = Math.min(p0 + n, b.at + len);
      for (let c = 0; c < out.length; c++) { const src = b.ch[Math.min(c, b.ch.length - 1)]; out[c].set(src.subarray(s - b.at, e - b.at), s - p0); }
      wrote += e - s;
      if (e < b.at + len) break;
      this.give(this.q.shift());
    }
    const lim = this.stopAt - f0;                             // a stop inside this quantum: silence after it
    if (lim < n) for (let c = 0; c < out.length; c++) out[c].fill(0, Math.max(0, lim));
    const startIn = Math.max(0, -p0);                           // the quantum the voice starts in
    if (wrote < n - startIn && !(this.done && !this.q.length)) {
      this.under += 1;
      // (diagnostic) the gaps as runs of quanta: [voice frame it began at, quanta], the first 16
      if (this.run) this.run[1]++;
      else if ((this.runs || (this.runs = [])).length < 16) {
        // (diagnostic 2) the queue as the run began: pieces, the first one's start less p0 (-1: empty), frames queued
        // past p0, late pieces dropped so far, frames written this quantum, frames until a stop already asked for (-1: none)
        const q = this.q, last = q.length ? q[q.length - 1] : null;
        const lead = last ? last.at + (last.n !== undefined ? last.n : last.ch[0].length) - p0 : 0;
        this.run = [p0, 1, q.length, q.length ? q[0].at - p0 : -1, lead, this.late || 0, wrote, this.stopAt < Infinity ? this.stopAt - this.start - p0 : -1]; this.runs.push(this.run);
      }
    } else this.run = null;
    this.pos = p0 + n;
    if (this.w && this.pos - this.lastReport >= 4096) { this.lastReport = this.pos; this.w.postMessage({ consumed: this.pos }); }
    if (this.done && !this.q.length) return this.end();
    return true;
  }
  // a played piece back to the worker's pool (it leaves this scope, which almost never collects)
  give(b) { if (b && b.n !== undefined && this.w) this.w.postMessage({ free: b.ch }, b.ch.map(a => a.buffer)); }
  end() {
    if (!this.ended) { this.ended = true; while (this.q.length) this.give(this.q.shift()); this.port.postMessage({ ended: true, under: this.under, runs: this.runs || [], odd: this.odd || 0, steps: this.steps || [] }); }
    return false;
  }
}
registerProcessor('bliss-stream', BlissStream);`;
}
// The context's worklet module, once (audioInit); voices made before it is ready use the main-thread player.
function audioStreamWorkletInit(ctx) {
  if (!ctx || ctx.__blissStream || typeof AudioWorkletNode === 'undefined' || !ctx.audioWorklet || typeof Worker === 'undefined') return Promise.resolve(false);
  ctx.__blissStream = 'loading';
  const url = URL.createObjectURL(new Blob([audioStreamWorkletSource()], { type: 'text/javascript' }));
  return ctx.audioWorklet.addModule(url).then(() => { ctx.__blissStream = 'ready'; return true; },
    e => { ctx.__blissStream = 'failed'; console.warn('audio: streaming worklet unavailable, the main-thread player streams:', e && e.message || e); return false; });
}
let AUDIO_WORKER_URL = null;
// THE VOICE, worklet edition: the same surface as AudioStreamVoice (connect, start, stop, onended, loop points)
function AudioStreamWorkletVoice(ctx, clip) {
  this.ctx = ctx; this.clip = clip; this.buffer = clip;
  this.playbackRate = { value: 1 };
  this.loop = false; this.loopStart = 0; this.loopEnd = 0; this.onended = null;
  this.node = new AudioWorkletNode(ctx, 'bliss-stream', { numberOfInputs: 0, numberOfOutputs: 1, outputChannelCount: [clip.channels],
                                                           processorOptions: { channels: clip.channels } });
  this.ended = false;
  this.node.port.onmessage = e => {
    if (e.data.ended) { AUDIO.streamStats.underruns += e.data.under || 0; if (e.data.under) audioUnderrunNote(this, e.data.runs);
                         if (e.data.odd) audioClockNote(this, e.data.odd, e.data.steps); this.finish(); }
    if (e.data.failed) AUDIO.streamStats.fallback++;
  };
}
AudioStreamWorkletVoice.prototype.connect = function (n) { this.node.connect(n); return n; };
AudioStreamWorkletVoice.prototype.disconnect = function () { try { this.node.disconnect(); } catch (e) {} };
AudioStreamWorkletVoice.prototype.start = function (when) {
  const c = this.clip, ctx = this.ctx, cr = ctx.sampleRate, sr = c.sampleRate;
  const t0 = Math.max(when || 0, ctx.currentTime);
  const startFrame = this.startFrame = Math.ceil(t0 * cr);
  const loopA = this.loop ? Math.max(0, Math.min(c.length - 1, Math.round(this.loopStart * sr))) : 0;
  const endFrame = this.loop && this.loopEnd > 0 ? Math.min(c.length, Math.round(this.loopEnd * sr)) : c.length;
  // the head, resampled here exactly as the worker's resampler will (it skips what this covers)
  const rs = new AudioResampler(sr, cr, c.channels);
  const hf = Math.min(c.headFrames, endFrame);
  // (copied: at an unchanged rate the resampler hands back the clip's own head, which a transfer would detach)
  const head = (hf > 0 ? rs.push(c.head.map(a => a.subarray(0, hf))) : [new Float32Array(0)]).map(a => a.slice());
  const skipOut = head[0].length;
  if (skipOut) this.node.port.postMessage({ at: 0, ch: head }, head.map(a => a.buffer));
  // the worker: the clip's packets and their table (copied once per voice: ~0.7 MB), the timeline, a port to the worklet
  if (!AUDIO_WORKER_URL) AUDIO_WORKER_URL = URL.createObjectURL(new Blob([audioStreamWorkerSource()], { type: 'text/javascript' }));
  const w = this.worker = new Worker(AUDIO_WORKER_URL);
  const ch = new MessageChannel();
  this.node.port.postMessage({ worker: ch.port2 }, [ch.port2]);
  const bytes = c.data.slice(), offs = c.offs.slice();
  w.postMessage({ go: { data: bytes.buffer, offs: offs.buffer, desc: c.desc.slice().buffer, channels: c.channels, sampleRate: sr, length: c.length,
                        outRate: cr, skipOut, loopA, endFrame, loop: !!this.loop }, port: ch.port1 }, [bytes.buffer, offs.buffer, ch.port1]);
  this.node.port.postMessage({ start: startFrame });
  AUDIO.streamStats.voices++; AUDIO.streamStats.worklet = (AUDIO.streamStats.worklet || 0) + 1;
};
AudioStreamWorkletVoice.prototype.stop = function (when) {
  const t = Math.max(when || 0, this.ctx.currentTime);
  this.node.port.postMessage({ stop: Math.ceil(t * this.ctx.sampleRate) });
};
AudioStreamWorkletVoice.prototype.finish = function () {
  if (this.ended) return;
  this.ended = true;
  try { this.worker && this.worker.terminate(); } catch (e) {}
  try { this.node.disconnect(); } catch (e) {}
  const cb = this.onended;
  if (cb) setTimeout(() => cb(), 0);
};
// WHICH STREAMS GAP (diagnostic, 2026-12-13: a GH3cdp walk's 40 worklet underruns, two of them single voices of
// 9-12 quanta): each gap a worklet voice reported as it ended, [clip, ms of gap, seconds into the voice, page ms
// (performance.now, the clock waitStats' `at` uses) when it began, then the worklet's queue as it began: pieces, first
// piece's start less the play frame (-1: empty), frames queued past it, late pieces dropped, frames written, frames to
// the stop (-1: none)]. The last 64; bliss_diag's audioCache.stream.gaps.
function audioUnderrunNote(v, runs) {
  const log = AUDIO.streamStats.gaps || (AUDIO.streamStats.gaps = []);
  const ctx = v.ctx, cr = ctx.sampleRate, now = performance.now(), ct = ctx.currentTime;
  for (const [p0, q, ...state] of runs || []) {
    log.push([v.clip && v.clip.name, Math.round(q * 128 / cr * 1000), Math.round(p0 / cr * 100) / 100,
              Math.round(now - (ct - ((v.startFrame || 0) + p0) / cr) * 1000), ...state]);
    if (log.length > 64) log.shift();
  }
}
// THE CLOCK'S ODD STEPS (diagnostic, 2026-12-13): calls where the context's frame did not move one quantum on.
// AUDIO.streamStats.clockOdd counts them; clockSteps keeps the last 64 as [clip, seconds into the voice, frames
// stepped (0: the same quantum again), page ms]. bliss_diag's audioCache.stream.clockOdd / clockSteps.
function audioClockNote(v, odd, steps) {
  const st = AUDIO.streamStats, log = st.clockSteps || (st.clockSteps = []);
  st.clockOdd = (st.clockOdd || 0) + odd;
  const cr = v.ctx.sampleRate, now = performance.now(), ct = v.ctx.currentTime;
  for (const [p, step] of steps || []) {
    log.push([v.clip && v.clip.name, Math.round(p / cr * 100) / 100, step, Math.round(now - (ct - ((v.startFrame || 0) + p) / cr) * 1000)]);
    if (log.length > 64) log.shift();
  }
}
// which player a streamed clip gets
function audioStreamVoiceFor(ctx, clip) {
  return ctx.__blissStream === 'ready' ? new AudioStreamWorkletVoice(ctx, clip) : new AudioStreamVoice(ctx, clip);
}

// ---- THE CLIP CACHE HAS A BUDGET (2026-12-06, the long walk's renderer growth) ----------------------
// A decoded clip is float PCM in the page (outside the JS heap): 384 KB a second, stereo at 48 kHz, so a
// 64 s music stem is ~23 MB and the house's 688 clips ~4.5 GB. They were kept for the whole session, and a
// walk through every room left the renderer at ~5.6 GB. Now the cache holds at most AUDIO.clipBudget bytes
// (window.BLISS_AUDIO_CLIP_MB, default 512 MB): past it, the clips used longest ago are let go, never one a
// voice, a waiting line or a reverb slot is holding, nor one asked for in the last CLIP_KEEP_S seconds (the
// rooms around the listener are prewarmed again and again, so theirs stay). A clip let go of decodes again
// when next asked for, the miss path every first play already takes (its bytes usually come from the HTTP
// cache). A voice that is sounding keeps its own buffer whatever the cache does.
const CLIP_KEEP_S = 30, CLIP_RECENT_S = 5;
AUDIO.clipBytes = 0; AUDIO.clipUsed = new Map(); AUDIO.clipEvictions = 0;
AUDIO.clipInflight = 0; AUDIO.clipDeferred = 0; AUDIO.clipRatio = 24;   // PCM bytes per encoded byte, learnt
// reserve room for a decode of `enc` encoded bytes: its PCM estimate (encoded x the ratio learnt from
// finished decodes; 24 to start: 128 kbit/s to float stereo 48 kHz) joins clipInflight, after trimming
// with it counted. Returns the reservation, or -1 when the cache would still be over the budget.
function audioClipReserve(enc) {
  const est = Math.round(enc * AUDIO.clipRatio);
  AUDIO.clipInflight += est;
  audioClipTrim();
  if (AUDIO.clipBytes + AUDIO.clipInflight > AUDIO.clipBudget * 1.05) { AUDIO.clipInflight -= est; return -1; }
  return est;
}
// a finished decode refines the ratio (encoded size from the reservation)
function audioClipLearn(res, buf) {
  if (!(res > 0) || !buf || buf.stream) return;
  const enc = res / AUDIO.clipRatio, r = audioClipSize(buf) / enc;
  if (r > 1 && r < 200) AUDIO.clipRatio += (r - AUDIO.clipRatio) * 0.2;
}
// THE CLIP BUDGET: window.BLISS_AUDIO_CLIP_MB when set; otherwise 128 MB where music streams (2026-12-11, fp-memory
// GH3d: a streamed clip holds ~1 MB, and 512 MB, sized for whole decoded music, let 164 of them sit to 210 MB with no
// eviction) and 512 MB where it cannot (whole decoded stems). Read each time: project.json is not loaded at start.
Object.defineProperty(AUDIO, 'clipBudget', { configurable: true, get() {
  const set = typeof window !== 'undefined' && +window.BLISS_AUDIO_CLIP_MB;
  if (set > 0) return set * 1048576;
  const streams = typeof AudioDecoder !== 'undefined' && audioStreamCfg() !== false;
  return (streams ? 128 : 512) * 1048576;
} });
// a streamed clip holds its bytes and its decoded head; a decoded one its PCM
const audioClipSize = b => !b ? 0 : b.stream ? b.bytes + b.headFrames * b.channels * 4 : b.length * b.numberOfChannels * 4;
function audioClipTouch(name) { if (AUDIO.clipUsed.has(name)) AUDIO.clipUsed.set(name, performance.now()); }
function audioClipKeep(name, buf) {
  const old = AUDIO.clips.get(name);
  if (old) AUDIO.clipBytes -= audioClipSize(old);
  AUDIO.clips.set(name, buf);
  if (!buf) { AUDIO.clipUsed.delete(name); return; }
  AUDIO.clipBytes += audioClipSize(buf);
  AUDIO.clipUsed.set(name, performance.now());
  audioClipTrim();
}
function audioClipTrim() {
  const over = () => AUDIO.clipBytes + AUDIO.clipInflight > AUDIO.clipBudget;
  if (!over()) return;
  const held = new Set();                                   // buffers something is playing or about to
  for (const set of AUDIO.live.values()) for (const src of set) if (src.buffer) held.add(src.buffer);
  for (const q of AUDIO.voiceQueue || []) if (q && q.buf) held.add(q.buf);
  if (AUDIO.rev) for (const sl of AUDIO.rev.slots) if (sl && sl.conv && sl.conv.buffer) held.add(sl.conv.buffer);
  const keepName = AUDIO.voicePending && AUDIO.voicePending.name;
  // first what was asked for longest ago, past the keep window; then, still over, anything not asked
  // for in the last CLIP_RECENT_S (a room just left: its clips were prewarmed until a moment ago)
  const now = performance.now();
  for (const keep of [CLIP_KEEP_S, CLIP_RECENT_S]) {
    const cutoff = now - keep * 1000;
    const old = [...AUDIO.clipUsed].filter(([n, t]) => t < cutoff && n !== keepName && !held.has(AUDIO.clips.get(n)))
      .sort((a, b) => a[1] - b[1]);
    for (const [n] of old) {
      if (!over()) return;
      AUDIO.clipBytes -= audioClipSize(AUDIO.clips.get(n));
      AUDIO.clips.delete(n); AUDIO.clipUsed.delete(n); AUDIO.clipEvictions++;
      if (keep === CLIP_RECENT_S) AUDIO.clipEvictionsRecent = (AUDIO.clipEvictionsRecent || 0) + 1;
    }
  }
}
function audioTableStr(i) {
  return UTF8ToString(Module._bliss_table_str(i | 0));
}
// Decode everything the CURRENT SCENE names, before anyone can click — scoped to what
// the scene references, never the whole library. In order (the clip queue): what plays on start
// in a room that is drawn, then the rest of the drawn rooms, then the sleeping rooms'.
function audioPrewarmScene() {
  if (!AUDIO.ctx || typeof engineReady === 'undefined' || !engineReady) return;
  const def = COMPID.AudioSource;
  if (!def) return;
  const t = def[0];
  const f = def[1].clip;                 // field index BY NAME, never a literal
  if (t < 0 || f === undefined) return;
  const n = Module._bliss_comp_count(t);
  for (let i = 0; i < n; i++) {
    const e = Module._bliss_comp_instance_entity(t, i);
    if (e < 0) continue;
    if (Module._bliss_audio_dormant && Module._bliss_audio_dormant(e)) continue;   // the game will not play it now
    const name = audioTableStr(Module._bliss_comp_get(t, e, f));
    if (!name) continue;
    // ROOM BY ROOM (2026-11-28): a drawn room's clips first, a room one portal away's behind them,
    // and none from rooms further off: those load when they come near (game.html ▸ streamTick)
    // or when first played. An engine without the room list: drawn first, then everything.
    const pr = Module._bliss_render_region_wanted ? Module._bliss_render_region_wanted(e)
      : (Module._bliss_render_predicted_drawn && Module._bliss_render_predicted_drawn(e) !== 1 ? 1 : 0);
    if (pr < 0 || (pr >= 1 && typeof nearFirstSight === 'function' && nearFirstSight())) continue;
    const starts = def[1].play_on_start !== undefined && Module._bliss_comp_get(t, e, def[1].play_on_start) > 500;
    audioLoad(name, pr === 0 ? (starts ? 0 : 1) : 2);
  }
}

// ---- the mix --------------------------------------------------------------------
function audioSetBus(name, v, ramp) {
  const i = AUDIO.BUS_NAMES.indexOf(name);
  if (i >= 0 && AUDIO.buses[i]) audioRamp(AUDIO.buses[i].gain, Math.max(0, v), ramp || 0);
}
function audioSetMaster(v) { if (AUDIO.master) AUDIO.master.gain.value = Math.max(0, v); }
// The mix, applied: master honours the mute; each bus takes its own gain (ramped when a
// game moved it: G4 — a slider or a fade never zips). Saved per page.
function audioApplyMix(ramp) {
  AUDIO.MASTER_GAIN = AUDIO.mix.master;
  if (AUDIO.master) AUDIO.master.gain.value = AUDIO.muted ? 0 : AUDIO.mix.master;
  for (const b of AUDIO.BUS_NAMES) audioSetBus(b, AUDIO.mix[b] === undefined ? 1 : AUDIO.mix[b], ramp || 0);
}
function audioSaveMix() { try { localStorage.setItem(AUDIO.MIX_KEY, JSON.stringify(AUDIO.mix)); } catch (e) {} }
// the mixer's keys, by mixer index (world_api.h ▸ BUS_*)
AUDIO.MIX_KEYS = ['master', 'music', 'sfx', 'voice', 'ui', 'ambience'];
// A REQ_BUS shell request (world_audio_set_bus_volume): the engine already holds the new
// value; read it back, apply it ramped (the request's text is the ramp in MILLISECONDS),
// keep it. Both shells call this from their shell-request drain.
function audioMixRequest(mixBus, rampMsText) {
  const k = AUDIO.MIX_KEYS[mixBus];
  if (!k || !Module._bliss_bus_value) return;
  AUDIO.mix[k] = Module._bliss_bus_value(mixBus);
  audioApplyMix(Math.max(0, +rampMsText || 0) / 1000);
  audioSaveMix();
}
// The game's ducking gain on a MIXER bus (world_audio_duck_bus), ramped, never saved.
function audioDuck(mixBus, gain, ramp) {
  const b = AUDIO.MIX_TO_BUS[mixBus];
  if (mixBus === 0) { if (AUDIO.master) audioRamp(AUDIO.master.gain, AUDIO.muted ? 0 : AUDIO.MASTER_GAIN * gain, ramp); return; }
  if (b === undefined || b < 0 || !AUDIO.ducks[b]) return;
  audioRamp(AUDIO.ducks[b].gain, Math.max(0, gain), ramp);
}
// PAUSE holds the voice where it is (rate 0), and lets it go on when play resumes.
function audioPauseVoice(on) {
  for (const set of AUDIO.live.values()) for (const src of set)
    if (src.__bus === 3) src.playbackRate.value = on ? 0 : Math.max(0.25, src.__pitch || 1);
}

// ---- the listener (G6) -----------------------------------------------------------
// The ears: the first enabled AudioListener's world position and FACING, every frame
// (bliss_audio_ears, read off the world transform). Without a listener the ears sit at the
// origin facing -Z (the engine's forward).
function audioListen() {
  if (!AUDIO.ctx || !Module._bliss_audio_ears) return;
  const L = AUDIO.ctx.listener;
  const q = Module._bliss_audio_ears() >> 2, F = Module.HEAPF32;
  const [px, py, pz, fx, fy, fz, ux, uy, uz] = [0, 1, 2, 3, 4, 5, 6, 7, 8].map(i => F[q + i]);
  AUDIO.ear = { px, py, pz, fx, fy, fz };
  // .value, not a scheduled set: it takes effect now AND reads back now (a scheduled
  // value is invisible to .value until the audio thread has rendered past it)
  if (L.positionX) {
    L.positionX.value = px; L.positionY.value = py; L.positionZ.value = pz;
    L.forwardX.value = fx; L.forwardY.value = fy; L.forwardZ.value = fz;
    L.upX.value = ux; L.upY.value = uy; L.upZ.value = uz;
  } else {
    if (L.setPosition) L.setPosition(px, py, pz);
    if (L.setOrientation) L.setOrientation(fx, fy, fz, ux, uy, uz);
  }
  // a positioned voice follows its object (a moving emitter), once a frame
  for (const [e, set] of AUDIO.live) {
    if (e < 0) continue;
    let at = null;
    for (const src of set) {
      if (!src.__panner) continue;
      if (!at) { const a = Module._bliss_audio_entity_pos(e) >> 2; at = [F[a], F[a + 1], F[a + 2]]; }
      audioPlace(src.__panner, at[0], at[1], at[2]);
    }
  }
}
function audioPlace(p, x, y, z) {
  if (p.positionX) { p.positionX.value = x; p.positionY.value = y; p.positionZ.value = z; }
  else if (p.setPosition) p.setPosition(x, y, z);
}

// ---- the queue ---------------------------------------------------------------------
// Drained once per frame, and ALWAYS cleared. Record (shell/main.cpp, stride exported):
//   0 entity 1 clip 2 vol 3 pitch 4 bus 5 loop 6 x 7 z 8 op 9 fade 10 y 11 loop_start
//   12 loop_end 13 group 14 spatial 15 ref 16 max 17 rolloff
// ops: 0 play, 1 stop, 2 volume, 3 clip (named one-shot), 4 duck (mixer bus), 5 move
// A CLIP with loop set and entity <= -2 is a LOOPING CLIP with a handle (world_audio_loop_clip):
// filed under that key, so a stop, a volume or a move naming it reaches that voice alone.
// ops 6 shot, 7 pause, 8 resume: ONE LONG SOUND held by its handle (world_audio_shot_2d; audioShot* below)
const AUDIO_OP = { PLAY: 0, STOP: 1, VOLUME: 2, CLIP: 3, DUCK: 4, MOVE: 5, SHOT: 6, PAUSE: 7, RESUME: 8 };
function audioReq(F, o, stride, k) {
  const op = Math.round(F[o + 8]);
  const at = i => (stride > i ? F[o + i] : 0);
  const req = {
    ent: F[o + 0] | 0, op,
    name: op === AUDIO_OP.CLIP || op === AUDIO_OP.SHOT ? UTF8ToString(Module._bliss_audio_event_name(k)) : audioTableStr(F[o + 1]),
    vol: F[o + 2], pitch: F[o + 3], bus: F[o + 4] | 0, loop: F[o + 5] > 0.5,
    x: F[o + 6], z: F[o + 7], y: at(10), fade: Math.max(0, at(9)),
    loopStart: at(11), loopEnd: at(12), group: at(13) | 0,
    spatial: stride > 14 ? at(14) > 0.5 : true, ref: at(15) || 1, max: at(16) || 10000, rolloff: at(17),
    region: stride > 18 ? Math.round(F[o + 18]) : -1,
  };
  return req;
}
// ---- ONE LONG SOUND, HELD BY ITS HANDLE (world_audio_shot_2d) ---------------------------------------
// A narration, a recording: played once, paused and taken up again anywhere, and the engine told each frame how it
// stands (bliss_audio_shot_note), so a game times its captions by it. It keeps its own decoded sound, outside the clip
// cache, and drops it as it ends: a minute is ~11 MB, held for that minute. It waits for its clip and for the autoplay
// gate. Keyed like a looping clip (-1 - handle). On the voice bus it holds with the sim, as a voice line does, but
// does not queue there.
AUDIO.shots = new Map();
AUDIO.shotStats = { started: 0, ended: 0, failed: 0 };
const SHOT = { ENDED: 0, WAITING: 1, SOUNDING: 2, PAUSED: 3, FAILED: 4 };
function audioShotBytes(name) {
  const emb = window.BLISS_EMBEDDED_AUDIO, h = audioHooks();
  if (emb && emb[name]) return Promise.resolve(Uint8Array.from(atob(emb[name]), c => c.charCodeAt(0)).buffer);
  return ((h.ready && h.ready()) || Promise.resolve()).then(() => audioFetchQueued(name, audioUrls(name), 0).promise);
}
function audioShotOp(req) {
  if (req.op === AUDIO_OP.SHOT) {
    const s = { key: req.ent, name: req.name, bus: req.bus, vol: req.vol, fade: req.fade, buf: null, src: null, gain: null,
                at: 0, t0: 0, paused: false, failed: !AUDIO.ctx, done: false };
    AUDIO.shots.set(s.key, s);
    if (s.failed) { AUDIO.shotStats.failed++; return; }
    audioShotBytes(s.name).then(b => AUDIO.ctx.decodeAudioData(b)).then(buf => { if (!s.done) s.buf = buf; })
      .catch(e => { s.failed = true; AUDIO.shotStats.failed++; console.warn(`[bliss] audio "${s.name}" could not be played (${e && e.message || e})`); });
    return;
  }
  const s = AUDIO.shots.get(req.ent);
  if (!s) return;
  if (req.op === AUDIO_OP.PAUSE) { s.paused = true; audioShotSilence(s, req.fade); return; }
  s.paused = false;                                // RESUME: from where it was held, or from the second asked for
  if (req.loopStart >= 0) { audioShotSilence(s, 0); s.at = req.loopStart; }
  s.fade = req.fade;
}
function audioShotAt(s) { return s.src ? Math.min(s.buf.duration, s.at + Math.max(0, AUDIO.ctx.currentTime - s.t0)) : s.at; }
// its node let go (faded over `fade`), its place kept
function audioShotSilence(s, fade) {
  if (!s.src) return;
  s.at = audioShotAt(s);
  const src = s.src, g = s.gain;
  s.src = s.gain = null;
  src.onended = () => { try { g.disconnect(); } catch (e) {} };
  audioRamp(g.gain, 0, fade);
  try { src.stop(AUDIO.ctx.currentTime + fade + 0.02); } catch (e) { /* the context died under it */ }
}
function audioShotDrop(s, fade) { s.done = true; audioShotSilence(s, fade); s.buf = null; AUDIO.shots.delete(s.key); }
function audioShotStart(s) {
  const ctx = AUDIO.ctx, src = ctx.createBufferSource(), g = ctx.createGain();
  src.buffer = s.buf;
  g.gain.value = s.fade > 0 ? 0 : s.vol;
  if (s.fade > 0) audioRamp(g.gain, s.vol, s.fade);
  src.connect(g); g.connect(AUDIO.buses[s.bus] || AUDIO.master);
  s.src = src; s.gain = g; s.t0 = ctx.currentTime;
  src.onended = () => {                            // (only its own end: a held one's node has another)
    try { g.disconnect(); } catch (e) {}
    if (s.src !== src) return;
    s.src = s.gain = null; s.done = true; s.buf = null;
    AUDIO.shotStats.ended++;
  };
  if (s.at >= s.buf.duration) s.at = Math.max(0, s.buf.duration - 0.01);
  src.start(0, s.at);
  AUDIO.shotStats.started++; AUDIO.voices++;
}
// once a frame: start what can start, hold what the sim holds, and tell the engine
function audioShotFrame() {
  if (!AUDIO.shots.size || !Module._bliss_audio_shot_note) return;
  const runs = AUDIO.ctx && AUDIO.ctx.state === 'running';
  for (const s of Array.from(AUDIO.shots.values())) {
    const h = -1 - s.key;
    if (s.done) { AUDIO.shots.delete(s.key); Module._bliss_audio_shot_note(h, SHOT.ENDED, 0); continue; }
    if (s.failed) { Module._bliss_audio_shot_note(h, SHOT.FAILED, 0); continue; }
    const held = s.paused || (s.bus === 3 && audioHeld());
    if (held && s.src) audioShotSilence(s, 0.05);
    else if (!held && !s.src && s.buf && runs) audioShotStart(s);
    Module._bliss_audio_shot_note(h, s.paused ? SHOT.PAUSED : s.src ? SHOT.SOUNDING : SHOT.WAITING, Math.round((s.buf ? audioShotAt(s) : s.at) * 1000));
  }
}
function audioDrain() {
  audioSyncMute();
  try { audioDrainEvents(); } finally { audioShotFrame(); }
}
function audioDrainEvents() {
  if (AUDIO.ctx && AUDIO.ctx.state === 'running' && engineOK()) {
    try { audioListen(); } catch (e) { /* the ears are presentation: never block the queue */ }
    try { audioRooms(); audioReverbFrame(); } catch (e) { /* rooms are presentation too */ }
  }
  const n = Module._bliss_audio_event_count();
  if (!n) return;
  const p = Module._bliss_audio_events() >> 2, stride = Module._bliss_audio_event_stride(), F = Module.HEAPF32;
  if (!AUDIO.ctx || AUDIO.ctx.state !== 'running') {
    // nobody could hear it — except a VOICE line (bus 3) waits, and a duck still applies
    // (it is a level, not a sound: the music must come up ducked)
    for (let k = 0; k < n; k++) {
      const req = audioReq(F, p + k * stride, stride, k);
      if (req.op === AUDIO_OP.DUCK) { if (AUDIO.ctx) audioDuck(req.bus, req.vol, 0); continue; }
      if (req.op >= AUDIO_OP.SHOT) { audioShotOp(req); continue; }                 // it waits for the gate
      if (req.op === AUDIO_OP.STOP && AUDIO.shots.has(req.ent)) { audioShotDrop(AUDIO.shots.get(req.ent), 0); continue; }
      if (req.op !== AUDIO_OP.PLAY || req.bus !== 3 || req.loop) continue;
      AUDIO.voicePending = req;
    }
    Module._bliss_audio_events_clear();
    if (AUDIO.ctx && AUDIO.voicePending) audioLoad(AUDIO.voicePending.name);
    return;
  }
  audioVoicePendingStart();
  const groups = new Map();
  for (let k = 0; k < n; k++) {
    const req = audioReq(F, p + k * stride, stride, k);
    if (req.op >= AUDIO_OP.SHOT) { audioShotOp(req); continue; }
    if (req.op === AUDIO_OP.STOP && AUDIO.shots.has(req.ent)) { audioShotDrop(AUDIO.shots.get(req.ent), req.fade); continue; }
    if (req.op === AUDIO_OP.STOP) { audioStopEntity(req.ent, req.fade); continue; }
    if (req.op === AUDIO_OP.DUCK) { audioDuck(req.bus, req.vol, req.fade); continue; }
    if (req.op === AUDIO_OP.VOLUME) { audioSetVoiceVolume(req.ent, req.vol, req.fade); continue; }
    if (req.op === AUDIO_OP.MOVE) { audioMoveClip(req); continue; }
    if (req.op === AUDIO_OP.CLIP && req.loop && req.ent <= -2) {
      // a looping clip: started once (a replay of one already sounding is not), and it waits
      // for its clip like any loop
      if (audioLoopLive(req.ent)) continue;
      const buf = audioClip(req.name);
      if (buf) { audioStartVoice(req, buf); AUDIO.clipLoops++; continue; }
      const token = { ent: req.ent, req, t0: performance.now() };
      AUDIO.waiting.add(token);
      audioLoad(req.name).then(b => {
        if (!AUDIO.waiting.delete(token)) return;   // stopped or scene replaced meanwhile
        if (b && AUDIO.ctx && AUDIO.ctx.state === 'running') { audioStartVoice(token.req, b); AUDIO.clipLoops++; audioWaitedVolume(token); audioWaitDone(token); }
      });
      continue;
    }
    if (req.op === AUDIO_OP.CLIP) {
      // a one-shot with no object: miss-once-hit-after like any cue, filed under -1
      req.ent = -1; req.loop = false;
      const buf = audioClip(req.name);
      if (buf) { audioStartVoice(req, buf); AUDIO.clipShots++; }
      continue;
    }
    // PLAY. A loop already sounding (or waiting) for this source is not started twice.
    if (req.loop && audioLoopLive(req.ent)) continue;
    if (req.group > 0) {                       // a start group collects, then starts at once
      if (!groups.has(req.group)) groups.set(req.group, []);
      groups.get(req.group).push(req);
      continue;
    }
    const buf = audioClip(req.name);
    if (buf) { audioStartVoice(req, buf); continue; }
    // NOT DECODED YET. Miss-once-hit-after is right for a stray cue and wrong for a loop
    // (it gets exactly one request) and for a voice line: those wait for their clip.
    if (!req.loop && req.bus !== 3) continue;
    const token = { ent: req.ent, req, t0: performance.now() };
    AUDIO.waiting.add(token);
    audioLoad(req.name).then(b => {
      if (!AUDIO.waiting.delete(token)) return;   // stopped or scene replaced meanwhile
      if (b && AUDIO.ctx && AUDIO.ctx.state === 'running') { audioStartVoice(req, b); audioWaitedVolume(token); audioWaitDone(token); }
    });
  }
  for (const reqs of groups.values()) audioStartGroup(reqs);
  Module._bliss_audio_events_clear();
}

// PLAY TO FIRST SOUND (2026-12-09, GH3's quiet first beds): every play that had to wait for its clip (a loop,
// a voice line or a start group's member), from the request to the voice starting; the worst eight by name.
// BlissDiag.mem carries it (audioCache.waits).
AUDIO.waitStats = { n: 0, totalMs: 0, maxMs: 0, worst: [] };
function audioWaitDone(token) {
  if (!token || !token.t0) return;
  const ms = Math.round(performance.now() - token.t0), w = AUDIO.waitStats;
  w.n++; w.totalMs += ms; if (ms > w.maxMs) w.maxMs = ms;
  w.worst.push([token.req && token.req.name, ms, Math.round(token.t0)]);
  w.worst.sort((a, b) => b[1] - a[1]); if (w.worst.length > 8) w.worst.length = 8;
}

// START GROUP (G3): wait for every member's clip, then start them all at ONE context time,
// so stems of one piece cannot drift by however long each decode happened to take.
function audioStartGroup(reqs) {
  const tokens = reqs.map(r => ({ ent: r.ent, req: r, t0: performance.now() }));
  for (const t of tokens) AUDIO.waiting.add(t);
  Promise.all(reqs.map(r => audioLoad(r.name))).then(bufs => {
    if (!AUDIO.ctx || AUDIO.ctx.state !== 'running') return;
    const at = AUDIO.ctx.currentTime + 0.05;
    let n = 0;
    reqs.forEach((r, i) => {
      if (!AUDIO.waiting.delete(tokens[i]) || !bufs[i]) return;
      audioStartVoice(r, bufs[i], at); audioWaitedVolume(tokens[i]); audioWaitDone(tokens[i]); n++;
    });
    if (n) AUDIO.groups++;
  });
}

// A LOOPING CLIP CARRIED (world_audio_move_clip): its panner, and the room it is heard in (the
// room gate follows on the next frame, audioRooms). A start still waiting for its clip takes it.
function audioMoveClip(req) {
  for (const t of AUDIO.waiting)
    if (t.ent === req.ent && t.req) { t.req.x = req.x; t.req.y = req.y; t.req.z = req.z; t.req.region = req.region; }
  const set = AUDIO.live.get(req.ent);
  if (set) for (const src of set) {
    if (src.__retired) continue;
    if (src.__panner) audioPlace(src.__panner, req.x, req.y, req.z);
    src.__region = req.region;
  }
}

// LIVE VOLUME (G2): every voice of this entity, ramped. A start still waiting for its clip keeps
// the latest volume and its ramp (2026-11-30, audio's loudness walk): it starts at the volume it
// was asked at, then ramps for what is left of the ramp (audioWaitedVolume). Before, the VOLUME
// found no voice and was dropped, so a loop played at 0 and faded in stayed silent; and a target
// copied straight into the request would have started it at full volume with no fade.
function audioSetVoiceVolume(e, vol, ramp) {
  for (const t of AUDIO.waiting) if (t.ent === e) t.vol = { vol, ramp, at: performance.now() };
  audioRampLive(e, vol, ramp);
}
// a waited start, just begun: the volume asked for while it waited, over the rest of its ramp
function audioWaitedVolume(t) {
  if (!t.vol) return;
  audioRampLive(t.ent, t.vol.vol, Math.max(0, t.vol.ramp - (performance.now() - t.vol.at) / 1000));
}
function audioRampLive(e, vol, ramp) {
  const set = AUDIO.live.get(e);
  if (set) for (const src of set) {
    src.__vol = vol;
    if (src.__gain && !src.__retired) audioRamp(src.__gain.gain, vol, ramp);
  }
}

// a voice line held while the context was not running: started once it runs
function audioVoicePendingStart() {
  const req = AUDIO.voicePending;
  if (!req || !AUDIO.ctx || AUDIO.ctx.state !== 'running') return;
  AUDIO.voicePending = null;
  const buf = audioClip(req.name);
  if (buf) { audioStartVoice(req, buf); return; }
  audioLoad(req.name).then(b => { if (b && AUDIO.ctx && AUDIO.ctx.state === 'running') audioStartVoice(req, b); });
}

function audioHeld() {
  const h = audioHooks();
  return !!(h.held && h.held());
}

// Build and start one voice (immediate, deferred and grouped starts all come here).
// `when` is a context time for a group; undefined = now.
// THE VOICE BUS IS A QUEUE: a voice-bus request waits for the line playing to end.
function audioStartVoice(req, buf, when) {
  if (req.bus === 3 && AUDIO.voiceLive && !AUDIO.voiceLive.__retired) { AUDIO.voiceQueue = [{ req, buf }]; return; }
  const ctx = AUDIO.ctx;
  const src = buf.stream ? audioStreamVoiceFor(ctx, buf) : ctx.createBufferSource();
  src.buffer = buf;
  src.playbackRate.value = Math.max(0.25, req.pitch);
  src.loop = req.loop;
  // LOOP POINTS (G5): play from 0, then repeat [loopStart, loopEnd] — an intro, then the loop
  if (req.loop && (req.loopStart > 0 || req.loopEnd > 0)) {
    const end = req.loopEnd > 0 ? Math.min(req.loopEnd, buf.duration) : buf.duration;
    if (end > req.loopStart) { src.loopStart = req.loopStart; src.loopEnd = end; }
  }
  const g = ctx.createGain();
  g.gain.value = req.vol;
  const t0 = when !== undefined ? when : ctx.currentTime;
  if (req.fade > 0) {                // a crossfade's incoming side rises from silence
    g.gain.setValueAtTime(0, t0);
    g.gain.linearRampToValueAtTime(req.vol, t0 + req.fade);
  }
  // WHERE IT IS HEARD FROM (G6). Music and ui are never placed; everything else that asks
  // to be is a PannerNode against the listener's position and facing.
  let panner = null;
  const placed = req.spatial && req.bus !== 1 && req.bus !== 2;
  if (placed && ctx.createPanner) {
    panner = ctx.createPanner();
    panner.panningModel = 'equalpower';
    panner.distanceModel = 'inverse';
    panner.refDistance = Math.max(0.001, req.ref);
    panner.maxDistance = Math.max(panner.refDistance, req.max);
    panner.rolloffFactor = Math.max(0, req.rolloff);
    audioPlace(panner, req.x, req.y, req.z);
    src.connect(panner); panner.connect(g);
  } else src.connect(g);
  const bus = Math.max(0, Math.min(AUDIO.buses.length - 1, req.bus));
  // THE ROOM GATE: open now if this voice's room is heard from where the listener is
  const gate = ctx.createGain();
  const region = req.ent >= 0 && Module._bliss_audio_entity_region ? Module._bliss_audio_entity_region(req.ent) : req.region;
  gate.gain.value = audioHeard(region) ? 1 : 0;
  g.connect(gate);
  gate.connect(AUDIO.buses[bus] || AUDIO.master);
  // AUDIO.voices only ever goes up, and only when a voice really started: WebAudio is
  // otherwise unobservable from outside the page. AUDIO.loops goes both ways.
  let set = AUDIO.live.get(req.ent);
  if (!set) AUDIO.live.set(req.ent, set = new Set());
  set.add(src);
  src.__ent = req.ent;
  src.__loop = req.loop;
  src.__clip = req.name;      // so a test can ask WHICH track is playing
  src.__bus = req.bus; src.__pitch = req.pitch; src.__vol = req.vol;
  src.__gain = g;             // a fading stop and a live volume ramp this
  src.__gate = gate; src.__region = region; src.__heard = gate.gain.value > 0.5;
  src.__panner = panner;
  src.__startAt = t0;         // a start group's members share it
  if (req.bus === 3) { AUDIO.voiceLive = src; if (audioHeld()) src.playbackRate.value = 0; }
  if (req.loop) AUDIO.loops++;
  src.onended = () => {
    audioKill(src);
    if (AUDIO.voiceLive === src) {
      AUDIO.voiceLive = null;
      const next = AUDIO.voiceQueue.shift();
      if (next && AUDIO.ctx && AUDIO.ctx.state === 'running') audioStartVoice(next.req, next.buf);
    }
  };
  try { src.start(t0); AUDIO.voices++; } catch (e) { /* context died under us */ }
}

// ---- ROOMS: who hears what, and the room's reverb (docs/portals.md) -----------------------------
// Is a voice in room `r` heard from where the listener is? No room (-1): always. Otherwise the
// room must be awake and, when the listener is in a room, be that room.
function audioHeard(r, L) {
  if (r === undefined || r < 0 || !Module._bliss_region_awake) return true;
  if (L === undefined) L = AUDIO.listenerRegion === undefined ? Module._bliss_audio_listener_region() : AUDIO.listenerRegion;
  return !!Module._bliss_region_awake(r) && (L < 0 || r === L);
}
// Once a frame: the listener's room, and every live voice's gate. A gate that changes because
// the LISTENER changed rooms (a portal) ramps over the destination's crossfade, together with
// the reverb; one that changes because a room fell asleep or woke ramps quickly.
function audioRooms() {
  if (!Module._bliss_audio_listener_region) return;
  const L = Module._bliss_audio_listener_region();
  const moved = AUDIO.listenerRegion !== undefined && L !== AUDIO.listenerRegion;
  if (moved) AUDIO.roomMoves = (AUDIO.roomMoves || 0) + 1;
  AUDIO.listenerRegion = L;
  const fade = moved ? audioZoneFade() : 0.25;
  const awake = new Map();
  const heard = r => {
    if (r < 0) return true;
    if (!awake.has(r)) awake.set(r, !!Module._bliss_region_awake(r));
    return awake.get(r) && (L < 0 || r === L);
  };
  for (const [e, set] of AUDIO.live) {
    const re = e >= 0 ? Module._bliss_audio_entity_region(e) : null;
    for (const src of set) {
      if (!src.__gate || src.__retired) continue;
      if (re !== null) src.__region = re;
      const h = heard(src.__region);
      if (h === src.__heard) continue;
      src.__heard = h;
      audioRamp(src.__gate.gain, h ? 1 : 0, fade);
    }
  }
}
// the crossfade INTO the listener's zone now (seconds), or half a second with none
function audioZoneFade() {
  const z = Module._bliss_audio_reverb_zone ? Module._bliss_audio_reverb_zone() : -1;
  if (z < 0) return 0.5;
  const q = Module._bliss_audio_reverb_params(z) >> 2;
  return Math.max(0, Module.HEAPF32[q + 4]);
}

// THE REVERB: two slots, so a change of zone is a crossfade and never a cut. Built lazily on the
// first frame that has a zone (a game with no AudioReverb pays nothing).
function audioReverbBuild() {
  const ctx = AUDIO.ctx;
  const rev = { input: ctx.createGain(), amb: ctx.createGain(), slots: [], active: -1, zone: -1, key: '', switches: 0 };
  rev.amb.gain.value = 0;
  // sends: sfx and voice whole, ambience by the zone's ambience_send (beds carry their own room);
  // music and ui stay dry
  AUDIO.ducks[0].connect(rev.input);
  AUDIO.ducks[3].connect(rev.input);
  AUDIO.ducks[4].connect(rev.amb);
  rev.amb.connect(rev.input);
  for (let i = 0; i < 2; i++) {
    const pre = ctx.createDelay(1.0), conv = ctx.createConvolver(), damp = ctx.createBiquadFilter(), out = ctx.createGain();
    damp.type = 'lowpass';
    out.gain.value = 0;
    rev.input.connect(pre); pre.connect(conv); conv.connect(damp); damp.connect(out); out.connect(AUDIO.master);
    rev.slots.push({ pre, conv, damp, out, zone: -1, key: '' });
  }
  AUDIO.rev = rev;
  return rev;
}
// A GENERATED IMPULSE RESPONSE: stereo noise falling 60 dB over `decay` seconds (the damping is
// the slot's lowpass, so an authored response is damped the same way). Seeded, so a room always
// sounds the same; cached by decay.
AUDIO.impulses = new Map();
function audioImpulse(decay) {
  const d = Math.min(8, Math.max(0.05, decay));
  const key = d.toFixed(3);
  if (AUDIO.impulses.has(key)) return AUDIO.impulses.get(key);
  const ctx = AUDIO.ctx, sr = ctx.sampleRate, len = Math.max(1, Math.floor(sr * d));
  const buf = ctx.createBuffer(2, len, sr);
  for (let ch = 0; ch < 2; ch++) {
    const data = buf.getChannelData(ch);
    let seed = (0x9e3779b9 ^ (ch * 0x85ebca6b)) >>> 0;
    for (let i = 0; i < len; i++) {
      seed ^= seed << 13; seed >>>= 0; seed ^= seed >>> 17; seed ^= seed << 5; seed >>>= 0;
      data[i] = (seed / 4294967296 * 2 - 1) * Math.pow(10, -3 * i / len);
    }
  }
  AUDIO.impulses.set(key, buf);
  return buf;
}
// Once a frame: follow the listener's zone. A new zone (or new parameters: the editor's live
// tweaks) goes into the idle slot and the two crossfade over the NEW zone's fade. An authored
// impulse that is not decoded yet keeps the old zone sounding until it is.
function audioReverbFrame() {
  if (!Module._bliss_audio_reverb_zone) return;
  const z = Module._bliss_audio_reverb_zone();
  let rev = AUDIO.rev;
  if (z < 0 && !rev) return;
  if (!rev) rev = audioReverbBuild();
  let key = 'none', p = null, impulse = '';
  if (z >= 0) {
    const q = Module._bliss_audio_reverb_params(z) >> 2, F = Module.HEAPF32;
    p = { wet: F[q], decay: F[q + 1], pre: F[q + 2], damping: F[q + 3], fade: F[q + 4], amb: F[q + 5] };
    impulse = F[q + 6] ? audioTableStr(F[q + 6]) : '';
    key = z + '|' + impulse + '|' + [p.wet, p.decay, p.pre, p.damping, p.amb].map(v => v.toFixed(3)).join(',');
  }
  if (key === rev.key) return;
  if (z < 0) {                                   // out of every zone: the active slot fades
    const prev = rev.slots[rev.active];
    if (prev) audioRamp(prev.out.gain, 0, 0.5);
    rev.zone = -1; rev.key = key; rev.active = -1; rev.switches++;
    return;
  }
  let buf;
  if (impulse) {
    buf = audioClip(impulse);
    if (buf && buf.stream) buf = null;           // an impulse must be whole (project.json audio_stream.decoded)
    if (!buf) {
      if (!AUDIO.clips.has(impulse)) return;     // still decoding: the old zone sounds on, ask next frame
      buf = audioImpulse(p.decay);               // known missing: the parametric one, never silence
    }
  } else buf = audioImpulse(p.decay);
  const same = rev.slots[rev.active];
  const sameZone = !!same && same.zone === z && same.conv.buffer === buf;
  const s = sameZone ? same : rev.slots[rev.active === 0 ? 1 : 0];
  const prev = sameZone ? null : same;
  s.pre.delayTime.value = Math.min(1, Math.max(0, p.pre));
  s.damp.frequency.value = Math.max(20, Math.min(AUDIO.ctx.sampleRate / 2, p.damping));
  if (s.conv.buffer !== buf) s.conv.buffer = buf;
  s.zone = z; s.key = key;
  audioRamp(s.out.gain, p.wet, p.fade);
  if (prev) audioRamp(prev.out.gain, 0, p.fade);
  audioRamp(rev.amb.gain, p.amb, p.fade);
  rev.active = rev.slots.indexOf(s);
  rev.zone = z; rev.key = key; rev.impulse = impulse; rev.switches++;
}
