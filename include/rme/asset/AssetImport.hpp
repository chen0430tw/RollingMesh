#pragma once
#include "rme/geometry/GeometryTypes.hpp"
#include "rme/physics/Collision.hpp"
#include <string>
#include <vector>

namespace rme {

// Unified model import: dispatches on file extension.
//   .obj  -> loadObj            (implemented)
//   .dff  -> loadDff            (RenderWare geometry; implemented, see note)
//   .gltf/.glb -> planned       (modern runtime standard)
// Returns an empty mesh (and logs) on unknown/unsupported extensions.
Mesh loadModelAsset(const std::string& path);

// RenderWare DFF (GTA III / VC / SA). Walks the RW binary chunk tree
// (Clump -> Geometry List -> Geometry) and extracts the first geometry's
// positions / normals / uvs / triangles into an RME mesh (normals negated to
// RME's inward convention). Best-effort across RW versions — verify against a
// real .dff from a GTA install. Returns empty mesh on failure.
Mesh loadDff(const std::string& path);

// RenderWare COL (collision): planned. Parses COLL/COL2/COL3 spheres+boxes+mesh
// into AABB colliders. Returns empty until a sample .col is available to verify.
std::vector<AABB> loadCol(const std::string& path);

} // namespace rme
