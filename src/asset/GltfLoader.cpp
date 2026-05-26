// glTF 2.0 skinned-model loader + animation sampler, built on cgltf (MIT).
// Produces skinned vertices + per-frame joint matrices for the GPU skinning
// pipeline. All matrices are column-major (glTF/GLSL convention).
#include "rme/asset/GltfModel.hpp"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <vector>
#include <algorithm>

#define CGLTF_IMPLEMENTATION
#include "../../third_party/cgltf/cgltf.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include "../../third_party/stb/stb_image.h"

namespace rme {
namespace {

// ---- column-major 4x4 helpers ---------------------------------------------
void mat4Identity(float* m) { std::memset(m, 0, 64); m[0] = m[5] = m[10] = m[15] = 1.0f; }
void mat4Mul(const float* a, const float* b, float* out) {     // out = a * b
    float t[16];
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            float s = 0.0f;
            for (int k = 0; k < 4; ++k) s += a[k*4 + r] * b[c*4 + k];
            t[c*4 + r] = s;
        }
    std::memcpy(out, t, 64);
}

// Everything we keep alive to sample the animation each frame.
struct GltfImpl {
    cgltf_data*               data = nullptr;
    cgltf_skin*               skin = nullptr;
    std::vector<cgltf_node*>  jointNodes;     // skin joints, in JOINTS_0 index order
    std::vector<float>        invBind;         // 16 * numJoints, column-major
};

const cgltf_attribute* findAttr(const cgltf_primitive* p, cgltf_attribute_type t) {
    for (cgltf_size i = 0; i < p->attributes_count; ++i)
        if (p->attributes[i].type == t) return &p->attributes[i];
    return nullptr;
}

} // namespace

GltfModel loadGltf(const std::string& path) {
    GltfModel model;
    cgltf_options opt{};
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&opt, path.c_str(), &data) != cgltf_result_success) {
        std::printf("[gltf] parse failed: %s\n", path.c_str()); return model;
    }
    if (cgltf_load_buffers(&opt, data, path.c_str()) != cgltf_result_success) {
        std::printf("[gltf] load_buffers failed: %s\n", path.c_str()); cgltf_free(data); return model;
    }

    const std::string baseDir = path.substr(0, path.find_last_of("/\\") + 1);

    // Find a node that has both a mesh and a skin (the skinned character).
    cgltf_node* meshNode = nullptr;
    for (cgltf_size i = 0; i < data->nodes_count; ++i)
        if (data->nodes[i].mesh && data->nodes[i].skin) { meshNode = &data->nodes[i]; break; }
    if (!meshNode) { std::printf("[gltf] no skinned mesh node in %s\n", path.c_str()); cgltf_free(data); return model; }
    cgltf_mesh* mesh = meshNode->mesh;
    cgltf_skin* skin = meshNode->skin;

    // Merge all skinned primitives of the mesh into one buffer.
    for (cgltf_size pi = 0; pi < mesh->primitives_count; ++pi) {
        const cgltf_primitive* prim = &mesh->primitives[pi];
        const cgltf_attribute* aPos = findAttr(prim, cgltf_attribute_type_position);
        const cgltf_attribute* aNrm = findAttr(prim, cgltf_attribute_type_normal);
        const cgltf_attribute* aUv  = findAttr(prim, cgltf_attribute_type_texcoord);
        const cgltf_attribute* aJnt = findAttr(prim, cgltf_attribute_type_joints);
        const cgltf_attribute* aWgt = findAttr(prim, cgltf_attribute_type_weights);
        if (!aPos || !aJnt || !aWgt) continue;                  // not a skinned primitive

        uint32_t base = uint32_t(model.vertices.size());
        cgltf_size vcount = aPos->data->count;
        for (cgltf_size v = 0; v < vcount; ++v) {
            GltfVertex gv{};
            cgltf_accessor_read_float(aPos->data, v, gv.pos, 3);
            if (aNrm) cgltf_accessor_read_float(aNrm->data, v, gv.nrm, 3); else { gv.nrm[1] = 1.0f; }
            if (aUv)  cgltf_accessor_read_float(aUv->data, v, gv.uv, 2);
            cgltf_accessor_read_float(aWgt->data, v, gv.w, 4);
            cgltf_uint ji[4] = {0,0,0,0};
            cgltf_accessor_read_uint(aJnt->data, v, ji, 4);
            gv.j[0]=ji[0]; gv.j[1]=ji[1]; gv.j[2]=ji[2]; gv.j[3]=ji[3];
            model.vertices.push_back(gv);
        }
        if (prim->indices) {
            for (cgltf_size i = 0; i < prim->indices->count; ++i)
                model.indices.push_back(base + uint32_t(cgltf_accessor_read_index(prim->indices, i)));
        } else {
            for (uint32_t i = 0; i < vcount; ++i) model.indices.push_back(base + i);
        }
    }
    if (model.vertices.empty()) { std::printf("[gltf] no skinned primitive in %s\n", path.c_str()); cgltf_free(data); return model; }

    // Skin: joints + inverse bind matrices (column-major).
    GltfImpl* impl = new GltfImpl();
    impl->data = data; impl->skin = skin;
    int nj = int(skin->joints_count);
    model.numJoints = nj;
    impl->jointNodes.resize(nj);
    impl->invBind.assign(size_t(nj) * 16, 0.0f);
    for (int j = 0; j < nj; ++j) {
        impl->jointNodes[j] = skin->joints[j];
        if (skin->inverse_bind_matrices)
            cgltf_accessor_read_float(skin->inverse_bind_matrices, j, &impl->invBind[size_t(j)*16], 16);
        else
            mat4Identity(&impl->invBind[size_t(j)*16]);
    }

    // Bind-pose bounds (for fit/floor placement).
    float mnx=1e9f,mny=1e9f,mnz=1e9f,mxx=-1e9f,mxy=-1e9f,mxz=-1e9f;
    for (const auto& v : model.vertices) {
        mnx=std::min(mnx,v.pos[0]); mxx=std::max(mxx,v.pos[0]);
        mny=std::min(mny,v.pos[1]); mxy=std::max(mxy,v.pos[1]);
        mnz=std::min(mnz,v.pos[2]); mxz=std::max(mxz,v.pos[2]);
    }
    float h = std::max(mxy-mny, std::max(mxx-mnx, mxz-mnz));
    model.fitScale    = (h > 1e-4f) ? 1.8f / h : 1.0f;
    model.baseOffsetY = mny;

    model.animCount = int(data->animations_count);
    if (data->animations_count) {
        float dur = 0.0f;
        const cgltf_animation* a = &data->animations[0];
        for (cgltf_size s = 0; s < a->samplers_count; ++s) {
            const cgltf_accessor* in = a->samplers[s].input;
            if (in && in->has_max) dur = std::max(dur, in->max[0]);
        }
        model.animDuration = dur;
    }
    // Decode the base-color texture from the first material that has one.
    for (cgltf_size pi = 0; pi < mesh->primitives_count; ++pi) {
        const cgltf_primitive* prim = &mesh->primitives[pi];
        if (!prim->material || !prim->material->has_pbr_metallic_roughness) continue;
        const cgltf_texture* tex = prim->material->pbr_metallic_roughness.base_color_texture.texture;
        if (!tex || !tex->image) continue;
        const cgltf_image* im = tex->image;
        int w = 0, h = 0, c = 0; unsigned char* px = nullptr;
        if (im->buffer_view && im->buffer_view->buffer && im->buffer_view->buffer->data) {
            const unsigned char* bytes = static_cast<const unsigned char*>(im->buffer_view->buffer->data) + im->buffer_view->offset;
            px = stbi_load_from_memory(bytes, int(im->buffer_view->size), &w, &h, &c, 4);
        } else if (im->uri && std::strncmp(im->uri, "data:", 5) != 0) {
            px = stbi_load((baseDir + im->uri).c_str(), &w, &h, &c, 4);
        }
        if (px) {
            model.texW = w; model.texH = h;
            model.texRgba.assign(px, px + size_t(w) * h * 4);
            stbi_image_free(px);
            std::printf("[gltf] base-color texture: %dx%d\n", w, h);
        }
        break;
    }

    model.impl = impl;
    std::printf("[gltf] %s: %zu verts, %zu idx, %d joints, %d anims, dur %.2fs\n",
                path.c_str(), model.vertices.size(), model.indices.size(), nj, model.animCount, model.animDuration);
    return model;
}

void gltfFree(GltfModel& m) {
    if (m.impl) { GltfImpl* impl = static_cast<GltfImpl*>(m.impl); cgltf_free(impl->data); delete impl; m.impl = nullptr; }
}

void gltfPose(const GltfModel& m, float t, int anim, float* outJoints,
              float scale, float ox, float oy, float oz) {
    const GltfImpl* impl = static_cast<const GltfImpl*>(m.impl);
    if (!impl) return;
    cgltf_data* data = impl->data;

    // 1. Sample the animation channels into the nodes' TRS.
    if (anim >= 0 && anim < int(data->animations_count)) {
        const cgltf_animation* a = &data->animations[anim];
        float dur = 0.0f;                                   // this clip's own duration
        for (cgltf_size s = 0; s < a->samplers_count; ++s)
            if (a->samplers[s].input && a->samplers[s].input->has_max)
                dur = std::max(dur, a->samplers[s].input->max[0]);
        float tt = (dur > 1e-4f) ? std::fmod(t, dur) : 0.0f;
        for (cgltf_size c = 0; c < a->channels_count; ++c) {
            const cgltf_animation_channel* ch = &a->channels[c];
            const cgltf_animation_sampler* sm = ch->sampler;
            if (!ch->target_node || !sm || !sm->input || !sm->output) continue;
            cgltf_size n = sm->input->count;
            // find keyframe interval [k, k+1] for tt
            float t0 = 0, t1 = 0; cgltf_size k = 0;
            cgltf_accessor_read_float(sm->input, 0, &t0, 1);
            cgltf_size last = n - 1;
            float tlast; cgltf_accessor_read_float(sm->input, last, &tlast, 1);
            float frac = 0.0f;
            if (tt <= t0) { k = 0; frac = 0; }
            else if (tt >= tlast) { k = (last > 0) ? last - 1 : 0; frac = 1.0f; }
            else {
                for (cgltf_size i = 0; i + 1 < n; ++i) {
                    float ti, tj; cgltf_accessor_read_float(sm->input, i, &ti, 1);
                    cgltf_accessor_read_float(sm->input, i+1, &tj, 1);
                    if (tt >= ti && tt <= tj) { k = i; frac = (tj > ti) ? (tt - ti)/(tj - ti) : 0.0f; break; }
                }
            }
            if (sm->interpolation == cgltf_interpolation_type_step) frac = 0.0f;
            cgltf_node* nd = ch->target_node;
            if (ch->target_path == cgltf_animation_path_type_translation ||
                ch->target_path == cgltf_animation_path_type_scale) {
                float v0[3], v1[3];
                cgltf_accessor_read_float(sm->output, k, v0, 3);
                cgltf_accessor_read_float(sm->output, (k+1<n)?k+1:k, v1, 3);
                float out3[3] = { v0[0]+(v1[0]-v0[0])*frac, v0[1]+(v1[1]-v0[1])*frac, v0[2]+(v1[2]-v0[2])*frac };
                if (ch->target_path == cgltf_animation_path_type_translation) { nd->translation[0]=out3[0]; nd->translation[1]=out3[1]; nd->translation[2]=out3[2]; nd->has_translation=1; }
                else { nd->scale[0]=out3[0]; nd->scale[1]=out3[1]; nd->scale[2]=out3[2]; nd->has_scale=1; }
            } else if (ch->target_path == cgltf_animation_path_type_rotation) {
                float q0[4], q1[4];
                cgltf_accessor_read_float(sm->output, k, q0, 4);
                cgltf_accessor_read_float(sm->output, (k+1<n)?k+1:k, q1, 4);
                float dot = q0[0]*q1[0]+q0[1]*q1[1]+q0[2]*q1[2]+q0[3]*q1[3];
                if (dot < 0) { for (int e=0;e<4;++e) q1[e] = -q1[e]; }   // shortest path
                float q[4]; for (int e=0;e<4;++e) q[e] = q0[e]+(q1[e]-q0[e])*frac;  // nlerp
                float len = std::sqrt(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]);
                if (len > 1e-6f) for (int e=0;e<4;++e) q[e] /= len;
                nd->rotation[0]=q[0]; nd->rotation[1]=q[1]; nd->rotation[2]=q[2]; nd->rotation[3]=q[3]; nd->has_rotation=1;
            }
        }
    }

    // 2. placement = scale then translate (column-major).
    float place[16]; mat4Identity(place);
    place[0]=scale; place[5]=scale; place[10]=scale;
    place[12]=ox; place[13]=oy; place[14]=oz;

    // 3. jointMatrix = placement * worldJoint * invBind  (column-major).
    for (int j = 0; j < m.numJoints; ++j) {
        float world[16]; cgltf_node_transform_world(impl->jointNodes[j], world);
        float tmp[16], jm[16];
        mat4Mul(world, &impl->invBind[size_t(j)*16], tmp);   // world * invBind
        mat4Mul(place, tmp, jm);                              // placement * (world*invBind)
        std::memcpy(outJoints + size_t(j)*16, jm, 64);
    }
}

} // namespace rme
