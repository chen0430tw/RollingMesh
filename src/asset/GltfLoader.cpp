// glTF 2.0 skinned-model loader + animation sampler, built on cgltf (MIT).
// Produces skinned vertices + per-frame joint matrices for the GPU skinning
// pipeline. All matrices are column-major (glTF/GLSL convention).
#include "rme/asset/GltfModel.hpp"
#include "rme/animation/Skeleton.hpp"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <vector>
#include <algorithm>
#include <array>
#include <map>
#include <utility>
#include <filesystem>
#include <fstream>
#include <limits>

#define CGLTF_IMPLEMENTATION
#include "../../third_party/cgltf/cgltf.h"

#include <cctype>
#include <functional>
#include <initializer_list>
#define STBI_WINDOWS_UTF8
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_ONLY_TGA
#include "../../third_party/stb/stb_image.h"

namespace rme {
namespace {
struct GltfImpl;
bool findHuman(GltfImpl& impl);

// cgltf file callbacks use UTF-8 on all platforms, including external .bin files.
cgltf_result readGltfFile(const cgltf_memory_options* memory, const cgltf_file_options*,
                         const char* path, cgltf_size* size, void** data) {
    try {
        std::ifstream file(std::filesystem::u8path(path), std::ios::binary | std::ios::ate);
        if (!file) return cgltf_result_file_not_found;
        auto end=file.tellg();
        if(end<0) return cgltf_result_io_error;
        auto count=size&&*size?*size:cgltf_size(end);
        if(count>cgltf_size(end)||count>cgltf_size((std::numeric_limits<std::streamsize>::max)()))return cgltf_result_io_error;
        auto allocate=memory->alloc_func?memory->alloc_func:cgltf_default_alloc;
        auto release=memory->free_func?memory->free_func:cgltf_default_free;
        auto bytes=allocate(memory->user_data,count?count:1);
        if(!bytes)return cgltf_result_out_of_memory;
        file.seekg(0);file.read(static_cast<char*>(bytes),std::streamsize(count));
        if(!file){release(memory->user_data,bytes);return cgltf_result_io_error;}
        if(size)*size=count;
        if(data)*data=bytes;else release(memory->user_data,bytes);
        return cgltf_result_success;
    }catch(...){return cgltf_result_io_error;}
}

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
    std::vector<cgltf_node*>  jointNodes;     // skin joints, in JOINTS_0 index order
    std::vector<float>        invBind;         // 16 * numJoints, column-major
    struct Pose { float t[3], q[4], s[3]; };
    std::vector<Pose> bindPose,sourcePose,targetPose;
    std::unique_ptr<animation::Skeleton> skeleton;
    std::vector<animation::Transform> localPose;
    std::vector<animation::Matrix> localMatrices,worldMatrices;
    bool matrixNodes=false;
    // A body part to turn: its node and the bind-pose world rotation of the node's parent.
    struct Part { int node=-1; float parent[4]{0,0,0,1}; };
    struct Human {
        Part thigh[2],shin[2],arm[2],forearm[2],spine,hips; // 0 left, 1 right
        float lower[2]{},side[2]{1,-1},front=1,leg=0;       // arm drop, arm side (+X / -X), facing, leg length in hips units
    } human;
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
    opt.file.read=readGltfFile;
    cgltf_data* data = nullptr;
    if (cgltf_parse_file(&opt, path.c_str(), &data) != cgltf_result_success) {
        std::printf("[gltf] parse failed: %s\n", path.c_str()); return model;
    }
    if (cgltf_load_buffers(&opt, data, path.c_str()) != cgltf_result_success) {
        std::printf("[gltf] load_buffers failed: %s\n", path.c_str()); cgltf_free(data); return model;
    }

    if(cgltf_validate(data)!=cgltf_result_success){std::printf("[gltf] invalid asset: %s\n",path.c_str());cgltf_free(data);return model;}
    const std::string baseDir = path.substr(0, path.find_last_of("/\\") + 1);

    // Every mesh node takes part: skinned meshes share one joint table, and unskinned
    // meshes become rigid parts that follow their node.
    std::vector<cgltf_node*> jointNodes;std::vector<std::array<float,16>> inverseBind;
    std::map<std::pair<cgltf_node*,std::array<float,16>>,uint32_t> jointIds;
    auto jointOf=[&](cgltf_node* node,const std::array<float,16>& inverse){
        auto [it,inserted]=jointIds.try_emplace({node,inverse},uint32_t(jointNodes.size()));
        if(inserted){jointNodes.push_back(node);inverseBind.push_back(inverse);}
        return it->second;
    };
    cgltf_size meshNodes=0;cgltf_mesh* mesh=nullptr;
    for(cgltf_size ni=0;ni<data->nodes_count;++ni){
    cgltf_node* meshNode=&data->nodes[ni];
    if(!meshNode->mesh)continue;
    ++meshNodes;cgltf_skin* skin=meshNode->skin;
    if(!mesh||(skin&&!model.composed)){mesh=meshNode->mesh;model.composed=skin!=nullptr;}
    cgltf_mesh* part=meshNode->mesh;
    std::vector<uint32_t> remap;
    std::array<float,16> identity{};mat4Identity(identity.data());
    if(skin)for(cgltf_size k=0;k<skin->joints_count;++k){
        auto inverse=identity;if(skin->inverse_bind_matrices)cgltf_accessor_read_float(skin->inverse_bind_matrices,k,inverse.data(),16);
        remap.push_back(jointOf(skin->joints[k],inverse));
    }else remap.push_back(jointOf(meshNode,identity));

    // Merge all skinned primitives of the mesh into one buffer.
    for (cgltf_size pi = 0; pi < part->primitives_count; ++pi) {
        const cgltf_primitive* prim = &part->primitives[pi];
        const cgltf_attribute* aPos = findAttr(prim, cgltf_attribute_type_position);
        const cgltf_attribute* aNrm = findAttr(prim, cgltf_attribute_type_normal);
        const cgltf_attribute* aUv  = findAttr(prim, cgltf_attribute_type_texcoord);
        const cgltf_attribute* aJnt = findAttr(prim, cgltf_attribute_type_joints);
        const cgltf_attribute* aWgt = findAttr(prim, cgltf_attribute_type_weights);
        if (!aPos || (skin && (!aJnt || !aWgt))) continue;

        if(prim->type!=cgltf_primitive_type_triangles)continue;
        uint32_t first=uint32_t(model.indices.size());
        uint32_t base = uint32_t(model.vertices.size());
        cgltf_size vcount = aPos->data->count;
        for (cgltf_size v = 0; v < vcount; ++v) {
            GltfVertex gv{};
            cgltf_accessor_read_float(aPos->data, v, gv.pos, 3);
            if (aNrm) cgltf_accessor_read_float(aNrm->data, v, gv.nrm, 3); else { gv.nrm[1] = 1.0f; }
            if (aUv)  cgltf_accessor_read_float(aUv->data, v, gv.uv, 2);
            cgltf_uint ji[4] = {0,0,0,0};
            if(skin){
                cgltf_accessor_read_float(aWgt->data, v, gv.w, 4);
                cgltf_accessor_read_uint(aJnt->data, v, ji, 4);
            }else gv.w[0]=1;
            gv.j[0]=ji[0]; gv.j[1]=ji[1]; gv.j[2]=ji[2]; gv.j[3]=ji[3];
            float totalWeight=0;bool valid=true;for(unsigned j=0;j<4;++j){valid=valid&&std::isfinite(gv.w[j])&&gv.w[j]>=0&&(gv.w[j]==0||gv.j[j]<remap.size());totalWeight+=gv.w[j];}for(float p:gv.pos)valid=valid&&std::isfinite(p);
            if(!valid||totalWeight<1e-8f){std::printf("[gltf] invalid skin weights/indices\n");cgltf_free(data);return {};}
            for(unsigned j=0;j<4;++j)gv.j[j]=gv.w[j]>0?remap[gv.j[j]]:0;
            model.vertices.push_back(gv);
        }
        if (prim->indices) {
            for (cgltf_size i = 0; i < prim->indices->count; ++i)
                model.indices.push_back(base + uint32_t(cgltf_accessor_read_index(prim->indices, i)));
        } else {
            for (uint32_t i = 0; i < vcount; ++i) model.indices.push_back(base + i);
        }
        model.primitives.push_back({first,uint32_t(model.indices.size())-first,prim->material?uint32_t(prim->material-data->materials):uint32_t(data->materials_count)});
    }
    }
    model.composed=meshNodes>1||(mesh&&!model.composed);
    if (model.vertices.empty()) { std::printf("[gltf] no triangle mesh in %s\n", path.c_str()); cgltf_free(data); return model; }

    // Skin: joints + inverse bind matrices (column-major).
    GltfImpl* impl = new GltfImpl();
    impl->data = data;
    impl->bindPose.resize(data->nodes_count);
    for (cgltf_size i = 0; i < data->nodes_count; ++i) {
        auto& p = impl->bindPose[i]; const auto& n = data->nodes[i];
        std::copy_n(n.translation, 3, p.t); std::copy_n(n.rotation, 4, p.q); std::copy_n(n.scale, 3, p.s);
    }
    std::vector<animation::Joint> joints(data->nodes_count);
    for(size_t i=0;i<joints.size();++i){auto& n=data->nodes[i];auto& j=joints[i];j.name=std::to_string(i)+":"+(n.name?n.name:"");j.parent=n.parent?int(n.parent-data->nodes):-1;std::copy_n(n.translation,3,j.rest.translation.begin());std::copy_n(n.rotation,4,j.rest.rotation.begin());std::copy_n(n.scale,3,j.rest.scale.begin());impl->matrixNodes=impl->matrixNodes || (n.has_matrix!=0);}
    try{impl->skeleton=std::make_unique<animation::Skeleton>(joints);}catch(const std::exception& e){std::printf("[gltf] invalid/unsupported rig: %s\n",e.what());cgltf_free(data);delete impl;return {};}
    impl->localPose.resize(joints.size());impl->localMatrices.resize(joints.size());impl->worldMatrices.resize(joints.size());
    int nj = int(jointNodes.size());
    model.numJoints = nj;
    impl->jointNodes.resize(nj);
    impl->invBind.assign(size_t(nj) * 16, 0.0f);
    for (int j = 0; j < nj; ++j) {
        impl->jointNodes[j] = jointNodes[j];
        std::copy_n(inverseBind[j].data(),16,&impl->invBind[size_t(j)*16]);
    }

    // Bind-pose bounds (for fit/floor placement).
    float mnx=1e9f,mny=1e9f,mnz=1e9f,mxx=-1e9f,mxy=-1e9f,mxz=-1e9f;
    model.impl=impl;std::vector<float> bind(size_t(nj)*16);if(model.composed)gltfPose(model,0,-1,bind.data(),1,0,0,0);
    for (auto v : model.vertices) {
        if(model.composed)gltfSkinVertex(v,bind.data());
        mnx=std::min(mnx,v.pos[0]); mxx=std::max(mxx,v.pos[0]);
        mny=std::min(mny,v.pos[1]); mxy=std::max(mxy,v.pos[1]);
        mnz=std::min(mnz,v.pos[2]); mxz=std::max(mxz,v.pos[2]);
    }
    float h = std::max(mxy-mny, std::max(mxx-mnx, mxz-mnz));
    model.fitScale    = (h > 1e-4f) ? 1.8f / h : 1.0f;
    model.baseOffsetY = mny;

    model.animCount = int(data->animations_count);
    model.humanoid=findHuman(*impl);if(!model.humanoid)impl->human={};
    if (data->animations_count) {
        float dur = 0.0f;
        const cgltf_animation* a = &data->animations[0];
        for (cgltf_size s = 0; s < a->samplers_count; ++s) {
            const cgltf_accessor* in = a->samplers[s].input;
            if (in && in->count) {
                float last=0;cgltf_accessor_read_float(in,in->count-1,&last,1);
                dur=std::max(dur,last);
            }
        }
        model.animDuration = dur;
    }
    // Preserve material boundaries and per-material base-color images.
    model.materials.resize(data->materials_count+1);
    for(cgltf_size i=0;i<data->materials_count;++i){
        const auto&source=data->materials[i];auto&target=model.materials[i];
        target.alphaMask=source.alpha_mode==cgltf_alpha_mode_mask;target.alphaCutoff=source.alpha_cutoff;target.doubleSided=source.double_sided!=0;
        if(!source.has_pbr_metallic_roughness)continue;
        auto&pbr=source.pbr_metallic_roughness;std::copy_n(pbr.base_color_factor,4,target.color);target.metallic=pbr.metallic_factor;target.roughness=pbr.roughness_factor;
        auto tex=pbr.base_color_texture.texture;if(!tex||!tex->image)continue;auto im=tex->image;
        int w=0,h=0,c=0;unsigned char*px=nullptr;
        if(im->buffer_view&&im->buffer_view->buffer&&im->buffer_view->buffer->data){auto start=static_cast<const unsigned char*>(im->buffer_view->buffer->data)+im->buffer_view->offset;px=stbi_load_from_memory(start,int(im->buffer_view->size),&w,&h,&c,4);}
        else if(im->uri&&std::strncmp(im->uri,"data:",5)!=0)px=stbi_load((baseDir+im->uri).c_str(),&w,&h,&c,4);
        if(px){target.width=w;target.height=h;target.rgba.assign(px,px+size_t(w)*h*4);stbi_image_free(px);}
    }
    for(cgltf_size i=0;i<data->animations_count;++i){auto&a=data->animations[i];model.animationNames.push_back(a.name?a.name:std::to_string(i));float duration=0;for(cgltf_size j=0;j<a.samplers_count;++j){auto input=a.samplers[j].input;if(input&&input->count){float t=0;cgltf_accessor_read_float(input,input->count-1,&t,1);duration=std::max(duration,t);}}model.animationDurations.push_back(duration);}
    // Legacy single-atlas compatibility for the old Vulkan viewport.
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

void gltfSkinVertex(GltfVertex& v,const float* joints){
    float p[3]{},n[3]{};
    for(int k=0;k<4;++k)if(v.w[k]>0){const float* m=joints+size_t(v.j[k])*16;
        for(int r=0;r<3;++r){p[r]+=v.w[k]*(m[r]*v.pos[0]+m[4+r]*v.pos[1]+m[8+r]*v.pos[2]+m[12+r]);n[r]+=v.w[k]*(m[r]*v.nrm[0]+m[4+r]*v.nrm[1]+m[8+r]*v.nrm[2]);}}
    float total=v.w[0]+v.w[1]+v.w[2]+v.w[3],size=std::sqrt(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]);
    for(int r=0;r<3;++r){v.pos[r]=p[r]/total;if(size>1e-12f)v.nrm[r]=n[r]/size;}
}

void gltfFree(GltfModel& m) {
    if (m.impl) { GltfImpl* impl = static_cast<GltfImpl*>(m.impl); cgltf_free(impl->data); delete impl; m.impl = nullptr; }
}

namespace {
void normalizeQuat(float* q) {
    float len = std::sqrt(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]);
    if (len > 1e-8f) for (int k=0;k<4;++k) q[k] /= len;
    else { q[0]=q[1]=q[2]=0; q[3]=1; }
}
void slerp(const float* a, const float* b, float t, float* out) {
    float dot = 0; for (int k=0;k<4;++k) dot += a[k]*b[k];
    float sign = dot < 0 ? -1.0f : 1.0f;
    dot = std::clamp(dot*sign, 0.0f, 1.0f);
    float wa=1-t, wb=t;
    if (dot < 0.9995f) {
        float theta=std::acos(dot), denom=std::sin(theta);
        wa=std::sin((1-t)*theta)/denom; wb=std::sin(t*theta)/denom;
    }
    for (int k=0;k<4;++k) out[k]=wa*a[k]+wb*sign*b[k];
    normalizeQuat(out);
}
float duration(const cgltf_animation& anim) {
    float dur = 0;
    for (cgltf_size i=0;i<anim.samplers_count;++i) {
        auto input=anim.samplers[i].input;
        if (!input || !input->count) continue;
        float last=0; cgltf_accessor_read_float(input,input->count-1,&last,1);
        dur=std::max(dur,last);
    }
    return dur;
}
void quatMul(const float* a,const float* b,float* out){
    float r[4]{a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1],a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
               a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3],a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]};
    std::copy_n(r,4,out);
}
void quatTurn(const float* q,const float* v,float* out){
    float inverse[4]{-q[0],-q[1],-q[2],q[3]},p[4]{v[0],v[1],v[2],0};quatMul(q,p,p);quatMul(p,inverse,p);std::copy_n(p,3,out);
}
// Turn a part about model-space axes as it stands in the bind pose; its parents carry it along.
void turnPart(std::vector<GltfImpl::Pose>& pose,const GltfImpl::Part& part,const float* turn){
    if(part.node<0)return;
    float inverse[4]{-part.parent[0],-part.parent[1],-part.parent[2],part.parent[3]},q[4];
    quatMul(turn,part.parent,q);quatMul(inverse,q,q);quatMul(q,pose[size_t(part.node)].q,pose[size_t(part.node)].q);
    normalizeQuat(pose[size_t(part.node)].q);
}
void humanPose(const GltfImpl& impl,int clip,float time,std::vector<GltfImpl::Pose>& pose){
    auto& h=impl.human;
    auto axis=[](int k,float angle,float* q){q[0]=q[1]=q[2]=0;q[k]=std::sin(angle/2);q[3]=std::cos(angle/2);};
    const bool run=clip==gltfRun,moving=run||clip==gltfWalk;
    float phase=time*(run?11.5f:6.8f),stride=!moving?0:run?.8f:.48f,swing=std::sin(phase)*stride,q[4],r[4];
    for(int i=0;i<2;++i){
        float back=i?-swing:swing,lift=i?std::cos(phase):-std::cos(phase); // the leg coming forward bends
        axis(0,h.front*back,q);turnPart(pose,h.thigh[i],q);
        axis(0,h.front*(std::max(0.f,lift)*stride*1.5f+(moving?.06f:0)),q);turnPart(pose,h.shin[i],q);
        axis(2,-h.side[i]*h.lower[i],q);axis(0,-h.front*back*.8f,r);quatMul(r,q,q);turnPart(pose,h.arm[i],q);
        axis(1,-h.side[i]*h.front*(run?1.2f:moving?.35f:.18f),q);turnPart(pose,h.forearm[i],q);
    }
    axis(1,moving?-swing*.18f:0,q);axis(0,h.front*(run?.14f:.012f*std::sin(time*1.8f)),r);quatMul(q,r,q);turnPart(pose,h.spine,q);
    // The body sinks as the legs part, so the feet stay near the ground.
    if(h.hips.node>=0){
        float down[3]{0,-h.leg*(1-std::cos(swing))*.8f,0},inverse[4]{-h.hips.parent[0],-h.hips.parent[1],-h.hips.parent[2],h.hips.parent[3]};
        quatTurn(inverse,down,down);for(int k=0;k<3;++k)pose[size_t(h.hips.node)].t[k]+=down[k];
    }
}
// Limbs by the names Mixamo, VRM, Unreal, Blender and most exporters give them.
bool findHuman(GltfImpl& impl){
    if(impl.matrixNodes)return false;
    auto& data=*impl.data;std::map<std::string,int> nodes;
    for(auto* node:impl.jointNodes){
        std::string name;for(const char* c=node->name?node->name:"";*c;++c)if(std::isalnum((unsigned char)*c)||*c==':')name+=char(std::tolower((unsigned char)*c));
        if(auto colon=name.rfind(':');colon!=std::string::npos)name.erase(0,colon+1);
        for(auto prefix:{"mixamorig","jbipl","jbipr","jbipc","bip01","def"})if(name.rfind(prefix,0)==0){
            auto rest=name.substr(std::strlen(prefix));if(rest.empty())break;
            name=prefix==std::string("jbipl")?"left"+rest:prefix==std::string("jbipr")?"right"+rest:rest;break;}
        nodes.try_emplace(name,int(node-data.nodes));
    }
    auto find=[&](int side,std::initializer_list<const char*> names){
        const char* word=side?"right":"left";const char* letter=side?"r":"l";
        for(std::string name:names)for(auto& full:{word+name,name+word,name+letter,letter+name})if(auto i=nodes.find(full);i!=nodes.end())return i->second;
        return -1;};
    auto middle=[&](std::initializer_list<const char*> names){for(auto name:names)if(auto i=nodes.find(name);i!=nodes.end())return i->second;return -1;};
    struct World{float q[4]{0,0,0,1},t[3]{},s=1;};
    std::function<World(int)> world=[&](int node){
        World w;if(node<0)return w;
        auto* parent=data.nodes[node].parent;w=world(parent?int(parent-data.nodes):-1);
        auto& p=impl.bindPose[size_t(node)];float t[3]{p.t[0]*w.s,p.t[1]*w.s,p.t[2]*w.s};quatTurn(w.q,t,t);for(int k=0;k<3;++k)w.t[k]+=t[k];
        quatMul(w.q,p.q,w.q);normalizeQuat(w.q);w.s*=std::abs(p.s[1]);return w;};
    auto part=[&](int node){GltfImpl::Part out;out.node=node;if(node>=0){auto* parent=data.nodes[node].parent;auto w=world(parent?int(parent-data.nodes):-1);std::copy_n(w.q,4,out.parent);}return out;};
    auto& h=impl.human;float forward=0,length=0;
    for(int i=0;i<2;++i){
        int thigh=find(i,{"upleg","upperleg","thigh"}),shin=find(i,{"leg","lowerleg","calf","shin","knee"}),foot=find(i,{"foot","ankle"}),
            arm=find(i,{"arm","upperarm","uparm"}),forearm=find(i,{"forearm","lowerarm","elbow"}),toe=find(i,{"toebase","toe","toes","ball"});
        if(thigh<0||shin<0||foot<0||arm<0||forearm<0)return false;
        h.thigh[i]=part(thigh);h.shin[i]=part(shin);h.arm[i]=part(arm);h.forearm[i]=part(forearm);
        auto a=world(arm),b=world(forearm),c=world(thigh),d=world(foot);
        h.side[i]=b.t[0]>=a.t[0]?1.f:-1.f;
        h.lower[i]=std::max(0.f,1.24f-std::atan2(a.t[1]-b.t[1],std::abs(b.t[0]-a.t[0])));
        length+=(c.t[1]-d.t[1])/2;if(toe>=0)forward+=world(toe).t[2]-d.t[2];
    }
    if(!(length>0))return false;
    h.front=forward<0?-1.f:1.f;h.spine=part(middle({"spine1","spine","spine01","chest"}));h.hips=part(middle({"hips","pelvis","hip"}));
    if(h.hips.node>=0){auto* parent=data.nodes[h.hips.node].parent;h.leg=length/std::max(1e-6f,world(parent?int(parent-data.nodes):-1).s);}
    return true;
}
void sample(const GltfImpl& impl, int clip, float time,std::vector<GltfImpl::Pose>& pose) {
    pose=impl.bindPose; // Reset every unanimated channel to its bind transform.
    if(clip<=gltfStand&&clip>=gltfRun&&impl.human.thigh[0].node>=0){humanPose(impl,clip,time,pose);return;}
    if (clip<0 || clip>=int(impl.data->animations_count)) return;
    const auto& anim=impl.data->animations[clip];
    float dur=duration(anim);
    float tt=dur>1e-6f ? std::fmod(time,dur) : 0;
    if (tt<0) tt+=dur;
    for (cgltf_size i=0;i<anim.channels_count;++i) {
        const auto& ch=anim.channels[i]; auto sm=ch.sampler;
        if (!ch.target_node || !sm || !sm->input || !sm->output || !sm->input->count) continue;
        if (ch.target_path==cgltf_animation_path_type_weights) continue; // morph targets not supported
        int components=ch.target_path==cgltf_animation_path_type_rotation ? 4 : 3;
        cgltf_size count=sm->input->count;
        bool cubic=sm->interpolation==cgltf_interpolation_type_cubic_spline;
        if (sm->output->count < count*(cubic?3:1)) continue;
        // Upper-bound binary search; STEP at the final key must return that key.
        cgltf_size lo=0,hi=count;
        while (lo<hi) {
            cgltf_size mid=(lo+hi)/2; float key=0;
            cgltf_accessor_read_float(sm->input,mid,&key,1);
            if (key<=tt) lo=mid+1; else hi=mid;
        }
        cgltf_size k=lo ? lo-1 : 0, next=std::min(k+1,count-1);
        float ta=0,tb=0; cgltf_accessor_read_float(sm->input,k,&ta,1);cgltf_accessor_read_float(sm->input,next,&tb,1);
        float u=tb>ta ? std::clamp((tt-ta)/(tb-ta),0.0f,1.0f) : 0;
        float a[4]{},b[4]{},out[4]{};
        cgltf_accessor_read_float(sm->output,cubic?k*3+1:k,a,components);
        cgltf_accessor_read_float(sm->output,cubic?next*3+1:next,b,components);
        if (sm->interpolation==cgltf_interpolation_type_step) std::copy_n(a,components,out);
        else if (cubic) {
            float tangentA[4]{},tangentB[4]{};
            cgltf_accessor_read_float(sm->output,k*3+2,tangentA,components);
            cgltf_accessor_read_float(sm->output,next*3,tangentB,components);
            float u2=u*u,u3=u2*u,dt=tb-ta;
            for (int e=0;e<components;++e)
                out[e]=(2*u3-3*u2+1)*a[e]+(u3-2*u2+u)*dt*tangentA[e]
                      +(-2*u3+3*u2)*b[e]+(u3-u2)*dt*tangentB[e];
        } else if (components==4) slerp(a,b,u,out);
        else for (int e=0;e<components;++e) out[e]=a[e]+(b[e]-a[e])*u;
        if (components==4) normalizeQuat(out);
        size_t node=size_t(ch.target_node-impl.data->nodes);
        if (ch.target_path==cgltf_animation_path_type_translation) std::copy_n(out,3,pose[node].t);
        else if (ch.target_path==cgltf_animation_path_type_scale) std::copy_n(out,3,pose[node].s);
        else if (ch.target_path==cgltf_animation_path_type_rotation) std::copy_n(out,4,pose[node].q);
    }
    return;
}
}
float gltfLegSwing(const GltfModel& m,int clip){
    auto impl=static_cast<GltfImpl*>(m.impl);if(!impl||!m.humanoid||clip<0||clip>=m.animCount)return 0;
    float most=0,length=duration(impl->data->animations[clip]);std::vector<GltfImpl::Pose> first,pose;sample(*impl,clip,0,first);
    for(int i=1;i<24;++i){sample(*impl,clip,length*float(i)/24,pose);for(auto& part:impl->human.thigh){float dot=0;for(int k=0;k<4;++k)dot+=first[size_t(part.node)].q[k]*pose[size_t(part.node)].q[k];most=std::max(most,2*std::acos(std::min(1.f,std::abs(dot))));}}
    return most;
}
static void poseBlend(const GltfModel& m, float sourceTime, int sourceClip,
                   float targetTime, int targetClip, float alpha, float* outJoints,
                   float scale, float ox, float oy, float oz,bool reference) {
    auto impl=static_cast<GltfImpl*>(m.impl);
    if (!impl || !outJoints) return;
    alpha=std::clamp(alpha,0.0f,1.0f);
    sample(*impl,sourceClip,sourceTime,impl->sourcePose);
    if(alpha>0)sample(*impl,targetClip,targetTime,impl->targetPose);
    auto& from=impl->sourcePose;auto& to=alpha>0?impl->targetPose:impl->sourcePose;
    for (cgltf_size i=0;i<impl->data->nodes_count;++i) {
        auto& n=impl->data->nodes[i];
        for (int k=0;k<3;++k) {
            n.translation[k]=from[i].t[k]+(to[i].t[k]-from[i].t[k])*alpha;
            n.scale[k]=from[i].s[k]+(to[i].s[k]-from[i].s[k])*alpha;
        }
        slerp(from[i].q,to[i].q,alpha,n.rotation);
        n.has_translation=n.has_rotation=n.has_scale=1;
        auto& local=impl->localPose[i];std::copy_n(n.translation,3,local.translation.begin());std::copy_n(n.rotation,4,local.rotation.begin());std::copy_n(n.scale,3,local.scale.begin());
        if(impl->matrixNodes)cgltf_node_transform_local(&n,impl->localMatrices[i].data());
    }
    float place[16];mat4Identity(place);place[0]=place[5]=place[10]=scale;
    place[12]=ox;place[13]=oy;place[14]=oz;
    if(!reference){if(impl->matrixNodes)impl->skeleton->evaluateMatrices(impl->localMatrices,impl->worldMatrices);else impl->skeleton->evaluate(impl->localPose,impl->worldMatrices);}
    for (int j=0;j<m.numJoints;++j) {
        float world[16],tmp[16];if(reference)cgltf_node_transform_world(impl->jointNodes[j],world);else std::copy_n(impl->worldMatrices[impl->jointNodes[j]-impl->data->nodes].data(),16,world);
        mat4Mul(world,&impl->invBind[size_t(j)*16],tmp);
        mat4Mul(place,tmp,outJoints+size_t(j)*16);
    }
}
void gltfPoseBlend(const GltfModel& m,float t,int clip,float targetTime,int targetClip,float alpha,float* out,float scale,float x,float y,float z){poseBlend(m,t,clip,targetTime,targetClip,alpha,out,scale,x,y,z,false);}
void gltfPoseReference(const GltfModel& m,float t,int clip,float* out,float scale,float x,float y,float z){poseBlend(m,t,clip,t,clip,0,out,scale,x,y,z,true);}
void gltfPose(const GltfModel& m,float time,int clip,float* outJoints,float scale,float ox,float oy,float oz) {
    gltfPoseBlend(m,time,clip,time,clip,0,outJoints,scale,ox,oy,oz);
}
} // namespace rme
