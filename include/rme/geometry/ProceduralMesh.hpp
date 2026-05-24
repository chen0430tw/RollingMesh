#pragma once
#include "rme/geometry/GeometryTypes.hpp"

namespace rme {

Mesh makeCubeMesh();

// Blocky humanoid (SketchUp-style scale figure / avatar): feet at origin, ~1.8
// units tall, facing +Z, inward normals.
Mesh makeMannequin();

Mesh makeFacetedCoreMesh(int latSteps = 10, int lonSteps = 22);

void assignClusterIdsByLongitude(Mesh& mesh, int clusterCount);

} // namespace rme
