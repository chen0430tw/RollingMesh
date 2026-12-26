#include "rme/animation/Skeleton.hpp"
#include "rme/asset/GltfModel.hpp"
#include <algorithm>
#include <vector>
#include <iterator>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace rme::animation;
void check(bool ok, const char *text)
{
    if (!ok)
        throw std::runtime_error(text);
    std::cout << "PASS " << text << '\n';
}
// A T-posed figure of bones only, under an armature turned like Blender's and scaled like Mixamo's,
// with one triangle to make it a model. Joints are read back from the palette (identity inverse binds).
struct Figure
{
    rme::GltfModel model;
    std::vector<std::string> names;
    Figure(const char *prefix)
    {
        struct Bone { const char *name; int parent; float x, y, z; };
        const Bone bones[]{{"Hips", -1, 0, 1, 0},          {"Spine", 0, 0, .2f, 0},        {"LeftArm", 1, .15f, .3f, 0},
                           {"LeftForeArm", 2, .25f, 0, 0}, {"LeftHand", 3, .25f, 0, 0},    {"RightArm", 1, -.15f, .3f, 0},
                           {"RightForeArm", 5, -.25f, 0, 0}, {"RightHand", 6, -.25f, 0, 0}, {"LeftUpLeg", 0, .1f, 0, 0},
                           {"LeftLeg", 8, 0, -.45f, 0},    {"LeftFoot", 9, 0, -.45f, 0},   {"LeftToeBase", 10, 0, -.05f, .1f},
                           {"RightUpLeg", 0, -.1f, 0, 0},  {"RightLeg", 12, 0, -.45f, 0},  {"RightFoot", 13, 0, -.45f, 0},
                           {"RightToeBase", 14, 0, -.05f, .1f}};
        const int count = int(std::size(bones));
        std::string nodes, joints;
        for (int i = 0; i < count; ++i)
        {
            auto &b = bones[i];
            std::string children;
            for (int k = 0; k < count; ++k)
                if (bones[k].parent == i)
                    children += (children.empty() ? "" : ",") + std::to_string(k);
            // The armature turns Z up into Y up and scales by 1/100.
            nodes += "{\"name\":\"" + (std::string(prefix) + b.name) + "\",\"translation\":[" + std::to_string(b.x * 100) + "," +
                     std::to_string(-b.z * 100) + "," + std::to_string(b.y * 100) + "]" +
                     (children.empty() ? "" : ",\"children\":[" + children + "]") + "},";
            joints += (i ? "," : "") + std::to_string(i);
            names.push_back(b.name);
        }
        nodes += "{\"name\":\"Armature\",\"children\":[0],\"rotation\":[-0.70710678,0,0,0.70710678],\"scale\":[0.01,0.01,0.01]},"
                 "{\"mesh\":0,\"skin\":0}";
        std::string zero(48, '\0'); // 3 positions, then joints and weights
        const float points[9]{0, 0, 0, 1, 0, 0, 0, 1, 0}, weights[12]{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
        auto folder = std::filesystem::temp_directory_path();
        {
            std::ofstream bin(folder / "rme_figure.bin", std::ios::binary);
            bin.write(reinterpret_cast<const char *>(points), sizeof points);
            bin.write(zero.data(), 12);
            bin.write(reinterpret_cast<const char *>(weights), sizeof weights);
            std::ofstream(folder / "rme_figure.gltf")
                << "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[" << count << "," << count + 1
                << "]}],\"nodes\":[" << nodes << "],\"skins\":[{\"joints\":[" << joints
                << "]}],\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"JOINTS_0\":1,\"WEIGHTS_0\":2}}]}],"
                   "\"buffers\":[{\"uri\":\"rme_figure.bin\",\"byteLength\":96}],\"bufferViews\":["
                   "{\"buffer\":0,\"byteOffset\":0,\"byteLength\":36},{\"buffer\":0,\"byteOffset\":36,\"byteLength\":12},"
                   "{\"buffer\":0,\"byteOffset\":48,\"byteLength\":48}],\"accessors\":["
                   "{\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\",\"min\":[0,0,0],\"max\":[1,1,0]},"
                   "{\"bufferView\":1,\"componentType\":5121,\"count\":3,\"type\":\"VEC4\"},"
                   "{\"bufferView\":2,\"componentType\":5126,\"count\":3,\"type\":\"VEC4\"}]}";
        }
        model = rme::loadGltf((folder / "rme_figure.gltf").string());
    }
    ~Figure() { rme::gltfFree(model); }
    std::array<float, 3> at(const char *name, int clip, float time)
    {
        std::vector<float> palette(names.size() * 16);
        rme::gltfPose(model, time, clip, palette.data(), 1, 0, 0, 0);
        auto *m = palette.data() + size_t(std::find(names.begin(), names.end(), name) - names.begin()) * 16;
        return {m[12], m[13], m[14]};
    }
};
void proceduralClips()
{
    Figure figure("mixamorig:");
    check(figure.model.valid() && figure.model.humanoid, "limbs found by Mixamo names");
    check(!Figure("Bone_").model.humanoid, "unknown bone names are not a humanoid");
    auto rest = figure.at("LeftHand", -1, 0);
    check(std::fabs(rest[0] - .65f) < 1e-3f && std::fabs(rest[1] - 1.5f) < 1e-3f, "clip -1 stays the bind pose");
    for (auto hand : {"LeftHand", "RightHand"})
    {
        auto p = figure.at(hand, rme::gltfStand, 0);
        check(p[1] < 1.1f && std::fabs(p[0]) < .4f && (p[0] > 0) == (hand[0] == 'L'), "standing brings the arm down to its own side");
    }
    for (int clip : {rme::gltfWalk, rme::gltfRun})
    {
        float apart = 0, low = 1, high = -1, bent = 0;
        bool opposed = true;
        for (int i = 0; i < 120; ++i)
        {
            float t = i / 60.f;
            auto l = figure.at("LeftFoot", clip, t), r = figure.at("RightFoot", clip, t);
            apart = std::max(apart, std::fabs(l[2] - r[2]));
            low = std::min(low, std::min(l[1], r[1])), high = std::max(high, std::min(l[1], r[1]));
            float knees = figure.at("LeftLeg", clip, t)[2] - figure.at("RightLeg", clip, t)[2];
            float elbows = figure.at("LeftForeArm", clip, t)[2] - figure.at("RightForeArm", clip, t)[2];
            if (std::fabs(knees) > .1f)
                opposed = opposed && knees * elbows < 0;
            auto knee = figure.at("LeftLeg", clip, t), hip = figure.at("LeftUpLeg", clip, t);
            // The knee stays in front of the line from hip to foot: it never bends backwards.
            float along = (hip[1] - knee[1]) / (hip[1] - l[1]);
            bent = std::min(bent, knee[2] - (hip[2] + (l[2] - hip[2]) * along));
        }
        check(opposed, "arms swing against the legs");
        std::cout << "gait " << clip << " apart=" << apart << " knee=" << bent << " foot=" << low << ".." << high << '\n';
        check(apart > .4f && bent > -.005f && low > .0f && high < .2f, "feet part, knees bend forward, the lower foot stays near the ground");
    }
}
int main()
{
    try
    {
        proceduralClips();
        std::vector<Joint> joints{{"child", 2, {}}, {"other", -1, {}}, {"root", -1, {}}};
        joints[0].rest.translation = {0, 2, 0};
        joints[2].rest.translation = {1, 0, 0};
        joints[1].rest.translation = {0, 0, 3};
        Skeleton rig(joints);
        std::vector<Transform> local;
        for (auto &j : joints)
            local.push_back(j.rest);
        std::vector<Matrix> world(3);
        rig.evaluate(local, world);
        check(std::fabs(world[0][12] - 1) < 1e-6 && std::fabs(world[0][13] - 2) < 1e-6 &&
                  std::fabs(world[1][14] - 3) < 1e-6,
              "out-of-order parents, multiple roots and external indices preserved");
        std::vector<Matrix> matrix(3);
        for (auto &m : matrix)
            m = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        matrix[2][12] = 1;
        matrix[0][13] = 2;
        matrix[0][4] = .25f;
        rig.evaluateMatrices(matrix, world);
        check(world[0][12] == 1 && world[0][13] == 2 && world[0][4] == .25f,
              "matrix-node affine/shear path stays exact");
        bool caught = false;
        auto invalid = joints;
        invalid[2].parent = 0;
        try
        {
            Skeleton bad(invalid);
        }
        catch (const std::exception &)
        {
            caught = true;
        }
        check(caught, "cycle rejected");
        caught = false;
        invalid = joints;
        invalid[0].parent = 99;
        try
        {
            Skeleton bad(invalid);
        }
        catch (const std::exception &)
        {
            caught = true;
        }
        check(caught, "invalid parent rejected");
        caught = false;
        local[0].rotation[0] = std::numeric_limits<float>::quiet_NaN();
        try
        {
            rig.evaluate(local, world);
        }
        catch (const std::exception &)
        {
            caught = true;
        }
        check(caught, "nonfinite quaternion rejected");
        auto fox = std::filesystem::path(RME_SOURCE_DIR) / "vulkan/assets/Fox.glb";
        if (std::filesystem::exists(fox))
        {
            auto model = rme::loadGltf(fox.string());
            check(model.valid(), "real Fox rig loads");
            std::vector<float> a(model.numJoints * 16), b(a.size());
            float maxError = 0;
            for (int clip = 0; clip < model.animCount; ++clip)
                for (int frame = 0; frame < 120; ++frame)
                {
                    float t = frame * .037f;
                    rme::gltfPose(model, t, clip, a.data(), .02f, 1, 2, 3);
                    rme::gltfPoseReference(model, t, clip, b.data(), .02f, 1, 2, 3);
                    for (size_t i = 0; i < a.size(); ++i)
                        maxError = std::max(maxError, std::fabs(a[i] - b[i]));
                }
            std::cout << "Fox maximum palette error=" << maxError << '\n';
            check(maxError < 2e-5f, "all Fox clips match original cgltf evaluation over 360 poses");
            constexpr int runs = 6000;
            double us[2]{};
            // Alternate benchmark order to reduce frequency/thermal ordering bias.
            for (int round = 0; round < 6; ++round)
                for (int k = 0; k < 2; ++k)
                {
                    int method = (k + round) % 2;
                    auto start = std::chrono::steady_clock::now();
                    for (int n = 0; n < runs; ++n)
                    {
                        float t = n * .017f;
                        if (method)
                            rme::gltfPoseReference(model, t, 0, b.data(), 1, 0, 0, 0);
                        else
                            rme::gltfPose(model, t, 0, a.data(), 1, 0, 0, 0);
                    }
                    us[method] +=
                        std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() /
                        (runs * 6);
                }
            std::cout << "BENCH Fox full sampling+palette us/pose: ozz=" << us[0] << " parent-walk=" << us[1]
                      << " ratio=" << us[1] / us[0] << '\n';
            rme::gltfFree(model);
        }
        else
            std::cout << "Fox absent; deterministic hierarchy tests still run\n";
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
