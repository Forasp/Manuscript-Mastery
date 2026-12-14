// WORLD SCALE — the one switch.
//
// Engine units per metre. Every length and speed in game code, in component defaults and in the
// authoring tools is written in METRES and scaled by this; data files speak metres too.
//
//   1   TODAY (ruled): metres, matching the Advanced physics model (m / kg / s). The engine's
//       near plane is a project setting since mm/camera-near (engine main 9e21f59):
//       project.json "camera": {"near": 0.05, "far": 500}, so a shelf you stand at is not cut away.
//   10  the old scale, from when the engine's near plane was fixed at one unit. To change the
//       scale: change the number below, re-run tools/gen_graybox_meshes.py and
//       tools/author_graybox.py (they read it from this file) and republish. Nothing else
//       changes — `mm_tests` and `mm_world` pass at both scales.
//
// A build may override it for testing (-DMM_UNITS_PER_METRE=1); the tools take --units then.
#pragma once

#ifndef MM_UNITS_PER_METRE
#define MM_UNITS_PER_METRE 1
#endif

namespace mm {

inline constexpr int UNITS_PER_METRE = MM_UNITS_PER_METRE;

// A length (or a speed per second) in milli-METRES -> the milli engine units i32 fields hold.
// UM(1600) is 1.6 m: 1600 at 1 unit per metre (16000 at the old 10).
inline constexpr int UM(int milli_metres) { return milli_metres * UNITS_PER_METRE; }

} // namespace mm
