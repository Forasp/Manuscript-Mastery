// THE DATA PACK, FETCHED EARLY (docs/shipping.md ▸ The data pack). Linked into bliss.js with
// --pre-js only when the build has a data pack (CMakeLists ▸ BLISS_DATA_PACK), so it runs when
// bliss.js does: the pack downloads while the wasm downloads and compiles, not after. The shell's
// loadDataPack takes what this fetched (Module.blissDataPackFetch: an ArrayBuffer, or {error}).
// Not in node (the scene compiler, build_determinism.js: they read the file), and not on a built
// single-file page, which carries the pack inline (window.BLISS_DATA_PACK_B64).
if (typeof window === 'object' && typeof fetch === 'function' && !window['BLISS_DATA_PACK_B64'])
  Module['blissDataPackFetch'] = fetch('game_data.bdp').then(
    r => r.ok ? r.arrayBuffer() : { error: 'HTTP ' + r.status },
    e => ({ error: String((e && e.message) || e) }));
