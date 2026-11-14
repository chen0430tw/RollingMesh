#include "vk_engine.hpp"
namespace rmevk {
// Static geometry lives in device-local memory. The host-visible path remains
// available for controlled A/B tests; dynamic UBOs continue to use host memory.
void createDeviceBuffer(VkDeviceSize bytes,VkBufferUsageFlags usage,VkBuffer& buffer,
                        VkDeviceMemory& memory,const void* source) {
    if(const char* env=std::getenv("RME_HOST_GEOMETRY");env && std::strcmp(env,"1")==0) {
        createHostBuffer(bytes,usage,buffer,memory,source);return;
    }
    VkBuffer staging;VkDeviceMemory stagingMemory;
    createHostBuffer(bytes,VK_BUFFER_USAGE_TRANSFER_SRC_BIT,staging,stagingMemory,source);
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size=bytes;info.usage=usage|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    info.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
    VK_CHECK(vkCreateBuffer(gDevice,&info,nullptr,&buffer));
    VkMemoryRequirements req{};vkGetBufferMemoryRequirements(gDevice,buffer,&req);
    VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    alloc.allocationSize=req.size;alloc.memoryTypeIndex=findMemoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK_CHECK(vkAllocateMemory(gDevice,&alloc,nullptr,&memory));
    VK_CHECK(vkBindBufferMemory(gDevice,buffer,memory,0));
    static bool logged=false;
    if(!logged) {
        VkPhysicalDeviceMemoryProperties properties{};vkGetPhysicalDeviceMemoryProperties(gPhys,&properties);
        std::printf("[geometry] DEVICE_LOCAL type=%u flags=0x%x heap=%u\n",alloc.memoryTypeIndex,
            properties.memoryTypes[alloc.memoryTypeIndex].propertyFlags,properties.memoryTypes[alloc.memoryTypeIndex].heapIndex);
        logged=true;
    }
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool=gCmdPool;ai.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;ai.commandBufferCount=1;
    VkCommandBuffer cmd;VK_CHECK(vkAllocateCommandBuffers(gDevice,&ai,&cmd));
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(cmd,&begin));
    VkBufferCopy copy{0,0,bytes};vkCmdCopyBuffer(cmd,staging,buffer,1,&copy);
    VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT;
    barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    barrier.buffer=buffer;barrier.size=VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,1,&barrier,0,nullptr);
    VK_CHECK(vkEndCommandBuffer(cmd));
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
    VK_CHECK(vkQueueSubmit(gQueue,1,&submit,VK_NULL_HANDLE));
    VK_CHECK(vkQueueWaitIdle(gQueue)); // initialization only; never called in the frame loop
    vkFreeCommandBuffers(gDevice,gCmdPool,1,&cmd);
    vkDestroyBuffer(gDevice,staging,nullptr);vkFreeMemory(gDevice,stagingMemory,nullptr);
}
} // namespace rmevk
