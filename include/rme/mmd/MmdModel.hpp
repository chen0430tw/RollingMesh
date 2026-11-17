#pragma once
#include "rme/geometry/GeometryTypes.hpp"
#include "rme/physics/ElasticSurface.hpp"
#include <array>
#include <memory>
#include <optional>
#include <string>
namespace rme::mmd
{
struct Material
{
    std::string texture, toon, sphere;
    std::array<float, 4> diffuse{1, 1, 1, 1}, specular{0, 0, 0, 1}, ambient{.2f, .2f, .2f, 0};
    std::array<float, 4> textureMul{1, 1, 1, 1}, textureAdd{}, sphereMul{1, 1, 1, 1}, sphereAdd{}, toonMul{1, 1, 1, 1},
        toonAdd{};
    std::array<float, 4> edge{0, 0, 0, 1};
    float edgeSize = 0;
    uint32_t sphereMode = 0;
    bool doubleSided = false, outline = false;
};
struct Surface
{
    uint32_t firstIndex = 0, indexCount = 0, material = 0;
};
struct Statistics
{
    uint32_t vertices = 0, triangles = 0, bones = 0, ikSolvers = 0, morphs = 0, rigidBodies = 0, joints = 0;
    uint32_t boneKeys = 0, morphKeys = 0;
};
class Model
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit Model(const std::string &path, const std::string &sharedToonDirectory = "");
    ~Model();
    Model(const Model &) = delete;
    Model &operator=(const Model &) = delete;
    void enableElastic(const physics::tmamts::ElasticConfig &, int material = -1);
    void disableElastic();
    const physics::tmamts::ElasticStats *elasticStatistics() const;
    void loadMotion(const std::string &vmd);
    void loadPose(const std::string &vpd);
    void reset();
    // Editor scrubbing: sample animation without simulating a large physics timestep.
    void seek(float seconds);
    void advance(float dt, bool physics = true, bool ik = true);
    void setMorph(uint32_t, float weight);
    void clearMorphs();
    void clearMorph(uint32_t);
    std::optional<float> morphOverride(uint32_t) const;
    void setBoneRotation(uint32_t bone, const std::array<float, 4> &localDelta);
    void clearBoneRotations();
    void clearBoneRotation(uint32_t);
    std::optional<std::array<float, 4>> boneRotationOverride(uint32_t) const;
    int findBone(const std::string &) const;
    int findMorph(const std::string &) const;
    const std::array<float, 16> &boneTransform(uint32_t) const;
    float morphWeight(uint32_t) const;
    void transformPlacement(Vec3 position,float relativeScale,float yaw);
    void place(Vec3 floorPosition, float height = 1.8f, float yaw = 0);
    const std::vector<Vertex> &vertices() const;
    const std::vector<uint32_t> &indices() const;
    const std::vector<Material> &materials() const;
    const std::vector<Surface> &surfaces() const;
    std::vector<std::string> boneNames() const;
    std::vector<std::string> morphNames() const;
    std::vector<Vec3> bonePositions() const;
    std::array<float, 16> worldTransform() const;
    std::vector<std::array<float, 16>> boneTransforms() const;
    std::vector<float> morphWeights() const;
    Statistics statistics() const;
    float duration() const;
    float time() const;
};
} // namespace rme::mmd
