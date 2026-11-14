#include "vk_engine.hpp"
#include "renderer_ao.hpp"
namespace rmevk {
namespace {
struct Target { VkImage image=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;VkImageView view=VK_NULL_HANDLE;VkFramebuffer framebuffer=VK_NULL_HANDLE;VkExtent2D extent{}; };
std::array<Target,4> targets; // full-res position/depth, half-res raw, H blur, V blur
VkDescriptorSetLayout setLayout=VK_NULL_HANDLE;
VkPipelineLayout layout=VK_NULL_HANDLE;
VkDescriptorPool pool=VK_NULL_HANDLE;
std::array<VkDescriptorSet,4> sets{};
VkSampler nearest=VK_NULL_HANDLE;
VkPipeline depthPipe=VK_NULL_HANDLE,aoPipe=VK_NULL_HANDLE,blurPipe=VK_NULL_HANDLE;
VkRenderPass positionPass=VK_NULL_HANDLE;
struct AoPush { float invProjection[16]{};float params[4]{}; } push;
void draw(VkCommandBuffer cmd,uint32_t target,VkPipeline pipeline,VkDescriptorSet set,const AoPush& constants) {
    auto& t=targets[target];
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass=target==0?positionPass:gBloomPass;begin.framebuffer=t.framebuffer;begin.renderArea.extent=t.extent;
    vkCmdBeginRenderPass(cmd,&begin,VK_SUBPASS_CONTENTS_INLINE);
    VkViewport viewport{0,0,float(t.extent.width),float(t.extent.height),0,1};VkRect2D scissor{{0,0},t.extent};
    vkCmdSetViewport(cmd,0,1,&viewport);vkCmdSetScissor(cmd,0,1,&scissor);
    vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
    vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,layout,0,1,&set,0,nullptr);
    vkCmdPushConstants(cmd,layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(constants),&constants);
    vkCmdDraw(cmd,3,1,0,0);vkCmdEndRenderPass(cmd);
}
}
AoTargetInfo aoTarget(unsigned stage) {const auto& target=targets.at(stage);return {target.image,target.view,target.extent};}
VkImageView aoView() { return targets[3].view; }
VkImageView aoPositionView() { return targets[0].view; }
void updateAoCamera(const rme::Camera& camera) {
    Matrix inverse=Matrix::CreatePerspectiveFieldOfView(camera.fovY(),camera.aspect(),camera.zNear(),camera.zFar()).Invert();
    std::memcpy(push.invProjection,&inverse._11,64);
    push.params[0]=0.65f;
    push.params[1]=float(gSwapExtent.height)/(2.0f*std::tan(camera.fovY()*0.5f));
}
void createAoTargets() {
    for(size_t i=0;i<targets.size();++i) {
        auto& t=targets[i];t.extent=i==0?gSwapExtent:gBloomExtent;
        createImage2D(t.extent.width,t.extent.height,i==0?VK_FORMAT_R32G32B32A32_SFLOAT:kHdrFormat,VK_SAMPLE_COUNT_1_BIT,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT,t.image,t.memory,t.view);
        VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};fb.renderPass=i==0?positionPass:gBloomPass;
        fb.attachmentCount=1;fb.pAttachments=&t.view;fb.width=t.extent.width;fb.height=t.extent.height;fb.layers=1;
        VK_CHECK(vkCreateFramebuffer(gDevice,&fb,nullptr,&t.framebuffer));
    }
    // Define fallback contents/layouts even when AO is disabled before frame 1.
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};ai.commandPool=gCmdPool;
    ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ai.commandBufferCount=1;
    VkCommandBuffer cmd;VK_CHECK(vkAllocateCommandBuffers(gDevice,&ai,&cmd));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(cmd,&begin));
    for(size_t i=0;i<targets.size();++i) {
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};barrier.image=targets[i].image;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        barrier.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
        VkClearColorValue clear{};if(i!=0)clear.float32[0]=1;
        vkCmdClearColorImage(cmd,targets[i].image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&clear,1,&barrier.subresourceRange);
        barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
    }
    VK_CHECK(vkEndCommandBuffer(cmd));VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
    VK_CHECK(vkQueueSubmit(gQueue,1,&submit,VK_NULL_HANDLE));VK_CHECK(vkQueueWaitIdle(gQueue));vkFreeCommandBuffers(gDevice,gCmdPool,1,&cmd);
}
void writeAoDescriptors() {
    for(uint32_t i=0;i<4;++i) {
        VkImageView view=i==0?gDepthView:targets[i-1].view;
        VkDescriptorImageInfo image{nearest,view,i==0?VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};write.dstSet=sets[i];write.dstBinding=0;
        write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&image;
        vkUpdateDescriptorSets(gDevice,1,&write,0,nullptr);
    }
}
void createAoResources() {
    if(const char* value=std::getenv("RME_AO")) gAoEnabled=std::strcmp(value,"0")!=0;
    if(const char* value=std::getenv("RME_AO_DEBUG")) gAoDebug=std::clamp(std::atoi(value),0,3);
    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};sampler.magFilter=sampler.minFilter=VK_FILTER_NEAREST;
    sampler.addressModeU=sampler.addressModeV=sampler.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(gDevice,&sampler,nullptr,&nearest));
    VkDescriptorSetLayoutBinding binding{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
    VkDescriptorSetLayoutCreateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};si.bindingCount=1;si.pBindings=&binding;
    VK_CHECK(vkCreateDescriptorSetLayout(gDevice,&si,nullptr,&setLayout));
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,4};VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets=4;pi.poolSizeCount=1;pi.pPoolSizes=&size;VK_CHECK(vkCreateDescriptorPool(gDevice,&pi,nullptr,&pool));
    for(auto& set:sets) { VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};ai.descriptorPool=pool;
        ai.descriptorSetCount=1;ai.pSetLayouts=&setLayout;VK_CHECK(vkAllocateDescriptorSets(gDevice,&ai,&set)); }
    VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(AoPush)};
    VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};li.setLayoutCount=1;li.pSetLayouts=&setLayout;
    li.pushConstantRangeCount=1;li.pPushConstantRanges=&range;VK_CHECK(vkCreatePipelineLayout(gDevice,&li,nullptr,&layout));
    // 32-bit view positions prevent half-float quantization from perturbing
    // reconstructed normals on flat distant walls.
    VkAttachmentDescription attachment{};attachment.format=VK_FORMAT_R32G32B32A32_SFLOAT;
    attachment.samples=VK_SAMPLE_COUNT_1_BIT;attachment.loadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.storeOp=VK_ATTACHMENT_STORE_OP_STORE;attachment.initialLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    attachment.finalLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkAttachmentReference reference{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount=1;subpass.pColorAttachments=&reference;
    VkRenderPassCreateInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};pass.attachmentCount=1;pass.pAttachments=&attachment;
    pass.subpassCount=1;pass.pSubpasses=&subpass;pass.dependencyCount=0;pass.pDependencies=nullptr; // FrameGraph/RHI barriers
    VK_CHECK(vkCreateRenderPass(gDevice,&pass,nullptr,&positionPass));
    depthPipe=makeFullscreenPipeline(gSamples==VK_SAMPLE_COUNT_1_BIT?"shaders/ao_depth.frag.spv":"shaders/ao_depth_ms.frag.spv",layout,positionPass);
    aoPipe=makeFullscreenPipeline("shaders/ao.frag.spv",layout,gBloomPass);
    blurPipe=makeFullscreenPipeline("shaders/ao_blur.frag.spv",layout,gBloomPass);
    createAoTargets();writeAoDescriptors();
    std::printf("[ao] half-resolution SSAO ready (%ux%u, MSAA %u); O toggles\n",gBloomExtent.width,gBloomExtent.height,unsigned(gSamples));
}
void recordAoStage(VkCommandBuffer cmd,unsigned stage) {
    if(stage==0)draw(cmd,0,depthPipe,sets[0],push);
    else if(stage==1)draw(cmd,1,aoPipe,sets[1],push);
    else {AoPush blur=push;blur.params[2]=stage==2?1.0f:0.0f;blur.params[3]=stage==3?1.0f:0.0f;draw(cmd,stage,blurPipe,sets[stage],blur);}
}
void recordAo(VkCommandBuffer cmd) {
    if(!gAoEnabled && gAoDebug==0)return;
    for(unsigned stage=0;stage<4;++stage)recordAoStage(cmd,stage);
}
void destroyAoTargets() {
    for(auto& t:targets) {
        if(t.framebuffer)vkDestroyFramebuffer(gDevice,t.framebuffer,nullptr);
        if(t.view)vkDestroyImageView(gDevice,t.view,nullptr);
        if(t.image)vkDestroyImage(gDevice,t.image,nullptr);
        if(t.memory)vkFreeMemory(gDevice,t.memory,nullptr);
        t={};
    }
}
void destroyAoResources() {
    destroyAoTargets();
    for(VkPipeline pipeline:{depthPipe,aoPipe,blurPipe})if(pipeline)vkDestroyPipeline(gDevice,pipeline,nullptr);
    if(positionPass)vkDestroyRenderPass(gDevice,positionPass,nullptr);positionPass=VK_NULL_HANDLE;
    if(layout)vkDestroyPipelineLayout(gDevice,layout,nullptr);
    if(pool)vkDestroyDescriptorPool(gDevice,pool,nullptr);
    if(setLayout)vkDestroyDescriptorSetLayout(gDevice,setLayout,nullptr);
    if(nearest)vkDestroySampler(gDevice,nearest,nullptr);
    depthPipe=aoPipe=blurPipe=VK_NULL_HANDLE;layout=VK_NULL_HANDLE;pool=VK_NULL_HANDLE;setLayout=VK_NULL_HANDLE;nearest=VK_NULL_HANDLE;
}
} // namespace rmevk
