# RME Refactored Core TODO

## Immediate

- [ ] Build with CMake.
- [ ] Run `test_tpsr_cpu`.
- [ ] Run `rme_cube_report`.
- [ ] Run `rme_dpa_demo`.
- [ ] Convert PPM outputs to PNG when needed.

## Render wall (before v0.8)

- [x] Texture / material — Vertex+uv, makeCubeMesh/makeFacetedCoreMesh/OBJ uv, GPU albedo texture (procedural checker+UV grid+RME text) + sampler + descriptor, vertex pipeline uv attr + albedo set, shader mode 5 textured.
- [x] Real-time lighting v1 — point-light Blinn-Phong (mode 6 / key 6, default for level): ambient + diffuse + specular + distance attenuation, animated orbiting light, per-pixel in cube.frag (world pos + eye + light via push constant). Screenshot capture path added (RME_SHOT env -> BMP -> PNG; RME_SHOT_CAM=over for aerial).
- [x] Shadow mapping — 2048² depth rendered from the light (shadow.vert, depth-only pipeline + render pass), sampled in cube.frag with 3x3 PCF + slope bias. H key toggles. Objects cast shadows on the floor. Shots: out/v1_shadow_*.png.
- [x] Bloom + HDR pipeline — scene renders to an offscreen R16F HDR target (MSAA resolve), bright-pass (>1.0) -> half-res separable Gaussian (H+V ping-pong) -> composite (HDR scene + bloom, Reinhard tonemap + gamma) to swapchain; HUD drawn post-bloom. B key toggles. 4 post shaders (fullscreen.vert, bloom_bright/bloom_blur/composite.frag). Shots: out/v1_bloom_*.png.
- [ ] PBR material (albedo+normal+roughness+metallic maps), real PNG via stb_image.
- [ ] Lighting v2 (cascaded/omni shadows, multi-light / IBL), post (TAA/SSAO/DoF).

## Route D — RME Game Kernel (v0.5 → v1.0 mini playable)

- [x] v0.6 Asset import — OBJ loader (loadObj/writeObj, ObjLoader.hpp/cpp), pyramid + round-trip verified.
- [x] v0.7 Scene Graph — Entity{Transform, MeshHandle, material} + Scene registry + flattenToWorld (scene_demo: 4 entities, shared-depth occlusion).
- [x] v0.8 Gameplay Tick — Update(dt) + platform-independent InputState (Input.hpp) + PlayerController (yaw/pitch look, WASD/QE move, fly/walk, normalize moveDir) wired into vk_viewport per-frame; F toggles fly/walk.
- [x] v0.9 Simple Collision — AABB/sphere/ray/ground (Collision.hpp/cpp: meshAABB, sphereVsAABB push-out, rayVsAABB slab, rayVsGround); walk mode does ground clamp + sphere-vs-cube push-out so the player can't clip through. test_collision: 8/8 pass.
- [x] v1.0 Mini Playable — Level.hpp/cpp (buildMiniLevel: room floor+4 walls + 3 colored crates + glowing goal pad, baked to one world mesh w/ vertex colors + inward normals; appendBox/appendModelOnFloor helpers). vk_viewport defaults to gLevelMode: walk player spawned facing the pad, multi-collider push-out (10 colliders), goal trigger latches gWin + HUD "OBJECTIVE COMPLETE". 3 CC0 OBJ models (spot/suzanne/teapot) imported from vulkan/assets/ via loadObj + placed on floor. sphereVsAABB given 1e-3 skin (stops wall-slide jitter). test_level: 10/10 pass. 7592 verts / 145 fps / validation clean.

## Next

- [x] Create a combined cube report contact sheet in C++.
- [x] Adopt LookAt + perspective camera (DirectXMath/SimpleMath, vendored under third_party/).
- [x] Emit Baseline + Presentation cube_report variants (guide §2.6 image classification).
- [x] Add MVDG grid + DPA load/evict ranking visualization (rme_dpa_demo 2x2 contact sheet).
- [x] Align C++ KReflectPacket with GLSL std140/std430 layout (KReflectGpu.hpp + toGpu + static_asserts, GLSL synced).
- [x] Add meshlet bounds/cone computation (Meshlet.hpp/cpp: buildClusters + coneBackfaceCulled).
- [x] Add CPU golden-image diff tool (ImageDiff.hpp/cpp + golden_diff CLI, PASS/FAIL exit code for CI).
- [x] Add actual Page/Slice visual simulator (vk_viewport P mode: 25-page grid, DPA distance residency, budget 12, state machine, page-residency minimap).
- [ ] Add C++ Frozen Flow Debug View (static geometry + streaming arc overlay).

## Later

- [x] Vulkan minimal viewport (vulkan/vk_viewport.cpp — cube, MSAA, fly camera, HUD + MVDG overlay).
- [x] Real-time cone cluster culling in viewport (C key, CPU-driven via Meshlet cone).
- [x] Page streaming with real disk I/O (P key — 25 pages on disk, async load, 12-slot residency pool, fence-safe evict, DPA distance residency).
- [x] GPU mesh-shader culling (VK_EXT_mesh_shader, G key).
- [x] Real meshlet generation (buildMeshlets: greedy 64v/124p meshlets + local vertex tables + cones) feeding the mesh-shader path (faceted core rendered via general meshlets, descriptor-driven).
- [x] vk_viewport in main CMake (find_package(Vulkan) + glslc custom commands; build via build_msvc.bat).
- [ ] Indirect draw.
- [ ] FrameGraph.
