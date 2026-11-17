#define NOMINMAX
#include "ResourcePool.hpp"
#include <array>
#include <cstdio>
#include <cstring>
#include <d3d12.h>
#include <deque>
#include <dxgi1_6.h>
#include <source_location>
#include <windows.h>
#include <wrl/client.h>
namespace rme::rhi
{
namespace
{
using Microsoft::WRL::ComPtr;
void ck(HRESULT h, std::source_location loc = std::source_location::current())
{
    if (FAILED(h))
        throw std::runtime_error("D3D12 HRESULT " + std::to_string(uint32_t(h)) + " at line " +
                                 std::to_string(loc.line()));
}
DXGI_FORMAT fmt(Format f)
{
    switch (f)
    {
    case Format::RGBA8:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case Format::RGBA8Srgb:
        return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    case Format::BGRA8:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case Format::RGBA16Float:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    case Format::RGBA32Float:
        return DXGI_FORMAT_R32G32B32A32_FLOAT;
    case Format::Depth32:
        return DXGI_FORMAT_D32_FLOAT;
    default:
        return DXGI_FORMAT_UNKNOWN;
    }
}
D3D12_RESOURCE_STATES state(ResourceState s)
{
    switch (s)
    {
    case ResourceState::ShaderRead:
        return D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    case ResourceState::DepthRead:
        return D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE |
               D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    case ResourceState::ColorWrite:
        return D3D12_RESOURCE_STATE_RENDER_TARGET;
    case ResourceState::DepthWrite:
        return D3D12_RESOURCE_STATE_DEPTH_WRITE;
    case ResourceState::CopySource:
        return D3D12_RESOURCE_STATE_COPY_SOURCE;
    case ResourceState::CopyDestination:
        return D3D12_RESOURCE_STATE_COPY_DEST;
    case ResourceState::StorageReadWrite:
        return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    default:
        return D3D12_RESOURCE_STATE_COMMON;
    }
}
D3D12_RESOURCE_STATES state(BufferState s)
{
    switch (s)
    {
    case BufferState::Vertex:
    case BufferState::UniformRead:
        return D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
    case BufferState::Index:
        return D3D12_RESOURCE_STATE_INDEX_BUFFER;
    case BufferState::ShaderRead:
        return D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    case BufferState::StorageReadWrite:
        return D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    case BufferState::CopySource:
        return D3D12_RESOURCE_STATE_COPY_SOURCE;
    case BufferState::CopyDestination:
        return D3D12_RESOURCE_STATE_COPY_DEST;
    case BufferState::Indirect:
        return D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT;
    default:
        return D3D12_RESOURCE_STATE_COMMON;
    }
}
D3D12_BLEND blendFactor(BlendFactor f)
{
    switch (f)
    {
    case BlendFactor::Zero:
        return D3D12_BLEND_ZERO;
    case BlendFactor::One:
        return D3D12_BLEND_ONE;
    case BlendFactor::SourceAlpha:
        return D3D12_BLEND_SRC_ALPHA;
    case BlendFactor::InverseSourceAlpha:
        return D3D12_BLEND_INV_SRC_ALPHA;
    case BlendFactor::DestinationColor:
        return D3D12_BLEND_DEST_COLOR;
    case BlendFactor::InverseSourceColor:
        return D3D12_BLEND_INV_SRC_COLOR;
    case BlendFactor::DestinationAlpha:
        return D3D12_BLEND_DEST_ALPHA;
    case BlendFactor::InverseDestinationAlpha:
        return D3D12_BLEND_INV_DEST_ALPHA;
    }
    throw std::invalid_argument("invalid blend factor");
}
struct B
{
    ComPtr<ID3D12Resource> r;
    BufferDesc d;
    uint64_t lastUse = 0;
    D3D12_RESOURCE_STATES s = D3D12_RESOURCE_STATE_COMMON;
};
struct T
{
    ComPtr<ID3D12Resource> r;
    ComPtr<ID3D12DescriptorHeap> attachment;
    TextureDesc d;
    D3D12_RESOURCE_STATES s = D3D12_RESOURCE_STATE_COMMON;
    bool swap = false;
};
struct P
{
    ComPtr<ID3D12PipelineState> r;
    ComPtr<ID3D12RootSignature> root;
    PipelineDesc d;
    uint32_t table = UINT_MAX, constants = UINT_MAX;
    bool compute = false;
};
struct G
{
    ComPtr<ID3D12DescriptorHeap> heap;
    std::shared_ptr<P> p;
    std::vector<std::shared_ptr<void>> refs;
    std::vector<std::shared_ptr<B>> bufferRefs;
};
struct Storage
{
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12GraphicsCommandList> list;
    uint64_t ticket = 0;
    bool closed = true, submitted = false;
    std::vector<std::shared_ptr<void>> refs;
    std::vector<std::shared_ptr<B>> bufferRefs;
};
class Device;
class Commands final : public GraphicsCommandList
{
  public:
    Device &d;
    std::shared_ptr<Storage> s;
    std::shared_ptr<P> p;
    std::shared_ptr<G> g;
    bool render = false, constants = false, vertex = false, index = false;
    uint64_t indexBytes = 0;
    uint32_t indexSize = 4;
    std::vector<Format> colors;
    Format depth = Format::Unknown;
    uint32_t samples = 1;
    Commands(Device &);
    void reset() override;
    void close() override;
    void check() const
    {
        if (s->closed || s->submitted)
            throw std::logic_error("command list is not recording");
    }
    void transition(Texture, ResourceState) override;
    void transition(Buffer, BufferState) override;
    void beginPass(std::string_view) override
    {
    }
    void endPass() override
    {
    }
    void beginRendering(const Rendering &) override;
    void endRendering() override;
    void setPipeline(Pipeline) override;
    void setBindings(BindingGroup) override;
    void setConstants(std::span<const std::byte>) override;
    void setVertexBuffer(Buffer, uint32_t, uint64_t) override;
    void setIndexBuffer(Buffer, IndexFormat, uint64_t) override;
    void ready(bool);
    void draw(uint32_t, uint32_t, uint32_t, uint32_t) override;
    void drawIndexed(uint32_t, uint32_t, uint32_t, int32_t, uint32_t) override;
    void drawIndexedIndirect(Buffer, uint64_t) override;
    void dispatch(uint32_t, uint32_t, uint32_t) override;
    void copyBuffer(Buffer, Buffer, uint64_t, uint64_t, uint64_t) override;
};
struct PresentationState
{
    ComPtr<IDXGISwapChain3> swap;
    std::vector<Texture> images;
    std::array<std::unique_ptr<Commands>, 2> frames;
    uint32_t frame = 0, width = 0, height = 0;
    bool active = false;
    bool presentVsync = true;
};
class Device final : public RenderDevice, public Queue, public Fence, public PresentationState
{
  public:
    DeviceDesc desc;
    std::string gpu;
    ComPtr<IDXGIFactory6> factory;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12Fence> timeline;
    ComPtr<ID3D12InfoQueue> info;
    ComPtr<ID3D12CommandSignature> indexedSignature;
    HANDLE event = nullptr;
    uint64_t serial = 0;
    mutable uint64_t errors = 0, seen = 0;
    detail::Pool<B, Buffer> buffers;
    detail::Pool<T, Texture> textures;
    detail::Pool<P, Pipeline> pipelines;
    detail::Pool<G, BindingGroup> groups;
    std::deque<std::pair<uint64_t, std::shared_ptr<Storage>>> pending;
    Device(const DeviceDesc &);
    ~Device() override;
    std::unique_ptr<Presentation> createPresentation(const DeviceDesc&) override;
    Backend backend() const override
    {
        return Backend::D3D12;
    }
    const std::string &name() const override
    {
        return gpu;
    }
    Buffer createBuffer(const BufferDesc &, std::span<const std::byte>) override;
    Texture createTexture(const TextureDesc &, std::span<const std::byte>) override;
    void writeBuffer(Buffer, std::span<const std::byte>, uint64_t) override;
    void writeUploadBuffer(Buffer, std::span<const std::byte>, uint64_t) override;
    Pipeline createPipeline(const PipelineDesc &) override;
    BindingGroup createBindings(Pipeline, std::span<const Binding>) override;
    void destroy(Buffer h) override
    {
        buffers.erase(h);
    }
    void destroy(Texture h) override
    {
        if (textures.get(h)->swap)
            throw std::invalid_argument("swapchain texture is borrowed");
        textures.erase(h);
    }
    void destroy(Pipeline h) override
    {
        pipelines.erase(h);
    }
    void destroy(BindingGroup h) override
    {
        groups.erase(h);
    }
    std::unique_ptr<GraphicsCommandList> createCommands() override
    {
        return std::make_unique<Commands>(*this);
    }
    Queue &graphicsQueue() override
    {
        return *this;
    }
    Fence &fence() override
    {
        return *this;
    }
    uint64_t completedValue() const override
    {
        return timeline->GetCompletedValue();
    }
    void wait(uint64_t v) override
    {
        if (v > serial)
            throw std::invalid_argument("unsubmitted fence value");
        if (completedValue() < v)
        {
            ck(timeline->SetEventOnCompletion(v, event));
            if (WaitForSingleObject(event, 30000) != WAIT_OBJECT_0)
                throw std::runtime_error("D3D12 fence timeout/device lost");
        }
        collect();
    }
    void collect()
    {
        while (!pending.empty() && pending.front().first <= completedValue())
            pending.pop_front();
    }
    uint64_t submit(GraphicsCommandList &) override;
    void waitIdle() override
    {
        ck(queue->Signal(timeline.Get(), ++serial));
        wait(serial);
    }
    Frame beginFrame() override;
    uint64_t endFrame(Frame &) override;
    void resize(uint32_t, uint32_t) override;
    Format backbufferFormat() const override
    {
        return Format::BGRA8;
    }
    std::vector<std::byte> readBuffer(Buffer, uint64_t) override;
    std::vector<uint8_t> readTexture(Texture) override;
    uint64_t validationErrors() const override;
    ComPtr<ID3D12DescriptorHeap> heap(D3D12_DESCRIPTOR_HEAP_TYPE type, uint32_t count, bool visible = false)
    {
        D3D12_DESCRIPTOR_HEAP_DESC h{};
        h.Type = type;
        h.NumDescriptors = count;
        h.Flags = visible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        ComPtr<ID3D12DescriptorHeap> out;
        ck(device->CreateDescriptorHeap(&h, IID_PPV_ARGS(&out)));
        return out;
    }
    void swapImages();
    void barrier(Commands &, ID3D12Resource *, D3D12_RESOURCE_STATES &, D3D12_RESOURCE_STATES);
};
Device::Device(const DeviceDesc &dd) : desc(dd)
{
    width=dd.width;height=dd.height;presentVsync=dd.vsync;
    if (dd.validation)
    {
        ComPtr<ID3D12Debug> debug;
        ck(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)));
        debug->EnableDebugLayer();
    }
    ck(CreateDXGIFactory2(dd.validation ? DXGI_CREATE_FACTORY_DEBUG : 0, IID_PPV_ARGS(&factory)));
    for (UINT i = 0;; ++i)
    {
        ComPtr<IDXGIAdapter1> a;
        if (factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&a)) ==
            DXGI_ERROR_NOT_FOUND)
            break;
        DXGI_ADAPTER_DESC1 ad{};
        a->GetDesc1(&ad);
        if (ad.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
            continue;
        if (SUCCEEDED(D3D12CreateDevice(a.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device))))
        {
            char utf[512];
            WideCharToMultiByte(CP_UTF8, 0, ad.Description, -1, utf, 512, nullptr, nullptr);
            gpu = utf;
            break;
        }
    }
    if (!device)
        throw std::runtime_error("no D3D12 graphics adapter");
    if (dd.validation)
        ck(device.As(&info));
    D3D12_COMMAND_QUEUE_DESC q{};
    q.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    ck(device->CreateCommandQueue(&q, IID_PPV_ARGS(&queue)));
    ck(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&timeline)));
    event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!event)
        throw std::runtime_error("CreateEvent failed");
    if (dd.window)
    {
        DXGI_SWAP_CHAIN_DESC1 sd{};
        sd.Width = width;
        sd.Height = height;
        sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        sd.SampleDesc.Count = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferCount = 3;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        ComPtr<IDXGISwapChain1> base;
        ck(factory->CreateSwapChainForHwnd(queue.Get(), static_cast<HWND>(dd.window), &sd, nullptr, nullptr, &base));
        ck(base.As(&swap));
        factory->MakeWindowAssociation(static_cast<HWND>(dd.window), DXGI_MWA_NO_ALT_ENTER);
        swapImages();
    }
    D3D12_INDIRECT_ARGUMENT_DESC arg{};
    arg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DRAW_INDEXED;
    D3D12_COMMAND_SIGNATURE_DESC sig{};
    sig.ByteStride = sizeof(DrawIndexedArguments);
    sig.NumArgumentDescs = 1;
    sig.pArgumentDescs = &arg;
    ck(device->CreateCommandSignature(&sig, nullptr, IID_PPV_ARGS(&indexedSignature)));
    for (auto &c : frames)
        c = std::make_unique<Commands>(*this);
}
void Device::swapImages()
{
    for (uint32_t i = 0; i < 3; ++i)
    {
        auto t = std::make_shared<T>();
        ck(swap->GetBuffer(i, IID_PPV_ARGS(&t->r)));
        t->d = {width, height, 1, 1, Format::BGRA8, TextureUsage::Color | TextureUsage::Present, "swapchain"};
        t->swap = true;
        t->attachment = heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1);
        device->CreateRenderTargetView(t->r.Get(), nullptr, t->attachment->GetCPUDescriptorHandleForHeapStart());
        images.push_back(textures.add(t));
    }
}
Device::~Device()
{
    if (queue && timeline)
    {
        try
        {
            waitIdle();
        }
        catch (...)
        {
        }
    }
    validationErrors();
    frames = {};
    pending.clear();
    groups.clear();
    pipelines.clear();
    buffers.clear();
    textures.clear();
    if (event)
        CloseHandle(event);
}
uint64_t Device::validationErrors() const
{
    if (info)
    {
        auto n = info->GetNumStoredMessagesAllowedByRetrievalFilter();
        for (; seen < n; ++seen)
        {
            SIZE_T size = 0;
            info->GetMessage(seen, nullptr, &size);
            std::vector<std::byte> bytes(size);
            auto m = reinterpret_cast<D3D12_MESSAGE *>(bytes.data());
            if (SUCCEEDED(info->GetMessage(seen, m, &size)) &&
                (m->Severity == D3D12_MESSAGE_SEVERITY_ERROR || m->Severity == D3D12_MESSAGE_SEVERITY_CORRUPTION))
            {
                ++errors;
                std::fprintf(stderr, "[D3D12 validation] %s\n", m->pDescription);
            }
        }
    }
    return errors;
}
Commands::Commands(Device &dev) : d(dev), s(std::make_shared<Storage>())
{
    ck(d.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&s->allocator)));
    ck(d.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, s->allocator.Get(), nullptr,
                                   IID_PPV_ARGS(&s->list)));
    ck(s->list->Close());
    reset();
}
void Commands::reset()
{
    if (render)
        throw std::logic_error("rendering still active");
    if (!s->submitted && !s->refs.empty())
        throw std::logic_error("submit recorded resource state changes before reset");
    d.wait(s->ticket);
    if (!s->closed)
        ck(s->list->Close());
    ck(s->allocator->Reset());
    ck(s->list->Reset(s->allocator.Get(), nullptr));
    s->refs.clear();
    s->bufferRefs.clear();
    s->closed = false;
    s->submitted = false;
    p.reset();
    g.reset();
    constants = vertex = index = false;
}
void Commands::close()
{
    check();
    if (render)
        throw std::logic_error("rendering still active");
    ck(s->list->Close());
    s->closed = true;
}
uint64_t Device::submit(GraphicsCommandList &base)
{
    auto c = dynamic_cast<Commands *>(&base);
    if (!c || &c->d != this || !c->s->closed || c->s->submitted)
        throw std::invalid_argument("invalid command submission");
    ID3D12CommandList *list = c->s->list.Get();
    queue->ExecuteCommandLists(1, &list);
    ck(queue->Signal(timeline.Get(), ++serial));
    c->s->ticket = serial;
    c->s->submitted = true;
    for (auto &buffer : c->s->bufferRefs)
        buffer->lastUse = c->s->ticket;
    pending.push_back({serial, c->s});
    collect();
    return serial;
}
void Device::barrier(Commands &c, ID3D12Resource *r, D3D12_RESOURCE_STATES &from, D3D12_RESOURCE_STATES to)
{
    c.check();
    if (c.render)
        throw std::logic_error("transition inside rendering");
    D3D12_RESOURCE_BARRIER b{};
    if (from == to)
    {
        if (to != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
            return;
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
        b.UAV.pResource = r;
    }
    else
    {
        b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to};
    }
    c.s->list->ResourceBarrier(1, &b);
    from = to;
}
void Commands::transition(Texture h, ResourceState st)
{
    auto t = d.textures.get(h);
    d.barrier(*this, t->r.Get(), t->s, state(st));
    s->refs.push_back(t);
}
void Commands::transition(Buffer h, BufferState st)
{
    auto b = d.buffers.get(h);
    if (b->d.memory == Memory::Upload)
    {
        if (st == BufferState::CopyDestination || st == BufferState::StorageReadWrite)
            throw std::invalid_argument("upload heap is read-only to GPU");
    }
    else if (b->d.memory == Memory::Readback)
    {
        if (st != BufferState::CopyDestination)
            throw std::invalid_argument("readback heap must remain COPY_DEST");
    }
    else
        d.barrier(*this, b->r.Get(), b->s, state(st));
    s->refs.push_back(b);
    s->bufferRefs.push_back(b);
}
Frame Device::beginFrame()
{
    if (!swap || active || !width || !height)
        return {};
    auto &c = frames[frame];
    c->reset();
    active = true;
    return {images[swap->GetCurrentBackBufferIndex()], c.get(), width, height};
}
uint64_t Device::endFrame(Frame &f)
{
    if (!active || f.commands != frames[frame].get() || f.color != images[swap->GetCurrentBackBufferIndex()])
        throw std::invalid_argument("foreign or inactive frame");
    f.commands->transition(f.color, ResourceState::Present);
    f.commands->close();
    auto v = submit(*f.commands);
    ck(swap->Present(presentVsync ? 1 : 0, 0));
    active = false;
    frame = (frame + 1) % 2;
    f = {};
    return v;
}

// A scoped context switch reuses the tested swapchain/frame path without duplicating
// resources, device or queue. Recording is single-threaded and surfaces do not overlap.
struct SurfaceScope
{
    Device &d;
    PresentationState &saved;
    SurfaceScope(Device &dev, PresentationState &state) : d(dev), saved(state)
    {
        if (d.active)
            throw std::logic_error("end main frame before using another presentation surface");
        std::swap(static_cast<PresentationState &>(d), saved);
    }
    ~SurfaceScope()
    {
        std::swap(static_cast<PresentationState &>(d), saved);
    }
};
class ExtraPresentation final : public Presentation
{
    Device &d;
    PresentationState state;
    void release() noexcept
    {
        try
        {
            d.waitIdle();
        }
        catch (...)
        {
        }
        state.frames = {};
        for (auto image : state.images)
            d.textures.erase(image);
        state.images.clear();
        state.swap.Reset();
    }

  public:
    ExtraPresentation(Device &dev, const DeviceDesc &dd) : d(dev)
    {
        if (!dd.window || !dd.width || !dd.height)
            throw std::invalid_argument("presentation requires a window and nonzero extent");
        state.width = dd.width;
        state.height = dd.height;
        state.presentVsync = dd.vsync;
        try
        {
            DXGI_SWAP_CHAIN_DESC1 sd{};
            sd.Width = dd.width;
            sd.Height = dd.height;
            sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            sd.SampleDesc.Count = 1;
            sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
            sd.BufferCount = 3;
            sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
            ComPtr<IDXGISwapChain1> base;
            ck(d.factory->CreateSwapChainForHwnd(d.queue.Get(), static_cast<HWND>(dd.window), &sd, nullptr, nullptr,
                                                 &base));
            ck(base.As(&state.swap));
            d.factory->MakeWindowAssociation(static_cast<HWND>(dd.window), DXGI_MWA_NO_ALT_ENTER);
            for (auto &c : state.frames)
                c = std::make_unique<Commands>(d);
            SurfaceScope scope(d, state);
            d.swapImages();
        }
        catch (...)
        {
            release();
            throw;
        }
    }
    ~ExtraPresentation() override
    {
        release();
    }
    Frame beginFrame() override
    {
        SurfaceScope scope(d, state);
        return d.beginFrame();
    }
    uint64_t endFrame(Frame &f) override
    {
        SurfaceScope scope(d, state);
        return d.endFrame(f);
    }
    void resize(uint32_t w, uint32_t h) override
    {
        SurfaceScope scope(d, state);
        d.resize(w, h);
    }
    Format backbufferFormat() const override
    {
        return Format::BGRA8;
    }
};
std::unique_ptr<Presentation> Device::createPresentation(const DeviceDesc &dd)
{
    if (active)
        throw std::logic_error("cannot create presentation during a main frame");
    return std::make_unique<ExtraPresentation>(*this, dd);
}
void Device::resize(uint32_t w, uint32_t h)
{
    if (active)
        throw std::logic_error("cannot resize active frame");
    if (!w || !h)
        return;
    waitIdle();
    for (auto &c : frames)
    {
        c->reset();
        c->close();
    }
    for (auto t : images)
        textures.erase(t);
    images.clear();
    width = w;
    height = h;
    if (swap)
    {
        auto resized = swap->ResizeBuffers(3, w, h, DXGI_FORMAT_B8G8R8A8_UNORM, 0);
        if (FAILED(resized))
            validationErrors();
        ck(resized);
        swapImages();
    }
}

Buffer Device::createBuffer(const BufferDesc &bd, std::span<const std::byte> data)
{
    detail::validate(bd, data);
    if (bd.memory == Memory::Readback && !data.empty())
        throw std::invalid_argument("readback cannot have initial data");
    auto b = std::make_shared<B>();
    b->d = bd;
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = bd.memory == Memory::DeviceLocal ? D3D12_HEAP_TYPE_DEFAULT
              : bd.memory == Memory::Upload    ? D3D12_HEAP_TYPE_UPLOAD
                                               : D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = (bd.size + 255) & ~uint64_t(255);
    rd.Height = 1;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (has(bd.usage, BufferUsage::Storage) && bd.memory == Memory::DeviceLocal)
        rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    b->s = bd.memory == Memory::Upload     ? D3D12_RESOURCE_STATE_GENERIC_READ
           : bd.memory == Memory::Readback ? D3D12_RESOURCE_STATE_COPY_DEST
                                           : D3D12_RESOURCE_STATE_COMMON;
    ck(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, b->s, nullptr, IID_PPV_ARGS(&b->r)));
    auto h = buffers.add(b);
    if (!data.empty())
    {
        if (bd.memory == Memory::Upload)
        {
            void *px;
            D3D12_RANGE read{0, 0};
            ck(b->r->Map(0, &read, &px));
            std::memcpy(px, data.data(), data.size());
            b->r->Unmap(0, nullptr);
        }
        else
        {
            auto up = createBuffer({uint64_t(data.size()), BufferUsage::CopySource, Memory::Upload, "staging"}, data);
            auto c = createCommands();
            c->transition(h, BufferState::CopyDestination);
            auto &native = static_cast<Commands &>(*c);
            native.s->list->CopyBufferRegion(b->r.Get(), 0, buffers.get(up)->r.Get(), 0, data.size());
            c->close();
            wait(submit(*c));
            destroy(up);
        }
    }
    return h;
}
Texture Device::createTexture(const TextureDesc &td, std::span<const std::byte> pixels)
{
    detail::validate(td);
    auto levels = detail::mips(td, pixels);
    auto t = std::make_shared<T>();
    t->d = td;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    rd.Width = td.width;
    rd.Height = td.height;
    rd.DepthOrArraySize = 1;
    rd.MipLevels = UINT16(td.mips);
    rd.Format = td.format == Format::Depth32 && has(td.usage, TextureUsage::Sampled) ? DXGI_FORMAT_R32_TYPELESS
                                                                                     : fmt(td.format);
    rd.SampleDesc.Count = td.samples;
    if (has(td.usage, TextureUsage::Color))
        rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    if (has(td.usage, TextureUsage::Depth))
        rd.Flags |= D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    ck(device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, t->s, nullptr, IID_PPV_ARGS(&t->r)));
    if (has(td.usage, TextureUsage::Color))
    {
        t->attachment = heap(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1);
        device->CreateRenderTargetView(t->r.Get(), nullptr, t->attachment->GetCPUDescriptorHandleForHeapStart());
    }
    if (has(td.usage, TextureUsage::Depth))
    {
        t->attachment = heap(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1);
        D3D12_DEPTH_STENCIL_VIEW_DESC view{};
        view.Format = DXGI_FORMAT_D32_FLOAT;
        view.ViewDimension = td.samples == 1 ? D3D12_DSV_DIMENSION_TEXTURE2D : D3D12_DSV_DIMENSION_TEXTURE2DMS;
        device->CreateDepthStencilView(t->r.Get(), &view, t->attachment->GetCPUDescriptorHandleForHeapStart());
    }
    auto h = textures.add(t);
    if (!levels.empty())
    {
        std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> fp(td.mips);
        std::vector<UINT> rows(td.mips);
        std::vector<UINT64> sizes(td.mips);
        UINT64 total = 0;
        device->GetCopyableFootprints(&rd, 0, td.mips, 0, fp.data(), rows.data(), sizes.data(), &total);
        std::vector<std::byte> bytes(size_t(total), std::byte{});
        for (uint32_t m = 0; m < td.mips; ++m)
            for (uint32_t y = 0; y < levels[m].height; ++y)
                std::memcpy(bytes.data() + fp[m].Offset + size_t(y) * fp[m].Footprint.RowPitch,
                            levels[m].data.data() + size_t(y) * levels[m].width * 4, levels[m].width * 4);
        auto up = createBuffer({total, BufferUsage::CopySource, Memory::Upload, "texture staging"}, bytes);
        Commands c(*this);
        c.transition(h, ResourceState::CopyDestination);
        for (uint32_t m = 0; m < td.mips; ++m)
        {
            D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
            src.pResource = buffers.get(up)->r.Get();
            src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            src.PlacedFootprint = fp[m];
            dst.pResource = t->r.Get();
            dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            dst.SubresourceIndex = m;
            c.s->list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        }
        c.transition(h, ResourceState::ShaderRead);
        c.close();
        wait(submit(c));
        destroy(up);
    }
    return h;
}
Pipeline Device::createPipeline(const PipelineDesc &pd)
{
    detail::validate(pd);
    auto p = std::make_shared<P>();
    p->d = pd;
    p->compute = !pd.compute.empty();
    std::vector<D3D12_DESCRIPTOR_RANGE> ranges;
    std::vector<D3D12_STATIC_SAMPLER_DESC> samplers;
    for (auto &b : pd.bindings)
    {
        if (b.type == BindingType::Sampler)
        {
            D3D12_STATIC_SAMPLER_DESC s{};
            s.ShaderRegister = b.slot;
            s.Filter =
                b.sampler.filter == Filter::Linear ? D3D12_FILTER_MIN_MAG_MIP_LINEAR : D3D12_FILTER_MIN_MAG_MIP_POINT;
            s.AddressU = s.AddressV = s.AddressW = b.sampler.address == Address::Repeat
                                                       ? D3D12_TEXTURE_ADDRESS_MODE_WRAP
                                                       : D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            s.MaxLOD = b.sampler.mipmaps ? D3D12_FLOAT32_MAX : 0.f;
            s.MaxAnisotropy = 1;
            s.ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
            s.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
            samplers.push_back(s);
        }
        else
        {
            D3D12_DESCRIPTOR_RANGE r{};
            r.RangeType = b.type == BindingType::UniformBuffer        ? D3D12_DESCRIPTOR_RANGE_TYPE_CBV
                          : b.type == BindingType::StorageBufferWrite ? D3D12_DESCRIPTOR_RANGE_TYPE_UAV
                                                                      : D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
            r.NumDescriptors = 1;
            r.BaseShaderRegister = b.slot;
            r.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;
            ranges.push_back(r);
        }
    }
    std::vector<D3D12_ROOT_PARAMETER> params;
    if (!ranges.empty())
    {
        p->table = uint32_t(params.size());
        D3D12_ROOT_PARAMETER r{};
        r.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        r.DescriptorTable = {UINT(ranges.size()), ranges.data()};
        r.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        params.push_back(r);
    }
    if (pd.constants)
    {
        p->constants = uint32_t(params.size());
        D3D12_ROOT_PARAMETER r{};
        r.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        r.Constants = {0, 0, pd.constants / 4};
        r.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        params.push_back(r);
    }
    D3D12_ROOT_SIGNATURE_DESC root{};
    root.NumParameters = UINT(params.size());
    root.pParameters = params.data();
    root.NumStaticSamplers = UINT(samplers.size());
    root.pStaticSamplers = samplers.data();
    root.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
    ComPtr<ID3DBlob> blob, error;
    auto hr = D3D12SerializeRootSignature(&root, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &error);
    if (FAILED(hr) && error)
        std::fprintf(stderr, "%s\n", static_cast<char *>(error->GetBufferPointer()));
    ck(hr);
    ck(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&p->root)));
    if (p->compute)
    {
        D3D12_COMPUTE_PIPELINE_STATE_DESC cs{};
        cs.pRootSignature = p->root.Get();
        cs.CS = {pd.compute.data(), pd.compute.size()};
        ck(device->CreateComputePipelineState(&cs, IID_PPV_ARGS(&p->r)));
    }
    else
    {
        std::vector<D3D12_INPUT_ELEMENT_DESC> attrs;
        for (auto &a : pd.attributes)
        {
            D3D12_INPUT_ELEMENT_DESC e{};
            e.SemanticName = a.semantic.c_str();
            e.SemanticIndex = a.semanticIndex;
            e.Format = a.format == VertexFormat::Float2   ? DXGI_FORMAT_R32G32_FLOAT
                       : a.format == VertexFormat::Float3 ? DXGI_FORMAT_R32G32B32_FLOAT
                       : a.format == VertexFormat::UInt4  ? DXGI_FORMAT_R32G32B32A32_UINT
                                                          : DXGI_FORMAT_R32G32B32A32_FLOAT;
            e.AlignedByteOffset = a.offset;
            attrs.push_back(e);
        }
        D3D12_GRAPHICS_PIPELINE_STATE_DESC ps{};
        ps.pRootSignature = p->root.Get();
        ps.VS = {pd.vertex.data(), pd.vertex.size()};
        ps.PS = {pd.pixel.data(), pd.pixel.size()};
        ps.InputLayout = {attrs.data(), UINT(attrs.size())};
        ps.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        ps.SampleMask = UINT_MAX;
        ps.SampleDesc.Count = pd.samples;
        ps.NumRenderTargets = UINT(pd.colors.size());
        for (size_t i = 0; i < pd.colors.size(); ++i)
            ps.RTVFormats[i] = fmt(pd.colors[i]);
        ps.DSVFormat = fmt(pd.depth);
        ps.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        ps.RasterizerState.CullMode = pd.cull == Cull::None   ? D3D12_CULL_MODE_NONE
                                      : pd.cull == Cull::Back ? D3D12_CULL_MODE_BACK
                                                              : D3D12_CULL_MODE_FRONT;
        ps.RasterizerState.FrontCounterClockwise = TRUE;
        ps.RasterizerState.DepthClipEnable = TRUE;
        ps.RasterizerState.MultisampleEnable = pd.samples > 1;
        ps.DepthStencilState.DepthEnable = pd.depthTest && pd.depth != Format::Unknown;
        ps.DepthStencilState.DepthWriteMask = pd.depthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
        ps.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
        for (auto &b : ps.BlendState.RenderTarget)
        {
            b.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            b.BlendEnable = pd.blend;
            b.SrcBlend = blendFactor(pd.blending.sourceColor);
            b.DestBlend = blendFactor(pd.blending.destinationColor);
            b.BlendOp = D3D12_BLEND_OP_ADD;
            b.SrcBlendAlpha = blendFactor(pd.blending.sourceAlpha);
            b.DestBlendAlpha = blendFactor(pd.blending.destinationAlpha);
            b.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            b.LogicOp = D3D12_LOGIC_OP_NOOP;
        }
        ck(device->CreateGraphicsPipelineState(&ps, IID_PPV_ARGS(&p->r)));
    }
    return pipelines.add(p);
}
BindingGroup Device::createBindings(Pipeline ph, std::span<const Binding> bindings)
{
    auto g = std::make_shared<G>();
    g->p = pipelines.get(ph);
    uint32_t count = 0;
    for (auto &l : g->p->d.bindings)
        if (l.type != BindingType::Sampler)
            ++count;
    if (bindings.size() != count)
        throw std::invalid_argument("binding count mismatch");
    if (count)
        g->heap = heap(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, count, true);
    auto cpu = count ? g->heap->GetCPUDescriptorHandleForHeapStart() : D3D12_CPU_DESCRIPTOR_HANDLE{};
    auto step = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    for (auto &l : g->p->d.bindings)
    {
        if (l.type == BindingType::Sampler)
            continue;
        auto it = std::find_if(bindings.begin(), bindings.end(), [&](auto &b) { return b.slot == l.slot; });
        if (it == bindings.end())
            throw std::invalid_argument("binding missing");
        auto &b = *it;
        if (l.type == BindingType::Texture)
        {
            auto t = textures.get(b.texture);
            if (!has(t->d.usage, TextureUsage::Sampled) || t->d.samples != 1)
                throw std::invalid_argument("invalid sampled texture");
            D3D12_SHADER_RESOURCE_VIEW_DESC v{};
            v.Format = t->d.format == Format::Depth32 ? DXGI_FORMAT_R32_FLOAT : fmt(t->d.format);
            v.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            v.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            v.Texture2D.MipLevels = t->d.mips;
            device->CreateShaderResourceView(t->r.Get(), &v, cpu);
            g->refs.push_back(t);
        }
        else
        {
            auto t = buffers.get(b.buffer);
            uint64_t n = b.size ? b.size : t->d.size - b.offset;
            detail::bounds(t->d.size, b.offset, n);
            if (l.type == BindingType::UniformBuffer)
            {
                if (b.offset % 256 || !has(t->d.usage, BufferUsage::Uniform))
                    throw std::invalid_argument("invalid uniform alignment/usage");
                D3D12_CONSTANT_BUFFER_VIEW_DESC v{t->r->GetGPUVirtualAddress() + b.offset,
                                                  UINT((n + 255) & ~uint64_t(255))};
                device->CreateConstantBufferView(&v, cpu);
            }
            else
            {
                if (!b.stride || b.offset % b.stride || n % b.stride || !has(t->d.usage, BufferUsage::Storage))
                    throw std::invalid_argument("invalid storage buffer range");
                if (l.type == BindingType::StorageBufferWrite)
                {
                    D3D12_UNORDERED_ACCESS_VIEW_DESC v{};
                    v.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
                    v.Buffer.FirstElement = b.offset / b.stride;
                    v.Buffer.NumElements = UINT(n / b.stride);
                    v.Buffer.StructureByteStride = b.stride;
                    device->CreateUnorderedAccessView(t->r.Get(), nullptr, &v, cpu);
                }
                else
                {
                    D3D12_SHADER_RESOURCE_VIEW_DESC v{};
                    v.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
                    v.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    v.Buffer.FirstElement = b.offset / b.stride;
                    v.Buffer.NumElements = UINT(n / b.stride);
                    v.Buffer.StructureByteStride = b.stride;
                    device->CreateShaderResourceView(t->r.Get(), &v, cpu);
                }
            }
            g->refs.push_back(t);
            g->bufferRefs.push_back(t);
        }
        cpu.ptr += step;
    }
    return groups.add(g);
}

void Commands::beginRendering(const Rendering &r)
{
    check();
    if (render || r.colors.size() > 4 || r.colors.empty() && !r.depth)
        throw std::invalid_argument("invalid rendering attachments");
    colors.clear();
    depth = Format::Unknown;
    std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> rt;
    D3D12_CPU_DESCRIPTOR_HANDLE ds{};
    uint32_t w = 0, h = 0;
    auto match = [&](auto &t) {
        if (w && (w != t->d.width || h != t->d.height || samples != t->d.samples))
            throw std::invalid_argument("attachment extent/sample mismatch");
        w = t->d.width;
        h = t->d.height;
        samples = t->d.samples;
        s->refs.push_back(t);
    };
    for (auto &a : r.colors)
    {
        auto t = d.textures.get(a.texture);
        if (t->s != D3D12_RESOURCE_STATE_RENDER_TARGET || !t->attachment)
            throw std::logic_error("color attachment not writable");
        match(t);
        colors.push_back(t->d.format);
        rt.push_back(t->attachment->GetCPUDescriptorHandleForHeapStart());
        if (a.clearEnabled)
            s->list->ClearRenderTargetView(rt.back(), a.clear, 0, nullptr);
    }
    if (r.depth)
    {
        auto t = d.textures.get(r.depth);
        if (t->s != D3D12_RESOURCE_STATE_DEPTH_WRITE || !has(t->d.usage, TextureUsage::Depth))
            throw std::logic_error("depth attachment not writable");
        match(t);
        depth = t->d.format;
        ds = t->attachment->GetCPUDescriptorHandleForHeapStart();
        if (r.clearDepthEnabled)
            s->list->ClearDepthStencilView(ds, D3D12_CLEAR_FLAG_DEPTH, r.clearDepth, 0, 0, nullptr);
    }
    s->list->OMSetRenderTargets(UINT(rt.size()), rt.data(), FALSE, r.depth ? &ds : nullptr);
    D3D12_VIEWPORT vp{0, 0, float(w), float(h), 0, 1};
    D3D12_RECT sc{0, 0, LONG(w), LONG(h)};
    s->list->RSSetViewports(1, &vp);
    s->list->RSSetScissorRects(1, &sc);
    render = true;
}
void Commands::endRendering()
{
    check();
    if (!render)
        throw std::logic_error("no rendering active");
    render = false;
}
void Commands::setPipeline(Pipeline h)
{
    check();
    p = d.pipelines.get(h);
    g.reset();
    constants = !p->d.constants;
    s->refs.push_back(p);
    s->list->SetPipelineState(p->r.Get());
    if (p->compute)
        s->list->SetComputeRootSignature(p->root.Get());
    else
    {
        s->list->SetGraphicsRootSignature(p->root.Get());
        s->list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    }
}
void Commands::setBindings(BindingGroup h)
{
    check();
    g = d.groups.get(h);
    if (!p || g->p != p)
        throw std::invalid_argument("binding group pipeline mismatch");
    s->refs.push_back(g);
    s->bufferRefs.insert(s->bufferRefs.end(), g->bufferRefs.begin(), g->bufferRefs.end());
    if (g->heap)
    {
        ID3D12DescriptorHeap *heaps[] = {g->heap.Get()};
        s->list->SetDescriptorHeaps(1, heaps);
        if (p->compute)
            s->list->SetComputeRootDescriptorTable(p->table, g->heap->GetGPUDescriptorHandleForHeapStart());
        else
            s->list->SetGraphicsRootDescriptorTable(p->table, g->heap->GetGPUDescriptorHandleForHeapStart());
    }
}
void Commands::setConstants(std::span<const std::byte> b)
{
    check();
    if (!p || b.size() != p->d.constants || b.empty())
        throw std::invalid_argument("constant size mismatch");
    if (p->compute)
        s->list->SetComputeRoot32BitConstants(p->constants, UINT(b.size() / 4), b.data(), 0);
    else
        s->list->SetGraphicsRoot32BitConstants(p->constants, UINT(b.size() / 4), b.data(), 0);
    constants = true;
}
void Commands::setVertexBuffer(Buffer h, uint32_t stride, uint64_t off)
{
    check();
    auto b = d.buffers.get(h);
    detail::bounds(b->d.size, off, 0);
    if (!stride || !has(b->d.usage, BufferUsage::Vertex) ||
        (b->s & D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER) == 0)
        throw std::invalid_argument("invalid vertex buffer/state");
    D3D12_VERTEX_BUFFER_VIEW v{b->r->GetGPUVirtualAddress() + off, UINT(b->d.size - off), stride};
    s->list->IASetVertexBuffers(0, 1, &v);
    s->refs.push_back(b);
    s->bufferRefs.push_back(b);
    vertex = true;
}
void Commands::setIndexBuffer(Buffer h, IndexFormat f, uint64_t off)
{
    check();
    auto b = d.buffers.get(h);
    indexSize = f == IndexFormat::UInt32 ? 4 : 2;
    detail::bounds(b->d.size, off, 0);
    if (off % indexSize || !has(b->d.usage, BufferUsage::Index) || (b->s & D3D12_RESOURCE_STATE_INDEX_BUFFER) == 0)
        throw std::invalid_argument("invalid index buffer/state");
    D3D12_INDEX_BUFFER_VIEW v{b->r->GetGPUVirtualAddress() + off, UINT(b->d.size - off),
                              indexSize == 4 ? DXGI_FORMAT_R32_UINT : DXGI_FORMAT_R16_UINT};
    s->list->IASetIndexBuffer(&v);
    s->refs.push_back(b);
    s->bufferRefs.push_back(b);
    indexBytes = b->d.size - off;
    index = true;
}
void Commands::ready(bool compute)
{
    check();
    if (!p || p->compute != compute || !constants || (p->table != UINT_MAX && !g))
        throw std::logic_error("pipeline, constants or bindings missing");
    if (compute)
    {
        if (render)
            throw std::logic_error("dispatch inside rendering");
    }
    else if (!render || colors != p->d.colors || depth != p->d.depth || samples != p->d.samples ||
             p->d.stride && !vertex)
        throw std::logic_error("draw/rendering pipeline mismatch");
}
void Commands::draw(uint32_t n, uint32_t instances, uint32_t first, uint32_t fi)
{
    ready(false);
    s->list->DrawInstanced(n, instances, first, fi);
}
void Commands::drawIndexed(uint32_t n, uint32_t instances, uint32_t first, int32_t base, uint32_t fi)
{
    ready(false);
    if (!index)
        throw std::logic_error("no index buffer");
    detail::bounds(indexBytes, uint64_t(first) * indexSize, uint64_t(n) * indexSize);
    s->list->DrawIndexedInstanced(n, instances, first, base, fi);
}
void Commands::drawIndexedIndirect(Buffer h, uint64_t off)
{
    ready(false);
    auto b = d.buffers.get(h);
    detail::bounds(b->d.size, off, sizeof(DrawIndexedArguments));
    if (!index || off % 4 || !has(b->d.usage, BufferUsage::Indirect) || b->s != D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT)
        throw std::invalid_argument("invalid indirect buffer/state");
    s->list->ExecuteIndirect(d.indexedSignature.Get(), 1, b->r.Get(), off, nullptr, 0);
    s->refs.push_back(b);
    s->bufferRefs.push_back(b);
}
void Device::writeUploadBuffer(Buffer h, std::span<const std::byte> data, uint64_t off)
{
    auto b = buffers.get(h);
    detail::bounds(b->d.size, off, data.size());
    if (b->d.memory != Memory::Upload)
        throw std::invalid_argument("nonblocking writes require Upload memory");
    if (b->lastUse > completedValue())
        throw std::logic_error("upload buffer is still in flight");
    if (data.empty())
        return;
    void *px;
    D3D12_RANGE r{0, 0};
    ck(b->r->Map(0, &r, &px));
    std::memcpy(static_cast<std::byte *>(px) + off, data.data(), data.size());
    D3D12_RANGE written{SIZE_T(off), SIZE_T(off + data.size())};
    b->r->Unmap(0, &written);
}
void Device::writeBuffer(Buffer h, std::span<const std::byte> bytes, uint64_t off)
{
    auto b = buffers.get(h);
    detail::bounds(b->d.size, off, bytes.size());
    if (b->d.memory == Memory::Readback)
        throw std::invalid_argument("cannot write readback buffer");
    if (bytes.empty())
        return;
    if (b->d.memory == Memory::Upload)
    {
        waitIdle();
        void *px;
        D3D12_RANGE r{0, 0};
        ck(b->r->Map(0, &r, &px));
        std::memcpy(static_cast<std::byte *>(px) + off, bytes.data(), bytes.size());
        D3D12_RANGE written{SIZE_T(off), SIZE_T(off + bytes.size())};
        b->r->Unmap(0, &written);
    }
    else
    {
        auto up =
            createBuffer({uint64_t(bytes.size()), BufferUsage::CopySource, Memory::Upload, "update staging"}, bytes);
        Commands c(*this);
        auto old = b->s;
        barrier(c, b->r.Get(), b->s, D3D12_RESOURCE_STATE_COPY_DEST);
        c.s->list->CopyBufferRegion(b->r.Get(), off, buffers.get(up)->r.Get(), 0, bytes.size());
        c.s->refs.push_back(b);
        c.s->bufferRefs.push_back(b);
        barrier(c, b->r.Get(), b->s, old);
        c.close();
        wait(submit(c));
        destroy(up);
    }
}
void Commands::dispatch(uint32_t x, uint32_t y, uint32_t z)
{
    ready(true);
    if (!x || !y || !z || x > 65535 || y > 65535 || z > 65535)
        throw std::invalid_argument("invalid dispatch size");
    s->list->Dispatch(x, y, z);
}
void Commands::copyBuffer(Buffer a, Buffer b, uint64_t n, uint64_t ao, uint64_t bo)
{
    check();
    if (render || a == b)
        throw std::invalid_argument("invalid buffer copy");
    auto src = d.buffers.get(a), dst = d.buffers.get(b);
    detail::bounds(src->d.size, ao, n);
    detail::bounds(dst->d.size, bo, n);
    if (!(src->s & D3D12_RESOURCE_STATE_COPY_SOURCE) || dst->s != D3D12_RESOURCE_STATE_COPY_DEST ||
        !has(src->d.usage, BufferUsage::CopySource) || !has(dst->d.usage, BufferUsage::CopyDestination))
        throw std::invalid_argument("buffer copy usage/state mismatch");
    s->list->CopyBufferRegion(dst->r.Get(), bo, src->r.Get(), ao, n);
    s->refs.push_back(src);
    s->bufferRefs.push_back(src);
    s->refs.push_back(dst);
    s->bufferRefs.push_back(dst);
}
std::vector<std::byte> Device::readBuffer(Buffer h, uint64_t n)
{
    auto b = buffers.get(h);
    detail::bounds(b->d.size, 0, n);
    if (!has(b->d.usage, BufferUsage::CopySource))
        throw std::invalid_argument("readBuffer requires CopySource usage");
    auto out = createBuffer({n, BufferUsage::CopyDestination, Memory::Readback, "readback"}, {});
    Commands c(*this);
    auto old = b->s;
    if (b->d.memory == Memory::DeviceLocal)
        barrier(c, b->r.Get(), b->s, D3D12_RESOURCE_STATE_COPY_SOURCE);
    c.copyBuffer(h, out, n, 0, 0);
    if (b->d.memory == Memory::DeviceLocal)
        barrier(c, b->r.Get(), b->s, old);
    c.close();
    wait(submit(c));
    void *px;
    D3D12_RANGE range{0, SIZE_T(n)};
    ck(buffers.get(out)->r->Map(0, &range, &px));
    std::vector<std::byte> bytes(size_t(n), std::byte{});
    std::memcpy(bytes.data(), px, size_t(n));
    D3D12_RANGE written{0, 0};
    buffers.get(out)->r->Unmap(0, &written);
    destroy(out);
    return bytes;
}
std::vector<uint8_t> Device::readTexture(Texture h)
{
    auto t = textures.get(h);
    if (t->swap || t->d.samples != 1 ||
        (t->d.format != Format::RGBA8 && t->d.format != Format::RGBA8Srgb && t->d.format != Format::BGRA8) ||
        !has(t->d.usage, TextureUsage::CopySource))
        throw std::invalid_argument("readTexture requires offscreen single-sample RGBA8 copy source");
    auto rd = t->r->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    UINT64 total = 0;
    device->GetCopyableFootprints(&rd, 0, 1, 0, &fp, nullptr, nullptr, &total);
    auto out = createBuffer({total, BufferUsage::CopyDestination, Memory::Readback, "image readback"}, {});
    Commands c(*this);
    auto old = t->s;
    c.transition(h, ResourceState::CopySource);
    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = t->r.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.pResource = buffers.get(out)->r.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint = fp;
    c.s->refs.push_back(buffers.get(out));
    c.s->list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    barrier(c, t->r.Get(), t->s, old);
    c.close();
    wait(submit(c));
    void *px;
    D3D12_RANGE range{0, SIZE_T(total)};
    ck(buffers.get(out)->r->Map(0, &range, &px));
    std::vector<uint8_t> result(size_t(t->d.width) * t->d.height * 4);
    for (uint32_t y = 0; y < t->d.height; ++y)
        std::memcpy(result.data() + size_t(y) * t->d.width * 4,
                    static_cast<uint8_t *>(px) + fp.Offset + size_t(y) * fp.Footprint.RowPitch, t->d.width * 4);
    D3D12_RANGE written{0, 0};
    buffers.get(out)->r->Unmap(0, &written);
    destroy(out);
    if (t->d.format == Format::BGRA8)
        for (size_t i = 0; i < result.size(); i += 4)
            std::swap(result[i], result[i + 2]);
    return result;
}
} // namespace
std::unique_ptr<RenderDevice> createD3D12Device(const DeviceDesc &d)
{
    return std::make_unique<Device>(d);
}
} // namespace rme::rhi
