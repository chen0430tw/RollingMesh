# MMD models in the common RHI

## Implemented

The optional `RME_MMD` CMake component imports PMX/PMD geometry, materials,
rigs and morphs through [Saba](https://github.com/benikabocha/saba). It evaluates
VMD bone/morph animation, native IK and Bullet rigid-body/joint simulation on the
CPU. Saba's BDEF/SDEF/QDEF deformation code is used; dynamically deformed vertices
then pass through RME's fence-reused UploadRing to Vulkan or D3D12. No Saba OpenGL
renderer is built or used. Saba/Bullet implementation types stay behind Model's
PImpl; the old glTF 64-joint GPU palette does not limit this path.

The renderer implements textured diffuse/ambient/specular materials, toon and
sphere texture inputs, texture/material morph colors, alpha cutout/blending,
material culling and an inverted-hull outline. It runs in FrameGraph and uses
only the shared RHI. PNG/JPEG/BMP/TGA and supported DDS textures are decoded by
RME. MMD's coordinate and UV conversions are adapted to RME's inward normals and
top-down images. The shared static `loadModelAsset` also recognizes PMX/PMD in
CMake builds, but returns a mesh snapshot; use the MMD renderer for materials and
animation.

In `rhi_viewer`, MMD draws after scene tonemap into the LDR output, reusing scene
depth for occlusion, before the optional Live2D overlay. This preserves the NPR
color convention instead of lighting the character as a PBR asset.

## Sample and build

Run from the repository root:

```powershell
python tools/fetch_mmd_assets.py
cmd /c D:\RollingMesh\build_msvc.bat
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=d3d12
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=vulkan
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=d3d12 --mmd
```

The sample is the author-published [Gene](https://github.com/mmdagent-ex/gene),
pinned to commit `c7eace43dffaccff6ad0597433ef85fa57c91e03`. The fetcher validates
Git blob hashes and refuses to overwrite modified assets. Model, motions and
textures stay in ignored `vulkan/assets/MMD/Gene/`; author READMEs are retained.
Follow their license and use conditions. Required attribution:

> CG-CA Gene (c) 2023 by Nagoya Institute of Technology, Moonshot R&D Goal 1 Avatar Symbiotic Society

Saba and Bullet source are separately vendored with their licenses and pinned
revisions in their `README.rme.md`. Configure `-DRME_MMD=OFF` to disable the
component. It does not require a Cubism SDK; Live2D remains independent.

## Controls and custom files

Standalone viewer: Space pauses, R resets, M cycles morphs, P toggles physics,
I toggles IK, O toggles outlines; arrow keys orbit and W/S change distance.
Esc exits. The default motion is Gene's happy expression/pose clip, not a walking
or dancing performance.

```powershell
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=d3d12 --model=C:\Models\character.pmx --vmd=C:\Models\motion.vmd
```

Custom models do not automatically receive Gene's motion. `--vmd=none` displays
the base pose. `--pose=<file.vpd>` loads a pose through Saba (not covered by the
current automated fixture tests). Other options: `--physics=0`, `--ik=0`,
`--outline=0`, `--morph=<index>`, `--hidden`, `--validation`, `--frames=N` and
`--capture=<absolute .ppm path>`. Fixed frame counts use 1/60-second updates.
The scene viewer accepts `--mmd=<model path>` and `--vmd=<motion path>`.

## Verification

```powershell
build_msvc\mmd_probe.exe vulkan\assets\MMD\Gene\Gene_light.pmx vulkan\assets\MMD\Gene\motion\01_happy.vmd
python tools/validate_mmd.py
python tools/validate_mmd_window.py
```

- CTest: 12/12 passed, including generated PMX/PMD/VMD fixtures for mesh import,
  bone translation/rotation, morph deformation, and malformed-header rejection.
- Real Gene: 28,646 vertices, 47,106 triangles, 224 bones, 6 IK solvers,
  87 rigid bodies and 92 joints. PMX/PMD import and VMD evaluation pass; vertex
  and bone data stay finite, and disabling physics changes the evaluated mesh.
- Six 120-frame capture cases on both APIs: PMX baseline, PMD, no motion,
  alternate motion, no physics, no outline. Every cross-backend image pair is
  pixel-identical on the tested RTX 3070 Laptop GPU. Every effect case changes
  the image; native validation errors are zero. Reports/images are under
  `out/profiling/mmd/`.
- Both viewer backends pass morph/physics/IK/outline/pause input, resize to
  802x593, capture and clean close. This checks IK toggling, not numerical IK
  parity against the original MMD application.
- Vulkan scene + MMD + Live2D draws 30 frames with zero validation errors;
  the D3D12 scene + MMD path also passes.
- Both RHI GPU regression suites and the existing Live2D CTest still pass.

## Boundaries

This is an MMD import/playback/rendering path, not a complete MikuMikuDance or
MME implementation. CPU evaluation/skinning has not been performance-profiled
for crowds. Physics uses Saba's own Bullet world and floor, not RME scene
colliders. VMD camera/light tracks are not applied. Per-vertex outline width,
exact MMD lighting/view-dependent sphere mapping, arbitrary transparent-triangle
sorting and ground/shadow-map casting flags are not fully reproduced.
MME object/postprocess effects now have an implemented compatibility subset; see
[MME effects](MME.md) for execution support and explicit limits.
PMX 2.1 soft bodies are not implemented here. Custom shared toon files can be
supplied through Model's toon-directory constructor parameter; missing toon
inputs use a procedural fallback. Compatibility with every third-party PMX/PMD,
VMD and texture combination is not claimed.

Sparks 的碰撞现使用脚本/VMD/IK/物理之后的最终世界空间蒙皮顶点，包含 morph。见 [TM-AMTS 动态网格碰撞](TM_AMTS.md)。
