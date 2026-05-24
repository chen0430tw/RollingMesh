#pragma once
#include "rme/debug/Image.hpp"
#include "rme/geometry/GeometryTypes.hpp"
#include "rme/math/Camera.hpp"

namespace rme {

enum class DebugPass {
    Wireframe,
    Flat,
    Smooth,
    Normals,
    PBRLike,
    DepthAO
};

class DebugRasterizer {
public:
    DebugRasterizer(int w, int h);

    // Renders `mesh` (assumed already in world space) from `camera` using the
    // selected debug shading pass. Triangle winding convention: the cross
    // product cross(p1-p0, p2-p0) yields the *inward* face normal — the same
    // convention used by makeCubeMesh() and the legacy rasterizer.
    Image renderMesh(const Mesh& mesh, DebugPass pass, const Camera& camera);

private:
    int width_{};
    int height_{};
};

} // namespace rme
