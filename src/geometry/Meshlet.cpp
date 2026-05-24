#include "rme/geometry/Meshlet.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace rme {

std::vector<ClusterInfo> buildClusters(const Mesh& mesh) {
    // Group triangle indices by clusterId (ordered).
    std::map<uint32_t, std::vector<const Triangle*>> groups;
    for (const auto& t : mesh.triangles) groups[t.clusterId].push_back(&t);

    std::vector<ClusterInfo> out;
    out.reserve(groups.size());

    for (auto& [cid, tris] : groups) {
        ClusterInfo ci{};
        ci.clusterId     = cid;
        ci.triangleCount = uint32_t(tris.size());

        Vec3 mn{ std::numeric_limits<float>::infinity(),
                 std::numeric_limits<float>::infinity(),
                 std::numeric_limits<float>::infinity() };
        Vec3 mx{ -std::numeric_limits<float>::infinity(),
                 -std::numeric_limits<float>::infinity(),
                 -std::numeric_limits<float>::infinity() };

        Vec3 normalSum{0, 0, 0};
        std::vector<Vec3> outwardNormals;
        outwardNormals.reserve(tris.size());

        for (const Triangle* t : tris) {
            const Vec3& p0 = mesh.vertices[t->a].position;
            const Vec3& p1 = mesh.vertices[t->b].position;
            const Vec3& p2 = mesh.vertices[t->c].position;
            for (const Vec3& p : {p0, p1, p2}) {
                mn.x = std::min(mn.x, p.x); mn.y = std::min(mn.y, p.y); mn.z = std::min(mn.z, p.z);
                mx.x = std::max(mx.x, p.x); mx.y = std::max(mx.y, p.y); mx.z = std::max(mx.z, p.z);
            }
            // cross(p1-p0, p2-p0) is inward by RME convention; negate to outward.
            Vec3 nOut = normalize(cross(p1 - p0, p2 - p0)) * -1.0f;
            outwardNormals.push_back(nOut);
            normalSum = normalSum + nOut;
        }

        ci.bounds.center = (mn + mx) * 0.5f;
        ci.bounds.extent = (mx - mn) * 0.5f;
        ci.radius        = length(ci.bounds.extent);

        Vec3 axis = normalize(normalSum);
        ci.normalCone.axis = axis;
        float cosMin = 1.0f;
        for (const Vec3& n : outwardNormals) cosMin = std::min(cosMin, dot(axis, n));
        ci.normalCone.cosAngle = cosMin;   // cos of the cone half-angle

        out.push_back(ci);
    }
    return out;
}

MeshletBuild buildMeshlets(const Mesh& mesh, uint32_t maxVerts, uint32_t maxPrims) {
    MeshletBuild out;

    MeshletDesc cur{};
    cur.vertexOffset = 0; cur.primOffset = 0;
    std::map<uint32_t, uint8_t> localOf;   // global vert -> local index within current meshlet
    std::vector<uint32_t> curGlobals;      // global verts of current meshlet
    std::vector<Vec3> curNormals;          // outward face normals for the cone

    auto finalize = [&]() {
        if (cur.primCount == 0) return;
        // Cone: average outward normal axis + min dot.
        Vec3 sum{0,0,0};
        for (auto& n : curNormals) sum = sum + n;
        Vec3 axis = normalize(sum);
        float cosMin = 1.0f;
        for (auto& n : curNormals) cosMin = std::min(cosMin, dot(axis, n));
        // Bounds from the meshlet's vertices.
        Vec3 mn{ 1e30f, 1e30f, 1e30f}, mx{-1e30f,-1e30f,-1e30f};
        for (uint32_t gi : curGlobals) {
            const Vec3& p = mesh.vertices[gi].position;
            mn.x=std::min(mn.x,p.x); mn.y=std::min(mn.y,p.y); mn.z=std::min(mn.z,p.z);
            mx.x=std::max(mx.x,p.x); mx.y=std::max(mx.y,p.y); mx.z=std::max(mx.z,p.z);
        }
        cur.center = (mn + mx) * 0.5f;
        cur.radius = length((mx - mn) * 0.5f);
        cur.coneAxis = axis; cur.coneCos = cosMin;
        cur.vertexCount = uint32_t(curGlobals.size());
        out.meshlets.push_back(cur);
        // Append this meshlet's global vertex table.
        for (uint32_t gi : curGlobals) out.meshletVertices.push_back(gi);
        // Start a fresh meshlet.
        cur = MeshletDesc{};
        cur.vertexOffset = uint32_t(out.meshletVertices.size());
        cur.primOffset   = uint32_t(out.meshletPrims.size());
        localOf.clear(); curGlobals.clear(); curNormals.clear();
    };

    for (const auto& t : mesh.triangles) {
        uint32_t g[3] = {t.a, t.b, t.c};
        // Count how many new unique verts this triangle would add.
        int newVerts = 0;
        for (uint32_t gi : g) if (localOf.find(gi) == localOf.end()) ++newVerts;
        if ((curGlobals.size() + newVerts > maxVerts) || (cur.primCount + 1 > maxPrims)) {
            finalize();
            for (uint32_t gi : g) (void)gi;  // recount against the fresh meshlet below
        }
        uint8_t local[3];
        for (int k = 0; k < 3; ++k) {
            auto it = localOf.find(g[k]);
            if (it == localOf.end()) {
                uint8_t li = uint8_t(curGlobals.size());
                localOf[g[k]] = li; curGlobals.push_back(g[k]); local[k] = li;
            } else local[k] = it->second;
        }
        out.meshletPrims.push_back(local[0]);
        out.meshletPrims.push_back(local[1]);
        out.meshletPrims.push_back(local[2]);
        cur.primCount++;
        Vec3 p0 = mesh.vertices[g[0]].position, p1 = mesh.vertices[g[1]].position, p2 = mesh.vertices[g[2]].position;
        curNormals.push_back(normalize(cross(p1 - p0, p2 - p0)) * -1.0f);  // outward
    }
    finalize();
    return out;
}

bool coneBackfaceCulled(const ClusterInfo& c, Vec3 viewPos) {
    Vec3 d = normalize(c.bounds.center - viewPos);     // camera -> cluster
    float cosT = std::clamp(c.normalCone.cosAngle, -1.0f, 1.0f);
    float sinT = std::sqrt(std::max(0.0f, 1.0f - cosT * cosT));
    float ad   = std::clamp(dot(c.normalCone.axis, d), -1.0f, 1.0f);
    // Minimum of dot(n, d) over all normals the cone can contain:
    //   = cos(angle(axis,d) + halfAngle) = ad*cosT - sqrt(1-ad^2)*sinT
    float minDot = ad * cosT - std::sqrt(std::max(0.0f, 1.0f - ad * ad)) * sinT;
    return minDot > 0.0f;   // every outward normal points away -> cull
}

} // namespace rme
