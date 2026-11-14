#pragma once
// RME Vulkan viewport — shared engine state.
// Holds the constants, types, and (C++17 inline) globals shared between the open
// renderer TU (vk_viewport.cpp) and the CORE/moat TU (viewer_moat.cpp). Splitting
// the file into translation units required lifting this state out of the old
// anonymous namespace into a named one (rmevk) so both TUs link to one instance.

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
#include "rme/scene/SceneFile.hpp"
#include "rme/asset/AssetImport.hpp"
#include "rme/asset/GltfModel.hpp"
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

namespace rmevk {

// ---- constants -------------------------------------------------------------
constexpr uint32_t kInitW = 1280;
constexpr uint32_t kInitH = 720;
constexpr int      kFramesInFlight = 2;
constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;
constexpr uint32_t kShadowDim   = 2048;
constexpr VkFormat kHdrFormat   = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr int kHudW = 520;
constexpr int kHudH = 116;
constexpr int kMvdgCols = 9;
constexpr int kMvdgRows = 6;
constexpr int kMvdgCell = 30;
constexpr int kMvdgTitleH = 24;
constexpr int kMvdgW = kMvdgCols * kMvdgCell;                  // 270
constexpr int kMvdgH = kMvdgRows * kMvdgCell + kMvdgTitleH;    // 204
constexpr int kPageGridN   = 5;                                // 5x5 = 25 pages
constexpr int kPageCount   = kPageGridN * kPageGridN;
constexpr int kPageBudget  = 12;                               // max resident pages
constexpr float kPageSpacing = 2.2f;
constexpr float kStreamSecs  = 0.45f;
constexpr int kPageSlotMax = kPageBudget;
constexpr VkDeviceSize kSlotVBytes = 64 * 1024;
constexpr VkDeviceSize kSlotIBytes = 48 * 1024;

// ---- types -----------------------------------------------------------------
struct PostPush { float params[4]; };   // x = bloom strength / blur dir packed

struct PushConstants {
    float mvp[16];
    float model[16];
    float params[4];   // x=shading mode, y=brightness, z=shadows on, w spare
    float lightPos[4]; // xyz = point-light world position
    float eyePos[4];   // xyz = camera world position
    float lightVP[16]; // light view-proj (shadow map sampling)
};  // 240 bytes (<= 256 maxPushConstantsSize on RTX 3070)

struct ShadowPush { float lightVP[16]; };

struct SkyPush { float invVP[16]; };   // inverse(viewProj), D3D-style (pre Y-flip), for background ray reconstruction

struct HudFrame {
    VkImage        image  = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView    view   = VK_NULL_HANDLE;
    void*          mapped = nullptr;
    VkDeviceSize   rowPitch = 0;
    VkDescriptorSet descriptor = VK_NULL_HANDLE;
};

struct HudPush { float ndcMin[2]; float ndcMax[2]; };

struct GVertSSBO { float pos[4]; float nrm[4]; float col[4]; };                  // 48 B std430
struct DescSSBO  { uint32_t off[4]; float coneAxisCos[4]; float centerRadius[4]; };
struct MeshPush  { float mvp[16]; float eyeLocal[4]; uint32_t meta[4]; };        // meta.x = meshletCount

// ---- GPU skinning (skeletal animation) -------------------------------------
constexpr uint32_t kMaxBones = 64;
struct SkinVertex { float pos[3]; float nrm[3]; float uv[2]; float w[4]; uint32_t j[4]; };   // up to 4 bone influences
struct JointUBO   { float joints[kMaxBones][16]; };                              // per-frame skinning matrices

struct PageData {
    std::vector<rme::Vertex> verts;
    std::vector<uint32_t>    idx;
};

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
    float dilution = 0.0f;
    float fade     = 0.0f;
    float phase    = 0.0f;
    int   slot     = -1;
    bool  loading  = false;
    std::shared_future<PageData> future;
};

struct PendingFree { int slot; uint64_t safeFrame; };
struct DrawItem    { PushConstants pc; int slot; };

// ---- globals (one shared instance via C++17 inline) ------------------------
inline HWND     gHwnd    = nullptr;
inline bool     gQuit    = false;
inline bool     gResized = false;
inline uint32_t gWidth   = kInitW;
inline uint32_t gHeight  = kInitH;
inline int      gMode    = 5;

inline VkInstance       gInstance  = VK_NULL_HANDLE;
inline VkSurfaceKHR     gSurface   = VK_NULL_HANDLE;
inline VkPhysicalDevice gPhys      = VK_NULL_HANDLE;
inline VkDevice         gDevice    = VK_NULL_HANDLE;
inline uint32_t         gGfxFamily = 0;
inline VkQueue          gQueue     = VK_NULL_HANDLE;
inline VkSampleCountFlagBits gSamples = VK_SAMPLE_COUNT_1_BIT;

inline VkSwapchainKHR             gSwapchain  = VK_NULL_HANDLE;
inline VkFormat                   gSwapFormat = VK_FORMAT_B8G8R8A8_UNORM;
inline VkExtent2D                 gSwapExtent{kInitW, kInitH};
inline std::vector<VkImage>       gSwapImages;
inline std::vector<VkImageView>   gSwapViews;
inline uint32_t                   gLastImageIndex = 0;
inline const char*                gCapturePath    = nullptr;
inline bool                       gCaptureNow     = false;
inline std::vector<VkFramebuffer> gFramebuffers;

inline VkImage        gMsaaImage  = VK_NULL_HANDLE;
inline VkDeviceMemory gMsaaMemory = VK_NULL_HANDLE;
inline VkImageView    gMsaaView   = VK_NULL_HANDLE;
inline VkImage        gDepthImage  = VK_NULL_HANDLE;
inline VkDeviceMemory gDepthMemory = VK_NULL_HANDLE;
inline VkImageView    gDepthView   = VK_NULL_HANDLE;

inline VkRenderPass     gRenderPass     = VK_NULL_HANDLE;
inline VkPipelineLayout gPipelineLayout = VK_NULL_HANDLE;
inline VkPipeline       gPipeline       = VK_NULL_HANDLE;
inline VkCommandPool    gCmdPool        = VK_NULL_HANDLE;

inline VkImage          gShadowImage     = VK_NULL_HANDLE;
inline VkDeviceMemory   gShadowMem       = VK_NULL_HANDLE;
inline VkImageView      gShadowView      = VK_NULL_HANDLE;
inline VkSampler        gShadowSampler   = VK_NULL_HANDLE;
inline VkRenderPass     gShadowPass      = VK_NULL_HANDLE;
inline VkFramebuffer    gShadowFB        = VK_NULL_HANDLE;
inline VkPipelineLayout gShadowPipeLayout = VK_NULL_HANDLE;
inline VkPipeline       gShadowPipeline  = VK_NULL_HANDLE;
inline bool             gShadows         = true;

// Procedural sky drawn as a background in the HDR scene pass; its skyColor() is
// shared with cube.frag's IBL so metal reflections match the visible sky.
inline VkPipelineLayout gSkyLayout   = VK_NULL_HANDLE;
inline VkPipeline       gSkyPipeline = VK_NULL_HANDLE;
inline float            gSkyInvVP[16]{};   // inverse(viewProj) for the current frame

// Cel-shading outline: inverted-hull pass (expand back-faces along the normal,
// draw dark). Reuses gPipelineLayout. Drawn for toon (GIMI) props.
inline VkPipeline       gOutlinePipeline = VK_NULL_HANDLE;

// GPU skinning demo: a procedurally-rigged mesh + per-frame joint matrices.
inline VkBuffer              gSkinVB = VK_NULL_HANDLE, gSkinIB = VK_NULL_HANDLE;
inline VkDeviceMemory        gSkinVM = VK_NULL_HANDLE, gSkinIM = VK_NULL_HANDLE;
inline uint32_t              gSkinIndexCount = 0;
inline VkPipelineLayout      gSkinLayout    = VK_NULL_HANDLE;
inline VkPipeline            gSkinPipeline  = VK_NULL_HANDLE;
inline VkDescriptorSetLayout gSkinSetLayout = VK_NULL_HANDLE;
inline VkDescriptorPool      gSkinPool      = VK_NULL_HANDLE;
inline std::array<VkBuffer,       kFramesInFlight> gJointBuf{};
inline std::array<VkDeviceMemory, kFramesInFlight> gJointMem{};
inline std::array<void*,          kFramesInFlight> gJointMapped{};
inline std::array<VkDescriptorSet,kFramesInFlight> gJointSet{};
// Skinned-model base-color texture (set 1 on the skin pipeline).
inline VkDescriptorSetLayout gSkinTexSetLayout = VK_NULL_HANDLE;
inline VkDescriptorSet       gSkinTexSet       = VK_NULL_HANDLE;
inline VkImage               gSkinTexImg = VK_NULL_HANDLE;
inline VkDeviceMemory        gSkinTexMem = VK_NULL_HANDLE;
inline VkImageView           gSkinTexView = VK_NULL_HANDLE;
inline bool                  gSkinReady = false;
inline float                 gAnimTime  = 0.0f;   // seconds, for procedural joint animation
inline int                   gGltfAnim  = 0;      // active glTF animation clip (K cycles)
inline int                   gGltfAnimCount = 0;

inline VkImage          gSceneImg      = VK_NULL_HANDLE;
inline VkDeviceMemory   gSceneMem      = VK_NULL_HANDLE;
inline VkImageView      gSceneView     = VK_NULL_HANDLE;
inline VkImage          gBloomImg[2]   = {VK_NULL_HANDLE, VK_NULL_HANDLE};
inline VkDeviceMemory   gBloomMem[2]   = {VK_NULL_HANDLE, VK_NULL_HANDLE};
inline VkImageView      gBloomView[2]  = {VK_NULL_HANDLE, VK_NULL_HANDLE};
inline VkExtent2D       gBloomExtent{};
inline VkFramebuffer    gSceneFB       = VK_NULL_HANDLE;
inline VkFramebuffer    gBloomFB[2]    = {VK_NULL_HANDLE, VK_NULL_HANDLE};
inline VkRenderPass     gBloomPass     = VK_NULL_HANDLE;
inline VkRenderPass     gCompositePass = VK_NULL_HANDLE;
inline VkSampler        gPostSampler   = VK_NULL_HANDLE;
inline VkDescriptorSetLayout gPostSetLayout = VK_NULL_HANDLE;
inline VkDescriptorSetLayout gCompSetLayout = VK_NULL_HANDLE;
inline VkDescriptorPool gPostPool      = VK_NULL_HANDLE;
inline VkDescriptorSet  gBrightSet     = VK_NULL_HANDLE;
inline VkDescriptorSet  gBlurSet[2]    = {VK_NULL_HANDLE, VK_NULL_HANDLE};
inline VkDescriptorSet  gCompSet       = VK_NULL_HANDLE;
inline VkPipelineLayout gPostLayout    = VK_NULL_HANDLE;
inline VkPipelineLayout gCompLayout    = VK_NULL_HANDLE;
inline VkPipeline       gBrightPipe    = VK_NULL_HANDLE;
inline VkPipeline       gBlurPipe      = VK_NULL_HANDLE;
inline VkPipeline       gCompositePipe = VK_NULL_HANDLE;
inline bool             gBloom         = true;

inline VkBuffer       gVertexBuffer = VK_NULL_HANDLE;
inline VkDeviceMemory gVertexMemory = VK_NULL_HANDLE;
inline VkBuffer       gIndexBuffer  = VK_NULL_HANDLE;
inline VkDeviceMemory gIndexMemory  = VK_NULL_HANDLE;
inline uint32_t       gIndexCount   = 0;

// Player avatar (blocky humanoid) — drawn at the player transform in 3rd person.
inline VkBuffer       gAvatarVB = VK_NULL_HANDLE;
inline VkDeviceMemory gAvatarVM = VK_NULL_HANDLE;
inline VkBuffer       gAvatarIB = VK_NULL_HANDLE;
inline VkDeviceMemory gAvatarIM = VK_NULL_HANDLE;
inline uint32_t       gAvatarIndexCount = 0;
inline Matrix         gAvatarModel = Matrix::Identity;   // world transform this frame
inline bool           gThirdPerson = true;               // V toggles 1st/3rd person
inline bool           gPBR         = true;               // J toggles PBR vs Blinn-Phong

// Textured props (RenderWare .dff + .txd) — Godot-style per-surface texture binding.
struct GpuSurface { uint32_t firstIndex = 0, indexCount = 0; VkDescriptorSet set = VK_NULL_HANDLE;
                    float metallic = -1.0f, roughness = -1.0f; };  // <0 = use the prop default
struct GpuProp {
    VkBuffer       vb = VK_NULL_HANDLE, ib = VK_NULL_HANDLE;
    VkDeviceMemory vm = VK_NULL_HANDLE, im = VK_NULL_HANDLE;
    uint32_t       indexCount = 0;
    float          metallic = 0.0f, roughness = 0.6f;
    bool           toon = false;   // cel-shaded (GIMI/Genshin char): banded light + outline pass
    std::vector<GpuSurface>     surfaces;
    std::vector<VkImage>        texImgs;   // owned GPU textures
    std::vector<VkDeviceMemory> texMems;
    std::vector<VkImageView>    texViews;
};
inline std::vector<GpuProp> gProps;
inline VkDescriptorPool     gPropPool = VK_NULL_HANDLE;
// 2x2 white fallback for materials with no / missing texture (so they shade plain,
// not with the debug checker albedo).
inline VkImage              gWhiteImg = VK_NULL_HANDLE;
inline VkDeviceMemory       gWhiteMem = VK_NULL_HANDLE;
inline VkImageView          gWhiteView = VK_NULL_HANDLE;
inline VkImage              gTireImg = VK_NULL_HANDLE;    // dark tire fallback (wheels)
inline VkDeviceMemory       gTireMem = VK_NULL_HANDLE;
inline VkImageView          gTireView = VK_NULL_HANDLE;

inline std::array<VkCommandBuffer, kFramesInFlight> gCmd{};
inline std::array<VkSemaphore,     kFramesInFlight> gImageAvail{};
inline std::array<VkFence,         kFramesInFlight> gInFlight{};
inline std::vector<VkSemaphore>                     gRenderDone;

inline uint32_t gFrame = 0;
inline uint64_t gRenderTargetGeneration=0;
inline bool gDebugMarkersEnabled=false;

inline rme::Vec3 gEye{3.0f, 2.25f, 3.5f};
inline float     gYaw = 0.0f, gPitch = 0.0f;

inline rme::PlayerController gPlayer;
inline rme::AABB gCubeAABB{{-1,-1,-1},{1,1,1}};
inline float gFloorY = -1.0f, gEyeHeight = 1.6f;
inline bool  gGrounded = false, gHitObstacle = false;

inline rme::Level gLevel;
inline std::string gScenePath="scenes/mini.rmscene";
inline rme::SceneDocument gSceneDocument;
inline bool gHasSceneDocument=false;
inline bool gLevelMode = true;
inline bool gWin       = false;

inline std::array<HudFrame, kFramesInFlight> gHud{};
inline VkSampler             gHudSampler   = VK_NULL_HANDLE;
inline VkDescriptorSetLayout gHudSetLayout = VK_NULL_HANDLE;
inline VkDescriptorPool      gHudPool      = VK_NULL_HANDLE;
inline VkPipelineLayout      gHudPipeLayout = VK_NULL_HANDLE;
inline VkPipeline            gHudPipeline   = VK_NULL_HANDLE;
inline float gFps = 0.0f;

inline std::array<HudFrame, kFramesInFlight> gMvdg{};
inline bool  gShowMvdg = false;
inline float gCubeBBox[4] = {0.4f, 0.4f, 0.6f, 0.6f};
inline float gFrameDilution = 0.0f;

inline std::vector<rme::ClusterInfo> gClusters;
inline std::array<bool, 16> gClusterVisible{};
inline int  gVisibleClusters = 0;
inline int  gTotalClusters   = 0;
inline bool gClusterCull     = false;

inline std::vector<Page> gPages;
inline bool gPageMode      = false;
inline int  gResidentCount = 0;
inline int  gStreamingCount = 0;
inline std::vector<PageSlot> gSlots;
inline std::vector<int>      gFreeSlots;
inline std::vector<PendingFree> gPendingFree;
inline uint64_t gBytesLoaded = 0;
inline uint32_t gDiskReads   = 0;
inline std::vector<DrawItem> gDraws;

inline bool gMeshSupported = false;
inline bool gMeshMode      = false;
inline PFN_vkCmdDrawMeshTasksEXT pfnDrawMeshTasks = nullptr;
inline VkBuffer       gMeshVtxSSBO = VK_NULL_HANDLE, gMeshDescSSBO = VK_NULL_HANDLE;
inline VkBuffer       gMeshMVertSSBO = VK_NULL_HANDLE, gMeshMPrimSSBO = VK_NULL_HANDLE;
inline VkDeviceMemory gMeshVtxMem  = VK_NULL_HANDLE, gMeshDescMem = VK_NULL_HANDLE;
inline VkDeviceMemory gMeshMVertMem = VK_NULL_HANDLE, gMeshMPrimMem = VK_NULL_HANDLE;
inline VkDescriptorSetLayout gMeshSetLayout = VK_NULL_HANDLE;
inline VkDescriptorPool      gMeshPool      = VK_NULL_HANDLE;
inline VkDescriptorSet       gMeshSet       = VK_NULL_HANDLE;
inline VkPipelineLayout      gMeshPipeLayout = VK_NULL_HANDLE;
inline VkPipeline            gMeshPipeline   = VK_NULL_HANDLE;
inline uint32_t gMeshletCount = 0;
inline float gMeshEyeLocal[3] = {0, 0, 0};

inline VkImage        gAlbedoImage = VK_NULL_HANDLE;
inline VkDeviceMemory gAlbedoMem   = VK_NULL_HANDLE;
inline VkImageView    gAlbedoView  = VK_NULL_HANDLE;
inline VkSampler      gAlbedoSampler = VK_NULL_HANDLE;
inline VkDescriptorSetLayout gAlbedoSetLayout = VK_NULL_HANDLE;
inline VkDescriptorPool      gAlbedoPool      = VK_NULL_HANDLE;
inline VkDescriptorSet       gAlbedoSet       = VK_NULL_HANDLE;

// ---- cross-TU function declarations ---------------------------------------
void invalidateFrameGraph();
void recordCube(VkCommandBuffer cmd, uint32_t imageIndex, const PushConstants& pc, int f);
void createInput();
rme::InputState pollInput();
void destroyInput();
void createSkinDemo();
void updateSkinJoints(float time, uint32_t frame);
void destroySkinResources();
void createHostBuffer(VkDeviceSize bytes, VkBufferUsageFlags usage, VkBuffer& buffer,
                      VkDeviceMemory& memory, const void* data);
void createSampledImage(const std::vector<uint8_t>& rgba, int w, int h,
                        VkImage& image, VkDeviceMemory& memory, VkImageView& view, bool srgb = false);
VkShaderModule loadShader(const char* path);
VkPipeline makeFullscreenPipeline(const char* fragment,VkPipelineLayout layout,VkRenderPass pass);
void createImage2D(uint32_t w,uint32_t h,VkFormat format,VkSampleCountFlagBits samples,
                   VkImageUsageFlags usage,VkImageAspectFlags aspect,VkImage& image,VkDeviceMemory& memory,VkImageView& view);
void createDeviceBuffer(VkDeviceSize bytes,VkBufferUsageFlags usage,VkBuffer& buffer,
                        VkDeviceMemory& memory,const void* source);
// Defined in vk_viewport.cpp, used by viewer_moat.cpp:
uint32_t findMemoryType(uint32_t typeBits, VkMemoryPropertyFlags props);
// Defined in viewer_moat.cpp (CORE/moat), used by vk_viewport.cpp:
void writePageFiles();
void createPageSlots();
void destroyPageSlots();
void initPages();
void updatePageStreaming(float dt, rme::Vec3 eye);
void updateMvdg(int f);
void computeMvdgBBox(const Matrix& model, const rme::Camera& cam);
void computeConeCull(const Matrix& model, rme::Vec3 eye);

} // namespace rmevk
