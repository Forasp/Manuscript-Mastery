#include "raycast.h"

#include <cmath>

namespace bliss {

Ray ray_from_screen(const float* eye3, const float* basis9,
                    float fov_y_rad, float vw_css, float vh_css,
                    float px_css, float py_css) {
    Ray r;
    if (!eye3 || !basis9 || vw_css <= 0.f || vh_css <= 0.f) return r;
    r.ox = eye3[0]; r.oy = eye3[1]; r.oz = eye3[2];
    // Half-angle form, identical to the one the projection matrix is built
    // from: a point on the near plane at (nx, ny) in view units, mapped
    // through the camera basis. Scaling the near plane out cancels, so no
    // near/far distance appears here at all.
    const float t = std::tan(fov_y_rad * 0.5f);
    const float aspect = vw_css / vh_css;
    const float nx = (px_css / vw_css * 2.f - 1.f) * t * aspect;
    const float ny = (1.f - 2.f * py_css / vh_css) * t;
    const float* right = basis9;
    const float* up    = basis9 + 3;
    const float* fwd   = basis9 + 6;
    float d[3] = { fwd[0] + right[0] * nx + up[0] * ny,
                   fwd[1] + right[1] * nx + up[1] * ny,
                   fwd[2] + right[2] * nx + up[2] * ny };
    const float len = std::sqrt(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
    if (len > 1e-12f) {
        const float inv = 1.f / len;
        r.dx = d[0] * inv; r.dy = d[1] * inv; r.dz = d[2] * inv;
    }
    return r;
}

float ray_plane_y(const Ray& r, float plane_y) {
    if (std::fabs(r.dy) < 1e-6f) return -1.f;      // parallel: no answer
    const float t = (plane_y - r.oy) / r.dy;
    return t > 0.f ? t : -1.f;
}

float ray_sphere(const Ray& r, const float* centre3, float radius) {
    if (!centre3 || radius <= 0.f) return -1.f;
    const float mx = r.ox - centre3[0];
    const float my = r.oy - centre3[1];
    const float mz = r.oz - centre3[2];
    const float b = mx * r.dx + my * r.dy + mz * r.dz;
    const float c = mx * mx + my * my + mz * mz - radius * radius;
    // Ray points away from the sphere and starts outside it: no hit, and
    // checking it here avoids a square root on the common miss.
    if (c > 0.f && b > 0.f) return -1.f;
    const float disc = b * b - c;
    if (disc < 0.f) return -1.f;
    const float root = std::sqrt(disc);
    float t = -b - root;
    if (t < 0.f) t = -b + root;                    // eye inside: the exit point
    return t < 0.f ? -1.f : t;
}

} // namespace bliss
