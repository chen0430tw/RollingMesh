#include "rme/geometry/ProceduralMesh.hpp"
#include <cmath>
#include <algorithm>

namespace rme {

// Cube with per-face vertex duplication.
//
// Each of the six faces owns 4 unique vertices carrying the face-aligned
// inward normal. This is what makes Flat / Smooth-Lambert / Normals-RGB read as
// three clean facet colors instead of a corner-radial spherical gradient.
//
// Winding produces an inward-pointing face normal via cross(p1-p0, p2-p0) so
// the existing DebugRasterizer back-face check `dot(n, view{0,0,-1}) >= 0`
// keeps culling the geometrically far side. Total: 24 vertices, 12 triangles,
// 6 clusters (one per face).
Mesh makeCubeMesh() {
    Mesh m;
    const Color faceColor{0.7f, 0.85f, 1.0f, 1.0f};

    auto addFace = [&](Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 inward, uint32_t clusterId) {
        uint32_t base = uint32_t(m.vertices.size());
        m.vertices.push_back({p0, inward, faceColor, {0.0f, 0.0f}});
        m.vertices.push_back({p1, inward, faceColor, {1.0f, 0.0f}});
        m.vertices.push_back({p2, inward, faceColor, {1.0f, 1.0f}});
        m.vertices.push_back({p3, inward, faceColor, {0.0f, 1.0f}});
        m.triangles.push_back({base + 0, base + 1, base + 2, clusterId});
        m.triangles.push_back({base + 0, base + 2, base + 3, clusterId});
    };

    // Face -Z, inward = +Z
    addFace({-1,-1,-1}, { 1,-1,-1}, { 1, 1,-1}, {-1, 1,-1}, { 0, 0, 1}, 0);
    // Face +Z, inward = -Z
    addFace({-1,-1, 1}, {-1, 1, 1}, { 1, 1, 1}, { 1,-1, 1}, { 0, 0,-1}, 1);
    // Face -Y, inward = +Y
    addFace({-1,-1,-1}, {-1,-1, 1}, { 1,-1, 1}, { 1,-1,-1}, { 0, 1, 0}, 2);
    // Face +Y, inward = -Y
    addFace({-1, 1,-1}, { 1, 1,-1}, { 1, 1, 1}, {-1, 1, 1}, { 0,-1, 0}, 3);
    // Face +X, inward = -X
    addFace({ 1,-1,-1}, { 1,-1, 1}, { 1, 1, 1}, { 1, 1,-1}, {-1, 0, 0}, 4);
    // Face -X, inward = +X
    addFace({-1,-1,-1}, {-1, 1,-1}, {-1, 1, 1}, {-1,-1, 1}, { 1, 0, 0}, 5);

    return m;
}

Mesh makeFacetedCoreMesh(int latSteps, int lonSteps) {
    Mesh m;

    for (int i=0;i<=latSteps;i++) {
        float theta = 3.1415926535f * float(i) / float(latSteps);
        for (int j=0;j<lonSteps;j++) {
            float phi = 2.0f * 3.1415926535f * float(j) / float(lonSteps);

            float sx = std::sin(theta) * std::cos(phi);
            float sy = std::cos(theta);
            float sz = std::sin(theta) * std::sin(phi);

            float r = 1.0f
                + 0.12f * std::sin(4.0f * phi + 0.7f) * std::sin(2.3f * theta)
                + 0.08f * std::cos(7.0f * phi - 1.2f * theta)
                + 0.05f * std::sin(5.0f * theta + 0.5f);

            Vec3 p{1.45f*r*sx, 0.78f*r*sy, 0.95f*r*sz};
            if (sx > 0.55f && std::abs(sy) < 0.65f) {
                p.x += 0.28f * (sx - 0.55f);
                p.y *= 0.92f;
                p.z *= 0.88f;
            }

            Vec2 uv{ float(j) / float(lonSteps), float(i) / float(latSteps) };
            m.vertices.push_back(Vertex{p, normalize(p), {0.6f,0.8f,1.0f,1.0f}, uv});
        }
    }

    auto vid = [&](int i, int j) -> uint32_t {
        int jj = ((j % lonSteps) + lonSteps) % lonSteps;
        return uint32_t(i * lonSteps + jj);
    };

    for (int i=0;i<latSteps;i++) {
        for (int j=0;j<lonSteps;j++) {
            uint32_t a = vid(i,j);
            uint32_t b = vid(i,j+1);
            uint32_t c = vid(i+1,j);
            uint32_t d = vid(i+1,j+1);

            if (i != 0) m.triangles.push_back({a,c,b,0});
            if (i != latSteps-1) m.triangles.push_back({b,c,d,0});
        }
    }

    assignClusterIdsByLongitude(m, 16);
    return m;
}

void assignClusterIdsByLongitude(Mesh& mesh, int clusterCount) {
    for (auto& t : mesh.triangles) {
        Vec3 c = (mesh.vertices[t.a].position + mesh.vertices[t.b].position + mesh.vertices[t.c].position) * (1.0f / 3.0f);
        float phi = std::atan2(c.z, c.x);
        if (phi < 0.0f) phi += 2.0f * 3.1415926535f;
        int sector = int(phi / (2.0f * 3.1415926535f) * float(clusterCount)) % clusterCount;
        t.clusterId = uint32_t(sector);
    }
}

} // namespace rme
