#pragma once
#include "rme/live2d/Live2DModel.hpp"
#include "rme/render/FrameGraph.hpp"
#include "rme/rhi/RenderDevice.hpp"
namespace rme::live2d
{
// SDK/Core evaluation is separate from backend-independent rendering.
class Renderer
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    Renderer(rhi::RenderDevice &, Model &, const std::string &shaderDirectory, uint32_t maskSize = 512);
    ~Renderer();
    Renderer(const Renderer &) = delete;
    Renderer &operator=(const Renderer &) = delete;
    // Must be called before the graph's execute; upload memory is committed after submission.
    void prepare(rhi::GraphicsCommandList &);
    void addPasses(FrameGraph &, FrameGraph::Resource target, rhi::Texture texture, uint32_t width, uint32_t height,
                   bool clear = true);
    void submitted(uint64_t fence);
    uint32_t maskCount() const;
};
} // namespace rme::live2d
