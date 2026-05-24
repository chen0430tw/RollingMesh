// Verifies the v0.5 GPU-prep building blocks:
//   - MeshletPacket bounds/cone (buildClusters + coneBackfaceCulled)
//   - KReflectPacket GPU layout (compile-time static_asserts in KReflectGpu.hpp,
//     plus a runtime offset/size dump and toGpu() sanity)

#include "rme/geometry/ProceduralMesh.hpp"
#include "rme/geometry/Meshlet.hpp"
#include "rme/reflection/KReflectGpu.hpp"
#include <cstdio>
#include <cstddef>

int main() {
    using namespace rme;

    // --- Meshlet bounds/cone on the faceted core (clustered by longitude) ---
    Mesh core = makeFacetedCoreMesh(10, 22);
    auto clusters = buildClusters(core);
    std::printf("Meshlet bounds/cone\n");
    std::printf("  clusters: %zu (from %zu triangles)\n", clusters.size(), core.triangles.size());

    // Pick a viewpoint on +X and count how many clusters cull as backfacing.
    Vec3 viewPos{4.0f, 0.0f, 0.0f};
    int culled = 0;
    for (const auto& c : clusters) if (coneBackfaceCulled(c, viewPos)) ++culled;
    std::printf("  from viewPos(+X): %d / %zu clusters back-face culled\n", culled, clusters.size());

    // Show a couple of clusters' bounds + cone.
    for (size_t i = 0; i < clusters.size() && i < 3; ++i) {
        const auto& c = clusters[i];
        std::printf("  cluster %u: tris=%u center(%.2f,%.2f,%.2f) radius=%.2f coneAxis(%.2f,%.2f,%.2f) cosHalf=%.3f\n",
                    c.clusterId, c.triangleCount,
                    c.bounds.center.x, c.bounds.center.y, c.bounds.center.z, c.radius,
                    c.normalCone.axis.x, c.normalCone.axis.y, c.normalCone.axis.z, c.normalCone.cosAngle);
    }

    // --- General meshlet generation (for GPU mesh shaders) ---
    auto mb = buildMeshlets(core, 64, 124);
    std::printf("Meshlet generation (max 64v/124p)\n");
    std::printf("  %zu meshlets, %zu meshlet-verts, %zu prim-indices\n",
                mb.meshlets.size(), mb.meshletVertices.size(), mb.meshletPrims.size());
    bool limitsOk = true;
    for (auto& m : mb.meshlets) if (m.vertexCount > 64 || m.primCount > 124) limitsOk = false;
    std::printf("  limits respected: %s; first meshlet: %u verts %u prims coneCos %.3f\n",
                limitsOk ? "yes" : "NO",
                mb.meshlets.empty()?0:mb.meshlets[0].vertexCount,
                mb.meshlets.empty()?0:mb.meshlets[0].primCount,
                mb.meshlets.empty()?0.f:mb.meshlets[0].coneCos);

    // --- KReflectPacket GPU layout ---
    std::printf("KReflect GPU layout (std430)\n");
    std::printf("  sizeof(KReflectPacketGpu) = %zu (expect 192)\n", sizeof(KReflectPacketGpu));
    std::printf("  offsets: geo=%zu light=%zu shape=%zu photo=%zu style=%zu ctrl=%zu\n",
                offsetof(KReflectPacketGpu, geo),  offsetof(KReflectPacketGpu, light),
                offsetof(KReflectPacketGpu, shape),offsetof(KReflectPacketGpu, photo),
                offsetof(KReflectPacketGpu, style),offsetof(KReflectPacketGpu, ctrl));

    KReflectPacket K = makeDefaultTPSRPacket();
    KReflectPacketGpu g = toGpu(K);
    std::printf("  toGpu sanity: shape.a=(%.3f,%.3f,%.3f) eps=%.3f  photo.K0=%.1f  ctrl.gate=%.1f\n",
                g.shape.a[0], g.shape.a[1], g.shape.a[2], g.shape.eps, g.photo.K0, g.ctrl.gate);

    bool ok = (sizeof(KReflectPacketGpu) == 192)
           && (clusters.size() > 0)
           && (g.photo.K0 == K.photo.K0) && (g.shape.eps == K.shape.eps);
    std::printf("%s\n", ok ? "[OK] meshlet + kreflect checks passed" : "[FAIL] check mismatch");
    return ok ? 0 : 1;
}
