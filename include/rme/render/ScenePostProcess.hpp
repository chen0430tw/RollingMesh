#pragma once
#include "rme/math/Camera.hpp"
#include "rme/render/FrameGraph.hpp"
#include "rme/rhi/RenderDevice.hpp"
namespace rme {
class ScenePostProcess {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    ScenePostProcess(rhi::RenderDevice&,const std::string& shaderDirectory);
    ~ScenePostProcess();
    void resize(uint32_t width,uint32_t height,rhi::Texture hdr,rhi::Texture depth);
    FrameGraph::Resource addAo(FrameGraph&,FrameGraph::Resource color,FrameGraph::Resource depth,const Camera&);
    // Ink lines drawn in the composite (RollingAnime): width in pixels at 1080p, 0 = off.
    void outline(float pixels);
    rhi::Texture output()const;
    rhi::Texture mask()const;
};
}
