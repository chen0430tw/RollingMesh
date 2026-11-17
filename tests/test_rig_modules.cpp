#include "rme/animation/RigModules.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace rme::animation;
void check(bool ok, const char *name)
{
    if (!ok)
        throw std::runtime_error(name);
    std::cout << "PASS " << name << '\n';
}
std::vector<RigModule> modules()
{
    RigModule body;
    body.name = "body";
    body.joints = {{"root", -1, {}}, {"shoulder", 0, {}}};
    body.joints[1].rest.translation = {0, 1, 0};
    body.ports = {{"origin", "root", "limb"}, {"arm", "shoulder", "limb"}};
    RigModule arm;
    arm.name = "arm";
    arm.joints = {{"upper", -1, {}}, {"lower", 0, {}}, {"hand", 1, {}}};
    arm.joints[1].rest.translation = {1, 0, 0};
    arm.joints[2].rest.translation = {1, 0, 0};
    arm.ports = {{"mount", "upper", "limb"}, {"tip", "hand", "hand"}};
    arm.limits = {{"upper", .785398163f}, {"lower", 1.570796327f}};
    return {arm, body}; // Child module deliberately precedes its parent.
}
int main()
{
    try
    {
        auto m = modules();
        RigLink link{"arm", "mount", "body", "arm", {}};
        ModularRig rig(m, std::span(&link, 1));
        int upper = rig.find("arm/upper"), hand = rig.find("arm/hand");
        check(upper == 0 && hand == 2 && rig.joints()[0].parent == 4,
              "explicit port assembly preserves stable module-order joint IDs");
        check(std::fabs(rig.world()[hand][12] - 2) < 1e-6 && std::fabs(rig.world()[hand][13] - 1) < 1e-6,
              "mount and child chain compose through body port");
        rig.setRotation(upper, {0, 0, .70710678f, .70710678f});
        rig.evaluate();
        check(std::fabs(rig.world()[hand][12] - std::sqrt(2.f)) < 1e-5 &&
                  std::fabs(rig.world()[hand][13] - (1 + std::sqrt(2.f))) < 1e-5,
              "90-degree request obeys 45-degree local joint constraint");
        rig.setOffset(upper, {100, 0, 0});
        rig.evaluate();
        check(std::fabs(rig.world()[upper][12]) < 1e-6, "fixed bind translation prevents unconfigured bone stretching");
        auto expect = [&](std::vector<RigModule> mods, std::vector<RigLink> links, const char *name) {
            bool fail = false;
            try
            {
                ModularRig bad(mods, links);
            }
            catch (const std::exception &)
            {
                fail = true;
            }
            check(fail, name);
        };
        auto incompatible = m;
        incompatible[0].ports[0].kind = "different";
        expect(incompatible, {link}, "incompatible attachment rejected");
        auto missing = link;
        missing.parentPort = "missing";
        expect(m, {missing}, "unknown attachment port rejected");
        expect(m, {link, link}, "double attachment rejected");
        RigLink cycle{"body", "origin", "arm", "mount", {}};
        expect(m, {link, cycle}, "cross-module parent cycle rejected");
        rig.reset();
        rig.evaluate();
        check(rig.world()[hand][12] == 2, "reset restores assembled bind pose");
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
