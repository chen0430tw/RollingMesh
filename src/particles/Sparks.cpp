#include "rme/particles/Sparks.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <limits>
#include <sstream>
#include <stdexcept>
namespace rme::particles
{
namespace
{
void require(bool v, const char *text)
{
    if (!v)
        throw std::invalid_argument(text);
}
float number(const std::string &s)
{
    size_t used = 0;
    float v = std::stof(s, &used);
    require(used == s.size() && std::isfinite(v), "invalid sparks number");
    return v;
}
uint32_t integer(const std::string &s)
{
    require(!s.empty() && s[0] != '-', "invalid sparks integer");
    size_t n = 0;
    auto v = std::stoull(s, &n);
    require(n == s.size() && v <= UINT32_MAX, "invalid sparks integer");
    return uint32_t(v);
}
std::vector<uint8_t> shader(const std::string &folder, const char *name, const char *stage, rhi::Backend backend)
{
    std::ifstream f(std::filesystem::u8path(folder + "/" + name + "." + stage + (backend == rhi::Backend::Vulkan ? ".vk" : ".dx")),
                    std::ios::binary);
    if (!f)
        throw std::runtime_error("missing sparks shader");
    return {std::istreambuf_iterator<char>(f), {}};
}
} // namespace
void Config::validate() const
{
    require(capacity >= 256 && capacity <= 262144 && (capacity & (capacity - 1)) == 0,
            "sparks capacity must be a power of two, 256..262144");
    require(rate <= 20000, "sparks rate must be <= 20000");
    for (float v : {origin.x, origin.y, origin.z, floor, gravity, drag, bounce, friction})
        require(std::isfinite(v), "nonfinite sparks configuration");
    require(std::abs(origin.x) < 10000 && std::abs(origin.y) < 10000 && std::abs(origin.z) < 10000 &&
                std::abs(floor) < 10000,
            "sparks origin/floor outside range");
    require(gravity >= -100 && gravity <= 100 && drag >= 0 && drag <= 20 && bounce >= 0 && bounce <= 1 &&
                friction >= 0 && friction <= 1,
            "sparks physics parameter outside range");
}
bool Options::parse(const std::string &a)
{
    if (a == "--sparks" || a == "--sparks=1")
    {
        enabled = true;
        return true;
    }
    if (a == "--sparks=0")
    {
        enabled = false;
        return true;
    }
    auto eq = a.find('=');
    if (eq == std::string::npos || !a.starts_with("--sparks-"))
        return false;
    auto key = a.substr(0, eq), v = a.substr(eq + 1);
    if (key == "--sparks-rate")
        config.rate = integer(v);
    else if (key == "--sparks-capacity")
        config.capacity = integer(v);
    else if (key == "--sparks-seed")
        config.seed = integer(v);
    else if (key == "--sparks-gravity")
        config.gravity = number(v);
    else if (key == "--sparks-drag")
        config.drag = number(v);
    else if (key == "--sparks-bounce")
        config.bounce = number(v);
    else if (key == "--sparks-floor")
        config.floor = number(v);
    else if (key == "--sparks-smoke" || key == "--sparks-burst" || key == "--sparks-mesh" ||
             key == "--sparks-debug-mesh" || key == "--sparks-mesh-report")
    {
        require(v == "0" || v == "1", "sparks flag requires 0 or 1");
        if (key == "--sparks-smoke")
            config.smoke = v == "1";
        else if (key == "--sparks-burst")
            config.burst = v == "1";
        else if (key == "--sparks-mesh")
            config.meshCollision = v == "1";
        else if (key == "--sparks-debug-mesh")
            config.debugMesh = v == "1";
        else
            config.reportMesh = v == "1";
    }
    else if (key == "--sparks-origin")
    {
        std::istringstream in(v);
        std::string s;
        float xyz[3];
        for (int i = 0; i < 3; ++i)
        {
            require(bool(std::getline(in, s, ',')), "sparks origin requires x,y,z");
            xyz[i] = number(s);
        }
        require(!std::getline(in, s, ','), "sparks origin has extra values");
        config.origin = {xyz[0], xyz[1], xyz[2]};
    }
    else
        return false;
    config.validate();
    return true;
}
void referenceStep(Particle &p, const Config &cfg, std::span<const Collider> boxes,
                   const physics::tmamts::TriangleSurface *mesh, float alpha0, float alpha1, float meshDuration)
{
    constexpr float dt = 1.f / 120;
    float &age = p.positionAge[3];
    if (p.velocityLife[3] <= 0 || age >= p.velocityLife[3])
        return;
    age += dt;
    if (age >= p.velocityLife[3])
        return;
    bool smoke = p.shape[1] > 1.5f;
    float drag = std::exp(-(smoke ? .65f : cfg.drag) * dt);
    std::array<float, 3> old{}, end{}, normal{}, contact{};
    for (int a = 0; a < 3; ++a)
    {
        old[a] = p.positionAge[a];
        float gravity = a == 1 ? (smoke ? .6f : cfg.gravity) : 0;
        p.velocityLife[a] = (p.velocityLife[a] + gravity * dt) * drag;
        end[a] = old[a] + p.velocityLife[a] * dt;
    }
    float radius = smoke ? .005f : std::max(.002f, p.shape[0] * .15f), best = 2;
    if (end[1] < cfg.floor + radius)
    {
        best = std::clamp((old[1] - cfg.floor - radius) / std::max(old[1] - end[1], 1e-8f), 0.f, 1.f);
        normal = {0, 1, 0};
        for (int a = 0; a < 3; ++a)
            contact[a] = old[a] + (end[a] - old[a]) * best;
        contact[1] = cfg.floor + radius;
    }
    for (auto &box : boxes)
    {
        std::array<float, 3> lo{}, hi{};
        bool inside = true;
        for (int a = 0; a < 3; ++a)
        {
            lo[a] = box.minimum[a] - radius;
            hi[a] = box.maximum[a] + radius;
            inside &= old[a] > lo[a] && old[a] < hi[a];
        }
        if (inside)
        {
            float nearest = std::numeric_limits<float>::max();
            int axis = 0;
            float sign = -1;
            for (int a = 0; a < 3; ++a)
            {
                if (old[a] - lo[a] < nearest)
                {
                    nearest = old[a] - lo[a];
                    axis = a;
                    sign = -1;
                }
                if (hi[a] - old[a] < nearest)
                {
                    nearest = hi[a] - old[a];
                    axis = a;
                    sign = 1;
                }
            }
            best = 0;
            normal = {0, 0, 0};
            normal[axis] = sign;
            contact = old;
            contact[axis] = sign < 0 ? lo[axis] : hi[axis];
            break;
        }
        float entry = 0, exit = 1;
        std::array<float, 3> n{};
        bool hit = true;
        for (int a = 0; a < 3; ++a)
        {
            float d = end[a] - old[a];
            if (std::abs(d) < 1e-8f)
            {
                if (old[a] < lo[a] || old[a] > hi[a])
                    hit = false;
                continue;
            }
            float t0 = (lo[a] - old[a]) / d, t1 = (hi[a] - old[a]) / d;
            float sign = d > 0 ? -1.f : 1.f;
            if (t0 > t1)
                std::swap(t0, t1);
            if (t0 > entry)
            {
                entry = t0;
                n = {0, 0, 0};
                n[a] = sign;
            }
            exit = std::min(exit, t1);
            if (entry > exit)
                hit = false;
        }
        if (hit && entry >= 0 && entry <= 1 && entry < best && (n[0] != 0 || n[1] != 0 || n[2] != 0))
        {
            best = entry;
            normal = n;
            for (int a = 0; a < 3; ++a)
                contact[a] = old[a] + (end[a] - old[a]) * entry;
        }
    }
    if (mesh && cfg.meshCollision)
    {
        auto hit = mesh->sweepSphere({old[0], old[1], old[2]}, {end[0], end[1], end[2]}, radius, alpha0, alpha1,
                                     std::min(best, 1.f));
        if (hit.hit && hit.time < best)
        {
            Vec3 surfaceVelocity = hit.displacement * (1 / std::max(meshDuration * (alpha1 - alpha0), 1e-8f));
            Vec3 velocity{p.velocityLife[0], p.velocityLife[1], p.velocityLife[2]}, n = hit.endNormal;
            Vec3 relative = velocity - surfaceVelocity;
            float vn = dot(relative, n);
            Vec3 point = hit.endPoint + n * (radius + .0001f);
            if (vn < 0)
                velocity =
                    surfaceVelocity + (relative - n * vn) * (1 - cfg.friction) - n * vn * (smoke ? .05f : cfg.bounce);
            p.positionAge[0] = point.x;
            p.positionAge[1] = point.y;
            p.positionAge[2] = point.z;
            p.velocityLife[0] = velocity.x;
            p.velocityLife[1] = velocity.y;
            p.velocityLife[2] = velocity.z;
            p.shape[3] += 1;
            p.contact[0] += 1;
            p.contact[1] += hit.limited ? 1 : 0;
            p.contact[2] = float(hit.triangle);
            p.contact[3] = hit.time;
            return;
        }
    }
    if (best <= 1)
    {
        float vn = 0;
        for (int a = 0; a < 3; ++a)
            vn += p.velocityLife[a] * normal[a];
        for (int a = 0; a < 3; ++a)
        {
            p.positionAge[a] = contact[a] + normal[a] * .0001f;
            if (vn < 0)
                p.velocityLife[a] = (p.velocityLife[a] - normal[a] * vn) * (1 - cfg.friction) -
                                    normal[a] * vn * (smoke ? .05f : cfg.bounce);
        }
        p.shape[3] += 1;
    }
    else
        for (int a = 0; a < 3; ++a)
            p.positionAge[a] = end[a];
}
struct Sparks::Impl
{
    rhi::RenderDevice &d;
    Config cfg;
    rhi::Buffer particles, colliders, dummyTriangles, dummyNodes;
    struct MeshSlot
    {
        rhi::Buffer triangles, nodes;
        rhi::BindingGroup binding;
        uint64_t fence = 0;
    };
    std::array<MeshSlot, 3> slots{};
    uint32_t meshSlot = 0;
    bool meshActive = false;
    double meshDuration = 0;
    std::unique_ptr<physics::tmamts::TriangleSurface> mesh;
    rhi::Pipeline compute, spark, smoke;
    rhi::BindingGroup simulation, drawSpark, drawSmoke;
    uint32_t tick = 0, boxCount = 0;
    double accumulator = 0;
    struct SimPC
    {
        uint32_t frame[4];
        float originFloor[4], physics[4];
        uint32_t emission[4], meshCounts[4];
        float meshTiming[4];
    };
    struct DrawPC
    {
        float vp[16], right[4], up[4], eye[4], mode[4];
    };
    Impl(rhi::RenderDevice &device, const Config &c) : d(device), cfg(c)
    {
    }
    ~Impl()
    {
        d.graphicsQueue().waitIdle();
        for (auto g : {simulation, drawSpark, drawSmoke})
            if (g)
                d.destroy(g);
        for (auto p : {compute, spark, smoke})
            if (p)
                d.destroy(p);
        for (auto &slot : slots)
        {
            if (slot.binding)
                d.destroy(slot.binding);
            if (slot.triangles)
                d.destroy(slot.triangles);
            if (slot.nodes)
                d.destroy(slot.nodes);
        }
        if (dummyTriangles)
            d.destroy(dummyTriangles);
        if (dummyNodes)
            d.destroy(dummyNodes);
        if (particles)
            d.destroy(particles);
        if (colliders)
            d.destroy(colliders);
    }
};
Sparks::Sparks(rhi::RenderDevice &d, const Config &cfg, const std::string &directory, rhi::Format color,
               std::span<const AABB> obstacles)
    : impl(std::make_unique<Impl>(d, cfg))
{
    cfg.validate();
    require(obstacles.size() <= 64, "sparks supports at most 64 AABB colliders");
    auto &p = *impl;
    std::vector<Collider> boxes;
    for (auto &b : obstacles)
    {
        for (float v : {b.mn.x, b.mn.y, b.mn.z, b.mx.x, b.mx.y, b.mx.z})
            require(std::isfinite(v), "invalid sparks collider");
        require(b.mn.x <= b.mx.x && b.mn.y <= b.mx.y && b.mn.z <= b.mx.z, "inverted sparks collider");
        boxes.push_back({{b.mn.x, b.mn.y, b.mn.z, 0}, {b.mx.x, b.mx.y, b.mx.z, 0}});
    }
    p.boxCount = uint32_t(boxes.size());
    if (boxes.empty())
        boxes.resize(1);
    std::vector<Particle> initial(cfg.capacity);
    p.particles =
        d.createBuffer({initial.size() * sizeof(Particle), rhi::BufferUsage::Storage | rhi::BufferUsage::CopySource,
                        rhi::Memory::DeviceLocal, "Niagara-inspired particles"},
                       rhi::bytes(initial));
    p.colliders = d.createBuffer({boxes.size() * sizeof(Collider), rhi::BufferUsage::Storage, rhi::Memory::DeviceLocal,
                                  "particle AABB colliders"},
                                 rhi::bytes(boxes));
    physics::tmamts::MotionTriangle dummyTriangle{};
    physics::tmamts::BvhNode dummyNode{};
    p.dummyTriangles = d.createBuffer(
        {sizeof(dummyTriangle), rhi::BufferUsage::Storage, rhi::Memory::DeviceLocal, "empty collision triangles"},
        rhi::bytes(dummyTriangle));
    p.dummyNodes =
        d.createBuffer({sizeof(dummyNode), rhi::BufferUsage::Storage, rhi::Memory::DeviceLocal, "empty collision BVH"},
                       rhi::bytes(dummyNode));
    rhi::PipelineDesc cs;
    cs.compute = shader(directory, "sparks_sim", "cs", d.backend());
    cs.constants = sizeof(Impl::SimPC);
    cs.bindings = {{2, rhi::BindingType::StorageBufferWrite},
                   {4, rhi::BindingType::StorageBufferRead},
                   {5, rhi::BindingType::StorageBufferRead},
                   {6, rhi::BindingType::StorageBufferRead}};
    p.compute = d.createPipeline(cs);
    std::array<rhi::Binding, 4> b{
        rhi::Binding{2, {}, p.particles, 0, initial.size() * sizeof(Particle), sizeof(Particle)},
        rhi::Binding{4, {}, p.colliders, 0, boxes.size() * sizeof(Collider), sizeof(Collider)},
        rhi::Binding{5,
                     {},
                     p.dummyTriangles,
                     0,
                     sizeof(physics::tmamts::MotionTriangle),
                     sizeof(physics::tmamts::MotionTriangle)},
        rhi::Binding{6, {}, p.dummyNodes, 0, sizeof(physics::tmamts::BvhNode), sizeof(physics::tmamts::BvhNode)}};
    p.simulation = d.createBindings(p.compute, b);
    rhi::PipelineDesc pd;
    pd.vertex = shader(directory, "sparks", "vs", d.backend());
    pd.pixel = shader(directory, "sparks", "ps", d.backend());
    pd.colors = {color};
    pd.depth = rhi::Format::Depth32;
    pd.depthTest = true;
    pd.depthWrite = false;
    pd.constants = sizeof(Impl::DrawPC);
    pd.bindings = {{3, rhi::BindingType::StorageBufferRead}};
    pd.blend = true;
    pd.name = "spark additive sprites";
    pd.blending = {rhi::BlendFactor::One, rhi::BlendFactor::One, rhi::BlendFactor::Zero, rhi::BlendFactor::One};
    p.spark = d.createPipeline(pd);
    pd.name = "smoke alpha sprites";
    pd.blending = {rhi::BlendFactor::SourceAlpha, rhi::BlendFactor::InverseSourceAlpha, rhi::BlendFactor::Zero,
                   rhi::BlendFactor::One};
    p.smoke = d.createPipeline(pd);
    rhi::Binding binding{3, {}, p.particles, 0, initial.size() * sizeof(Particle), sizeof(Particle)};
    p.drawSpark = d.createBindings(p.spark, std::span(&binding, 1));
    p.drawSmoke = d.createBindings(p.smoke, std::span(&binding, 1));
}
Sparks::~Sparks() = default;
void Sparks::setCollisionMesh(std::span<const Vertex> vertices, std::span<const uint32_t> indices)
{
    auto &p = *impl;
    if (!p.cfg.meshCollision)
        return;
    std::unique_ptr<physics::tmamts::TriangleSurface> candidate;
    if (!vertices.empty() || !indices.empty())
        candidate = std::make_unique<physics::tmamts::TriangleSurface>(vertices, indices);
    p.d.graphicsQueue().waitIdle();
    for (auto &slot : p.slots)
    {
        if (slot.binding)
            p.d.destroy(slot.binding);
        if (slot.triangles)
            p.d.destroy(slot.triangles);
        if (slot.nodes)
            p.d.destroy(slot.nodes);
        slot = {};
    }
    p.mesh = std::move(candidate);
    p.meshSlot = 0;
    p.meshActive = false;
    p.meshDuration = 0;
    if (!p.mesh) return;
    auto triBytes = p.mesh->gpuTriangles().size() * sizeof(physics::tmamts::MotionTriangle),
         nodeBytes = p.mesh->gpuNodes().size() * sizeof(physics::tmamts::BvhNode);
    for (auto &slot : p.slots)
    {
        slot.triangles = p.d.createBuffer(
            {triBytes, rhi::BufferUsage::Storage, rhi::Memory::Upload, "deformed collision triangles"});
        slot.nodes =
            p.d.createBuffer({nodeBytes, rhi::BufferUsage::Storage, rhi::Memory::Upload, "refitted collision BVH"});
        std::array<rhi::Binding, 4> bindings{
            rhi::Binding{2, {}, p.particles, 0, uint64_t(p.cfg.capacity) * sizeof(Particle), sizeof(Particle)},
            rhi::Binding{
                4, {}, p.colliders, 0, uint64_t(std::max(p.boxCount, 1u)) * sizeof(Collider), sizeof(Collider)},
            rhi::Binding{5, {}, slot.triangles, 0, triBytes, sizeof(physics::tmamts::MotionTriangle)},
            rhi::Binding{6, {}, slot.nodes, 0, nodeBytes, sizeof(physics::tmamts::BvhNode)}};
        slot.binding = p.d.createBindings(p.compute, bindings);
    }
}
void Sparks::updateCollisionMesh(std::span<const Vertex> vertices)
{
    if (impl->mesh)
        impl->mesh->update(vertices);
}
const physics::tmamts::TriangleSurface *Sparks::collisionSurface() const
{
    return impl->mesh.get();
}
void Sparks::submitted(uint64_t fence)
{
    auto &p = *impl;
    if (p.meshActive)
    {
        p.slots[p.meshSlot].fence = fence;
        p.meshSlot = (p.meshSlot + 1) % p.slots.size();
        p.meshActive = false;
    }
}
void Sparks::prepare(rhi::GraphicsCommandList &c, float dt)
{
    auto &p = *impl;
    require(std::isfinite(dt) && dt >= 0 && dt <= .25f, "invalid sparks timestep");
    require(!p.meshActive, "collision upload frame missing submitted fence");
    p.accumulator += dt;
    p.meshDuration += dt;
    uint32_t requested = uint32_t(std::floor((p.accumulator + 1e-8) * 120)), steps = std::min(requested, 30u);
    p.accumulator -= double(steps) / 120;
    if (steps)
    {
        Impl::SimPC pc{{p.cfg.capacity, p.tick, steps, p.cfg.seed},
                       {p.cfg.origin.x, p.cfg.origin.y, p.cfg.origin.z, p.cfg.floor},
                       {p.cfg.gravity, p.cfg.drag, p.cfg.bounce, p.cfg.friction},
                       {p.cfg.rate, uint32_t(p.cfg.burst), uint32_t(p.cfg.smoke), p.boxCount},
                       {0, 0, 0, 0},
                       {float(p.meshDuration), 0, 0, 0}};
        auto bindings = p.simulation;
        if (p.mesh)
        {
            auto &slot = p.slots[p.meshSlot];
            p.d.graphicsQueue().fence().wait(slot.fence);
            auto &triangles = p.mesh->gpuTriangles();
            auto &nodes = p.mesh->gpuNodes();
            p.d.writeUploadBuffer(slot.triangles, rhi::bytes(triangles));
            p.d.writeUploadBuffer(slot.nodes, rhi::bytes(nodes));
            c.transition(slot.triangles, rhi::BufferState::ShaderRead);
            c.transition(slot.nodes, rhi::BufferState::ShaderRead);
            pc.meshCounts[0] = uint32_t(nodes.size());
            pc.meshCounts[1] = uint32_t(triangles.size());
            bindings = slot.binding;
            p.meshActive = true;
        }
        else
        {
            c.transition(p.dummyTriangles, rhi::BufferState::ShaderRead);
            c.transition(p.dummyNodes, rhi::BufferState::ShaderRead);
        }
        c.transition(p.particles, rhi::BufferState::StorageReadWrite);
        c.transition(p.colliders, rhi::BufferState::ShaderRead);
        c.setPipeline(p.compute);
        c.setBindings(bindings);
        c.setConstants(rhi::bytes(pc));
        c.dispatch((p.cfg.capacity + 63) / 64);
        p.tick += steps;
        if (p.mesh)
            p.mesh->commit();
        p.meshDuration = 0;
    }
    c.transition(p.particles, rhi::BufferState::ShaderRead);
}
void Sparks::addPasses(FrameGraph &graph, FrameGraph::Resource color, rhi::Texture target, FrameGraph::Resource depth,
                       rhi::Texture z, const float *vp, Vec3 eye, Vec3 focus)
{
    auto &p = *impl;
    Impl::DrawPC pc{};
    pc.mode[1] = p.cfg.debugMesh ? 1.f : 0.f;
    std::copy_n(vp, 16, pc.vp);
    auto forward = normalize(focus - eye), right = normalize(cross(forward, {0, 1, 0})),
         up = normalize(cross(right, forward));
    pc.right[0] = right.x;
    pc.right[1] = right.y;
    pc.right[2] = right.z;
    pc.up[0] = up.x;
    pc.up[1] = up.y;
    pc.up[2] = up.z;
    pc.eye[0] = eye.x;
    pc.eye[1] = eye.y;
    pc.eye[2] = eye.z;
    // Conservatively mark the depth attachment writable because the current RHI requires that layout;
    // both sprite pipelines keep depthWrite=false and preserve existing scene depth.
    graph.addPass("Sparks sprites",
                  {FrameGraph::write(color), FrameGraph::write(depth, rhi::ResourceState::DepthWrite)},
                  [this, target, z, pc](rhi::CommandList &base) mutable {
                      auto &c = static_cast<rhi::GraphicsCommandList &>(base);
                      rhi::Rendering r;
                      r.colors = {{target, {0, 0, 0, 1}, false}};
                      r.depth = z;
                      r.clearDepthEnabled = false;
                      c.beginRendering(r);
                      pc.mode[0] = 2;
                      c.setPipeline(impl->smoke);
                      c.setBindings(impl->drawSmoke);
                      c.setConstants(rhi::bytes(pc));
                      c.draw(6, impl->cfg.capacity);
                      pc.mode[0] = 0;
                      c.setPipeline(impl->spark);
                      c.setBindings(impl->drawSpark);
                      c.setConstants(rhi::bytes(pc));
                      c.draw(6, impl->cfg.capacity);
                      c.endRendering();
                  });
}
void Sparks::reset(std::span<const Particle> initial)
{
    auto &p = *impl;
    require(initial.size() <= p.cfg.capacity, "particle reset exceeds capacity");
    std::vector<Particle> data(p.cfg.capacity);
    std::copy(initial.begin(), initial.end(), data.begin());
    p.d.writeBuffer(p.particles, rhi::bytes(data));
    p.tick = 0;
    p.accumulator = 0;
}
std::vector<Particle> Sparks::readback()
{
    auto &p = *impl;
    auto data = p.d.readBuffer(p.particles, p.cfg.capacity * sizeof(Particle));
    std::vector<Particle> out(p.cfg.capacity);
    std::memcpy(out.data(), data.data(), data.size());
    return out;
}
uint32_t Sparks::ticks() const
{
    return impl->tick;
}
} // namespace rme::particles
