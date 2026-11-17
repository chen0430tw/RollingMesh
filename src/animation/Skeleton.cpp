#include "rme/animation/Skeleton.hpp"
#include <cmath>
#include <functional>
#include <map>
#include <ozz/animation/offline/raw_skeleton.h>
#include <ozz/animation/offline/skeleton_builder.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/base/maths/simd_math.h>
#include <ozz/base/maths/soa_transform.h>
#include <stdexcept>
namespace rme::animation
{
struct Skeleton::Impl
{
    std::vector<Joint> joints;
    std::vector<int> order;
    std::map<std::string, int> names;
    ozz::unique_ptr<ozz::animation::Skeleton> skeleton;
    std::vector<ozz::math::SoaTransform> soa;
    std::vector<ozz::math::Float4x4> world;
};
namespace
{
void check(bool valid, const char *message)
{
    if (!valid)
        throw std::invalid_argument(message);
}
Transform valid(Transform v)
{
    double length = 0;
    for (auto x : v.translation)
        check(std::isfinite(x), "nonfinite joint translation");
    for (auto x : v.scale)
        check(std::isfinite(x), "nonfinite joint scale");
    for (auto x : v.rotation)
    {
        check(std::isfinite(x), "nonfinite joint quaternion");
        length += double(x) * x;
    }
    check(length > 1e-12f, "zero joint quaternion");
    for (auto &x : v.rotation)
        x = float(x / std::sqrt(length));
    return v;
}
} // namespace
Skeleton::Skeleton(std::span<const Joint> input) : impl(std::make_unique<Impl>())
{
    check(!input.empty() && input.size() <= ozz::animation::Skeleton::kMaxJoints,
          "skeleton joint count outside ozz limit");
    impl->joints.assign(input.begin(), input.end());
    std::vector<std::vector<int>> children(input.size());
    std::vector<int> roots;
    for (size_t i = 0; i < input.size(); ++i)
    {
        auto &j = impl->joints[i];
        j.rest = valid(j.rest);
        check(j.parent >= -1 && j.parent < int(input.size()) && j.parent != int(i), "invalid joint parent");
        check(!j.name.empty() && impl->names.emplace(j.name, int(i)).second, "duplicate/empty joint name");
        if (j.parent < 0)
            roots.push_back(int(i));
        else
            children[j.parent].push_back(int(i));
    }
    ozz::animation::offline::RawSkeleton raw;
    raw.roots.resize(roots.size());
    std::vector<bool> seen(input.size());
    std::function<void(int, ozz::animation::offline::RawSkeleton::Joint &, int)> build = [&](int i, auto &out,
                                                                                             int depth) {
        check(depth < 512 && !seen[i], "joint hierarchy cycle/depth limit");
        seen[i] = true;
        impl->order.push_back(i);
        auto &j = impl->joints[i];
        out.name = std::to_string(i).c_str();
        auto &t = j.rest;
        out.transform.translation = {t.translation[0], t.translation[1], t.translation[2]};
        out.transform.rotation = {t.rotation[0], t.rotation[1], t.rotation[2], t.rotation[3]};
        out.transform.scale = {t.scale[0], t.scale[1], t.scale[2]};
        out.children.resize(children[i].size());
        for (size_t k = 0; k < children[i].size(); ++k)
            build(children[i][k], out.children[k], depth + 1);
    };
    for (size_t i = 0; i < roots.size(); ++i)
        build(roots[i], raw.roots[i], 0);
    check(impl->order.size() == input.size(), "joint hierarchy contains a cycle");
    impl->skeleton = ozz::animation::offline::SkeletonBuilder{}(raw);
    check(bool(impl->skeleton), "ozz skeleton build failed");
    for (size_t i = 0; i < impl->order.size(); ++i)
        check(std::string(impl->skeleton->joint_names()[i]) == std::to_string(impl->order[i]),
              "ozz joint remap mismatch");
    impl->soa.resize(impl->skeleton->num_soa_joints());
    impl->world.resize(input.size());
}
Skeleton::~Skeleton() = default;
size_t Skeleton::size() const
{
    return impl->joints.size();
}
int Skeleton::find(const std::string &name) const
{
    auto p = impl->names.find(name);
    return p == impl->names.end() ? -1 : p->second;
}
void Skeleton::evaluate(std::span<const Transform> local, std::span<Matrix> output)
{
    check(local.size() == size() && output.size() >= size(), "pose output/input size mismatch");
    for (size_t group = 0; group < impl->soa.size(); ++group)
    {
        Transform v[4];
        for (int lane = 0; lane < 4; ++lane)
        {
            size_t i = group * 4 + lane;
            if (i < size())
                v[lane] = valid(local[impl->order[i]]);
        }
        auto load = [&](auto field, int axis) {
            return ozz::math::simd_float4::Load((v[0].*field)[axis], (v[1].*field)[axis], (v[2].*field)[axis],
                                                (v[3].*field)[axis]);
        };
        auto &t = impl->soa[group];
        t.translation = {load(&Transform::translation, 0), load(&Transform::translation, 1),
                         load(&Transform::translation, 2)};
        t.rotation = {load(&Transform::rotation, 0), load(&Transform::rotation, 1), load(&Transform::rotation, 2),
                      load(&Transform::rotation, 3)};
        t.scale = {load(&Transform::scale, 0), load(&Transform::scale, 1), load(&Transform::scale, 2)};
    }
    ozz::animation::LocalToModelJob job;
    job.skeleton = impl->skeleton.get();
    job.input = ozz::make_span(impl->soa);
    job.output = ozz::make_span(impl->world);
    check(job.Run(), "ozz local-to-model failed");
    for (size_t i = 0; i < size(); ++i)
        for (int c = 0; c < 4; ++c)
            ozz::math::StorePtrU(impl->world[i].cols[c], output[impl->order[i]].data() + c * 4);
}
void Skeleton::evaluateMatrices(std::span<const Matrix> local, std::span<Matrix> output)
{
    check(local.size() == size() && output.size() >= size(), "matrix pose size mismatch");
    for (size_t i = 0; i < size(); ++i)
    {
        int index = impl->order[i];
        auto &m = impl->world[i];
        for (int c = 0; c < 4; ++c)
        {
            for (int r = 0; r < 4; ++r)
                check(std::isfinite(local[index][c * 4 + r]), "nonfinite local matrix");
            m.cols[c] = ozz::math::simd_float4::LoadPtrU(local[index].data() + c * 4);
        }
        int parent = impl->joints[index].parent;
        if (parent >= 0)
        {
            ozz::math::Float4x4 p;
            for (int c = 0; c < 4; ++c)
                p.cols[c] = ozz::math::simd_float4::LoadPtrU(output[parent].data() + c * 4);
            m = p * m;
        }
        for (int c = 0; c < 4; ++c)
            ozz::math::StorePtrU(m.cols[c], output[index].data() + c * 4);
    }
}
} // namespace rme::animation
