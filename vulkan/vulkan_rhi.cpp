#include "vk_engine.hpp"
#include "vulkan_rhi.hpp"
#include <stdexcept>
namespace rmevk {
using State=rme::rhi::ResourceState;
namespace {
struct Mapping {VkImageLayout layout;VkPipelineStageFlags stage;VkAccessFlags access;};
Mapping map(State state) {
    switch(state) {
    case State::Undefined:return {VK_IMAGE_LAYOUT_UNDEFINED,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,0};
    case State::ShaderRead:return {VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,VK_ACCESS_SHADER_READ_BIT};
    case State::DepthRead:return {VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT};
    case State::ColorWrite:return {VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_COLOR_ATTACHMENT_READ_BIT};
    case State::DepthWrite:return {VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT};
    case State::CopySource:return {VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_READ_BIT};
    case State::CopyDestination:return {VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_ACCESS_TRANSFER_WRITE_BIT};
    case State::Present:return {VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,0};
    case State::StorageReadWrite:return {VK_IMAGE_LAYOUT_GENERAL,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT};
    }throw std::logic_error("invalid RHI resource state");
}
}
rme::rhi::Texture VulkanTextureRegistry::import(VkImage image,VkImageAspectFlags aspect,State initial,std::string name,bool acquired) {
    if(!image)throw std::invalid_argument("cannot import null Vulkan image");
    uint64_t key=uint64_t(reinterpret_cast<uintptr_t>(image));
    auto found=byImage_.find(key);uint32_t index;
    if(found!=byImage_.end()) {
        index=found->second;if(entries_[index].aspect!=aspect)throw std::logic_error("inconsistent image aspects");
    } else {index=uint32_t(entries_.size());entries_.push_back({image,aspect,initial,std::move(name),acquired});byImage_[key]=index;}
    return {uint64_t(generation_)<<32|uint64_t(index+1)};
}
void VulkanTextureRegistry::clear(){entries_.clear();byImage_.clear();++generation_;if(!generation_)++generation_;}
VulkanTextureRegistry::Entry& VulkanTextureRegistry::get(rme::rhi::Texture handle) {
    uint32_t generation=uint32_t(handle.value>>32),index=uint32_t(handle.value)-1;
    if(generation!=generation_||index>=entries_.size())throw std::invalid_argument("stale or invalid RHI texture handle");
    return entries_[index];
}
void VulkanCommandList::transition(rme::rhi::Texture handle,State state) {
    auto& texture=textures_.get(handle);
    if(state==State::Undefined)throw std::invalid_argument("cannot transition into undefined state");
    bool depth=(texture.aspect&VK_IMAGE_ASPECT_DEPTH_BIT)!=0;
    if((state==State::ColorWrite&&depth)||((state==State::DepthWrite||state==State::DepthRead)&&!depth))throw std::invalid_argument("RHI image aspect/state mismatch");
    if(texture.state==state&&!rme::rhi::isWrite(state))return;
    auto before=map(texture.state),after=map(state);
    // An acquired swapchain image's first transition must chain from the submit
    // semaphore wait stage, including when the old contents are discarded.
    if(texture.acquired&&(texture.state==State::Undefined||texture.state==State::Present))
        before.stage=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.oldLayout=before.layout;barrier.newLayout=after.layout;barrier.srcAccessMask=before.access;barrier.dstAccessMask=after.access;
    barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    barrier.image=texture.image;barrier.subresourceRange={texture.aspect,0,1,0,1};
    vkCmdPipelineBarrier(command_,before.stage,after.stage,0,0,nullptr,0,nullptr,1,&barrier);
    texture.state=state;++barriers_;
}
VulkanCommandList::VulkanCommandList(VkCommandBuffer command,VulkanTextureRegistry& textures):command_(command),textures_(textures) {
    static auto begin=gDebugMarkersEnabled?reinterpret_cast<PFN_vkCmdBeginDebugUtilsLabelEXT>(vkGetDeviceProcAddr(gDevice,"vkCmdBeginDebugUtilsLabelEXT")):nullptr;
    static auto end=gDebugMarkersEnabled?reinterpret_cast<PFN_vkCmdEndDebugUtilsLabelEXT>(vkGetDeviceProcAddr(gDevice,"vkCmdEndDebugUtilsLabelEXT")):nullptr;
    beginLabel_=begin;endLabel_=end;
}
void VulkanCommandList::beginPass(std::string_view name) {
    if(!gDebugMarkersEnabled)return;
    auto begin=beginLabel_;
    if(begin) {std::string text(name);VkDebugUtilsLabelEXT info{VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT};info.pLabelName=text.c_str();info.color[0]=.2f;info.color[1]=.6f;info.color[2]=.9f;info.color[3]=1;begin(command_,&info);labelOpen_=true;}
}
void VulkanCommandList::endPass() {
    if(!labelOpen_)return;
    auto end=endLabel_;
    if(end)end(command_);labelOpen_=false;
}
}
