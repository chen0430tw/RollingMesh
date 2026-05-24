#include "rme/physics/Collision.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace rme {

AABB meshAABB(const Mesh& m) {
    AABB b;
    b.mn = { std::numeric_limits<float>::infinity(),  std::numeric_limits<float>::infinity(),  std::numeric_limits<float>::infinity() };
    b.mx = { -std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity() };
    for (const auto& v : m.vertices) {
        const Vec3& p = v.position;
        b.mn.x = std::min(b.mn.x, p.x); b.mn.y = std::min(b.mn.y, p.y); b.mn.z = std::min(b.mn.z, p.z);
        b.mx.x = std::max(b.mx.x, p.x); b.mx.y = std::max(b.mx.y, p.y); b.mx.z = std::max(b.mx.z, p.z);
    }
    return b;
}

AABB aabbTranslate(const AABB& b, Vec3 t) { return { b.mn + t, b.mx + t }; }

bool sphereVsAABB(const Sphere& s, const AABB& b, Vec3& pushOut) {
    // Closest point on the box to the sphere center.
    Vec3 c = s.center;
    Vec3 closest{ std::clamp(c.x, b.mn.x, b.mx.x),
                  std::clamp(c.y, b.mn.y, b.mx.y),
                  std::clamp(c.z, b.mn.z, b.mx.z) };
    Vec3 d = c - closest;
    float dist2 = dot(d, d);
    if (dist2 >= s.radius * s.radius) return false;

    if (dist2 > 1e-8f) {
        float dist = std::sqrt(dist2);
        pushOut = d * ((s.radius - dist) / dist);   // push out along surface normal
    } else {
        // Center inside the box: push out along the axis of least penetration.
        float dxMin = c.x - b.mn.x, dxMax = b.mx.x - c.x;
        float dyMin = c.y - b.mn.y, dyMax = b.mx.y - c.y;
        float dzMin = c.z - b.mn.z, dzMax = b.mx.z - c.z;
        float m = std::min({dxMin, dxMax, dyMin, dyMax, dzMin, dzMax});
        pushOut = {0, 0, 0};
        if      (m == dxMin) pushOut.x = -(dxMin + s.radius);
        else if (m == dxMax) pushOut.x =  (dxMax + s.radius);
        else if (m == dyMin) pushOut.y = -(dyMin + s.radius);
        else if (m == dyMax) pushOut.y =  (dyMax + s.radius);
        else if (m == dzMin) pushOut.z = -(dzMin + s.radius);
        else                 pushOut.z =  (dzMax + s.radius);
    }
    // Push a hair past contact so the next frame reads clearly separated — stops
    // tangent jitter (flickering "blocked") while sliding along a wall.
    constexpr float kSkin = 1e-3f;
    float pl = std::sqrt(dot(pushOut, pushOut));
    if (pl > 1e-8f) pushOut = pushOut * ((pl + kSkin) / pl);
    return true;
}

bool rayVsAABB(const Ray& r, const AABB& b, float& tHit) {
    float tmin = 0.0f, tmax = std::numeric_limits<float>::infinity();
    const float o[3] = {r.origin.x, r.origin.y, r.origin.z};
    const float d[3] = {r.dir.x, r.dir.y, r.dir.z};
    const float lo[3] = {b.mn.x, b.mn.y, b.mn.z};
    const float hi[3] = {b.mx.x, b.mx.y, b.mx.z};
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(d[i]) < 1e-8f) {
            if (o[i] < lo[i] || o[i] > hi[i]) return false;
        } else {
            float inv = 1.0f / d[i];
            float t1 = (lo[i] - o[i]) * inv;
            float t2 = (hi[i] - o[i]) * inv;
            if (t1 > t2) std::swap(t1, t2);
            tmin = std::max(tmin, t1);
            tmax = std::min(tmax, t2);
            if (tmin > tmax) return false;
        }
    }
    tHit = tmin;
    return true;
}

bool rayVsGround(const Ray& r, float planeY, float& tHit) {
    if (std::fabs(r.dir.y) < 1e-8f) return false;
    float t = (planeY - r.origin.y) / r.dir.y;
    if (t < 0.0f) return false;
    tHit = t;
    return true;
}

} // namespace rme
