#pragma once
#include <array>
#include <memory>
#include <span>
#include <string>
#include <vector>
namespace rme::animation
{
using Matrix = std::array<float, 16>;
struct Transform
{
    std::array<float, 3> translation{};
    std::array<float, 4> rotation{0, 0, 0, 1};
    std::array<float, 3> scale{1, 1, 1};
};
struct Joint
{
    std::string name;
    int parent = -1;
    Transform rest;
};
// Stable external joint indices, validated hierarchy and preallocated SIMD work buffers.
// Mutable evaluation scratch makes each instance single-threaded.
class Skeleton
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit Skeleton(std::span<const Joint>);
    ~Skeleton();
    Skeleton(const Skeleton &) = delete;
    Skeleton &operator=(const Skeleton &) = delete;
    size_t size() const;
    int find(const std::string &) const;
    void evaluate(std::span<const Transform> local, std::span<Matrix> world);
    void evaluateMatrices(std::span<const Matrix> local, std::span<Matrix> world);
};
} // namespace rme::animation
