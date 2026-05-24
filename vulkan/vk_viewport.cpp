// RME Vulkan viewport — milestone 3: MSAA + fly camera + shading modes.
//
// Adds to milestone 2 (spinning cube):
//   - 4x MSAA (anti-aliased edges)
//   - WASD/QE fly camera + arrow-key look (per-frame rme::Camera rebuild)
//   - number keys 1-4 switch shading mode (push-constant int):
//       1 Lambert blue   2 color gradient (default)   3 Normals RGB   4 Depth
//
// Build: build_viewport.bat

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <vulkan/vulkan.h>
#include <vulkan/vulkan_win32.h>

#include "SimpleMath.h"
#include "rme/math/Camera.hpp"
#include "rme/math/Vec.hpp"
#include "rme/geometry/ProceduralMesh.hpp"
#include "rme/geometry/Meshlet.hpp"
#include "rme/debug/Image.hpp"
#include "rme/debug/BitmapFont.hpp"
#include "rme/input/Input.hpp"
#include "rme/game/PlayerController.hpp"
#include "rme/game/Level.hpp"
#include "rme/geometry/ObjLoader.hpp"
#include "rme/physics/Collision.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>
#include <array>
#include <fstream>
#include <chrono>
#include <algorithm>
#include <future>
#include <filesystem>
#include <string>

using DirectX::SimpleMath::Matrix;

#define VK_CHECK(x)                                                              \
    do {                                                                         \
        VkResult err__ = (x);                                                    \
        if (err__ != VK_SUCCESS) {                                               \
            std::printf("[VK_CHECK] %s -> %d (line %d)\n", #x, int(err__), __LINE__); \
            std::abort();                                                        \
        }                                                                        \
    } while (0)

namespace {

constexpr uint32_t kInitW = 1280;
constexpr uint32_t kInitH = 720;
constexpr int      kFramesInFlight = 2;
constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;

HWND     gHwnd    = nullptr;
bool     gQuit    = false;
bool     gResized = false;
uint32_t gWidth   = kInitW;
uint32_t gHeight  = kInitH;
int      gMode    = 5;   // default: lit (point-light Blinn-Phong) — best look

VkInstance       gInstance  = VK_NULL_HANDLE;
VkSurfaceKHR     gSurface   = VK_NULL_HANDLE;
VkPhysicalDevice gPhys      = VK_NULL_HANDLE;
VkDevice         gDevice    = VK_NULL_HANDLE;
uint32_t         gGfxFamily = 0;
VkQueue          gQueue     = VK_NULL_HANDLE;
VkSampleCountFlagBits gSamples = VK_SAMPLE_COUNT_1_BIT;

VkSwapchainKHR             gSwapchain  = VK_NULL_HANDLE;
VkFormat                  gSwapFormat = VK_FORMAT_B8G8R8A8_UNORM;
VkExtent2D                gSwapExtent{kInitW, kInitH};
std::vector<VkImage>      gSwapImages;
std::vector<VkImageView>  gSwapViews;
uint32_t                  gLastImageIndex = 0;   // last acquired swapchain image (for capture)
const char*               gCapturePath    = nullptr;
bool                      gCaptureNow     = false;
std::vector<VkFramebuffer> gFramebuffers;

VkImage        gMsaaImage  = VK_NULL_HANDLE;
VkDeviceMemory gMsaaMemory = VK_NULL_HANDLE;
VkImageView    gMsaaView   = VK_NULL_HANDLE;
VkImage        gDepthImage  = VK_NULL_HANDLE;
VkDeviceMemory gDepthMemory = VK_NULL_HANDLE;
VkImageView    gDepthView   = VK_NULL_HANDLE;

VkRenderPass     gRenderPass     = VK_NULL_HANDLE;
VkPipelineLayout gPipelineLayout = VK_NULL_HANDLE;
VkPipeline       gPipeline       = VK_NULL_HANDLE;
VkCommandPool    gCmdPool        = VK_NULL_HANDLE;

// Shadow mapping: depth rendered from the light, sampled in the lit pass.
constexpr uint32_t kShadowDim     = 2048;
VkImage          gShadowImage     = VK_NULL_HANDLE;
VkDeviceMemory   gShadowMem       = VK_NULL_HANDLE;
VkImageView      gShadowView      = VK_NULL_HANDLE;
VkSampler        gShadowSampler   = VK_NULL_HANDLE;
VkRenderPass     gShadowPass      = VK_NULL_HANDLE;
VkFramebuffer    gShadowFB        = VK_NULL_HANDLE;
VkPipelineLayout gShadowPipeLayout = VK_NULL_HANDLE;
VkPipeline       gShadowPipeline  = VK_NULL_HANDLE;
bool             gShadows         = true;

// HDR offscreen + bloom post-processing.
constexpr VkFormat kHdrFormat   = VK_FORMAT_R16G16B16A16_SFLOAT;
VkImage          gSceneImg      = VK_NULL_HANDLE;   // HDR resolve target (scene)
VkDeviceMemory   gSceneMem      = VK_NULL_HANDLE;
VkImageView      gSceneView     = VK_NULL_HANDLE;
VkImage          gBloomImg[2]   = {VK_NULL_HANDLE, VK_NULL_HANDLE};   // ping-pong (half res)
VkDeviceMemory   gBloomMem[2]   = {VK_NULL_HANDLE, VK_NULL_HANDLE};
VkImageView      gBloomView[2]  = {VK_NULL_HANDLE, VK_NULL_HANDLE};
VkExtent2D       gBloomExtent{};
VkFramebuffer    gSceneFB       = VK_NULL_HANDLE;
VkFramebuffer    gBloomFB[2]    = {VK_NULL_HANDLE, VK_NULL_HANDLE};
VkRenderPass     gBloomPass     = VK_NULL_HANDLE;   // single HDR color attachment
VkRenderPass     gCompositePass = VK_NULL_HANDLE;   // swapchain color attachment
VkSampler        gPostSampler   = VK_NULL_HANDLE;
VkDescriptorSetLayout gPostSetLayout = VK_NULL_HANDLE;   // 1 sampler
VkDescriptorSetLayout gCompSetLayout = VK_NULL_HANDLE;   // 2 samplers
VkDescriptorPool gPostPool      = VK_NULL_HANDLE;
VkDescriptorSet  gBrightSet     = VK_NULL_HANDLE;
VkDescriptorSet  gBlurSet[2]    = {VK_NULL_HANDLE, VK_NULL_HANDLE};
VkDescriptorSet  gCompSet       = VK_NULL_HANDLE;
VkPipelineLayout gPostLayout    = VK_NULL_HANDLE;   // 1 set + vec4 push
VkPipelineLayout gCompLayout    = VK_NULL_HANDLE;   // 1 set + vec4 push
VkPipeline       gBrightPipe    = VK_NULL_HANDLE;
VkPipeline       gBlurPipe      = VK_NULL_HANDLE;
VkPipeline       gCompositePipe = VK_NULL_HANDLE;
bool             gBloom         = true;
struct PostPush { float params[4]; };   // x = bloom strength / blur dir packed

VkBuffer       gVertexBuffer = VK_NULL_HANDLE;
VkDeviceMemory gVertexMemory = VK_NULL_HANDLE;
VkBuffer       gIndexBuffer  = VK_NULL_HANDLE;
VkDeviceMemory gIndexMemory  = VK_NULL_HANDLE;
uint32_t       gIndexCount   = 0;

std::array<VkCommandBuffer, kFramesInFlight> gCmd{};
std::array<VkSemaphore,     kFramesInFlight> gImageAvail{};
std::array<VkFence,         kFramesInFlight> gInFlight{};
std::vector<VkSemaphore>                     gRenderDone;

uint32_t gFrame = 0;

// Camera state (synced from gPlayer each frame; kept for downstream code).
rme::Vec3 gEye{3.0f, 2.25f, 3.5f};
float     gYaw = 0.0f, gPitch = 0.0f;

// v0.8/v0.9 player + collision (walk mode).
rme::PlayerController gPlayer;
rme::AABB gCubeAABB{{-1,-1,-1},{1,1,1}};        // central cube obstacle (legacy hero-cube)
float gFloorY = -1.0f, gEyeHeight = 1.6f;        // walk: floor + eye height
bool  gGrounded = false, gHitObstacle = false;

// v1.0 mini-playable level. gLevelMode = true makes the level the rendered
// world (replaces the spinning hero cube); gWin latches when the player reaches
// the goal pad.
rme::Level gLevel;
bool gLevelMode = true;
bool gWin       = false;

struct PushConstants {
    float mvp[16];
    float model[16];
    float params[4];   // x=shading mode, y=brightness (page fade), z=shadows on, w spare
    float lightPos[4]; // xyz = point-light world position (lit mode)
    float eyePos[4];   // xyz = camera world position (specular)
    float lightVP[16]; // light view-proj (shadow map sampling)
};  // 240 bytes (<= 256 maxPushConstantsSize on RTX 3070)

struct ShadowPush { float lightVP[16]; };

// --- 2D HUD overlay (CPU BitmapFont -> texture -> alpha-blended quad) ---
constexpr int kHudW = 520;
constexpr int kHudH = 116;

struct HudFrame {
    VkImage        image  = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView    view   = VK_NULL_HANDLE;
    void*          mapped = nullptr;       // persistently mapped host-visible linear image
    VkDeviceSize   rowPitch = 0;
    VkDescriptorSet descriptor = VK_NULL_HANDLE;
};
std::array<HudFrame, kFramesInFlight> gHud{};
VkSampler             gHudSampler   = VK_NULL_HANDLE;
VkDescriptorSetLayout gHudSetLayout = VK_NULL_HANDLE;
VkDescriptorPool      gHudPool      = VK_NULL_HANDLE;
VkPipelineLayout      gHudPipeLayout = VK_NULL_HANDLE;
VkPipeline            gHudPipeline   = VK_NULL_HANDLE;

struct HudPush { float ndcMin[2]; float ndcMax[2]; };

float gFps = 0.0f;

// --- MVDG dilution overlay (reuses the 2D textured-quad pipeline) ---
constexpr int kMvdgCols = 9;
constexpr int kMvdgRows = 6;
constexpr int kMvdgCell = 30;
constexpr int kMvdgTitleH = 24;
constexpr int kMvdgW = kMvdgCols * kMvdgCell;                  // 270
constexpr int kMvdgH = kMvdgRows * kMvdgCell + kMvdgTitleH;    // 204
std::array<HudFrame, kFramesInFlight> gMvdg{};
bool  gShowMvdg = false;   // off by default (cube-demo diagnostic; M toggles)
float gCubeBBox[4] = {0.4f, 0.4f, 0.6f, 0.6f};  // {minU,minV,maxU,maxV} screen-space, updated per frame
float gFrameDilution = 0.0f;                    // mean dilution D_t for the HUD readout

// --- Cone-based cluster culling (Task 3 cone, applied in real time) ---
std::vector<rme::ClusterInfo> gClusters;        // per-face cluster bounds/cone (cube local space)
std::array<bool, 16> gClusterVisible{};         // per-cluster visibility this frame
int  gVisibleClusters = 0;
int  gTotalClusters   = 0;
bool gClusterCull     = false;                  // C toggles cone culling of the draw

// --- Page streaming (DPA in action): a grid of cube "pages" that load/evict
//     by distance-driven dilution, with a residency budget and state machine ---
constexpr int kPageGridN   = 5;                 // 5x5 = 25 pages
constexpr int kPageCount   = kPageGridN * kPageGridN;
constexpr int kPageBudget  = 12;                // max resident pages (VRAM budget)
constexpr float kPageSpacing = 2.2f;
constexpr float kStreamSecs  = 0.45f;           // streaming (load) duration

// CPU-side page geometry read from disk.
struct PageData {
    std::vector<rme::Vertex> verts;
    std::vector<uint32_t>    idx;
};

// A GPU buffer slot in the residency pool (VRAM budget = number of slots).
struct PageSlot {
    VkBuffer       vbuf = VK_NULL_HANDLE, ibuf = VK_NULL_HANDLE;
    VkDeviceMemory vmem = VK_NULL_HANDLE, imem = VK_NULL_HANDLE;
    void*          vmap = nullptr;
    void*          imap = nullptr;
    uint32_t       indexCount = 0;
};

struct Page {
    rme::Vec3 pos;
    rme::RMEResidencyState state = rme::RMEResidencyState::NotResident;
    float dilution = 0.0f;   // DPA score input: screen contribution (closer = higher)
    float fade     = 0.0f;   // render brightness ramp [0,1] (cosmetic streaming fade-in)
    float phase    = 0.0f;   // per-page spin phase
    int   slot     = -1;     // residency-pool buffer slot, -1 = none
    bool  loading  = false;  // async disk read in flight
    std::shared_future<PageData> future;
};
std::vector<Page> gPages;
bool gPageMode      = false;                   // P toggles page-streaming scene
int  gResidentCount = 0;
int  gStreamingCount = 0;

// Residency buffer pool + fence-safe release (RME Page residency: a slot freed
// this frame can't be reused until frames-in-flight that may reference it drain).
constexpr int kPageSlotMax = kPageBudget;
constexpr VkDeviceSize kSlotVBytes = 64 * 1024;   // generous per-page vertex budget
constexpr VkDeviceSize kSlotIBytes = 48 * 1024;
std::vector<PageSlot> gSlots;
std::vector<int>      gFreeSlots;
struct PendingFree { int slot; uint64_t safeFrame; };
std::vector<PendingFree> gPendingFree;

// Disk I/O stats for the HUD.
uint64_t gBytesLoaded = 0;
uint32_t gDiskReads   = 0;

// Per-frame draw list: each resident page draws from its own slot buffer.
struct DrawItem { PushConstants pc; int slot; };
std::vector<DrawItem> gDraws;

void destroyPageSlots();   // defined later; used by cleanup()

// --- True GPU mesh-shader culling (VK_EXT_mesh_shader) ---
bool gMeshSupported = false;
bool gMeshMode      = false;                     // G toggles mesh-shader faceted-core meshlet rendering
PFN_vkCmdDrawMeshTasksEXT pfnDrawMeshTasks = nullptr;
VkBuffer       gMeshVtxSSBO = VK_NULL_HANDLE, gMeshDescSSBO = VK_NULL_HANDLE;
VkBuffer       gMeshMVertSSBO = VK_NULL_HANDLE, gMeshMPrimSSBO = VK_NULL_HANDLE;
VkDeviceMemory gMeshVtxMem  = VK_NULL_HANDLE, gMeshDescMem = VK_NULL_HANDLE;
VkDeviceMemory gMeshMVertMem = VK_NULL_HANDLE, gMeshMPrimMem = VK_NULL_HANDLE;
VkDescriptorSetLayout gMeshSetLayout = VK_NULL_HANDLE;
VkDescriptorPool      gMeshPool      = VK_NULL_HANDLE;
VkDescriptorSet       gMeshSet       = VK_NULL_HANDLE;
VkPipelineLayout      gMeshPipeLayout = VK_NULL_HANDLE;
VkPipeline            gMeshPipeline   = VK_NULL_HANDLE;
uint32_t gMeshletCount = 0;
float gMeshEyeLocal[3] = {0, 0, 0};              // camera in mesh-local space (for task cone cull)

// --- Albedo texture / material (v0.8 prep: texture mapping wall) ---
VkImage        gAlbedoImage = VK_NULL_HANDLE;
VkDeviceMemory gAlbedoMem   = VK_NULL_HANDLE;
VkImageView    gAlbedoView  = VK_NULL_HANDLE;
VkSampler      gAlbedoSampler = VK_NULL_HANDLE;
VkDescriptorSetLayout gAlbedoSetLayout = VK_NULL_HANDLE;
VkDescriptorPool      gAlbedoPool      = VK_NULL_HANDLE;
VkDescriptorSet       gAlbedoSet       = VK_NULL_HANDLE;

struct GVertSSBO { float pos[4]; float nrm[4]; float col[4]; };               // 48 B, std430
struct DescSSBO  { uint32_t off[4]; float coneAxisCos[4]; float centerRadius[4]; }; // 48 B (vOff,vCnt,pOff,pCnt | axis,cos | center,r)
struct MeshPush  { float mvp[16]; float eyeLocal[4]; uint32_t meta[4]; };     // 96 B (meta.x = meshletCount)

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CLOSE:
        case WM_DESTROY: gQuit = true; PostQuitMessage(0); return 0;
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED) { gWidth = LOWORD(lp); gHeight = HIWORD(lp); gResized = true; }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) { gQuit = true; PostQuitMessage(0); }
            else if (wp >= '1' && wp <= '6') { gMode = int(wp - '1'); std::printf("[mode] %d\n", gMode); }
            else if (wp == 'M') { gShowMvdg = !gShowMvdg; std::printf("[mvdg] %s\n", gShowMvdg ? "on" : "off"); }
            else if (wp == 'C') { gClusterCull = !gClusterCull; std::printf("[cull] %s\n", gClusterCull ? "on" : "off"); }
            else if (wp == 'P') { gPageMode = !gPageMode; std::printf("[page] %s\n", gPageMode ? "on" : "off"); }
            else if (wp == 'G') { if (gMeshSupported) { gMeshMode = !gMeshMode; std::printf("[mesh] %s\n", gMeshMode ? "on" : "off"); } }
            else if (wp == 'F') { gPlayer.fly = !gPlayer.fly; std::printf("[move] %s\n", gPlayer.fly ? "fly" : "walk"); }
            else if (wp == 'H') { gShadows = !gShadows; std::printf("[shadow] %s\n", gShadows ? "on" : "off"); }
            else if (wp == 'B') { gBloom = !gBloom; std::printf("[bloom] %s\n", gBloom ? "on" : "off"); }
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
    const char* exts[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WIN32_SURFACE_EXTENSION_NAME };
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = uint32_t(std::size(exts)); ci.ppEnabledExtensionNames = exts;
    const char* layer = "VK_LAYER_KHRONOS_validation";
    uint32_t lc = 0; vkEnumerateInstanceLayerProperties(&lc, nullptr);
    std::vector<VkLayerProperties> layers(lc); vkEnumerateInstanceLayerProperties(&lc, layers.data());
    for (auto& l : layers) if (std::strcmp(l.layerName, layer) == 0) {
        ci.enabledLayerCount = 1; ci.ppEnabledLayerNames = &layer;
        std::printf("[info] validation layer enabled\n"); break;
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
    createHostBuffer(VkDeviceSize(cube.vertices.size() * sizeof(rme::Vertex)),
                     VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, gVertexBuffer, gVertexMemory, cube.vertices.data());
    createHostBuffer(VkDeviceSize(idx.size() * sizeof(uint32_t)),
                     VK_BUFFER_USAGE_INDEX_BUFFER_BIT, gIndexBuffer, gIndexMemory, idx.data());
    std::printf("[info] cube buffers: %zu verts, %u indices\n", cube.vertices.size(), gIndexCount);
}

// v1.0: build the mini level and import any CC0 models present in assets/, then
// upload the combined world mesh into the shared vertex/index buffers so the
// existing raster pipeline draws the whole playable room.
void buildLevel() {
    gLevel = rme::buildMiniLevel();

    struct ModelSpec { const char* path; rme::Vec3 pos; float fit; rme::Color tint; };
    const ModelSpec specs[] = {
        { "assets/spot.obj",    { 1.5f, 0.0f, -3.0f}, 2.4f, {0.95f, 0.85f, 0.78f} },
        { "assets/suzanne.obj", {-3.5f, 0.0f,  2.5f}, 2.0f, {0.80f, 0.72f, 0.30f} },
        { "assets/teapot.obj",  { 3.5f, 0.0f, -2.0f}, 2.2f, {0.55f, 0.78f, 0.88f} },
    };
    for (const auto& sp : specs) {
        if (FILE* f = std::fopen(sp.path, "rb")) { std::fclose(f); } else {
            std::printf("[level] %s not found, skipping\n", sp.path); continue;
        }
        rme::Mesh mdl = rme::loadObj(sp.path);
        if (mdl.vertices.empty()) { std::printf("[level] %s empty, skipping\n", sp.path); continue; }
        rme::AABB box = rme::appendModelOnFloor(gLevel.renderMesh, mdl, sp.pos, sp.fit, sp.tint);
        gLevel.colliders.push_back(box);
        std::printf("[level] placed %s (%zu verts -> world AABB y[%.2f..%.2f])\n",
                    sp.path, mdl.vertices.size(), box.mn.y, box.mx.y);
    }
}

void createLevelBuffers() {
    const rme::Mesh& m = gLevel.renderMesh;
    gIndexCount = uint32_t(m.triangles.size() * 3);
    std::vector<uint32_t> idx; idx.reserve(gIndexCount);
    for (const auto& t : m.triangles) { idx.push_back(t.a); idx.push_back(t.b); idx.push_back(t.c); }
    createHostBuffer(VkDeviceSize(m.vertices.size() * sizeof(rme::Vertex)),
                     VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, gVertexBuffer, gVertexMemory, m.vertices.data());
    createHostBuffer(VkDeviceSize(idx.size() * sizeof(uint32_t)),
                     VK_BUFFER_USAGE_INDEX_BUFFER_BIT, gIndexBuffer, gIndexMemory, idx.data());
    std::printf("[info] level buffers: %zu verts, %u indices, %zu colliders\n",
                m.vertices.size(), gIndexCount, gLevel.colliders.size());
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
    ci.presentMode = VK_PRESENT_MODE_FIFO_KHR; ci.clipped = VK_TRUE;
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
                  VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT,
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
    msaa.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; msaa.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentDescription depth{};
    depth.format = kDepthFormat; depth.samples = gSamples;
    depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR; depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; depth.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; depth.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkAttachmentDescription resolve{};
    resolve.format = kHdrFormat; resolve.samples = VK_SAMPLE_COUNT_1_BIT;
    resolve.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; resolve.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    resolve.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; resolve.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    resolve.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; resolve.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference depthRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkAttachmentReference resolveRef{2, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};

    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1; sub.pColorAttachments = &colorRef;
    sub.pResolveAttachments = &resolveRef; sub.pDepthStencilAttachment = &depthRef;

    VkSubpassDependency deps[2]{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL; deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    deps[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[1].srcSubpass = 0; deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;   // resolve -> fragment sampling
    deps[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    VkAttachmentDescription atts[3] = {msaa, depth, resolve};
    VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ci.attachmentCount = 3; ci.pAttachments = atts;
    ci.subpassCount = 1; ci.pSubpasses = &sub;
    ci.dependencyCount = 2; ci.pDependencies = deps;
    VK_CHECK(vkCreateRenderPass(gDevice, &ci, nullptr, &gRenderPass));

    // --- Bloom pass: one HDR color attachment, becomes shader-readable. ---
    {
        VkAttachmentDescription a{};
        a.format = kHdrFormat; a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; a.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkAttachmentReference r{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription s{}; s.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        s.colorAttachmentCount = 1; s.pColorAttachments = &r;
        VkSubpassDependency d[2]{};
        d[0].srcSubpass = VK_SUBPASS_EXTERNAL; d[0].dstSubpass = 0;
        d[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        d[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        d[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT; d[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        d[1].srcSubpass = 0; d[1].dstSubpass = VK_SUBPASS_EXTERNAL;
        d[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        d[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        d[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; d[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        VkRenderPassCreateInfo rci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rci.attachmentCount = 1; rci.pAttachments = &a; rci.subpassCount = 1; rci.pSubpasses = &s;
        rci.dependencyCount = 2; rci.pDependencies = d;
        VK_CHECK(vkCreateRenderPass(gDevice, &rci, nullptr, &gBloomPass));
    }

    // --- Composite pass: swapchain color, presented. ---
    {
        VkAttachmentDescription a{};
        a.format = gSwapFormat; a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE; a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; a.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        VkAttachmentReference r{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription s{}; s.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        s.colorAttachmentCount = 1; s.pColorAttachments = &r;
        VkSubpassDependency d{};
        d.srcSubpass = VK_SUBPASS_EXTERNAL; d.dstSubpass = 0;
        d.srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        d.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        d.srcAccessMask = VK_ACCESS_SHADER_READ_BIT; d.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        VkRenderPassCreateInfo rci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rci.attachmentCount = 1; rci.pAttachments = &a; rci.subpassCount = 1; rci.pSubpasses = &s;
        rci.dependencyCount = 1; rci.pDependencies = &d;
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
                  VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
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
    d.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED; d.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference dref{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.pDepthStencilAttachment = &dref;
    VkSubpassDependency deps[2]{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL; deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[0].dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    deps[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    deps[0].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[1].srcSubpass = 0; deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    VkRenderPassCreateInfo rci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rci.attachmentCount = 1; rci.pAttachments = &d;
    rci.subpassCount = 1; rci.pSubpasses = &sub;
    rci.dependencyCount = 2; rci.pDependencies = deps;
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
    VK_CHECK(vkCreateSampler(gDevice, &sci, nullptr, &gAlbedoSampler));

    // set 0: binding 0 = albedo, binding 1 = shadow depth map.
    VkDescriptorSetLayoutBinding b[2]{
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 2; li.pBindings = b;
    VK_CHECK(vkCreateDescriptorSetLayout(gDevice, &li, nullptr, &gAlbedoSetLayout));
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = 1; pi.poolSizeCount = 1; pi.pPoolSizes = &ps;
    VK_CHECK(vkCreateDescriptorPool(gDevice, &pi, nullptr, &gAlbedoPool));
    VkDescriptorSetAllocateInfo da{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    da.descriptorPool = gAlbedoPool; da.descriptorSetCount = 1; da.pSetLayouts = &gAlbedoSetLayout;
    VK_CHECK(vkAllocateDescriptorSets(gDevice, &da, &gAlbedoSet));
    VkDescriptorImageInfo dii{gAlbedoSampler, gAlbedoView, VK_IMAGE_LAYOUT_GENERAL};
    VkDescriptorImageInfo dsi{gShadowSampler, gShadowView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w[2]{};
    w[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w[0].dstSet = gAlbedoSet; w[0].dstBinding = 0;
    w[0].descriptorCount = 1; w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[0].pImageInfo = &dii;
    w[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}; w[1].dstSet = gAlbedoSet; w[1].dstBinding = 1;
    w[1].descriptorCount = 1; w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; w[1].pImageInfo = &dsi;
    vkUpdateDescriptorSets(gDevice, 2, w, 0, nullptr);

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

void createPostResources() {
    VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
    sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(gDevice, &sci, nullptr, &gPostSampler));

    VkDescriptorSetLayoutBinding b0{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo li{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    li.bindingCount = 1; li.pBindings = &b0;
    VK_CHECK(vkCreateDescriptorSetLayout(gDevice, &li, nullptr, &gPostSetLayout));
    VkDescriptorSetLayoutBinding bc[2]{
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    li.bindingCount = 2; li.pBindings = bc;
    VK_CHECK(vkCreateDescriptorSetLayout(gDevice, &li, nullptr, &gCompSetLayout));

    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 5};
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
    const uint32_t total = 2 * kFramesInFlight;
    VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, total};
    VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pi.maxSets = total; pi.poolSizeCount = 1; pi.pPoolSizes = &ps;
    VK_CHECK(vkCreateDescriptorPool(gDevice, &pi, nullptr, &gHudPool));

    for (int i = 0; i < kFramesInFlight; ++i) {
        makeOverlayTexture(kHudW, kHudH, gHud[i]);
        makeOverlayTexture(kMvdgW, kMvdgH, gMvdg[i]);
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
    for (int i = 0; i < kFramesInFlight; ++i) { barrier(gHud[i].image); barrier(gMvdg[i].image); }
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
    const char* modeNames[6] = {"Lambert", "Gradient", "Normals", "Depth", "Textured", "Lit (point light)"};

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
        } else if (gLevelMode) {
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
        rme::drawText(img, 10, 96, "WASD/QE arrows 1-6 F=fly/walk H=shadow B=bloom M=MVDG P=pages G=mesh ESC", mute, 1);
        img.fillRect(0, kHudH - 3, kHudW, 3, accent);              // bottom accent bar
        img.toRGBA8(rgba);
    }
    auto* dst = static_cast<uint8_t*>(gHud[f].mapped);
    const size_t srcPitch = size_t(kHudW) * 4;
    for (int y = 0; y < kHudH; ++y)
        std::memcpy(dst + size_t(y) * gHud[f].rowPitch, rgba.data() + size_t(y) * srcPitch, srcPitch);
}

void updateMvdg(int f) {
    using rme::Color;
    auto heat = [](float t) -> Color {
        t = std::clamp(t, 0.0f, 1.0f);
        if (t < 0.5f) { float u = t * 2.0f; return {0.15f + 0.6f*u, 0.70f + 0.15f*u, 0.25f, 1}; }
        float u = (t - 0.5f) * 2.0f; return {0.85f + 0.10f*u, 0.85f - 0.70f*u, 0.20f, 1};
    };
    const Color panelBg{0.13f, 0.15f, 0.20f, 0.96f};            // lighter so it reads against the dark scene
    const Color accent {0.34f, 0.72f, 0.92f, 1.0f};
    const Color frame  {0.45f, 0.55f, 0.68f, 1.0f};
    static rme::Image img(kMvdgW, kMvdgH, panelBg);   // persistent — avoid per-frame heap churn
    static std::vector<uint8_t> rgba;
    using clk = std::chrono::steady_clock;
    static auto lastDraw = clk::now(); static bool firstDraw = true;
    auto nowD = clk::now();
    if (firstDraw || std::chrono::duration<float>(nowD - lastDraw).count() > (1.0f/30.0f)) {  // ~30 Hz
        firstDraw = false; lastDraw = nowD;
        img.clear(panelBg);
        const int titleH = kMvdgTitleH;
        img.fillRect(0, 0, kMvdgW, 4, accent);                       // top accent bar
        img.drawRect(0, 0, kMvdgW, kMvdgH, frame);                   // panel border
        const Color cellBorder{0.30f, 0.36f, 0.46f, 0.9f};

        if (gPageMode) {
            // Page residency grid (kPageGridN x kPageGridN), state-colored.
            rme::drawText(img, 8, 9, "Page Residency (5x5)", accent, 1);
            int cell = std::min(kMvdgW / kPageGridN, (kMvdgH - titleH) / kPageGridN);
            int ox = (kMvdgW - cell * kPageGridN) / 2;
            int oy = titleH + ((kMvdgH - titleH) - cell * kPageGridN) / 2;
            for (int i = 0; i < int(gPages.size()) && i < kPageCount; ++i) {
                int gx = i % kPageGridN, gy = i / kPageGridN;
                Color sc;
                switch (gPages[size_t(i)].state) {
                    case rme::RMEResidencyState::Resident:       sc = {0.34f,0.72f,0.42f,0.95f}; break; // green
                    case rme::RMEResidencyState::Streaming:      sc = {0.92f,0.55f,0.20f,0.95f}; break; // orange
                    case rme::RMEResidencyState::EvictCandidate: sc = {0.85f,0.35f,0.30f,0.95f}; break; // red
                    default:                                     sc = {0.26f,0.28f,0.33f,0.95f}; break; // gray
                }
                int cx = ox + gx*cell, cy = oy + gy*cell;
                img.fillRect(cx + 1, cy + 1, cell - 2, cell - 2, sc);
                img.drawRect(cx, cy, cell, cell, cellBorder);
            }
        } else {
            rme::drawText(img, 8, 9, "MVDG Dilution Grid (9x6)", accent, 1);
            const float minU = gCubeBBox[0], minV = gCubeBBox[1], maxU = gCubeBBox[2], maxV = gCubeBBox[3];
            float sum = 0.0f; int cnt = 0;
            for (int j = 0; j < kMvdgRows; ++j) {
                for (int i = 0; i < kMvdgCols; ++i) {
                    float cu = (i + 0.5f) / kMvdgCols, cv = (j + 0.5f) / kMvdgRows;
                    float dx = std::max({minU - cu, 0.0f, cu - maxU});
                    float dy = std::max({minV - cv, 0.0f, cv - maxV});
                    float dist = std::sqrt(dx*dx + dy*dy);
                    float D = std::clamp(0.06f + dist * 3.4f, 0.0f, 1.0f);
                    sum += D; ++cnt;
                    int cx = i*kMvdgCell, cy = titleH + j*kMvdgCell;
                    Color hc = heat(D); hc.a = 0.95f;
                    img.fillRect(cx + 1, cy + 1, kMvdgCell - 2, kMvdgCell - 2, hc);
                    img.drawRect(cx, cy, kMvdgCell, kMvdgCell, cellBorder);
                }
            }
            gFrameDilution = cnt ? sum / cnt : 0.0f;
        }
        img.toRGBA8(rgba);
    }

    auto* dst = static_cast<uint8_t*>(gMvdg[f].mapped);
    const size_t srcPitch = size_t(kMvdgW) * 4;
    for (int y = 0; y < kMvdgH; ++y)
        std::memcpy(dst + size_t(y) * gMvdg[f].rowPitch, rgba.data() + size_t(y) * srcPitch, srcPitch);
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

    createHostBuffer(VkDeviceSize(verts.size() * sizeof(GVertSSBO)),
                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, gMeshVtxSSBO, gMeshVtxMem, verts.data());
    createHostBuffer(VkDeviceSize(descs.size() * sizeof(DescSSBO)),
                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, gMeshDescSSBO, gMeshDescMem, descs.data());
    createHostBuffer(VkDeviceSize(mb.meshletVertices.size() * 4),
                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, gMeshMVertSSBO, gMeshMVertMem, mb.meshletVertices.data());
    createHostBuffer(VkDeviceSize(mprims.size() * 4),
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
    destroySwapchainObjects();
    createSwapchain(); createMsaaAndDepth(); createFramebuffers();
    writePostDescriptors();   // image views changed — re-point post sets
    gResized = false;
}

void recordCube(VkCommandBuffer cmd, uint32_t imageIndex, const PushConstants& pc, int f) {
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK_CHECK(vkBeginCommandBuffer(cmd, &bi));

    // --- Shadow pass: render the level depth from the light's POV ---
    if (gShadows && gLevelMode) {
        VkClearValue sc; sc.depthStencil = {1.0f, 0};
        VkRenderPassBeginInfo srp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        srp.renderPass = gShadowPass; srp.framebuffer = gShadowFB;
        srp.renderArea.extent = {kShadowDim, kShadowDim};
        srp.clearValueCount = 1; srp.pClearValues = &sc;
        vkCmdBeginRenderPass(cmd, &srp, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport sv{0, 0, float(kShadowDim), float(kShadowDim), 0, 1};
        VkRect2D ssc{{0, 0}, {kShadowDim, kShadowDim}};
        vkCmdSetViewport(cmd, 0, 1, &sv); vkCmdSetScissor(cmd, 0, 1, &ssc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gShadowPipeline);
        ShadowPush sp{}; std::memcpy(sp.lightVP, pc.lightVP, sizeof(sp.lightVP));
        vkCmdPushConstants(cmd, gShadowPipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ShadowPush), &sp);
        VkDeviceSize so = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &gVertexBuffer, &so);
        vkCmdBindIndexBuffer(cmd, gIndexBuffer, 0, VK_INDEX_TYPE_UINT32);
        vkCmdDrawIndexed(cmd, gIndexCount, 1, 0, 0, 0);
        vkCmdEndRenderPass(cmd);
    }

    // --- Scene pass: render geometry into the HDR offscreen target ---
    VkClearValue clears[3];
    clears[0].color = {{0.07f, 0.08f, 0.11f, 1.0f}};
    clears[1].depthStencil = {1.0f, 0};
    clears[2].color = {{0.07f, 0.08f, 0.11f, 1.0f}};
    VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rp.renderPass = gRenderPass; rp.framebuffer = gSceneFB;
    rp.renderArea.extent = gSwapExtent; rp.clearValueCount = 3; rp.pClearValues = clears;
    vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport vpt{0, 0, float(gSwapExtent.width), float(gSwapExtent.height), 0, 1};
    VkRect2D scissor{{0, 0}, gSwapExtent};
    vkCmdSetViewport(cmd, 0, 1, &vpt); vkCmdSetScissor(cmd, 0, 1, &scissor);
    // GPU mesh-shader culling path (task shader cone-culls the 6 face meshlets).
    if (gMeshMode && gMeshSupported && pfnDrawMeshTasks) {
        MeshPush mp{};
        std::memcpy(mp.mvp, pc.mvp, sizeof(mp.mvp));
        mp.eyeLocal[0] = gMeshEyeLocal[0]; mp.eyeLocal[1] = gMeshEyeLocal[1];
        mp.eyeLocal[2] = gMeshEyeLocal[2]; mp.eyeLocal[3] = 0.0f;
        mp.meta[0] = gMeshletCount; mp.meta[1] = mp.meta[2] = mp.meta[3] = 0;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gMeshPipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gMeshPipeLayout, 0, 1, &gMeshSet, 0, nullptr);
        vkCmdPushConstants(cmd, gMeshPipeLayout, VK_SHADER_STAGE_TASK_BIT_EXT | VK_SHADER_STAGE_MESH_BIT_EXT,
                           0, sizeof(MeshPush), &mp);
        pfnDrawMeshTasks(cmd, 1, 1, 1);   // one task workgroup of 6 invocations
        // (overlays drawn below)
    } else {

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gPipelineLayout, 0, 1, &gAlbedoSet, 0, nullptr);
    VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &gVertexBuffer, &offset);
    vkCmdBindIndexBuffer(cmd, gIndexBuffer, 0, VK_INDEX_TYPE_UINT32);

    if (gPageMode) {
        // Page streaming scene: each resident page draws from its own residency
        // -pool slot buffer (loaded from disk), not the shared cube buffer.
        for (const auto& d : gDraws) {
            if (d.slot < 0) continue;
            const PageSlot& s = gSlots[size_t(d.slot)];
            VkDeviceSize off0 = 0;
            vkCmdPushConstants(cmd, gPipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(PushConstants), &d.pc);
            vkCmdBindVertexBuffers(cmd, 0, 1, &s.vbuf, &off0);
            vkCmdBindIndexBuffer(cmd, s.ibuf, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, s.indexCount, 1, 0, 0, 0);
        }
    } else {
        vkCmdPushConstants(cmd, gPipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(PushConstants), &pc);
        if (gClusterCull && gTotalClusters > 0 && !gLevelMode) {
            // Cone-culled draw: submit only the visible clusters (each cube face
            // is 2 triangles = 6 contiguous indices). Backface clusters skipped.
            // Cube-only — disabled while the level mesh is loaded.
            for (int c = 0; c < gTotalClusters; ++c)
                if (gClusterVisible[c])
                    vkCmdDrawIndexed(cmd, 6, 1, uint32_t(c) * 6, 0, 0);
        } else {
            vkCmdDrawIndexed(cmd, gIndexCount, 1, 0, 0, 0);
        }
    }

    }  // end raster (non-mesh-shader) path
    vkCmdEndRenderPass(cmd);   // end scene pass

    // --- Bloom: bright-pass then separable Gaussian blur (half resolution) ---
    auto fsPass = [&](VkFramebuffer fb, VkPipeline pipe, VkPipelineLayout lay,
                      VkDescriptorSet set, const PostPush* push) {
        VkRenderPassBeginInfo r{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        r.renderPass = gBloomPass; r.framebuffer = fb; r.renderArea.extent = gBloomExtent;
        vkCmdBeginRenderPass(cmd, &r, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport v{0, 0, float(gBloomExtent.width), float(gBloomExtent.height), 0, 1};
        VkRect2D sc{{0, 0}, gBloomExtent};
        vkCmdSetViewport(cmd, 0, 1, &v); vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, lay, 0, 1, &set, 0, nullptr);
        if (push) vkCmdPushConstants(cmd, lay, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PostPush), push);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRenderPass(cmd);
    };
    fsPass(gBloomFB[0], gBrightPipe, gPostLayout, gBrightSet, nullptr);     // bright -> bloom[0]
    PostPush bh{}; bh.params[0] = 1.0f / float(gBloomExtent.width);
    fsPass(gBloomFB[1], gBlurPipe, gPostLayout, gBlurSet[0], &bh);          // blur H: bloom[0] -> bloom[1]
    PostPush bv{}; bv.params[1] = 1.0f / float(gBloomExtent.height);
    fsPass(gBloomFB[0], gBlurPipe, gPostLayout, gBlurSet[1], &bv);          // blur V: bloom[1] -> bloom[0]

    // --- Composite pass: tonemap (scene + bloom) -> swapchain, then overlays ---
    VkRenderPassBeginInfo crp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    crp.renderPass = gCompositePass; crp.framebuffer = gFramebuffers[imageIndex];
    crp.renderArea.extent = gSwapExtent;
    vkCmdBeginRenderPass(cmd, &crp, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdSetViewport(cmd, 0, 1, &vpt); vkCmdSetScissor(cmd, 0, 1, &scissor);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gCompositePipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gCompLayout, 0, 1, &gCompSet, 0, nullptr);
    PostPush cp{}; cp.params[0] = gBloom ? 1.1f : 0.0f;   // bloom strength
    vkCmdPushConstants(cmd, gCompLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PostPush), &cp);
    vkCmdDraw(cmd, 3, 1, 0, 0);

    // MVDG dilution overlay (bottom-left widget) — post-bloom, crisp.
    if (gShowMvdg || gPageMode) {
        HudPush hp{};
        hp.ndcMin[0] = -0.97f; hp.ndcMin[1] = 0.24f;
        hp.ndcMax[0] = -0.46f; hp.ndcMax[1] = 0.86f;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gHudPipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gHudPipeLayout, 0, 1, &gMvdg[f].descriptor, 0, nullptr);
        vkCmdPushConstants(cmd, gHudPipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(HudPush), &hp);
        vkCmdDraw(cmd, 6, 1, 0, 0);
    }
    // 2D HUD overlay (top-left panel).
    {
        const float marginX = 12.0f, marginY = 12.0f;
        float W = float(gSwapExtent.width), H = float(gSwapExtent.height);
        HudPush hp{};
        hp.ndcMin[0] = 2.0f * (marginX) / W - 1.0f;
        hp.ndcMin[1] = 2.0f * (marginY) / H - 1.0f;
        hp.ndcMax[0] = 2.0f * (marginX + kHudW) / W - 1.0f;
        hp.ndcMax[1] = 2.0f * (marginY + kHudH) / H - 1.0f;
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gHudPipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gHudPipeLayout, 0, 1, &gHud[f].descriptor, 0, nullptr);
        vkCmdPushConstants(cmd, gHudPipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(HudPush), &hp);
        vkCmdDraw(cmd, 6, 1, 0, 0);
    }

    vkCmdEndRenderPass(cmd);
    VK_CHECK(vkEndCommandBuffer(cmd));
}

void drawFrame(const PushConstants& pc) {
    uint32_t f = gFrame % kFramesInFlight;
    vkWaitForFences(gDevice, 1, &gInFlight[f], VK_TRUE, UINT64_MAX);
    uint32_t imageIndex = 0;
    VkResult acq = vkAcquireNextImageKHR(gDevice, gSwapchain, UINT64_MAX, gImageAvail[f], VK_NULL_HANDLE, &imageIndex);
    if (acq == VK_ERROR_OUT_OF_DATE_KHR) { recreateSwapchain(); return; }
    if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) VK_CHECK(acq);
    gLastImageIndex = imageIndex;
    vkResetFences(gDevice, 1, &gInFlight[f]);
    updateHud(f);                          // safe: fence wait above guarantees frame f's prior use is done
    if (gShowMvdg || gPageMode) updateMvdg(f);
    vkResetCommandBuffer(gCmd[f], 0);
    recordCube(gCmd[f], imageIndex, pc, f);
    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.waitSemaphoreCount = 1; submit.pWaitSemaphores = &gImageAvail[f]; submit.pWaitDstStageMask = &waitStage;
    submit.commandBufferCount = 1; submit.pCommandBuffers = &gCmd[f];
    submit.signalSemaphoreCount = 1; submit.pSignalSemaphores = &gRenderDone[imageIndex];
    VK_CHECK(vkQueueSubmit(gQueue, 1, &submit, gInFlight[f]));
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

bool keyDown(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

std::string pagePath(int i) {
    char buf[64]; std::snprintf(buf, sizeof(buf), "out/pages/page_%02d.rmp", i);
    return buf;
}

// Disk format: [u32 vc][u32 ic][Vertex*vc][u32*ic].
void writePageFile(const std::string& path, const rme::Mesh& m) {
    std::ofstream f(path, std::ios::binary);
    uint32_t vc = uint32_t(m.vertices.size());
    uint32_t ic = uint32_t(m.triangles.size() * 3);
    f.write(reinterpret_cast<const char*>(&vc), 4);
    f.write(reinterpret_cast<const char*>(&ic), 4);
    f.write(reinterpret_cast<const char*>(m.vertices.data()), std::streamsize(vc * sizeof(rme::Vertex)));
    for (const auto& t : m.triangles) {
        f.write(reinterpret_cast<const char*>(&t.a), 4);
        f.write(reinterpret_cast<const char*>(&t.b), 4);
        f.write(reinterpret_cast<const char*>(&t.c), 4);
    }
}

// Runs on a background thread (pure file I/O, touches no GPU / globals).
PageData readPageFile(std::string path) {
    PageData d;
    std::ifstream f(path, std::ios::binary);
    if (!f) return d;
    uint32_t vc = 0, ic = 0;
    f.read(reinterpret_cast<char*>(&vc), 4);
    f.read(reinterpret_cast<char*>(&ic), 4);
    d.verts.resize(vc); f.read(reinterpret_cast<char*>(d.verts.data()), std::streamsize(vc * sizeof(rme::Vertex)));
    d.idx.resize(ic);   f.read(reinterpret_cast<char*>(d.idx.data()),   std::streamsize(ic * 4));
    return d;
}

void writePageFiles() {
    std::filesystem::create_directories("out/pages");
    for (int i = 0; i < kPageCount; ++i) {
        // Vary subdivision so pages differ in shape AND file size (real chunks).
        rme::Mesh m = rme::makeFacetedCoreMesh(8 + (i % 4), 16 + (i % 6) * 2);
        writePageFile(pagePath(i), m);
    }
    std::printf("[info] wrote %d page files to out/pages/\n", kPageCount);
}

void createPageSlots() {
    gSlots.resize(kPageSlotMax);
    gFreeSlots.clear();
    for (int i = 0; i < kPageSlotMax; ++i) {
        PageSlot& s = gSlots[size_t(i)];
        auto mk = [&](VkDeviceSize sz, VkBufferUsageFlags usage, VkBuffer& b, VkDeviceMemory& mem, void*& map) {
            VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            bi.size = sz; bi.usage = usage; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            VK_CHECK(vkCreateBuffer(gDevice, &bi, nullptr, &b));
            VkMemoryRequirements req{}; vkGetBufferMemoryRequirements(gDevice, b, &req);
            VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            ai.allocationSize = req.size;
            ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            VK_CHECK(vkAllocateMemory(gDevice, &ai, nullptr, &mem));
            VK_CHECK(vkBindBufferMemory(gDevice, b, mem, 0));
            VK_CHECK(vkMapMemory(gDevice, mem, 0, sz, 0, &map));   // persistently mapped
        };
        mk(kSlotVBytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, s.vbuf, s.vmem, s.vmap);
        mk(kSlotIBytes, VK_BUFFER_USAGE_INDEX_BUFFER_BIT,  s.ibuf, s.imem, s.imap);
        gFreeSlots.push_back(i);
    }
    std::printf("[info] residency pool: %d slots (VRAM budget)\n", kPageSlotMax);
}

void destroyPageSlots() {
    for (auto& s : gSlots) {
        if (s.vbuf) vkDestroyBuffer(gDevice, s.vbuf, nullptr);
        if (s.vmem) vkFreeMemory(gDevice, s.vmem, nullptr);
        if (s.ibuf) vkDestroyBuffer(gDevice, s.ibuf, nullptr);
        if (s.imem) vkFreeMemory(gDevice, s.imem, nullptr);
    }
    gSlots.clear();
}

void initPages() {
    gPages.clear();
    gPages.resize(kPageCount);
    float off = (kPageGridN - 1) * 0.5f * kPageSpacing;
    int idx = 0;
    for (int z = 0; z < kPageGridN; ++z) {
        for (int x = 0; x < kPageGridN; ++x) {
            gPages[size_t(idx)].pos   = { x * kPageSpacing - off, 0.0f, z * kPageSpacing - off };
            gPages[size_t(idx)].phase = float(idx) * 0.7f;
            ++idx;
        }
    }
}

// DPA in action with real disk I/O + a fence-safe residency pool:
//   distance -> dilution -> rank -> budget; load = async disk read -> slot upload;
//   evict = return slot to a pending-free list that drains after frames-in-flight.
void updatePageStreaming(float dt, rme::Vec3 eye) {
    using rme::RMEResidencyState;

    // 0. Drain pending slot frees that are now past the safe-release frame.
    for (size_t k = 0; k < gPendingFree.size();) {
        if (gFrame >= gPendingFree[k].safeFrame) {
            gFreeSlots.push_back(gPendingFree[k].slot);
            gPendingFree[k] = gPendingFree.back(); gPendingFree.pop_back();
        } else ++k;
    }

    // 1. Contribution + ranking; top kPageBudget are wanted resident.
    for (auto& p : gPages) {
        rme::Vec3 d = p.pos - eye;
        float dist2 = std::max(0.25f, d.x*d.x + d.y*d.y + d.z*d.z);
        p.dilution = 1.0f / dist2;
    }
    std::vector<int> order(gPages.size());
    for (int i = 0; i < int(gPages.size()); ++i) order[i] = i;
    std::sort(order.begin(), order.end(),
              [&](int a, int b){ return gPages[a].dilution > gPages[b].dilution; });
    std::vector<bool> wanted(gPages.size(), false);
    for (int i = 0; i < kPageBudget && i < int(order.size()); ++i) wanted[order[i]] = true;

    gResidentCount = 0; gStreamingCount = 0;
    for (int i = 0; i < int(gPages.size()); ++i) {
        Page& p = gPages[size_t(i)];
        if (wanted[i]) {
            // Kick off an async disk read when first wanted.
            if (p.state == RMEResidencyState::NotResident && !p.loading) {
                p.loading = true;
                p.state   = RMEResidencyState::Streaming;
                p.future  = std::async(std::launch::async, readPageFile, pagePath(i)).share();
            }
            // When the read finishes and a slot is free, upload to GPU -> Resident.
            if (p.loading && p.future.valid() &&
                p.future.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                if (!gFreeSlots.empty()) {
                    const PageData& pd = p.future.get();
                    int slot = gFreeSlots.back(); gFreeSlots.pop_back();
                    PageSlot& s = gSlots[size_t(slot)];
                    std::memcpy(s.vmap, pd.verts.data(), pd.verts.size() * sizeof(rme::Vertex));
                    std::memcpy(s.imap, pd.idx.data(),   pd.idx.size() * 4);
                    s.indexCount = uint32_t(pd.idx.size());
                    p.slot = slot; p.loading = false;
                    p.state = RMEResidencyState::Resident; p.fade = 0.0f;
                    gBytesLoaded += pd.verts.size() * sizeof(rme::Vertex) + pd.idx.size() * 4;
                    ++gDiskReads;
                }
            }
            if (p.state == RMEResidencyState::Resident)
                p.fade = std::min(1.0f, p.fade + dt / kStreamSecs);   // cosmetic fade-in
        } else {
            // Evict: release the slot via the fence-safe pending list.
            if (p.state == RMEResidencyState::Resident || p.state == RMEResidencyState::Streaming) {
                if (p.slot >= 0) {
                    gPendingFree.push_back({p.slot, gFrame + uint64_t(kFramesInFlight) + 1});
                    p.slot = -1;
                }
                p.loading = false; p.future = {};
                p.state = RMEResidencyState::NotResident; p.fade = 0.0f;
            }
        }
        if (p.state == RMEResidencyState::Resident)  ++gResidentCount;
        if (p.state == RMEResidencyState::Streaming) ++gStreamingCount;
    }
}

} // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    HINSTANCE hInst = GetModuleHandle(nullptr);
    createWindow(hInst);
    createInstance(); createSurface(hInst); pickPhysicalDevice(); pickSampleCount(); createDevice();
    createSwapchain(); createMsaaAndDepth(); createRenderPass(); createFramebuffers();
    buildLevel(); createLevelBuffers(); createCommandsAndSync();
    createShadowResources();    // before albedo — albedo set binding 1 samples the shadow map
    createAlbedoTexture();      // before createPipeline — vertex pipeline layout needs gAlbedoSetLayout
    createPipeline();
    createPostResources();      // bloom + composite pipelines (need gBloomPass/gCompositePass)
    writePostDescriptors();     // point post sets at the scene/bloom image views
    createHud(); createHudPipeline();
    createMeshResources();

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
    const uint64_t kShotFrame = 45;
    gCapturePath = gShotPath;

    auto t0 = std::chrono::high_resolution_clock::now();
    auto last = t0, lastReport = t0; uint64_t frames = 0;

    while (!gQuit) {
        MSG m; while (PeekMessage(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessage(&m); }
        if (gQuit) break;
        auto now = std::chrono::high_resolution_clock::now();
        float dt = std::chrono::duration<float>(now - last).count(); last = now;
        float t  = std::chrono::duration<float>(now - t0).count();

        // --- v0.8 input -> player controller (replaces inline fly logic) ---
        rme::InputState in;
        in.set(rme::Key::Forward,     keyDown('W'));
        in.set(rme::Key::Back,        keyDown('S'));
        in.set(rme::Key::StrafeLeft,  keyDown('A'));
        in.set(rme::Key::StrafeRight, keyDown('D'));
        in.set(rme::Key::Up,          keyDown('E'));
        in.set(rme::Key::Down,        keyDown('Q'));
        in.set(rme::Key::LookLeft,    keyDown(VK_LEFT));
        in.set(rme::Key::LookRight,   keyDown(VK_RIGHT));
        in.set(rme::Key::LookUp,      keyDown(VK_UP));
        in.set(rme::Key::LookDown,    keyDown(VK_DOWN));
        gPlayer.update(in, dt);

        // --- v0.9 collision (walk mode): ground clamp + push out of every level
        //     collider (walls / crates / props), then test the goal trigger. ---
        if (!gPlayer.fly) {
            float floorEye = gFloorY + gEyeHeight;
            if (gPlayer.position.y < floorEye) gPlayer.position.y = floorEye;
            gHitObstacle = false;
            auto resolve = [&](const rme::AABB& box) {
                rme::Sphere s{gPlayer.position, gPlayer.radius};
                rme::Vec3 push;
                if (rme::sphereVsAABB(s, box, push)) {
                    gPlayer.position = gPlayer.position + push;   // re-resolve per box
                    gHitObstacle = true;
                }
            };
            if (gLevelMode) { for (const auto& box : gLevel.colliders) resolve(box); }
            else            { resolve(gCubeAABB); }
            gGrounded = (gPlayer.position.y <= floorEye + 0.01f);
            if (gLevelMode && !gWin) {
                rme::Sphere ps{gPlayer.position, gPlayer.radius};
                rme::Vec3 dummy;
                if (rme::sphereVsAABB(ps, gLevel.goal, dummy)) {
                    gWin = true;
                    std::printf("[game] *** OBJECTIVE COMPLETE - reached the goal pad! ***\n");
                }
            }
        } else { gGrounded = false; gHitObstacle = false; }

        // Sync legacy globals used downstream (cone cull, HUD, etc.).
        gEye = gPlayer.position; gYaw = gPlayer.yaw; gPitch = gPlayer.pitch;
        rme::Vec3 fwd = gPlayer.forward();
        rme::Vec3 up{0,1,0};

        const float aspect = float(gSwapExtent.width) / float(gSwapExtent.height);
        rme::Vec3 camEye = gEye, tgt = gPlayer.target();
        if (gShotPath && gShotOver) {            // elevated 3/4 overview for the screenshot
            camEye = {0.0f, 11.0f, -8.0f};
            tgt    = {0.5f, 0.0f,  1.5f};
        }
        rme::Camera cam(camEye, tgt, up, 60.0f * 3.14159265f / 180.0f, aspect, 0.05f, 200.0f);
        float vpArr[16]; cam.viewProj(vpArr);
        Matrix viewProj; std::memcpy(&viewProj._11, vpArr, sizeof(vpArr));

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

        // Project the rotated cube's 8 corners to screen UV [0,1] for the MVDG
        // dilution heatmap: cells the cube covers read low dilution (full),
        // empty regions read high dilution (sparse).
        {
            float minU = 1e9f, minV = 1e9f, maxU = -1e9f, maxV = -1e9f;
            for (int c = 0; c < 8; ++c) {
                DirectX::SimpleMath::Vector3 lc(
                    (c & 1) ? 1.0f : -1.0f, (c & 2) ? 1.0f : -1.0f, (c & 4) ? 1.0f : -1.0f);
                DirectX::SimpleMath::Vector3 wc = DirectX::SimpleMath::Vector3::Transform(lc, model);
                rme::Vec3 sp = cam.project({wc.x, wc.y, wc.z}, 1, 1);
                minU = std::min(minU, sp.x); maxU = std::max(maxU, sp.x);
                minV = std::min(minV, sp.y); maxV = std::max(maxV, sp.y);
            }
            gCubeBBox[0] = minU; gCubeBBox[1] = minV; gCubeBBox[2] = maxU; gCubeBBox[3] = maxV;
        }

        // Cone-based cluster culling (Task 3): test each face-cluster against the
        // camera in the cube's local space (model is a pure rotation, so invert
        // = transpose; transform the eye into local space and run the cone test).
        {
            Matrix invModel = model.Invert();
            DirectX::SimpleMath::Vector3 eyeLocal =
                DirectX::SimpleMath::Vector3::Transform({gEye.x, gEye.y, gEye.z}, invModel);
            rme::Vec3 el{eyeLocal.x, eyeLocal.y, eyeLocal.z};
            gMeshEyeLocal[0] = el.x; gMeshEyeLocal[1] = el.y; gMeshEyeLocal[2] = el.z;  // for mesh-shader task cull
            int vis = 0;
            for (int c = 0; c < gTotalClusters && c < int(gClusterVisible.size()); ++c) {
                bool culled = rme::coneBackfaceCulled(gClusters[size_t(c)], el);
                gClusterVisible[size_t(c)] = !culled;
                if (!culled) ++vis;
            }
            gVisibleClusters = vis;
        }

        // Point light orbits above the room so specular highlights sweep across
        // the props as the player moves (lit mode = mode 5).
        float la = t * 0.5f;
        rme::Vec3 lightPos{ 4.0f * std::cos(la), 5.0f, 4.0f * std::sin(la) + 0.5f };

        // Shadow camera: the light looking at the room center (wide FOV covers the floor).
        rme::Camera lightCam(lightPos, {0.0f, 0.0f, 0.0f}, rme::Vec3{0, 1, 0},
                             1.75f, 1.0f, 0.5f, 40.0f);
        float lvp[16]; lightCam.viewProj(lvp);

        PushConstants pc{};
        std::memcpy(pc.mvp,     &mvp._11,   sizeof(pc.mvp));
        std::memcpy(pc.model,   &model._11, sizeof(pc.model));
        std::memcpy(pc.lightVP, lvp,        sizeof(pc.lightVP));
        pc.params[0] = float(gMode);
        pc.params[1] = 1.0f;
        pc.params[2] = (gShadows && gLevelMode) ? 1.0f : 0.0f;
        pc.lightPos[0] = lightPos.x; pc.lightPos[1] = lightPos.y; pc.lightPos[2] = lightPos.z; pc.lightPos[3] = 1.0f;
        pc.eyePos[0]   = camEye.x;   pc.eyePos[1]   = camEye.y;   pc.eyePos[2]   = camEye.z;   pc.eyePos[3]   = 1.0f;
        gCaptureNow = (gShotPath && gFrame == kShotFrame);
        drawFrame(pc);
        if (gCaptureNow) gQuit = true;

        frames++;
        if (std::chrono::duration<float>(now - lastReport).count() >= 1.0f) {
            gFps = float(frames);
            std::printf("[fps] %llu  mode=%d\n", (unsigned long long)frames, gMode);
            frames = 0; lastReport = now;
        }
    }
    cleanup();
    std::printf("[info] clean shutdown\n");
    return 0;
}
