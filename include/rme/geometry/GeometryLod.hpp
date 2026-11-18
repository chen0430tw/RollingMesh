#pragma once
#include "rme/geometry/GeometryTypes.hpp"
#include <span>
#include <vector>
namespace rme {
struct GeometryLod {std::vector<uint32_t> indices;float error=0;};
// Deterministic spatial clustering. Original vertices/UVs remain unchanged.
// Run separately per material. Boundary vertices and attribute seams are locked.
GeometryLod simplifyGeometry(std::span<const Vertex>,std::span<const uint32_t>,unsigned cells,float maxUvDeviation=.02f,std::span<const uint32_t> vertexClasses={});
}
