# MME effects: implemented compatibility subset

RME now has an actual FX compiler and effect runtime, rather than a switch that
chooses a built-in shader by an effect's filename. It can execute the supported
MME/SAS object and postprocess syntax on Vulkan and D3D12. This is **not full
compatibility with every existing MME effect pack**. In particular, Ray-MMD is
not supported by this implementation.

## Run

```powershell
cmd /c D:\RollingMesh\build_msvc.bat
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=d3d12 --material-fx --mme
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=vulkan --mmd --material-fx --mme --live2d
```

`--material-fx` selects the included rim/toon object effect. `--mme` selects the
four-pass bloom/color-grade postprocess. Both are regular FX files compiled by
the same importer as third-party effects. With neither flag the existing MMD
renderer stays in use.

Custom files can be loaded directly; quote paths with spaces:

```powershell
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=d3d12 --mme="C:\Effects\post.fx"
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=vulkan --material-fx="C:\Effects\material.fx"
```

A source FX file is preprocessed by DXC, parsed/lowered by
`tools/compile_mme.py`, and compiled to SPIR-V and DXIL. The viewer runs the
compiler without invoking a shell. Successful temporary imports are removed
after the package's shaders are loaded. Failed imports retain intermediate
HLSL, preprocessed FX and `compile_error.txt` in the temporary directory printed
in the error. A source import needs the configured Python/DXC tools. A cooked
package does not need them:

```powershell
python tools/compile_mme.py C:\Effects\post.fx --output D:\RollingMesh\build_msvc\mme\custom
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=d3d12 --mme=D:\RollingMesh\build_msvc\mme\custom\effect.rmefx
```

For files with several techniques, the cooker accepts `--technique=<name>`.
A standard object effect with a unique `MMDPass="object"` technique can select
that technique automatically. The `object_ss` self-shadow variant is not selected.

## Chain and control parameters

Repeated `--mme=...` arguments form an ordered postprocess chain. An object
effect can run before that chain. For example:

```powershell
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=d3d12 --material-fx --mme --mme=D:\RollingMesh\build_msvc\mme\fxaa\effect.rmefx
```

The standalone viewer accepts `--mme-param=Name:value[,value...]` on the **last**
postprocess effect and `--material-param=Name:value[,value...]` on its object
effect. Example: `--mme --mme-param=Exposure:0.9 --mme-param=BloomStrength:0.2`.
At the component API, `Effect::setParameter` accepts finite scalar/vector values
and rejects unknown names and incorrect vector widths. Automatic semantic
values update every frame unless explicitly overridden.

## Supported syntax and execution

- Quoted includes and preprocessor expressions handled by DXC, including macros
  and conditional compilation. Source is expected to be valid UTF-8/ASCII for
  this toolchain; legacy Shift-JIS file sets have not been validated.
- FX `STANDARDSGLOBAL`, `ScriptClass`, `ScriptOrder`, `ScriptOutput`, technique
  and named pass declarations. Shader functions are compiled, not emulated.
- Postprocess `ScriptExternal=Color`, `RenderColorTarget[0]`, depth-target
  unbinding, literal clear values, `Pass` and `Draw=Buffer`. Scene capture is the
  already-rendered full-resolution RGBA8 scene. Intermediate render targets can
  be RGBA8, RGBA16F or RGBA32F with independent viewport ratios.
- Postprocess `TIME`, `ELAPSEDTIME`, `VIEWPORTPIXELSIZE`, and literal bool/int/float
  scalar/vector parameter defaults. Computed static globals are lowered to
  expressions so viewport-dependent offsets continue to update on resize.
- Object `WORLDVIEWPROJECTION`, `WORLD`, `WORLDINVERSETRANSPOSE`, material
  `DIFFUSE`, `AMBIENT`, `SPECULAR`, `SPECULARPOWER`, light direction/colors,
  camera position and material/toon/sphere texture bindings. RME vertices are
  already deformed and placed in world space: world matrices are identity and
  WVP is the camera view-projection. Matrices preserve the legacy row-vector
  shader convention. Object effects receive outward-facing normals.
- Legacy POSITION/TEXCOORD/NORMAL/COLOR interfaces lowered to modern wrappers;
  helper functions, `tex2D` and `tex2Dlod` lowered for DXC. Object material
  textures preserve Wrap addressing, which Gene's tiled UVs require.
- Clamp or Wrap; Point or Linear filtering; mip-disable and compatible mip
  filtering. All samplers within one effect currently need the same address,
  min/mag and mip configuration. Separate sampler modes are rejected.
- Alpha blending uses legacy source/destination factors for both RGB and alpha;
  unsupported state names/operations are rejected. Object depth testing/writes
  must be enabled; transparent material variants suppress depth writes and
  culling adapts to the model's material flags.
- FrameGraph declares each pass's actual sampled textures using compiler
  reflection. Unused texture declarations do not create false feedback hazards.
  Read-before-write, target feedback, invalid blend destinations, bad constants
  and excessive target sizes are rejected. Parameters use at most fifteen
  float4 slots (240 bytes); target allocations are bounded to 512 MiB/effect.

In the common scene viewer, MMD object drawing is followed by the effect chain,
then Live2D, then present. UI/Live2D is therefore not blurred by scene postprocessing.
Upload and rendering still use the common RHI; no D3D9 or OpenGL backend is added.

## Evidence and provenance

The third-party compatibility fixture is the original
[MikuMikuShaders FXAA](https://github.com/MikuMikuShaders/FXAA), pinned to
`1a4ac2d9b78213b6da4e077f5a3f22f6a0076ad8`. Its source is retained without
modification in `third_party/mme_fxaa/`, including the NVIDIA redistribution
notice. The importer also uses NVIDIA's
[SAS execution documentation](https://www.nvidia.com/en-us/drivers/using-sas/)
as the reference for the FX script model. Included files in `effects/mme/` are
RME's own object/postprocess effects and regression fixtures.

```powershell
python tools/test_mme_compiler.py
python tools/validate_mme.py
python tools/validate_mme_window.py
```

Tested on the RTX 3070 Laptop GPU:

- 15/15 CTests pass, including thirteen parser/graph rejection checks and real
  Vulkan/D3D12 GPU tests.
- GPU inversion is checked against a CPU per-pixel reference at two target
  sizes. A minified checkerboard verifies Point and disabled/enabled Mip states.
  Unknown, wrong-width and nonfinite parameter values are rejected.
- Ten 120-frame/controlled-time effect cases per API: baseline, actual FXAA,
  four-pass cinematic, object effect, combined chain, identity grading,
  material parameter, two time values, and direct source compilation.
  Each pair is pixel-identical across APIs. Identity grading exactly restores
  the baseline; changes to material and time parameters change the image.
- Both APIs pass window resize to 802x593, animation/morph/physics/IK/outline
  controls, capture and normal close with effects enabled.
- Main room + MMD object effect + cinematic + FXAA + Live2D runs 60 frames on
  each API with zero native validation errors. Both general RHI GPU suites pass.
- Logs, images and the effect report: `out/profiling/mme/` (ignored).

These are execution and numerical checks plus cross-backend agreement, not a
pixel-accuracy comparison against original MMD/MME. Agreement between two RME
backends alone does not establish that every SAS detail matches MME.

## MRT, offscreen and control-object extension

Implemented: four-color MRT, DefaultEffect-mapped offscreen geometry redraw,
shared output dependencies and live CONTROLOBJECT scalar/vector/matrix data.
See [offscreen execution](MME_OFFSCREEN.md) for APIs, limits and evidence.

## Remaining compatibility work

The following are explicitly unfinished, and effects requiring them fail rather
than silently pretending to work:

- Full per-material effect mapping/`.emm` and arbitrary nested/looping Script execution.
- Self-shadow/shadow-map effects, camera/light tracks and general accessory imports.
- External effect texture resources, cube/volume/animated textures and separate
  sampler configurations. Current object textures come from model materials.
- Arbitrary shader IO arrays, overloaded helpers, uniform entry-point arguments,
  general geometry/particle effects and unsupported legacy render states.
- General matrix semantics, large parameter blocks, per-material effect mapping,
  material morph texture factors inside custom FX, exact DX9 half-pixel/parity
  behavior, and legacy-encoded multi-file effect packages.

Consequently, this establishes a usable MME-compatible subset and an extensible
runtime, not complete Ray-MMD, AutoLuminous or arbitrary-effect compatibility.
Those packages need their own imports and reference-image regression coverage.
