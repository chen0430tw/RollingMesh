// RME Vulkan viewport — milestone 3: MSAA + fly camera + shading modes.
//
// Adds to milestone 2 (spinning cube):
//   - 4x MSAA (anti-aliased edges)
//   - WASD/QE fly camera + arrow-key look (per-frame rme::Camera rebuild)
//   - number keys 1-4 switch shading mode (push-constant int):
//       1 Lambert blue   2 color gradient (default)   3 Normals RGB   4 Depth
//
// Build: build_viewport.bat

#include "vk_engine.hpp"
#include <windowsx.h>
#include "gpu_profiler.hpp"
#include "renderer_ao.hpp"
#include "runtime_session.hpp"
#include "rme/game/FixedStep.hpp"

namespace rmevk {
static_assert(kFramesInFlight == 2, "Update profiler frame-slot storage when frame count changes");
GpuProfiler gGpuProfiler;
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CLOSE:
        case WM_DESTROY: gQuit = true; PostQuitMessage(0); return 0;
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) { gWidth = LOWORD(lp); gHeight = HIWORD(lp); gResized = true; }
            return 0;
        case WM_MOUSEMOVE:
            if(sessionUiMouse(GET_X_LPARAM(lp),GET_Y_LPARAM(lp),false))return 0;
            break;
        case WM_LBUTTONUP:
            if(sessionUiMouse(GET_X_LPARAM(lp),GET_Y_LPARAM(lp),true))return 0;
            break;
        case WM_KEYDOWN:
            if(sessionUiKey(wp,lp))return 0;
            if (wp == VK_ESCAPE) { gQuit = true; PostQuitMessage(0); }
            else if (wp >= '1' && wp <= '6') { gMode = int(wp - '1'); std::printf("[mode] %d\n", gMode); }
            else if (wp == 'M') { gShowMvdg = !gShowMvdg; std::printf("[mvdg] %s\n", gShowMvdg ? "on" : "off"); }
            else if (wp == 'C') { gClusterCull = !gClusterCull; std::printf("[cull] %s\n", gClusterCull ? "on" : "off"); }
            else if (wp == 'P') { gPageMode = !gPageMode; std::printf("[page] %s\n", gPageMode ? "on" : "off"); }
            else if (wp == 'G') { if (gMeshSupported) { gMeshMode = !gMeshMode; std::printf("[mesh] %s\n", gMeshMode ? "on" : "off"); } }
            else if (wp == 'H') { gShadows = !gShadows; std::printf("[shadow] %s\n", gShadows ? "on" : "off"); }
            else if (wp == 'O' && !(lp & (1L << 30))) { gAoEnabled=!gAoEnabled;std::printf("[ao] %s\n",gAoEnabled?"on":"off"); }
            else if (wp == 'B') { gBloom = !gBloom; std::printf("[bloom] %s\n", gBloom ? "on" : "off"); }
            else if (wp == 'J') { gPBR = !gPBR; std::printf("[pbr] %s\n", gPBR ? "on" : "off"); }
            return 0;
    }
    return DefWindowProc(hwnd, msg, wp, lp);
}

void createWindow(HINSTANCE hInst) {
    WNDCLASSEX wc{};
    wc.cbSize = sizeof(wc); wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc; wc.hInstance = hInst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW); wc.lpszClassName = "RMEViewportClass";
    RegisterClassEx(&wc);
    RECT r{0, 0, LONG(kInitW), LONG(kInitH)};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    gHwnd = CreateWindowEx(0, wc.lpszClassName,
        "RollingMesh Engine - Vulkan Viewport v0.5 [Baseline] - WASD/arrows, 1-4 modes",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
        r.right - r.left, r.bottom - r.top, nullptr, nullptr, hInst, nullptr);
    ShowWindow(gHwnd, SW_SHOW);
}

void createInstance() {
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "RollingMesh Engine"; app.apiVersion = VK_API_VERSION_1_3;
    std::vector<const char*> exts={VK_KHR_SURFACE_EXTENSION_NAME,VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
    uint32_t extensionCount=0;vkEnumerateInstanceExtensionProperties(nullptr,&extensionCount,nullptr);
    std::vector<VkExtensionProperties> available(extensionCount);vkEnumerateInstanceExtensionProperties(nullptr,&extensionCount,available.data());
    for(const auto& extension:available)if(std::strcmp(extension.extensionName,VK_EXT_DEBUG_UTILS_EXTENSION_NAME)==0){exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);gDebugMarkersEnabled=true;break;}
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = uint32_t(std::size(exts)); ci.ppEnabledExtensionNames = exts.data();
    // Validation layer is OFF by default (it intercepts every Vulkan call on the
    // CPU — fine for debugging, but with many draw calls it caps the frame rate).
    // Opt in with RME_VALIDATION=1.
    const char* layer = "VK_LAYER_KHRONOS_validation";
    const char* venv = std::getenv("RME_VALIDATION");
    if (venv && venv[0] == '1') {
        uint32_t lc = 0; vkEnumerateInstanceLayerProperties(&lc, nullptr);
        std::vector<VkLayerProperties> layers(lc); vkEnumerateInstanceLayerProperties(&lc, layers.data());
        for (auto& l : layers) if (std::strcmp(l.layerName, layer) == 0) {
            ci.enabledLayerCount = 1; ci.ppEnabledLayerNames = &layer;
            std::printf("[info] validation layer enabled (RME_VALIDATION=1)\n"); break;
        }
    } else {
        std::printf("[info] validation layer OFF (set RME_VALIDATION=1 to enable)\n");
    }
    VK_CHECK(vkCreateInstance(&ci, nullptr, &gInstance));
}

void createSurface(HINSTANCE hInst) {
    VkWin32SurfaceCreateInfoKHR ci{VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR};
    ci.hinstance = hInst; ci.hwnd = gHwnd;
    VK_CHECK(vkCreateWin32SurfaceKHR(gInstance, &ci, nullptr, &gSurface));
}

void pickPhysicalDevice() {
    uint32_t n = 0; vkEnumeratePhysicalDevices(gInstance, &n, nullptr);
    std::vector<VkPhysicalDevice> devs(n); vkEnumeratePhysicalDevices(gInstance, &n, devs.data());
    VkPhysicalDevice fallback = VK_NULL_HANDLE;
    for (auto d : devs) {
        VkPhysicalDeviceProperties p{}; vkGetPhysicalDeviceProperties(d, &p);
        uint32_t qn = 0; vkGetPhysicalDeviceQueueFamilyProperties(d, &qn, nullptr);
        std::vector<VkQueueFamilyProperties> qs(qn);
        vkGetPhysicalDeviceQueueFamilyProperties(d, &qn, qs.data());
        for (uint32_t i = 0; i < qn; ++i) {
            VkBool32 present = VK_FALSE; vkGetPhysicalDeviceSurfaceSupportKHR(d, i, gSurface, &present);
            if ((qs[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
                if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
                    gPhys = d; gGfxFamily = i;
                    std::printf("[info] using discrete GPU: %s\n", p.deviceName); return;
                }
                if (fallback == VK_NULL_HANDLE) { fallback = d; gGfxFamily = i; }
            }
        }
    }
    gPhys = fallback;
    VkPhysicalDeviceProperties p{}; vkGetPhysicalDeviceProperties(gPhys, &p);
    std::printf("[info] using GPU: %s\n", p.deviceName);
}

void pickSampleCount() {
    VkPhysicalDeviceProperties p{}; vkGetPhysicalDeviceProperties(gPhys, &p);
    VkSampleCountFlags c = p.limits.framebufferColorSampleCounts & p.limits.framebufferDepthSampleCounts;
    if (c & VK_SAMPLE_COUNT_4_BIT)      gSamples = VK_SAMPLE_COUNT_4_BIT;
    else if (c & VK_SAMPLE_COUNT_2_BIT) gSamples = VK_SAMPLE_COUNT_2_BIT;
    else                                gSamples = VK_SAMPLE_COUNT_1_BIT;
    // RME_MSAA=1|2|4 overrides (perf profiling: isolates MSAA cost).
    if (const char* m = std::getenv("RME_MSAA")) {
        if (m[0] == '1') gSamples = VK_SAMPLE_COUNT_1_BIT;
        else if (m[0] == '2' && (c & VK_SAMPLE_COUNT_2_BIT)) gSamples = VK_SAMPLE_COUNT_2_BIT;
    }
    std::printf("[info] MSAA samples: %d\n", int(gSamples));
}

void createDevice() {
    float prio = 1.0f;
    VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    q.queueFamilyIndex = gGfxFamily; q.queueCount = 1; q.pQueuePriorities = &prio;

    // Detect VK_EXT_mesh_shader on the chosen device.
    uint32_t extn = 0; vkEnumerateDeviceExtensionProperties(gPhys, nullptr, &extn, nullptr);
    std::vector<VkExtensionProperties> exts(extn);
    vkEnumerateDeviceExtensionProperties(gPhys, nullptr, &extn, exts.data());
    for (auto& e : exts) if (std::strcmp(e.extensionName, VK_EXT_MESH_SHADER_EXTENSION_NAME) == 0) gMeshSupported = true;

    std::vector<const char*> devExts = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    if (gMeshSupported) devExts.push_back(VK_EXT_MESH_SHADER_EXTENSION_NAME);

    // maintenance4 (core in Vulkan 1.3) lets task/mesh shaders use the
    // LocalSizeId execution mode that glslc emits for --target-env=vulkan1.3.
    VkPhysicalDeviceMaintenance4Features maint4{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES};
    maint4.maintenance4 = VK_TRUE;

    VkPhysicalDeviceMeshShaderFeaturesEXT meshFeat{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MESH_SHADER_FEATURES_EXT};
    meshFeat.meshShader = VK_TRUE;
    meshFeat.taskShader = VK_TRUE;
    meshFeat.pNext = &maint4;

    VkDeviceCreateInfo ci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    ci.queueCreateInfoCount = 1; ci.pQueueCreateInfos = &q;
    ci.enabledExtensionCount = uint32_t(devExts.size()); ci.ppEnabledExtensionNames = devExts.data();
    ci.pNext = gMeshSupported ? static_cast<void*>(&meshFeat) : static_cast<void*>(&maint4);

    VK_CHECK(vkCreateDevice(gPhys, &ci, nullptr, &gDevice));
    vkGetDeviceQueue(gDevice, gGfxFamily, 0, &gQueue);

    if (gMeshSupported) {
        pfnDrawMeshTasks = reinterpret_cast<PFN_vkCmdDrawMeshTasksEXT>(
            vkGetDeviceProcAddr(gDevice, "vkCmdDrawMeshTasksEXT"));
        std::printf("[info] VK_EXT_mesh_shader available (press G for GPU mesh-shader culling)\n");
    } else {
        std::printf("[info] VK_EXT_mesh_shader NOT available — mesh mode disabled\n");
    }
}

uint32_t findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags props) {
    VkPhysicalDeviceMemoryProperties mp{}; vkGetPhysicalDeviceMemoryProperties(gPhys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((typeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props) return i;
    std::printf("[FAIL] no memory type\n"); std::abort();
}

void createHostBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& buf, VkDeviceMemory& mem, const void* src) {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size; bi.usage = usage; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VK_CHECK(vkCreateBuffer(gDevice, &bi, nullptr, &buf));
    VkMemoryRequirements req{}; vkGetBufferMemoryRequirements(gDevice, buf, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK_CHECK(vkAllocateMemory(gDevice, &ai, nullptr, &mem));
    VK_CHECK(vkBindBufferMemory(gDevice, buf, mem, 0));
    if (usage & (VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT)) {
        static bool logged=false;
        if(!logged) {
            VkPhysicalDeviceMemoryProperties properties{};vkGetPhysicalDeviceMemoryProperties(gPhys,&properties);
            std::printf("[geometry] HOST_VISIBLE type=%u flags=0x%x heap=%u\n",ai.memoryTypeIndex,
                properties.memoryTypes[ai.memoryTypeIndex].propertyFlags,properties.memoryTypes[ai.memoryTypeIndex].heapIndex);
            logged=true;
        }
    }
    void* dst = nullptr; VK_CHECK(vkMapMemory(gDevice, mem, 0, size, 0, &dst));
    std::memcpy(dst, src, size_t(size)); vkUnmapMemory(gDevice, mem);
}

// Copy the last presented swapchain image into a host buffer and write a 24-bit
// BMP (swapchain is BGRA, BMP wants BGR — same byte order, drop alpha). No image
// library needed; convert BMP->PNG externally if desired.
void captureBMP(const char* path) {
    vkDeviceWaitIdle(gDevice);
    const uint32_t W = gSwapExtent.width, H = gSwapExtent.height;
    const VkDeviceSize sz = VkDeviceSize(W) * H * 4;

    VkBuffer buf = VK_NULL_HANDLE; VkDeviceMemory mem = VK_NULL_HANDLE;
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = sz; bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VK_CHECK(vkCreateBuffer(gDevice, &bi, nullptr, &buf));
    VkMemoryRequirements req{}; vkGetBufferMemoryRequirements(gDevice, buf, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK_CHECK(vkAllocateMemory(gDevice, &ai, nullptr, &mem));
    VK_CHECK(vkBindBufferMemory(gDevice, buf, mem, 0));

    VkCommandBufferAllocateInfo cba{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cba.commandPool = gCmdPool; cba.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; cba.commandBufferCount = 1;
    VkCommandBuffer cb; VK_CHECK(vkAllocateCommandBuffers(gDevice, &cba, &cb));
    VkCommandBufferBeginInfo cbi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(cb, &cbi));

    VkImage img = gSwapImages[gLastImageIndex];
    VkImageMemoryBarrier mb{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    mb.srcQueueFamilyIndex = mb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    mb.image = img; mb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    mb.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR; mb.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    mb.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT; mb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,0,nullptr,0,nullptr,1,&mb);

    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {W, H, 1};
    vkCmdCopyImageToBuffer(cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buf, 1, &region);

    mb.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL; mb.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    mb.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT; mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,0,nullptr,0,nullptr,1,&mb);

    VK_CHECK(vkEndCommandBuffer(cb));
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
    VK_CHECK(vkQueueSubmit(gQueue, 1, &si, VK_NULL_HANDLE)); vkQueueWaitIdle(gQueue);
    vkFreeCommandBuffers(gDevice, gCmdPool, 1, &cb);

    void* data = nullptr; VK_CHECK(vkMapMemory(gDevice, mem, 0, sz, 0, &data));
    const uint8_t* px = static_cast<const uint8_t*>(data);
    const uint32_t rowBytes = W * 3;
    const uint32_t pad = (4 - (rowBytes % 4)) % 4;
    const uint32_t dataSize = (rowBytes + pad) * H;
    const uint32_t fileSize = 54 + dataSize;
    if (FILE* fp = std::fopen(path, "wb")) {
        uint8_t hdr[54] = {0};
        hdr[0] = 'B'; hdr[1] = 'M';
        std::memcpy(&hdr[2], &fileSize, 4);
        uint32_t off = 54;  std::memcpy(&hdr[10], &off, 4);
        uint32_t ih = 40;   std::memcpy(&hdr[14], &ih, 4);
        std::memcpy(&hdr[18], &W, 4); std::memcpy(&hdr[22], &H, 4);
        uint16_t planes = 1; std::memcpy(&hdr[26], &planes, 2);
        uint16_t bpp = 24;   std::memcpy(&hdr[28], &bpp, 2);
        std::memcpy(&hdr[34], &dataSize, 4);
        std::fwrite(hdr, 1, 54, fp);
        std::vector<uint8_t> row(rowBytes + pad, 0);
        for (int y = int(H) - 1; y >= 0; --y) {       // BMP is bottom-up
            const uint8_t* s = px + size_t(y) * W * 4; // BGRA, top-down source
            for (uint32_t x = 0; x < W; ++x) {
                row[x*3 + 0] = s[x*4 + 0];             // B
                row[x*3 + 1] = s[x*4 + 1];             // G
                row[x*3 + 2] = s[x*4 + 2];             // R
            }
            std::fwrite(row.data(), 1, rowBytes + pad, fp);
        }
        std::fclose(fp);
        std::printf("[shot] wrote %s (%ux%u)\n", path, W, H);
    } else {
        std::printf("[shot] FAILED to open %s\n", path);
    }
    vkUnmapMemory(gDevice, mem);
    vkDestroyBuffer(gDevice, buf, nullptr);
    vkFreeMemory(gDevice, mem, nullptr);
}

void createCubeBuffers() {
    rme::Mesh cube = rme::makeCubeMesh();
    gIndexCount = uint32_t(cube.triangles.size() * 3);
    std::vector<uint32_t> idx; idx.reserve(gIndexCount);
    for (const auto& t : cube.triangles) { idx.push_back(t.a); idx.push_back(t.b); idx.push_back(t.c); }
    createDeviceBuffer(VkDeviceSize(cube.vertices.size() * sizeof(rme::Vertex)),
                     VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, gVertexBuffer, gVertexMemory, cube.vertices.data());
    createDeviceBuffer(VkDeviceSize(idx.size() * sizeof(uint32_t)),
                     VK_BUFFER_USAGE_INDEX_BUFFER_BIT, gIndexBuffer, gIndexMemory, idx.data());
    std::printf("[info] cube buffers: %zu verts, %u indices\n", cube.vertices.size(), gIndexCount);
}

// v1.0: build the mini level and import any CC0 models present in assets/, then
// upload the combined world mesh into the shared vertex/index buffers so the
// existing raster pipeline draws the whole playable room.
void buildLevel() {
    // Data-driven: load the scene file. Fall back to the built-in level + models
    // if the file is missing (see docs/SCENE_FORMAT.md).
    if(const char* scene=std::getenv("RME_SCENE")) gScenePath=scene;
    rme::SceneDocument document;
    if (rme::readSceneDocument(gScenePath,document) && rme::buildScene(document,gLevel) && !gLevel.renderMesh.vertices.empty()) {
        gSceneDocument=std::move(document);gHasSceneDocument=true;
        std::printf("[level] loaded %s: %zu verts, %zu colliders\n",gScenePath.c_str(),
                    gLevel.renderMesh.vertices.size(), gLevel.colliders.size());
        return;
    }
    std::printf("[level] scenes/mini.rmscene not found — using built-in mini level\n");
    gLevel = rme::buildMiniLevel();
    struct ModelSpec { const char* path; rme::Vec3 pos; float fit; rme::Color tint; };
    const ModelSpec specs[] = {
        { "assets/spot.obj",    { 1.5f, 0.0f, -3.0f}, 2.4f, {0.95f, 0.85f, 0.78f} },
        { "assets/suzanne.obj", {-3.5f, 0.0f,  2.5f}, 2.0f, {0.80f, 0.72f, 0.30f} },
        { "assets/teapot.obj",  { 3.5f, 0.0f, -2.0f}, 2.2f, {0.55f, 0.78f, 0.88f} },
    };
    for (const auto& sp : specs) {
        rme::Mesh mdl = rme::loadObj(sp.path);
        if (mdl.vertices.empty()) { std::printf("[level] %s missing, skipping\n", sp.path); continue; }
        gLevel.colliders.push_back(rme::appendModelOnFloor(gLevel.renderMesh, mdl, sp.pos, sp.fit, sp.tint));
    }
}

void createLevelBuffers() {
    const rme::Mesh& m = gLevel.renderMesh;
    gIndexCount = uint32_t(m.triangles.size() * 3);
    std::vector<uint32_t> idx; idx.reserve(gIndexCount);
    for (const auto& t : m.triangles) { idx.push_back(t.a); idx.push_back(t.b); idx.push_back(t.c); }
    createDeviceBuffer(VkDeviceSize(m.vertices.size() * sizeof(rme::Vertex)),
                     VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, gVertexBuffer, gVertexMemory, m.vertices.data());
    createDeviceBuffer(VkDeviceSize(idx.size() * sizeof(uint32_t)),
                     VK_BUFFER_USAGE_INDEX_BUFFER_BIT, gIndexBuffer, gIndexMemory, idx.data());
    std::printf("[info] level buffers: %zu verts, %u indices, %zu colliders\n",
                m.vertices.size(), gIndexCount, gLevel.colliders.size());
}

// Upload the blocky humanoid avatar to its own buffers (drawn at the player
// transform in third person).
void createAvatarBuffers() {
    rme::Mesh m = rme::makeMannequin();
    gAvatarIndexCount = uint32_t(m.triangles.size() * 3);
    std::vector<uint32_t> idx; idx.reserve(gAvatarIndexCount);
    for (const auto& t : m.triangles) { idx.push_back(t.a); idx.push_back(t.b); idx.push_back(t.c); }
    createDeviceBuffer(VkDeviceSize(m.vertices.size() * sizeof(rme::Vertex)),
                     VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, gAvatarVB, gAvatarVM, m.vertices.data());
    createDeviceBuffer(VkDeviceSize(idx.size() * sizeof(uint32_t)),
                     VK_BUFFER_USAGE_INDEX_BUFFER_BIT, gAvatarIB, gAvatarIM, idx.data());
    std::printf("[info] avatar (mannequin): %zu verts, %u indices\n", m.vertices.size(), gAvatarIndexCount);
}

void createImage2D(uint32_t w, uint32_t h, VkFormat fmt, VkSampleCountFlagBits samples,
                   VkImageUsageFlags usage, VkImageAspectFlags aspect,
                   VkImage& img, VkDeviceMemory& mem, VkImageView& view) {
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = fmt; ii.extent = {w, h, 1};
    ii.mipLevels = 1; ii.arrayLayers = 1; ii.samples = samples;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL; ii.usage = usage; ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VK_CHECK(vkCreateImage(gDevice, &ii, nullptr, &img));
    VkMemoryRequirements req{}; vkGetImageMemoryRequirements(gDevice, img, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK_CHECK(vkAllocateMemory(gDevice, &ai, nullptr, &mem));
    VK_CHECK(vkBindImageMemory(gDevice, img, mem, 0));
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = fmt;
    vi.subresourceRange = {aspect, 0, 1, 0, 1};
    VK_CHECK(vkCreateImageView(gDevice, &vi, nullptr, &view));
}

void createSwapchain() {
    VkSurfaceCapabilitiesKHR caps{}; vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gPhys, gSurface, &caps);
    gSwapExtent = caps.currentExtent.width != UINT32_MAX ? caps.currentExtent : VkExtent2D{gWidth, gHeight};
    uint32_t imageCount = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && imageCount > caps.maxImageCount) imageCount = caps.maxImageCount;
    VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    ci.surface = gSurface; ci.minImageCount = imageCount;
    ci.imageFormat = gSwapFormat; ci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    ci.imageExtent = gSwapExtent; ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;  // TRANSFER_SRC: screenshot capture
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform; ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    // Default FIFO (vsync). RME_VSYNC=0 prefers MAILBOX/IMMEDIATE for
    // throughput measurements. Present scheduling and buffering affect CPU FPS;
    // use GPU timestamps to distinguish rendering cost from presentation waits.
    VkPresentModeKHR present = VK_PRESENT_MODE_FIFO_KHR;
    if (const char* v = std::getenv("RME_VSYNC"); v && v[0] == '0') {
        uint32_t pm = 0; vkGetPhysicalDeviceSurfacePresentModesKHR(gPhys, gSurface, &pm, nullptr);
        std::vector<VkPresentModeKHR> modes(pm); vkGetPhysicalDeviceSurfacePresentModesKHR(gPhys, gSurface, &pm, modes.data());
        for (auto m : modes) if (m == VK_PRESENT_MODE_MAILBOX_KHR) present = m;
        if (present == VK_PRESENT_MODE_FIFO_KHR)
            for (auto m : modes) if (m == VK_PRESENT_MODE_IMMEDIATE_KHR) present = m;
        std::printf("[info] present mode: %s\n", present == VK_PRESENT_MODE_MAILBOX_KHR ? "MAILBOX" :
                    present == VK_PRESENT_MODE_IMMEDIATE_KHR ? "IMMEDIATE" : "FIFO (no uncapped mode available)");
    }
    ci.presentMode = present; ci.clipped = VK_TRUE;
    VK_CHECK(vkCreateSwapchainKHR(gDevice, &ci, nullptr, &gSwapchain));
    uint32_t n = 0; vkGetSwapchainImagesKHR(gDevice, gSwapchain, &n, nullptr);
    gSwapImages.resize(n); vkGetSwapchainImagesKHR(gDevice, gSwapchain, &n, gSwapImages.data());
    gSwapViews.resize(n);
    for (uint32_t i = 0; i < n; ++i) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = gSwapImages[i]; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = gSwapFormat;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VK_CHECK(vkCreateImageView(gDevice, &vi, nullptr, &gSwapViews[i]));
    }
    gRenderDone.resize(n);
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (uint32_t i = 0; i < n; ++i) VK_CHECK(vkCreateSemaphore(gDevice, &si, nullptr, &gRenderDone[i]));
}

void createMsaaAndDepth() {
    // MSAA color is now HDR (so the scene can carry values > 1 into bloom).
    createImage2D(gSwapExtent.width, gSwapExtent.height, kHdrFormat, gSamples,
                  VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                  gMsaaImage, gMsaaMemory, gMsaaView);
    createImage2D(gSwapExtent.width, gSwapExtent.height, kDepthFormat, gSamples,
                  VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT,
                  gDepthImage, gDepthMemory, gDepthView);
    // HDR scene resolve target (sampled by bloom + composite).
    createImage2D(gSwapExtent.width, gSwapExtent.height, kHdrFormat, VK_SAMPLE_COUNT_1_BIT,
                  VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                  VK_IMAGE_ASPECT_COLOR_BIT, gSceneImg, gSceneMem, gSceneView);
    // Half-res ping-pong bloom targets.
    gBloomExtent = { std::max(1u, gSwapExtent.width / 2), std::max(1u, gSwapExtent.height / 2) };
    for (int i = 0; i < 2; ++i)
        createImage2D(gBloomExtent.width, gBloomExtent.height, kHdrFormat, VK_SAMPLE_COUNT_1_BIT,
                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                      VK_IMAGE_ASPECT_COLOR_BIT, gBloomImg[i], gBloomMem[i], gBloomView[i]);
}

void createRenderPass() {
    VkAttachmentDescription msaa{};
    msaa.format = kHdrFormat; msaa.samples = gSamples;
    msaa.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; msaa.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    msaa.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; msaa.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    msaa.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; msaa.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentDescription depth{};
    depth.format = kDepthFormat; depth.samples = gSamples;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; depth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL; depth.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentDescription resolve{};
    resolve.format = kHdrFormat; resolve.samples = VK_SAMPLE_COUNT_1_BIT;
    resolve.loadOp = gSamples==VK_SAMPLE_COUNT_1_BIT?VK_ATTACHMENT_LOAD_OP_CLEAR:VK_ATTACHMENT_LOAD_OP_DONT_CARE; resolve.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    resolve.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; resolve.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    resolve.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; resolve.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentReference colorRef{gSamples==VK_SAMPLE_COUNT_1_BIT?2u:0u, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference depthRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkAttachmentReference resolveRef{2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};

    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1; sub.pColorAttachments = &colorRef;
    sub.pResolveAttachments = gSamples==VK_SAMPLE_COUNT_1_BIT?nullptr:&resolveRef; sub.pDepthStencilAttachment = &depthRef;

    VkAttachmentDescription atts[3] = {msaa, depth, resolve};
    VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ci.attachmentCount = 3; ci.pAttachments = atts;
    ci.subpassCount = 1; ci.pSubpasses = &sub;
    ci.dependencyCount = 0; ci.pDependencies = nullptr; // FrameGraph/RHI barriers
    VK_CHECK(vkCreateRenderPass(gDevice, &ci, nullptr, &gRenderPass));

    // --- Bloom pass: one HDR color attachment, becomes shader-readable. ---
    {
        VkAttachmentDescription a{};
        a.format = kHdrFormat; a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; a.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkAttachmentReference r{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription s{}; s.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        s.colorAttachmentCount = 1; s.pColorAttachments = &r;
        VkRenderPassCreateInfo rci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rci.attachmentCount = 1; rci.pAttachments = &a; rci.subpassCount = 1; rci.pSubpasses = &s;
        rci.dependencyCount = 0; rci.pDependencies = nullptr; // FrameGraph/RHI barriers
        VK_CHECK(vkCreateRenderPass(gDevice, &rci, nullptr, &gBloomPass));
    }

    // --- Composite pass: swapchain color, presented. ---
    {
        VkAttachmentDescription a{};
        a.format = gSwapFormat; a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; a.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkAttachmentReference r{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription s{}; s.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        s.colorAttachmentCount = 1; s.pColorAttachments = &r;
        VkRenderPassCreateInfo rci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rci.attachmentCount = 1; rci.pAttachments = &a; rci.subpassCount = 1; rci.pSubpasses = &s;
        rci.dependencyCount = 0; rci.pDependencies = nullptr; // FrameGraph/RHI barriers
        VK_CHECK(vkCreateRenderPass(gDevice, &rci, nullptr, &gCompositePass));
    }
}

void createFramebuffers() {
    // Scene framebuffer: MSAA(HDR) + depth resolving into the HDR scene image.
    {
        VkImageView atts[3] = {gMsaaView, gDepthView, gSceneView};
        VkFramebufferCreateInfo ci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        ci.renderPass = gRenderPass; ci.attachmentCount = 3; ci.pAttachments = atts;
        ci.width = gSwapExtent.width; ci.height = gSwapExtent.height; ci.layers = 1;
        VK_CHECK(vkCreateFramebuffer(gDevice, &ci, nullptr, &gSceneFB));
    }
    // Bloom ping-pong framebuffers (half res).
    for (int i = 0; i < 2; ++i) {
        VkFramebufferCreateInfo ci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        ci.renderPass = gBloomPass; ci.attachmentCount = 1; ci.pAttachments = &gBloomView[i];
        ci.width = gBloomExtent.width; ci.height = gBloomExtent.height; ci.layers = 1;
        VK_CHECK(vkCreateFramebuffer(gDevice, &ci, nullptr, &gBloomFB[i]));
    }
    // Composite framebuffers: one per swapchain image.
    gFramebuffers.resize(gSwapViews.size());
    for (size_t i = 0; i < gSwapViews.size(); ++i) {
        VkFramebufferCreateInfo ci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        ci.renderPass = gCompositePass; ci.attachmentCount = 1; ci.pAttachments = &gSwapViews[i];
        ci.width = gSwapExtent.width; ci.height = gSwapExtent.height; ci.layers = 1;
        VK_CHECK(vkCreateFramebuffer(gDevice, &ci, nullptr, &gFramebuffers[i]));
    }
}

VkShaderModule loadShader(const char* path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) { std::printf("[FAIL] cannot open %s\n", path); std::abort(); }
    size_t sz = size_t(f.tellg()); f.seekg(0);
    std::vector<char> buf(sz); f.read(buf.data(), sz);
    VkShaderModuleCreateInfo ci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    ci.codeSize = sz; ci.pCode = reinterpret_cast<const uint32_t*>(buf.data());
    VkShaderModule m; VK_CHECK(vkCreateShaderModule(gDevice, &ci, nullptr, &m)); return m;
}

void createShadowResources() {
    // Depth-only image rendered from the light, then sampled in the lit pass.
    createImage2D(kShadowDim, kShadowDim, VK_FORMAT_D32_SFLOAT, VK_SAMPLE_COUNT_1_BIT,
                  VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                  VK_IMAGE_ASPECT_DEPTH_BIT, gShadowImage, gShadowMem, gShadowView);

    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    sci.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;   // outside the map = fully lit
    VK_CHECK(vkCreateSampler(gDevice, &sci, nullptr, &gShadowSampler));

    // Depth-only render pass.
    VkAttachmentDescription d{};
    d.format = VK_FORMAT_D32_SFLOAT; d.samples = VK_SAMPLE_COUNT_1_BIT;
    d.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; d.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    d.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; d.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    d.initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL; d.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    VkAttachmentReference dref{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.pDepthStencilAttachment = &dref;
    VkRenderPassCreateInfo rci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rci.attachmentCount = 1; rci.pAttachments = &d;
    rci.subpassCount = 1; rci.pSubpasses = &sub;
    rci.dependencyCount = 0; rci.pDependencies = nullptr; // FrameGraph/RHI barriers
    VK_CHECK(vkCreateRenderPass(gDevice, &rci, nullptr, &gShadowPass));

    VkFramebufferCreateInfo fci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fci.renderPass = gShadowPass; fci.attachmentCount = 1; fci.pAttachments = &gShadowView;
    fci.width = kShadowDim; fci.height = kShadowDim; fci.layers = 1;
    VK_CHECK(vkCreateFramebuffer(gDevice, &fci, nullptr, &gShadowFB));

    // Depth-only pipeline (vertex stage only; position attribute only).
    VkShaderModule vert = loadShader("shaders/shadow.vert.spv");
    VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    stage.stage = VK_SHADER_STAGE_VERTEX_BIT; stage.module = vert; stage.pName = "main";

    VkVertexInputBindingDescription bind{0, sizeof(rme::Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attr{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(rme::Vertex, position)};
    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vin.vertexBindingDescriptionCount = 1; vin.pVertexBindingDescriptions = &bind;
    vin.vertexAttributeDescriptionCount = 1; vin.pVertexAttributeDescriptions = &attr;

    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
    rs.depthBiasEnable = VK_TRUE; rs.depthBiasConstantFactor = 2.0f; rs.depthBiasSlopeFactor = 3.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo dss{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    dss.depthTestEnable = VK_TRUE; dss.depthWriteEnable = VK_TRUE; dss.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendStateCreateInfo cbs{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cbs.attachmentCount = 0;   // depth only
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynState{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynState.dynamicStateCount = 2; dynState.pDynamicStates = dyn;

    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ShadowPush)};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pcr;
    VK_CHECK(vkCreatePipelineLayout(gDevice, &pl, nullptr, &gShadowPipeLayout));

    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.stageCount = 1; gp.pStages = &stage;
    gp.pVertexInputState = &vin; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
    gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &dss;
    gp.pColorBlendState = &cbs; gp.pDynamicState = &dynState;
    gp.layout = gShadowPipeLayout; gp.renderPass = gShadowPass; gp.subpass = 0;
    VK_CHECK(vkCreateGraphicsPipelines(gDevice, VK_NULL_HANDLE, 1, &gp, nullptr, &gShadowPipeline));
    vkDestroyShaderModule(gDevice, vert, nullptr);
    // Initialize an all-lit fallback once, independently of the shadow toggle.
    VkCommandBufferAllocateInfo initialize{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    initialize.commandPool=gCmdPool;initialize.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;initialize.commandBufferCount=1;
    VkCommandBuffer clearCmd;VK_CHECK(vkAllocateCommandBuffers(gDevice,&initialize,&clearCmd));
    VkCommandBufferBeginInfo clearBegin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};clearBegin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(clearCmd,&clearBegin));
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};barrier.image=gShadowImage;
    barrier.subresourceRange={VK_IMAGE_ASPECT_DEPTH_BIT,0,1,0,1};barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    barrier.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(clearCmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
    VkClearDepthStencilValue clearDepth{1,0};vkCmdClearDepthStencilImage(clearCmd,gShadowImage,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&clearDepth,1,&barrier.subresourceRange);
    barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(clearCmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
    VK_CHECK(vkEndCommandBuffer(clearCmd));VkSubmitInfo clearSubmit{VK_STRUCTURE_TYPE_SUBMIT_INFO};clearSubmit.commandBufferCount=1;clearSubmit.pCommandBuffers=&clearCmd;
    VK_CHECK(vkQueueSubmit(gQueue,1,&clearSubmit,VK_NULL_HANDLE));VK_CHECK(vkQueueWaitIdle(gQueue));vkFreeCommandBuffers(gDevice,gCmdPool,1,&clearCmd);
    std::printf("[info] shadow map ready: %ux%u depth (D32)\n", kShadowDim, kShadowDim);
}

void createAlbedoTexture() {
    // Procedural albedo: checker + UV grid lines + "RME" label, so UV mapping
    // is obvious on the model. (A real PNG could be loaded here via stb_image.)
    constexpr int TW = 256, TH = 256;
    rme::Image tex(TW, TH, {0.0f, 0.0f, 0.0f, 1.0f});
    for (int y = 0; y < TH; ++y)
        for (int x = 0; x < TW; ++x) {
            bool c = ((x / 32) + (y / 32)) & 1;
            rme::Color col = c ? rme::Color{0.78f, 0.45f, 0.32f, 1.0f}   // terracotta
                               : rme::Color{0.22f, 0.30f, 0.42f, 1.0f};  // slate
            tex.setPixel(x, y, col);
        }
    for (int i = 0; i <= TW; i += 32) { tex.fillRect(i ? i-1 : 0, 0, 1, TH, {0.85f,0.88f,0.92f,1}); tex.fillRect(0, i ? i-1 : 0, TW, 1, {0.85f,0.88f,0.92f,1}); }
    rme::drawText(tex, 96, 118, "RME", {0.97f,0.97f,0.99f,1}, 4);

    std::vector<uint8_t> rgba; tex.toRGBA8(rgba);

    // Linear host-visible image (small texture; same approach as the HUD).
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent = {TW, TH, 1}; ii.mipLevels = 1; ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_LINEAR;
    ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT; ii.initialLayout = VK_IMAGE_LAYOUT_PREINITIALIZED;
    VK_CHECK(vkCreateImage(gDevice, &ii, nullptr, &gAlbedoImage));
    VkMemoryRequirements req{}; vkGetImageMemoryRequirements(gDevice, gAlbedoImage, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK_CHECK(vkAllocateMemory(gDevice, &ai, nullptr, &gAlbedoMem));
    VK_CHECK(vkBindImageMemory(gDevice, gAlbedoImage, gAlbedoMem, 0));
    VkImageSubresource sr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0};
    VkSubresourceLayout sl{}; vkGetImageSubresourceLayout(gDevice, gAlbedoImage, &sr, &sl);
    void* dst = nullptr; VK_CHECK(vkMapMemory(gDevice, gAlbedoMem, 0, req.size, 0, &dst));
    for (int y = 0; y < TH; ++y)
        std::memcpy(static_cast<uint8_t*>(dst) + size_t(y)*sl.rowPitch, rgba.data() + size_t(y)*TW*4, size_t(TW)*4);
    vkUnmapMemory(gDevice, gAlbedoMem);

    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = gAlbedoImage; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = VK_FORMAT_R8G8B8A8_UNORM;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VK_CHECK(vkCreateImageView(gDevice, &vi, nullptr, &gAlbedoView));

    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = VK_FILTER_LINEAR; sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR; sci.maxLod = VK_LOD_CLAMP_NONE;  // trilinear (use the mip chain)
    VK_CHECK(vkCreateSampler(gDevice, &sci, nullptr, &gAlbedoSampler));

    // set 0: binding 0 = albedo, binding 1 = shadow depth map, binding 2 = lightmap (cel/Genshin).
    VkDescriptorSetLayoutBinding b[3]{
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 3; li.pBindings = b;
    VK_CHECK(vkCreateDescriptorSetLayout(gDevice, &li, nullptr, &gAlbedoSetLayout));
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 1; pi.poolSizeCount = 1; pi.pPoolSizes = &ps;
    VK_CHECK(vkCreateDescriptorPool(gDevice, &pi, nullptr, &gAlbedoPool));
    VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    da.descriptorPool = gAlbedoPool; da.descriptorSetCount = 1; da.pSetLayouts = &gAlbedoSetLayout;
    VK_CHECK(vkAllocateDescriptorSets(gDevice, &da, &gAlbedoSet));
    VkDescriptorImageInfo dii{gAlbedoSampler, gAlbedoView, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo dsi{gShadowSampler, gShadowView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w[3]{};
    w[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w[0].dstSet = gAlbedoSet; w[0].dstBinding = 0;
    w[0].descriptorCount = 1; w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[0].pImageInfo = &dii;
    w[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w[1].dstSet = gAlbedoSet; w[1].dstBinding = 1;
    w[1].descriptorCount = 1; w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[1].pImageInfo = &dsi;
    w[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w[2].dstSet = gAlbedoSet; w[2].dstBinding = 2;
    w[2].descriptorCount = 1; w[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[2].pImageInfo = &dii; // dummy (level mesh ignores it)
    vkUpdateDescriptorSets(gDevice, 3, w, 0, nullptr);

    // PREINITIALIZED -> GENERAL one-shot.
    VkCommandBufferAllocateInfo cba{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cba.commandPool = gCmdPool; cba.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; cba.commandBufferCount = 1;
    VkCommandBuffer cb; VK_CHECK(vkAllocateCommandBuffers(gDevice, &cba, &cb));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(cb, &bi));
    VkImageMemoryBarrier mb{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    mb.oldLayout = VK_IMAGE_LAYOUT_PREINITIALIZED; mb.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    mb.srcQueueFamilyIndex = mb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    mb.image = gAlbedoImage; mb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    mb.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0,0,nullptr,0,nullptr,1,&mb);
    VK_CHECK(vkEndCommandBuffer(cb));
    VkSubmitInfo si2{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si2.commandBufferCount = 1; si2.pCommandBuffers = &cb;
    VK_CHECK(vkQueueSubmit(gQueue, 1, &si2, VK_NULL_HANDLE)); vkQueueWaitIdle(gQueue);
    vkFreeCommandBuffers(gDevice, gCmdPool, 1, &cb);
    std::printf("[info] albedo texture ready: %dx%d (mode 5 = textured)\n", TW, TH);
}

// Create a sampled GPU texture from RGBA8 pixels. Staging upload to an
// OPTIMAL-tiled device-local image supports efficient sampling and mip blits.
// Color-space selection below, not tiling, controls diffuse linearization.
void createSampledImage(const std::vector<uint8_t>& rgba, int w, int h,
                        VkImage& img, VkDeviceMemory& mem, VkImageView& view, bool srgb) {
    // sRGB color textures (e.g. Genshin diffuse) must be linearized on sample so
    // the linear scene + Reinhard/gamma composite is correct; data maps (LightMap,
    // GTA) stay UNORM. Wrong choice = washed-out / desaturated.
    const VkFormat fmt = srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    // 1. Staging buffer (host-visible) holding the pixels.
    VkBuffer staging; VkDeviceMemory stagingMem;
    createHostBuffer(VkDeviceSize(rgba.size()), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, staging, stagingMem, rgba.data());

    // 2. Device-local OPTIMAL image with a full mip chain for stable minification.
    const uint32_t mipLevels = uint32_t(std::floor(std::log2(double(std::max(w, h))))) + 1;
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = fmt;
    ii.extent = {uint32_t(w), uint32_t(h), 1}; ii.mipLevels = mipLevels; ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VK_CHECK(vkCreateImage(gDevice, &ii, nullptr, &img));
    VkMemoryRequirements req{}; vkGetImageMemoryRequirements(gDevice, img, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    VK_CHECK(vkAllocateMemory(gDevice, &ai, nullptr, &mem));
    VK_CHECK(vkBindImageMemory(gDevice, img, mem, 0));

    // 3. Copy mip 0, then blit-generate the mip chain, then all -> GENERAL.
    VkCommandBufferAllocateInfo cba{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cba.commandPool = gCmdPool; cba.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; cba.commandBufferCount = 1;
    VkCommandBuffer cb; VK_CHECK(vkAllocateCommandBuffers(gDevice, &cba, &cb));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(cb, &bi));
    auto barrier = [&](uint32_t mip, uint32_t count, VkImageLayout o, VkImageLayout n,
                       VkAccessFlags sa, VkAccessFlags da, VkPipelineStageFlags ss, VkPipelineStageFlags ds) {
        VkImageMemoryBarrier mb{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        mb.oldLayout = o; mb.newLayout = n;
        mb.srcQueueFamilyIndex = mb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        mb.image = img; mb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mip, count, 0, 1};
        mb.srcAccessMask = sa; mb.dstAccessMask = da;
        vkCmdPipelineBarrier(cb, ss, ds, 0, 0, nullptr, 0, nullptr, 1, &mb);
    };
    // all levels UNDEFINED -> TRANSFER_DST, then copy into mip 0
    barrier(0, mipLevels, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy cp{};
    cp.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    cp.imageExtent = {uint32_t(w), uint32_t(h), 1};
    vkCmdCopyBufferToImage(cb, staging, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cp);
    // blit mip i-1 -> i (halving), promoting source levels to GENERAL as we finish them
    int32_t mw = w, mh = h;
    for (uint32_t i = 1; i < mipLevels; ++i) {
        barrier(i - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        int32_t nw = std::max(mw / 2, 1), nh = std::max(mh / 2, 1);
        VkImageBlit blit{};
        blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i - 1, 0, 1};
        blit.srcOffsets[1] = {mw, mh, 1};
        blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, i, 0, 1};
        blit.dstOffsets[1] = {nw, nh, 1};
        vkCmdBlitImage(cb, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       1, &blit, VK_FILTER_LINEAR);
        barrier(i - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
                VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        mw = nw; mh = nh;
    }
    // last level is still TRANSFER_DST -> GENERAL
    barrier(mipLevels - 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    VK_CHECK(vkEndCommandBuffer(cb));
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si.commandBufferCount = 1; si.pCommandBuffers = &cb;
    VK_CHECK(vkQueueSubmit(gQueue, 1, &si, VK_NULL_HANDLE)); vkQueueWaitIdle(gQueue);
    vkFreeCommandBuffers(gDevice, gCmdPool, 1, &cb);
    vkDestroyBuffer(gDevice, staging, nullptr); vkFreeMemory(gDevice, stagingMem, nullptr);

    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = img; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = fmt;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mipLevels, 0, 1};
    VK_CHECK(vkCreateImageView(gDevice, &vi, nullptr, &view));
}

// Build GPU textured props from the scene's prop placements (Godot-style: each
// material surface gets its own texture descriptor set, drawn separately).
void createProps() {
    if (gLevel.props.empty()) return;
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 512};   // 3 samplers/set (albedo+shadow+lightmap)
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 128; pi.poolSizeCount = 1; pi.pPoolSizes = &ps;
    VK_CHECK(vkCreateDescriptorPool(gDevice, &pi, nullptr, &gPropPool));

    // White fallback for untextured materials; dark fallback for tires.
    { std::vector<uint8_t> w(2*2*4, 255); createSampledImage(w, 2, 2, gWhiteImg, gWhiteMem, gWhiteView); }
    { std::vector<uint8_t> t(2*2*4); for (size_t i=0;i<t.size();i+=4){t[i]=t[i+1]=t[i+2]=18;t[i+3]=255;}
      createSampledImage(t, 2, 2, gTireImg, gTireMem, gTireView); }

    auto lower = [](std::string s){ for (char& c : s) c = char(std::tolower((unsigned char)c)); return s; };

    for (const auto& pp : gLevel.props) {
        rme::ImportedModel m = pp.gimi ? rme::loadGimi(pp.dff) : rme::loadDffModel(pp.dff);
        if (m.mesh.vertices.empty()) { std::printf("[prop] %s empty, skipping\n", pp.dff.c_str()); continue; }

        // Optional Y rotation so an imported model faces the right way.
        if (pp.yaw != 0.0f) {
            float cy = std::cos(pp.yaw), sy = std::sin(pp.yaw);
            for (auto& v : m.mesh.vertices) {
                float x = v.position.x, z = v.position.z;
                v.position.x = cy*x + sy*z; v.position.z = -sy*x + cy*z;
                float nx = v.normal.x, nz = v.normal.z;
                v.normal.x = cy*nx + sy*nz; v.normal.z = -sy*nx + cy*nz;
            }
        }

        // Attach wheels at the car's "wheel" dummy frames, instancing the sibling
        // wheel model (GTA cars carry only wheel dummies; the wheel mesh is separate).
        if (!pp.gimi) {
            std::string dir = pp.dff.substr(0, pp.dff.find_last_of("/\\") + 1);
            rme::ImportedModel wheel = rme::loadDffModel(dir + "wheels.dff", "wheel_classic_l0");  // one stock wheel (high-LOD)
            if (wheel.mesh.vertices.empty()) wheel = rme::loadDffModel(dir + "nowheel.DFF");
            int nw = 0;
            if (!wheel.mesh.vertices.empty()) {
                rme::AABB wb = rme::meshAABB(wheel.mesh);
                rme::Vec3 wc = (wb.mn + wb.mx) * 0.5f;
                float wr = std::max(wb.mx.y - wb.mn.y, wb.mx.z - wb.mn.z) * 0.5f;
                float ws = (wr > 1e-4f) ? 0.34f / wr : 1.0f;   // target ~0.34u wheel radius
                for (const auto& fr : m.frames) {
                    std::string ln = fr.name; for (char& c : ln) c = char(std::tolower((unsigned char)c));
                    if (ln.find("wheel") == std::string::npos) continue;
                    uint32_t base = uint32_t(m.mesh.vertices.size());
                    for (auto v : wheel.mesh.vertices) {
                        rme::Vec3 p = (v.position - wc) * ws;            // centered + scaled (Y-up)
                        rme::Vec3 pz{ p.x, -p.z, p.y };                  // Y-up -> Z-up
                        rme::Vec3 wz = fr.rx*pz.x + fr.ry*pz.y + fr.rz*pz.z + fr.pos;  // dummy world (Z-up)
                        v.position = { wz.x, wz.z, -wz.y };              // Z-up -> Y-up
                        // rotate the normal too (no translation)
                        rme::Vec3 n = v.normal, nz{ n.x, -n.z, n.y };
                        rme::Vec3 nw = fr.rx*nz.x + fr.ry*nz.y + fr.rz*nz.z;
                        v.normal = { nw.x, nw.z, -nw.y };
                        m.mesh.vertices.push_back(v);
                    }
                    // keep the wheel's own surfaces (rim / tread) + texture names (T_Wheel_*).
                    for (const auto& wsf : wheel.surfaces) {
                        uint32_t first = uint32_t(m.mesh.triangles.size()) * 3;
                        uint32_t t0 = wsf.firstIndex / 3, tn = wsf.indexCount / 3;
                        for (uint32_t k = t0; k < t0 + tn && k < wheel.mesh.triangles.size(); ++k) {
                            const auto& t = wheel.mesh.triangles[k];
                            m.mesh.triangles.push_back({ t.a + base, t.b + base, t.c + base, 0 });
                        }
                        m.surfaces.push_back({ first, wsf.indexCount, wsf.texture });
                    }
                    ++nw;
                }
            }
            std::printf("[prop] %s: %d wheels attached at dummies\n", pp.dff.c_str(), nw);
        }

        // Fit to size + drop on floor (same transform as appendModelOnFloor), in place.
        rme::AABB b = rme::meshAABB(m.mesh);
        rme::Vec3 size = b.mx - b.mn;
        float maxDim = std::max(size.x, std::max(size.y, size.z));
        float s = (maxDim > 1e-6f) ? pp.fit / maxDim : 1.0f;
        rme::Vec3 ctr = (b.mn + b.mx) * 0.5f;
        float bottom = (b.mn.y - ctr.y) * s;
        rme::Vec3 trans{ pp.pos.x, gLevel.floorY - bottom, pp.pos.z };
        for (auto& v : m.mesh.vertices) v.position = (v.position - ctr) * s + trans;
        if (pp.solid) {
            // Prefer the sibling .col collision boxes; fall back to the mesh bounds.
            std::string colPath = pp.dff.substr(0, pp.dff.find_last_of('.')) + ".col";
            std::vector<rme::AABB> cols = rme::loadCol(colPath);
            if (cols.empty()) cols.push_back(b);
            for (const auto& cb : cols)
                gLevel.colliders.push_back({ (cb.mn - ctr)*s + trans, (cb.mx - ctr)*s + trans });
        }

        std::vector<rme::TxdTexture> texs;
        if (pp.gimi) {
            // GIMI: each surface names a diffuse + a LightMap .dds (relative to the .ini); BC7-decode both.
            std::string d2 = pp.dff.substr(0, pp.dff.find_last_of("/\\") + 1);
            for (const auto& surf : m.surfaces)
            for (const std::string* nm : { &surf.texture, &surf.lightmap }) {
                if (nm->empty()) continue;
                bool have = false; for (auto& t : texs) if (t.name == *nm) { have = true; break; }
                if (have) continue;
                rme::TxdTexture t = rme::loadDds(d2 + *nm);
                if (!t.rgba.empty()) { t.name = *nm; texs.push_back(std::move(t)); }
            }
        } else {
            texs = rme::loadTxd(pp.txd);
            {   // also load a sibling wheels.TXD so wheel materials (T_Wheel_*) get real textures
                std::string d2 = pp.dff.substr(0, pp.dff.find_last_of("/\\") + 1);
                auto wtx = rme::loadTxd(d2 + "wheels.TXD");
                if (wtx.empty()) wtx = rme::loadTxd(d2 + "wheels.txd");
                for (auto& t : wtx) texs.push_back(std::move(t));
            }
        }

        GpuProp prop;
        prop.metallic = pp.metallic; prop.roughness = pp.roughness;
        prop.toon = pp.gimi;
        std::vector<uint32_t> idx; idx.reserve(m.mesh.triangles.size()*3);
        for (const auto& t : m.mesh.triangles) { idx.push_back(t.a); idx.push_back(t.b); idx.push_back(t.c); }
        prop.indexCount = uint32_t(idx.size());
        createDeviceBuffer(VkDeviceSize(m.mesh.vertices.size()*sizeof(rme::Vertex)),
                         VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, prop.vb, prop.vm, m.mesh.vertices.data());
        createDeviceBuffer(VkDeviceSize(idx.size()*sizeof(uint32_t)),
                         VK_BUFFER_USAGE_INDEX_BUFFER_BIT, prop.ib, prop.im, idx.data());

        std::vector<std::pair<std::string, VkDescriptorSet>> setByTex;   // dedup per texture name
        for (const auto& surf : m.surfaces) {
            VkDescriptorSet set = VK_NULL_HANDLE;
            std::string key = lower(surf.texture);
            for (auto& kv : setByTex) if (kv.first == key) { set = kv.second; break; }
            // Per-surface material: wheels (rim/tire), then chrome/glass by material color.
            bool isWheel = key.find("wheel") != std::string::npos;
            bool isTread = key.find("tread") != std::string::npos || key.find("tyre") != std::string::npos || key.find("tire") != std::string::npos;
            float met  = -1.0f, rgh = -1.0f;
            if (isWheel) {
                met = isTread ? 0.0f : 0.75f;
                rgh = isTread ? 0.92f : 0.28f;
            } else {
                const rme::Color& mc = surf.color;
                float mx = std::max(mc.r, std::max(mc.g, mc.b));
                float mn = std::min(mc.r, std::min(mc.g, mc.b));
                float sat = (mx > 1e-3f) ? (mx - mn) / mx : 0.0f;
                if (mc.b > mc.r + 0.10f) { met = 0.0f;  rgh = 0.06f; }                 // glass: bluish/cyan, very glossy
                else if (sat < 0.15f && mx > 0.30f && mx < 0.88f) { met = 0.9f; rgh = 0.15f; }  // chrome: gray (not white)
                else if (key.empty() && sat < 0.20f) { met = 0.8f; rgh = 0.25f; }  // untextured trim/brake/hub: dark metal, not a flat-black void
            }
            if (set == VK_NULL_HANDLE) {
                // Upload (or reuse fallback for) a named texture from texs.
                auto viewFor = [&](const std::string& name, VkImageView fallback, bool srgb) -> VkImageView {
                    if (name.empty()) return fallback;
                    std::string k = lower(name);
                    for (const auto& tx : texs)
                        if (!tx.rgba.empty() && lower(tx.name) == k) {
                            VkImage ti; VkDeviceMemory tm; VkImageView tv;
                            createSampledImage(tx.rgba, tx.width, tx.height, ti, tm, tv, srgb);
                            prop.texImgs.push_back(ti); prop.texMems.push_back(tm); prop.texViews.push_back(tv);
                            return tv;
                        }
                    return fallback;
                };
                // GIMI diffuse is sRGB (linearize on sample); LightMap is data (UNORM).
                VkImageView texView = viewFor(surf.texture, isWheel ? gTireView : gWhiteView, pp.gimi);
                VkImageView lmView  = viewFor(surf.lightmap, gWhiteView, false);   // LightMap data; white = AO 1.0
                VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
                da.descriptorPool = gPropPool; da.descriptorSetCount = 1; da.pSetLayouts = &gAlbedoSetLayout;
                VK_CHECK(vkAllocateDescriptorSets(gDevice, &da, &set));
                VkDescriptorImageInfo a {gAlbedoSampler, texView, VK_IMAGE_LAYOUT_GENERAL};
                VkDescriptorImageInfo sh{gShadowSampler, gShadowView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
                VkDescriptorImageInfo lm{gAlbedoSampler, lmView, VK_IMAGE_LAYOUT_GENERAL};
                VkWriteDescriptorSet w[3]{};
                w[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w[0].dstSet=set; w[0].dstBinding=0; w[0].descriptorCount=1;
                w[0].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[0].pImageInfo=&a;
                w[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w[1].dstSet=set; w[1].dstBinding=1; w[1].descriptorCount=1;
                w[1].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[1].pImageInfo=&sh;
                w[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w[2].dstSet=set; w[2].dstBinding=2; w[2].descriptorCount=1;
                w[2].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[2].pImageInfo=&lm;
                vkUpdateDescriptorSets(gDevice, 3, w, 0, nullptr);
                setByTex.push_back({key, set});
            }
            prop.surfaces.push_back({ surf.firstIndex, surf.indexCount, set, met, rgh });
        }
        std::printf("[prop] %s: %u idx, %zu surfaces, %zu textures uploaded\n",
                    pp.dff.c_str(), prop.indexCount, prop.surfaces.size(), prop.texImgs.size());
        gProps.push_back(std::move(prop));
    }
}

void createPipeline() {
    VkShaderModule vert = loadShader("shaders/cube.vert.spv");
    VkShaderModule frag = loadShader("shaders/cube.frag.spv");
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[0].module = vert; stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = frag; stages[1].pName = "main";

    VkVertexInputBindingDescription bind{0, sizeof(rme::Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[4]{};
    attrs[0] = {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(rme::Vertex, position)};
    attrs[1] = {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(rme::Vertex, normal)};
    attrs[2] = {2, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(rme::Vertex, color)};
    attrs[3] = {3, 0, VK_FORMAT_R32G32_SFLOAT,    offsetof(rme::Vertex, uv)};
    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vin.vertexBindingDescriptionCount = 1; vin.pVertexBindingDescriptions = &bind;
    vin.vertexAttributeDescriptionCount = 4; vin.pVertexAttributeDescriptions = attrs;

    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = gSamples;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = VK_TRUE; ds.depthWriteEnable = VK_TRUE; ds.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1; cb.pAttachments = &cba;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynState{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynState.dynamicStateCount = 2; dynState.pDynamicStates = dyn;

    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PushConstants)};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1; pl.pSetLayouts = &gAlbedoSetLayout;   // albedo sampler @ set 0
    pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pcr;
    VK_CHECK(vkCreatePipelineLayout(gDevice, &pl, nullptr, &gPipelineLayout));

    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.stageCount = 2; gp.pStages = stages;
    gp.pVertexInputState = &vin; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
    gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cb; gp.pDynamicState = &dynState;
    gp.layout = gPipelineLayout; gp.renderPass = gRenderPass; gp.subpass = 0;
    VK_CHECK(vkCreateGraphicsPipelines(gDevice, VK_NULL_HANDLE, 1, &gp, nullptr, &gPipeline));
    vkDestroyShaderModule(gDevice, vert, nullptr); vkDestroyShaderModule(gDevice, frag, nullptr);
}

// Fullscreen-triangle pipeline (no vertex buffer, no depth) for post passes.
VkPipeline makeFullscreenPipeline(const char* fragSpv, VkPipelineLayout layout, VkRenderPass pass) {
    VkShaderModule vert = loadShader("shaders/fullscreen.vert.spv");
    VkShaderModule frag = loadShader(fragSpv);
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[0].module = vert; stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = frag; stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1; cb.pAttachments = &cba;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynState{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynState.dynamicStateCount = 2; dynState.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.stageCount = 2; gp.pStages = stages;
    gp.pVertexInputState = &vin; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
    gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cb; gp.pDynamicState = &dynState;
    gp.layout = layout; gp.renderPass = pass; gp.subpass = 0;
    VkPipeline pipe; VK_CHECK(vkCreateGraphicsPipelines(gDevice, VK_NULL_HANDLE, 1, &gp, nullptr, &pipe));
    vkDestroyShaderModule(gDevice, vert, nullptr); vkDestroyShaderModule(gDevice, frag, nullptr);
    return pipe;
}

// Background sky: fullscreen triangle, MSAA-matched to the scene pass, depth
// test/write OFF so geometry (drawn after) always wins. Its own layout carries
// only the SkyPush (inverse viewProj) — no descriptor sets.
void createSkyPipeline() {
    VkPushConstantRange pcr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(SkyPush)};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pcr;
    VK_CHECK(vkCreatePipelineLayout(gDevice, &pl, nullptr, &gSkyLayout));

    VkShaderModule vert = loadShader("shaders/fullscreen.vert.spv");
    VkShaderModule frag = loadShader("shaders/sky.frag.spv");
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;   stages[0].module = vert; stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = frag; stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = gSamples;             // match the MSAA scene pass
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = VK_FALSE; ds.depthWriteEnable = VK_FALSE;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1; cb.pAttachments = &cba;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynState{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynState.dynamicStateCount = 2; dynState.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.stageCount = 2; gp.pStages = stages;
    gp.pVertexInputState = &vin; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
    gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cb; gp.pDynamicState = &dynState;
    gp.layout = gSkyLayout; gp.renderPass = gRenderPass; gp.subpass = 0;
    VK_CHECK(vkCreateGraphicsPipelines(gDevice, VK_NULL_HANDLE, 1, &gp, nullptr, &gSkyPipeline));
    vkDestroyShaderModule(gDevice, vert, nullptr); vkDestroyShaderModule(gDevice, frag, nullptr);
    std::printf("[info] procedural sky pipeline ready (MSAA %dx, shared with PBR IBL)\n", int(gSamples));
}

// Inverted-hull outline pipeline: same vertex layout + push layout as the scene
// pipeline, but expands back-faces (cull FRONT) and writes a dark silhouette ring.
void createOutlinePipeline() {
    VkShaderModule vert = loadShader("shaders/outline.vert.spv");
    VkShaderModule frag = loadShader("shaders/outline.frag.spv");
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;   stages[0].module = vert; stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = frag; stages[1].pName = "main";

    VkVertexInputBindingDescription bind{0, sizeof(rme::Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription attrs[4]{};
    attrs[0] = {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(rme::Vertex, position)};
    attrs[1] = {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(rme::Vertex, normal)};
    attrs[2] = {2, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(rme::Vertex, color)};
    attrs[3] = {3, 0, VK_FORMAT_R32G32_SFLOAT,    offsetof(rme::Vertex, uv)};
    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vin.vertexBindingDescriptionCount = 1; vin.pVertexBindingDescriptions = &bind;
    vin.vertexAttributeDescriptionCount = 4; vin.pVertexAttributeDescriptions = attrs;
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_FRONT_BIT;   // keep expanded back-faces
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = gSamples;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = VK_TRUE; ds.depthWriteEnable = VK_TRUE; ds.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1; cb.pAttachments = &cba;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynState{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynState.dynamicStateCount = 2; dynState.pDynamicStates = dyn;
    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.stageCount = 2; gp.pStages = stages;
    gp.pVertexInputState = &vin; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
    gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cb; gp.pDynamicState = &dynState;
    gp.layout = gPipelineLayout; gp.renderPass = gRenderPass; gp.subpass = 0;
    VK_CHECK(vkCreateGraphicsPipelines(gDevice, VK_NULL_HANDLE, 1, &gp, nullptr, &gOutlinePipeline));
    vkDestroyShaderModule(gDevice, vert, nullptr); vkDestroyShaderModule(gDevice, frag, nullptr);
    std::printf("[info] cel outline pipeline ready (inverted hull, MSAA %dx)\n", int(gSamples));
}

void createPostResources() {
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(gDevice, &sci, nullptr, &gPostSampler));

    VkDescriptorSetLayoutBinding b0{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 1; li.pBindings = &b0;
    VK_CHECK(vkCreateDescriptorSetLayout(gDevice, &li, nullptr, &gPostSetLayout));
    VkDescriptorSetLayoutBinding bc[4]{
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    li.bindingCount = 4; li.pBindings = bc;
    VK_CHECK(vkCreateDescriptorSetLayout(gDevice, &li, nullptr, &gCompSetLayout));

    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 7};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 4; pi.poolSizeCount = 1; pi.pPoolSizes = &ps;
    VK_CHECK(vkCreateDescriptorPool(gDevice, &pi, nullptr, &gPostPool));
    auto alloc = [&](VkDescriptorSetLayout lay, VkDescriptorSet& set) {
        VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        da.descriptorPool = gPostPool; da.descriptorSetCount = 1; da.pSetLayouts = &lay;
        VK_CHECK(vkAllocateDescriptorSets(gDevice, &da, &set));
    };
    alloc(gPostSetLayout, gBrightSet);
    alloc(gPostSetLayout, gBlurSet[0]);
    alloc(gPostSetLayout, gBlurSet[1]);
    alloc(gCompSetLayout, gCompSet);

    VkPushConstantRange pcr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PostPush)};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1; pl.pSetLayouts = &gPostSetLayout;
    pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pcr;
    VK_CHECK(vkCreatePipelineLayout(gDevice, &pl, nullptr, &gPostLayout));
    pl.pSetLayouts = &gCompSetLayout;
    VK_CHECK(vkCreatePipelineLayout(gDevice, &pl, nullptr, &gCompLayout));

    gBrightPipe    = makeFullscreenPipeline("shaders/bloom_bright.frag.spv", gPostLayout, gBloomPass);
    gBlurPipe      = makeFullscreenPipeline("shaders/bloom_blur.frag.spv",   gPostLayout, gBloomPass);
    gCompositePipe = makeFullscreenPipeline("shaders/composite.frag.spv",    gCompLayout, gCompositePass);
    std::printf("[info] bloom pipeline ready (HDR %dx half-res ping-pong, B toggles)\n", gBloomExtent.width);
}

// (Re)point the post descriptor sets at the current scene/bloom image views.
void writePostDescriptors() {
    auto write1 = [&](VkDescriptorSet set, uint32_t binding, VkImageView view) {
        VkDescriptorImageInfo ii{gPostSampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = set; w.dstBinding = binding; w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w.pImageInfo = &ii;
        vkUpdateDescriptorSets(gDevice, 1, &w, 0, nullptr);
    };
    write1(gBrightSet,  0, gSceneView);     // bright: scene HDR
    write1(gBlurSet[0], 0, gBloomView[0]);  // blur H: reads bright output
    write1(gBlurSet[1], 0, gBloomView[1]);  // blur V: reads H output
    write1(gCompSet,    0, gSceneView);     // composite: scene
    write1(gCompSet,    1, gBloomView[0]);  // composite: blurred bloom
    write1(gCompSet,    2, aoView());
    write1(gCompSet,    3, aoPositionView());
}

void makeOverlayTexture(int w, int h, HudFrame& hf) {
    VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ii.imageType = VK_IMAGE_TYPE_2D; ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent = {uint32_t(w), uint32_t(h), 1}; ii.mipLevels = 1; ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.tiling = VK_IMAGE_TILING_LINEAR;
    ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT; ii.initialLayout = VK_IMAGE_LAYOUT_PREINITIALIZED;
    VK_CHECK(vkCreateImage(gDevice, &ii, nullptr, &hf.image));
    VkMemoryRequirements req{}; vkGetImageMemoryRequirements(gDevice, hf.image, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK_CHECK(vkAllocateMemory(gDevice, &ai, nullptr, &hf.memory));
    VK_CHECK(vkBindImageMemory(gDevice, hf.image, hf.memory, 0));
    VkImageSubresource sr{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0};
    VkSubresourceLayout sl{}; vkGetImageSubresourceLayout(gDevice, hf.image, &sr, &sl);
    hf.rowPitch = sl.rowPitch;
    VK_CHECK(vkMapMemory(gDevice, hf.memory, 0, req.size, 0, &hf.mapped));
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = hf.image; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = VK_FORMAT_R8G8B8A8_UNORM;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VK_CHECK(vkCreateImageView(gDevice, &vi, nullptr, &hf.view));
    VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    da.descriptorPool = gHudPool; da.descriptorSetCount = 1; da.pSetLayouts = &gHudSetLayout;
    VK_CHECK(vkAllocateDescriptorSets(gDevice, &da, &hf.descriptor));
    VkDescriptorImageInfo dii{gHudSampler, hf.view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet wr{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    wr.dstSet = hf.descriptor; wr.dstBinding = 0; wr.descriptorCount = 1;
    wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; wr.pImageInfo = &dii;
    vkUpdateDescriptorSets(gDevice, 1, &wr, 0, nullptr);
}

void createHud() {
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = VK_FILTER_NEAREST; sci.minFilter = VK_FILTER_NEAREST;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(gDevice, &sci, nullptr, &gHudSampler));

    VkDescriptorSetLayoutBinding b{};
    b.binding = 0; b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b.descriptorCount = 1; b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 1; li.pBindings = &b;
    VK_CHECK(vkCreateDescriptorSetLayout(gDevice, &li, nullptr, &gHudSetLayout));

    // Pool holds HUD + MVDG sets (2 overlays x frames-in-flight).
    const uint32_t total = 3 * kFramesInFlight;
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, total};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = total; pi.poolSizeCount = 1; pi.pPoolSizes = &ps;
    VK_CHECK(vkCreateDescriptorPool(gDevice, &pi, nullptr, &gHudPool));

    for (int i = 0; i < kFramesInFlight; ++i) {
        makeOverlayTexture(kHudW, kHudH, gHud[i]);
        makeOverlayTexture(kMvdgW, kMvdgH, gMvdg[i]);
        makeOverlayTexture(420,320,sessionUiFrame(i));
    }

    // One-shot PREINITIALIZED -> GENERAL for all overlay images.
    VkCommandBufferAllocateInfo cba{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cba.commandPool = gCmdPool; cba.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; cba.commandBufferCount = 1;
    VkCommandBuffer cb; VK_CHECK(vkAllocateCommandBuffers(gDevice, &cba, &cb));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(cb, &bi));
    auto barrier = [&](VkImage img) {
        VkImageMemoryBarrier mb{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        mb.oldLayout = VK_IMAGE_LAYOUT_PREINITIALIZED; mb.newLayout = VK_IMAGE_LAYOUT_GENERAL;
        mb.srcQueueFamilyIndex = mb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        mb.image = img; mb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        mb.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT; mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &mb);
    };
    for (int i = 0; i < kFramesInFlight; ++i) { barrier(gHud[i].image); barrier(gMvdg[i].image);barrier(sessionUiFrame(i).image); }
    VK_CHECK(vkEndCommandBuffer(cb));
    VkSubmitInfo si2{VK_STRUCTURE_TYPE_SUBMIT_INFO}; si2.commandBufferCount = 1; si2.pCommandBuffers = &cb;
    VK_CHECK(vkQueueSubmit(gQueue, 1, &si2, VK_NULL_HANDLE));
    vkQueueWaitIdle(gQueue);
    vkFreeCommandBuffers(gDevice, gCmdPool, 1, &cb);
    std::printf("[info] overlays ready: HUD %dx%d + MVDG %dx%d (%dx%d grid)\n",
                kHudW, kHudH, kMvdgW, kMvdgH, kMvdgCols, kMvdgRows);
}

void createHudPipeline() {
    VkShaderModule vert = loadShader("shaders/hud.vert.spv");
    VkShaderModule frag = loadShader("shaders/hud.frag.spv");
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT; stages[0].module = vert; stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module = frag; stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;   // composite pass is single-sample
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = VK_FALSE; ds.depthWriteEnable = VK_FALSE;
    VkPipelineColorBlendAttachmentState cba{};
    cba.blendEnable = VK_TRUE;
    cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.colorBlendOp = VK_BLEND_OP_ADD;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE; cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    cba.alphaBlendOp = VK_BLEND_OP_ADD;
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1; cb.pAttachments = &cba;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynState{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynState.dynamicStateCount = 2; dynState.pDynamicStates = dyn;

    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(HudPush)};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1; pl.pSetLayouts = &gHudSetLayout;
    pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pcr;
    VK_CHECK(vkCreatePipelineLayout(gDevice, &pl, nullptr, &gHudPipeLayout));

    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.stageCount = 2; gp.pStages = stages;
    gp.pVertexInputState = &vin; gp.pInputAssemblyState = &ia; gp.pViewportState = &vp;
    gp.pRasterizationState = &rs; gp.pMultisampleState = &ms; gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cb; gp.pDynamicState = &dynState;
    gp.layout = gHudPipeLayout; gp.renderPass = gCompositePass; gp.subpass = 0;   // HUD drawn post-bloom
    VK_CHECK(vkCreateGraphicsPipelines(gDevice, VK_NULL_HANDLE, 1, &gp, nullptr, &gHudPipeline));
    vkDestroyShaderModule(gDevice, vert, nullptr); vkDestroyShaderModule(gDevice, frag, nullptr);
}

void updateHud(int f) {
    using rme::Color;
    const Color bg     {0.04f, 0.05f, 0.07f, 0.78f};   // semi-transparent panel
    const Color accent {0.28f, 0.62f, 0.78f, 1.0f};
    const Color fg     {0.94f, 0.96f, 0.99f, 1.0f};
    const Color mute   {0.60f, 0.66f, 0.76f, 1.0f};
    const char* modeNames[6] = {"Lambert", "Gradient", "Normals", "Depth", "Textured", "Lit (sun + fill)"};

    static rme::Image img(kHudW, kHudH, bg);   // persistent — avoid per-frame heap churn
    static std::vector<uint8_t> rgba;
    // Throttle the (expensive) CPU redraw to ~15 Hz; the per-frame memcpy keeps
    // both frame-in-flight textures in sync. This keeps the render loop fast.
    using clk = std::chrono::steady_clock;
    static auto lastDraw = clk::now(); static bool firstDraw = true;
    auto nowD = clk::now();
    if (firstDraw || std::chrono::duration<float>(nowD - lastDraw).count() > (1.0f/15.0f)) {
        firstDraw = false; lastDraw = nowD;
        img.clear(bg);
        img.fillRect(0, 0, kHudW, 3, accent);                      // top accent bar
        rme::drawText(img, 10, 8,  gLevelMode ? "RollingMesh Engine - Mini Playable v1.0"
                                              : "RollingMesh Engine - Vulkan Viewport v0.5", fg, 1);
        char line[160];
        std::snprintf(line, sizeof(line), "FPS %.0f   Mode %d: %s   MSAA %dx",
                      gFps, gMode + 1, modeNames[gMode % 6], int(gSamples));
        rme::drawText(img, 10, 26, line, accent, 1);
        std::snprintf(line, sizeof(line), "Cam (%.2f, %.2f, %.2f)  yaw %.2f  pitch %.2f",
                      gEye.x, gEye.y, gEye.z, gYaw, gPitch);
        rme::drawText(img, 10, 44, line, mute, 1);
        std::snprintf(line, sizeof(line), "Move: %s%s%s",
                      gPlayer.fly ? "FLY" : "WALK",
                      (!gPlayer.fly && gGrounded) ? "  [grounded]" : "",
                      gHitObstacle ? "  [blocked]" : "");
        rme::drawText(img, 320, 44, line, gHitObstacle ? Color{0.9f,0.6f,0.4f,1.0f} : mute, 1);
        if (gPageMode) {
            std::snprintf(line, sizeof(line), "PAGE STREAM: resident %d/%d budget %d  loaded %llu KB / %u disk reads",
                          gResidentCount, kPageCount, kPageBudget,
                          (unsigned long long)(gBytesLoaded / 1024), gDiskReads);
            rme::drawText(img, 10, 62, line, accent, 1);
        } else if (gLevelMode && gLevel.hasGoal) {
            if (gWin)
                rme::drawText(img, 10, 62, "** OBJECTIVE COMPLETE - you reached the goal pad! **",
                              Color{0.35f, 1.0f, 0.5f, 1.0f}, 1);
            else
                rme::drawText(img, 10, 62, "OBJECTIVE: walk to the glowing green pad",
                              Color{0.95f, 0.9f, 0.45f, 1.0f}, 1);
        } else {
            std::snprintf(line, sizeof(line), "MVDG %s  D_t %.3f   Cone-cull: %d/%d faces visible",
                          gShowMvdg ? "ON" : "off", gFrameDilution, gVisibleClusters, gTotalClusters);
            rme::drawText(img, 10, 62, line, accent, 1);
        }
        if (gMeshMode) {
            std::snprintf(line, sizeof(line), "GPU MESH-SHADER: task-shader cone culling %u meshlets (VK_EXT_mesh_shader)", gMeshletCount);
            rme::drawText(img, 10, 74, line, Color{0.55f,0.85f,0.55f,1.0f}, 1);
        }
        rme::drawText(img, 10, 96, "WASD/arrows  F=fly  V=view  O=AO  ESC=menu  F9/F10=save/load", mute, 1);
        img.fillRect(0, kHudH - 3, kHudW, 3, accent);              // bottom accent bar
        img.toRGBA8(rgba);
    }
    auto* dst = static_cast<uint8_t*>(gHud[f].mapped);
    const size_t srcPitch = size_t(kHudW) * 4;
    for (int y = 0; y < kHudH; ++y)
        std::memcpy(dst + size_t(y) * gHud[f].rowPitch, rgba.data() + size_t(y) * srcPitch, srcPitch);
}


void createMeshResources() {
    if (!gMeshSupported) return;

    // Build a faceted core + general meshlets (real meshlet generation).
    rme::Mesh core = rme::makeFacetedCoreMesh(10, 22);
    auto mb = rme::buildMeshlets(core, 64, 124);
    gMeshletCount = uint32_t(mb.meshlets.size());

    std::vector<GVertSSBO> verts(core.vertices.size());
    for (size_t i = 0; i < core.vertices.size(); ++i) {
        const auto& v = core.vertices[i];
        verts[i] = {{v.position.x, v.position.y, v.position.z, 1.0f},
                    {v.normal.x,   v.normal.y,   v.normal.z,   0.0f},
                    {v.color.r,    v.color.g,    v.color.b,    1.0f}};
    }
    std::vector<DescSSBO> descs(mb.meshlets.size());
    for (size_t i = 0; i < mb.meshlets.size(); ++i) {
        const auto& m = mb.meshlets[i];
        descs[i] = {{m.vertexOffset, m.vertexCount, m.primOffset, m.primCount},
                    {m.coneAxis.x, m.coneAxis.y, m.coneAxis.z, m.coneCos},
                    {m.center.x, m.center.y, m.center.z, m.radius}};
    }
    std::vector<uint32_t> mprims(mb.meshletPrims.begin(), mb.meshletPrims.end());  // u8 -> u32

    createDeviceBuffer(VkDeviceSize(verts.size() * sizeof(GVertSSBO)),
                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, gMeshVtxSSBO, gMeshVtxMem, verts.data());
    createDeviceBuffer(VkDeviceSize(descs.size() * sizeof(DescSSBO)),
                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, gMeshDescSSBO, gMeshDescMem, descs.data());
    createDeviceBuffer(VkDeviceSize(mb.meshletVertices.size() * 4),
                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, gMeshMVertSSBO, gMeshMVertMem, mb.meshletVertices.data());
    createDeviceBuffer(VkDeviceSize(mprims.size() * 4),
                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, gMeshMPrimSSBO, gMeshMPrimMem, mprims.data());

    // Descriptor: 4 storage buffers (verts@0, descs@1, meshletVerts@2, meshletPrims@3).
    VkDescriptorSetLayoutBinding b[4]{};
    VkShaderStageFlags both = VK_SHADER_STAGE_TASK_BIT_EXT | VK_SHADER_STAGE_MESH_BIT_EXT;
    for (int i = 0; i < 4; ++i) b[i] = {uint32_t(i), VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, both, nullptr};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 4; li.pBindings = b;
    VK_CHECK(vkCreateDescriptorSetLayout(gDevice, &li, nullptr, &gMeshSetLayout));

    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 1; pi.poolSizeCount = 1; pi.pPoolSizes = &ps;
    VK_CHECK(vkCreateDescriptorPool(gDevice, &pi, nullptr, &gMeshPool));
    VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    da.descriptorPool = gMeshPool; da.descriptorSetCount = 1; da.pSetLayouts = &gMeshSetLayout;
    VK_CHECK(vkAllocateDescriptorSets(gDevice, &da, &gMeshSet));

    VkDescriptorBufferInfo bi[4] = {
        {gMeshVtxSSBO, 0, VK_WHOLE_SIZE}, {gMeshDescSSBO, 0, VK_WHOLE_SIZE},
        {gMeshMVertSSBO, 0, VK_WHOLE_SIZE}, {gMeshMPrimSSBO, 0, VK_WHOLE_SIZE}};
    VkWriteDescriptorSet w[4]{};
    for (int i = 0; i < 4; ++i) {
        w[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w[i].dstSet = gMeshSet; w[i].dstBinding = uint32_t(i); w[i].descriptorCount = 1;
        w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; w[i].pBufferInfo = &bi[i];
    }
    vkUpdateDescriptorSets(gDevice, 4, w, 0, nullptr);

    // Mesh-shader pipeline (task + mesh + frag; no vertex input / input assembly).
    VkShaderModule task = loadShader("shaders/cube_mesh.task.spv");
    VkShaderModule mesh = loadShader("shaders/cube_mesh.mesh.spv");
    VkShaderModule frag = loadShader("shaders/cube_mesh.frag.spv");
    VkPipelineShaderStageCreateInfo stages[3]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_TASK_BIT_EXT; stages[0].module = task; stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_MESH_BIT_EXT; stages[1].module = mesh; stages[1].pName = "main";
    stages[2].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[2].stage = VK_SHADER_STAGE_FRAGMENT_BIT; stages[2].module = frag; stages[2].pName = "main";

    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1; vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL; rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = gSamples;
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = VK_TRUE; ds.depthWriteEnable = VK_TRUE; ds.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1; cb.pAttachments = &cba;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynState{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynState.dynamicStateCount = 2; dynState.pDynamicStates = dyn;

    VkPushConstantRange pcr{VK_SHADER_STAGE_TASK_BIT_EXT | VK_SHADER_STAGE_MESH_BIT_EXT, 0, sizeof(MeshPush)};
    VkPipelineLayoutCreateInfo pl{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pl.setLayoutCount = 1; pl.pSetLayouts = &gMeshSetLayout;
    pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &pcr;
    VK_CHECK(vkCreatePipelineLayout(gDevice, &pl, nullptr, &gMeshPipeLayout));

    VkGraphicsPipelineCreateInfo gp{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    gp.stageCount = 3; gp.pStages = stages;
    gp.pViewportState = &vp; gp.pRasterizationState = &rs; gp.pMultisampleState = &ms;
    gp.pDepthStencilState = &ds; gp.pColorBlendState = &cb; gp.pDynamicState = &dynState;
    gp.layout = gMeshPipeLayout; gp.renderPass = gRenderPass; gp.subpass = 0;
    VK_CHECK(vkCreateGraphicsPipelines(gDevice, VK_NULL_HANDLE, 1, &gp, nullptr, &gMeshPipeline));
    vkDestroyShaderModule(gDevice, task, nullptr);
    vkDestroyShaderModule(gDevice, mesh, nullptr);
    vkDestroyShaderModule(gDevice, frag, nullptr);
    std::printf("[info] mesh-shader pipeline ready: %u meshlets (GPU task cone-cull)\n", gMeshletCount);
}

void createCommandsAndSync() {
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pci.queueFamilyIndex = gGfxFamily;
    VK_CHECK(vkCreateCommandPool(gDevice, &pci, nullptr, &gCmdPool));
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = gCmdPool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = kFramesInFlight;
    VK_CHECK(vkAllocateCommandBuffers(gDevice, &ai, gCmd.data()));
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    for (int i = 0; i < kFramesInFlight; ++i) {
        VK_CHECK(vkCreateSemaphore(gDevice, &si, nullptr, &gImageAvail[i]));
        VK_CHECK(vkCreateFence(gDevice, &fi, nullptr, &gInFlight[i]));
    }
}

void destroySwapchainObjects() {
    invalidateFrameGraph();++gRenderTargetGeneration;
    for (auto s  : gRenderDone)   vkDestroySemaphore(gDevice, s, nullptr);
    for (auto fb : gFramebuffers) vkDestroyFramebuffer(gDevice, fb, nullptr);
    for (auto v  : gSwapViews)    vkDestroyImageView(gDevice, v, nullptr);
    gRenderDone.clear(); gFramebuffers.clear(); gSwapViews.clear();
    if (gMsaaView)   vkDestroyImageView(gDevice, gMsaaView, nullptr);
    if (gMsaaImage)  vkDestroyImage(gDevice, gMsaaImage, nullptr);
    if (gMsaaMemory) vkFreeMemory(gDevice, gMsaaMemory, nullptr);
    if (gDepthView)  vkDestroyImageView(gDevice, gDepthView, nullptr);
    if (gDepthImage) vkDestroyImage(gDevice, gDepthImage, nullptr);
    if (gDepthMemory)vkFreeMemory(gDevice, gDepthMemory, nullptr);
    gMsaaView = VK_NULL_HANDLE; gMsaaImage = VK_NULL_HANDLE; gMsaaMemory = VK_NULL_HANDLE;
    gDepthView = VK_NULL_HANDLE; gDepthImage = VK_NULL_HANDLE; gDepthMemory = VK_NULL_HANDLE;
    // HDR scene + bloom targets and their framebuffers (recreated on resize).
    if (gSceneFB)    vkDestroyFramebuffer(gDevice, gSceneFB, nullptr);
    if (gSceneView)  vkDestroyImageView(gDevice, gSceneView, nullptr);
    if (gSceneImg)   vkDestroyImage(gDevice, gSceneImg, nullptr);
    if (gSceneMem)   vkFreeMemory(gDevice, gSceneMem, nullptr);
    gSceneFB = VK_NULL_HANDLE; gSceneView = VK_NULL_HANDLE; gSceneImg = VK_NULL_HANDLE; gSceneMem = VK_NULL_HANDLE;
    for (int i = 0; i < 2; ++i) {
        if (gBloomFB[i])   vkDestroyFramebuffer(gDevice, gBloomFB[i], nullptr);
        if (gBloomView[i]) vkDestroyImageView(gDevice, gBloomView[i], nullptr);
        if (gBloomImg[i])  vkDestroyImage(gDevice, gBloomImg[i], nullptr);
        if (gBloomMem[i])  vkFreeMemory(gDevice, gBloomMem[i], nullptr);
        gBloomFB[i] = VK_NULL_HANDLE; gBloomView[i] = VK_NULL_HANDLE; gBloomImg[i] = VK_NULL_HANDLE; gBloomMem[i] = VK_NULL_HANDLE;
    }
    if (gSwapchain) vkDestroySwapchainKHR(gDevice, gSwapchain, nullptr);
    gSwapchain = VK_NULL_HANDLE;
}

void recreateSwapchain() {
    while (gWidth == 0 || gHeight == 0) {
        MSG m; while (PeekMessage(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessage(&m); }
        if (gQuit) return;
    }
    vkDeviceWaitIdle(gDevice);
    destroyAoTargets();
    destroySwapchainObjects();
    createSwapchain(); createMsaaAndDepth(); createFramebuffers();
    createAoTargets();writeAoDescriptors();
    writePostDescriptors();   // image views changed — re-point post sets
    gResized = false;
}

void drawFrame(const PushConstants& pc) {
    uint32_t f = gFrame % kFramesInFlight;
    VK_CHECK(vkWaitForFences(gDevice, 1, &gInFlight[f], VK_TRUE, UINT64_MAX));
    gGpuProfiler.collect(f);
    uint32_t imageIndex = 0;
    VkResult acq = vkAcquireNextImageKHR(gDevice, gSwapchain, UINT64_MAX, gImageAvail[f], VK_NULL_HANDLE, &imageIndex);
    if (acq == VK_ERROR_OUT_OF_DATE_KHR) { recreateSwapchain(); return; }
    if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) VK_CHECK(acq);
    gLastImageIndex = imageIndex;
    vkResetFences(gDevice, 1, &gInFlight[f]);
    updateSessionUi(f);
    updateHud(f);                          // safe: fence wait above guarantees frame f's prior use is done
    updateSkinJoints(gAnimTime, f);        // pose the rig into frame f's joint UBO (also fence-guarded)
    if (gShowMvdg || gPageMode) updateMvdg(f);
    vkResetCommandBuffer(gCmd[f], 0);
    recordCube(gCmd[f], imageIndex, pc, f);
    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.waitSemaphoreCount = 1; submit.pWaitSemaphores = &gImageAvail[f]; submit.pWaitDstStageMask = &waitStage;
    submit.commandBufferCount = 1; submit.pCommandBuffers = &gCmd[f];
    submit.signalSemaphoreCount = 1; submit.pSignalSemaphores = &gRenderDone[imageIndex];
    VK_CHECK(vkQueueSubmit(gQueue, 1, &submit, gInFlight[f]));
    gGpuProfiler.submitted(f);
    // Screenshot: copy the just-rendered image while it is still acquired (before present).
    if (gCaptureNow) { vkWaitForFences(gDevice, 1, &gInFlight[f], VK_TRUE, UINT64_MAX); captureBMP(gCapturePath); }
    VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    present.waitSemaphoreCount = 1; present.pWaitSemaphores = &gRenderDone[imageIndex];
    present.swapchainCount = 1; present.pSwapchains = &gSwapchain; present.pImageIndices = &imageIndex;
    VkResult pr = vkQueuePresentKHR(gQueue, &present);
    if (pr == VK_ERROR_OUT_OF_DATE_KHR || pr == VK_SUBOPTIMAL_KHR || gResized) recreateSwapchain();
    else if (pr != VK_SUCCESS) VK_CHECK(pr);
    gFrame++;
}

void cleanup() {
    if (gDevice) vkDeviceWaitIdle(gDevice);
    for (uint32_t f=0; f<kFramesInFlight; ++f) gGpuProfiler.collect(f);
    gGpuProfiler.report();
    gGpuProfiler.destroy();
    destroyInput();
    for (int i = 0; i < kFramesInFlight; ++i) {
        vkDestroySemaphore(gDevice, gImageAvail[i], nullptr);
        vkDestroyFence(gDevice, gInFlight[i], nullptr);
    }
    destroyPageSlots();
    if (gMeshPipeline)    vkDestroyPipeline(gDevice, gMeshPipeline, nullptr);
    if (gMeshPipeLayout)  vkDestroyPipelineLayout(gDevice, gMeshPipeLayout, nullptr);
    if (gMeshPool)        vkDestroyDescriptorPool(gDevice, gMeshPool, nullptr);
    if (gMeshSetLayout)   vkDestroyDescriptorSetLayout(gDevice, gMeshSetLayout, nullptr);
    if (gMeshVtxSSBO)   vkDestroyBuffer(gDevice, gMeshVtxSSBO, nullptr);
    if (gMeshVtxMem)    vkFreeMemory(gDevice, gMeshVtxMem, nullptr);
    if (gMeshDescSSBO)  vkDestroyBuffer(gDevice, gMeshDescSSBO, nullptr);
    if (gMeshDescMem)   vkFreeMemory(gDevice, gMeshDescMem, nullptr);
    if (gMeshMVertSSBO) vkDestroyBuffer(gDevice, gMeshMVertSSBO, nullptr);
    if (gMeshMVertMem)  vkFreeMemory(gDevice, gMeshMVertMem, nullptr);
    if (gMeshMPrimSSBO) vkDestroyBuffer(gDevice, gMeshMPrimSSBO, nullptr);
    if (gMeshMPrimMem)  vkFreeMemory(gDevice, gMeshMPrimMem, nullptr);
    if (gAvatarVB) vkDestroyBuffer(gDevice, gAvatarVB, nullptr);
    if (gAvatarVM) vkFreeMemory(gDevice, gAvatarVM, nullptr);
    if (gAvatarIB) vkDestroyBuffer(gDevice, gAvatarIB, nullptr);
    if (gAvatarIM) vkFreeMemory(gDevice, gAvatarIM, nullptr);
    for (auto& prop : gProps) {
        if (prop.vb) vkDestroyBuffer(gDevice, prop.vb, nullptr);
        if (prop.vm) vkFreeMemory(gDevice, prop.vm, nullptr);
        if (prop.ib) vkDestroyBuffer(gDevice, prop.ib, nullptr);
        if (prop.im) vkFreeMemory(gDevice, prop.im, nullptr);
        for (auto v : prop.texViews) vkDestroyImageView(gDevice, v, nullptr);
        for (auto i : prop.texImgs)  vkDestroyImage(gDevice, i, nullptr);
        for (auto m : prop.texMems)  vkFreeMemory(gDevice, m, nullptr);
    }
    if (gWhiteView) vkDestroyImageView(gDevice, gWhiteView, nullptr);
    if (gWhiteImg)  vkDestroyImage(gDevice, gWhiteImg, nullptr);
    if (gWhiteMem)  vkFreeMemory(gDevice, gWhiteMem, nullptr);
    if (gTireView)  vkDestroyImageView(gDevice, gTireView, nullptr);
    if (gTireImg)   vkDestroyImage(gDevice, gTireImg, nullptr);
    if (gTireMem)   vkFreeMemory(gDevice, gTireMem, nullptr);
    if (gPropPool) vkDestroyDescriptorPool(gDevice, gPropPool, nullptr);
    if (gVertexBuffer) vkDestroyBuffer(gDevice, gVertexBuffer, nullptr);
    if (gVertexMemory) vkFreeMemory(gDevice, gVertexMemory, nullptr);
    if (gIndexBuffer)  vkDestroyBuffer(gDevice, gIndexBuffer, nullptr);
    if (gIndexMemory)  vkFreeMemory(gDevice, gIndexMemory, nullptr);
    if (gShadowPipeline)  vkDestroyPipeline(gDevice, gShadowPipeline, nullptr);
    if (gShadowPipeLayout)vkDestroyPipelineLayout(gDevice, gShadowPipeLayout, nullptr);
    if (gShadowFB)        vkDestroyFramebuffer(gDevice, gShadowFB, nullptr);
    if (gShadowPass)      vkDestroyRenderPass(gDevice, gShadowPass, nullptr);
    if (gShadowSampler)   vkDestroySampler(gDevice, gShadowSampler, nullptr);
    if (gShadowView)      vkDestroyImageView(gDevice, gShadowView, nullptr);
    if (gShadowImage)     vkDestroyImage(gDevice, gShadowImage, nullptr);
    if (gShadowMem)       vkFreeMemory(gDevice, gShadowMem, nullptr);
    if (gHudPipeline)    vkDestroyPipeline(gDevice, gHudPipeline, nullptr);
    if (gHudPipeLayout)  vkDestroyPipelineLayout(gDevice, gHudPipeLayout, nullptr);
    for (auto& h : gHud) {
        if (h.view)   vkDestroyImageView(gDevice, h.view, nullptr);
        if (h.image)  vkDestroyImage(gDevice, h.image, nullptr);
        if (h.memory) vkFreeMemory(gDevice, h.memory, nullptr);
    }
    for (auto& h : gMvdg) {
        if (h.view)   vkDestroyImageView(gDevice, h.view, nullptr);
        if (h.image)  vkDestroyImage(gDevice, h.image, nullptr);
        if (h.memory) vkFreeMemory(gDevice, h.memory, nullptr);
    }
    destroySessionUi();
    if (gHudPool)      vkDestroyDescriptorPool(gDevice, gHudPool, nullptr);
    if (gHudSetLayout) vkDestroyDescriptorSetLayout(gDevice, gHudSetLayout, nullptr);
    if (gHudSampler)   vkDestroySampler(gDevice, gHudSampler, nullptr);
    if (gAlbedoView)     vkDestroyImageView(gDevice, gAlbedoView, nullptr);
    if (gAlbedoImage)    vkDestroyImage(gDevice, gAlbedoImage, nullptr);
    if (gAlbedoMem)      vkFreeMemory(gDevice, gAlbedoMem, nullptr);
    if (gAlbedoSampler)  vkDestroySampler(gDevice, gAlbedoSampler, nullptr);
    if (gAlbedoPool)     vkDestroyDescriptorPool(gDevice, gAlbedoPool, nullptr);
    if (gAlbedoSetLayout)vkDestroyDescriptorSetLayout(gDevice, gAlbedoSetLayout, nullptr);
    if (gPipeline)       vkDestroyPipeline(gDevice, gPipeline, nullptr);
    if (gPipelineLayout) vkDestroyPipelineLayout(gDevice, gPipelineLayout, nullptr);
    if (gSkyPipeline)    vkDestroyPipeline(gDevice, gSkyPipeline, nullptr);
    if (gSkyLayout)      vkDestroyPipelineLayout(gDevice, gSkyLayout, nullptr);
    if (gOutlinePipeline) vkDestroyPipeline(gDevice, gOutlinePipeline, nullptr);
    destroySkinResources();
    destroyAoResources();
    if (gBrightPipe)    vkDestroyPipeline(gDevice, gBrightPipe, nullptr);
    if (gBlurPipe)      vkDestroyPipeline(gDevice, gBlurPipe, nullptr);
    if (gCompositePipe) vkDestroyPipeline(gDevice, gCompositePipe, nullptr);
    if (gPostLayout)    vkDestroyPipelineLayout(gDevice, gPostLayout, nullptr);
    if (gCompLayout)    vkDestroyPipelineLayout(gDevice, gCompLayout, nullptr);
    if (gPostPool)      vkDestroyDescriptorPool(gDevice, gPostPool, nullptr);
    if (gPostSetLayout) vkDestroyDescriptorSetLayout(gDevice, gPostSetLayout, nullptr);
    if (gCompSetLayout) vkDestroyDescriptorSetLayout(gDevice, gCompSetLayout, nullptr);
    if (gPostSampler)   vkDestroySampler(gDevice, gPostSampler, nullptr);
    if (gCmdPool)        vkDestroyCommandPool(gDevice, gCmdPool, nullptr);
    destroySwapchainObjects();
    if (gRenderPass)     vkDestroyRenderPass(gDevice, gRenderPass, nullptr);
    if (gBloomPass)      vkDestroyRenderPass(gDevice, gBloomPass, nullptr);
    if (gCompositePass)  vkDestroyRenderPass(gDevice, gCompositePass, nullptr);
    if (gDevice)     vkDestroyDevice(gDevice, nullptr);
    if (gSurface)    vkDestroySurfaceKHR(gInstance, gSurface, nullptr);
    if (gInstance)   vkDestroyInstance(gInstance, nullptr);
}



} // namespace

int main() {
    using namespace rmevk;
    setvbuf(stdout, nullptr, _IONBF, 0);
    HINSTANCE hInst = GetModuleHandle(nullptr);
    createWindow(hInst);
    createInput();
    createInstance(); createSurface(hInst); pickPhysicalDevice(); pickSampleCount(); createDevice();
    createSwapchain(); createMsaaAndDepth(); createRenderPass(); createFramebuffers();
    createCommandsAndSync(); buildLevel(); createLevelBuffers();
    if (!gGpuProfiler.init(gPhys, gDevice, gGfxFamily)) { cleanup(); return 1; }
    createAvatarBuffers();
    createShadowResources();    // before albedo — albedo set binding 1 samples the shadow map
    createAlbedoTexture();      // before createPipeline — vertex pipeline layout needs gAlbedoSetLayout
    createPipeline();
    createSkyPipeline();        // background sky into the scene pass (needs gRenderPass/gSamples)
    createOutlinePipeline();    // cel outline (reuses gPipelineLayout)
    createSkinDemo();           // GPU skinning system + procedurally-rigged test mesh
    createPostResources();      // bloom + composite pipelines (need gBloomPass/gCompositePass)
    createAoResources();
    writePostDescriptors();     // point post sets at the scene/bloom/AO image views
    createHud(); createHudPipeline();
    createSessionAudio();
    createMeshResources();
    createProps();              // textured RenderWare props (.dff + .txd)

    // Build per-face cluster bounds/cone once (cube local space) for cone culling.
    gClusters = rme::buildClusters(rme::makeCubeMesh());
    gTotalClusters = int(gClusters.size());
    std::printf("[info] cone-cull clusters: %d (press C to toggle)\n", gTotalClusters);

    writePageFiles();
    createPageSlots();
    initPages();
    std::printf("[info] page streaming: %d pages, budget %d (press P to toggle)\n", kPageCount, kPageBudget);

    // v1.0: drop the player at the level spawn (walk mode), looking at the goal.
    rme::Vec3 lookAt{0, 0, 0};
    if (gLevelMode) {
        gEye        = gLevel.spawn;
        gFloorY     = gLevel.floorY;
        gPlayer.fly = false;
        lookAt      = gLevel.goalCenter;
    }
    rme::Vec3 dir0 = rme::normalize(lookAt - gEye);
    gYaw   = std::atan2(dir0.x, dir0.z);
    gPitch = std::asin(std::clamp(dir0.y, -1.0f, 1.0f));
    // Seed the player controller from the initial pose.
    gPlayer.position = gEye;
    gPlayer.yaw = gYaw;
    gPlayer.pitch = gPitch;

    std::printf("[info] cube viewport up: %ux%u, MSAA %dx\n", gSwapExtent.width, gSwapExtent.height, int(gSamples));
    std::printf("[info] v1.0 mini playable: WASD walk, arrows look, F=fly/walk, 1-6 shading (6=lit), ESC. Goal: reach the green pad.\n");

    // Screenshot mode: RME_SHOT=<path.bmp> captures after the scene settles then
    // quits. RME_SHOT_CAM=over uses an elevated overview camera instead of the
    // first-person spawn view.
    const char* gShotPath = std::getenv("RME_SHOT");
    const bool  gShotOver  = []{ const char* c = std::getenv("RME_SHOT_CAM"); return c && std::strcmp(c, "over") == 0; }();
    const bool  gShotCar   = []{ const char* c = std::getenv("RME_SHOT_CAM"); return c && std::strcmp(c, "car")  == 0; }();
    const uint64_t kShotFrame = 45;
    const char* runEnv = std::getenv("RME_RUN_SECONDS");
    const float runSeconds = runEnv ? std::max(0.0f, float(std::atof(runEnv))) : 0.0f;
    const char* fixedEnv = std::getenv("RME_FIXED_TIME");
    const bool fixedCamera = std::getenv("RME_SHOT_CAM") != nullptr;
    gCapturePath = gShotPath;
    if(const char* shadows=std::getenv("RME_SHADOWS"))gShadows=std::strcmp(shadows,"0")!=0;
    if (const char* p = std::getenv("RME_PBR")) gPBR = (p[0] != '0');   // comparison override

    auto t0 = std::chrono::high_resolution_clock::now();
    auto last = t0, lastReport = t0; uint64_t frames = 0;

    rme::FixedStep simulation;
    float gameplayTime=0;
    if(const char* menu=std::getenv("RME_MENU"))gMenuOpen=std::strcmp(menu,"1")==0;
    while (!gQuit) {
        MSG m; while (PeekMessage(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessage(&m); }
        if (gQuit) break;
        auto now = std::chrono::high_resolution_clock::now();
        float dt = std::chrono::duration<float>(now - last).count(); last = now;
        float t  = std::chrono::duration<float>(now - t0).count();
        if (runSeconds > 0.0f && t >= runSeconds) break;
        if (fixedEnv) t = float(std::atof(fixedEnv));
        if(!gMenuOpen)gameplayTime+=dt;
        gAnimTime = fixedEnv?t:gameplayTime;
        processSessionRequests();

        const rme::InputState polled = pollInput();
        const rme::InputState in = gMenuOpen?rme::InputState{}:polled;
        if (in.wasPressed(rme::Key::ToggleFly)) gPlayer.fly = !gPlayer.fly;
        if (in.wasPressed(rme::Key::ToggleView)) gThirdPerson = !gThirdPerson;
        if (in.wasPressed(rme::Key::NextAnimation) && gGltfAnimCount>0) {
            gGltfAnim=(gGltfAnim+1)%gGltfAnimCount;
            std::printf("[anim] crossfade to clip %d/%d\n",gGltfAnim,gGltfAnimCount);
        }
        gPlayer.moveSpeed = in.active(rme::Key::Sprint) ? 6.0f : 3.0f;
        simulation.advance(gMenuOpen?0:dt,[&](float step) {
        gPlayer.update(in,step);

        // --- v0.9 collision (walk mode): ground clamp + push out of every level
        //     collider (walls / crates / props), then test the goal trigger. ---
        if (!gPlayer.fly) {
            float floorEye = gFloorY + gEyeHeight;
            if (gPlayer.position.y < floorEye) gPlayer.position.y = floorEye;
            gHitObstacle = false;
            // Treat the player as a vertical capsule: clamp the test sphere's Y into
            // each box's height range so floor-resting obstacles block by footprint
            // (a single eye-height sphere would miss anything shorter than ~1.2m),
            // and resolve horizontally only so we never get popped up/down.
            auto resolve = [&](const rme::AABB& box) {
                rme::Vec3 c = gPlayer.position;
                c.y = std::clamp(c.y, box.mn.y, box.mx.y);
                rme::Sphere s{c, gPlayer.radius};
                rme::Vec3 push;
                if (rme::sphereVsAABB(s, box, push)) {
                    push.y = 0.0f;
                    gPlayer.position = gPlayer.position + push;   // re-resolve per box
                    gHitObstacle = true;
                }
            };
            if (gLevelMode) { for (const auto& box : gLevel.colliders) resolve(box); }
            else            { resolve(gCubeAABB); }
            gGrounded = (gPlayer.position.y <= floorEye + 0.01f);
            if (gLevelMode && gLevel.hasGoal && !gWin) {
                rme::Sphere ps{gPlayer.position, gPlayer.radius};
                rme::Vec3 dummy;
                if (rme::sphereVsAABB(ps, gLevel.goal, dummy)) {
                    gWin = true;
                    playGoalAudio();
                    std::printf("[game] *** OBJECTIVE COMPLETE - reached the goal pad! ***\n");
                }
            }
        } else { gGrounded = false; gHitObstacle = false; }

        }); // fixed 120 Hz gameplay/collision tick

        // Sync legacy globals used downstream (cone cull, HUD, etc.).
        gEye = gPlayer.position; gYaw = gPlayer.yaw; gPitch = gPlayer.pitch;
        rme::Vec3 fwd = gPlayer.forward();
        rme::Vec3 up{0,1,0};

        // Avatar stands at the player's feet, turned to the player's heading.
        gAvatarModel = Matrix::CreateRotationY(gPlayer.yaw)
                     * Matrix::CreateTranslation(gPlayer.position.x,
                                                 gPlayer.position.y - gEyeHeight,
                                                 gPlayer.position.z);

        const float aspect = float(gSwapExtent.width) / float(gSwapExtent.height);
        rme::Vec3 camEye = gEye, tgt = gPlayer.target();
        if (gThirdPerson) {   // pull the camera back so you watch the little person walk
            rme::Vec3 fFlat = rme::normalize(rme::Vec3{fwd.x, 0.0f, fwd.z});
            camEye = gPlayer.position - fFlat * 3.2f + rme::Vec3{0.0f, 0.9f, 0.0f};
            // keep the chase camera inside the room so it doesn't clip through walls
            camEye.x = std::clamp(camEye.x, -6.4f, 6.4f);
            camEye.z = std::clamp(camEye.z, -6.4f, 6.4f);
            camEye.y = std::clamp(camEye.y,  0.5f, 3.0f);
            tgt = gPlayer.position + rme::Vec3{0.0f, 0.4f, 0.0f};
        }
        if (fixedCamera && gShotOver) {            // elevated 3/4 overview for the screenshot
            camEye = {0.0f, 11.0f, -8.0f};
            tgt    = {0.5f, 0.0f,  1.5f};
        }
        if (fixedCamera && gShotCar) {             // close 3/4 view of the car at origin
            camEye = {2.8f, 1.1f, 3.0f};
            tgt    = {0.0f, 0.35f, 0.0f};
        }
        if (fixedCamera && []{ const char* c = std::getenv("RME_SHOT_CAM"); return c && std::strcmp(c, "wheel") == 0; }()) {
            camEye = {-2.4f, 0.45f, 2.4f};       // low, close to the front-left wheel/trim
            tgt    = {-0.2f, 0.15f, 1.2f};
        }
        if (fixedCamera && []{ const char* c = std::getenv("RME_SHOT_CAM"); return c && std::strcmp(c, "skytest") == 0; }()) {
            camEye = {0.0f, 1.6f, -3.0f};        // look up & forward to verify sky orientation + sun
            tgt    = {0.35f, 4.6f, 1.5f};
        }
        if (fixedCamera && []{ const char* c = std::getenv("RME_SHOT_CAM"); return c && std::strcmp(c, "rig") == 0; }()) {
            camEye = {1.6f, 1.35f, 4.3f};        // side view of the rig at (4.6, 0, 4.3)
            tgt    = {4.6f, 0.55f, 4.3f};
        }
        if (fixedCamera && []{ const char* c = std::getenv("RME_SHOT_CAM"); return c && std::strcmp(c, "char") == 0; }()) {
            camEye = {-3.7f, 1.92f, 1.95f};      // tight 3/4 portrait of the GIMI character at (-4.5, 0)
            tgt    = {-4.5f, 1.62f, 0.0f};
        }
        if (fixedCamera && []{ const char* c = std::getenv("RME_SHOT_CAM"); return c && std::strcmp(c, "hero") == 0; }()) {
            camEye = {4.5f, 3.0f, -4.5f};        // high front-3/4 (car front faces -Z), clear of clutter: hood/roof reflect sky
            tgt    = {0.0f, 0.40f, 0.3f};
        }
        rme::Camera cam(camEye, tgt, up, 60.0f * 3.14159265f / 180.0f, aspect, 0.05f, 200.0f);
        updateAoCamera(cam);
        float vpArr[16]; cam.viewProj(vpArr);
        Matrix viewProj; std::memcpy(&viewProj._11, vpArr, sizeof(vpArr));
        Matrix viewProjInv = viewProj.Invert();   // for the background sky's per-pixel view ray
        std::memcpy(gSkyInvVP, &viewProjInv._11, sizeof(gSkyInvVP));

        // Level geometry is already world-space (no spin); the legacy hero cube spins.
        Matrix model = gLevelMode ? Matrix::Identity
                                  : Matrix::CreateRotationX(0.45f) * Matrix::CreateRotationY(t * 0.6f);
        Matrix mvp   = model * viewProj;

        // Page streaming: advance residency + build the per-page draw list.
        gDraws.clear();
        if (gPageMode) {
            updatePageStreaming(dt, gEye);
            for (const auto& p : gPages) {
                if (p.slot < 0) continue;                        // only pages with a resident slot buffer
                Matrix m = Matrix::CreateScale(0.42f)
                         * Matrix::CreateRotationY(t * 0.3f + p.phase)
                         * Matrix::CreateTranslation(p.pos.x, p.pos.y, p.pos.z);
                Matrix pm = m * viewProj;
                DrawItem it{};
                std::memcpy(it.pc.mvp,   &pm._11, sizeof(it.pc.mvp));
                std::memcpy(it.pc.model, &m._11,  sizeof(it.pc.model));
                it.pc.params[0] = float(gMode);
                it.pc.params[1] = std::max(0.12f, p.fade);       // cosmetic streaming fade-in
                it.slot = p.slot;
                gDraws.push_back(it);
            }
        }

        // MVDG heatmap coverage + cone-cull visibility (CORE/moat; see moat_viewer.inc).
        computeMvdgBBox(model, cam);
        computeConeCull(model, gEye);

        // Point light orbits above the room so specular highlights sweep across
        // the props as the player moves (lit mode = mode 5).
        float la = t * 0.5f;
        rme::Vec3 lightPos{ 4.0f * std::cos(la), 5.0f, 4.0f * std::sin(la) + 0.5f };

        // Shadow camera: aligned with the sky's sun direction (was: point light).
        // SUN_DIR in the sky/cube shaders is normalize(0.35, 0.55, 0.45) = (0.442,
        // 0.694, 0.568). Sitting the shadow camera along +SUN_DIR at distance 18
        // makes the shadow map the sun's shadow — matching what mode 7 cel and the
        // added mode 5/6 sun contribution both use as the key light.
        const rme::Vec3 sunEye{0.442f * 18.0f, 0.694f * 18.0f, 0.568f * 18.0f};
        rme::Camera lightCam(sunEye, {0.0f, 0.5f, 0.0f}, rme::Vec3{0, 1, 0},
                             0.95f, 1.0f, 6.0f, 40.0f);
        float lvp[16]; lightCam.viewProj(lvp);

        PushConstants pc{};
        std::memcpy(pc.mvp,     &mvp._11,   sizeof(pc.mvp));
        std::memcpy(pc.model,   &model._11, sizeof(pc.model));
        std::memcpy(pc.lightVP, lvp,        sizeof(pc.lightVP));
        pc.params[0] = float(gMode);
        pc.params[1] = 1.0f;
        pc.params[2] = (gShadows && gLevelMode) ? 1.0f : 0.0f;
        pc.params[3] = gPBR ? 1.0f : 0.0f;
        // lightPos.w = metallic, eyePos.w = roughness (level is matte dielectric).
        pc.lightPos[0] = lightPos.x; pc.lightPos[1] = lightPos.y; pc.lightPos[2] = lightPos.z; pc.lightPos[3] = 0.0f;
        pc.eyePos[0]   = camEye.x;   pc.eyePos[1]   = camEye.y;   pc.eyePos[2]   = camEye.z;   pc.eyePos[3]   = 0.85f;
        gCaptureNow = (gShotPath && gFrame == kShotFrame);
        drawFrame(pc);
        if (gCaptureNow) gQuit = true;

        frames++;
        if (std::chrono::duration<float>(now - lastReport).count() >= 1.0f) {
            gFps = float(frames) / std::chrono::duration<float>(now - lastReport).count();
            gGpuProfiler.report();
            std::printf("[fps] %llu  mode=%d\n", (unsigned long long)frames, gMode);
            frames = 0; lastReport = now;
        }
    }
    cleanup();
    std::printf("[info] clean shutdown\n");
    return 0;
}
