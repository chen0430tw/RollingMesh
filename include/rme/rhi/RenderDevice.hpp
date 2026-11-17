#pragma once
#include "rme/rhi/RHI.hpp"
#include <cstddef>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>
namespace rme::rhi
{
#define RME_RHI_HANDLE(Name)                                                                                           \
    struct Name                                                                                                        \
    {                                                                                                                  \
        uint64_t value = 0;                                                                                            \
        friend bool operator==(Name, Name) = default;                                                                  \
        explicit operator bool() const                                                                                 \
        {                                                                                                              \
            return value != 0;                                                                                         \
        }                                                                                                              \
    };
RME_RHI_HANDLE(Buffer)
RME_RHI_HANDLE(Pipeline)
RME_RHI_HANDLE(BindingGroup)
#undef RME_RHI_HANDLE
enum class Backend
{
    Vulkan,
    D3D12
};
enum class Format
{
    Unknown,
    RGBA8,
    RGBA8Srgb,
    BGRA8,
    RGBA16Float,
    RGBA32Float,
    Depth32
};
enum class Memory
{
    DeviceLocal,
    Upload,
    Readback
};
enum class BufferUsage : uint32_t
{
    None = 0,
    Vertex = 1,
    Index = 2,
    Uniform = 4,
    Storage = 8,
    CopySource = 16,
    CopyDestination = 32,
    Indirect = 64
};
enum class TextureUsage : uint32_t
{
    None = 0,
    Sampled = 1,
    Color = 2,
    Depth = 4,
    CopySource = 8,
    CopyDestination = 16,
    Present = 32
};
inline BufferUsage operator|(BufferUsage a, BufferUsage b)
{
    return BufferUsage(uint32_t(a) | uint32_t(b));
}
inline TextureUsage operator|(TextureUsage a, TextureUsage b)
{
    return TextureUsage(uint32_t(a) | uint32_t(b));
}
template <class T> bool has(T value, T bit)
{
    return (uint32_t(value) & uint32_t(bit)) != 0;
}
enum class BufferState
{
    Undefined,
    Vertex,
    Index,
    UniformRead,
    ShaderRead,
    StorageReadWrite,
    CopySource,
    CopyDestination,
    Indirect
};
enum class BindingType
{
    Texture,
    Sampler,
    UniformBuffer,
    StorageBufferRead,
    StorageBufferWrite
};
enum class Filter
{
    Nearest,
    Linear
};
enum class Address
{
    Clamp,
    Repeat
};
enum class VertexFormat
{
    Float2,
    Float3,
    Float4,
    UInt4
};
enum class Cull
{
    None,
    Back,
    Front
};
enum class IndexFormat
{
    UInt16,
    UInt32
};
struct BufferDesc
{
    uint64_t size = 0;
    BufferUsage usage = BufferUsage::None;
    Memory memory = Memory::DeviceLocal;
    std::string name;
};
struct TextureDesc
{
    uint32_t width = 1, height = 1, mips = 1, samples = 1;
    Format format = Format::RGBA8;
    TextureUsage usage = TextureUsage::Sampled;
    std::string name;
};
struct SamplerDesc
{
    Filter filter = Filter::Linear;
    Address address = Address::Repeat;
    bool mipmaps = true;
};
struct BindingLayout
{
    uint32_t slot = 0;
    BindingType type = BindingType::Texture;
    SamplerDesc sampler;
};
struct Binding
{
    uint32_t slot = 0;
    Texture texture{};
    Buffer buffer{};
    uint64_t offset = 0, size = 0;
    uint32_t stride = 4;
};
struct VertexAttribute
{
    std::string semantic;
    uint32_t semanticIndex = 0, location = 0, offset = 0;
    VertexFormat format = VertexFormat::Float3;
};
enum class BlendFactor
{
    Zero,
    One,
    SourceAlpha,
    InverseSourceAlpha,
    DestinationColor,
    InverseSourceColor,
    DestinationAlpha,
    InverseDestinationAlpha
};
struct BlendState
{
    BlendFactor sourceColor = BlendFactor::SourceAlpha, destinationColor = BlendFactor::InverseSourceAlpha;
    BlendFactor sourceAlpha = BlendFactor::One, destinationAlpha = BlendFactor::InverseSourceAlpha;
};
struct PipelineDesc
{
    std::vector<uint8_t> vertex, pixel, compute;
    std::vector<VertexAttribute> attributes;
    uint32_t stride = 0, constants = 0, samples = 1;
    std::vector<BindingLayout> bindings;
    std::vector<Format> colors;
    Format depth = Format::Unknown;
    bool depthWrite = true, depthTest = true, blend = false;
    BlendState blending;
    Cull cull = Cull::None;
    std::string name;
};
struct ColorAttachment
{
    Texture texture;
    float clear[4]{0, 0, 0, 1};
    bool clearEnabled = true;
};
struct Rendering
{
    std::vector<ColorAttachment> colors;
    Texture depth;
    float clearDepth = 1;
    bool clearDepthEnabled = true;
};
class GraphicsCommandList : public CommandList
{
  public:
    virtual void reset() = 0;
    virtual void close() = 0;
    virtual void transition(Buffer, BufferState) = 0;
    using CommandList::transition;
    virtual void beginRendering(const Rendering &) = 0;
    virtual void endRendering() = 0;
    virtual void setPipeline(Pipeline) = 0;
    virtual void setBindings(BindingGroup) = 0;
    virtual void setConstants(std::span<const std::byte>) = 0;
    virtual void setVertexBuffer(Buffer, uint32_t stride, uint64_t offset = 0) = 0;
    virtual void setIndexBuffer(Buffer, IndexFormat = IndexFormat::UInt32, uint64_t offset = 0) = 0;
    virtual void draw(uint32_t vertices, uint32_t instances = 1, uint32_t first = 0, uint32_t firstInstance = 0) = 0;
    virtual void drawIndexed(uint32_t indices, uint32_t instances = 1, uint32_t first = 0, int32_t baseVertex = 0,
                             uint32_t firstInstance = 0) = 0;
    virtual void drawIndexedIndirect(Buffer arguments, uint64_t offset = 0) = 0;
    virtual void dispatch(uint32_t x, uint32_t y = 1, uint32_t z = 1) = 0;
    virtual void copyBuffer(Buffer source, Buffer destination, uint64_t bytes, uint64_t sourceOffset = 0,
                            uint64_t destinationOffset = 0) = 0;
};
class Fence
{
  public:
    virtual ~Fence() = default;
    virtual uint64_t completedValue() const = 0;
    virtual void wait(uint64_t) = 0;
};
class Queue
{
  public:
    virtual ~Queue() = default;
    virtual uint64_t submit(GraphicsCommandList &) = 0;
    virtual Fence &fence() = 0;
    virtual void waitIdle() = 0;
};
struct Frame
{
    Texture color;
    GraphicsCommandList *commands = nullptr;
    uint32_t width = 0, height = 0;
    explicit operator bool() const
    {
        return bool(color) && commands;
    }
};
struct DrawIndexedArguments
{
    uint32_t indexCount, instanceCount, firstIndex;
    int32_t baseVertex;
    uint32_t firstInstance;
};
struct DeviceDesc
{
    void *window = nullptr;
    uint32_t width = 1280, height = 720;
    bool validation = false, vsync = true;
};
// Additional same-device presentation surface. Destroy before RenderDevice.
// Record/present it after ending the main frame; resources and queue remain shared.
class Presentation {
public:
    virtual ~Presentation() = default;
    virtual Frame beginFrame() = 0;
    virtual uint64_t endFrame(Frame&) = 0;
    virtual void resize(uint32_t,uint32_t) = 0;
    virtual Format backbufferFormat() const = 0;
};
// One graphics queue, single-threaded recording in submission order.
// Submit recorded state changes before recording dependent work; do not abandon them.
// The device must outlive all command lists it creates.
class RenderDevice
{
  public:
    virtual ~RenderDevice() = default;
    virtual std::unique_ptr<Presentation> createPresentation(const DeviceDesc&) {
        throw std::runtime_error("additional presentation surfaces are unsupported by this device");
    }
    virtual Backend backend() const = 0;
    virtual const std::string &name() const = 0;
    virtual Buffer createBuffer(const BufferDesc &, std::span<const std::byte> data = {}) = 0;
    // Initial pixels are tightly packed RGBA8 mip 0; remaining requested mips are generated on CPU.
    virtual Texture createTexture(const TextureDesc &, std::span<const std::byte> pixels = {}) = 0;
    // Updates synchronize the graphics queue; use batched upload buffers for streaming.
    virtual void writeBuffer(Buffer, std::span<const std::byte>, uint64_t offset = 0) = 0;
    // Nonblocking Upload writes reject buffers still used by a submitted GPU command.
    virtual void writeUploadBuffer(Buffer, std::span<const std::byte>, uint64_t offset = 0) = 0;
    virtual Pipeline createPipeline(const PipelineDesc &) = 0;
    virtual BindingGroup createBindings(Pipeline, std::span<const Binding>) = 0;
    virtual void destroy(Buffer) = 0;
    virtual void destroy(Texture) = 0;
    virtual void destroy(Pipeline) = 0;
    virtual void destroy(BindingGroup) = 0;
    virtual std::unique_ptr<GraphicsCommandList> createCommands() = 0;
    virtual Queue &graphicsQueue() = 0;
    virtual Frame beginFrame() = 0;
    virtual uint64_t endFrame(Frame &) = 0;
    virtual void resize(uint32_t width, uint32_t height) = 0;
    virtual Format backbufferFormat() const = 0;
    virtual std::vector<std::byte> readBuffer(Buffer, uint64_t bytes) = 0;
    virtual std::vector<uint8_t> readTexture(Texture) = 0; // single-sample RGBA8/BGRA8, returned RGBA
    virtual uint64_t validationErrors() const = 0;
};
std::unique_ptr<RenderDevice> createVulkanDevice(const DeviceDesc &);
std::unique_ptr<RenderDevice> createD3D12Device(const DeviceDesc &);
template <class T> std::span<const std::byte> bytes(const T &object)
{
    return std::as_bytes(std::span(&object, 1));
}
template <class T> std::span<const std::byte> bytes(const std::vector<T> &objects)
{
    return std::as_bytes(std::span(objects));
}
} // namespace rme::rhi
