#pragma once
#include "rme/geometry/ProceduralMesh.hpp"
#include "rme/net/Network.hpp"
#include "rme/rhi/UploadRing.hpp"

namespace rme::net
{
// Shared RHI draw path for Vulkan and D3D12; world-space vertex positions.
class View
{
    rhi::RenderDevice &d;
    Mesh mannequin;
    rhi::UploadRing uploads;
    rhi::Buffer indices;
    rhi::Pipeline pipeline;
    rhi::BindingGroup binding;
    rhi::UploadRing::Allocation vertices{};
    bool active = false;
    uint32_t count = 0;
    size_t maximum = 0;

  public:
    View(rhi::RenderDevice &device, rhi::Pipeline scenePipeline, rhi::Texture white)
        : d(device), mannequin(makeMannequin()),
          uploads(device, uint64_t(maxPlayers) * mannequin.vertices.size() * sizeof(Vertex) + 256),
          pipeline(scenePipeline)
    {
        std::vector<uint32_t> all;
        for (unsigned i = 0; i < maxPlayers; ++i)
            for (auto &t : mannequin.triangles)
                for (auto index : {t.a, t.b, t.c})
                    all.push_back(index + uint32_t(i * mannequin.vertices.size()));
        indices = d.createBuffer({all.size() * 4, rhi::BufferUsage::Index, rhi::Memory::DeviceLocal, "network avatars"},
                                 rhi::bytes(all));
        rhi::Binding b{0, white};
        binding = d.createBindings(pipeline, std::span(&b, 1));
    }
    ~View()
    {
        d.graphicsQueue().waitIdle();
        d.destroy(binding);
        d.destroy(indices);
    }
    void prepare(rhi::GraphicsCommandList &c, std::span<const PlayerState> players, uint32_t local)
    {
        if (players.size() > maxPlayers)
            throw std::length_error("network actor draw limit");
        maximum = std::max(maximum, players.size());
        count = uint32_t(players.size() * mannequin.triangles.size() * 3);
        if (!count)
            return;
        std::vector<Vertex> result;
        result.reserve(players.size() * mannequin.vertices.size());
        for (auto &p : players)
        {
            float cy = std::cos(p.yaw), sy = std::sin(p.yaw);
            auto rotate = [&](Vec3 v) { return Vec3{cy * v.x + sy * v.z, v.y, -sy * v.x + cy * v.z}; };
            for (auto v : mannequin.vertices)
            {
                v.position = rotate(v.position) + p.position;
                v.normal = rotate(v.normal);
                v.color = p.id == local ? Color{.05f, .8f, 1, 1} : Color{1, .35f, .06f, 1};
                result.push_back(v);
            }
        }
        uploads.begin();
        vertices = uploads.upload(rhi::bytes(result));
        active = true;
        c.transition(vertices.buffer, rhi::BufferState::Vertex);
        c.transition(indices, rhi::BufferState::Index);
    }
    void draw(rhi::GraphicsCommandList &c, const float *vp, Vec3 eye)
    {
        if (!count)
            return;
        struct Constants
        {
            float mvp[16];
            float tint[4]{1, 1, 1, 1};
            float eye[4]{};
            float material[4]{0, .7f, 0, 0};
            float anime[4]{}; // same layout as the scene pipeline's constants (PC in rhi_viewer.cpp)
        } pc;
        std::copy(vp, vp + 16, pc.mvp);
        pc.eye[0] = eye.x;
        pc.eye[1] = eye.y;
        pc.eye[2] = eye.z;
        c.setPipeline(pipeline);
        c.setBindings(binding);
        c.setConstants(rhi::bytes(pc));
        c.setVertexBuffer(vertices.buffer, sizeof(Vertex), vertices.offset);
        c.setIndexBuffer(indices);
        c.drawIndexed(count);
    }
    void submitted(uint64_t fence)
    {
        if (active)
        {
            uploads.submitted(fence);
            active = false;
        }
    }
    size_t maxPlayersSeen() const
    {
        return maximum;
    }
};
} // namespace rme::net
