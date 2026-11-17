#include "rme/animation/RigModules.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <stdexcept>
namespace rme::animation
{
namespace
{
void require(bool v, const char *m)
{
    if (!v)
        throw std::invalid_argument(m);
}
std::array<float, 4> unit(std::array<float, 4> q)
{
    double n = 0;
    for (auto v : q)
    {
        require(std::isfinite(v), "nonfinite rig quaternion");
        n += double(v) * v;
    }
    require(n > 1e-12, "zero rig quaternion");
    for (auto &v : q)
        v = float(v / std::sqrt(n));
    return q;
}
std::array<float, 4> multiply(const std::array<float, 4> &a, const std::array<float, 4> &b)
{
    return unit(
        {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
         a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]});
}
} // namespace
ModularRig::ModularRig(std::span<const RigModule> modules, std::span<const RigLink> links)
{
    struct Info
    {
        const RigModule *module;
        size_t start;
        std::map<std::string, int> joints;
        std::map<std::string, const RigPort *> ports;
    };
    std::map<std::string, Info> lookup;
    for (auto &m : modules)
    {
        require(!m.name.empty() && m.name.find('/') == std::string::npos, "invalid module name");
        Info info{&m, joints_.size()};
        // Validate each module independently before applying links.
        Skeleton validated(m.joints);
        for (size_t i = 0; i < m.joints.size(); ++i)
        {
            auto j = m.joints[i];
            require(j.name.find('/') == std::string::npos, "local joint names cannot contain slash");
            info.joints.emplace(j.name, int(info.start + i));
            j.name = m.name + "/" + j.name;
            if (j.parent >= 0)
                j.parent += int(info.start);
            j.rest.rotation = unit(j.rest.rotation);
            joints_.push_back(j);
            JointLimit limit;
            limit.joint = j.name;
            limits_.push_back(limit);
        }
        for (auto &port : m.ports)
        {
            require(!port.name.empty() && !port.kind.empty() && info.joints.contains(port.joint),
                    "invalid module port");
            require(info.ports.emplace(port.name, &port).second, "duplicate module port");
        }
        std::set<std::string> constrained;
        for (auto limit : m.limits)
        {
            require(info.joints.contains(limit.joint) && constrained.insert(limit.joint).second,
                    "unknown/duplicate constrained joint");
            require(std::isfinite(limit.maxRotation) && limit.maxRotation >= 0 && limit.maxRotation <= 3.14159265359f,
                    "invalid angular constraint");
            for (int k = 0; k < 3; ++k)
                require(std::isfinite(limit.minOffset[k]) && std::isfinite(limit.maxOffset[k]) &&
                            limit.minOffset[k] <= 0 && limit.maxOffset[k] >= 0,
                        "translation limits must contain the bind position");
            int index = info.joints.at(limit.joint);
            limit.joint = joints_[index].name;
            limits_[index] = limit;
        }
        require(lookup.emplace(m.name, std::move(info)).second, "duplicate module name");
    }
    std::set<int> attached;
    for (auto &link : links)
    {
        require(lookup.contains(link.childModule) && lookup.contains(link.parentModule),
                "link references missing module");
        auto &child = lookup.at(link.childModule);
        auto &parent = lookup.at(link.parentModule);
        require(child.ports.contains(link.childPort) && parent.ports.contains(link.parentPort),
                "link references missing port");
        auto &cp = *child.ports.at(link.childPort);
        auto &pp = *parent.ports.at(link.parentPort);
        require(cp.kind == pp.kind, "incompatible module port kinds");
        int c = child.joints.at(cp.joint), p = parent.joints.at(pp.joint);
        require(joints_[c].parent < 0 && attached.insert(c).second, "only an unattached module root can mount");
        joints_[c].parent = p;
        joints_[c].rest = link.mount;
        joints_[c].rest.rotation = unit(link.mount.rotation);
    }
    skeleton_ = std::make_unique<Skeleton>(joints_);
    pose_.resize(size());
    world_.resize(size());
    reset();
    evaluate();
}
size_t ModularRig::size() const
{
    return joints_.size();
}
int ModularRig::find(const std::string &name) const
{
    return skeleton_->find(name);
}
void ModularRig::reset()
{
    for (size_t i = 0; i < size(); ++i)
        pose_[i] = joints_[i].rest;
}
void ModularRig::setRotation(uint32_t i, const std::array<float, 4> &input)
{
    require(i < size(), "module joint out of range");
    auto q = unit(input);
    if (q[3] < 0)
        for (auto &v : q)
            v = -v;
    float angle = 2 * std::acos(std::clamp(q[3], 0.f, 1.f)), limit = limits_[i].maxRotation;
    if (angle > limit)
    {
        double length = std::sqrt(double(q[0]) * q[0] + double(q[1]) * q[1] + double(q[2]) * q[2]);
        float half = limit * .5f;
        if (length > 1e-12)
            for (int k = 0; k < 3; ++k)
                q[k] = float(q[k] * std::sin(half) / length);
        q[3] = std::cos(half);
    }
    pose_[i].rotation = multiply(joints_[i].rest.rotation, q);
}
void ModularRig::setOffset(uint32_t i, const std::array<float, 3> &offset)
{
    require(i < size(), "module joint out of range");
    for (auto v : offset)
        require(std::isfinite(v), "nonfinite joint offset");
    for (int k = 0; k < 3; ++k)
        pose_[i].translation[k] =
            joints_[i].rest.translation[k] + std::clamp(offset[k], limits_[i].minOffset[k], limits_[i].maxOffset[k]);
}
void ModularRig::evaluate()
{
    skeleton_->evaluate(pose_, world_);
}
} // namespace rme::animation
