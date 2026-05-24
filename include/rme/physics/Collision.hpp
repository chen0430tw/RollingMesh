#pragma once
#include "rme/math/Vec.hpp"
#include "rme/geometry/GeometryTypes.hpp"

namespace rme {

// v0.9 minimal collision: AABB / sphere / ray / ground plane — enough for a
// player that walks on the floor and can't pass through obstacles.

struct AABB   { Vec3 mn{}, mx{}; };
struct Sphere { Vec3 center{}; float radius{}; };
struct Ray    { Vec3 origin{}; Vec3 dir{}; };

AABB meshAABB(const Mesh& m);
AABB aabbTranslate(const AABB& b, Vec3 t);

// If the sphere overlaps the box, returns true and sets pushOut = the minimal
// translation that separates them (apply to the sphere center).
bool sphereVsAABB(const Sphere& s, const AABB& b, Vec3& pushOut);

// Slab ray-AABB; tHit = entry distance (>=0) when it returns true.
bool rayVsAABB(const Ray& r, const AABB& b, float& tHit);

// Ray vs horizontal plane y = planeY.
bool rayVsGround(const Ray& r, float planeY, float& tHit);

} // namespace rme
