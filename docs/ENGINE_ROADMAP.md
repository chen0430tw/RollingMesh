# RME implementation roadmap

This checklist tracks the user's engine-completion request. A checked item means
implemented and verified; it does not imply the surrounding subsystem is complete.
Vulkan stays the primary backend. D3D12 follows an evidence-based RHI extraction;
OpenGL is optional compatibility work, not an architectural requirement.

## Shared RHI / Studio update — 2026-11-18

The legacy Vulkan viewport and the common Vulkan/D3D12 viewer are separate
paths. A legacy feature is not automatically a shared-runtime feature. Commands,
verification artifacts and exact boundaries are in [Shared runtime](SHARED_RUNTIME.md).

| Area | Shared path now verified | Still incomplete |
|---|---|---|
| FrameGraph / GPU scene | Buffer hazards, frustum culling, indirect arguments, static and animated LOD selection | Material batching/compaction, Hi-Z, Page/Meshlet main path, common mesh shaders |
| Lighting | Directional shadows on static/glTF/native HDR MMD, SSAO, HDR particles/composition | Cascades, point shadows, reflections and advanced NPR |
| Play / animation | Input actions, 60 Hz local play, Idle/Walk/Run crossfade, self-owned rigged robot | Animation events/root motion, retargeting and general state-machine tools |
| Physics | Independent Bullet build, boxes, triggers, rays, swept/jumping capsule | MMD/network/legacy world unification, authoring and general shapes |
| Studio / C# | Play/Stop restores authored state; project character/script/clip mapping; transactional scene commands | Full entity/component and per-object managed workflow, broader API and state migration |
| Delivery | Native Windows project EXE/data/ZIP export, asset dependency cook, Studio snapshot export, separate Windows ENet server, bundled Mono relocation | Android/iOS/console runtime and SDK integration, complete offline cook, installer/clean-machine certification |

The AO mask stores AO in R and the exact byte value 6 in G. Every mask pixel is
validated against the requested RGB-channel rule; final-image color counts are
unrestricted. No performance gain is claimed for the new LOD/culling without
separate GPU measurements. Spatial voices, camera listener, transactional C#
sound requests and Studio audio preview are implemented; persistent emitters and
mixer authoring remain incomplete. General UI controls/layout/events also remain
unfinished. These results do not mark all seven phases complete.

## 1. Measurement and renderer foundations

- [x] Opt-in per-frame GPU timestamp queries, fence-guarded reads, valid-bit handling.
- [x] CSV output and repeatable camera/time-controlled A/B runs.
- [x] Separate frame recording, skin resources, input adapter and static upload code.
- [x] Release builds and UTF-8 compilation; synchronize CMake and both BAT builds.
- [x] Static device-local geometry: 12.5922 -> 0.6223 ms GPU frame interval; identical screenshot SHA-256. Toon shadows restored by default.
- [ ] Complete explicit resource ownership / lifetime management.
- [x] Executable FrameGraph: actual pass/resource declarations, hazard dependencies, validation, lifetimes, cached programs and DOT output.
- [x] Vulkan RHI texture-state layer: explicit barriers, generation-checked borrowed targets, swapchain acquire/present handling.
- [x] Owned RenderDevice RHI: buffers/textures, bindings, graphics/compute pipelines, indexed/instanced/indirect draw, queue/fence, readback and resource retention; real Vulkan + D3D12 GPU tests.
- [ ] Port the entire legacy Vulkan effect/runtime path into the shared RHI viewer.
- [x] Runtime static/skinned geometry LOD, screen-error hysteresis and shared scene GPU frustum culling; actual dual-backend reduction/image checks.
- [ ] GPU timing and broad deformation/material-quality validation of LOD/culling; offline cooking/cache/streaming.

- [x] Inverse-budget DXC bytecode precompilation, dependency/compiler/options content cache, atomic artifacts and shared Ninja coordinator pool; static RHI and FX integration. See [shader precompile](SHADER_PRECOMPILE.md).
- [ ] Driver-specific PSO cache/library and render-frame asynchronous PSO warmup.

## 2. Playable runtime

- [x] Configurable keyboard action mapping, press/release edges, analog strengths.
- [x] Shared four-slot XInput adapter, radial deadzones, focus/modal edge handling, hotplug simulation tests and real Xbox stick/A/Y/RT input capture; RHI preview and legacy gameplay integration. See [gamepad](GAMEPAD.md) for actual hardware coverage.
- [x] Legacy player/collision at 120 Hz; shared local play uses the common 60 Hz fixed world clock, both with bounded catch-up.
- [x] Local-TRS animation crossfades; queued rapid requests; bind-channel reset.
- [x] STEP / quaternion SLERP / CUBICSPLINE sampling with CPU fixture tests.
- [x] Idle/Walk/Run movement linkage from actual collision-constrained speed, clip mapping and crossfade.
- [ ] General animation-state authoring, animation events, root motion and retargeting.
- [x] Persistent-ID object lifecycle and fixed-update callback registry, including deferred removal during ticks.
- [ ] General entity/component authoring and full runtime-state persistence.
- [x] Independent Bullet rigid-body world, box shapes/filtering/triggers/rays and upright swept character with jump/ground contact.
- [ ] Broader shape/controller validation, collider editor, and MMD/network/legacy physics-world integration.
- [x] miniaudio 0.11.23 audio playback/mixing, volume API, generated UI/goal cues, offline mixer tests.
- [x] General spatial voices/listener, distance attenuation, camera panning, pause/stop/lifetime controls, UTF-8 file loading, transactional C# sound requests and Studio asset preview; actual offline PCM and native window checks.
- [x] Clickable keyboard/mouse pause menu: resume, game save/load, scene export, AO toggle, quit.
- [ ] Broader gameplay UI, persistent audio emitter components, mixer/music controls and physical listening verification.

## 3. Assets and tools

- [x] glTF skinned material primitive boundaries, base-color factor/texture, scalar metallic/roughness and alpha masks.
- [ ] Complete glTF maps, multi-skin/morph coverage and transparent material ordering.
- [ ] GIMI material-specific NPR ramps, face shadows and variable-width outlines.
- [ ] Citlali rig/animation source (external asset data is not present).
- [x] Editable SceneDocument, canonical scene save/load round trips, atomic replacement and versioned player saves.
- [ ] General entity/component persistence and visual scene editing.
- [x] Studio Play/Stop authoring snapshot, optional gameplay DLL and character/clip references in version-four projects.
- [ ] General per-object gameplay editing/hot reload/state migration beyond the existing MMD script editor.
- [x] Generated owned rigged sample, allowlisted sample packaging, manifest, UTF-8 standalone relocation and dual-backend save/load checks.
- [x] Native project export from unsaved Studio snapshots: Windows EXE/data/ZIP, referenced OBJ/MTL/glTF/GIMI/prefab/MMD assets, Mono runtime and separate headless Windows ENet server.
- [ ] Complete offline LOD/texture cooking, Android/iOS/console backends and SDK packaging/deployment, installers and clean-machine certification.

Target availability, exact limitations and official platform research: [Game export](EXPORT.md).

## 4. Rendering and GPU-driven completion

- [x] Legacy Vulkan: half-res SSAO with MSAA reconstruction, bilateral filtering/debug views; historical AO interval ~0.42 ms at 720p.
- [x] Shared RHI: depth reconstruction with matched pixel centers, bilateral half-res SSAO before HDR tone mapping; flat-plane and exported-mask tests.
- [ ] Scene reflections (probe/SSR) and roughness-prefiltered environment lighting.
- [x] Shared scene GPU frustum culling, static LOD hysteresis and indexed indirect arguments.
- [ ] GPU material batching/command compaction, occlusion and Page/Meshlet scheduling main path.
- [x] Small RHI state/barrier contract derived from actual Vulkan graph passes.
- [x] Vulkan + D3D12 implementations of the same RenderDevice contract; shared scene viewer.
- [x] Shared HLSL compiled into SPIR-V / DXIL for the common RHI path.
- [ ] Migrate legacy GLSL effects into that toolchain; other platforms need real target testing.

## 5. Live2D integration

- [x] Official Cubism Native 5-r.5 package detected as an optional local dependency.
- [x] Unmodified official Vulkan reference sample built and visually captured.
- [x] Core/Framework motions, expressions, physics and pose/part switching.
- [x] Shared RHI renderer: sorted dynamic drawables, clipping/inverse masks, multiply/screen color, compatible normal/add/multiply blends.
- [x] Fence-reused upload ring and nonblocking Upload writes with GPU-use checks.
- [x] Vulkan/D3D12 viewer, optional overlay in the 3D scene viewer, deterministic effect/image and interactive window validation.
- [ ] Cubism 5.3 extended blend modes and offscreen part groups; currently rejected.
- [ ] Live2D lip-sync/audio, hit callbacks, runtime model reload and serialized state.

## Verification and operating rules

Run `build_msvc.bat`, then CTest in `build_msvc`. The viewer BAT builds default to
Release; `RME_BUILD_DEBUG=1` selects debug optimization/symbol settings.
No commits or pushes are part of this task. Proprietary game assets stay ignored.
Performance conclusions must use fixed conditions and GPU evidence, and distinguish
measured frame differences from hardware bottleneck hypotheses. No geometry is
removed merely because it falls outside a guessed index range.

## MMD integration

- [x] Optional Saba/Bullet source dependency with retained licenses.
- [x] PMX/PMD models, VMD bone/morph clips, CPU deformation, native IK and physics.
- [x] Shared RHI materials, toon/sphere inputs, alpha and outline rendering.
- [x] Standalone two-backend viewer and MMD in the common scene viewer.
- [x] Format fixtures, real-asset playback, image/effect and window regressions.
- [ ] GPU deformation/performance profiling, RME collision-world integration.
- [x] Common native HDR MMD sun casting/reception; existing LDR standalone/MME shader contracts preserved.
- [ ] Per-vertex outline widths, advanced transparency and full MME/Ray-MMD coverage.

Implementation boundaries and reproducible sample instructions: [MMD](MMD.md).

## MME execution subset

- [x] FX preprocessing/parser, DXIL/SPIR-V compilation and explicit unsupported-feature errors.
- [x] SAS postprocess scripts, reflected read/write dependencies, multiple floating-point targets and ordered effect chains.
- [x] Object shader matrix/material/light/camera semantics and model texture bindings.
- [x] Runtime `.fx` loading, cooked packages and scalar/vector parameter overrides.
- [x] Point/Linear, Wrap/Clamp and mip enable/disable in both RHI backends.
- [x] Actual third-party FXAA, CPU-reference GPU tests, effects, windows and scene regression.
- [x] Four-color MRT, DefaultEffect-mapped offscreen model redraw, shared output dependencies and live controller/morph/bone parameters.
- [ ] External/cube texture resources, larger parameter blocks, per-material mappings, remaining shader/state features and full Ray-MMD compatibility.

The checked items are an implemented subset, not a claim of complete MME support.
See [MME](MME.md).

MRT/offscreen/control-object evidence and remaining full-Ray prerequisites: [MME offscreen](MME_OFFSCREEN.md).

## Skeleton modules / scripting

- [x] ozz hierarchy evaluation with stable asset joint IDs, cached MMD controller lookup and reusable pose buffers.
- [x] Explicit module ports/mounts, assembly validation, local quaternion/translation bounds.
- [x] Optional embedded Mono with C# PMX and constrained-module tests, and Vulkan/D3D12 image verification.
- [x] In-engine C# editor, background compilation, AppDomain replacement, diagnostics and per-property pose restoration.
- [x] Transactional general-scene C# enumeration, position edits, deletion, action values and ray queries; exceptions disable the failing gameplay host.
- [ ] Automatic mesh binding/reweighting, retargeting, runtime module replacement, managed state migration, per-object Behaviour instances and broader gameplay/UI/audio API.

Evidence and CPU/GPU performance limits: [Skeleton / Mono](SKELETON_MONO.md).

C# editor workflow and validation: [Mono editor](MONO_EDITOR.md).

## GPU particle effects

- [x] Niagara-inspired fountain/burst/smoke, fixed-step GPU compute, lifetime/drag/gravity and plane/swept AABB collision.
- [x] Instanced velocity-aligned sprites, additive/alpha blending, depth occlusion and dual-backend CPU-reference/image checks.
- [x] MMD deformed-triangle particle collision, moving surface response, area/metric/CSR and independent triangle contact queries.
- [x] Common Sparks composited into HDR before tone mapping.
- [ ] Particle module editor, C# emitter API, SDF collision, mesh feedback/self-contact response and sorted/volumetric smoke.
- [x] Independent same-device GPU preview window, CLI camera controls, mouse orbit/pan/zoom and F7 lifecycle in both RHI viewers/backends. See [preview](PREVIEW.md).

See [Sparks](SPARKS.md).

TM-AMTS geometry/contact evidence and numerical/performance limits: [TM-AMTS](TM_AMTS.md).

- [x] Optional CPU XPBD surface: metric strain, signed-dihedral curvature, explicit free/pinned boundaries, two-sided deformable self-contact and kinematic body obstacles; MMD post-skin integration. See [elastic limits and evidence](ELASTIC_SURFACE.md).
- [ ] Real-time full-character elastic simulation: reduced simulation mesh/mapping, parallel or GPU solve, stronger contact convergence and initial-intersection handling. CPU reference is not a blanket no-penetration guarantee.
