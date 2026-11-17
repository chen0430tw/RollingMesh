#include "rme/mmd/MmdModel.hpp"
#include "rme/script/ScriptSession.hpp"
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <thread>
using rme::script::ScriptSession;
void check(bool ok, const char *text)
{
    if (!ok)
        throw std::runtime_error(text);
    std::cout << "PASS " << text << std::endl;
}
void wait(ScriptSession &s)
{
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (s.busy())
    {
        s.poll();
        if (std::chrono::steady_clock::now() > deadline)
            throw std::runtime_error("compiler timeout");
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}
std::string source(float weight)
{
    return "using System;using Rme;namespace Rme { public static class RigScript {static int count;public static void "
           "Update(float t,float dt){if(++count==1)Native.Log(\"fresh static "
           "state\");Native.RotateZ(0,30);Native.SetMorph(0," +
           std::to_string(weight) + "f);}}}";
}
int main()
{
    try
    {
        rme::mmd::Model model(std::string(RME_MMD_FIXTURE_DIR) + "/triangle.pmx");
        model.setMorph(0, .1f);
        model.advance(0, false, false);
        auto bind = model.boneTransform(0);
        ScriptSession s(model);
        check(s.compile(source(.25f)), "starts async compiler without shell");
        check(!s.compile(source(.4f)), "duplicate compile request rejected");
        wait(s);
        check(s.running() && s.revision() == 1, "compile and load C# source in process");
        s.update(.016f);
        model.advance(0, false, false);
        check(std::fabs(model.morphWeight(0) - .25f) < 1e-6, "compiled source controls real PMX");
        check(s.diagnostics().find("fresh static state") != std::string::npos, "Native.Log reaches editor diagnostics");
        s.togglePause();
        s.update(.016f);
        check(s.paused() && !s.running(), "pause stops script ticking");
        s.togglePause();
        check(s.running(), "resume restarts ticking");
        s.compile("syntax broken 中文");
        wait(s);
        check(s.running() && s.revision() == 1 && s.diagnostics().find("error CS") != std::string::npos,
              "compiler diagnostics keep old running assembly");
        s.update(.016f);
        s.compile("namespace Rme { public static class Wrong {public static void Update(float t,float dt){}}}");
        wait(s);
        check(s.running() && s.revision() == 1, "missing script entry preserves active assembly");
        for (int i = 0; i < 8; ++i)
        {
            float w = .3f + i * .05f;
            s.compile(source(w));
            wait(s);
            s.update(.016f);
            model.advance(0, false, false);
            check(s.running() && std::fabs(model.morphWeight(0) - w) < 1e-6 &&
                      s.diagnostics().find("fresh static state") != std::string::npos,
                  "hot replacement applies new code and fresh domain static state");
        }
        s.stop();
        model.advance(0, false, false);
        check(!s.running() && std::fabs(model.morphWeight(0) - .1f) < 1e-6 && model.boneTransform(0) == bind,
              "stop restores pre-script bone and external morph override");
        s.compile("using System;using Rme;namespace Rme {public static class RigScript {public static void "
                  "Update(float t,float dt){Native.SetMorph(0,.9f);throw new Exception(\"editor runtime test\");}}}");
        wait(s);
        s.update(.016f);
        model.advance(0, false, false);
        check(!s.running() && s.diagnostics().find("editor runtime test") != std::string::npos &&
                  std::fabs(model.morphWeight(0) - .1f) < 1e-6,
              "runtime failure reports message and leaves engine/model usable");
        s.compile(source(.8f));
        s.stop();
        wait(s);
        check(!s.running(), "stop during compile prevents delayed application");
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
