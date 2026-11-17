#pragma once
#include "rme/physics/TriangleSurface.hpp"
#include <limits>
#include <string>
namespace rme::physics::tmamts
{
struct ElasticConfig
{
    double density = 1, stretchCompliance = 1e-7, bendCompliance = 1e-5;
    // Infinity disables attachment; zero is a hard attachment to the animated target.
    double attachmentCompliance = std::numeric_limits<double>::infinity();
    double contactCompliance = 0, thickness = .002, damping = 2, friction = .2;
    Vec3 gravity{0, -9.81f, 0};
    double floor = -std::numeric_limits<double>::infinity();
    unsigned iterations = 8, substeps = 2;
    size_t contactBudget = 65536;
    bool selfCollision = true;
    // Explicit rest-neighborhood exclusion, 0 disables. Excluded pairs do NOT collide later.
    double restFilterDistance = 0;
};
struct ElasticStats
{
    size_t membraneFaces = 0, hinges = 0, boundaryEdges = 0, skippedFaces = 0;
    size_t contacts = 0, conservativeLimits = 0, restFiltered = 0;
    bool contactBudgetExceeded = false;
    double membraneError = 0, curvatureError = 0, penetration = 0;
};
struct HingeEvaluation
{
    double angle = 0;
    std::array<Vec3, 4> gradient{};
    bool valid = false;
};
// Signed dihedral and its analytic derivative (forward automatic differentiation).
HingeEvaluation evaluateHinge(const std::array<Vec3, 4> &);
class ElasticSurface
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    ElasticSurface(std::span<const Vertex>, std::span<const uint32_t>, ElasticConfig = {});
    ~ElasticSurface();
    ElasticSurface(const ElasticSurface &) = delete;
    ElasticSurface &operator=(const ElasticSurface &) = delete;
    // 0 = prescribed animated target, 1 = area-lumped inverse mass; no automatic border pinning.
    void setMobility(std::span<const float>);
    void reset(std::span<const Vertex>);
    void setVelocities(std::span<const Vec3>);
    // Kinematic triangle obstacle; update it before step. Empty input removes it.
    void setObstacle(std::span<const Vertex>, std::span<const uint32_t>, bool sharedVertexIds = false);
    void step(double dt, std::span<const Vertex> animatedTarget);
    const std::vector<Vertex> &vertices() const;
    const ElasticStats &statistics() const;
};
// Shared viewer options, strict parsing; enables a post-skinning CPU shell, never changes bone weights.
struct ElasticOptions
{
    bool enabled = false, report = false;
    int material = -1;
    ElasticConfig config;
    ElasticOptions();
    bool parse(const std::string &);
};
} // namespace rme::physics::tmamts
