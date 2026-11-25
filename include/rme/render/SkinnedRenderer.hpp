#pragma once
#include "rme/asset/GltfModel.hpp"
#include "rme/game/Locomotion.hpp"
#include "rme/render/SceneLighting.hpp"
#include "rme/rhi/RenderDevice.hpp"
#include <memory>
namespace rme {
class SkinnedRenderer {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    SkinnedRenderer(rhi::RenderDevice&,const std::string& asset,const std::string& shaderDirectory,LocomotionClips clips={});
    // Takes ownership of an already loaded model.
    SkinnedRenderer(rhi::RenderDevice&,GltfModel model,const std::string& shaderDirectory,LocomotionClips clips={});
    ~SkinnedRenderer();
    void reset(Vec3 position,float yaw);
    void update(Vec3 position,float yaw,float actualSpeed,float dt);
    void prepare(rhi::GraphicsCommandList&,const rs::Lighting&,rhi::Texture sunDepth,rhi::Buffer sunData);
    void drawShadow(rhi::GraphicsCommandList&,const float* vp);
    void draw(rhi::GraphicsCommandList&,const float* vp,Vec3 eye,float projectionPixels=600);
    void setLodEnabled(bool);
    uint64_t triangles()const;
    uint64_t baseTriangles()const;
    unsigned lodLevels()const;
    void submitted(uint64_t);
    const GltfModel& model()const;
    MotionState motionState()const;
};
}
