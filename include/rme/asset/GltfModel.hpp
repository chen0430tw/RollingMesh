#pragma once
#include <vector>
#include <string>
#include <cstdint>

namespace rme {

// A skinned vertex from a glTF mesh (joint indices already remapped to the
// skin's 0..numJoints-1). Layout matches the engine's SkinVertex so it can be
// uploaded straight to the skinning pipeline.
struct GltfVertex { float pos[3]; float nrm[3]; float uv[2]; float w[4]; uint32_t j[4]; };

// A loaded glTF skinned model. `impl` keeps the parsed cgltf data + skin alive
// so the animation can be sampled per-frame. Matrices are column-major (glTF/
// GLSL convention) — upload directly, no transpose.
struct GltfMaterial {
    float color[4]{1,1,1,1};float metallic=1,roughness=1,alphaCutoff=.5f;
    bool alphaMask=false,doubleSided=false;
    std::vector<uint8_t> rgba;int width=0,height=0;
};
struct GltfPrimitive {uint32_t first=0,count=0,material=0;};
struct GltfModel {
    std::vector<GltfMaterial> materials;
    std::vector<GltfPrimitive> primitives;
    std::vector<std::string> animationNames;
    std::vector<float> animationDurations;
    std::vector<GltfVertex> vertices;
    std::vector<uint32_t>   indices;
    bool   outline     = true;      // inverted-hull ink lines; off for hard-surface props
    int    numJoints   = 0;
    int    animCount   = 0;
    bool   composed    = false;     // several or unskinned meshes: vertices need the bind pose
    float  animDuration = 0.0f;     // duration of animation 0 (seconds)
    float  fitScale    = 1.0f;      // suggested uniform scale to ~1.8 units tall
    float  baseOffsetY = 0.0f;      // model-space Y of the lowest vertex (for floor placement)
    std::vector<uint8_t> texRgba;   // decoded base-color texture (RGBA8, top-down); empty if none
    int    texW = 0, texH = 0;
    void*  impl        = nullptr;   // opaque: cgltf_data* + skin/joint info
    bool   valid() const { return !vertices.empty() && impl; }
};

// Load a .gltf/.glb skinned model (all primitives of first skinned mesh). Returns an empty
// model on failure. Call gltfFree() when done.
GltfModel loadGltf(const std::string& path);
void      gltfFree(GltfModel& m);
// Apply joint matrices (as written by gltfPose) to one vertex on the CPU.
void      gltfSkinVertex(GltfVertex& v, const float* joints);

// Sample animation `anim` at time `t` (looped) and write `numJoints` column-major
// 4x4 joint matrices (16 floats each) into `outJoints`. A uniform `scale` and
// world translation (ox,oy,oz) are baked in so the posed mesh lands in the scene.
// Retained cgltf parent-walk evaluator for numerical/performance comparisons.
void gltfPoseReference(const GltfModel& m,float t,int anim,float* out,float scale,float ox,float oy,float oz);
void gltfPose(const GltfModel& m, float t, int anim, float* outJoints,
              float scale, float ox, float oy, float oz);

// Blend local TRS before hierarchy evaluation; never blend final skin matrices.
void gltfPoseBlend(const GltfModel& m, float sourceTime, int sourceClip,
                   float targetTime, int targetClip, float alpha, float* outJoints,
                   float scale, float ox, float oy, float oz);

} // namespace rme
