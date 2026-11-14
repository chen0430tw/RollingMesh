# Live2D in the common RHI

## Implemented and tested

RME uses the official Cubism Core/Framework for moc3 evaluation, motions,
expressions, physics and pose/part switching. An independent renderer feeds the
resulting drawable vertices into RME's Vulkan or D3D12 backend. SDK types do not
appear in the public model/renderer headers.

- `.model3.json` resources: moc3, PNG atlases, motion3, exp3, physics3 and pose3.
- Dynamic vertices, static 16-bit indices, render order, visibility and opacity.
- Drawable multiply/screen color; normal, additive-compatible and
  multiply-compatible blending, including separate color/alpha factors.
- Clipping and inverse clipping. Each unique mask group gets an RGBA8 target;
  white accumulates `product(1-alpha)`, and normal clipping samples its complement.
  Each group's projection fits the bounds of the drawables being clipped, with
  padding. This avoids spending mask resolution on the entire character canvas.
- Full atlas mip chains and unlit UI color. This path follows the SDK's UNORM UI
  convention rather than applying the 3D PBR lighting/tonemap to the character.
- Three-slot UploadRing, guarded by graphics submission fences; no per-draw
  queue-idle waits. `writeUploadBuffer` rejects resources still used by the GPU.
- FrameGraph mask passes -> model pass -> composite. The model can also be drawn
  after tonemap and before present in the existing RHI scene viewer.

`writeBuffer` remains a synchronous convenience API. The new nonblocking API is
for Upload memory; device-local staging/texture initialization remains synchronous.
Both backends track buffers retained directly and through binding groups when
submitting commands, so nonblocking writes cannot overwrite submitted GPU reads.
Repeated Vulkan CopyDestination writes now generate a WAW barrier, as required
by the upload-ring copy stress test with synchronization validation enabled.

## SDK dependency

The local official package is `CubismSdkForNative-5-r.5/`. It is ignored and is not
copied into RME source or version control. Its license/notice files remain intact.
Use the official [Native download](https://www.live2d.com/en/sdk/download/native/)
for Core; source repositories do not include that binary.

CMake detects this package or `-DRME_CUBISM_ROOT=<absolute SDK directory>`.
Without it, Live2D targets are skipped and the base RHI viewer still builds.
`-DRME_LIVE2D=OFF` disables integration explicitly. Tested: Windows x64, VS 2026,
Core's v143 MD library, Cubism Native 5-r.5, Vulkan SDK 1.4.350.0.

The official reference executable additionally needs GLFW 3.4 in
`<SDK>/Samples/Vulkan/thirdParty/glfw/`; this is the dependency location documented
by the SDK. `cmake/Live2D.cmake` builds the unmodified official Vulkan sample and
its GLSL shaders separately as `live2d_reference.exe`. RME shaders remain HLSL.
The SDK source and shader dependencies are only used from the local package.

## Run

```powershell
cmd /c D:\RollingMesh\build_msvc.bat
D:\RollingMesh\build_msvc\live2d_viewer.exe --backend=d3d12
D:\RollingMesh\build_msvc\live2d_viewer.exe --backend=vulkan
```

Default sample: Haru. M changes motion, E changes expression, P toggles physics.
Hold the left mouse button and move it to control the head direction; Esc exits.
`--model=<absolute .model3.json>` selects another compatible exported model.
A model without motions can still display; the M key is then inactive.

To overlay Live2D on the existing room/car/character scene:

```powershell
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=d3d12 --live2d
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=vulkan --live2d
```

`--live2d=<absolute .model3.json>` selects the overlay model. This scene example
plays the default idle animation; interactive motion/expression controls are in
`live2d_viewer`.

For deterministic screenshots:

```powershell
D:\RollingMesh\build_msvc\live2d_viewer.exe --backend=d3d12 --hidden --validation --frames=120 --motion=1 --expression=1 --capture=D:/RollingMesh/out/profiling/live2d/example.ppm
```

`--frames` uses a fixed 1/60-second model update. Without it, the interactive
viewer uses elapsed time. `--physics=0` disables physics for an A/B check.
The capture's parent directory must exist.

## Verification

```powershell
D:\RollingMesh\build_msvc\test_live2d.exe
D:\RollingMesh\build_msvc\test_render_device.exe vulkan
D:\RollingMesh\build_msvc\test_render_device.exe d3d12
python D:\RollingMesh\tools\validate_live2d.py
python D:\RollingMesh\tools\validate_live2d_window.py
python D:\RollingMesh\tools\capture_live2d_reference.py
```

All evidence stays in ignored `out/profiling/live2d/`:

- `official.png`: unmodified SDK Vulkan reference sample. This is a visual
  comparison, not a frame-locked pixel golden: its idle selection/time/background
  differ from RME. Sources of the masking, UV and color conventions were checked
  against the SDK shader implementations as well.
- CPU test: 84 drawables, 3,248 vertices, 3 mask groups, 6 motions, 8 expressions.
  Checks distinct motion parameters, expression changes, physics changes and
  finite animated vertices. Pose rules prevent both arm variants being drawn.
- GPU test: 24-frame upload-ring reuse, exact expected normal/add/multiply/mask
  blend values, premultiplied opacity, normal/inverse clipping shader output;
  native validation and Vulkan synchronization validation pass.
- Four 120-frame cases (baseline, alternate motion, expression, physics off),
  each on both backends: 8 runs pass with zero validation errors. On this RTX 3070
  Laptop all four Vulkan/D3D12 output pairs are pixel-identical. Each effect case
  differs from baseline; results are recorded in `verification.json`.
- Both hidden test windows accept M/E/P messages, resize to 802x593 client pixels,
  capture and close successfully. Only test-owned windows receive input.
- Both 3D scene viewers render the Live2D overlay for 90 frames with zero errors.
- All 11 CPU/legacy CTest targets pass when the SDK is available.

These results describe this device/run, not a cross-driver bit-exact guarantee.
Reference capture may briefly display the official sample window. The tool closes
only the reference process it created.

## Boundaries

This implements the compatible drawable pipeline, not every Cubism 5.3 feature.
Extended color blend modes and offscreen part groups are rejected explicitly,
rather than rendered incorrectly. Automatic eye-blink/breath, lip-sync/audio,
hit-area callbacks, model reload and scene serialization of Live2D state are not
implemented. The initial pose determines the framing bounds; extreme custom
motions may need an application-controlled transform/viewport.

The default model and SDK are local dependencies. The integration does not bundle
or publish them. Existing RME Vulkan effects/runtime stay on their prior paths.
