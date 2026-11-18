#pragma once
#include "rme/mmd/MmdModel.hpp"
#include "rme/render/SceneLighting.hpp"
#include "rme/render/FrameGraph.hpp"
#include "rme/rhi/RenderDevice.hpp"
#include <optional>
namespace rme::mmd
{
class Effect;
class Renderer
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    Renderer(rhi::RenderDevice &, Model &, const std::string &shaderDirectory);
    Renderer(rhi::RenderDevice &, Model &, const std::string &shaderDirectory,rhi::Format color);
    ~Renderer();
    Renderer(const Renderer &) = delete;
    Renderer &operator=(const Renderer &) = delete;
    void setLighting(const rs::Lighting &);
    // Borrowed common-scene sun resources, for the HDR pipeline. Both must outlive drawing.
    void setSunShadow(rhi::Texture, rhi::Buffer);
    void setEffect(Effect *); // Non-owning; effect must outlive use by this renderer.
    void prepare(rhi::GraphicsCommandList &);
    // Draw prepared geometry into an already-open rendering scope, for offscreen effect mappings.
    void drawGeometry(rhi::GraphicsCommandList &, const float *vp, Vec3 eye, Effect *overrideEffect = nullptr,
                      std::span<const rhi::Format> colors = {}, uint32_t pass = ~0u);
    void addPasses(FrameGraph &, FrameGraph::Resource color, rhi::Texture colorTexture, FrameGraph::Resource depth,
                   rhi::Texture depthTexture, const float *viewProj, Vec3 eye, bool clear = false,
                   bool outlines = true, std::optional<FrameGraph::Resource> sun = std::nullopt);
    void drawShadow(rhi::GraphicsCommandList&,const float* vp);
    void submitted(uint64_t fence);
};
} // namespace rme::mmd
