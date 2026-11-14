#pragma once
#include "rme/rhi/RHI.hpp"
#include <vulkan/vulkan.h>
#include <vector>
#include <string>
#include <unordered_map>
namespace rmevk {
// Borrowed single-mip, single-layer frame-target registry; allocation/lifetime stays with existing
// renderer owners. clear() invalidates all old generation-tagged handles.
class VulkanTextureRegistry {
public:
    rme::rhi::Texture import(VkImage image,VkImageAspectFlags aspect,rme::rhi::ResourceState initial,std::string name,bool acquired=false);
    void clear();
private:
    friend class VulkanCommandList;
    struct Entry {VkImage image;VkImageAspectFlags aspect;rme::rhi::ResourceState state;std::string name;bool acquired;};
    Entry& get(rme::rhi::Texture handle);
    uint32_t generation_=1;
    std::vector<Entry> entries_;
    std::unordered_map<uint64_t,uint32_t> byImage_;
};
class VulkanCommandList final:public rme::rhi::CommandList {
public:
    VulkanCommandList(VkCommandBuffer command,VulkanTextureRegistry& textures);
    void transition(rme::rhi::Texture texture,rme::rhi::ResourceState state)override;
    void beginPass(std::string_view name)override;
    void endPass()override;
    uint32_t barriers()const{return barriers_;}
private:
    VkCommandBuffer command_;
    VulkanTextureRegistry& textures_;
    uint32_t barriers_=0;
    bool labelOpen_=false;
    PFN_vkCmdBeginDebugUtilsLabelEXT beginLabel_=nullptr;
    PFN_vkCmdEndDebugUtilsLabelEXT endLabel_=nullptr;
};
}
