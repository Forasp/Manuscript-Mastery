// A project's BOOT settings, applied to an engine module before bliss_init —
// the same way the game shell boots a built game (game.html ▸ applyBootCaps):
//
//   "heaps": { "persistent": 64, "sim": 512, ... }    MB per heap (bliss_init_config)
//   "caps":  { "entities": 16384, "renders": 12000, "colliders": 4096,
//              "ui_nodes": 1024, "scene_roots": 4096, "collider_pairs": 2048,
//              "scene_kb": 4096, "save_kb": 8192, "strings": 16384, "strings_kb": 1024,
//              "components": { "SomeType": 256 } }     pool sizes (bliss_set_cap)
//
// Every node tool that boots the engine for a PROJECT goes through here, so a
// project whose scene outgrows the engine's default pools compiles, publishes
// and simulates exactly as it plays.
'use strict';
const fs = require('fs');
const path = require('path');

const CAP_NAMES = ['entities', 'ui_nodes', 'renders', 'colliders', 'collider_pairs',
                   'scene_roots', 'scene_kb', 'save_kb', 'strings', 'strings_kb',
                   'physics_bodies', 'physics_colliders', 'physics_pairs', 'physics_solver_colliders', 'strings_max', 'strings_max_kb'];

function applyCaps(M, caps) {
  if (!caps || !M._bliss_set_cap) return 0;
  let n = 0;
  const set = (name, v) => {
    if (!Number.isFinite(+v)) return;
    if (M.ccall('bliss_set_cap', 'number', ['string', 'number'], [name, +v | 0])) ++n;
    else console.warn(`project caps: "${name}" was refused`);
  };
  for (const k of CAP_NAMES) if (caps[k] !== undefined) set(k, caps[k]);
  for (const [t, v] of Object.entries(caps.components || {})) set('component:' + t, v);
  return n;
}

function applyHeaps(M, h) {
  if (!h || !M._bliss_init_config) return false;
  const d = { persistent: 64, sim: 512, asset: 1024, frame: 64, debug: 256, ...h };
  return !!M._bliss_init_config(d.persistent | 0, d.sim | 0, d.asset | 0, d.frame | 0, d.debug | 0);
}

// caps (and, with { heaps: true }, heaps) from a parsed project.json; null: nothing.
// Heaps are opt-in: a project's release heaps can be ~2 GB, which a one-shot compile
// or publish does not need. But its SIM heap it does need: the component pools the caps
// size live there, and a project that raises them past what the default dev heaps hold
// (dev_small, 32 MB of sim) compiled with pools that did not fit (2026-11-26: a 20,000-item
// level's MeshRenderer pool, "attach MeshRenderer failed"). { heaps: 'sim' } takes the
// project's persistent and sim heaps and keeps the rest small: what a compile or a publish
// boots with.
// PHYSICS RESIDENCY (docs/residency.md): a game with "residency": {"physics": true} sizes its physics
// pools for the regions occupied at once, not the whole scene. A TOOL builds every region at once (the scene
// compiler, a publish, the server's authoring and runs), so it boots with pools for all of them: the stored
// types' pools (colliders, RigidBody) at "all_regions_colliders" / "all_regions_bodies" (default 65,536 each)
// and the sim heap grown by what those pools take. The game itself never needs them: its .bsb load builds
// every region straight into its stored record. (The keys' first names, "house_colliders" / "house_bodies",
// are still read when the new ones are absent.)
function toolBootFor(pj) {
  const rz = pj && pj.residency;
  if (!rz || !rz.physics || !pj.caps) return { caps: pj && pj.caps, extraSimMb: 0 };
  const caps = JSON.parse(JSON.stringify(pj.caps));
  const hc = Math.max(+caps.colliders || 0, +(rz.all_regions_colliders || rz.house_colliders) || 65536);
  const hb = Math.max(+(caps.components || {}).RigidBody || 0, +(rz.all_regions_bodies || rz.house_bodies) || 65536);
  const extra = (hc - (+caps.colliders || 0)) * (142 + 26 + 4 * 3) + (hb - (+(caps.components || {}).RigidBody || 0)) * 518;
  caps.colliders = hc;
  caps.collider_pairs = Math.max(+caps.collider_pairs || 0, hc * 2);
  caps.components = Object.assign({}, caps.components, { RigidBody: hb });
  return { caps, extraSimMb: Math.ceil(extra / 1048576) + 16 };
}
function applyProjectBoot(M, pj, { heaps = false } = {}) {
  if (!pj) return;
  const tb = toolBootFor(pj);
  if (heaps === 'sim') {
    if (pj.heaps) applyHeaps(M, { persistent: pj.heaps.persistent || 16, sim: (pj.heaps.sim || 64) + tb.extraSimMb,
                                  asset: 16, frame: 2, debug: 8 });
  } else if (heaps) applyHeaps(M, Object.assign({}, pj.heaps, pj.heaps && pj.heaps.sim ? { sim: pj.heaps.sim + tb.extraSimMb } : {}));
  applyCaps(M, tb.caps);
}

// The project.json that owns a scene file (<project>/scenes/<x>.bscene|.bsb), or null.
function projectJsonForScene(scenePath) {
  if (!scenePath) return null;
  const p = path.join(path.dirname(path.resolve(scenePath)), '..', 'project.json');
  try { return JSON.parse(fs.readFileSync(p, 'utf8')); } catch (e) { return null; }
}

module.exports = { applyProjectBoot, applyCaps, applyHeaps, projectJsonForScene, CAP_NAMES, toolBootFor };
