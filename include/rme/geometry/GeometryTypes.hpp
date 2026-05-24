#pragma once
#include "rme/math/Vec.hpp"
#include <cstdint>
#include <vector>

namespace rme {

struct Bounds {
    Vec3 center{};
    Vec3 extent{};
};

struct Cone {
    Vec3 axis{0.0f, 0.0f, 1.0f};
    float cosAngle{1.0f};
};

struct Vertex {
    Vec3 position{};
    Vec3 normal{};
    Color color{1.0f, 1.0f, 1.0f, 1.0f};
    Vec2 uv{0.0f, 0.0f};
};

struct Triangle {
    uint32_t a{};
    uint32_t b{};
    uint32_t c{};
    uint32_t clusterId{};
};

struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<Triangle> triangles;
};

enum class RMEResidencyState : uint8_t {
    NotResident,
    RequestQueued,
    Streaming,
    Resident,
    EvictCandidate,
    EvictPendingFence
};

struct RMECluster {
    uint32_t clusterId{};
    uint32_t pageId{};

    Bounds bounds{};
    Cone normalCone{};

    float screenError{};
    float geometricError{};

    uint32_t materialId{};
};

struct RMESlice {
    uint32_t sliceId{};
    uint32_t cellId{};

    uint32_t firstPage{};
    uint32_t pageCount{};

    float meanDilution{};
    float visibleRatio{};
    float redundancy{};
};

struct RMEStreamingPage {
    uint32_t pageId{};
    uint32_t sliceId{};

    uint64_t gpuOffset{};
    uint32_t compressedSize{};
    uint32_t decodedSize{};

    float dilutionReduction{};
    float evictDilutionCost{};
    float priority{};

    uint64_t lastVisibleFrame{};
    uint64_t safeReleaseFrame{};

    RMEResidencyState residency{RMEResidencyState::NotResident};
};

struct RMEDilutionCell {
    uint16_t x{};
    uint16_t y{};

    float targetQuality{};
    float actualQuality{};
    float dilution{};

    float redundancy{};
    float reflectionRisk{};

    uint32_t dominantPage{};
    uint32_t dominantSlice{};
};

struct RMEWorldCell {
    uint32_t cellId{};
    Bounds bounds{};

    uint32_t firstSlice{};
    uint32_t sliceCount{};

    uint32_t entitySetId{};
    uint32_t hlodProxyId{};

    float streamingPriority{};
};

} // namespace rme
