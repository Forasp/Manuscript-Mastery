// The tools' boot for a physics-residency project (tools/project_boot.js toolBootFor), by key name
// (node tests/project_boot_test.js):
//   1. "all_regions_colliders" / "all_regions_bodies" size the tool's pools;
//   2. a project.json that still writes the keys' first names, "house_colliders" / "house_bodies", boots the
//      same pools (an old project keeps working), and the new names win where both are given;
//   3. with neither, the defaults (65,536 each); with residency off, the project's own caps untouched.
'use strict';
const { toolBootFor } = require('../tools/project_boot.js');
let failed = 0;
const ok = (c, m) => { if (c) console.log('  ok - ' + m); else { console.log('FAIL: ' + m); failed++; } };
const caps = { colliders: 4096, collider_pairs: 8192, components: { RigidBody: 2048, MeshRenderer: 9000 } };
const pj = rz => ({ caps: JSON.parse(JSON.stringify(caps)), residency: Object.assign({ physics: true }, rz) });
const sum = b => [b.caps.colliders, b.caps.collider_pairs, b.caps.components.RigidBody, b.caps.components.MeshRenderer, b.extraSimMb].join(',');

const fresh = toolBootFor(pj({ all_regions_colliders: 100000, all_regions_bodies: 90000 }));
ok(fresh.caps.colliders === 100000 && fresh.caps.components.RigidBody === 90000 && fresh.caps.collider_pairs === 200000,
   'the new keys size the colliders, pairs and RigidBody pools: ' + sum(fresh));
const old = toolBootFor(pj({ house_colliders: 100000, house_bodies: 90000 }));
ok(sum(old) === sum(fresh), 'the old keys boot the same: ' + sum(old));
const both = toolBootFor(pj({ all_regions_colliders: 100000, all_regions_bodies: 90000, house_colliders: 5, house_bodies: 5 }));
ok(sum(both) === sum(fresh), 'with both, the new keys win: ' + sum(both));
const none = toolBootFor(pj({}));
ok(none.caps.colliders === 65536 && none.caps.components.RigidBody === 65536 && none.caps.components.MeshRenderer === 9000,
   'with neither, 65,536 each, the other pools as the project has them: ' + sum(none));
const off = toolBootFor({ caps, residency: { physics: false, all_regions_colliders: 100000 } });
ok(off.caps === caps && off.extraSimMb === 0, 'with physics residency off, the caps are the project\'s own');
if (failed) { console.log(`project boot: ${failed} FAILED`); process.exit(1); }
console.log('project boot: all ok');
