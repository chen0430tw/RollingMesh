#include "rme/animation/Skeleton.hpp"
#include "rme/asset/GltfModel.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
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
int main()
{
    try
    {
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
