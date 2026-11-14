#include "vk_engine.hpp"
#include "gpu_profiler.hpp"
#include "renderer_ao.hpp"
#include "runtime_session.hpp"
#include "vulkan_rhi.hpp"
#include "rme/render/FrameGraph.hpp"
#include <memory>
#include <stdexcept>

namespace rmevk {
namespace {
void recordShadow(VkCommandBuffer cmd,const PushConstants& pc) {
    const auto gpuShadow = gGpuProfiler.begin(cmd, GpuSection::Shadow);
    // --- Shadow pass: render the level depth from the light's POV ---
    if (gShadows && gLevelMode) {
        VkClearValue sc; sc.depthStencil = {1.0f, 0};
        VkRenderPassBeginInfo srp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        srp.renderPass = gShadowPass; srp.framebuffer = gShadowFB;
        srp.renderArea.extent = {kShadowDim, kShadowDim};
        srp.clearValueCount = 1; srp.pClearValues = &sc;
        vkCmdBeginRenderPass(cmd, &srp, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport sv{0, 0, float(kShadowDim), float(kShadowDim), 0, 1};
        VkRect2D ssc{{0, 0}, {kShadowDim, kShadowDim}};
        vkCmdSetViewport(cmd, 0, 1, &sv); vkCmdSetScissor(cmd, 0, 1, &ssc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gShadowPipeline);
        ShadowPush sp{}; std::memcpy(sp.lightVP, pc.lightVP, sizeof(sp.lightVP));
        vkCmdPushConstants(cmd, gShadowPipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ShadowPush), &sp);
        VkDeviceSize so = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &gVertexBuffer, &so);
        vkCmdBindIndexBuffer(cmd, gIndexBuffer, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, gIndexCount, 1, 0, 0, 0);
        if (gThirdPerson && gAvatarIndexCount > 0) {   // avatar casts a shadow too
            Matrix lvp; std::memcpy(&lvp._11, pc.lightVP, sizeof(lvp));
            Matrix alvp = gAvatarModel * lvp;
            ShadowPush asp{}; std::memcpy(asp.lightVP, &alvp._11, sizeof(asp.lightVP));
            vkCmdPushConstants(cmd, gShadowPipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ShadowPush), &asp);
            VkDeviceSize ao = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &gAvatarVB, &ao);
            vkCmdBindIndexBuffer(cmd, gAvatarIB, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, gAvatarIndexCount, 1, 0, 0, 0);
        }
        // Device-local geometry makes full toon shadows inexpensive. Preserve
        // them by default; RME_TOONSHADOW=0 is an explicit quality/perf override.
        static const bool toonShadow = [] {
            const char* value=std::getenv("RME_TOONSHADOW");return !value || std::strcmp(value,"0")!=0;
        }();
        for (const auto& prop : gProps) {           // props cast shadows too (world-space, identity model)
            if (prop.toon && !toonShadow) continue;
            vkCmdPushConstants(cmd, gShadowPipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ShadowPush), &sp);
            VkDeviceSize po = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &prop.vb, &po);
            vkCmdBindIndexBuffer(cmd, prop.ib, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, prop.indexCount, 1, 0, 0, 0);
        }
        vkCmdEndRenderPass(cmd);
    }

    gGpuProfiler.end(cmd, gpuShadow);
}
void recordScene(VkCommandBuffer cmd,const PushConstants& pc,int f) {
    const auto gpuScene = gGpuProfiler.begin(cmd, GpuSection::Scene);
    // --- Scene pass: render geometry into the HDR offscreen target ---
    VkClearValue clears[3];
    clears[0].color = {{0.07f, 0.08f, 0.11f, 1.0f}};
    clears[1].depthStencil = {1.0f, 0};
    clears[2].color = {{0.07f, 0.08f, 0.11f, 1.0f}};
    VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rp.renderPass = gRenderPass; rp.framebuffer = gSceneFB;
    rp.renderArea.extent = gSwapExtent; rp.clearValueCount = 3; rp.pClearValues = clears;
    vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vpt{0, 0, float(gSwapExtent.width), float(gSwapExtent.height), 0, 1};
    VkRect2D scissor{{0, 0}, gSwapExtent};
    vkCmdSetViewport(cmd, 0, 1, &vpt); vkCmdSetScissor(cmd, 0, 1, &scissor);
    const auto gpuSky = gGpuProfiler.begin(cmd, GpuSection::Sky);
    // Background sky first (depth off): fills every pixel; geometry draws over it.
    if (gSkyPipeline) {
        SkyPush sp{}; std::memcpy(sp.invVP, gSkyInvVP, sizeof(sp.invVP));
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gSkyPipeline);
        vkCmdPushConstants(cmd, gSkyLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(SkyPush), &sp);
        vkCmdDraw(cmd, 3, 1, 0, 0);
    }
    gGpuProfiler.end(cmd, gpuSky);
    const auto gpuGeometry = gGpuProfiler.begin(cmd, GpuSection::Geometry);
    // GPU mesh-shader culling path (task shader cone-culls the 6 face meshlets).
    if (gMeshMode && gMeshSupported && pfnDrawMeshTasks) {
        MeshPush mp{};
        std::memcpy(mp.mvp, pc.mvp, sizeof(mp.mvp));
        mp.eyeLocal[0] = gMeshEyeLocal[0]; mp.eyeLocal[1] = gMeshEyeLocal[1];
        mp.eyeLocal[2] = gMeshEyeLocal[2]; mp.eyeLocal[3] = 0.0f;
        mp.meta[0] = gMeshletCount; mp.meta[1] = mp.meta[2] = mp.meta[3] = 0;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gMeshPipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gMeshPipeLayout, 0, 1, &gMeshSet, 0, nullptr);
        vkCmdPushConstants(cmd, gMeshPipeLayout, VK_SHADER_STAGE_TASK_BIT_EXT | VK_SHADER_STAGE_MESH_BIT_EXT,
                           0, sizeof(MeshPush), &mp);
        pfnDrawMeshTasks(cmd, 1, 1, 1);   // one task workgroup of 6 invocations
        // (overlays drawn below)
    } else {

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gPipelineLayout, 0, 1, &gAlbedoSet, 0, nullptr);
    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &gVertexBuffer, &offset);
    vkCmdBindIndexBuffer(cmd, gIndexBuffer, 0, VK_INDEX_TYPE_UINT32);

    if (gPageMode) {
        // Page streaming scene: each resident page draws from its own residency
        // -pool slot buffer (loaded from disk), not the shared cube buffer.
        for (const auto& d : gDraws) {
            if (d.slot < 0) continue;
            const PageSlot& s = gSlots[size_t(d.slot)];
            VkDeviceSize off0 = 0;
            vkCmdPushConstants(cmd, gPipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(PushConstants), &d.pc);
            vkCmdBindVertexBuffers(cmd, 0, 1, &s.vbuf, &off0);
            vkCmdBindIndexBuffer(cmd, s.ibuf, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, s.indexCount, 1, 0, 0, 0);
        }
    } else {
        vkCmdPushConstants(cmd, gPipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(PushConstants), &pc);
        if (gClusterCull && gTotalClusters > 0 && !gLevelMode) {
            // Cone-culled draw: submit only the visible clusters (each cube face
            // is 2 triangles = 6 contiguous indices). Backface clusters skipped.
            // Cube-only — disabled while the level mesh is loaded.
            for (int c = 0; c < gTotalClusters; ++c)
                if (gClusterVisible[c])
                    vkCmdDrawIndexed(cmd, 6, 1, uint32_t(c) * 6, 0, 0);
        } else {
            vkCmdDrawIndexed(cmd, gIndexCount, 1, 0, 0, 0);
        }
        // Player avatar (third person): drawn at the player transform.
        if (gThirdPerson && gLevelMode && gAvatarIndexCount > 0) {
            Matrix vp; std::memcpy(&vp._11, pc.mvp, sizeof(vp));   // level pc.mvp == viewProj
            Matrix am = gAvatarModel * vp;
            PushConstants apc = pc;
            std::memcpy(apc.mvp,   &am._11,           sizeof(apc.mvp));
            std::memcpy(apc.model, &gAvatarModel._11, sizeof(apc.model));
            vkCmdPushConstants(cmd, gPipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(PushConstants), &apc);
            VkDeviceSize ao = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &gAvatarVB, &ao);
            vkCmdBindIndexBuffer(cmd, gAvatarIB, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, gAvatarIndexCount, 1, 0, 0, 0);
        }
        // Textured props: per-surface texture binding (Godot-style), textured-lit (mode 6).
        if (gLevelMode) {
            for (const auto& prop : gProps) {
                const auto gpuProp = gGpuProfiler.begin(cmd, GpuSection::Props);
                PushConstants ppc = pc;             // mvp = viewProj, model = identity (props are world-space)
                ppc.params[0] = prop.toon ? 7.0f : 6.0f;   // cel-shaded (GIMI char) vs textured-lit
                VkDeviceSize po = 0;
                vkCmdBindVertexBuffers(cmd, 0, 1, &prop.vb, &po);
                vkCmdBindIndexBuffer(cmd, prop.ib, 0, VK_INDEX_TYPE_UINT32);
                // DIAG: RME_TRIDIV=N draws only 1/N of toon-prop triangles (geometry-bound test).
                static const uint32_t triDiv = []{ const char* e = std::getenv("RME_TRIDIV"); uint32_t n = e ? uint32_t(std::atoi(e)) : 1; return n < 1 ? 1u : n; }();
                auto lim = [&](uint32_t n){ return prop.toon ? ((n / triDiv) / 3) * 3 : n; };
                // Cel outline first: dark expanded back-face hull behind the mesh.
                static const bool noOutline = std::getenv("RME_NOOUTLINE") != nullptr;
                if (prop.toon && gOutlinePipeline && !noOutline) {
                    const auto gpuOutline = gGpuProfiler.begin(cmd, GpuSection::Outline);
                    PushConstants opc = pc; opc.lightPos[3] = 0.014f;   // outline width (world units)
                    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gOutlinePipeline);
                    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gPipelineLayout, 0, 1, &gAlbedoSet, 0, nullptr);
                    vkCmdPushConstants(cmd, gPipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                       0, sizeof(PushConstants), &opc);
                    vkCmdDrawIndexed(cmd, lim(prop.indexCount), 1, 0, 0, 0);
                    gGpuProfiler.end(cmd, gpuOutline);
                    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gPipeline);   // back to scene pipeline
                }
                const auto gpuToon = prop.toon ? gGpuProfiler.begin(cmd, GpuSection::Toon) : UINT32_MAX;
                for (const auto& surf : prop.surfaces) {
                    ppc.lightPos[3] = (surf.metallic  >= 0.0f) ? surf.metallic  : prop.metallic;   // per-surface material
                    ppc.eyePos[3]   = (surf.roughness >= 0.0f) ? surf.roughness : prop.roughness;
                    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gPipelineLayout, 0, 1, &surf.set, 0, nullptr);
                    vkCmdPushConstants(cmd, gPipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                       0, sizeof(PushConstants), &ppc);
                    vkCmdDrawIndexed(cmd, lim(surf.indexCount), 1, surf.firstIndex, 0, 0);
                }
                gGpuProfiler.end(cmd, gpuToon);
                gGpuProfiler.end(cmd, gpuProp);
            }
            // Skinning demo: procedurally-rigged mesh driven by per-frame joint matrices.
            if (gSkinReady && gSkinIndexCount > 0) {
                const auto gpuSkin = gGpuProfiler.begin(cmd, GpuSection::Skin);
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gSkinPipeline);
                VkDescriptorSet skinSets[2] = { gJointSet[f], gSkinTexSet };   // set0=joints, set1=texture
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gSkinLayout, 0, 2, skinSets, 0, nullptr);
                vkCmdPushConstants(cmd, gSkinLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, 64, pc.mvp);  // level mvp == viewProj
                VkDeviceSize so = 0;
                vkCmdBindVertexBuffers(cmd, 0, 1, &gSkinVB, &so);
                vkCmdBindIndexBuffer(cmd, gSkinIB, 0, VK_INDEX_TYPE_UINT32);
                vkCmdDrawIndexed(cmd, gSkinIndexCount, 1, 0, 0, 0);
                gGpuProfiler.end(cmd, gpuSkin);
            }
        }
    }

    }  // end raster (non-mesh-shader) path
    gGpuProfiler.end(cmd, gpuGeometry);
    vkCmdEndRenderPass(cmd);   // end scene pass
    gGpuProfiler.end(cmd, gpuScene);

}
void recordBloomStage(VkCommandBuffer cmd,unsigned stage) {
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass=gBloomPass;begin.framebuffer=gBloomFB[stage==1?1:0];begin.renderArea.extent=gBloomExtent;
    vkCmdBeginRenderPass(cmd,&begin,VK_SUBPASS_CONTENTS_INLINE);
    VkViewport viewport{0,0,float(gBloomExtent.width),float(gBloomExtent.height),0,1};VkRect2D scissor{{0,0},gBloomExtent};
    vkCmdSetViewport(cmd,0,1,&viewport);vkCmdSetScissor(cmd,0,1,&scissor);
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,stage==0?gBrightPipe:gBlurPipe);
    VkDescriptorSet set=stage==0?gBrightSet:gBlurSet[stage-1];
    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,gPostLayout,0,1,&set,0,nullptr);
    if(stage!=0) {PostPush push{};push.params[stage==1?0:1]=1.0f/float(stage==1?gBloomExtent.width:gBloomExtent.height);
        vkCmdPushConstants(cmd,gPostLayout,VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(push),&push);}
    vkCmdDraw(cmd,3,1,0,0);vkCmdEndRenderPass(cmd);
}
void recordComposite(VkCommandBuffer cmd,uint32_t imageIndex,int f) {
    const auto gpuComposite = gGpuProfiler.begin(cmd, GpuSection::Composite);
    VkViewport vpt{0,0,float(gSwapExtent.width),float(gSwapExtent.height),0,1};
    VkRect2D scissor{{0,0},gSwapExtent};
    // --- Composite pass: tonemap (scene + bloom) -> swapchain, then overlays ---
    VkRenderPassBeginInfo crp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    crp.renderPass = gCompositePass; crp.framebuffer = gFramebuffers[imageIndex];
    crp.renderArea.extent = gSwapExtent;
    vkCmdBeginRenderPass(cmd, &crp, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdSetViewport(cmd, 0, 1, &vpt); vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gCompositePipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gCompLayout, 0, 1, &gCompSet, 0, nullptr);
    PostPush cp{}; cp.params[0] = gBloom ? 1.1f : 0.0f;
    cp.params[1]=gAoEnabled?0.75f:0.0f;cp.params[2]=float(gAoDebug);   // bloom strength
    vkCmdPushConstants(cmd, gCompLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PostPush), &cp);
    vkCmdDraw(cmd, 3, 1, 0, 0);

    // MVDG dilution overlay (bottom-left widget) — post-bloom, crisp.
    if (gShowMvdg || gPageMode) {
        HudPush hp{};
        hp.ndcMin[0] = -0.97f; hp.ndcMin[1] = 0.24f;
        hp.ndcMax[0] = -0.46f; hp.ndcMax[1] = 0.86f;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gHudPipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gHudPipeLayout, 0, 1, &gMvdg[f].descriptor, 0, nullptr);
        vkCmdPushConstants(cmd, gHudPipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(HudPush), &hp);
        vkCmdDraw(cmd, 6, 1, 0, 0);
    }
    // 2D HUD overlay (top-left panel).
    {
        const float marginX = 12.0f, marginY = 12.0f;
        float W = float(gSwapExtent.width), H = float(gSwapExtent.height);
        HudPush hp{};
        hp.ndcMin[0] = 2.0f * (marginX) / W - 1.0f;
        hp.ndcMin[1] = 2.0f * (marginY) / H - 1.0f;
        hp.ndcMax[0] = 2.0f * (marginX + kHudW) / W - 1.0f;
        hp.ndcMax[1] = 2.0f * (marginY + kHudH) / H - 1.0f;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gHudPipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gHudPipeLayout, 0, 1, &gHud[f].descriptor, 0, nullptr);
        vkCmdPushConstants(cmd, gHudPipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(HudPush), &hp);
        vkCmdDraw(cmd, 6, 1, 0, 0);
    }

    drawSessionUi(cmd,f);
    vkCmdEndRenderPass(cmd);
    gGpuProfiler.end(cmd, gpuComposite);
}
using State=rme::rhi::ResourceState;
struct FrameContext {VkCommandBuffer command{};PushConstants constants{};uint32_t image=0;int slot=0;uint32_t aoTimer=UINT32_MAX,bloomTimer=UINT32_MAX;};
class FramePipeline {
public:
    VulkanTextureRegistry textures;
    FrameContext context;
    std::vector<std::unique_ptr<rme::FrameGraph>> programs;
    uint64_t generation=UINT64_MAX;
    void invalidate(){programs.clear();textures.clear();generation=UINT64_MAX;}
    rme::FrameGraph& program(bool shadow,bool ao,uint32_t image) {
        if(generation!=gRenderTargetGeneration){invalidate();generation=gRenderTargetGeneration;}
        size_t index=size_t(image)*4+(shadow?2:0)+(ao?1:0);
        if(programs.size()<=index)programs.resize(index+1);
        if(programs[index])return *programs[index];
        auto graph=std::make_unique<rme::FrameGraph>();auto& g=*graph;
        auto import=[&](const char* name,VkImage native,VkImageAspectFlags aspect,State initial,bool initialized=false,bool acquired=false){
            return g.importTexture(name,textures.import(native,aspect,initial,name,acquired),initialized);
        };
        auto shadowDepth=import("shadow-depth",gShadowImage,VK_IMAGE_ASPECT_DEPTH_BIT,State::ShaderRead,true);
        auto msaa=import("scene-msaa",gMsaaImage,VK_IMAGE_ASPECT_COLOR_BIT,State::Undefined);
        auto depth=import("scene-depth",gDepthImage,VK_IMAGE_ASPECT_DEPTH_BIT,State::Undefined);
        auto scene=import("scene-hdr",gSceneImg,VK_IMAGE_ASPECT_COLOR_BIT,State::Undefined);
        auto bloom0=import("bloom-ping",gBloomImg[0],VK_IMAGE_ASPECT_COLOR_BIT,State::Undefined);
        auto bloom1=import("bloom-pong",gBloomImg[1],VK_IMAGE_ASPECT_COLOR_BIT,State::Undefined);
        std::array<rme::FrameGraph::Resource,4> aoTargets{};
        const char* aoNames[]={"view-position","ao-raw","ao-horizontal","ao-filtered"};
        for(unsigned i=0;i<4;++i)aoTargets[i]=import(aoNames[i],aoTarget(i).image,VK_IMAGE_ASPECT_COLOR_BIT,State::ShaderRead,true);
        auto swap=import("swapchain",gSwapImages[image],VK_IMAGE_ASPECT_COLOR_BIT,State::Undefined,false,true);
        using Graph=rme::FrameGraph;
        if(shadow)g.addPass("Shadow",{Graph::write(shadowDepth,State::DepthWrite)},[this](auto&){recordShadow(context.command,context.constants);});
        g.addPass("Scene",{Graph::read(shadowDepth),Graph::write(msaa),Graph::write(depth,State::DepthWrite),Graph::write(scene)},
            [this](auto&){recordScene(context.command,context.constants,context.slot);});
        if(ao) {
            g.addPass("AO depth reconstruction",{Graph::read(depth,State::DepthRead),Graph::write(aoTargets[0])},[this](auto&){
                context.aoTimer=gGpuProfiler.begin(context.command,GpuSection::AO);recordAoStage(context.command,0);});
            for(unsigned i=1;i<4;++i)g.addPass(i==1?"AO evaluate":i==2?"AO bilateral H":"AO bilateral V",
                {Graph::read(aoTargets[i-1]),Graph::write(aoTargets[i])},[this,i](auto&){
                    recordAoStage(context.command,i);if(i==3)gGpuProfiler.end(context.command,context.aoTimer);});
        }
        g.addPass("Bloom bright",{Graph::read(scene),Graph::write(bloom0)},[this](auto&){
            context.bloomTimer=gGpuProfiler.begin(context.command,GpuSection::Bloom);recordBloomStage(context.command,0);});
        g.addPass("Bloom horizontal",{Graph::read(bloom0),Graph::write(bloom1)},[this](auto&){recordBloomStage(context.command,1);});
        g.addPass("Bloom vertical",{Graph::read(bloom1),Graph::write(bloom0)},[this](auto&){
            recordBloomStage(context.command,2);gGpuProfiler.end(context.command,context.bloomTimer);});
        g.addPass("Composite and UI",{Graph::read(scene),Graph::read(bloom0),Graph::read(aoTargets[0]),Graph::read(aoTargets[3]),Graph::write(swap)},
            [this](auto&){recordComposite(context.command,context.image,context.slot);});
        g.exportTexture(swap,State::Present);
        std::string error;if(!g.compile(error))throw std::runtime_error(error);
        std::printf("[framegraph] compiled %zu passes, image %u, shadow=%d ao=%d\n",g.passOrder().size(),image,int(shadow),int(ao));
        if(const char* path=std::getenv("RME_FRAMEGRAPH_DUMP")){std::ofstream file(std::filesystem::u8path(path));file<<g.dot();}
        programs[index]=std::move(graph);return *programs[index];
    }
};
FramePipeline pipeline;
}
void invalidateFrameGraph(){pipeline.invalidate();}
void recordCube(VkCommandBuffer cmd,uint32_t imageIndex,const PushConstants& pc,int f) {
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};VK_CHECK(vkBeginCommandBuffer(cmd,&begin));
    gGpuProfiler.beginFrame(cmd,uint32_t(f));auto timer=gGpuProfiler.begin(cmd,GpuSection::Frame);
    pipeline.context={cmd,pc,imageIndex,f};
    VulkanCommandList commands(cmd,pipeline.textures);
    pipeline.program(gShadows&&gLevelMode,gAoEnabled||gAoDebug!=0,imageIndex).execute(commands);
    gGpuProfiler.end(cmd,timer);VK_CHECK(vkEndCommandBuffer(cmd));
}
} // namespace rmevk
