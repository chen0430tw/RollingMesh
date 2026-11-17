# MME MRT, offscreen redraw and control objects

This update implements the three execution primitives needed by Ray-MMD:
multiple color outputs, mapped offscreen geometry redraw, and CONTROLOBJECT
bindings. **It does not yet execute the complete Ray-MMD effect pack.**

## Run the integrated example

```powershell
cmd /c D:\RollingMesh\build_msvc.bat
python tools/fetch_ray_controller.py
D:\RollingMesh\build_msvc\mmd_viewer.exe --backend=d3d12 --mme=D:\RollingMesh\build_msvc\mme\offscreen_gbuffer\effect.rmefx --controller=D:\RollingMesh\vulkan\assets\MMD\Ray\ray_controller.pmx --control=ray_controller.pmx:SunLight+:0.7
```

Vulkan uses `--backend=vulkan`. The common scene viewer supports the same effect
and controller options, adding `--mmd`; `--live2d` remains supported.

`--controller=<pmx/pmd>` loads a real model as a control source without drawing
it. `--controller-vmd=<vmd>` animates that control source. Repeated
`--control=object:item:value[,value...]` arguments set controls. If the item is
an actual model morph, the change reaches the model's native morph evaluator;
it is not merely a shader-parameter override. Otherwise it is an explicitly
registered custom control value. Unknown control bindings print a diagnostic
and use the effect's declared default.

The included `offscreen_gbuffer` example is an execution/debug fixture, not
Ray-MMD's deferred lighting renderer. It re-renders registered MMD geometry into
four attachments and composites their values. `--hide-offscreen` in the
standalone viewer hides its actor only from the offscreen pass, for comparison.

## MRT

The compiler lowers legacy return structures with `COLOR0` through `COLOR3`
to modern `SV_Target0` through `SV_Target3`. Pass scripts can bind/unbind
`RenderColorTarget0` through `RenderColorTarget3`. Active slots and pixel outputs
must be contiguous and agree in number; duplicate attachments and read/write
feedback are rejected.

Pipeline formats and FrameGraph writes cover every attachment. The existing
Vulkan/D3D12 multi-attachment implementation is now exercised by MME effects,
including mixed RGBA8/RGBA16F targets. Object pipeline variants adapt to the
actual offscreen MRT formats rather than assuming the normal RGBA8 scene target.

Compiled packages now use version 2. Version-1 cooked shaders/packages retain
their original sampler binding and remain loadable; new shaders use sampler
binding 32 to leave texture slots 0..31 available.

## Offscreen execution

`OFFSCREENRENDERTARGET` supports viewport-relative dimensions, RGBA8/16F/32F,
ClearColor, ClearDepth and ordered DefaultEffect filename rules. The cooker
recursively packages mapped child FX files, retains relative package paths,
and rejects recursive effect mappings. Children must be object effects.

DefaultEffect patterns support `*`, `?`, ASCII case-insensitive filenames and
`self=hide`. First matching rule wins. Models are registered explicitly through
`Effect::setScene`; the viewer registers its MMD actor. Other engine meshes are
not automatically included. Child object pass scripts can attach shared named
MRT outputs. Shared reads/writes enter FrameGraph and offscreen producers are
ordered before their consumers. Feedback, missing producers, cycles, conflicting
producers and mismatched attachment extents fail explicitly.

Each offscreen target has its own Depth32 attachment. Geometry uses the same
current-frame deformed vertex upload as the main pass. It is drawn again with
the mapped object shader, with depth testing, material culling and transparency
variants. Hidden/empty sets still clear primary and auxiliary MRT images;
old character silhouettes are not retained. Upload fences are submitted once
for the prepared geometry, covering its multiple uses.

The fallback without a mapped object effect currently requires one RGBA8
attachment. Map an object effect for floating-point/MRT redraw layouts.

## Control data

`ControlObjects` resolves object filenames to live models or registered values.
It supports:

- float: named morph weights, object scale and X/Y/Z/Si/Tr properties;
- bool: registered visibility;
- float3/float4: object or named-bone position;
- float4x4: object or named-bone world transform;
- Rx/Ry/Rz/Rxyz for the model-placement rotation;
- `(self)` for the currently drawn object and `(OffscreenOwner)` for the owner
  of the offscreen effect, not whichever model happened to draw last.

All model transforms are in RME's placed, fitted world coordinates. These are
not unscaled MMD source units. Registry model pointers and Renderer pointers in
scene entries are non-owning; keep them alive through FrameGraph execution.
Controller matrix rows/scalar vectors are copied into each draw's constants,
so subsequently drawing another object cannot overwrite a recorded draw's values.

The current effect parameter-block limit is still fifteen float4 slots. A
controller model may expose many morphs (the real Ray model has 53), but large
Ray shaders declaring more parameters need a future larger-buffer path.

## Reference and verification

Reference: [Ray-MMD](https://github.com/ray-cast/ray-mmd), pinned to
`218a91cd1c53f49850b2772ebbcb98bf258e75b1`. Its original
`Shader/gbuffer.fxsub`, including the real four-COLOR `GbufferParam` declaration,
is retained unmodified in `third_party/ray_mmd/` with Rui's MIT license. Fixtures
compile this actual source; their debug channel meanings are not a claim to
reproduce the entire Ray G-buffer encoding/lighting pipeline. The real controller
PMX is fetched separately into ignored assets. No Ray model binary is vendored.

```powershell
python tools/test_mme_compiler.py
python tools/validate_mme_offscreen.py
python tools/validate_mme_offscreen_window.py
```

Evidence on RTX 3070 Laptop GPU:

- 19 compiler/parser checks: MRT outputs/slots, duplicate targets, output-count
  mismatch, CONTROLOBJECT annotation validation and previous rejection cases.
- GPU tests on both APIs read back all four MRT images against a CPU pixel
  reference. A real VMD fixture verifies world-space bone translation/rotation,
  morph interpolation and GPU matrix/bool controller values.
- Synthetic PMX geometry is redrawn; wildcard-hidden objects are excluded;
  changing a scalar, actual model morph or OffscreenOwner value changes pixels.
  Hiding the actor on the following frame exactly restores the source image.
- Six real-model image cases per API use the actual 53-morph Ray controller:
  baseline, offscreen redraw, light change, exposure change, hide, animated
  controller VMD. Largest per-channel cross-backend MAE observed is
  0.000001447 (8-bit pixel units), and native validation errors are zero.
- Existing ten-case MME image suite still passes. Both APIs pass offscreen
  window resize to 802x593 and animation/physics/IK/morph controls.
- Main scene + MMD + offscreen MRT + Ray controller + Live2D runs 60 frames
  on both backends with zero validation errors. General RHI GPU suites pass.

Logs, captures, reports and generated VMD fixtures are under
`out/profiling/ray_mme/`. CTest uses generated assets from `test_mmd`, with fixture
ordering so GPU tests do not depend on downloaded models.

## Still outside full Ray-MMD compatibility

These primitives no longer belong on the missing-features list. However, full
Ray-MMD still needs large parameter blocks, different simultaneous sampler
configurations/anisotropy, external/cube/animated textures and their processing,
additional matrix semantics, stencil/self-shadow passes, larger shader-language
coverage and complete Ray material/lighting/postprocess effect mappings.
Arbitrary nested Script/loops and `.emm` import remain unfinished. Original
MMD/MME reference-image parity has not been established by the cross-API tests.
