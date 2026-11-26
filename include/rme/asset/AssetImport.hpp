#pragma once
#include "rme/geometry/GeometryTypes.hpp"
#include "rme/physics/Collision.hpp"
#include <string>
#include <vector>

namespace rme {

// Unified model import: dispatches on file extension.
//   .obj  -> loadObj            (implemented)
//   .dff  -> loadDff            (RenderWare geometry; implemented, see note)
//   .pmx/.pmd -> static MMD snapshot when built with RME_MMD (CMake)
// Skinned glTF uses GltfModel.hpp; animated MMD uses mmd/MmdModel.hpp.
// Returns an empty mesh (and logs) on unknown/unsupported extensions.
Mesh loadModelAsset(const std::string& path);

// RenderWare DFF (GTA III / VC / SA). Walks the RW binary chunk tree
// (Clump -> Geometry List -> Geometry) and extracts the first geometry's
// positions / normals / uvs / triangles into an RME mesh (normals negated to
// RME's inward convention). Best-effort across RW versions — verify against a
// real .dff from a GTA install. Returns empty mesh on failure.
Mesh loadDff(const std::string& path);

// A material group within an imported model: an index range into the mesh's
// triangle list (in indices, i.e. triangles*3) + the texture name it uses.
struct ModelSurface { uint32_t firstIndex = 0, indexCount = 0; std::string texture; Color color{1,1,1,1};
                      std::string lightmap; };   // GIMI/Genshin: ps-t2 LightMap (AO/spec ramp), empty otherwise
// A named frame node (e.g. GTA "wheel_lf_dummy") with its full world transform in
// RW Z-up (rotation basis rx/ry/rz + position), so the caller can attach wheels/parts
// with correct orientation (incl. left/right mirroring).
struct FrameNode { std::string name; Vec3 rx{1,0,0}, ry{0,1,0}, rz{0,0,1}, pos{}; };
struct ImportedModel { Mesh mesh; std::vector<ModelSurface> surfaces; std::vector<FrameNode> frames; };

// Full RenderWare DFF import: keeps UVs, parses material lists -> per-material
// texture names, and groups triangles into surfaces (for per-material texturing,
// Godot-style). loadDff() above is a thin wrapper returning just the merged mesh.
// If onlyFrame is non-empty, only geometry attached to a frame whose name exactly
// matches onlyFrame (case-insensitive) is emitted — e.g. extract one wheel from a pack.
ImportedModel loadDffModel(const std::string& path, const std::string& onlyFrame = "");

// A decoded texture from a RenderWare .txd (RGBA8, top-down rows).
struct TxdTexture {
    std::string           name;
    int                   width  = 0;
    int                   height = 0;
    std::vector<uint8_t>  rgba;   // width*height*4
};

// RenderWare TXD (GTA texture dictionary). Scans for Texture Native chunks and
// decodes each level-0 raster to RGBA8 (DXT1/3/5, raw 8888/888, PAL8/PAL4).
// Returns one entry per texture; empty on failure.
std::vector<TxdTexture> loadTxd(const std::string& path);

// RenderWare COL (collision): planned. Parses COLL/COL2/COL3 spheres+boxes+mesh
// into AABB colliders. Returns empty until a sample .col is available to verify.
std::vector<AABB> loadCol(const std::string& path);

// DDS texture decode (BC1/BC3/BC7, incl. DX10 extended header). Decodes the top
// mip to RGBA8 (top-down) via bcdec. Genshin/XXMI dumps are typically BC7.
TxdTexture loadDds(const std::string& path);

// GIMI / 3DMigoto frame-dump (Genshin etc.): parses the mod .ini, loads the
// shared Position (POSITION@0, NORMAL@12) + Texcoord (UV@4) buffers, and groups
// each drawn part's index buffer into a surface tagged with its diffuse .dds
// (relative to the .ini's folder). Mesh is Y-up; normals stored RME-inward.
ImportedModel loadGimi(const std::string& iniPath);
// The GIMI .ini that references a .buf / .ib file, or empty when none is found nearby.
std::string findGimiIni(const std::string& bufferPath);

} // namespace rme
