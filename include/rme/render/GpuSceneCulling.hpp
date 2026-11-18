#pragma once
#include "rme/render/FrameGraph.hpp"
#include "rme/rhi/RenderDevice.hpp"
#include <array>
#include <memory>
namespace rme {
struct GpuDrawCandidate {
    std::array<float,4> minimum{},maximum{};
    // count, firstIndex, baseVertex, firstInstance; up to four LODs.
    std::array<std::array<uint32_t,4>,4> ranges{};
    std::array<float,4> errors{};
};
static_assert(sizeof(GpuDrawCandidate)==112);
class GpuSceneCulling {
    struct Impl;std::unique_ptr<Impl> impl_;
public:
    GpuSceneCulling(rhi::RenderDevice&,const std::string& shaderDirectory);
    ~GpuSceneCulling();
    void shutdown();
    void prepare(std::span<const GpuDrawCandidate>);
    FrameGraph::Resource addPass(FrameGraph&,const float* vp,float projectionPixels,float pixelError=1);
    void submitted(uint64_t);
    rhi::Buffer arguments()const;
    std::vector<rhi::DrawIndexedArguments> readArguments()const;
};
}
