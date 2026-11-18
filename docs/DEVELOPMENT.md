# Development and performance verification

## Shared runtime / Studio additions

The current common Vulkan/D3D12 workflow, Play/Stop project settings, generated
character, independent Bullet build, sample packaging and verification commands
are documented in [Shared runtime](SHARED_RUNTIME.md). The latest full CTest run
has **52/52 passing tests**. Real two-backend sample validation has 61 checks;
native Studio Play/Stop and relocated-package checks have separate reports.

The historical profiling, controls and AO measurements below refer to the
**legacy Vulkan viewport**, unless a section explicitly names the common RHI
viewer. They are not claims of identical feature coverage or performance in both
paths. The shared play clock is 60 Hz; the legacy player remains 120 Hz.

Project EXE/ZIP and dedicated-server export, target checks and official platform references are documented in [Game export](EXPORT.md). `tools/validate_export.py` exercises actual Studio export and relocated players/servers.

## Build and run

On the configured Windows machine:

```powershell
cmd /c D:\RollingMesh\build_msvc.bat
& 'C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe' --test-dir D:\RollingMesh\build_msvc --output-on-failure
cmd /c D:\RollingMesh\vulkan\build_viewport.bat
```

Run the viewer with working directory `D:\RollingMesh\vulkan` so its existing
scene, shader and asset paths resolve. The BAT build now uses `/O2 /utf-8` by
default; `RME_BUILD_DEBUG=1` selects `/Od /Zi`. The open viewer build is
`vulkan/build_viewport_open.bat`; it compiles the same open renderer modules and
links the existing moat stub. CMake also includes the previously missing glTF
loader and sky/outline/skin shader targets. Compilation failure returns failure.

## GPU profiling

```powershell
python D:\RollingMesh\tools\profile_viewport.py --seconds 8 --camera char --validation
```

The tool starts its own processes sequentially, uses fixed scene time and camera,
waits for each viewer to exit, and writes CSV/stdout/stderr under `out/profiling`.
It does not stop existing viewers or edit the scene. First-second samples are
excluded from the summary. Four cases compare host geometry, full device-local
geometry, no toon shadows, and no outline. Keep other GPU workloads constant.

Environment controls:

| Variable | Behavior |
|---|---|
| `RME_GPU_PROFILE=1` | Enable timestamp queries and averaged log output |
| `RME_GPU_CSV=<absolute path>` | Enable profiling and save each measured frame |
| `RME_RUN_SECONDS=8` | Exit normally after 8 seconds of the render loop; excludes startup |
| `RME_FIXED_TIME=1` | Freeze lighting/animation time for repeatable comparison |
| `RME_SHOT_CAM=char` | Select fixed camera, independently of screenshot capture |
| `RME_HOST_GEOMETRY=1` | Diagnostic legacy host-visible static geometry path |
| `RME_TOONSHADOW=0` | Explicitly disable toon casting; enabled by default |
| `RME_NOOUTLINE=1` | Diagnostic outline disable |
| `RME_VALIDATION=1` | Enable Vulkan validation |
| `RME_VSYNC=0` | Prefer MAILBOX/IMMEDIATE; default is FIFO |

Each in-flight frame has its own query pool. Results are read after its existing
submission fence, without adding a query wait. Timestamp valid bits and period
are queried from the device. Disabled profiling records no queries. Intervals
are TOP_OF_PIPE-to-BOTTOM_OF_PIPE elapsed intervals and can overlap: `scene`
contains `geometry`, which contains `props`/`toon`/`outline`. Do not sum nested
intervals or interpret them as hardware utilization. CSV frame time excludes CPU
startup and CPU present time, but may include GPU dependencies. Detailed frontend,
bandwidth or fragment utilization still requires a GPU capture.

### Measured static geometry issue

RTX 3070 Laptop, 1280x720, 4x MSAA, fixed `char` camera/time, validation on,
MAILBOX, same Release executable, eight-second runs (first second excluded):

| Case | Mean GPU frame interval | Frame P95 |
|---|---:|---:|
| Legacy host geometry, full effects | 12.5922 ms | 13.2907 ms |
| Device-local geometry, full effects | 0.6223 ms | 0.6946 ms |
| Device-local, no toon shadow | 0.6163 ms | 0.6826 ms |
| Device-local, no outline | 0.6081 ms | 0.6763 ms |

Allocation logs confirm legacy geometry used type 3, flags `0x6` (HOST_VISIBLE +
HOST_COHERENT), heap 1. Static geometry now uses type 1, flags `0x1`
(DEVICE_LOCAL), heap 0. Both character captures have SHA-256
`BC69970E60718B224AB24DF119A53F486590DEFBCFDA5491A7FAC035A0AB8EE7`.
No triangles, outlines or shadows were removed for this improvement. All static
level/prop/avatar/skin/mesh-shader buffers use staging -> device-local upload;
dynamic joint UBOs remain host-visible. Upload waits happen at initialization,
not in the per-frame loop. Streaming page-slot upload remains its existing path.

The staging approach follows the [Khronos staging-buffer tutorial](https://docs.vulkan.org/tutorial/latest/04_Vertex_buffers/02_Staging_buffer.html).
Timestamp behavior follows the [Khronos timestamp sample](https://docs.vulkan.org/samples/latest/samples/api/timestamp_queries/README.html).

## Input and gameplay update

`vulkan/config/input.cfg` maps action names to Win32 virtual-key codes. Repeated
action lines support alternative keys. A malformed reload rejects the entire
configuration. `RME_INPUT_CONFIG` can select another config. Input stops affecting
the game while its window is unfocused. F toggles fly/walk, V changes view, K
requests the next animation, Shift sprints; debug rendering keys stay in WndProc.

XInput controller 0: left stick moves, right stick looks; shoulders move down/up;
Back toggles fly, Y toggles view, X cycles animation, left-stick click sprints.
Stick magnitude is preserved after radial deadzone processing. The XInput DLL
loads dynamically and absence/disconnection is harmless. Actual controller
hardware was not available for this verification; keyboard/analog mapping logic
is CPU-tested. Interact/Space/A is exposed as an action but has no new gameplay
interaction attached yet.

Player movement and collision run at 120 Hz. Catch-up is limited to eight ticks
per render frame; excessive hitch time is tracked and dropped. Rendering and
animation playback keep their own frame timing. This is a player-update foundation,
not yet a general scene-object lifecycle framework or physics engine.

## Animation

K requests a 0.25-second local-TRS crossfade. Rapid requests queue the latest clip
until the current transition finishes, so repeated presses do not restart it.
Each clip uses its own key times. Unanimated channels reset to bind transforms.
Translation/scale use linear interpolation, rotation uses shortest-path SLERP;
STEP and glTF CUBICSPLINE are supported, including quaternion normalization.
Blend local TRS before evaluating the hierarchy; final skin matrices are not lerped.

The implementation follows the [glTF 2.0 animation specification](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html).
CPU fixtures cover metadata-independent duration, disjoint clip channels,
SLERP, cubic tangents, STEP, negative-time looping and TRS crossfade. Runtime tests
cover alternate bindings, rejected config transactions, button edges, analog
movement, 30/144 FPS distance equivalence, hitch limits and rapid fade requests.
General animation state machines, events, morph animation and locomotion binding
remain on the roadmap.


## FrameGraph / RHI, AO and playable session additions

The real render loop now uses the cached FrameGraph and Vulkan RHI texture-state
backend. See [FrameGraph/RHI implementation and boundaries](FRAMEGRAPH_RHI.md).
`tools/validate_framegraph.py` covers six graph variants with synchronization validation;
`test_framegraph` and `test_vulkan_rhi` cover the graph compiler and state handle checks.
The original graph milestone had ten registered CTest targets; the current full build has 52. `RME_SHADOWS=0` selects a no-shadow
startup variant; `RME_FRAMEGRAPH_DUMP` exports DOT to an existing directory.

AO: O toggles; `RME_AO=0` disables it; `RME_AO_DEBUG=1/2/3` shows AO / view normals /
linear depth. The four stages reconstruct full-precision view positions, estimate
half-res obscurance and apply two bilateral filters; upsampling is depth-aware.
It is a forward-renderer contact-darkening approximation, not ambient-only light
integration. Bloom and UI are kept separate. `tools/validate_ao.py` captures on/off,
debug and MSAA variants; `tools/validate_ao_geometry.py` uses asset-free plane/corner
fixtures. A flat plane has no false occlusion; the corner fixture darkens locally.
The measured AO GPU interval is ~0.42 ms at 1280x720/4x, below a 0.5 ms test budget.
Position targets use RGBA32F to avoid the flat-wall normal artifacts seen with half floats.

ESC / Tab opens the pause menu; arrows+Enter or mouse select buttons. Player and
character animation updates pause. F9 saves player position/look/view/win/selected
clip; F10 loads; F6 exports the editable source scene. Defaults are
`../out/player.rmesave` and `../out/saved.rmscene` relative to `vulkan/`.
Override with `RME_SAVE_PATH` / `RME_SCENE_SAVE`; parent directories must exist.
Scene exports preserve asset references and placement, not baked-mesh snapshots.
Only saves naming the current scene path are accepted; generic entity persistence
and scene-content version matching remain future work. `RME_SCENE` selects another
scene at startup. Malformed scene/save input leaves the prior state unchanged;
validated writes replace via sibling temporary files. Original scenes are not overwritten
by the default export path. There is no full graphical scene editor yet.

Audio uses vendored miniaudio 0.11.23 (MIT-0), WASAPI on Windows. AudioSystem exposes
file playback, master volume and quiet generated menu/goal cues; absence of a device
falls back to silence. `RME_AUDIO=0` disables initialization; automated visual tests
are silent. Offline tests check mixing, gain/mute, missing-file handling and cleanup.
WASAPI initialization/shutdown passed on this machine; speaker listening wasn't verified.

`tools/validate_session.py --exe <viewer.exe>` drives only its own window, without
global input, and checks save/load/export, mouse/keyboard AO toggles, resize and quit.
Outputs live under `out/profiling/`. Its run with synchronization validation passed.

## Shared RHI and D3D12 viewer

`build_msvc.bat` also builds `rme_rhi`, `rhi_viewer` and `test_render_device`.
Run `build_msvc/rhi_viewer.exe --backend=d3d12` or `--backend=vulkan`.
Both execute the same FrameGraph and HLSL scene code. Arrow keys orbit, W/S zoom.
Use `--validation --hidden --frames=8 --capture=D:/RollingMesh/out/rhi_scene.ppm`
for an automated scene capture. Assets are local only and remain ignored.

Run `build_msvc/test_render_device.exe vulkan` and `... d3d12` for native GPU
integration checks. They cover buffer updates/copy/readback, uniform and storage
bindings, compute results, indexed/instanced/indirect draw, sRGB/depth, in-flight
resource retention, presentation and resize. Add `-DRME_GPU_TESTS=ON` to CMake to
register these display-dependent tests in CTest; they run serially.
See [FRAMEGRAPH_RHI.md](FRAMEGRAPH_RHI.md) for the contract and remaining migration.
The legacy Vulkan viewer remains the complete-effects regression reference.


## Studio project, spectrum and optical controls

Studio now supports project documents (`.rmeproj`, versions 1/2 readable and version 3 writable),
scene selection and continuous object/group dragging, placement/prefabs, live spectrum/RGB bars,
editable point/directional lighting, and a bounded particle-density optical medium driven by static
or MMD geometry. See `PROJECTS.md`, `PLACEMENT.md`, `RENDERING_SPECTRUM.md` and `RS_OPTICS.md`
for controls, data ownership and the optical approximations.

The native project Save As dialog initializes its filename separately from its native Windows
directory. It honors the path-field draft, distinguishes cancellation from common-dialog errors,
switches the active project only after successful atomic writing, and reports the saved path.
Relative save targets resolve from the workspace. Periodic status updates preserve drafts;
successful saves restore the actual active filename in the toolbar.

Validation: all 43 CTest tests passed. The following desktop integration tools additionally
exercise Vulkan and D3D12 (reports and captures are local under `out/profiling/`):

```powershell
python tools/validate_saveas.py
python tools/validate_project.py
python tools/validate_suite.py
python tools/validate_drag.py
python tools/validate_spectrum.py
python tools/validate_optics.py
python tools/validate_editor.py
```

`validate_saveas.py` operates the actual Windows Save As/Open dialogs, not just the toolbar
path field. It covers button and shortcut invocation, Unicode/space paths, default extension,
cancellation, unchanged original files, Ctrl+S writing the newly active copy, native Open and
process restart. `validate_drag.py` uses real desktop SendInput and checks movement while the
button is still held. These interactive tests require an available desktop and only manipulate
their own editor processes. Some asset integration tools require the separately supplied local
game/SDK assets; none of those assets or desktop captures are bundled in Git.
