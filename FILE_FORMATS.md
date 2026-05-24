# RollingMesh — File Formats & Game Project Structure

This defines RME's **native** formats, its **import** strategy for mainstream game
formats, and the **game project** directory layout. Status legend: ✅ implemented ·
🟡 partial/untested · ⬜ planned.

---

## 1. Native formats

### `.rmscene` — scene / level (text) ✅
Line-based, `#` comments. One directive per line. Resolved relative to the working
directory. Loader: `rme::loadScene()` (`src/scene/SceneFile.cpp`).

```
floor <y>
spawn <x> <z>                                       # player start; y = floor + 1.6
light <x> <y> <z>                                   # optional static point light
box   <cx> <cy> <cz> <hx> <hy> <hz> <r> <g> <b> [solid]
model <path> <x> <z> <fit> <r> <g> <b> [solid]      # path -> loadModelAsset (.obj/.dff)
goal  <cx> <cz>                                      # glowing pad + win trigger
```
`solid` adds an AABB collider. `box` without it (e.g. the floor) renders only.
`scenes/mini.rmscene` reproduces the built-in mini level exactly (7592 verts, 10 colliders).

### `.rmproj` — project manifest (text) ⬜
Top-level game manifest the launcher reads:
```
name     My Game
start    scenes/level01.rmscene
assets   assets/
window   1280 720
```

### `.rmp` — streaming page (binary, internal) ✅
Per-page geometry chunks for the DPA residency demo: `[u32 vc][u32 ic][Vertex*][u32*]`.
Internal to the streaming system (CORE), not an authoring format.

---

## 2. Importing mainstream formats

Industry landscape (2025): **glTF 2.0/GLB** is the open runtime standard — compact,
PBR, reads straight into GPU memory, no license strings; **FBX** dominates authoring
pipelines but its SDK license is hostile to open source; **OBJ** is the simple
geometry baseline; **USD** is the heavyweight scene-interchange format; **COLLADA**
is effectively dead. (Sources below.)

| Format | Ext | Use | RME status |
|--------|-----|-----|-----------|
| Wavefront OBJ | `.obj` | simple meshes | ✅ `loadObj` |
| glTF 2.0 / GLB | `.gltf`/`.glb` | **recommended** runtime model+material+anim | ⬜ next priority |
| FBX | `.fbx` | authoring interchange | ⬜ via offline convert→glTF (avoid the SDK) |
| USD / USDZ | `.usd*` | large scene interchange | ⬜ later |
| COLLADA | `.dae` | legacy | ✗ won't support (dead) |

**Policy:** native runtime = glTF 2.0; everything else is converted offline (Assimp/
Blender) to glTF or OBJ. Import dispatch is `rme::loadModelAsset(path)` by extension
(`src/asset/AssetImport.cpp`).

---

## 3. RenderWare (GTA III / Vice City / San Andreas)

RenderWare 3.x binary-stream formats. Every chunk is a 12-byte header
`{u32 type, u32 size, u32 libraryId}` followed by `size` bytes of child chunks or data.

### `.dff` — model ✅ (verified)
Hierarchy: `Clump(0x10) → { FrameList(0x0E), GeometryList(0x1A) → Geometry(0x0F),
Atomic(0x14)* }`. `rme::loadDff`:
1. **Frame List** → per-frame local matrix (3 basis vec3 + position + parent); composes
   parent→child into world transforms.
2. **Geometry List** → each Geometry's struct (flags, numTris, numVerts, +pre-3.4 surface
   props), optional vertex colors / UVs, triangle list `(v1,v0,matId,v2)`, bounding sphere,
   then position + normal arrays — collected in local (Z-up) space.
3. **Atomics** → place geometry[i] at frame[j]'s world transform, convert RW **Z-up →
   RME Y-up** (`(x,y,z)→(x,z,-y)`), negate normals to RME's inward convention, merge.

**Verified** against real GTA files: `cholsabr.dff` (RW 3.3, 20 geometries / 20 atomics →
a complete car) and the GTA3 `ALI*` set (RW 3.6). Not yet handled: native/platform-compressed
geometry (skipped), skin/animation, per-material textures (needs `.txd`).

### `.txd` — texture dictionary ✅ (decode verified)
`TextureDictionary(0x16) → TextureNative(0x15)*`. `rme::loadTxd` scans for Texture
Native chunks, parses the D3D8 (compression byte) / D3D9 (d3dFormat FourCC) header, and
decodes each level-0 raster to RGBA8: **DXT1/DXT3/DXT5**, raw **8888/888**, and **PAL8**.
Returns `{name, w, h, rgba}` per texture. **Verified**: `gimpy_diffuse` 512² (raw 888 —
the alien's full skin) and `cholsabr.txd`'s 7 DXT1/DXT3 Sabre textures decode cleanly
(`tools/txd_probe.cpp` dumps them to BMP). **Remaining:** wire onto the 3D models —
needs the `.dff` to keep its UVs (currently skipped) + per-material texture binding +
multi-texture draws (today the renderer uses one shared albedo). That's the next step.

### `.col` — collision ⬜
Container of one or more models: spheres + boxes + triangle mesh, versions
`COLL`(v1) / `COL2` / `COL3` (FourCC-tagged). → map boxes/spheres/mesh-bounds to
`rme::AABB`/`Sphere` colliders. `rme::loadCol` is stubbed pending a sample `.col`.

> To finish `.dff/.txd/.col`: drop a sample file (from your own GTA install) into
> `assets/` and they can be implemented and verified against it — a proprietary binary
> format can't be parsed reliably without a reference file.

### Texturing imported models — the Godot way ⬜ (plan)
How Godot does it: a mesh is split into **surfaces, one per material**; each surface is
drawn separately, binding its material's **uniform set** (descriptor set) which carries
that material's albedo texture (`ArrayMesh.add_surface_from_arrays` + `surface_set_material`;
the renderer issues one draw per surface and binds the descriptor via `draw_list_bind_uniform_set`).
RME mirrors this:
1. **`loadDff`**: stop skipping UVs; parse each Geometry's Material List → per-material
   texture name; emit the mesh as **surfaces** `{indexRange, textureName}` (triangles grouped
   by material).
2. **`loadTxd`** (done): decode → a `name → RGBA` map.
3. Upload each referenced texture as a GPU image + a combined-image-sampler descriptor set
   (one per texture, like `gAlbedoSet` today but per-texture).
4. Render imported textured props as their **own objects**: per surface, bind its texture
   descriptor + draw its index range (shading mode = textured). The baked static level stays
   a single draw; textured props are separate per-surface draws — exactly Godot's model.

---

## 4. Game project directory structure

A game built **on** RME (engine stays a separate dependency):

```
mygame/
├── game.rmproj              # manifest: name, start scene, window
├── scenes/
│   ├── level01.rmscene      # levels (text, data-driven)
│   └── level02.rmscene
├── assets/
│   ├── models/  *.obj *.glb *.dff
│   ├── textures/ *.png *.txd
│   └── collision/ *.col
├── scripts/                 # (future) gameplay logic
└── build/
```

RME engine repo layout and the open/core split are in **ARCHITECTURE.md**.
Asset paths inside `.rmscene` are relative to the working directory (the project root
when shipped; `vulkan/` for the in-repo demo).

---

## Sources
- [Godot: support glTF 2.0 as THE game-engine exchange format](https://godotengine.org/article/we-should-all-use-gltf-20-export-3d-assets-game-engines/)
- [glTF (Wikipedia)](https://en.wikipedia.org/wiki/GlTF) · [glTF vs FBX](https://www.threekit.com/blog/gltf-vs-fbx-which-format-should-i-use)
- [3D model formats guide 2025](https://www.vividworks.com/blog/3d-model-formats-guide)
- [RenderWare binary stream file (GTAMods)](https://gtamods.com/wiki/RenderWare_binary_stream_file)
- [Collision File / COL (GTAMods)](https://gtamods.com/wiki/Collision_File)
