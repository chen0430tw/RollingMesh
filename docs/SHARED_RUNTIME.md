# Shared RHI runtime and Studio

Status recorded on 2026-11-18. These features run in `examples/rhi_viewer.cpp`
on both Vulkan and D3D12. They do not imply that the separate legacy Vulkan
viewport has been migrated or that every engine-completion phase is finished.

## Run the owned sample

```powershell
cmd /c D:\RollingMesh\build_msvc.bat
D:\RollingMesh\build_msvc\rhi_viewer.exe --backend=d3d12 --play --character=D:\RollingMesh\build_msvc\sample_content\assets\robot.glb --scene=D:\RollingMesh\build_msvc\sample_content\scenes\mini.rmscene
```

The generated robot has five joints, nine material primitives and Idle/Walk/Run
clips. It is repository-owned procedural geometry and animation. Citlali's
original imported data still has no supplied skeleton or animation; this sample
does not invent or validate a Citlali rig.

WASD moves relative to the camera; Shift runs; Space jumps. Arrow keys and the
right mouse button control the camera. Esc pauses/resumes, F9 saves, F10 loads,
and F12 exits. Actions use `ActionMap` and the shared XInput adapter. The shared
runtime advances at 60 Hz; the older Vulkan player still uses its 120 Hz loop.

## Studio Play/Stop and project settings

Start the viewer with `--gui`. The World page contains character and optional
Gameplay DLL paths, Idle/Walk/Run clip indices, Apply and Play/Stop controls.
An empty character field selects the generated robot. Apply validates and loads
the character before accepting the configuration. F4 toggles Play/Stop from
Studio or the embedded viewport.

glTF/GLB/VRM figures need not bring all three clips. When limbs are found by bone
name (Mixamo, VRM, Unreal and common Blender names), missing ones are procedural:
standing with the arms down, a walk and a run, fading to and from real clips. A
clip index past the last clip selects this. With a single clip the engine looks at
how far the thighs turn to tell a walk (also used, faster, for running) from an
idle. Figures without recognised limbs use the nearest clip they have, or none.
Procedural clips do not move hair or skirts.

Play keeps an authoring snapshot. Stop restores object IDs, placements,
selection, camera, world time and scale. Managed object moves/deletions during
play do not change the saved project. Project saving and authoring mutations are
rejected during play. Choosing Save when closing Studio during play also saves
the authoring snapshot, never the transient play world. A paused editor clock starts running during play and
returns to its saved scale on Stop. Particle simulation restarts on Stop;
individual particle states are not restored.

Projects with gameplay configuration use `RME_PROJECT 4`, storing relative UTF-8
character and assembly references and the clip mapping. Versions 1–3 remain
readable; projects without gameplay configuration can still be written as
version 3. This is project-level gameplay configuration, not a complete
per-entity component or managed Behaviour authoring system.

Gameplay DLLs use `Rme.GameScript.Update(float time,float dt)` and
`Rme.SceneNative`: enumerate objects, read/set positions, destroy objects, query
actions and raycast. Native scene commands commit only after a successful managed
update. A script exception discards that update's commands and disables the
failing script while the viewer continues. Gameplay scripts are inactive in edit
mode and get a fresh host when Studio starts a new play session. The existing
interactive source editor and hot replacement workflow remain MMD-oriented.

`.rmegame` stores scene identity/signature, character/project references, player
position/yaw/time and model placements. It does not save all rigid-body
velocities, animation queues or managed fields. Source changes invalidate
incompatible saves rather than silently applying them to a different scene.

## Rendering and geometry

The shared FrameGraph declares both textures and buffers, including compute-write
to indirect-read dependencies. Static scene drawing uses GPU AABB frustum culling,
screen-error LOD selection and indexed indirect arguments. CPU code still binds
and submits individual material draws. Command compaction, Hi-Z occlusion and
Page/Meshlet residency/scheduling are not implemented in the scene main path.

Static geometry and glTF skinned primitives have runtime clustering LODs, with
material boundaries, normal/UV constraints, boundary locking and measured vertex
remap error. Skinning additionally keeps distinct joint/weight classes separate
and bounds current-pose error. The owned robot is verified to choose fewer
triangles at distance. This is not an offline cook/cache/streaming pipeline or
a claim of production-quality LOD for all deformations. No GPU speedup is claimed
without a separate timing measurement.

Shared glTF rendering includes GPU skinning, basic cel lighting and an extruded
outline. It preserves per-primitive material factors and base-color textures;
full normal/metallic-roughness/emissive maps, multiple skins and advanced NPR
remain incomplete.

The common path renders directional sun depth, PCF shadows, half-resolution
SSAO with depth bilateral filtering, HDR composition, then tone mapping. glTF,
static geometry and native HDR MMD rendering cast and receive the common sun
shadow. Custom MME object materials retain their own shader contract. The sun
uses a fixed region; cascades, point-light shadows, reflection probes, SSR and
roughness-prefiltered environment lighting remain unfinished.

The AO mask stores physical AO in **R**, the exact 8-bit value **6** in **G**,
and zero in B. The final image uses R for AO. `--capture-mask=<path.ppm>` exports
the actual filtered GPU mask. Every exported mask pixel must have at least one
RGB channel in `{1,2,3,6}`. There is no limit on final-image color count.

`--cpu-draw`, `--no-lod`, `--no-ao` and `--no-shadows` select diagnostic references.

## Physics and build variants

`RME_PHYSICS=ON` builds the general Bullet world independently of `RME_MMD`.
The world supports static/dynamic boxes, filtering, triggers, ray queries, body
snapshots and a swept capsule controller with jump/ground contact. Local play
uses scene boxes and placed model AABB proxies. Tests cover upright capsule
placement/teleport, high-speed wall sweeps, jumping/landing and blocked-animation
return to Idle. Arbitrary mesh/convex shapes, collider editing, full persistence,
stair/slope coverage, and unification with MMD/Saba and network physics remain.

A separate build with `RME_MMD=OFF`, `RME_ENABLE_MONO=OFF`, `RME_LIVE2D=OFF` and
`RME_PHYSICS=ON` builds the playable RHI runtime without the optional adapters.
Use native Windows Ninja with MSVC; Cygwin Ninja interprets MSVC paths through
`/bin/sh` and is unsuitable for this configuration.

`tools/msvc_compile.py` uses MSVC `/sourceDependencies` JSON to feed Ninja's
dependency database independently of localized compiler output. The dependency
CTest checks actual recorded C/C++ headers rather than merely rebuilding a
single top-level source file.

## Spatial audio

`AudioSystem` now owns spatial voices by persistent handles. Listener orientation,
position/velocity, source position/velocity, inverse-distance attenuation,
rolloff/range, looping, per-source volume, pause/resume and voice reclamation use
the actual miniaudio mixer. UTF-8 filenames use Windows wide-path loading.
Offline PCM tests verify left/right energy, camera rotation, distance attenuation,
mute, pause/resume and completed/stopped voice lifetime without requiring speakers.

Studio Assets imports and previews WAV/FLAC/MP3 at the selected placement pivot
(or the default scene position). The camera drives the listener. Gameplay C#
can call `SceneNative.RequestSound(path,x,y,z,volume)`; requests are queued until
the managed update and scene transaction succeed. A return value of 1 accepts
the request, while file/device failures are reported after commit and do not undo
scene edits. Failed managed updates produce no sound requests. Pause stops audio
time; Studio Stop releases its spatial voices. `--audio-offline` selects the
deterministic mixer for native integration validation.

These are spatial playback and asset-preview foundations. Persistent emitter
components, mixer buses/editor controls, music transitions, streaming/cache work,
occlusion/HRTF and physical speaker listening verification remain incomplete.

## Native project export

Studio now exports the current authoring snapshot to a Windows EXE/data directory, optional ZIP, or a network client plus separately deployable headless Windows server. Dependencies, portable launch configuration and optional Mono runtime are cooked into the export. Mobile/console targets currently expose missing-adapter diagnostics; their runtime/SDK backends remain unimplemented. See [Game export](EXPORT.md) for the exact support matrix and official sources.

## Package and verify

```powershell
python D:\RollingMesh\tools\package_game.py --output D:\RollingMesh\out\game
python D:\RollingMesh\tools\validate_package.py
python D:\RollingMesh\tools\validate_studio_play.py
python D:\RollingMesh\tools\validate_shared_runtime.py
```

The packager requires a new destination and preserves existing packages. It
copies the executable, local DLLs, compiled shaders, licenses and only the owned
robot/sample scene. `Play.cmd` launches D3D12; `Play.cmd --backend=vulkan` selects
Vulkan. Runtime assets/shaders resolve beside the executable. Shader, glTF,
texture, scene and save paths support UTF-8, including Chinese directories.
The sample does not include external MMD/Live2D models or optional managed SDK
data. This Python tool packages the owned sample; native project export is described above. Clean-machine installer certification is still pending. A suitable driver and the
Microsoft Visual C++ runtime are required.

Validation artifacts are written under `out/profiling`:

- `shared_runtime/report.json`: 61 checks across both backends, including CPU/GPU
  image equivalence, real animated LOD changes, collision/locomotion, restart from
  saves, flat-plane AO, per-pixel mask constraints and backend image agreement.
- `studio_play/report.json`: native Studio controls, two managed play sessions
  per backend plus Save-on-close during a third session, actual object edits/deletion, blocked transient saves and exact
  authoring-state restoration, audio asset import/preview and managed spatial
  sound requests. Audio uses offline mixing for this test.
- `package/report.json`: SHA256 manifest, a package copy outside the source tree
  in a Chinese path, both backends, save/reload and the actual exported mask.

Run CTest in `build_msvc` for CPU/GPU/unit regression coverage. MMD graph tests
also compare native HDR receiver images with controlled occluded/unoccluded sun
depth and with shadows disabled. These checks establish functional behavior,
not measured GPU performance or full completion of the seven phases.

## Remaining engine-wide work

The large outstanding areas are scene-level material batching/compaction and
Page/Meshlet scheduling; general entity/component authoring and persistence;
unified physics across old gameplay, MMD and networking; animation events/root
motion and retargeting; offline asset cooking and LOD quality; advanced NPR and
reflections; general UI layout/events, emitter/mixer authoring, broader
per-object managed APIs and managed-state migration.
