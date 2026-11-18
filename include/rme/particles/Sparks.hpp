#pragma once
#include "rme/physics/Collision.hpp"
#include "rme/physics/TriangleSurface.hpp"
#include "rme/render/FrameGraph.hpp"
#include "rme/rhi/RenderDevice.hpp"
#include <array>
#include <memory>
namespace rme::particles
{
struct Particle
{
    std::array<float, 4> positionAge{}, velocityLife{}, shape{}, contact{};
};
static_assert(sizeof(Particle) == 64);
struct Collider
{
    std::array<float, 4> minimum{}, maximum{};
};
struct Config
{
    uint32_t capacity = 8192, rate = 900, seed = 12345;
    Vec3 origin{.65f, .05f, 0};
    float floor = 0, gravity = -9.81f, drag = .35f, bounce = .45f, friction = .18f;
    bool burst = true, smoke = true, meshCollision = true, debugMesh = false, reportMesh = false;
    void validate() const;
};
struct Options
{
    bool enabled = false;
    Config config;
    bool parse(const std::string &argument);
};
// CPU oracle for physical integration. GPU simulation uses the same fixed 1/120 s step.
void referenceStep(Particle &, const Config &, std::span<const Collider>,
                   const physics::tmamts::TriangleSurface *mesh = nullptr, float alpha0 = 0, float alpha1 = 1,
                   float meshDuration = 1.f / 120);
class Sparks
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    Sparks(rhi::RenderDevice &, const Config &, const std::string &shaders, rhi::Format color,
           std::span<const AABB> obstacles = {});
    ~Sparks();
    Sparks(const Sparks &) = delete;
    Sparks &operator=(const Sparks &) = delete;
    // Two empty spans detach a deleted model and release its collision resources.
    void setCollisionMesh(std::span<const Vertex>, std::span<const uint32_t>);
    void updateCollisionMesh(std::span<const Vertex>);
    const physics::tmamts::TriangleSurface *collisionSurface() const;
    void prepare(rhi::GraphicsCommandList &, float dt);
    void submitted(uint64_t fence);
    void addPasses(FrameGraph &, FrameGraph::Resource color, rhi::Texture, FrameGraph::Resource depth, rhi::Texture,
                   const float *vp, Vec3 eye, Vec3 target);
    // Explicit reset/readback for deterministic diagnostics; neither runs per frame.
    void reset(std::span<const Particle> initial = {});
    std::vector<Particle> readback();
    uint32_t ticks() const;
};
} // namespace rme::particles
