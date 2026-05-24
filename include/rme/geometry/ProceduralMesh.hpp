#pragma once
#include "rme/geometry/GeometryTypes.hpp"

namespace rme {

Mesh makeCubeMesh();

Mesh makeFacetedCoreMesh(int latSteps = 10, int lonSteps = 22);

void assignClusterIdsByLongitude(Mesh& mesh, int clusterCount);

} // namespace rme
