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
    std::vector<uint32_t> indices;
    std::vector<Material> materials;
    std::vector<Surface> surfaces;
    std::map<uint32_t, float> overrides;
    Statistics stats;
    float seconds = 0, length = 0, scale = 1, yaw = 0;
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
    p.evaluate(0, false, true);
    std::printf("[MMD] %u vertices, %u triangles, %zu materials, %u bones, %u IK, %u morphs, %u bodies, %u joints\n",
                p.stats.vertices, p.stats.triangles, p.materials.size(), p.stats.bones, p.stats.ikSolvers,
                p.stats.morphs, p.stats.rigidBodies, p.stats.joints);
}
Model::~Model() = default;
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
}
void Model::reset()
{
    impl->seconds = 0;
    impl->model->InitializeAnimation();
    impl->evaluate(0, false, true);
    impl->model->ResetPhysics();
}
void Model::advance(float dt, bool physics, bool ik)
{
    if (!std::isfinite(dt) || dt < 0 || dt > .1f)
        throw std::invalid_argument("invalid MMD timestep");
    auto &p = *impl;
    p.seconds += dt;
    if (p.length > 0 && p.seconds > p.length)
    {
        p.seconds = std::fmod(p.seconds, p.length);
        p.model->InitializeAnimation();
        p.model->ResetPhysics();
    }
    p.evaluate(dt, physics, ik);
}
void Model::setMorph(uint32_t index, float value)
{
    if (index >= impl->stats.morphs || !std::isfinite(value))
        throw std::invalid_argument("invalid MMD morph");
    impl->overrides[index] = value;
}
void Model::clearMorphs()
{
    impl->overrides.clear();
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
    impl->scale = height / (maxY - impl->bottom);
    impl->yaw = yaw;
    impl->snapshot();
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
    std::vector<std::string> n;
    for (uint32_t i = 0; i < impl->stats.bones; ++i)
        n.push_back(impl->model->GetNodeManager()->GetMMDNode(i)->GetName());
    return n;
}
std::vector<std::string> Model::morphNames() const
{
    std::vector<std::string> n;
    for (uint32_t i = 0; i < impl->stats.morphs; ++i)
        n.push_back(impl->model->GetMorphManager()->GetMorph(i)->GetName());
    return n;
}
std::vector<Vec3> Model::bonePositions() const
{
    std::vector<Vec3> n;
    for (uint32_t i = 0; i < impl->stats.bones; ++i)
    {
        auto v = impl->model->GetNodeManager()->GetMMDNode(i)->GetGlobalTransform()[3];
        n.push_back({v.x, v.y, v.z});
    }
    return n;
}
std::vector<float> Model::morphWeights() const
{
    std::vector<float> n;
    for (uint32_t i = 0; i < impl->stats.morphs; ++i)
        n.push_back(impl->model->GetMorphManager()->GetMorph(i)->GetWeight());
    return n;
}
} // namespace rme::mmd
