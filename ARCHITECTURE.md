# RollingMesh Engine — Architecture & Open/Core Boundary

This document is the single source of truth for **what is open-source and what is
the proprietary moat**. The split is enforced by directory: anything in a "CORE"
module never ships to the public repository.

## Open-core strategy

- **Public repo** (`RollingMesh`, Apache-2.0): the general-purpose engine library
  + offline demos + the real-time renderer scaffold. Purpose: adoption, credibility,
  contributions. Permissive so people can actually build on it.
- **Private repo** (this one, proprietary): everything, including the core
  innovations. The moat is *never* published under an open license — only described
  in the whitepaper / demo videos.

Why this shape: you can never claw back code released under a permissive license
(see HashiCorp → OpenTofu). So the moat starts closed and stays closed; only the
periphery is opened.

## Module map

### OPEN — published under Apache-2.0 in the public repo
| Module | Files | What it is |
|--------|-------|------------|
| math | `src/math/`, `include/rme/math/` | Vec/Mat4/Camera (LookAt + perspective) |
| geometry | `src/geometry/`, `include/rme/geometry/` | Mesh types, ProceduralMesh, Meshlet build, OBJ loader |
| scene | `src/scene/`, `include/rme/scene/` | Entity / Transform / Scene graph; `.rmscene` loader (SceneFile) |
| asset | `src/asset/`, `include/rme/asset/` | model import dispatch (OBJ ✓, RenderWare .dff ✓ frame-hierarchy); see FILE_FORMATS.md |
| game | `src/game/`, `include/rme/game/` | InputState, PlayerController, Level (mini-playable) |
| physics | `src/physics/`, `include/rme/physics/` | AABB / sphere / ray collision |
| debug | `src/debug/`, `include/rme/debug/` | CPU Image, rasterizer, bitmap font, image diff |
| input | `include/rme/input/` | platform-independent input enum/state |
| tests | `tests/` | unit tests for the above |
| examples (open) | `examples/{cube_shading_report,golden_diff,obj_asset_demo,scene_demo}.cpp` | offline demos |

### CORE — proprietary, private repo ONLY (never published open)
| Module | Files | What it is |
|--------|-------|------------|
| reflection | `src/reflection/TPSR.cpp`, `include/rme/reflection/{TPSR,KReflectPacket,KReflectGpu}.hpp`, `shaders/tpsr_reflection.glsl` | K-reflection / TPSR |
| runtime | `src/runtime/DPA.cpp`, `include/rme/runtime/DPA.hpp` | DPA dilution allocation + MVDG + Page/Slice/Cluster residency |
| streaming types | the `RMECluster/RMESlice/RMEStreamingPage/RMEDilutionCell/RMEWorldCell` structs in `include/rme/geometry/GeometryTypes.hpp` | streaming/dilution data model |
| core example | `examples/dpa_mvdg_near_far.cpp` | DPA/MVDG visualization |
| viewport (mixed) | `vulkan/vk_viewport.cpp` + `vulkan/shaders/` | real-time engine; embeds MVDG + page-streaming + DPA visualizers |
| docs | `docs/RME_Technical_Whitepaper*`, `RME_Implementation_Spec_Block.md`, `RME_Codex_Claude_Implementation_Guide.md` | internal specs |
| prototypes | `prototypes/python/` | reference generators |

> The real-time viewport is currently **mixed**: its renderer / lit / shadow / bloom
> path is open-able, but it inlines moat visualizers (MVDG widget, page streaming,
> cone-cull). To open a viewer, the moat pieces must first be extracted behind an
> interface (see "Planned modularization"). Until then the whole viewport stays CORE.

## Modularization progress

- [x] **`vulkan/viewport/page_streaming.inc`** — the DPA page-streaming residency
  subsystem (CORE/moat) extracted out of `vk_viewport.cpp` into its own file,
  textually `#include`d (single TU, behavior-identical). This is the first file
  drawn on the open/core line: a public viewer build swaps it for a stub.
- [x] **`vulkan/viewport/moat_viewer.inc`** — MVDG dilution-grid overlay (`updateMvdg`)
  extracted out of `vk_viewport.cpp` (same TU, behavior-identical, build + validation
  verified). Second file on the open/core line.
- [x] Cone-cull + MVDG bbox-projection: the two loop-embedded compute blocks are now
  `computeConeCull()` / `computeMvdgBBox()` in `moat_viewer.inc`; the loop just calls
  them. All MVDG/cone-cull visualizer code (overlay + compute) now lives in that one file.
- [x] **Real TU split done.** Shared state lifted out of the old anonymous namespace
  into `vulkan/vk_engine.hpp` (`namespace rmevk`, C++17 `inline` globals + types +
  constants + cross-TU decls). The build now has two translation units:
  - `vk_viewport.cpp` — OPEN: context, targets, pipelines, scene/shadow/bloom render,
    level/game, HUD, app loop. (Apache-2.0-able)
  - `viewer_moat.cpp` — CORE: `#include`s page_streaming.inc + moat_viewer.inc inside
    `namespace rmevk`. The moat functions are declared in vk_engine.hpp and called from
    the open TU. **A public viewer build omits `viewer_moat.cpp` and links a stub** that
    no-ops `updatePageStreaming`/`updateMvdg`/`computeConeCull`/`computeMvdgBBox`/page funcs.
  Build (build_viewport.bat + CMake) + validation verified after the split.

## Building an open (public) viewer — IMPLEMENTED & VERIFIED

`vulkan/viewer_moat_stub.cpp` defines the eight `rmevk::` moat entry points as no-ops;
`vulkan/build_viewport_open.bat` links it INSTEAD of `viewer_moat.cpp`, producing
`vk_viewport_open.exe` from only open source (vk_viewport.cpp + viewer_moat_stub.cpp +
open `src/` libs + vk_engine.hpp). No MVDG/DPA/page-streaming/TPSR source is compiled.

Verified: `BUILD_EXIT=0`, no unresolved symbols, runs with 0 validation errors and
renders the full level + point light + shadows + bloom (moat overlays simply inert —
the page-streaming/MVDG init logs are absent). out/v1_open_viewer.png.

A real public repo would ship: `vulkan/{vk_viewport.cpp, vk_engine.hpp, viewer_moat_stub.cpp,
build_viewport_open.bat, shaders/}` + `src|include/rme/{math,geometry,scene,game,physics,debug,input}`
+ tests + offline examples — and would NOT contain `viewer_moat.cpp` or `viewport/*.inc`.

## FrameGraph and RHI state layer

`include/rme/{render,rhi}` and `src/render/FrameGraph.cpp` are open generic engine
infrastructure. `vulkan/vulkan_rhi.*` implements explicit state barriers for imported
frame textures; `renderer_frame.cpp` executes the real cached pass graph. See
`docs/FRAMEGRAPH_RHI.md` for synchronization, cache invalidation and scope limits.
The renderer still owns allocations and native draw/pipeline/queue operations.
`src/io/AtomicFile.cpp`, `src/game/SaveGame.cpp`, `src/audio/Audio.cpp` and their public
headers are also open infrastructure; miniaudio is vendored under MIT-0.

## Renderer modularization update

The open renderer now also contains `renderer_frame.cpp` (frame command recording),
`renderer_skin.cpp` (skin resources and joint updates), `platform_input.cpp` (Win32 /
XInput adapter), `gpu_upload.cpp` (static geometry device-local upload), and
`gpu_profiler.hpp` (opt-in timestamp queries). Both BAT viewers and CMake include the
new modules. No proprietary page-streaming or MVDG implementation moved across the
open/core boundary. The public viewer still links `viewer_moat_stub.cpp`.

## Planned modularization (maintainability)

`vulkan/vk_viewport.cpp` (~1860 lines) should be split into translation units:
- `vk_context.*` — instance/device/swapchain/sync
- `vk_targets.*` — MSAA/HDR/depth/shadow images + render passes + framebuffers
- `vk_pipelines.*` — scene / shadow / post pipelines + descriptors
- `renderer_scene.*` — scene draw (open)
- `renderer_post.*` — shadow + bloom + composite (open)
- `viewer_moat.*` — MVDG / page-streaming / DPA visualizers (CORE, private only)
- `vk_viewport.cpp` — thin app/loop wiring the above

This split simultaneously (a) makes the file maintainable and (b) draws the open/core
line at file granularity so the public viewer can drop `viewer_moat.*`.

## Owned RHI and D3D12

`include/rme/rhi/RenderDevice.hpp` owns the buffer/texture, pipeline/binding,
command, queue and fence contracts. `src/rhi/VulkanDevice.cpp` and
`src/rhi/D3D12Device.cpp` implement them without sharing native API handles.
Generation-checked resource pools and retained command references cover GPU use.
`examples/rhi_viewer.cpp` runs the same scene/FrameGraph/HLSL path on either backend;
`tests/test_render_device.cpp` exercises real rendering, compute and submission.
The advanced legacy Vulkan viewport remains the effect/runtime regression path;
its native commands have not all been migrated. See `docs/FRAMEGRAPH_RHI.md`.

## Live2D component

`include/rme/live2d` keeps Cubism types behind a model PImpl and exposes drawable
geometry/data to `Live2DRenderer`. The renderer uses only the common RHI and
FrameGraph, with fence-reused UploadRing vertices, static indices, mask targets
and explicit blend factors. Cubism Core/Framework and optional official Vulkan
reference are linked from a separately supplied, ignored SDK package. See
`docs/LIVE2D.md` for tested support and extended-feature boundaries.

## MMD component

`include/rme/mmd` exposes CPU-evaluated model data without native Saba/Bullet
types. `src/mmd/MmdModel.cpp` adapts PMX/PMD, VMD, IK, morph and physics;
`MmdRenderer.cpp` uploads dynamic geometry and draws materials/outlines through
RHI/FrameGraph on Vulkan and D3D12. No OpenGL dependency is introduced. The
optional CMake component and static asset dispatcher are described in `docs/MMD.md`.

## MME execution

`tools/compile_mme.py` lowers supported legacy FX/SAS to dual-backend shader
packages. `src/mmd/MmdEffect.cpp` binds object semantics or adds reflected
postprocess passes to FrameGraph. Runtime source compilation uses an explicit
Python/DXC process argument vector without a shell. Renderer material overrides
and post chains share RHI lifetimes and sampler state. `docs/MME.md` records the
compatibility boundary and measured checks; a complete MME interpreter is still
unfinished.

`ControlObjects` binds live model morphs/bone transforms or registered values.
Effect v2 packages retain MRT output lists and recursively cooked offscreen
mappings. FrameGraph re-draws prepared model geometry using mapped child effects,
with shared target dependencies, independent offscreen depth and per-context
controller ownership. See `docs/MME_OFFSCREEN.md`.
