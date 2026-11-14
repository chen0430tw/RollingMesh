#pragma once
#include "rme/rhi/RenderDevice.hpp"
#include <stdexcept>
namespace rme::rhi
{
// Buffers are reused only after the fence for their last submission completes.
class UploadRing
{
    struct Slot
    {
        Buffer buffer;
        uint64_t fence = 0;
    };
    RenderDevice &device;
    std::vector<Slot> slots;
    size_t current = 0;
    uint64_t capacity, used = 0;
    bool active = false;

  public:
    struct Allocation
    {
        Buffer buffer;
        uint64_t offset, size;
    };
    UploadRing(RenderDevice &d, uint64_t bytes, uint32_t count = 3) : device(d), capacity(bytes)
    {
        if (!count || !bytes)
            throw std::invalid_argument("empty upload ring");
        for (uint32_t i = 0; i < count; ++i)
            slots.push_back({device.createBuffer(
                {bytes, BufferUsage::Vertex | BufferUsage::Index | BufferUsage::Uniform | BufferUsage::CopySource,
                 Memory::Upload, "frame upload ring"})});
    }
    ~UploadRing()
    {
        device.graphicsQueue().waitIdle();
        for (auto &s : slots)
            device.destroy(s.buffer);
    }
    UploadRing(const UploadRing &) = delete;
    UploadRing &operator=(const UploadRing &) = delete;
    void begin()
    {
        if (active)
            throw std::logic_error("upload frame already active");
        device.graphicsQueue().fence().wait(slots[current].fence);
        used = 0;
        active = true;
    }
    Allocation upload(std::span<const std::byte> bytes, uint64_t alignment = 16)
    {
        if (!active || !alignment || (alignment & (alignment - 1)))
            throw std::invalid_argument("invalid upload allocation");
        uint64_t offset = (used + alignment - 1) & ~(alignment - 1);
        if (offset > capacity || bytes.size() > capacity - offset)
            throw std::length_error("frame upload ring capacity exceeded");
        device.writeUploadBuffer(slots[current].buffer, bytes, offset);
        used = offset + bytes.size();
        return {slots[current].buffer, offset, uint64_t(bytes.size())};
    }
    void submitted(uint64_t fence)
    {
        if (!active)
            throw std::logic_error("no upload frame active");
        slots[current].fence = fence;
        active = false;
        current = (current + 1) % slots.size();
    }
};
} // namespace rme::rhi
