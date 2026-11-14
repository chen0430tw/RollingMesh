#pragma once
#include "rme/mmd/MmdModel.hpp"
#include "rme/render/FrameGraph.hpp"
#include "rme/rhi/RenderDevice.hpp"
#include <memory>
namespace rme::mmd
{
// Supported MME object/postprocess FX source or cooked package. Device must outlive Effect.
class Effect
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    struct Output
    {
        FrameGraph::Resource resource;
        rhi::Texture texture;
    };
    Effect(rhi::RenderDevice &, const std::string &package);
    ~Effect();
    Effect(const Effect &) = delete;
    Effect &operator=(const Effect &) = delete;
    bool objectEffect() const;
    void drawObject(rhi::GraphicsCommandList &, const Surface &, const Material &, rhi::Texture atlas,
                    rhi::Texture toon, rhi::Texture sphere, const float *viewProjection, Vec3 eye, float time);
    void setParameter(const std::string &name, std::span<const float> values);
    Output addPasses(FrameGraph &, FrameGraph::Resource input, rhi::Texture source, uint32_t width, uint32_t height,
                     float time, float elapsed);
};
} // namespace rme::mmd
