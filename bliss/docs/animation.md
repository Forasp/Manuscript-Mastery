# Skeletal animation

A rigged model from Blender (a quadruped, a bird, a humanoid) plays its clips in the game: idle,
walk, sit, … Ruling: `docs/decisions.md` ▸ Skeletal animation. Code: `tools/mesh_compiler.py`
(import), `shell/render_anim.inc` (the Animator and its clock), `shell/render_attach.inc`
(sockets), `shell/rhi_lighting.js` (posing and GPU skinning). Added 2026-11-26.

**It is presentation.** The pose is never simulated, never hashed, and never read back into the
sim. Game code decides WHICH clip from its own hashed state (walking, sitting, being petted) and
says so; the clip's clock runs on the display frames, and two peers may show different instants
of the same clip. Where a creature IS, and what it is doing, is the game's sim; what its legs
look like while it does it is this.

## From Blender to the game

1. **Export** a glTF binary (`.glb`) with the armature, its skin and its actions:
   `export_skins=True, export_animations=True, export_animation_mode='NLA_TRACKS', export_yup=True`.
   One clip per action, named by the action.
2. **Import** it like any model: the editor's import, or
   `python tools/mesh_compiler.py SK_Hound.glb SK_Hound.bmesh --origin authored --length 0`.
   The compiler sees the skin and writes everything into the one `.bmesh`. It reports, for
   example: `skinned: 25 joints, clips fetch 1.33s, idle 3.75s, …`
3. **Place** an object with a `MeshRenderer` naming the mesh, and give it an `Animator`.

### What the importer accepts

| | |
|---|---|
| joints | at most **64** per skeleton (`MAX_JOINTS`; a quadruped rig is typically 20–30). More is refused, with a message |
| influences | 4 per vertex (`JOINTS_0` / `WEIGHTS_0`); weights are renormalised to sum 1 |
| skins | one per file (a second is ignored, with a warning) |
| joints' transforms | TRS nodes (a matrix node is decomposed) |
| keys | LINEAR and STEP; CUBICSPLINE is read by its key values (tangents dropped) |
| clips | baked at `--anim-fps` (30) per joint into translation / rotation / scale tracks; a track that never changes is stored once, a joint a clip does not move keeps its rest value |
| root motion | none: clips are authored **in place**, and the game moves the object |
| placement | `--origin`, `--length`, `--forward` apply to a skinned model exactly as to a static one (`docs/lighting.md` ▸ Import): the placement is folded into the skeleton, so the bind pose lands where the placed mesh is. `--length` defaults to 4.5; pass `--length 0` to keep the authored size |
| levels of detail | `*_LOD1` … nodes skinned to the same armature become `<mesh>_LOD1.bmesh` with their own joints and weights; they use level 0's skeleton |
| sockets | `SOCKET_*` nodes under a joint are kept in the skeleton (joint + offset); an `Attach` draws an object there (below); they are not drawn |

**Culling bounds.** The importer also samples every clip (every 4th frame, a spread of up to
about 400 vertices, 5 % margin) and stores a **bounding sphere around every pose** the clips
reach, so a creature that stretches out of its bind-pose bounds is never culled while on screen.
Culling, levels of detail and the shadow passes use that sphere.

### The file: `.bmesh` version 2

A skinned `.bmesh` is an ordinary one with a trailer after the texture. Readers that stop at the
texture (the simple model, WebGL2, every shell before this) draw the **bind pose**.

```
'BMSH' | version 2 | vert_count | index_count | tex_bytes | vertices | indices | texture
(4-aligned)
'SKIN' u32 | joint count u32 | skeleton JSON bytes u32 | clip float count u32
joints   u8 x4 per vertex
weights  u8 x4 per vertex (sum 255)
skeleton JSON (space-padded to 4)
clip floats (f32)
```

The skeleton JSON: `{ skel: 1, fps, joints: [{ name, parent, t, r, s, ibm, pre? }], clips: [{ name,
duration, frames, tracks: [[tOff, tN, rOff, rN, sOff, sN] per joint] }], sockets: [{ name, joint, m }],
bound: { c, r } }`. `t r s` is the joint's rest pose in its parent; `ibm` its inverse bind matrix
with the placement folded in; a root joint's `pre` is its parent matrix (the placement times any
non-joint ancestors). A track's count is 0 (the rest value), 1 (constant) or `frames`. A level
of detail's trailer has no skeleton (JSON length 0).

## `Animator`

On the object whose `MeshRenderer` names a skinned mesh. Not hashed. Capacity 256.

| field | default | |
|---|---|---|
| `on` | 1000 | 0 stops posing: the bind pose |
| `clip` | "" | the clip's name in the mesh's file; "" = the bind pose |
| `speed` | 1000 | milli (-8000..8000): 2000 twice as fast, 0 holds the pose, negative plays backwards |
| `loop` | 1000 | 0 holds the clip's last frame (`sit`: settle, then stay) |
| `crossfade` | 200 | milli seconds (0..5000) to blend from the clip before; 0 cuts |
| `restart` | 0 | a counter: any change plays the clip again from its start |

From game code (`game/world_api.h`):

```cpp
// world_anim_play(entity, clip, loop = true, crossfade_ms = -1)
// in on_tick, from the game's own hashed state (see the caution below)
if (pet.sitting)      world_anim_play(hound, "sit", /*loop*/ false);
else if (pet.petted)  world_anim_play(hound, "petted");
else if (pet.moving)  world_anim_play(hound, pet.fast ? "trot" : "walk");
else                  world_anim_play(hound, "idle");
world_anim_set_speed(hound, 1000);   // e.g. match the walk to the follow speed
world_anim_restart(hound);           // the same clip again from its start (a second pounce)
```

`world_anim_play` attaches an Animator if the object has none, sets `clip` and `loop`, and sets
`crossfade` when `crossfade_ms` is 0 or more (-1 keeps the Animator's own). Asking for the clip
that is already playing does nothing (it does not restart it). `world_anim_restart` and
`world_anim_set_speed` act only on an object that already has an Animator. The editor shows and
edits the fields like any component's, and plays the clip in the viewport while authoring.

### The clock

Once a displayed frame, after `on_frame` (`render_anim.inc` ▸ `anim_frame`):

- a new clip (or a restart) starts at 0 and **crossfades** in over `crossfade` from where the old
  one was, which keeps running under it until the blend is done;
- the time advances by the frame's time (capped at 100 ms) × `speed`; the shell wraps it into the
  clip (loop) or holds it at the end;
- a **dormant region**'s animators stand still with the rest of the room and pick up where they
  were when it wakes. A sleeping room's animated objects are not drawn and cost nothing;
- going through a **portal** (the `Follower` component brings a companion along with its
  leader, `docs/portals.md` ▸ Followers) moves the object; its Animator goes with it, playing on.

## Rendering

The advanced lighting model (WebGPU) skins on the GPU, in the scene pass and in both shadow
passes (the sun's cascades and the point and spot lights' cube maps), so a sitting creature
throws a sitting shadow.

- The engine lists every drawn instance with a playing Animator (`bliss_render_anims`, with
  `_count` / `_stride` (8 floats): instance, clip, time, the clip fading out, its time, the blend
  weight, loop bits, entity) and marks the instance record's spare float with 2048 × (palette +
  1), above the shadow bit and the variant (10 bits).
- **The GPU palette.** The shell (`rhi_lighting.js` ▸ `posePalettes`) samples the clip(s),
  blends, walks the joints parent first and uploads 64 matrices per animated instance; at most
  **256 animated instances** a frame (`ANIM_MAX`), each at most 64 joints (`JOINT_MAX`). The
  palette buffer is 256 × 64 matrices (1 MB).
- A skinned mesh draws with skinned twins of the scene and shadow pipelines (a third vertex
  stream: joints `uint8x4`, weights `unorm8x4`). An instance with no palette (no Animator, no clip,
  or palette 0) draws its bind pose through the same pipeline.
- **The shadow cache**: a cube map is redrawn when something in its reach moves, and a creature
  that only moves its legs moves no instance record. A playing animator's clock and blend are
  mixed into its instance's hash, so the lights whose reach it is in redraw while it moves (at
  most `shadow_updates` a frame, as always); a held pose (speed 0) costs nothing.
- The **simple** model and WebGL2 draw the bind pose. Use the advanced model for animated
  characters.

Cost: posing is JS, per animated instance per frame: 25 joints is a few microseconds; the GPU cost
is four matrix reads per vertex.

## Attaching to a joint or socket

An **`Attach`** draws its object at a socket or joint of another object's skinned mesh, or at
that object's origin, plus an offset: an item carried in a creature's mouth, a lantern on a
hook, a hat on a head. It carries the DRAWN object only. The object's own transform (hashed,
simulated, saved) stays wherever the game keeps it, like an Animator's pose. The sim keeps the
item's hashed position (in the carrier's possession, say, or at the carrier's position), and the
player sees it in the mouth.

`Attach` (capacity 256, not hashed):

| field | default | |
|---|---|---|
| `on` | 1000 | 0/1000 |
| `target` | -1 | the object whose mesh it rides (an entity reference; the inspector picks it) |
| `socket` | "" | a `SOCKET_*` node's name (`SOCKET_Mouth`), or a joint's name; `""` = the target's origin |
| `offset_x/y/z` | 0 | milli metres (±100 m), in the socket's frame (the target's scale applies) |
| `rot_x/y/z` | 0 | milli degrees (±180), about the socket's X, then Y, then Z |

From game code (`game/world_api.h`):

```cpp
world_attach(item, hound, "SOCKET_Mouth");                 // drawn in the mouth from this frame
world_attach_offset(item, 0, 0, 0.02f, 0, 90, 0);         // nudge and turn it, in the socket's frame
world_detach(item);                                        // drawn at its own transform again
world_attached_to(item);                                   // hound, or -1
```

`world_attach` adds an Attach if the object has none and turns it on. `world_attach_offset`
(metres and degrees) acts only on an object that already has one, so call it after
`world_attach`. `world_detach` turns it off; `world_attached_to` returns -1 for an object that is
not attached.

Not hashed (presentation): decide them from your own hashed state, and never read the drawn
place back.

**Safe from `on_tick` or `on_frame` (since 2026-11-28).** `world_anim_play` and `world_attach`
name the clip or socket in the PRESENTATION side table, never the sim string table
(`engine/core/datatable.h` ▸ DATATABLE_SIDE_BIT). Sim string indices live in hashed component
state, so a name only one peer draws must not take one. Before this, a new clip name played from
a frame hook gave the next sim string a different index on that peer, and the session desynced.
A name the sim table already holds (an authored Animator `clip`, say) keeps its own index.
`bliss_smoke` ▸ "presentation strings" proves it. An object with a `RigidBody` keeps simulating
where its own transform is, so make it kinematic (or leave it with no body) while it is carried.

How it is drawn, one frame:

1. **The engine** (`shell/render_attach.inc`), while it builds the instance list, puts the
   attached instance at the target's drawn transform (interpolated, its `vis_scale`) times the
   socket's **bind** pose times the offset. That is all of it for a target with no playing
   Animator, for the simple model and WebGL2 (which draw the bind pose), and it is what culling,
   regions, levels of detail and the shadow cache see. It lists the attachment for the shell:
   `bliss_render_attaches` with `_count` / `_stride` (its slot, the target's slot, the socket's
   index, the offset, the target's animation record, the entity).
2. **The advanced model** (`rhi_lighting.js` ▸ `attachPose`), right after posing the joints and
   before it culls or draws anything, moves the instance from the bind socket to the **posed**
   one: the target's joint palette × the socket's bind × the offset, then the target's drawn
   transform. So the item and the socket come from the same matrices in the same frame.

**The socket table**: each skinned mesh's sockets and joints, with their bind transforms in mesh
space. Once the shell has loaded the mesh, it describes this table to the engine by the mesh's
name (`bliss_render_mesh_socket(mesh, name, k, px, py, pz, qx, qy, qz, qw)`, after
`bliss_render_mesh_sockets_clear(mesh)`; `BlissLighting.sendSockets`, called by both shells for
either backend and lighting model). Names are at most 63 bytes. The table is keyed by asset name,
so it outlives a scene load.

- A target that is not drawn this frame (hidden, a dormant room) leaves the object at its own
  transform. A socket name the mesh does not have puts it at the target's origin (plus the offset).
- The attached object's **children** do not follow; attach each one that should.
- An attachment riding another attached object is placed after it only if it comes later in
  attach order (a chain is not sorted).
- **Shadows**: the attached instance's shadow-cache hash takes in the target's pose, so a light
  redraws the item's shadow while the carrier moves.

## Tests

- `bliss_smoke` ▸ "anim OK": a clip plays from 0; speed scales it; a 0.2 s crossfade (weights
  and both clocks); restart; a held-dormant room's animator holds and its object is not listed;
  the palette rides the instance record; through a compiled `.bsb` the clip and the mesh's own
  material still resolve; the **tick hash** is identical with and without a playing animator.
- `tests/e2e_skinning.js` (Edge, real WebGPU): a model made from scratch
  (`tests/fixtures/make_skinned_glb.py`: a column on three joints, clips `bend` and `sway`)
  compiled and placed twice, one animated: the mesh loads skinned, one instance is posed, the
  frame is lit, the animated column moves while the other does not, a crossfade and a held
  pose, no WebGPU validation error; then published, the player page poses and draws it in its own
  material.
- `bliss_smoke` ▸ "attach OK": an object at a quadruped probe's `SOCKET_Mouth` (the probe's yaw
  and scale, the socket's bind, the offset's turn); at a joint by name; at the origin for "" and
  for an unknown socket; listed with the probe's pose once it plays; at its own place when
  detached and when the probe's room sleeps; through a `.bsb` (the entity reference and the
  socket table survive the load); the object's own transform never moves; the **tick hash** is
  the same with and without.
- `tests/e2e_attach.js` (Edge): the probe column carries a glowing crate on its `SOCKET_Tip`.
  The shell describes the sockets and the engine resolves the name. Stepped clip time checks
  the crate's drawn place at 0.25 s and 0.75 s against the tip worked out from the clip's own keys
  (not read from the renderer). The engine's own placement must be the bind tip, the crate's own
  transform must not move, and its blue pixels must be where the tip projects. Negative control:
  with the Attach off, the crate is at its own place and still. Then the published player page
  runs the same checks.

## Not built

- Root motion, IK, additive layers, blend trees, clip events (a footstep sound on a frame):
  game code times its own sounds from its own state.
- Clips shared between models (one rig playing another's clips): each model carries its own.

## Notes

- **The `.bsb` string table keeps `""` at index 0.** A compiled scene's string table (`.bsb`,
  what a published game loads) used to be the file's compacted one, in which the empty string
  was not index 0. A `FIELD_STRING` read by index (`idx ? named : empty`) misread there: the
  renderer took `MeshRenderer.material ""` for a material named "", drew the mesh's own material
  as plain white and never streamed its maps. Fixed twice (2026-11-26): the renderer's paths and
  the Animator test the string's TEXT (`str_named`), and the table keeps "" at index 0 on write
  and load, so a `.bsb` written before still loads with its meaning (`docs/decisions.md` ▸ The
  string table's index 0).
