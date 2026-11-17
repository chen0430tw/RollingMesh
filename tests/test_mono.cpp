#include "rme/animation/RigModules.hpp"
#include "rme/mmd/MmdModel.hpp"
#include "rme/script/MonoHost.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
void check(bool ok, const char *message)
{
    if (!ok)
        throw std::runtime_error(message);
    std::cout << "PASS " << message << '\n';
}
int main()
{
    try
    {
        rme::mmd::Model model(std::string(RME_MMD_FIXTURE_DIR) + "/triangle.pmx");
        model.advance(0, false, false);
        auto original = model.vertices();
        auto bind = model.boneTransform(0);
        rme::script::MonoHost host(model, RME_RIG_SCRIPT, "BridgeTest");
        bool caught = false;
        try
        {
            host.update(-1, .016f);
        }
        catch (const std::exception &)
        {
            caught = true;
        }
        model.advance(0, false, false);
        check(caught, "managed exception is contained");
        check(model.boneTransform(0) == bind && std::fabs(model.morphWeight(0)) < 1e-5f,
              "failed Update commits neither bone nor morph edits");
        host.update(.5f, .016f);
        model.advance(0, false, false);
        check(std::fabs(model.boneTransform(0)[0]) < 1e-5f && std::fabs(model.boneTransform(0)[1] - bind[0]) < 1e-5f,
              "C# rotates a real PMX bone by 90 degrees");
        check(std::fabs(model.morphWeight(0) - .25f) < 1e-5f, "C# drives actual PMX morph");
        check(std::fabs(model.vertices()[1].position.x - original[1].position.x) > .1f,
              "managed bone update deforms mesh vertices");
        auto before = model.boneTransform(0);
        host.update(.5f, .016f);
        model.advance(0, false, false);
        auto after = model.boneTransform(0);
        check(before == after, "bone overlay does not accumulate across updates");
        caught = false;
        try
        {
            rme::script::MonoHost bad(model, RME_RIG_SCRIPT, "BadEntry");
        }
        catch (const std::exception &)
        {
            caught = true;
        }
        check(caught, "mismatched managed method signature rejected");
        rme::animation::RigModule module;
        module.name = "arm";
        module.joints = {{"shoulder", -1, {}}, {"hand", 0, {}}};
        module.joints[1].rest.translation = {1, 0, 0};
        module.limits = {{"shoulder", .785398163f}};
        rme::animation::ModularRig assembled(std::span(&module, 1), {});
        rme::script::MonoHost modularHost(assembled, RME_RIG_SCRIPT, "BridgeTest");
        modularHost.update(.5f, .016f);
        assembled.evaluate();
        check(std::fabs(assembled.world()[1][12] - .70710678f) < 1e-5f &&
                  std::fabs(assembled.world()[1][13] - .70710678f) < 1e-5f,
              "Mono uses the same native bridge to drive a constrained modular skeleton");
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
