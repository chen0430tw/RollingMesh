#pragma once
#include "rme/mmd/MmdModel.hpp"
#include "rme/render/FrameGraph.hpp"
#include "rme/rhi/RenderDevice.hpp"
namespace rme::mmd
{
class Effect;
class Renderer
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    Renderer(rhi::RenderDevice &, Model &, const std::string &shaderDirectory);
    ~Renderer();
    Renderer(const Renderer &) = delete;
    Renderer &operator=(const Renderer &) = delete;
    void setEffect(Effect*); // Non-owning; effect must outlive use by this renderer.
    void prepare(rhi::GraphicsCommandList &);
    void addPasses(FrameGraph &, FrameGraph::Resource color, rhi::Texture colorTexture, FrameGraph::Resource depth,
                   rhi::Texture depthTexture, const float *viewProj, Vec3 eye, bool clear = false,
                   bool outlines = true);
    void submitted(uint64_t fence);
};
} // namespace rme::mmd
