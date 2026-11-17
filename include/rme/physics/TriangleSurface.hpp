#pragma once
#include "rme/geometry/GeometryTypes.hpp"
#include <array>
#include <memory>
#include <optional>
#include <span>
namespace rme::physics::tmamts
{
struct Metric
{
    std::array<double, 4> gram{};
    double area = 0;
    Vec3 normal{};
    bool nondegenerate = false;
};
struct FaceMetric
{
    Metric rest, current;
    std::optional<double> areaRatio;
};
struct SparseAdjacency
{
    std::vector<uint32_t> offsets, neighbors;
    std::vector<double> weights, areaCoupling;
};
struct TriangleContact
{
    Vec3 point{}, normal{};
    double overlapArea = 0;
};
Metric measure(const std::array<Vec3, 3> &);
std::optional<TriangleContact> intersect(const std::array<Vec3, 3> &, const std::array<Vec3, 3> &,
                                         double tolerance = 1e-7);
struct FaceContact
{
    uint32_t first = 0, second = 0;
    TriangleContact geometry;
};
struct ContactSet
{
    std::vector<FaceContact> contacts;
    bool truncated = false;
};
// Plain layouts shared with HLSL; original face IDs remain independent of BVH ordering.
struct MotionTriangle
{
    std::array<float, 4> previous[3], current[3], restGram, currentGram;
};
struct BvhNode
{
    std::array<float, 4> minimum{}, maximum{};
    std::array<uint32_t, 4> meta{};
};
static_assert(sizeof(MotionTriangle) == 128 && sizeof(BvhNode) == 48);
struct FacePairs { std::vector<std::array<uint32_t,2>> pairs; bool truncated = false; };
struct SphereContact
{
    bool hit = false, limited = false;
    float time = 1;
    uint32_t triangle = 0;
    Vec3 normal{}, endNormal{}, point{}, endPoint{}, displacement{};
};
// Topology is fixed; update accepts world-space deformed vertices and refits swept BVH bounds.
// commit advances the motion baseline only after the consuming simulation step was recorded.
class TriangleSurface
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    TriangleSurface(std::span<const Vertex>, std::span<const uint32_t>);
    ~TriangleSurface();
    TriangleSurface(const TriangleSurface &) = delete;
    TriangleSurface &operator=(const TriangleSurface &) = delete;
    void update(std::span<const Vertex>);
    void commit();
    const std::vector<FaceMetric> &metrics() const;
    const SparseAdjacency &adjacency() const;
    void setCouplingWeights(std::span<const double>);
    const std::vector<MotionTriangle> &gpuTriangles() const;
    const std::vector<BvhNode> &gpuNodes() const;
    FacePairs nearPairs(const TriangleSurface &, float padding, size_t limit = 65536, bool excludeSharedVertices = true) const;
    ContactSet contacts(const TriangleSurface &, size_t limit = 4096, bool excludeSharedVertices = true) const;
    SphereContact sweepSphere(Vec3 start, Vec3 end, float radius, float alpha0 = 0, float alpha1 = 1,
                              float maximumTime = 1) const;
};
} // namespace rme::physics::tmamts
