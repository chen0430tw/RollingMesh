#pragma once
#include "rme/mmd/MmdControls.hpp"
#include "rme/mmd/MmdModel.hpp"
#include "rme/render/FrameGraph.hpp"
#include "rme/rhi/RenderDevice.hpp"
#include <memory>
namespace rme::mmd
{
// Supported MME object/postprocess FX source or cooked package. Device must outlive Effect.
class Renderer;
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
    struct Object
    {
        std::string name;
        Renderer *renderer = nullptr;
        bool visible = true;
    };
    void setControlObjects(std::shared_ptr<ControlObjects>, std::string self = {}, std::string owner = {});
    void setScene(std::span<const Object>, const float *viewProjection, Vec3 eye);
    rhi::Texture namedTexture(const std::string &) const;
    bool objectEffect() const;
    uint32_t objectPassCount() const;
    std::vector<std::string> objectTargets(uint32_t pass) const;
    std::vector<std::string> sharedReads(uint32_t pass) const;
    void bindSharedTexture(const std::string &, rhi::Texture);
    void drawObject(rhi::GraphicsCommandList &, const Surface &, const Material &, rhi::Texture atlas,
                    rhi::Texture toon, rhi::Texture sphere, const float *viewProjection, Vec3 eye, float time,
                    std::span<const rhi::Format> colors = {}, uint32_t pass = ~0u);
    void setParameter(const std::string &name, std::span<const float> values);
    Output addPasses(FrameGraph &, FrameGraph::Resource input, rhi::Texture source, uint32_t width, uint32_t height,
                     float time, float elapsed);
};
} // namespace rme::mmd
