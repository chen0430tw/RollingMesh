#pragma once
#include "rme/math/Camera.hpp"
#include <vulkan/vulkan.h>
namespace rmevk {
inline bool gAoEnabled=true;
inline int gAoDebug=0; // 1 AO, 2 reconstructed normal, 3 linear depth
void createAoResources();
void createAoTargets();
void writeAoDescriptors();
void destroyAoTargets();
void destroyAoResources();
void updateAoCamera(const rme::Camera& camera);
void recordAo(VkCommandBuffer cmd);
void recordAoStage(VkCommandBuffer cmd,unsigned stage);
struct AoTargetInfo {VkImage image;VkImageView view;VkExtent2D extent;};
AoTargetInfo aoTarget(unsigned stage);
VkImageView aoView();
VkImageView aoPositionView();
} // namespace rmevk
