#pragma once
#include "rme/rhi/RenderDevice.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <stdexcept>
namespace rme::rhi::detail
{
inline std::atomic<uint32_t> epoch{1};
inline uint32_t nextEpoch()
{
    uint32_t n = epoch.fetch_add(1);
    return n ? n : epoch.fetch_add(1);
}
template <class T, class H> class Pool
{
    struct Slot
    {
        uint32_t generation = 0;
        std::shared_ptr<T> object;
    };
    std::vector<Slot> slots;

  public:
    H add(std::shared_ptr<T> object)
    {
        size_t i = 0;
        while (i < slots.size() && slots[i].object)
            ++i;
        if (i == slots.size())
            slots.push_back({});
        slots[i] = {nextEpoch(), std::move(object)};
        return {uint64_t(slots[i].generation) << 32 | uint64_t(i + 1)};
    }
    std::shared_ptr<T> get(H handle) const
    {
        uint32_t i = uint32_t(handle.value) - 1, g = uint32_t(handle.value >> 32);
        if (i >= slots.size() || !slots[i].object || slots[i].generation != g)
            throw std::invalid_argument("stale, foreign or invalid RHI handle");
        return slots[i].object;
    }
    void erase(H h)
    {
        get(h);
        slots[uint32_t(h.value) - 1].object.reset();
    }
    void clear()
    {
        slots.clear();
    }
};
struct Mip
{
    uint32_t width, height;
    std::vector<std::byte> data;
};
inline std::vector<Mip> mips(const TextureDesc &desc, std::span<const std::byte> pixels)
{
    if (pixels.empty())
        return {};
    if (desc.samples != 1 ||
        (desc.format != Format::RGBA8 && desc.format != Format::RGBA8Srgb && desc.format != Format::BGRA8) ||
        pixels.size() != uint64_t(desc.width) * desc.height * 4)
        throw std::invalid_argument("texture upload requires exactly RGBA8 mip-0 pixels");
    std::vector<Mip> result;
    result.push_back({desc.width, desc.height, {pixels.begin(), pixels.end()}});
    if (desc.format == Format::BGRA8)
        for (size_t i = 0; i < result[0].data.size(); i += 4)
            std::swap(result[0].data[i], result[0].data[i + 2]);
    float decode[256];
    for (unsigned i = 0; i < 256; ++i)
    {
        float v = i / 255.0f;
        decode[i] = v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f);
    }
    for (uint32_t level = 1; level < desc.mips; ++level)
    {
        const auto &src = result.back();
        Mip dst{std::max(1u, src.width / 2), std::max(1u, src.height / 2), {}};
        dst.data.resize(size_t(dst.width) * dst.height * 4);
        for (uint32_t y = 0; y < dst.height; ++y)
            for (uint32_t x = 0; x < dst.width; ++x)
                for (unsigned c = 0; c < 4; ++c)
                {
                    float sum = 0;
                    for (unsigned dy = 0; dy < 2; ++dy)
                        for (unsigned dx = 0; dx < 2; ++dx)
                        {
                            unsigned v = std::to_integer<unsigned>(
                                src.data[(size_t(std::min(y * 2 + dy, src.height - 1)) * src.width +
                                          std::min(x * 2 + dx, src.width - 1)) *
                                             4 +
                                         c]);
                            sum += desc.format == Format::RGBA8Srgb && c < 3 ? decode[v] : v / 255.0f;
                        }
                    float v = sum * .25f;
                    if (desc.format == Format::RGBA8Srgb && c < 3)
                        v = v <= .0031308f ? v * 12.92f : 1.055f * std::pow(v, 1 / 2.4f) - .055f;
                    dst.data[(size_t(y) * dst.width + x) * 4 + c] = std::byte(std::clamp(int(v * 255 + .5f), 0, 255));
                }
        result.push_back(std::move(dst));
    }
    return result;
}
inline void validate(const BufferDesc &d, std::span<const std::byte> data)
{
    if (!d.size || data.size() > d.size || d.usage == BufferUsage::None)
        throw std::invalid_argument("invalid RHI buffer description/data");
}
inline void validate(const TextureDesc &d)
{
    if (!d.width || !d.height || !d.mips || !d.samples || d.format == Format::Unknown || d.usage == TextureUsage::None)
        throw std::invalid_argument("invalid RHI texture description");
    uint32_t n = 1;
    for (uint32_t s = std::max(d.width, d.height); s > 1; s /= 2)
        ++n;
    if ((d.samples != 1 && d.samples != 2 && d.samples != 4 && d.samples != 8) || d.mips > n ||
        (d.samples != 1 && d.mips != 1))
        throw std::invalid_argument("invalid RHI mip/sample count");
}
inline uint32_t sizeOf(VertexFormat f)
{
    return f == VertexFormat::Float2 ? 8 : f == VertexFormat::Float3 ? 12 : 16;
}
inline void validate(const PipelineDesc &d)
{
    if (d.constants % 4 || d.constants > 240 || d.colors.size() > 4 || !d.samples)
        throw std::invalid_argument("invalid RHI pipeline constants/attachments");
    if (d.compute.empty() && d.vertex.empty())
        throw std::invalid_argument("pipeline has no shader");
    if (!d.compute.empty() &&
        (!d.vertex.empty() || !d.pixel.empty() || !d.colors.empty() || d.depth != Format::Unknown))
        throw std::invalid_argument("compute pipeline cannot contain graphics state");
    for (size_t i = 0; i < d.bindings.size(); ++i)
    {
        if (d.bindings[i].slot == 0 && d.bindings[i].type == BindingType::UniformBuffer && d.constants)
            throw std::invalid_argument("b0 reserved for root constants");
        for (size_t j = 0; j < i; ++j)
            if (d.bindings[i].slot == d.bindings[j].slot)
                throw std::invalid_argument("duplicate pipeline binding");
    }
    for (const auto &a : d.attributes)
        if (!d.stride || a.offset + sizeOf(a.format) > d.stride)
            throw std::invalid_argument("vertex attribute exceeds stride");
}
inline void bounds(uint64_t total, uint64_t offset, uint64_t size)
{
    if (offset > total || size > total - offset)
        throw std::out_of_range("RHI buffer range exceeds allocation");
}
} // namespace rme::rhi::detail
