#pragma once
#include "rme/geometry/GeometryTypes.hpp"
#include <string>

namespace rme {

// Minimal Wavefront OBJ import — v0.6 "real assets enter the engine".
// Supports: v (position), vn (normal), vt (uv, parsed but uv not yet stored),
// f (faces, any of v / v/vt / v//vn / v/vt/vn, polygons fan-triangulated,
// 1-based and negative indices). No materials/textures yet (deferred).
//
// Normals are converted to RME's INWARD convention (stored = -outward) so the
// existing DebugRasterizer / cube.frag shading (which uses -n) lights loaded
// models correctly. If the file has no vn, flat face normals are computed.
Mesh loadObj(const std::string& path);

// Export an RME mesh as OBJ (positions + outward normals) for external tools.
bool writeObj(const std::string& path, const Mesh& mesh);

} // namespace rme
