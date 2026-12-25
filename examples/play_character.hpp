#pragma once
#include "rme/editor/EditorAssets.hpp"
#include "rme/editor/EditorProject.hpp"
#include "rme/render/SkinnedRenderer.hpp"
#ifdef RME_HAS_MMD
#include "rme/mmd/MmdRenderer.hpp"
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
// The playable figure. glTF/GLB/VRM use GPU skinning and their own clips, PMX/PMD use the
// MMD renderer with a procedural gait, and every other model is shown as one rigid piece.
class PlayCharacter
{
    std::unique_ptr<rme::SkinnedRenderer> skin;
#ifdef RME_HAS_MMD
    std::unique_ptr<rme::mmd::Model> actor;
    std::unique_ptr<rme::mmd::Renderer> actorRenderer;
    struct Limbs
    {
        int legL = -1, legR = -1, kneeL = -1, kneeR = -1, armL = -1, armR = -1, body = -1;
    } limbs;
    float lowerL = 0, lowerR = 0;
#endif
    rme::Locomotion motion;
    rme::Vec3 position{};
    float yaw = 0, pending = 0, phase = 0, stride = 0, breath = 0;

    static std::string extension(const std::string &path)
    {
        auto e = rme::editor::utf8(std::filesystem::u8path(path).extension());
        for (char &c : e)
            c = char(std::tolower((unsigned char)c));
        return e;
    }
    // Any static model becomes a one-joint mesh about 1.8 m tall, standing on its origin.
    static rme::GltfModel rigid(const std::string &path)
    {
        auto asset = rme::editor::loadModel(path);
        rme::GltfModel out;
        float low = INFINITY, high = -INFINITY;
        for (auto &v : asset.model.mesh.vertices)
        {
            low = std::min(low, v.position.y);
            high = std::max(high, v.position.y);
            rme::GltfVertex g{};
            g.pos[0] = v.position.x, g.pos[1] = v.position.y, g.pos[2] = v.position.z;
            // Engine meshes store inward normals, skinned ones outward.
            g.nrm[0] = -v.normal.x, g.nrm[1] = -v.normal.y, g.nrm[2] = -v.normal.z;
            g.uv[0] = v.uv.x, g.uv[1] = v.uv.y;
            g.w[0] = 1;
            out.vertices.push_back(g);
        }
        for (auto &t : asset.model.mesh.triangles)
            out.indices.insert(out.indices.end(), {t.a, t.b, t.c});
        auto lower = [](std::string s) {
            for (char &c : s)
                c = char(std::tolower((unsigned char)c));
            return s;
        };
        auto surfaces = asset.model.surfaces;
        if (surfaces.empty())
            surfaces.push_back({0, uint32_t(out.indices.size()), ""});
        for (auto &s : surfaces)
        {
            rme::GltfMaterial m;
            m.metallic = asset.metallic;
            m.roughness = asset.roughness;
            m.color[0] = m.color[1] = m.color[2] = s.texture.empty() ? .75f : 1.f;
            for (auto &image : asset.images)
                if (!s.texture.empty() && !image.rgba.empty() && lower(image.name) == lower(s.texture))
                {
                    m.rgba = image.rgba;
                    // GIMI diffuse alpha is a material mask, not coverage.
                    if (extension(path) == ".ini")
                        for (size_t k = 3; k < m.rgba.size(); k += 4)
                            m.rgba[k] = 255;
                    m.width = image.width;
                    m.height = image.height;
                }
            out.primitives.push_back({s.firstIndex, s.indexCount, uint32_t(out.materials.size())});
            out.materials.push_back(std::move(m));
        }
        out.numJoints = 1;
        // Split vertices and open shells tear inverted hulls into stray lines.
        out.outline = false;
        out.fitScale = high > low ? 1.8f / (high - low) : 1;
        out.baseOffsetY = low;
        return out;
    }
    static int findClip(const rme::GltfModel &m, std::initializer_list<const char *> words, int fallback)
    {
        for (auto word : words)
            for (size_t i = 0; i < m.animationNames.size(); ++i)
            {
                auto name = m.animationNames[i];
                for (char &c : name)
                    c = char(std::tolower((unsigned char)c));
                if (name.find(word) != std::string::npos)
                    return int(i);
            }
        return std::clamp(fallback, 0, std::max(0, m.animCount - 1));
    }

  public:
    // Clips named idle / walk / run when the model has them, otherwise the nearest valid ones.
    static rme::LocomotionClips suggestClips(const std::string &path)
    {
        auto e = extension(path);
        if (e != ".glb" && e != ".gltf" && e != ".vrm")
            return {};
        auto m = rme::loadGltf(path);
        if (!m.valid())
            throw std::runtime_error("无法读取人物模型");
        rme::LocomotionClips clips;
        if (m.animCount)
        {
            clips.idle = findClip(m, {"idle", "stand", "survey"}, 0);
            clips.walk = findClip(m, {"walk"}, 1);
            clips.run = findClip(m, {"run", "sprint", "jog"}, 2);
            // A humanoid that only has gait clips stands procedurally; numbers past the last clip mean
            // the renderer chooses. A lone clip is left to it entirely.
            if (m.humanoid && m.animCount == 1)
                clips = {};
            else if (m.humanoid && (clips.idle == clips.walk || clips.idle == clips.run))
                clips.idle = m.animCount;
        }
        rme::gltfFree(m);
        return clips;
    }
    PlayCharacter(rme::rhi::RenderDevice &d, const std::string &path, const std::string &shaders,
                  rme::LocomotionClips clips)
        : motion(clips)
    {
        auto e = extension(path);
        if (e == ".pmx" || e == ".pmd")
        {
#ifdef RME_HAS_MMD
            actor = std::make_unique<rme::mmd::Model>(path);
            actor->place({}, 1.8f);
            actorRenderer = std::make_unique<rme::mmd::Renderer>(d, *actor, shaders, rme::rhi::Format::RGBA16Float);
            auto bone = [&](const char *name) { return actor->findBone(name); };
            limbs = {bone("左足"), bone("右足"), bone("左ひざ"), bone("右ひざ"), bone("左腕"), bone("右腕"), bone("上半身")};
            // MMD models rest with raised arms; measure how far to bring each one down.
            auto joints = actor->bonePositions();
            auto lower = [&](int shoulder, const char *elbowName) {
                int elbow = bone(elbowName);
                if (shoulder < 0 || elbow < 0)
                    return 0.f;
                auto arm = joints[size_t(elbow)] - joints[size_t(shoulder)];
                float hang = std::atan2(-arm.y, std::abs(arm.x)), target = 1.36f;
                return (arm.x > 0 ? -1.f : 1.f) * std::max(0.f, target - hang);
            };
            lowerL = lower(limbs.armL, "左ひじ");
            lowerR = lower(limbs.armR, "右ひじ");
            return;
#else
            throw std::runtime_error("此构建未启用 MMD，无法使用 PMX/PMD 人物");
#endif
        }
        if (e == ".glb" || e == ".gltf" || e == ".vrm")
            skin = std::make_unique<rme::SkinnedRenderer>(d, path, shaders, clips);
        else
            skin = std::make_unique<rme::SkinnedRenderer>(d, rigid(path), shaders);
    }
    void setLodEnabled(bool enabled)
    {
        if (skin)
            skin->setLodEnabled(enabled);
    }
    void reset(rme::Vec3 p, float y)
    {
        position = p;
        yaw = y;
        pending = phase = stride = 0;
        motion = rme::Locomotion();
        if (skin)
            skin->reset(p, y);
    }
    void update(rme::Vec3 p, float y, float speed, float dt)
    {
        position = p;
        yaw = y;
        if (skin)
            return skin->update(p, y, speed, dt);
        motion.update(speed, dt);
        pending += dt;
        breath += dt;
        // Step length grows with speed, so feet roughly keep pace with the ground.
        phase += dt * (speed > .05f ? 3.2f + speed * 1.7f : 0);
        float target = speed > .05f ? std::clamp(.28f + speed * .11f, 0.f, .85f) : 0;
        stride += (target - stride) * std::min(1.f, dt * 9);
    }
    void prepare(rme::rhi::GraphicsCommandList &c, const rme::rs::Lighting &lighting, rme::rhi::Texture sun,
                 rme::rhi::Buffer sunData)
    {
        if (skin)
            return skin->prepare(c, lighting, sun, sunData);
#ifdef RME_HAS_MMD
        pose();
        actorRenderer->setLighting(lighting);
        actorRenderer->setSunShadow(sun, sunData);
        actorRenderer->prepare(c);
#endif
    }
    void drawShadow(rme::rhi::GraphicsCommandList &c, const float *vp)
    {
        if (skin)
            return skin->drawShadow(c, vp);
#ifdef RME_HAS_MMD
        actorRenderer->drawShadow(c, vp);
#endif
    }
    void draw(rme::rhi::GraphicsCommandList &c, const float *vp, rme::Vec3 eye, float pixels)
    {
        if (skin)
            skin->draw(c, vp, eye, pixels);
    }
    // PMX/PMD draw with their own material passes after the opaque scene.
    void addPasses(rme::FrameGraph &graph, rme::FrameGraph::Resource color, rme::rhi::Texture colorTexture,
                   rme::FrameGraph::Resource depth, rme::rhi::Texture depthTexture, const float *vp, rme::Vec3 eye,
                   rme::FrameGraph::Resource shadow)
    {
#ifdef RME_HAS_MMD
        if (actorRenderer)
            actorRenderer->addPasses(graph, color, colorTexture, depth, depthTexture, vp, eye, false, true, shadow);
#else
        (void)graph, (void)color, (void)colorTexture, (void)depth, (void)depthTexture, (void)vp, (void)eye, (void)shadow;
#endif
    }
    void submitted(uint64_t ticket)
    {
        if (skin)
            return skin->submitted(ticket);
#ifdef RME_HAS_MMD
        actorRenderer->submitted(ticket);
#endif
    }
    uint64_t triangles() const { return skin ? skin->triangles() : 0; }
    uint64_t baseTriangles() const { return skin ? skin->baseTriangles() : 0; }
    unsigned lodLevels() const { return skin ? skin->lodLevels() : 1; }
    rme::MotionState motionState() const { return skin ? skin->motionState() : motion.state(); }

  private:
#ifdef RME_HAS_MMD
    void pose()
    {
        auto set = [&](int bone, float x, float z) {
            if (bone < 0)
                return;
            float sx = std::sin(x / 2), cx = std::cos(x / 2), sz = std::sin(z / 2), cz = std::cos(z / 2);
            // Z first (lower the arm), then swing around X.
            actor->setBoneRotation(uint32_t(bone), {sx * cz, -sx * sz, cx * sz, cx * cz});
        };
        float swing = std::sin(phase) * stride;
        set(limbs.legL, swing, 0);
        set(limbs.legR, -swing, 0);
        set(limbs.kneeL, kneeSign * std::max(0.f, std::cos(phase)) * stride * 1.2f, 0);
        set(limbs.kneeR, kneeSign * std::max(0.f, -std::cos(phase)) * stride * 1.2f, 0);
        set(limbs.armL, -swing * .7f, lowerL);
        set(limbs.armR, swing * .7f, lowerR);
        set(limbs.body, std::sin(breath * 1.8f) * .012f, 0);
        actor->transformPlacement(position, 1, yaw);
        // Leg IK would pull the feet back to their rest targets, so the gait drives joints directly.
        float dt = std::min(pending, .1f);
        pending = 0;
        actor->advance(dt, true, false);
    }
    static constexpr float kneeSign = 1;
#endif
};
