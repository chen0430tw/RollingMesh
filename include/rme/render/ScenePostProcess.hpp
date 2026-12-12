#pragma once
#include "rme/math/Camera.hpp"
#include "rme/render/FrameGraph.hpp"
#include "rme/rhi/RenderDevice.hpp"
#include <array>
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
    // RollingAnime look, as the composite shader reads it (see scene_ao.hlsl):
    // ink = line rgb + colour trace; line = taper, reference distance, inner lines, layer mode;
    // photo = glow, diffusion, gradient, glow threshold; para = gradient rgb + angle (radians).
    struct Look{std::array<float,4> ink{.02f,.015f,.025f,.25f},line{.5f,5,1,0},photo{0,0,0,.8f},para{1,.72f,.5f,0};};
    void look(const Look&);
    // 0 = the picture, 1 = colour layer (no lines, alpha = coverage), 2 = line layer (alpha = ink).
    void layer(int mode);
    rhi::Texture output()const;
    rhi::Texture mask()const;
};
}
