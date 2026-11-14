# RME implementation roadmap

This checklist tracks the user's engine-completion request. A checked item means
implemented and verified; it does not imply the surrounding subsystem is complete.
Vulkan stays the primary backend. D3D12 follows an evidence-based RHI extraction;
OpenGL is optional compatibility work, not an architectural requirement.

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
- [ ] Measured geometry LOD and culling, retaining intended visual effects.

## 2. Playable runtime

- [x] Configurable keyboard action mapping, press/release edges, analog strengths.
- [x] XInput adapter, radial stick deadzones, focus handling (hardware test pending).
- [x] Fixed 120 Hz player/collision updates with bounded hitch recovery.
- [x] Local-TRS animation crossfades; queued rapid requests; bind-channel reset.
- [x] STEP / quaternion SLERP / CUBICSPLINE sampling with CPU fixture tests.
- [ ] Character locomotion animation states, movement linkage, animation events.
- [ ] General object lifetime and gameplay update registration.
- [ ] Rigid-body physics and a robust swept character controller.
- [x] miniaudio 0.11.23 audio playback/mixing, volume API, generated UI/goal cues, offline mixer tests.
- [x] Clickable keyboard/mouse pause menu: resume, game save/load, scene export, AO toggle, quit.
- [ ] Broader gameplay UI, music/spatial audio controls and physical listening verification.

## 3. Assets and tools

- [ ] glTF multi-material primitives, complete material parameters and maps.
- [ ] GIMI material-specific NPR ramps, face shadows and variable-width outlines.
- [ ] Citlali rig/animation source (external asset data is not present).
- [x] Editable SceneDocument, canonical scene save/load round trips, atomic replacement and versioned player saves.
- [ ] General entity/component persistence and visual scene editing.
- [ ] Editor and transactional hot reload.
- [ ] Asset processing and standalone packaging without copyrighted assets.

## 4. Rendering and GPU-driven completion

- [x] Half-res SSAO with MSAA depth reconstruction, full-precision position data, bilateral filtering/debug views. Flat-plane false-occlusion test passes; measured AO interval ~0.42 ms at 720p.
- [ ] Scene reflections (probe/SSR) and roughness-prefiltered environment lighting.
- [ ] Indirect draw + scene-level GPU culling + Page/Meshlet scheduling main path.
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
- [ ] Per-vertex outline widths, advanced transparency, shadow casting and MME.

Implementation boundaries and reproducible sample instructions: [MMD](MMD.md).

## MME execution subset

- [x] FX preprocessing/parser, DXIL/SPIR-V compilation and explicit unsupported-feature errors.
- [x] SAS postprocess scripts, reflected read/write dependencies, multiple floating-point targets and ordered effect chains.
- [x] Object shader matrix/material/light/camera semantics and model texture bindings.
- [x] Runtime `.fx` loading, cooked packages and scalar/vector parameter overrides.
- [x] Point/Linear, Wrap/Clamp and mip enable/disable in both RHI backends.
- [x] Actual third-party FXAA, CPU-reference GPU tests, effects, windows and scene regression.
- [ ] General offscreen object re-rendering, MRT, controller parameters, external texture resources, per-material mappings and full MME/Ray-MMD compatibility.

The checked items are an implemented subset, not a claim of complete MME support.
See [MME](MME.md).
