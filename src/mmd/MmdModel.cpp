#include "rme/mmd/MmdModel.hpp"
#include <Saba/Model/MMD/MMDPhysics.h>
#include <Saba/Model/MMD/PMDModel.h>
#include <Saba/Model/MMD/PMXModel.h>
#include <Saba/Model/MMD/VMDAnimation.h>
#include <Saba/Model/MMD/VPDFile.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>
namespace rme::mmd
{
namespace
{
std::string utf8(const std::filesystem::path &p)
{
    auto s = p.u8string();
    return {reinterpret_cast<const char *>(s.data()), s.size()};
}
std::string lower(std::string s)
{
    for (auto &c : s)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string checked(const std::string &input)
{
    auto p = std::filesystem::absolute(std::filesystem::u8path(input)).lexically_normal();
    if (!std::filesystem::is_regular_file(p))
        throw std::runtime_error("missing MMD asset: " + input);
    auto size = std::filesystem::file_size(p);
    if (size < 24 || size > 512ull * 1024 * 1024)
        throw std::runtime_error("invalid MMD asset size: " + input);
    return utf8(p);
}
std::array<float, 4> vec(const glm::vec4 &v)
{
    return {v.x, v.y, v.z, v.w};
}
} // namespace
struct Model::Impl
{
    std::shared_ptr<saba::MMDModel> model;
    std::unique_ptr<saba::VMDAnimation> motion;
    std::vector<Vertex> vertices;
    std::unique_ptr<physics::tmamts::ElasticSurface> elastic;
    std::vector<uint32_t> elasticObstacleIds;
    physics::tmamts::ElasticConfig elasticConfig;
    int elasticMaterial=-1;
    std::vector<uint32_t> indices;
    std::vector<Material> materials;
    std::vector<Surface> surfaces;
    std::map<uint32_t, float> overrides;
    std::map<uint32_t, std::array<float, 4>> boneRotations;
    std::vector<std::string> boneNames, morphNames;
    std::map<std::string, int> boneLookup, morphLookup;
    std::vector<std::array<float, 16>> worldBones;
    std::vector<float> weights;
    Statistics stats;
    float seconds = 0, length = 0, scale = 1, yaw = 0,placementBaseScale=1;
    Vec3 origin{}, center{};
    float bottom = 0;
    void snapshot()
    {
        auto p = model->GetUpdatePositions(), n = model->GetUpdateNormals();
        auto uv = model->GetUpdateUVs();
        float cy = std::cos(yaw), sy = std::sin(yaw);
        vertices.resize(model->GetVertexCount());
        for (size_t i = 0; i < vertices.size(); ++i)
        {
            if (!std::isfinite(p[i].x) || !std::isfinite(p[i].y) || !std::isfinite(p[i].z))
                throw std::runtime_error("non-finite MMD animated vertex");
            float x = (p[i].x - center.x) * scale, z = (p[i].z - center.z) * scale;
            auto &v = vertices[i];
            v.position = {origin.x + cy * x + sy * z, origin.y + (p[i].y - bottom) * scale, origin.z - sy * x + cy * z};
            v.normal = {-(cy * n[i].x + sy * n[i].z), -n[i].y, -(-sy * n[i].x + cy * n[i].z)};
            v.uv = {uv[i].x, 1 - uv[i].y};
            v.color = {1, 1, 1, 1};
        }
        worldBones.resize(stats.bones);
        weights.resize(stats.morphs);
        float c = std::cos(yaw), sn = std::sin(yaw), k = scale;
        float packed[16] = {c * k,
                            0,
                            -sn * k,
                            0,
                            0,
                            k,
                            0,
                            0,
                            sn * k,
                            0,
                            c * k,
                            0,
                            origin.x - k * (c * center.x + sn * center.z),
                            origin.y - k * bottom,
                            origin.z - k * (-sn * center.x + c * center.z),
                            1};
        glm::mat4 placement;
        std::memcpy(&placement[0][0], packed, 64);
        for (uint32_t i = 0; i < stats.bones; ++i)
        {
            auto m = placement * model->GetNodeManager()->GetMMDNode(i)->GetGlobalTransform();
            std::memcpy(worldBones[i].data(), &m[0][0], 64);
        }
        for (uint32_t i = 0; i < stats.morphs; ++i)
            weights[i] = model->GetMorphManager()->GetMorph(i)->GetWeight();
        materials.clear();
        for (size_t i = 0; i < model->GetMaterialCount(); ++i)
        {
            auto &s = model->GetMaterials()[i];
            Material m;
            m.texture = s.m_texture;
            m.toon = s.m_toonTexture;
            m.sphere = s.m_spTexture;
            m.diffuse = {s.m_diffuse.x, s.m_diffuse.y, s.m_diffuse.z, s.m_alpha};
            m.specular = {s.m_specular.x, s.m_specular.y, s.m_specular.z, s.m_specularPower};
            m.ambient = {s.m_ambient.x, s.m_ambient.y, s.m_ambient.z, 0};
            m.textureMul = vec(s.m_textureMulFactor);
            m.textureAdd = vec(s.m_textureAddFactor);
            m.sphereMul = vec(s.m_spTextureMulFactor);
            m.sphereAdd = vec(s.m_spTextureAddFactor);
            m.toonMul = vec(s.m_toonTextureMulFactor);
            m.toonAdd = vec(s.m_toonTextureAddFactor);
            m.edge = vec(s.m_edgeColor);
            m.edgeSize = s.m_edgeSize;
            m.outline = s.m_edgeFlag != 0;
            m.doubleSided = s.m_bothFace;
            m.sphereMode = uint32_t(s.m_spTextureMode);
            materials.push_back(m);
        }
    }
    void evaluate(float dt, bool physics, bool ik)
    {
        model->BeginAnimation();
        model->LoadBaseAnimation();
        if (motion)
            motion->Evaluate(seconds * 30);
        for (auto [index, w] : overrides)
            model->GetMorphManager()->GetMorph(index)->SetWeight(w);
        if (!ik)
            for (size_t i = 0; i < model->GetIKManager()->GetIKSolverCount(); ++i)
                model->GetIKManager()->GetMMDIKSolver(i)->Enable(false);
        model->UpdateMorphAnimation();
        for (auto &[index, q] : boneRotations)
        {
            auto bone = model->GetNodeManager()->GetMMDNode(index);
            bone->SetAnimationRotate(bone->GetAnimationRotate() * glm::quat(q[3], q[0], q[1], q[2]));
        }
        model->UpdateNodeAnimation(false);
        if (physics)
            model->UpdatePhysicsAnimation(dt);
        model->UpdateNodeAnimation(true);
        model->EndAnimation();
        model->Update();
        snapshot();
    }
};
Model::Model(const std::string &path, const std::string &toon) : impl(std::make_unique<Impl>())
{
    auto name = checked(path);
    auto ext = lower(std::filesystem::u8path(name).extension().string());
    bool loaded = false;
    if (ext == ".pmx")
    {
        std::ifstream f(std::filesystem::u8path(name), std::ios::binary);
        unsigned char header[17]{};
        f.read(reinterpret_cast<char *>(header), 17);
        float version;
        std::memcpy(&version, header + 4, 4);
        if (!f || std::memcmp(header, "PMX ", 4) ||
            !(std::abs(version - 2.f) < .001 || std::abs(version - 2.1f) < .001) || header[8] < 8 || header[9] > 1 ||
            header[10] > 4)
            throw std::runtime_error("invalid PMX header");
        for (int i = 11; i < 17; ++i)
            if (header[i] != 1 && header[i] != 2 && header[i] != 4)
                throw std::runtime_error("invalid PMX index size");
        auto m = std::make_shared<saba::PMXModel>();
        m->SetParallelUpdateHint(1);
        loaded = m->Load(name, toon);
        impl->model = m;
    }
    else if (ext == ".pmd")
    {
        std::ifstream f(std::filesystem::u8path(name), std::ios::binary);
        char magic[3]{};
        f.read(magic, 3);
        if (std::memcmp(magic, "Pmd", 3))
            throw std::runtime_error("invalid PMD header");
        auto m = std::make_shared<saba::PMDModel>();
        m->SetParallelUpdateHint(1);
        loaded = m->Load(name, toon);
        impl->model = m;
    }
    else
        throw std::invalid_argument("MMD model must be PMX or PMD");
    auto &p = *impl;
    if (!loaded || !p.model->GetVertexCount() || !p.model->GetIndexCount())
        throw std::runtime_error("MMD model load failed: " + path);
    p.model->InitializeAnimation();
    auto n = p.model->GetIndexElementSize();
    if (n != 1 && n != 2 && n != 4)
        throw std::runtime_error("unsupported MMD index size");
    auto data = static_cast<const unsigned char *>(p.model->GetIndices());
    for (size_t i = 0; i < p.model->GetIndexCount(); ++i)
    {
        uint32_t index = 0;
        std::memcpy(&index, data + i * n, n);
        if (index >= p.model->GetVertexCount())
            throw std::runtime_error("MMD index exceeds vertex count");
        p.indices.push_back(index);
    }
    if (p.indices.size() % 3)
        throw std::runtime_error("MMD mesh has incomplete triangles");
    for (size_t i = 0; i < p.model->GetSubMeshCount(); ++i)
    {
        auto s = p.model->GetSubMeshes()[i];
        if (s.m_beginIndex < 0 || s.m_vertexCount < 0 || s.m_materialID < 0 ||
            size_t(s.m_materialID) >= p.model->GetMaterialCount() ||
            uint64_t(s.m_beginIndex) + s.m_vertexCount > p.indices.size())
            throw std::runtime_error("invalid MMD material surface");
        p.surfaces.push_back({uint32_t(s.m_beginIndex), uint32_t(s.m_vertexCount), uint32_t(s.m_materialID)});
    }
    p.stats.vertices = uint32_t(p.model->GetVertexCount());
    p.stats.triangles = uint32_t(p.indices.size() / 3);
    p.stats.bones = uint32_t(p.model->GetNodeManager()->GetNodeCount());
    p.stats.ikSolvers = uint32_t(p.model->GetIKManager()->GetIKSolverCount());
    p.stats.morphs = uint32_t(p.model->GetMorphManager()->GetMorphCount());
    p.stats.rigidBodies = uint32_t(p.model->GetPhysicsManager()->GetRigidBodys()->size());
    p.stats.joints = uint32_t(p.model->GetPhysicsManager()->GetJoints()->size());
    for (uint32_t i = 0; i < p.stats.bones; ++i)
    {
        auto name = p.model->GetNodeManager()->GetMMDNode(i)->GetName();
        p.boneNames.push_back(name);
        p.boneLookup.emplace(name, int(i));
    }
    for (uint32_t i = 0; i < p.stats.morphs; ++i)
    {
        auto name = p.model->GetMorphManager()->GetMorph(i)->GetName();
        p.morphNames.push_back(name);
        p.morphLookup.emplace(name, int(i));
    }
    auto pos = p.model->GetPositions();
    Vec3 mn{1e10f, 1e10f, 1e10f}, mx{-1e10f, -1e10f, -1e10f};
    for (size_t i = 0; i < p.stats.vertices; ++i)
    {
        mn.x = std::min(mn.x, pos[i].x);
        mn.y = std::min(mn.y, pos[i].y);
        mn.z = std::min(mn.z, pos[i].z);
        mx.x = std::max(mx.x, pos[i].x);
        mx.y = std::max(mx.y, pos[i].y);
        mx.z = std::max(mx.z, pos[i].z);
    }
    p.center = (mn + mx) * .5f;
    p.bottom = mn.y;
    if (mx.y <= mn.y)
        throw std::runtime_error("MMD model has zero height");
    p.scale = 1.8f / (mx.y - mn.y);
    p.placementBaseScale=p.scale;
    p.evaluate(0, false, true);
    std::printf("[MMD] %u vertices, %u triangles, %zu materials, %u bones, %u IK, %u morphs, %u bodies, %u joints\n",
                p.stats.vertices, p.stats.triangles, p.materials.size(), p.stats.bones, p.stats.ikSolvers,
                p.stats.morphs, p.stats.rigidBodies, p.stats.joints);
}
Model::~Model() = default;
void Model::enableElastic(const physics::tmamts::ElasticConfig &cfg, int material) {
    auto &p=*impl;
    if(material < -1 || material >= int(p.materials.size())) throw std::invalid_argument("invalid elastic material index");
    std::vector<uint32_t> faces,obstacle;
    std::vector<float> mobility(p.vertices.size(),0);
    if(material<0) faces=p.indices;
    else for(auto &s:p.surfaces) {
        auto &out=int(s.material)==material?faces:obstacle;
        out.insert(out.end(),p.indices.begin()+s.firstIndex,p.indices.begin()+s.firstIndex+s.indexCount);
    }
    if(faces.empty()) throw std::invalid_argument("elastic material has no triangles");
    for(auto i:faces)mobility[i]=1;
    // A vertex shared with an unselected material is a prescribed seam, not a free tear.
    for(auto i:obstacle)mobility[i]=0;
    if(std::none_of(mobility.begin(),mobility.end(),[](float x){return x>0;}))throw std::invalid_argument("elastic material has no free vertices");
    auto shell=std::make_unique<physics::tmamts::ElasticSurface>(p.vertices,faces,cfg);
    shell->setMobility(mobility);
    if(!obstacle.empty())shell->setObstacle(p.vertices,obstacle,true);
    p.elastic=std::move(shell);p.elasticObstacleIds=std::move(obstacle);p.elasticConfig=cfg;p.elasticMaterial=material;
    const auto &stats=p.elastic->statistics();
    std::printf("[elastic] material=%d membrane=%zu hinges=%zu free_boundary_edges=%zu skipped=%zu\n",material,stats.membraneFaces,stats.hinges,stats.boundaryEdges,stats.skippedFaces);
}
void Model::disableElastic() {impl->elastic.reset();impl->elasticObstacleIds.clear();impl->snapshot();}
const physics::tmamts::ElasticStats *Model::elasticStatistics()const {return impl->elastic?&impl->elastic->statistics():nullptr;}

void Model::loadMotion(const std::string &path)
{
    auto filename = checked(path);
    saba::VMDFile file;
    if (!saba::ReadVMDFile(&file, filename.c_str()))
        throw std::runtime_error("invalid VMD file");
    if (file.m_motions.empty() && file.m_morphs.empty())
        throw std::runtime_error("VMD contains no bone/morph animation");
    auto motion = std::make_unique<saba::VMDAnimation>();
    if (!motion->Create(impl->model) || !motion->Add(file))
        throw std::runtime_error("VMD animation creation failed");
    impl->motion = std::move(motion);
    impl->length = impl->motion->GetMaxKeyTime() / 30.f;
    impl->stats.boneKeys = uint32_t(file.m_motions.size());
    impl->stats.morphKeys = uint32_t(file.m_morphs.size());
    reset();
    std::printf("[MMD] VMD: %u bone keys, %u morph keys, %.3f seconds\n", impl->stats.boneKeys, impl->stats.morphKeys,
                impl->length);
}
void Model::loadPose(const std::string &path)
{
    auto name = checked(path);
    saba::VPDFile pose;
    if (!saba::ReadVPDFile(&pose, name.c_str()))
        throw std::runtime_error("invalid VPD pose");
    impl->model->LoadPose(pose, 1);
    impl->model->SaveBaseAnimation();
    impl->model->Update();
    impl->snapshot();
    if(impl->elastic) impl->elastic->reset(impl->vertices);
}
void Model::reset()
{
    impl->seconds = 0;
    impl->model->InitializeAnimation();
    impl->evaluate(0, false, true);
    impl->model->ResetPhysics();
    if(impl->elastic) impl->elastic->reset(impl->vertices);
}
void Model::seek(float seconds)
{
    if(!std::isfinite(seconds)||seconds<0||seconds>3600)throw std::invalid_argument("invalid animation time");
    impl->model->InitializeAnimation();impl->seconds=seconds;impl->model->ResetPhysics();
    impl->evaluate(0,false,true);if(impl->elastic)impl->elastic->reset(impl->vertices);
}
void Model::advance(float dt, bool physics, bool ik)
{
    if (!std::isfinite(dt) || dt < 0 || dt > .1f)
        throw std::invalid_argument("invalid MMD timestep");
    auto &p = *impl;
    bool looped=false;
    p.seconds += dt;
    if (p.length > 0 && p.seconds > p.length)
    {
        looped=true;
        p.seconds = std::fmod(p.seconds, p.length);
        p.model->InitializeAnimation();
        p.model->ResetPhysics();
    }
    p.evaluate(dt, physics, ik);
    if(p.elastic && looped) p.elastic->reset(p.vertices);
    if(p.elastic && dt>0 && !looped) {
        if(!p.elasticObstacleIds.empty())p.elastic->setObstacle(p.vertices,p.elasticObstacleIds,true);
        p.elastic->step(dt,p.vertices);
        p.vertices=p.elastic->vertices();
    }
}
void Model::setMorph(uint32_t index, float value)
{
    if (index >= impl->stats.morphs || !std::isfinite(value))
        throw std::invalid_argument("invalid MMD morph");
    impl->overrides[index] = value;
}
void Model::clearMorph(uint32_t i)
{
    impl->overrides.erase(i);
}
std::optional<float> Model::morphOverride(uint32_t i) const
{
    auto it = impl->overrides.find(i);
    return it == impl->overrides.end() ? std::nullopt : std::optional<float>(it->second);
}
void Model::clearBoneRotation(uint32_t i)
{
    impl->boneRotations.erase(i);
}
std::optional<std::array<float, 4>> Model::boneRotationOverride(uint32_t i) const
{
    auto it = impl->boneRotations.find(i);
    return it == impl->boneRotations.end() ? std::nullopt : std::optional<std::array<float, 4>>(it->second);
}
void Model::clearMorphs()
{
    impl->overrides.clear();
}
void Model::transformPlacement(Vec3 origin,float relativeScale,float yaw){
    if(!std::isfinite(origin.x)||!std::isfinite(origin.y)||!std::isfinite(origin.z)||!std::isfinite(relativeScale)||relativeScale<=0||!std::isfinite(yaw))throw std::invalid_argument("invalid placement");
    bool scaled=impl->scale!=impl->placementBaseScale*relativeScale;impl->origin=origin;impl->scale=impl->placementBaseScale*relativeScale;impl->yaw=yaw;impl->snapshot();if(impl->elastic){if(scaled)enableElastic(impl->elasticConfig,impl->elasticMaterial);else impl->elastic->reset(impl->vertices);}
}
void Model::place(Vec3 origin, float height, float yaw)
{
    if (!std::isfinite(height) || height <= 0 || !std::isfinite(yaw))
        throw std::invalid_argument("invalid MMD placement");
    auto p = impl->model->GetPositions();
    float maxY = impl->bottom;
    for (size_t i = 0; i < impl->stats.vertices; ++i)
        maxY = std::max(maxY, p[i].y);
    impl->origin = origin;
    impl->scale = height / (maxY - impl->bottom);impl->placementBaseScale=impl->scale;
    impl->yaw = yaw;
    impl->snapshot();
    // Placement changes lengths; rebuild the reference in the new world scale.
    if(impl->elastic) enableElastic(impl->elasticConfig,impl->elasticMaterial);
}
const std::vector<Vertex> &Model::vertices() const
{
    return impl->vertices;
}
const std::vector<uint32_t> &Model::indices() const
{
    return impl->indices;
}
const std::vector<Material> &Model::materials() const
{
    return impl->materials;
}
const std::vector<Surface> &Model::surfaces() const
{
    return impl->surfaces;
}
Statistics Model::statistics() const
{
    return impl->stats;
}
float Model::duration() const
{
    return impl->length;
}
float Model::time() const
{
    return impl->seconds;
}
std::vector<std::string> Model::boneNames() const
{
    return impl->boneNames;
}
std::vector<std::string> Model::morphNames() const
{
    return impl->morphNames;
}
std::vector<Vec3> Model::bonePositions() const
{
    std::vector<Vec3> result;
    for (uint32_t i = 0; i < impl->stats.bones; ++i)
    {
        auto p = impl->model->GetNodeManager()->GetMMDNode(i)->GetGlobalTransform()[3];
        result.push_back({p.x, p.y, p.z});
    }
    return result;
}
std::vector<float> Model::morphWeights() const
{
    return impl->weights;
}
int Model::findBone(const std::string &name) const
{
    auto it = impl->boneLookup.find(name);
    return it == impl->boneLookup.end() ? -1 : it->second;
}
int Model::findMorph(const std::string &name) const
{
    auto it = impl->morphLookup.find(name);
    return it == impl->morphLookup.end() ? -1 : it->second;
}
const std::array<float, 16> &Model::boneTransform(uint32_t i) const
{
    return impl->worldBones.at(i);
}
float Model::morphWeight(uint32_t i) const
{
    return impl->weights.at(i);
}
void Model::setBoneRotation(uint32_t i, const std::array<float, 4> &q)
{
    if (i >= impl->stats.bones)
        throw std::out_of_range("bone index");
    double n = 0;
    for (float v : q)
    {
        if (!std::isfinite(v))
            throw std::invalid_argument("nonfinite bone quaternion");
        n += double(v) * v;
    }
    if (n < 1e-12f)
        throw std::invalid_argument("zero bone quaternion");
    auto unit = q;
    for (auto &v : unit)
        v = float(v / std::sqrt(n));
    impl->boneRotations[i] = unit;
}
void Model::clearBoneRotations()
{
    impl->boneRotations.clear();
}
std::array<float, 16> Model::worldTransform() const
{
    float c = std::cos(impl->yaw), s = std::sin(impl->yaw), k = impl->scale;
    return {c * k,
            0,
            -s * k,
            0,
            0,
            k,
            0,
            0,
            s * k,
            0,
            c * k,
            0,
            impl->origin.x - k * (c * impl->center.x + s * impl->center.z),
            impl->origin.y - k * impl->bottom,
            impl->origin.z - k * (-s * impl->center.x + c * impl->center.z),
            1};
}
std::vector<std::array<float, 16>> Model::boneTransforms() const
{
    return impl->worldBones;
}
} // namespace rme::mmd
