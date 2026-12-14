// Bliss Engine — screen→world rays and the intersections a pick is built from.
//
// THE QUESTION THIS FILE ANSWERS: "what is under this screen point?" Every
// comparable engine has it — Unity's `Camera.ScreenPointToRay` +
// `Physics.Raycast`, Godot's `Camera3D.project_ray_origin/normal` — and Bliss
// did not, so the answer had to be computed by whichever game happened to own
// the camera. That put a projection, a plane cast and a screen-space pick loop
// inside one game's controller, and any other game wanting to know where a
// click landed had to reach into that game's files to get it.
//
// FLOATS, DELIBERATELY, and this is the one place in engine/ where that needs
// saying out loud. A pick is PRESENTATION: it depends on this peer's camera
// pose, this peer's window size and this peer's cursor, none of which any other
// peer can see or agree with. Nothing here may be hashed and nothing here may
// reach the lockstep wire — a click becomes simulation only after game code
// quantizes it into a command, which is exactly the bridge docs/decisions.md
// names. Putting this in fixed point would buy determinism nobody can use and
// would still not make two windows of different sizes agree.
//
// No scene knowledge lives here on purpose: the functions take a camera, a
// viewport and geometry, so they are testable with no world at all
// (tests/test_main.cpp). Walking the component pool is the shim's job.
#pragma once

#include "../core/bliss.h"

namespace bliss {

// A world-space ray. `d` is unit length; `o` is the eye for a camera ray.
struct Ray {
    float ox = 0, oy = 0, oz = 0;
    float dx = 0, dy = 0, dz = 1;
};

// CAMERA BASIS is right(3), up(3), forward(3) — the layout the engine already
// publishes, unit length and right-handed. `fov_y_rad` is the VERTICAL field of
// view, matching the perspective the renderer builds.
//
// Screen coordinates are CSS pixels with the origin at the TOP-LEFT and y
// running DOWN, which is what a browser hands a page and what the engine's
// cursor already reports. A point outside the viewport is not an error: the ray
// simply leaves the frustum, which is what a drag past the edge of the window
// needs.
Ray ray_from_screen(const float* eye3, const float* basis9,
                    float fov_y_rad, float vw_css, float vh_css,
                    float px_css, float py_css);

// Ray vs the horizontal plane y = plane_y. Returns the distance along the ray,
// or -1 when the ray is parallel to the plane or the plane is behind the eye.
// The horizontal plane is its own function rather than a general one because it
// is the case every game asks for — a ground, a board, a floor — and it needs
// no normal to be supplied correctly.
float ray_plane_y(const Ray& r, float plane_y);

// Ray vs sphere. Returns the NEAREST positive distance along the ray, or -1.
// An eye inside the sphere returns the exit point, which is the intersection
// that is actually in front of the viewer.
float ray_sphere(const Ray& r, const float* centre3, float radius);

inline void ray_at(const Ray& r, float t, float* out3) {
    out3[0] = r.ox + r.dx * t;
    out3[1] = r.oy + r.dy * t;
    out3[2] = r.oz + r.dz * t;
}

} // namespace bliss
