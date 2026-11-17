#pragma once
#include "rme/animation/Skeleton.hpp"
#include <cstdint>
namespace rme::animation
{
// Self-assembly-inspired explicit modules; no chemistry model or automatic weight solver.
struct RigPort
{
    std::string name, joint, kind;
};
struct JointLimit
{
    std::string joint;
    float maxRotation = 3.14159265359f;
    std::array<float, 3> minOffset{0, 0, 0}, maxOffset{0, 0, 0};
};
struct RigModule
{
    std::string name;
    std::vector<Joint> joints;
    std::vector<RigPort> ports;
    std::vector<JointLimit> limits;
};
struct RigLink
{
    std::string childModule, childPort, parentModule, parentPort;
    // Explicit root bind transform relative to the target port's joint.
    Transform mount;
};
class ModularRig
{
    std::vector<Joint> joints_;
    std::vector<JointLimit> limits_;
    std::vector<Transform> pose_;
    std::vector<Matrix> world_;
    std::unique_ptr<Skeleton> skeleton_;

  public:
    ModularRig(std::span<const RigModule>, std::span<const RigLink>);
    size_t size() const;
    int find(const std::string &qualifiedName) const;
    const std::vector<Joint> &joints() const
    {
        return joints_;
    }
    // Rotations are local deltas from assembled bind pose; limits apply before ozz evaluation.
    void setRotation(uint32_t, const std::array<float, 4> &);
    void setOffset(uint32_t, const std::array<float, 3> &);
    void reset();
    void evaluate();
    const std::vector<Matrix> &world() const
    {
        return world_;
    }
};
} // namespace rme::animation
