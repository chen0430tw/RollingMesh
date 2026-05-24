#pragma once
#include "rme/geometry/GeometryTypes.hpp"
#include <vector>

namespace rme {

// Per-cluster (meshlet) bounds + normal cone, the inputs a GPU amplification /
// task shader needs to cull clusters before the mesh shader runs.
//
// Clusters are grouped by Triangle::clusterId. For each cluster we compute:
//   - bounds: AABB (center + half-extent) + bounding-sphere radius
//   - normalCone: outward average normal axis + cos of the cone half-angle
//
// RME mesh winding gives inward face normals (cross(p1-p0, p2-p0)); these
// helpers negate to outward so the cone backface test uses standard convention.

struct ClusterInfo {
    uint32_t clusterId{};
    uint32_t triangleCount{};
    Bounds   bounds{};        // center + half-extent (AABB)
    float    radius{};        // bounding-sphere radius
    Cone     normalCone{};    // outward axis + cosAngle (cos of half-angle)
};

// Build per-cluster info for every distinct Triangle::clusterId in the mesh,
// sorted ascending by clusterId.
std::vector<ClusterInfo> buildClusters(const Mesh& mesh);

// True if the whole cluster is back-facing from viewPos (safe to cull).
// Uses the conservative cone test: cull only if even the most front-facing
// normal the cone could contain still points away from the camera.
bool coneBackfaceCulled(const ClusterInfo& c, Vec3 viewPos);

// --- General meshlet generation (for GPU mesh shaders) ---
// Greedily packs triangles into meshlets bounded by maxVerts / maxPrims, each
// with its own local vertex table + local primitive indices + a normal cone.
// This is what a mesh-shader pipeline consumes (vs the cube's trivial 6-face
// partition): works for any mesh (e.g. the faceted core).

struct MeshletDesc {
    uint32_t vertexOffset{}, vertexCount{};   // into MeshletBuild::meshletVertices
    uint32_t primOffset{},   primCount{};     // into MeshletBuild::meshletPrims (3 u8 per prim)
    Vec3  coneAxis{0, 0, 1};
    float coneCos{1.0f};                       // cos of cone half-angle (outward)
    Vec3  center{};
    float radius{};
};

struct MeshletBuild {
    std::vector<MeshletDesc> meshlets;
    std::vector<uint32_t>    meshletVertices;  // global vertex indices grouped per meshlet
    std::vector<uint8_t>     meshletPrims;     // meshlet-local indices (3 per triangle)
};

MeshletBuild buildMeshlets(const Mesh& mesh, uint32_t maxVerts = 64, uint32_t maxPrims = 124);

} // namespace rme
