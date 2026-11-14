#include "rme/live2d/Live2DModel.hpp"
#include "../../third_party/stb/stb_image.h"
#include <CubismFramework.hpp>
#include <CubismModelSettingJson.hpp>
#include <Effect/CubismPose.hpp>
#include <ICubismAllocator.hpp>
#include <Id/CubismIdManager.hpp>
#include <Model/CubismMoc.hpp>
#include <Model/CubismModel.hpp>
#include <Motion/CubismExpressionMotion.hpp>
#include <Motion/CubismExpressionMotionManager.hpp>
#include <Motion/CubismMotion.hpp>
#include <Motion/CubismMotionManager.hpp>
#include <Physics/CubismPhysics.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <malloc.h>
#include <stdexcept>
namespace rme::live2d
{
namespace C = Live2D::Cubism::Framework;
namespace
{
class Allocator : public C::ICubismAllocator
{
  public:
    void *Allocate(C::csmSizeType n) override
    {
        return std::malloc(n);
    }
    void Deallocate(void *p) override
    {
        std::free(p);
    }
    void *AllocateAligned(C::csmSizeType n, C::csmUint32 a) override
    {
        return _aligned_malloc(n, a);
    }
    void DeallocateAligned(void *p) override
    {
        _aligned_free(p);
    }
};
Allocator allocator;
int users = 0;
void acquire()
{
    if (users++ == 0)
    {
        C::CubismFramework::Option o;
        o.LogFunction = [](const char *s) { std::fprintf(stderr, "[Cubism] %s\n", s); };
        o.LoggingLevel = C::CubismFramework::Option::LogLevel_Warning;
        if (!C::CubismFramework::StartUp(&allocator, &o))
            throw std::runtime_error("Cubism startup failed");
        C::CubismFramework::Initialize();
    }
}
void release()
{
    if (--users == 0)
    {
        C::CubismFramework::Dispose();
        C::CubismFramework::CleanUp();
    }
}
std::vector<C::csmByte> read(const std::filesystem::path &path)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
        throw std::runtime_error("missing Live2D resource: " + path.string());
    return {std::istreambuf_iterator<char>(f), {}};
}
} // namespace
struct Model::Impl
{
    C::CubismMoc *moc = nullptr;
    C::CubismModel *model = nullptr;
    C::CubismModelSettingJson *settings = nullptr;
    C::CubismMotionManager *motions = nullptr;
    C::CubismExpressionMotionManager *expressions = nullptr;
    C::CubismPhysics *physics = nullptr;
    C::CubismPose *pose = nullptr;
    std::vector<C::CubismMotion *> motionList;
    std::vector<C::CubismExpressionMotion *> expressionList;
    std::vector<Vertex> vertices;
    std::vector<uint16_t> indices;
    std::vector<Drawable> draws;
    std::vector<std::vector<uint32_t>> masks;
    std::vector<TextureData> textures;
    std::array<float, 4> box{1e10f, 1e10f, -1e10f, -1e10f};
    Impl()
    {
        acquire();
    }
    ~Impl()
    {
        delete motions;
        delete expressions;
        for (auto m : motionList)
            C::ACubismMotion::Delete(m);
        for (auto e : expressionList)
            C::ACubismMotion::Delete(e);
        if (physics)
            C::CubismPhysics::Delete(physics);
        if (pose)
            C::CubismPose::Delete(pose);
        delete settings;
        if (model)
            moc->DeleteModel(model);
        if (moc)
            C::CubismMoc::Delete(moc);
        release();
    }
    void load(const std::string &path)
    {
        auto modelPath = std::filesystem::u8path(path);
        auto dir = modelPath.parent_path();
        auto asset = [&](const char *relative) { return read(dir / std::filesystem::u8path(relative)); };
        auto json = read(modelPath);
        settings = new C::CubismModelSettingJson(json.data(), C::csmSizeInt(json.size()));
        auto data = asset(settings->GetModelFileName());
        moc = C::CubismMoc::Create(data.data(), C::csmSizeInt(data.size()), true);
        if (!moc || !(model = moc->CreateModel()))
            throw std::runtime_error("invalid Live2D moc3");
        if (model->GetOffscreenCount() != 0 || model->IsBlendModeEnabled())
            throw std::runtime_error("Cubism 5.3 extended blend/offscreen groups are not supported yet");
        for (int i = 0; i < settings->GetTextureCount(); ++i)
        {
            auto bytes = asset(settings->GetTextureFileName(i));
            int w = 0, h = 0, c = 0;
            auto px = stbi_load_from_memory(bytes.data(), int(bytes.size()), &w, &h, &c, 4);
            if (!px)
                throw std::runtime_error("cannot decode Live2D texture");
            TextureData t;
            t.width = w;
            t.height = h;
            t.pixels.assign(px, px + size_t(w) * h * 4);
            stbi_image_free(px);
            textures.push_back(std::move(t));
        }
        motions = new C::CubismMotionManager;
        expressions = new C::CubismExpressionMotionManager;
        for (int g = 0; g < settings->GetMotionGroupCount(); ++g)
        {
            auto group = settings->GetMotionGroupName(g);
            for (int i = 0; i < settings->GetMotionCount(group); ++i)
            {
                auto bytes = asset(settings->GetMotionFileName(group, i));
                auto m = C::CubismMotion::Create(bytes.data(), C::csmSizeInt(bytes.size()));
                if (!m)
                    throw std::runtime_error("invalid Live2D motion");
                m->SetLoop(true);
                auto in = settings->GetMotionFadeInTimeValue(group, i),
                     out = settings->GetMotionFadeOutTimeValue(group, i);
                if (in >= 0)
                    m->SetFadeInTime(in);
                if (out >= 0)
                    m->SetFadeOutTime(out);
                motionList.push_back(m);
            }
        }
        for (int i = 0; i < settings->GetExpressionCount(); ++i)
        {
            auto bytes = asset(settings->GetExpressionFileName(i));
            auto e = C::CubismExpressionMotion::Create(bytes.data(), C::csmSizeInt(bytes.size()));
            if (!e)
                throw std::runtime_error("invalid Live2D expression");
            expressionList.push_back(e);
        }
        if (*settings->GetPhysicsFileName())
        {
            auto bytes = asset(settings->GetPhysicsFileName());
            physics = C::CubismPhysics::Create(bytes.data(), C::csmSizeInt(bytes.size()));
            if (!physics)
                throw std::runtime_error("invalid Live2D physics");
        }
        if (*settings->GetPoseFileName())
        {
            auto bytes = asset(settings->GetPoseFileName());
            pose = C::CubismPose::Create(bytes.data(), C::csmSizeInt(bytes.size()));
            if (!pose)
                throw std::runtime_error("invalid Live2D pose");
            pose->UpdateParameters(model, 0);
        }
        model->SaveParameters();
        model->Update();
        for (int i = 0; i < model->GetDrawableCount(); ++i)
        {
            Drawable d;
            d.firstVertex = uint32_t(vertices.size());
            d.vertexCount = model->GetDrawableVertexCount(i);
            d.firstIndex = uint32_t(indices.size());
            d.indexCount = model->GetDrawableVertexIndexCount(i);
            d.texture = model->GetDrawableTextureIndex(i);
            if (d.texture >= textures.size())
                throw std::runtime_error("invalid Live2D texture reference");
            auto tri = model->GetDrawableVertexIndices(i);
            indices.insert(indices.end(), tri, tri + d.indexCount);
            for (uint32_t k = 0; k < d.indexCount; ++k)
                if (tri[k] >= d.vertexCount)
                    throw std::runtime_error("invalid Live2D mesh index");
            vertices.resize(vertices.size() + d.vertexCount);
            int count = model->GetDrawableMaskCounts()[i];
            if (count)
            {
                std::vector<uint32_t> list;
                for (int k = 0; k < count; ++k)
                {
                    auto mask = model->GetDrawableMasks()[i][k];
                    if (mask < 0 || mask >= model->GetDrawableCount())
                        throw std::runtime_error("invalid Live2D mask index");
                    list.push_back(mask);
                }
                auto existing = std::find(masks.begin(), masks.end(), list);
                if (existing == masks.end())
                {
                    d.mask = int(masks.size());
                    masks.push_back(list);
                }
                else
                    d.mask = int(existing - masks.begin());
            }
            auto blend = model->GetDrawableBlendModeType(i);
            d.blend = blend.GetColorBlendType();
            if (d.blend > 2)
                throw std::runtime_error("unsupported Live2D blend mode");
            draws.push_back(d);
        }
        snapshot();
        for (auto &v : vertices)
        {
            box[0] = std::min(box[0], v.x);
            box[1] = std::min(box[1], v.y);
            box[2] = std::max(box[2], v.x);
            box[3] = std::max(box[3], v.y);
        }
        if (!motionList.empty())
            motions->StartMotionPriority(motionList[0], false, 1);
        std::printf("[Live2D] %zu drawables, %zu vertices, %zu mask groups, %zu motions, %zu expressions\n",
                    draws.size(), vertices.size(), masks.size(), motionList.size(), expressionList.size());
    }
    void snapshot()
    {
        for (size_t i = 0; i < draws.size(); ++i)
        {
            auto &d = draws[i];
            d.order = model->GetRenderOrders()[i];
            d.visible = model->GetDrawableDynamicFlagIsVisible(int(i));
            d.opacity = model->GetDrawableOpacity(int(i)) * model->GetModelOpacity();
            d.inverted = model->GetDrawableInvertedMask(int(i));
            d.cull = model->GetDrawableCulling(int(i)) != 0;
            auto mult = model->GetDrawableMultiplyColor(int(i)), screen = model->GetDrawableScreenColor(int(i));
            d.multiply = {mult.X, mult.Y, mult.Z, mult.W};
            d.screen = {screen.X, screen.Y, screen.Z, screen.W};
            auto p = model->GetDrawableVertexPositions(int(i)), uv = model->GetDrawableVertexUvs(int(i));
            for (uint32_t k = 0; k < d.vertexCount; ++k)
                vertices[d.firstVertex + k] = {p[k].X, p[k].Y, uv[k].X, uv[k].Y};
        }
    }
};
Model::Model(const std::string &path) : impl(std::make_unique<Impl>())
{
    impl->load(path);
}
Model::~Model() = default;
void Model::update(float dt, float x, float y, bool physics)
{
    if (!std::isfinite(dt) || dt < 0 || dt > .1f)
        throw std::invalid_argument("invalid Live2D timestep");
    auto &p = *impl;
    p.model->LoadParameters();
    p.motions->UpdateMotion(p.model, dt);
    p.model->SaveParameters();
    p.expressions->UpdateMotion(p.model, dt);
    auto ids = C::CubismFramework::GetIdManager();
    p.model->AddParameterValue(ids->GetId("ParamAngleX"), x * 30);
    p.model->AddParameterValue(ids->GetId("ParamAngleY"), y * 30);
    if (physics && p.physics)
        p.physics->Evaluate(p.model, dt);
    if (p.pose)
        p.pose->UpdateParameters(p.model, dt);
    p.model->Update();
    p.snapshot();
}
void Model::motion(uint32_t n)
{
    auto &p = *impl;
    if (n >= p.motionList.size())
        throw std::out_of_range("motion index");
    p.motions->StartMotionPriority(p.motionList[n], false, 3);
}
void Model::expression(uint32_t n)
{
    auto &p = *impl;
    if (n >= p.expressionList.size())
        throw std::out_of_range("expression index");
    p.expressions->StartMotion(p.expressionList[n], false);
}
uint32_t Model::motionCount() const
{
    return uint32_t(impl->motionList.size());
}
uint32_t Model::expressionCount() const
{
    return uint32_t(impl->expressionList.size());
}
const std::vector<Vertex> &Model::vertices() const
{
    return impl->vertices;
}
const std::vector<uint16_t> &Model::indices() const
{
    return impl->indices;
}
const std::vector<Drawable> &Model::drawables() const
{
    return impl->draws;
}
const std::vector<std::vector<uint32_t>> &Model::masks() const
{
    return impl->masks;
}
const std::vector<TextureData> &Model::textures() const
{
    return impl->textures;
}
std::array<float, 4> Model::bounds() const
{
    return impl->box;
}
std::vector<float> Model::parameters() const
{
    std::vector<float> values;
    for (int i = 0; i < impl->model->GetParameterCount(); ++i)
        values.push_back(impl->model->GetParameterValue(i));
    return values;
}
} // namespace rme::live2d
