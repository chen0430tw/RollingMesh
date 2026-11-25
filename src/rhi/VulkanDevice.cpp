#define VK_USE_PLATFORM_WIN32_KHR
#define NOMINMAX
#include "ResourcePool.hpp"
#include <array>
#include <cstdio>
#include <cstring>
#include <deque>
#include <vulkan/vulkan.h>
#include <windows.h>
namespace rme::rhi
{
namespace
{
void ck(VkResult r)
{
    if (r != VK_SUCCESS)
        throw std::runtime_error("Vulkan result " + std::to_string(r));
}
VkFormat fmt(Format f)
{
    switch (f)
    {
    case Format::RGBA8:
        return VK_FORMAT_R8G8B8A8_UNORM;
    case Format::RGBA8Srgb:
        return VK_FORMAT_R8G8B8A8_SRGB;
    case Format::BGRA8:
        return VK_FORMAT_B8G8R8A8_UNORM;
    case Format::RGBA16Float:
        return VK_FORMAT_R16G16B16A16_SFLOAT;
    case Format::RGBA32Float:
        return VK_FORMAT_R32G32B32A32_SFLOAT;
    case Format::Depth32:
        return VK_FORMAT_D32_SFLOAT;
    default:
        return VK_FORMAT_UNDEFINED;
    }
}
VkDescriptorType dtype(BindingType b)
{
    switch (b)
    {
    case BindingType::Texture:
        return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    case BindingType::Sampler:
        return VK_DESCRIPTOR_TYPE_SAMPLER;
    case BindingType::UniformBuffer:
        return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    default:
        return VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    }
}
struct Access
{
    VkPipelineStageFlags stage;
    VkAccessFlags access;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
};
Access access(ResourceState s)
{
    switch (s)
    {
    case ResourceState::ShaderRead:
        return {VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    case ResourceState::DepthRead:
        return {VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                    VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_SHADER_READ_BIT,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    case ResourceState::ColorWrite:
        return {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    case ResourceState::DepthWrite:
        return {VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    case ResourceState::CopySource:
        return {VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
    case ResourceState::CopyDestination:
        return {VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL};
    case ResourceState::Present:
        return {VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR};
    case ResourceState::StorageReadWrite:
        return {VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_IMAGE_LAYOUT_GENERAL};
    default:
        return {VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0};
    }
}
Access access(BufferState s)
{
    switch (s)
    {
    case BufferState::Vertex:
        return {VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT};
    case BufferState::Index:
        return {VK_PIPELINE_STAGE_VERTEX_INPUT_BIT, VK_ACCESS_INDEX_READ_BIT};
    case BufferState::UniformRead:
        return {VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_UNIFORM_READ_BIT};
    case BufferState::ShaderRead:
        return {VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT};
    case BufferState::StorageReadWrite:
        return {VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
    case BufferState::CopySource:
        return {VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT};
    case BufferState::CopyDestination:
        return {VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT};
    case BufferState::Indirect:
        return {VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT, VK_ACCESS_INDIRECT_COMMAND_READ_BIT};
    default:
        return {VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0};
    }
}
VkBlendFactor blendFactor(BlendFactor f)
{
    switch (f)
    {
    case BlendFactor::Zero:
        return VK_BLEND_FACTOR_ZERO;
    case BlendFactor::One:
        return VK_BLEND_FACTOR_ONE;
    case BlendFactor::SourceAlpha:
        return VK_BLEND_FACTOR_SRC_ALPHA;
    case BlendFactor::InverseSourceAlpha:
        return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case BlendFactor::DestinationColor:
        return VK_BLEND_FACTOR_DST_COLOR;
    case BlendFactor::InverseSourceColor:
        return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case BlendFactor::DestinationAlpha:
        return VK_BLEND_FACTOR_DST_ALPHA;
    case BlendFactor::InverseDestinationAlpha:
        return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    }
    throw std::invalid_argument("invalid blend factor");
}
struct B
{
    VkDevice device{};
    VkBuffer r{};
    VkDeviceMemory mem{};
    BufferDesc d;
    uint64_t lastUse = 0;
    BufferState state = BufferState::Undefined;
    ~B()
    {
        if (r)
            vkDestroyBuffer(device, r, nullptr);
        if (mem)
            vkFreeMemory(device, mem, nullptr);
    }
};
struct T
{
    VkDevice device{};
    VkImage r{};
    VkDeviceMemory mem{};
    VkImageView view{};
    TextureDesc d;
    ResourceState state = ResourceState::Undefined;
    bool swap = false;
    ~T()
    {
        if (view)
            vkDestroyImageView(device, view, nullptr);
        if (!swap && r)
            vkDestroyImage(device, r, nullptr);
        if (mem)
            vkFreeMemory(device, mem, nullptr);
    }
};
struct P
{
    VkDevice device{};
    VkPipeline r{};
    VkPipelineLayout root{};
    VkDescriptorSetLayout layout{};
    PipelineDesc d;
    std::vector<VkSampler> samplers;
    bool compute = false;
    VkShaderStageFlags stages{};
    ~P()
    {
        if (r)
            vkDestroyPipeline(device, r, nullptr);
        if (root)
            vkDestroyPipelineLayout(device, root, nullptr);
        if (layout)
            vkDestroyDescriptorSetLayout(device, layout, nullptr);
        for (auto s : samplers)
            vkDestroySampler(device, s, nullptr);
    }
};
struct G
{
    VkDevice device{};
    VkDescriptorPool pool{};
    VkDescriptorSet set{};
    std::shared_ptr<P> p;
    std::vector<std::shared_ptr<void>> refs;
    std::vector<std::shared_ptr<B>> bufferRefs;
    ~G()
    {
        if (pool)
            vkDestroyDescriptorPool(device, pool, nullptr);
    }
};
struct Storage
{
    VkDevice device{};
    VkCommandPool pool{};
    VkCommandBuffer list{};
    uint64_t ticket = 0;
    bool closed = false, submitted = false;
    std::vector<std::shared_ptr<void>> refs;
    std::vector<std::shared_ptr<B>> bufferRefs;
    ~Storage()
    {
        if (pool)
            vkDestroyCommandPool(device, pool, nullptr);
    }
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
    int frame = -1;
    uint32_t image = 0;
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
    void beginPass(std::string_view name) override
    {
        check();
        if (!dDebug())
            return;
        auto f = reinterpret_cast<PFN_vkCmdBeginDebugUtilsLabelEXT>(
            vkGetDeviceProcAddr(s->device, "vkCmdBeginDebugUtilsLabelEXT"));
        if (f)
        {
            std::string text(name);
            VkDebugUtilsLabelEXT label{VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT};
            label.pLabelName = text.c_str();
            f(s->list, &label);
        }
    }
    bool dDebug() const;
    void endPass() override
    {
        check();
        if (!dDebug())
            return;
        auto f = reinterpret_cast<PFN_vkCmdEndDebugUtilsLabelEXT>(
            vkGetDeviceProcAddr(s->device, "vkCmdEndDebugUtilsLabelEXT"));
        if (f)
            f(s->list);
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
    // Image availability is awaited on the CPU. A GPU-side wait on a window that gets hidden
    // may never be satisfied and would block the queue shared by every other surface.
    VkFence available{};
    bool acquiring = false;
    uint32_t acquiring_image = 0;
    bool stalled = false; // the last beginFrame gave up waiting for the presentation engine
    VkSurfaceKHR surface{};
    VkSwapchainKHR swap{};
    Format swapFormat = Format::BGRA8;
    uint32_t width = 0, height = 0;
    std::vector<Texture> images;
    std::vector<VkSemaphore> present;
    std::array<std::unique_ptr<Commands>, 2> frames;
    uint32_t frame = 0;
    bool active = false;
    bool presentVsync = true;
};
class Device final : public RenderDevice, public Queue, public Fence, public PresentationState
{
  public:
    DeviceDesc desc;
    std::string gpu;
    VkInstance instance{};
    VkDebugUtilsMessengerEXT debug{};
    VkPhysicalDevice physical{};
    VkDevice device{};
    VkQueue queue{};
    uint32_t family = 0;
    uint64_t serial = 0, complete = 0;
    std::atomic<uint64_t> errors{0};
    detail::Pool<B, Buffer> buffers;
    detail::Pool<T, Texture> textures;
    detail::Pool<P, Pipeline> pipelines;
    detail::Pool<G, BindingGroup> groups;
    struct Pending
    {
        uint64_t ticket;
        VkFence fence;
        std::shared_ptr<Storage> commands;
    };
    std::deque<Pending> pending;
    Device(const DeviceDesc &);
    ~Device() override;
    void release() noexcept;
    std::unique_ptr<Presentation> createPresentation(const DeviceDesc&) override;
    Backend backend() const override
    {
        return Backend::Vulkan;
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
        const_cast<Device *>(this)->collect();
        return complete;
    }
    void wait(uint64_t) override;
    void waitIdle() override
    {
        ck(vkQueueWaitIdle(queue));
        collect();
    }
    uint64_t submit(GraphicsCommandList &) override;
    Frame beginFrame() override;
    uint64_t endFrame(Frame &) override;
    void resize(uint32_t, uint32_t) override;
    Format backbufferFormat() const override
    {
        return swapFormat;
    }
    std::vector<std::byte> readBuffer(Buffer, uint64_t) override;
    std::vector<uint8_t> readTexture(Texture) override;
    uint64_t validationErrors() const override
    {
        return errors.load();
    }
    uint32_t memory(uint32_t bits, VkMemoryPropertyFlags flags)
    {
        VkPhysicalDeviceMemoryProperties p;
        vkGetPhysicalDeviceMemoryProperties(physical, &p);
        for (uint32_t i = 0; i < p.memoryTypeCount; ++i)
            if ((bits & (1 << i)) && (p.memoryTypes[i].propertyFlags & flags) == flags)
                return i;
        throw std::runtime_error("Vulkan memory type unavailable");
    }
    void abandonAcquire(PresentationState &) noexcept;
    void collect()
    {
        while (!pending.empty() && vkGetFenceStatus(device, pending.front().fence) == VK_SUCCESS)
        {
            complete = pending.front().ticket;
            vkDestroyFence(device, pending.front().fence, nullptr);
            pending.pop_front();
        }
    }
    void swapImages();
    std::shared_ptr<T> textureRecord(const TextureDesc &, VkImage image = {});
};
VKAPI_ATTR VkBool32 VKAPI_CALL callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                        VkDebugUtilsMessageTypeFlagsEXT,
                                        const VkDebugUtilsMessengerCallbackDataEXT *data, void *ptr)
{
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
    {
        static_cast<Device *>(ptr)->errors++;
        std::fprintf(stderr, "[Vulkan validation] %s\n", data->pMessage);
    }
    return VK_FALSE;
}
Device::Device(const DeviceDesc &dd) : desc(dd)
{
    width=dd.width;height=dd.height;presentVsync=dd.vsync;
    auto cleanup = std::unique_ptr<Device, void (*)(Device *)>(this, [](Device *d) { d->release(); });
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "RME owned RHI";
    app.apiVersion = VK_API_VERSION_1_3;
    std::vector<const char *> exts;
    if (dd.window)
    {
        exts.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
        exts.push_back(VK_KHR_WIN32_SURFACE_EXTENSION_NAME);
    }
    if (dd.validation)
        exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    const char *layer = "VK_LAYER_KHRONOS_validation";
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = uint32_t(exts.size());
    ci.ppEnabledExtensionNames = exts.data();
    if (dd.validation)
    {
        ci.enabledLayerCount = 1;
        ci.ppEnabledLayerNames = &layer;
    }
    ck(vkCreateInstance(&ci, nullptr, &instance));
    if (dd.validation)
    {
        VkDebugUtilsMessengerCreateInfoEXT di{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
        di.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        di.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                         VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        di.pfnUserCallback = callback;
        di.pUserData = this;
        ck(reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"))(instance, &di, nullptr, &debug));
    }
    if (dd.window)
    {
        VkWin32SurfaceCreateInfoKHR si{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
        si.hwnd = static_cast<HWND>(dd.window);
        si.hinstance = GetModuleHandleW(nullptr);
        ck(vkCreateWin32SurfaceKHR(instance, &si, nullptr, &surface));
    }
    uint32_t n = 0;
    ck(vkEnumeratePhysicalDevices(instance, &n, nullptr));
    std::vector<VkPhysicalDevice> adapters(n);
    ck(vkEnumeratePhysicalDevices(instance, &n, adapters.data()));
    int score = -1;
    for (auto a : adapters)
    {
        VkPhysicalDeviceProperties p{};
        vkGetPhysicalDeviceProperties(a, &p);
        if (p.apiVersion < VK_API_VERSION_1_3)
            continue;
        VkPhysicalDeviceVulkan13Features f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        VkPhysicalDeviceFeatures2 fs{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
        fs.pNext = &f;
        vkGetPhysicalDeviceFeatures2(a, &fs);
        if (!f.dynamicRendering)
            continue;
        uint32_t qn;
        vkGetPhysicalDeviceQueueFamilyProperties(a, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qs(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(a, &qn, qs.data());
        for (uint32_t q = 0; q < qn; ++q)
        {
            VkBool32 supported = 1;
            if (surface)
                ck(vkGetPhysicalDeviceSurfaceSupportKHR(a, q, surface, &supported));
            int s = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 : 1;
            if (s > score && supported &&
                (qs[q].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) ==
                    (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT))
            {
                score = s;
                physical = a;
                family = q;
                gpu = p.deviceName;
            }
        }
    }
    if (!physical)
        throw std::runtime_error("no Vulkan 1.3 graphics/compute adapter");
    float priority = 1;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = family;
    qi.queueCount = 1;
    qi.pQueuePriorities = &priority;
    VkPhysicalDeviceVulkan13Features f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    f.dynamicRendering = VK_TRUE;
    VkPhysicalDeviceVulkan13Features supported13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
    VkPhysicalDeviceFeatures2 supportedFeatures{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    supportedFeatures.pNext=&supported13;vkGetPhysicalDeviceFeatures2(physical,&supportedFeatures);
    f.shaderDemoteToHelperInvocation=supported13.shaderDemoteToHelperInvocation;
    VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dc.pNext = &f;
    dc.queueCreateInfoCount = 1;
    dc.pQueueCreateInfos = &qi;
    const char *swapExt = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    if (surface)
    {
        dc.enabledExtensionCount = 1;
        dc.ppEnabledExtensionNames = &swapExt;
    }
    ck(vkCreateDevice(physical, &dc, nullptr, &device));
    vkGetDeviceQueue(device, family, 0, &queue);
    if (surface)
        swapImages();
    for (uint32_t i = 0; i < 2; ++i)
    {
        frames[i] = std::make_unique<Commands>(*this);
    }
    cleanup.release();
}
Device::~Device()
{
    release();
}
void Device::release() noexcept
{
    if (device)
    {
        vkDeviceWaitIdle(device);
        collect();
        for (auto &p : pending)
            vkDestroyFence(device, p.fence, nullptr);
        pending.clear();
        frames = {};
        groups.clear();
        pipelines.clear();
        buffers.clear();
        textures.clear();
        for (auto s : present)
            vkDestroySemaphore(device, s, nullptr);
        abandonAcquire(*this);
        if (swap)
            vkDestroySwapchainKHR(device, swap, nullptr);
        vkDestroyDevice(device, nullptr);
    }
    if (surface)
        vkDestroySurfaceKHR(instance, surface, nullptr);
    if (debug)
        reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"))(instance, debug, nullptr);
    if (instance)
        vkDestroyInstance(instance, nullptr);
}

std::shared_ptr<T> Device::textureRecord(const TextureDesc &td, VkImage image)
{
    auto t = std::make_shared<T>();
    t->device = device;
    t->d = td;
    t->r = image;
    t->swap = bool(image);
    if (!image)
    {
        VkImageCreateInfo i{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        i.imageType = VK_IMAGE_TYPE_2D;
        i.format = fmt(td.format);
        i.extent = {td.width, td.height, 1};
        i.mipLevels = td.mips;
        i.arrayLayers = 1;
        i.samples = VkSampleCountFlagBits(td.samples);
        i.tiling = VK_IMAGE_TILING_OPTIMAL;
        i.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (has(td.usage, TextureUsage::Color))
            i.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if (has(td.usage, TextureUsage::Depth))
            i.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        if (has(td.usage, TextureUsage::Sampled))
            i.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
        ck(vkCreateImage(device, &i, nullptr, &t->r));
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(device, t->r, &req);
        VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        a.allocationSize = req.size;
        a.memoryTypeIndex = memory(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        ck(vkAllocateMemory(device, &a, nullptr, &t->mem));
        ck(vkBindImageMemory(device, t->r, t->mem, 0));
    }
    VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    v.image = t->r;
    v.viewType = VK_IMAGE_VIEW_TYPE_2D;
    v.format = fmt(td.format);
    v.subresourceRange = {
        VkImageAspectFlags(td.format == Format::Depth32 ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0,
        td.mips, 0, 1};
    ck(vkCreateImageView(device, &v, nullptr, &t->view));
    return t;
}
void Device::swapImages()
{
    VkSurfaceCapabilitiesKHR caps;
    ck(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical, surface, &caps));
    uint32_t n;
    ck(vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &n, nullptr));
    std::vector<VkSurfaceFormatKHR> fs(n);
    ck(vkGetPhysicalDeviceSurfaceFormatsKHR(physical, surface, &n, fs.data()));
    auto chosen = std::find_if(fs.begin(), fs.end(), [](auto f) {
        return (f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
               f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    });
    if (chosen == fs.end())
        throw std::runtime_error("UNORM swapchain unavailable");
    swapFormat = chosen->format == VK_FORMAT_B8G8R8A8_UNORM ? Format::BGRA8 : Format::RGBA8;
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT_MAX)
        extent = {std::clamp(width, caps.minImageExtent.width, caps.maxImageExtent.width),
                  std::clamp(height, caps.minImageExtent.height, caps.maxImageExtent.height)};
    width = extent.width;
    height = extent.height;
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
    if (!presentVsync)
    {
        ck(vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface, &n, nullptr));
        std::vector<VkPresentModeKHR> modes(n);
        ck(vkGetPhysicalDeviceSurfacePresentModesKHR(physical, surface, &n, modes.data()));
        if (std::find(modes.begin(), modes.end(), VK_PRESENT_MODE_MAILBOX_KHR) != modes.end())
            mode = VK_PRESENT_MODE_MAILBOX_KHR;
        else if (std::find(modes.begin(), modes.end(), VK_PRESENT_MODE_IMMEDIATE_KHR) != modes.end())
            mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
    }
    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = surface;
    ci.minImageCount = std::max(3u, caps.minImageCount);
    if (caps.maxImageCount)
        ci.minImageCount = std::min(ci.minImageCount, caps.maxImageCount);
    ci.imageFormat = chosen->format;
    ci.imageColorSpace = chosen->colorSpace;
    ci.imageExtent = extent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.presentMode = mode;
    ci.clipped = VK_TRUE;
    ck(vkCreateSwapchainKHR(device, &ci, nullptr, &swap));
    ck(vkGetSwapchainImagesKHR(device, swap, &n, nullptr));
    std::vector<VkImage> native(n);
    ck(vkGetSwapchainImagesKHR(device, swap, &n, native.data()));
    for (auto im : native)
    {
        images.push_back(textures.add(textureRecord(
            {width, height, 1, 1, swapFormat, TextureUsage::Color | TextureUsage::Present, "swapchain"}, im)));
        VkSemaphore s;
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        ck(vkCreateSemaphore(device, &si, nullptr, &s));
        present.push_back(s);
    }
}
bool Commands::dDebug() const
{
    return d.desc.validation;
}
Commands::Commands(Device &dev) : d(dev), s(std::make_shared<Storage>())
{
    s->device = d.device;
    VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pc.queueFamilyIndex = d.family;
    pc.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    ck(vkCreateCommandPool(d.device, &pc, nullptr, &s->pool));
    VkCommandBufferAllocateInfo a{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    a.commandPool = s->pool;
    a.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    a.commandBufferCount = 1;
    ck(vkAllocateCommandBuffers(d.device, &a, &s->list));
    reset();
}
void Commands::reset()
{
    if (render)
        throw std::logic_error("rendering still active");
    if (!s->submitted && !s->refs.empty())
        throw std::logic_error("submit recorded resource state changes before reset");
    d.wait(s->ticket);
    s->refs.clear();
    s->bufferRefs.clear();
    p.reset();
    g.reset();
    constants = vertex = index = false;
    frame = -1;
    ck(vkResetCommandPool(d.device, s->pool, 0));
    VkCommandBufferBeginInfo b{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    b.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    ck(vkBeginCommandBuffer(s->list, &b));
    s->closed = s->submitted = false;
}
void Commands::close()
{
    check();
    if (render)
        throw std::logic_error("rendering still active");
    ck(vkEndCommandBuffer(s->list));
    s->closed = true;
}
void Device::wait(uint64_t v)
{
    if (v > serial)
        throw std::invalid_argument("unsubmitted fence value");
    if (v > complete)
    {
        auto it = std::find_if(pending.begin(), pending.end(), [&](auto &p) { return p.ticket == v; });
        if (it == pending.end())
            throw std::logic_error("fence value not found");
        ck(vkWaitForFences(device, 1, &it->fence, VK_TRUE, 30000000000ull));
    }
    collect();
}
uint64_t Device::submit(GraphicsCommandList &base)
{
    auto c = dynamic_cast<Commands *>(&base);
    if (!c || &c->d != this || !c->s->closed || c->s->submitted)
        throw std::invalid_argument("invalid command submission");
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &c->s->list;
    if (c->frame >= 0)
    {
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &present[c->image];
    }
    VkFence fence;
    VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    ck(vkCreateFence(device, &fc, nullptr, &fence));
    auto submitted = vkQueueSubmit(queue, 1, &si, fence);
    if (submitted != VK_SUCCESS)
        vkDestroyFence(device, fence, nullptr);
    ck(submitted);
    c->s->ticket = ++serial;
    c->s->submitted = true;
    for (auto &buffer : c->s->bufferRefs)
        buffer->lastUse = c->s->ticket;
    pending.push_back({serial, fence, c->s});
    collect();
    return serial;
}
// Before a swapchain goes away. A fence the presentation engine still owns cannot be reused
// or destroyed, so that rare one is left to the driver.
void Device::abandonAcquire(PresentationState &state) noexcept
{
    if (state.acquiring && vkWaitForFences(device, 1, &state.available, VK_TRUE, 50000000ull) != VK_SUCCESS)
        state.available = {};
    if (state.available)
        vkDestroyFence(device, state.available, nullptr);
    state.available = {};
    state.acquiring = false;
}
Frame Device::beginFrame()
{
    if (!swap || active)
        return {};
    auto &c = frames[frame];
    // While a window is being minimized, restored or hidden, presentation may need this thread
    // to process window messages. Never block here: skip the frame so the caller can pump them.
    constexpr uint64_t patience = 100000000ull;
    stalled = false;
    collect();
    if (c->s->ticket > complete)
    {
        auto it = std::find_if(pending.begin(), pending.end(), [&](auto &p) { return p.ticket == c->s->ticket; });
        if (it != pending.end())
        {
            auto waited = vkWaitForFences(device, 1, &it->fence, VK_TRUE, patience);
            if (waited == VK_TIMEOUT)
            {
                stalled = true;
                return {};
            }
            ck(waited);
        }
    }
    wait(c->s->ticket);
    if (!available)
    {
        VkFenceCreateInfo fc{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        ck(vkCreateFence(device, &fc, nullptr, &available));
    }
    if (!acquiring)
    {
        auto r = vkAcquireNextImageKHR(device, swap, patience, {}, available, &acquiring_image);
        if (r == VK_TIMEOUT || r == VK_NOT_READY)
        {
            stalled = true;
            return {};
        }
        if (r == VK_ERROR_OUT_OF_DATE_KHR)
            return {};
        if (r != VK_SUBOPTIMAL_KHR)
            ck(r);
        acquiring = true;
    }
    auto ready = vkWaitForFences(device, 1, &available, VK_TRUE, patience);
    if (ready == VK_TIMEOUT)
    {
        stalled = true;
        return {};
    }
    ck(ready);
    ck(vkResetFences(device, 1, &available));
    acquiring = false;
    auto image = acquiring_image;
    c->reset();
    c->frame = int(frame);
    c->image = image;
    active = true;
    return {images[image], c.get(), width, height};
}
uint64_t Device::endFrame(Frame &f)
{
    if (!active || f.commands != frames[frame].get() || f.color != images[frames[frame]->image])
        throw std::invalid_argument("foreign or inactive frame");
    f.commands->transition(f.color, ResourceState::Present);
    f.commands->close();
    auto v = submit(*f.commands);
    auto image = frames[frame]->image;
    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &present[image];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swap;
    pi.pImageIndices = &image;
    auto r = vkQueuePresentKHR(queue, &pi);
    if (r != VK_SUBOPTIMAL_KHR && r != VK_ERROR_OUT_OF_DATE_KHR)
        ck(r);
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
        d.abandonAcquire(state);
        state.frames = {};
        for (auto image : state.images)
            d.textures.erase(image);
        state.images.clear();
        for (auto semaphore : state.present)
            vkDestroySemaphore(d.device, semaphore, nullptr);
        state.present.clear();
        if (state.swap)
            vkDestroySwapchainKHR(d.device, state.swap, nullptr);
        state.swap = {};
        if (state.surface)
            vkDestroySurfaceKHR(d.instance, state.surface, nullptr);
        state.surface = {};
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
            if (!d.desc.window)
                throw std::logic_error("Vulkan device must be initialized with presentation support");
            VkWin32SurfaceCreateInfoKHR si{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
            si.hwnd = static_cast<HWND>(dd.window);
            si.hinstance = GetModuleHandleW(nullptr);
            ck(vkCreateWin32SurfaceKHR(d.instance, &si, nullptr, &state.surface));
            VkBool32 supported = 0;
            ck(vkGetPhysicalDeviceSurfaceSupportKHR(d.physical, d.family, state.surface, &supported));
            if (!supported)
                throw std::runtime_error("queue cannot present to preview surface");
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
        return state.swapFormat;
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
    // Callers rebuild the swapchain after a missing frame; a stalled one is still valid, and
    // rebuilding would wait for the very work that is stuck.
    if (stalled && w == width && h == height)
        return;
    abandonAcquire(*this);
    ck(vkDeviceWaitIdle(device));
    collect();
    for (auto &c : frames)
    {
        c->s->refs.clear();
        c->s->bufferRefs.clear();
        c->p.reset();
        c->g.reset();
    }
    for (auto h : images)
        textures.erase(h);
    images.clear();
    for (auto s : present)
        vkDestroySemaphore(device, s, nullptr);
    present.clear();
    if (swap)
        vkDestroySwapchainKHR(device, swap, nullptr);
    swap = {};
    width = w;
    height = h;
    if (surface)
        swapImages();
}
void Commands::transition(Texture h, ResourceState st)
{
    check();
    if (render)
        throw std::logic_error("transition inside rendering");
    auto t = d.textures.get(h);
    s->refs.push_back(t);
    if (t->state == st && !isWrite(st))
        return;
    auto a = access(t->state), b = access(st);
    if (t->swap && (t->state == ResourceState::Undefined || t->state == ResourceState::Present))
        a.stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.oldLayout = a.layout;
    barrier.newLayout = b.layout;
    barrier.srcAccessMask = a.access;
    barrier.dstAccessMask = b.access;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = t->r;
    barrier.subresourceRange = {
        VkImageAspectFlags(t->d.format == Format::Depth32 ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT), 0,
        t->d.mips, 0, 1};
    vkCmdPipelineBarrier(s->list, a.stage, b.stage, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    t->state = st;
}
void Commands::transition(Buffer h, BufferState st)
{
    check();
    if (render)
        throw std::logic_error("transition inside rendering");
    auto b = d.buffers.get(h);
    s->refs.push_back(b);
    s->bufferRefs.push_back(b);
    if (b->state == st && st != BufferState::StorageReadWrite && st != BufferState::CopyDestination)
        return;
    auto a = access(b->state), to = access(st);
    VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
    barrier.srcAccessMask = a.access;
    barrier.dstAccessMask = to.access;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.buffer = b->r;
    barrier.size = VK_WHOLE_SIZE;
    vkCmdPipelineBarrier(s->list, a.stage, to.stage, 0, 0, nullptr, 1, &barrier, 0, nullptr);
    b->state = st;
}
Buffer Device::createBuffer(const BufferDesc &bd, std::span<const std::byte> data)
{
    detail::validate(bd, data);
    if (bd.memory == Memory::Readback && !data.empty())
        throw std::invalid_argument("readback cannot have initial data");
    auto b = std::make_shared<B>();
    b->device = device;
    b->d = bd;
    VkBufferCreateInfo ci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    ci.size = bd.size;
    ci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (has(bd.usage, BufferUsage::Vertex))
        ci.usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (has(bd.usage, BufferUsage::Index))
        ci.usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    if (has(bd.usage, BufferUsage::Uniform))
        ci.usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    if (has(bd.usage, BufferUsage::Storage))
        ci.usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if (has(bd.usage, BufferUsage::Indirect))
        ci.usage |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
    ck(vkCreateBuffer(device, &ci, nullptr, &b->r));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device, b->r, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex =
        memory(req.memoryTypeBits, bd.memory == Memory::DeviceLocal
                                       ? VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
                                       : VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    ck(vkAllocateMemory(device, &ai, nullptr, &b->mem));
    ck(vkBindBufferMemory(device, b->r, b->mem, 0));
    auto h = buffers.add(b);
    if (!data.empty())
    {
        if (bd.memory == Memory::Upload)
        {
            void *px;
            ck(vkMapMemory(device, b->mem, 0, data.size(), 0, &px));
            std::memcpy(px, data.data(), data.size());
            vkUnmapMemory(device, b->mem);
        }
        else
        {
            auto up = createBuffer({uint64_t(data.size()), BufferUsage::CopySource, Memory::Upload, "staging"}, data);
            auto c = createCommands();
            c->transition(up, BufferState::CopySource);
            c->transition(h, BufferState::CopyDestination);
            auto &native = static_cast<Commands &>(*c);
            VkBufferCopy cp{0, 0, uint64_t(data.size())};
            vkCmdCopyBuffer(native.s->list, buffers.get(up)->r, b->r, 1, &cp);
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
    auto t = textureRecord(td);
    auto h = textures.add(t);
    if (!levels.empty())
    {
        std::vector<std::byte> packed;
        std::vector<VkBufferImageCopy> regions;
        for (uint32_t i = 0; i < td.mips; ++i)
        {
            VkBufferImageCopy r{};
            r.bufferOffset = packed.size();
            r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1};
            r.imageExtent = {levels[i].width, levels[i].height, 1};
            regions.push_back(r);
            packed.insert(packed.end(), levels[i].data.begin(), levels[i].data.end());
        }
        auto up =
            createBuffer({uint64_t(packed.size()), BufferUsage::CopySource, Memory::Upload, "texture staging"}, packed);
        Commands c(*this);
        c.transition(up, BufferState::CopySource);
        c.transition(h, ResourceState::CopyDestination);
        vkCmdCopyBufferToImage(c.s->list, buffers.get(up)->r, t->r, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               uint32_t(regions.size()), regions.data());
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
    VkPhysicalDeviceProperties limits;
    vkGetPhysicalDeviceProperties(physical, &limits);
    if (pd.constants > limits.limits.maxPushConstantsSize)
        throw std::invalid_argument("push constants exceed device limit");
    auto p = std::make_shared<P>();
    p->device = device;
    p->d = pd;
    p->compute = !pd.compute.empty();
    p->stages = p->compute ? VK_SHADER_STAGE_COMPUTE_BIT : VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    std::vector<VkDescriptorSetLayoutBinding> bs;
    for (auto &b : pd.bindings)
    {
        bs.push_back({b.slot, dtype(b.type), 1, p->stages, nullptr});
        if (b.type == BindingType::Sampler)
        {
            VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            si.minFilter = si.magFilter = b.sampler.filter == Filter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
            si.mipmapMode =
                b.sampler.filter == Filter::Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
            si.addressModeU = si.addressModeV = si.addressModeW = b.sampler.address == Address::Repeat
                                                                      ? VK_SAMPLER_ADDRESS_MODE_REPEAT
                                                                      : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            si.maxLod = b.sampler.mipmaps ? VK_LOD_CLAMP_NONE : 0.f;
            VkSampler sampler;
            ck(vkCreateSampler(device, &si, nullptr, &sampler));
            p->samplers.push_back(sampler);
        }
    }
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = uint32_t(bs.size());
    li.pBindings = bs.data();
    ck(vkCreateDescriptorSetLayout(device, &li, nullptr, &p->layout));
    VkPushConstantRange cr{p->stages, 0, pd.constants};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &p->layout;
    if (pd.constants)
    {
        pl.pushConstantRangeCount = 1;
        pl.pPushConstantRanges = &cr;
    }
    ck(vkCreatePipelineLayout(device, &pl, nullptr, &p->root));
    std::vector<VkShaderModule> modules;
    auto shader = [&](const std::vector<uint8_t> &code, VkShaderStageFlagBits stage, const char *entry) {
        if (code.empty() || code.size() % 4)
            throw std::invalid_argument("invalid SPIR-V bytecode");
        VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        ci.codeSize = code.size();
        ci.pCode = reinterpret_cast<const uint32_t *>(code.data());
        VkShaderModule module;
        ck(vkCreateShaderModule(device, &ci, nullptr, &module));
        modules.push_back(module);
        VkPipelineShaderStageCreateInfo si{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        si.stage = stage;
        si.module = module;
        si.pName = entry;
        return si;
    };
    try
    {
        if (p->compute)
        {
            VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
            ci.layout = p->root;
            ci.stage = shader(pd.compute, VK_SHADER_STAGE_COMPUTE_BIT, "CSMain");
            ck(vkCreateComputePipelines(device, {}, 1, &ci, nullptr, &p->r));
        }
        else
        {
            std::vector<VkPipelineShaderStageCreateInfo> stages;
            stages.push_back(shader(pd.vertex, VK_SHADER_STAGE_VERTEX_BIT, "VSMain"));
            if (!pd.pixel.empty())
                stages.push_back(shader(pd.pixel, VK_SHADER_STAGE_FRAGMENT_BIT, "PSMain"));
            VkVertexInputBindingDescription bind{0, pd.stride, VK_VERTEX_INPUT_RATE_VERTEX};
            std::vector<VkVertexInputAttributeDescription> attrs;
            for (auto &a : pd.attributes)
                attrs.push_back({a.location, 0,
                                 a.format == VertexFormat::Float2   ? VK_FORMAT_R32G32_SFLOAT
                                 : a.format == VertexFormat::Float3 ? VK_FORMAT_R32G32B32_SFLOAT
                                 : a.format == VertexFormat::UInt4  ? VK_FORMAT_R32G32B32A32_UINT
                                                                    : VK_FORMAT_R32G32B32A32_SFLOAT,
                                 a.offset});
            VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            if (pd.stride)
            {
                vin.vertexBindingDescriptionCount = 1;
                vin.pVertexBindingDescriptions = &bind;
            }
            vin.vertexAttributeDescriptionCount = uint32_t(attrs.size());
            vin.pVertexAttributeDescriptions = attrs.data();
            VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
            ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
            vp.viewportCount = vp.scissorCount = 1;
            VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
            rs.polygonMode = VK_POLYGON_MODE_FILL;
            rs.cullMode = pd.cull == Cull::None   ? VK_CULL_MODE_NONE
                          : pd.cull == Cull::Back ? VK_CULL_MODE_BACK_BIT
                                                  : VK_CULL_MODE_FRONT_BIT;
            rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
            rs.lineWidth = 1;
            VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
            ms.rasterizationSamples = VkSampleCountFlagBits(pd.samples);
            VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
            ds.depthTestEnable = pd.depthTest && pd.depth != Format::Unknown;
            ds.depthWriteEnable = pd.depthWrite;
            ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
            std::vector<VkPipelineColorBlendAttachmentState> blends(pd.colors.size());
            for (auto &b : blends)
            {
                b.colorWriteMask = 15;
                b.blendEnable = pd.blend;
                b.srcColorBlendFactor = blendFactor(pd.blending.sourceColor);
                b.dstColorBlendFactor = blendFactor(pd.blending.destinationColor);
                b.colorBlendOp = VK_BLEND_OP_ADD;
                b.srcAlphaBlendFactor = blendFactor(pd.blending.sourceAlpha);
                b.dstAlphaBlendFactor = blendFactor(pd.blending.destinationAlpha);
                b.alphaBlendOp = VK_BLEND_OP_ADD;
            }
            VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
            blend.attachmentCount = uint32_t(blends.size());
            blend.pAttachments = blends.data();
            VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
            VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
            dynamic.dynamicStateCount = 2;
            dynamic.pDynamicStates = states;
            std::vector<VkFormat> colors;
            for (auto f : pd.colors)
                colors.push_back(fmt(f));
            VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
            rendering.colorAttachmentCount = uint32_t(colors.size());
            rendering.pColorAttachmentFormats = colors.data();
            rendering.depthAttachmentFormat = fmt(pd.depth);
            VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            ci.pNext = &rendering;
            ci.stageCount = uint32_t(stages.size());
            ci.pStages = stages.data();
            ci.pVertexInputState = &vin;
            ci.pInputAssemblyState = &ia;
            ci.pViewportState = &vp;
            ci.pRasterizationState = &rs;
            ci.pMultisampleState = &ms;
            ci.pDepthStencilState = &ds;
            ci.pColorBlendState = &blend;
            ci.pDynamicState = &dynamic;
            ci.layout = p->root;
            ck(vkCreateGraphicsPipelines(device, {}, 1, &ci, nullptr, &p->r));
        }
    }
    catch (...)
    {
        for (auto m : modules)
            vkDestroyShaderModule(device, m, nullptr);
        throw;
    }
    for (auto m : modules)
        vkDestroyShaderModule(device, m, nullptr);
    return pipelines.add(p);
}
BindingGroup Device::createBindings(Pipeline ph, std::span<const Binding> bindings)
{
    auto g = std::make_shared<G>();
    g->device = device;
    g->p = pipelines.get(ph);
    uint32_t count = 0;
    std::vector<VkDescriptorPoolSize> sizes;
    for (auto &l : g->p->d.bindings)
    {
        sizes.push_back({dtype(l.type), 1});
        if (l.type != BindingType::Sampler)
            ++count;
    }
    if (count != bindings.size())
        throw std::invalid_argument("binding count mismatch");
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 1;
    pi.poolSizeCount = uint32_t(sizes.size());
    pi.pPoolSizes = sizes.data();
    ck(vkCreateDescriptorPool(device, &pi, nullptr, &g->pool));
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = g->pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &g->p->layout;
    ck(vkAllocateDescriptorSets(device, &ai, &g->set));
    uint32_t sampler = 0;
    for (auto &l : g->p->d.bindings)
    {
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = g->set;
        w.dstBinding = l.slot;
        w.descriptorType = dtype(l.type);
        w.descriptorCount = 1;
        VkDescriptorImageInfo image{};
        VkDescriptorBufferInfo buffer{};
        if (l.type == BindingType::Sampler)
        {
            image.sampler = g->p->samplers[sampler++];
            w.pImageInfo = &image;
        }
        else
        {
            auto it = std::find_if(bindings.begin(), bindings.end(), [&](auto &b) { return b.slot == l.slot; });
            if (it == bindings.end())
                throw std::invalid_argument("binding missing");
            auto &b = *it;
            if (l.type == BindingType::Texture)
            {
                auto t = textures.get(b.texture);
                if (!has(t->d.usage, TextureUsage::Sampled) || t->d.samples != 1)
                    throw std::invalid_argument("invalid sampled texture");
                image.imageView = t->view;
                image.imageLayout = t->d.format == Format::Depth32 ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                                                                   : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                w.pImageInfo = &image;
                g->refs.push_back(t);
            }
            else
            {
                auto t = buffers.get(b.buffer);
                uint64_t n = b.size ? b.size : t->d.size - b.offset;
                detail::bounds(t->d.size, b.offset, n);
                if (l.type == BindingType::UniformBuffer)
                {
                    VkPhysicalDeviceProperties properties;
                    vkGetPhysicalDeviceProperties(physical, &properties);
                    if (b.offset % properties.limits.minUniformBufferOffsetAlignment ||
                        !has(t->d.usage, BufferUsage::Uniform) || n > properties.limits.maxUniformBufferRange)
                        throw std::invalid_argument("invalid uniform buffer range");
                }
                else if (!b.stride || n % b.stride || b.offset % b.stride || !has(t->d.usage, BufferUsage::Storage))
                    throw std::invalid_argument("invalid storage buffer range");
                buffer = {t->r, b.offset, n};
                w.pBufferInfo = &buffer;
                g->refs.push_back(t);
                g->bufferRefs.push_back(t);
            }
        }
        vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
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
    uint32_t w = 0, h = 0;
    auto match = [&](auto &t) {
        if (w && (w != t->d.width || h != t->d.height || samples != t->d.samples))
            throw std::invalid_argument("attachment extent/sample mismatch");
        w = t->d.width;
        h = t->d.height;
        samples = t->d.samples;
        s->refs.push_back(t);
    };
    std::vector<VkRenderingAttachmentInfo> rt;
    for (auto &a : r.colors)
    {
        auto t = d.textures.get(a.texture);
        if (t->state != ResourceState::ColorWrite || !has(t->d.usage, TextureUsage::Color))
            throw std::logic_error("color attachment not writable");
        match(t);
        colors.push_back(t->d.format);
        VkRenderingAttachmentInfo i{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        i.imageView = t->view;
        i.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        i.loadOp = a.clearEnabled ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        i.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        std::memcpy(i.clearValue.color.float32, a.clear, 16);
        rt.push_back(i);
    }
    VkRenderingAttachmentInfo ds{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    if (r.depth)
    {
        auto t = d.textures.get(r.depth);
        if (t->state != ResourceState::DepthWrite || !has(t->d.usage, TextureUsage::Depth))
            throw std::logic_error("depth attachment not writable");
        match(t);
        depth = t->d.format;
        ds.imageView = t->view;
        ds.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        ds.loadOp = r.clearDepthEnabled ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        ds.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ds.clearValue.depthStencil.depth = r.clearDepth;
    }
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea.extent = {w, h};
    info.layerCount = 1;
    info.colorAttachmentCount = uint32_t(rt.size());
    info.pColorAttachments = rt.data();
    info.pDepthAttachment = r.depth ? &ds : nullptr;
    vkCmdBeginRendering(s->list, &info);
    VkViewport vp{0, 0, float(w), float(h), 0, 1};
    VkRect2D sc{{0, 0}, {w, h}};
    vkCmdSetViewport(s->list, 0, 1, &vp);
    vkCmdSetScissor(s->list, 0, 1, &sc);
    render = true;
}
void Commands::endRendering()
{
    check();
    if (!render)
        throw std::logic_error("no rendering active");
    vkCmdEndRendering(s->list);
    render = false;
}
void Commands::setPipeline(Pipeline h)
{
    check();
    p = d.pipelines.get(h);
    g.reset();
    constants = !p->d.constants;
    s->refs.push_back(p);
    vkCmdBindPipeline(s->list, p->compute ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS, p->r);
}
void Commands::setBindings(BindingGroup h)
{
    check();
    g = d.groups.get(h);
    if (!p || g->p != p)
        throw std::invalid_argument("binding group pipeline mismatch");
    s->refs.push_back(g);
    s->bufferRefs.insert(s->bufferRefs.end(), g->bufferRefs.begin(), g->bufferRefs.end());
    vkCmdBindDescriptorSets(s->list, p->compute ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS,
                            p->root, 0, 1, &g->set, 0, nullptr);
}
void Commands::setConstants(std::span<const std::byte> b)
{
    check();
    if (!p || b.size() != p->d.constants || b.empty())
        throw std::invalid_argument("constant size mismatch");
    vkCmdPushConstants(s->list, p->root, p->stages, 0, uint32_t(b.size()), b.data());
    constants = true;
}
void Commands::setVertexBuffer(Buffer h, uint32_t stride, uint64_t off)
{
    check();
    auto b = d.buffers.get(h);
    detail::bounds(b->d.size, off, 0);
    if (!stride || !has(b->d.usage, BufferUsage::Vertex) || b->state != BufferState::Vertex)
        throw std::invalid_argument("invalid vertex buffer/state");
    vkCmdBindVertexBuffers(s->list, 0, 1, &b->r, &off);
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
    if (off % indexSize || !has(b->d.usage, BufferUsage::Index) || b->state != BufferState::Index)
        throw std::invalid_argument("invalid index buffer/state");
    vkCmdBindIndexBuffer(s->list, b->r, off, indexSize == 4 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
    s->refs.push_back(b);
    s->bufferRefs.push_back(b);
    indexBytes = b->d.size - off;
    index = true;
}
void Commands::ready(bool compute)
{
    check();
    bool bindings = p && !p->d.bindings.empty();
    if (!p || p->compute != compute || !constants || bindings && !g)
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
    vkCmdDraw(s->list, n, instances, first, fi);
}
void Commands::drawIndexed(uint32_t n, uint32_t instances, uint32_t first, int32_t base, uint32_t fi)
{
    ready(false);
    if (!index)
        throw std::logic_error("no index buffer");
    detail::bounds(indexBytes, uint64_t(first) * indexSize, uint64_t(n) * indexSize);
    vkCmdDrawIndexed(s->list, n, instances, first, base, fi);
}
void Commands::drawIndexedIndirect(Buffer h, uint64_t off)
{
    ready(false);
    auto b = d.buffers.get(h);
    detail::bounds(b->d.size, off, sizeof(DrawIndexedArguments));
    if (!index || off % 4 || !has(b->d.usage, BufferUsage::Indirect) || b->state != BufferState::Indirect)
        throw std::invalid_argument("invalid indirect buffer/state");
    vkCmdDrawIndexedIndirect(s->list, b->r, off, 1, sizeof(DrawIndexedArguments));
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
    ck(vkMapMemory(device, b->mem, 0, VK_WHOLE_SIZE, 0, &px));
    std::memcpy(static_cast<std::byte *>(px) + off, data.data(), data.size());
    vkUnmapMemory(device, b->mem);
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
        ck(vkMapMemory(device, b->mem, 0, VK_WHOLE_SIZE, 0, &px));
        std::memcpy(static_cast<std::byte *>(px) + off, bytes.data(), bytes.size());
        vkUnmapMemory(device, b->mem);
    }
    else
    {
        auto up =
            createBuffer({uint64_t(bytes.size()), BufferUsage::CopySource, Memory::Upload, "update staging"}, bytes);
        Commands c(*this);
        auto old = b->state;
        c.transition(up, BufferState::CopySource);
        c.transition(h, BufferState::CopyDestination);
        VkBufferCopy copy{0, off, uint64_t(bytes.size())};
        vkCmdCopyBuffer(c.s->list, buffers.get(up)->r, b->r, 1, &copy);
        c.transition(h, old);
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
    vkCmdDispatch(s->list, x, y, z);
}
void Commands::copyBuffer(Buffer a, Buffer b, uint64_t n, uint64_t ao, uint64_t bo)
{
    check();
    if (render || a == b)
        throw std::invalid_argument("invalid buffer copy");
    auto src = d.buffers.get(a), dst = d.buffers.get(b);
    detail::bounds(src->d.size, ao, n);
    detail::bounds(dst->d.size, bo, n);
    if (src->state != BufferState::CopySource || dst->state != BufferState::CopyDestination ||
        !has(src->d.usage, BufferUsage::CopySource) || !has(dst->d.usage, BufferUsage::CopyDestination))
        throw std::invalid_argument("buffer copy usage/state mismatch");
    VkBufferCopy cp{ao, bo, n};
    vkCmdCopyBuffer(s->list, src->r, dst->r, 1, &cp);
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
        throw std::invalid_argument("readBuffer requires CopySource");
    auto out = createBuffer({n, BufferUsage::CopyDestination, Memory::Readback, "readback"}, {});
    Commands c(*this);
    auto old = b->state;
    c.transition(h, BufferState::CopySource);
    c.transition(out, BufferState::CopyDestination);
    c.copyBuffer(h, out, n, 0, 0);
    c.transition(h, old);
    c.close();
    wait(submit(c));
    void *px;
    ck(vkMapMemory(device, buffers.get(out)->mem, 0, n, 0, &px));
    std::vector<std::byte> data(size_t(n), std::byte{});
    std::memcpy(data.data(), px, size_t(n));
    vkUnmapMemory(device, buffers.get(out)->mem);
    destroy(out);
    return data;
}
std::vector<uint8_t> Device::readTexture(Texture h)
{
    auto t = textures.get(h);
    if (t->swap || t->d.samples != 1 ||
        (t->d.format != Format::RGBA8 && t->d.format != Format::RGBA8Srgb && t->d.format != Format::BGRA8) ||
        !has(t->d.usage, TextureUsage::CopySource))
        throw std::invalid_argument("readTexture requires offscreen RGBA8 copy source");
    uint64_t n = uint64_t(t->d.width) * t->d.height * 4;
    auto out = createBuffer({n, BufferUsage::CopyDestination, Memory::Readback, "image readback"}, {});
    Commands c(*this);
    auto old = t->state;
    c.transition(h, ResourceState::CopySource);
    c.transition(out, BufferState::CopyDestination);
    VkBufferImageCopy cp{};
    cp.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    cp.imageExtent = {t->d.width, t->d.height, 1};
    vkCmdCopyImageToBuffer(c.s->list, t->r, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffers.get(out)->r, 1, &cp);
    c.s->refs.push_back(buffers.get(out));
    c.transition(h, old);
    c.close();
    wait(submit(c));
    void *px;
    ck(vkMapMemory(device, buffers.get(out)->mem, 0, n, 0, &px));
    std::vector<uint8_t> data(size_t(n), 0);
    std::memcpy(data.data(), px, size_t(n));
    vkUnmapMemory(device, buffers.get(out)->mem);
    destroy(out);
    if (t->d.format == Format::BGRA8)
        for (size_t i = 0; i < data.size(); i += 4)
            std::swap(data[i], data[i + 2]);
    return data;
}
} // namespace
std::unique_ptr<RenderDevice> createVulkanDevice(const DeviceDesc &d)
{
    return std::make_unique<Device>(d);
}
} // namespace rme::rhi
