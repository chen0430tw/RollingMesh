#pragma once
#include <vulkan/vulkan.h>
#include <array>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>

namespace rmevk {
// Timestamp intervals may overlap; nested times cannot be added together.
enum class GpuSection { Frame, Shadow, Scene, Sky, Geometry, Props, Toon, Outline, Skin, AO, Bloom, Composite, Count };
class GpuProfiler {
    static constexpr uint32_t capacity = 128;
    static constexpr const char* names[] = {"frame", "shadow", "scene", "sky", "geometry", "props", "toon", "outline", "skin", "ao", "bloom", "composite"};
    struct Slot {
        VkQueryPool pool = VK_NULL_HANDLE;
        std::array<GpuSection, capacity> section{};
        uint32_t used = 0;
        bool pending = false;
    };
    std::array<Slot, 2> slots_{};
    std::array<double, size_t(GpuSection::Count)> sums_{};
    VkDevice device_ = VK_NULL_HANDLE;
    double periodMs_ = 0;
    uint64_t mask_ = 0, samples_ = 0, serial_ = 0;
    uint32_t current_ = 0;
    bool enabled_ = false;
    std::FILE* csv_ = nullptr;
public:
    bool init(VkPhysicalDevice physical, VkDevice device, uint32_t family) {
        const char* flag = std::getenv("RME_GPU_PROFILE");
        const char* path = std::getenv("RME_GPU_CSV");
        if ((!flag || std::strcmp(flag, "1") != 0) && (!path || !*path)) return true;
        uint32_t count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
        std::vector<VkQueueFamilyProperties> queues(count);
        vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, queues.data());
        if (family >= count || queues[family].timestampValidBits == 0) {
            std::printf("[gpu] timestamps unavailable on selected queue\n"); return true;
        }
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(physical, &props);
        periodMs_ = double(props.limits.timestampPeriod) / 1e6;
        uint32_t bits = queues[family].timestampValidBits;
        mask_ = bits == 64 ? UINT64_MAX : (uint64_t(1) << bits) - 1;
        device_ = device;
        for (auto& slot : slots_) {
            VkQueryPoolCreateInfo ci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            ci.queryType = VK_QUERY_TYPE_TIMESTAMP; ci.queryCount = capacity * 2;
            if (vkCreateQueryPool(device_, &ci, nullptr, &slot.pool) != VK_SUCCESS) { destroy(); return false; }
        }
        if (path && *path) {
            csv_ = std::fopen(path, "w");
            if (!csv_) { std::printf("[gpu] cannot open CSV %s\n", path); destroy(); return false; }
            std::fprintf(csv_, "sample");
            for (auto name : names) std::fprintf(csv_, ",%s_ms", name);
            std::fprintf(csv_, "\n");
        }
        enabled_ = true;
        std::printf("[gpu] timestamps enabled (%u bits, %.3f ns/tick); nested intervals overlap\n", bits, props.limits.timestampPeriod);
        return true;
    }
    void destroy() {
        for (auto& slot : slots_) {
            if (slot.pool) vkDestroyQueryPool(device_, slot.pool, nullptr);
            slot = {};
        }
        if (csv_) { std::fclose(csv_); csv_ = nullptr; }
        device_ = VK_NULL_HANDLE; enabled_ = false;
    }
    void collect(uint32_t f) { // Call only after the slot's submission fence completes.
        if (!enabled_ || !slots_[f].pending) return;
        auto& slot = slots_[f];
        struct Result { uint64_t value, available; };
        std::array<Result, capacity * 2> results{};
        auto status = vkGetQueryPoolResults(device_, slot.pool, 0, slot.used * 2,
            slot.used * 2 * sizeof(Result), results.data(), sizeof(Result),
            VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        slot.pending = false;
        if (status != VK_SUCCESS) { std::printf("[gpu] query read failed: %d\n", int(status)); return; }
        std::array<double, size_t(GpuSection::Count)> values{};
        for (uint32_t i = 0; i < slot.used; ++i) {
            auto a = results[i*2], b = results[i*2+1];
            if (!a.available || !b.available) return;
            values[size_t(slot.section[i])] += double((b.value-a.value) & mask_) * periodMs_;
        }
        for (size_t i = 0; i < values.size(); ++i) sums_[i] += values[i];
        ++samples_;
        if (csv_) {
            std::fprintf(csv_, "%llu", static_cast<unsigned long long>(serial_++));
            for (auto value : values) std::fprintf(csv_, ",%.6f", value);
            std::fprintf(csv_, "\n");
        }
    }
    void beginFrame(VkCommandBuffer cmd, uint32_t f) {
        if (!enabled_) return;
        current_ = f; slots_[f].used = 0;
        vkCmdResetQueryPool(cmd, slots_[f].pool, 0, capacity * 2);
    }
    uint32_t begin(VkCommandBuffer cmd, GpuSection section) {
        if (!enabled_) return UINT32_MAX;
        auto& slot = slots_[current_];
        if (slot.used == capacity) return UINT32_MAX;
        uint32_t id = slot.used++; slot.section[id] = section;
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, slot.pool, id*2);
        return id;
    }
    void end(VkCommandBuffer cmd, uint32_t id) {
        if (id != UINT32_MAX) vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, slots_[current_].pool, id*2+1);
    }
    void submitted(uint32_t f) { if (enabled_) slots_[f].pending = true; }
    void report() {
        if (!enabled_ || !samples_) return;
        std::printf("[gpu-ms avg %llu]", static_cast<unsigned long long>(samples_));
        for (size_t i=0; i<sums_.size(); ++i) std::printf(" %s=%.3f", names[i], sums_[i]/double(samples_));
        std::printf("\n"); sums_.fill(0); samples_ = 0;
        if (csv_) std::fflush(csv_);
    }
};
extern GpuProfiler gGpuProfiler;
} // namespace rmevk
