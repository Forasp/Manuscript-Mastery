#!/usr/bin/env node
// DETERMINISM ACROSS BUILDS (2026-11-28; docs/shipping.md ▸ The release build). Two web builds of
// the same source — the dev server's Release and the shipping build (BLISS_SHIP: LTO, -O3 or -Oz)
// — must simulate BIT FOR BIT ALIKE, because co-op lets them play together (the build ID names
// the source, not the binary). This runs the same worlds through both, headless in node, and
// compares the state hash after EVERY tick.
//
//   node tests/build_determinism.js --a build/web/bliss.js --b build/web-ship/bliss.js
//        [--ticks 400] [--scenes x.bscene,y.bsb,...] [--commands cmds.json] [--models simple,advanced]
//
// The worlds, by default:
//   * every scene of every fixture project (tests/fixtures/projects/*/scenes/*.bscene);
//   * A PILE: a generated scene of 72 boxes — dropped onto a floor and each other (advanced
//     model), or placed overlapping for the simple model's positional response to push apart —
//     the contact-heavy case where an optimiser's freedom would show first, were there any (the
//     sim is fixed-point; this proves the builds agree that it is). It must actually move;
//   each under both physics models (project.json "physics_model": simple / advanced).
// --scenes / --commands run a game's own scenes and a scripted session instead (a game repo's
// published .bsb, the game ops it registered): a game's "replay hash".
// Exit 0 when every world agrees every tick, 1 on the first divergence (the tick and both hashes).
'use strict';
const fs = require('fs');
const path = require('path');
const cp = require('child_process');

const arg = (n, d) => { const i = process.argv.indexOf('--' + n); return i >= 0 ? process.argv[i + 1] : d; };
const REPO = path.join(__dirname, '..');

// ---- the child: one engine, one world, its hashes ------------------------------------------
if (process.argv.includes('--child')) {
  const { bootEngine, loadSceneXml } = require(path.join(REPO, 'tools', 'scene_compiler.js'));
  (async () => {
    const realLog = console.log; console.log = () => {};
    const M = await bootEngine(arg('engine'), true);
    const scene = arg('scene');
    if (scene && !scene.startsWith('pile:')) {
      const pb = require(path.join(REPO, 'tools', 'project_boot.js'));
      // a game's project.json (--project): its heaps and caps (a published .bsb sits outside it)
      pb.applyProjectBoot(M, arg('project') ? JSON.parse(fs.readFileSync(arg('project'), 'utf8')) : pb.projectJsonForScene(scene), { heaps: 'sim' });
    }
    // a build that ships its game's data beside the wasm (a data pack): loaded before init, as a page does
    if (M._bliss_data_pack_expected && M._bliss_data_pack_expected()) {
      const bytes = fs.readFileSync(path.join(path.dirname(path.resolve(arg('engine'))), 'game_data.bdp'));
      M.HEAPU8.set(bytes, M._bliss_data_pack_begin(bytes.length));
      if (M._bliss_data_pack_commit() < 0) throw new Error('the data pack: ' + M.UTF8ToString(M._bliss_data_pack_error()));
    }
    if (!M._bliss_init()) throw new Error('engine init failed');
    M._bliss_set_physics_model(arg('model') === 'advanced' ? 1 : 0);
    if (scene.startsWith('pile:')) loadSceneXml(M, pileScene(arg('model') === 'advanced'));
    else if (scene.endsWith('.bsb')) {
      const bytes = fs.readFileSync(scene);
      M.HEAPU8.set(bytes, M._bliss_bsb_buffer());
      if (!M._bliss_bsb_load(bytes.length)) throw new Error('invalid .bsb');
    } else loadSceneXml(M, fs.readFileSync(scene, 'utf8'));
    const commands = arg('commands') ? JSON.parse(fs.readFileSync(arg('commands'), 'utf8')) : [];
    // a command may name its entity ("entity_name": "Player"): the first object of that name
    const byName = {};
    for (let e = 0; e < M._bliss_high_index(); e++)
      if (M._bliss_object_alive(e)) { const n = M.UTF8ToString(M._bliss_object_name(e)); if (!(n in byName)) byName[n] = e; }
    for (const c of commands) if (c.entity_name !== undefined) c.entity = byName[c.entity_name] ?? -1;
    // "to_region": "Hall 2" — the args are that Region's occupancy box, centre at its floor
    // (milli; Region fields 1-3 centre, 4-6 half extents): a game's GOTO into a room
    const T_REGION = M.ccall('bliss_comp_find', 'number', ['string'], ['Region']);
    for (const c of commands) if (c.to_region !== undefined && T_REGION >= 0) {
      const r = byName[c.to_region];
      if (r === undefined) throw new Error('no Region object named ' + c.to_region);
      M._bliss_frame(0);
      const v = M._bliss_entity_view() >> 2, f = k => M._bliss_comp_get(T_REGION, r, k);
      c.args = [Math.round(M.HEAPF32[v + r * 10] * 1000) + f(1), Math.round(M.HEAPF32[v + r * 10 + 1] * 1000) + f(2) - f(5) + 300,
                Math.round(M.HEAPF32[v + r * 10 + 2] * 1000) + f(3)];
    }
    if (arg('sim-hz')) M._bliss_set_sim_hz(+arg('sim-hz'));
    commands.sort((a, b) => (a.tick | 0) - (b.tick | 0));
    const ticks = +arg('ticks', 400);
    const hashes = [];
    // where everything is at the start: the run reports how many objects MOVED (a still world
    // proves nothing about the builds' arithmetic)
    const poses = () => { const v = M._bliss_entity_view() >> 2, n = M._bliss_high_index(), out = [];
      for (let e = 0; e < n; e++) out.push(M._bliss_object_alive(e) ? [M.HEAPF32[v + e * 10], M.HEAPF32[v + e * 10 + 1], M.HEAPF32[v + e * 10 + 2]] : null);
      return out; };
    M._bliss_frame(0);
    const start = poses();
    const pushers = [];
    if (scene.startsWith('pile:') && arg('model') !== 'advanced')
      for (let e = 0; e < M._bliss_high_index(); e++) if (M._bliss_object_alive(e) && /^Box /.test(M.UTF8ToString(M._bliss_object_name(e)))) pushers.push(e);
    let ci = 0;
    const tStart = performance.now();
    for (let t = 1; t <= ticks; ++t) {
      while (ci < commands.length && (commands[ci].tick | 0) <= t) {
        const c = commands[ci++], a = c.args || [];
        M._bliss_cmd_game(c.op | 0, c.entity | 0, a[0] | 0, a[1] | 0, a[2] | 0, a[3] | 0);
      }
      // the simple model's pile is DRIVEN: one box a tick pushed into its neighbours (the same
      // input to both builds; the push-apart is the sim's)
      if (pushers.length) {
        const e = pushers[t % pushers.length];
        const x = M._bliss_object_get_pos_milli(e, 0), z = M._bliss_object_get_pos_milli(e, 2);
        M._bliss_object_set_pos_milli(e, x - Math.sign(x) * 180, M._bliss_object_get_pos_milli(e, 1), z - Math.sign(z) * 180);
      }
      M._bliss_frame(1000 / Math.max(1, M._bliss_sim_hz ? M._bliss_sim_hz() : 10));
      hashes.push((M._bliss_state_hash_hi() >>> 0).toString(16).padStart(8, '0') + (M._bliss_state_hash_lo() >>> 0).toString(16).padStart(8, '0'));
    }
    const fp = M._bliss_build_fingerprint ? M.UTF8ToString(M._bliss_build_fingerprint()) : '';
    console.log = realLog;
    const ms = performance.now() - tStart;
    const end = poses();
    let moved = 0;
    for (let e = 0; e < end.length; e++) if (start[e] && end[e] && Math.hypot(end[e][0] - start[e][0], end[e][1] - start[e][1], end[e][2] - start[e][2]) > 1e-3) moved++;
    process.stdout.write(JSON.stringify({ hashes, fingerprint: fp, objects: M._bliss_object_count(), moved, tick: M._bliss_current_tick(), ms_per_tick: ms / ticks }));
    process.exit(0);
  })().catch(e => { process.stderr.write(String(e.stack || e)); process.exit(2); });
  return;
}

// falling boxes for the advanced model (gravity, contacts, friction); for the simple model, whose
// bodies feel no gravity, boxes placed OVERLAPPING so its positional response pushes them apart
function pileScene(falling) {
  const out = ['<?xml version="1.0" encoding="UTF-8"?>', '<scene format="3" name="Pile" speed_milli="1000">',
    '  <o name="Floor" pos="0 -500 0" rot="0 0 0 1000" scale="1000">',
    '    <c n="Collider" shape="1000" half_x="20000" half_y="500" half_z="20000"/>', '  </o>'];
  for (let i = 0; i < 72; i++) {
    const sp = falling ? 900 : 420;
    const x = ((i % 6) - 2.5) * sp + (i % 5) * 37, z = ((Math.floor(i / 6) % 4) - 1.5) * sp,
          y = falling ? 600 + Math.floor(i / 24) * 1100 + (i % 7) * 53 : 300 + Math.floor(i / 24) * 350 + (i % 7) * 23;
    const q = [(i * 97) % 300, (i * 41) % 300, 0];
    out.push(`  <o name="Box ${i}" pos="${x} ${y} ${z}" rot="${q[0]} ${q[1]} ${q[2]} 1000" scale="1000">`,
      `    <c n="Collider" shape="1000" half_x="${300 + (i % 3) * 60}" half_y="300" half_z="${300 + (i % 4) * 40}"/>`,
      `    <c n="RigidBody" mass="${800 + (i % 5) * 300}" friction="500" restitution="${(i % 3) * 100}"/>`, '  </o>');
  }
  out.push('</scene>', '');
  return out.join('\n');
}

// ---- the parent: both builds, every world ------------------------------------------------------
const A = path.resolve(arg('a', path.join(REPO, 'build', 'web', 'bliss.js')));
const B = path.resolve(arg('b', path.join(REPO, 'build', 'web-ship', 'bliss.js')));
const ticks = +arg('ticks', 400);
const models = String(arg('models', 'simple,advanced')).split(',');
let scenes = arg('scenes', null);
if (scenes) scenes = scenes.split(',').map(s => path.resolve(s));
else {
  scenes = ['pile:'];
  const pdir = path.join(REPO, 'tests', 'fixtures', 'projects');
  for (const p of fs.readdirSync(pdir)) {
    const sd = path.join(pdir, p, 'scenes');
    if (fs.existsSync(sd)) for (const f of fs.readdirSync(sd)) if (f.endsWith('.bscene')) scenes.push(path.join(sd, f));
  }
}
for (const f of [A, B]) if (!fs.existsSync(f)) { console.error('no engine at ' + f); process.exit(2); }
const run = (engine, scene, model) => {
  const args = [__filename, '--child', '--engine', engine, '--scene', scene, '--model', model, '--ticks', String(ticks)];
  if (arg('commands')) args.push('--commands', path.resolve(arg('commands')));
  if (arg('project')) args.push('--project', path.resolve(arg('project')));
  if (arg('sim-hz')) args.push('--sim-hz', String(arg('sim-hz')));
  const r = cp.spawnSync(process.execPath, args, { encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 });
  if (r.status !== 0) throw new Error(`${path.basename(path.dirname(engine))} on ${scene} (${model}): ${(r.stderr || '').slice(-600)}`);
  return JSON.parse(r.stdout);
};
let worlds = 0, bad = 0;
const t0 = Date.now();
for (const scene of scenes)
  for (const model of models) {
    const a = run(A, scene, model), b = run(B, scene, model);
    const name = scene === 'pile:' ? 'the pile (72 boxes)' : path.relative(REPO, scene);
    if (a.fingerprint !== b.fingerprint) { console.log(`  FAIL ${name} [${model}]: the builds' fingerprints differ (${a.fingerprint} / ${b.fingerprint})`); bad++; continue; }
    const k = a.hashes.findIndex((h, i) => h !== b.hashes[i]);
    if (scene === 'pile:' && !(a.moved > 60)) { console.log(`  FAIL ${name} [${model}]: only ${a.moved} boxes moved: the pile proves nothing`); bad++; continue; }
    if (k >= 0 || a.hashes.length !== b.hashes.length) { console.log(`  FAIL ${name} [${model}]: tick ${k + 1}: ${a.hashes[k]} vs ${b.hashes[k]}`); bad++; continue; }
    console.log(`  ok   ${name} [${model}]: ${a.hashes.length} ticks hash-identical (last ${a.hashes[a.hashes.length - 1]}; ${a.objects} objects, ${a.moved} moved; ` +
                `${a.ms_per_tick.toFixed(3)} / ${b.ms_per_tick.toFixed(3)} ms a tick)`);
    worlds++;
  }
console.log(`build determinism: ${worlds} worlds agree tick for tick, ${bad} differ (${((Date.now() - t0) / 1000).toFixed(0)} s)` +
            `\n  A ${A}\n  B ${B}`);
process.exit(bad ? 1 : 0);
