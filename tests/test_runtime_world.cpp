#include "rme/runtime/RuntimeWorld.hpp"
#include "rme/input/ActionInput.hpp"
#include <cstdio>
#include <sstream>
#include <stdexcept>
int main(){
    int errors=0;auto check=[&](bool b,const char*n){std::printf("%s %s\n",b?"PASS":"FAIL",n);errors+=!b;};
    rme::runtime::World world;
    rme::runtime::ObjectState states[]{{1,{1,2,3},0},{2,{0,0,0},0}};world.synchronize(states);
    int starts=0,stops=0,ticks=0;
    world.attach(1,{[&](auto){++starts;},[&](auto){++stops;},[&](auto id,float){++ticks;world.remove(id);}});
    world.fixedUpdate(0);check(starts==0,"paused runtime does not start behaviours");
    world.fixedUpdate(1.f/60);check(starts==1&&stops==1&&ticks==1&&!world.contains(1),"self destruction deferred until tick ends with exactly one stop");
    world.synchronize(states);world.attach(1,{[&](auto){++starts;},[&](auto){++stops;},{}});world.fixedUpdate(1.f/60);
    world.synchronize(std::span(states+1,1));check(starts==2&&stops==2&&world.size()==1,"scene replacement stops removed behaviour");
    bool rejected=false;try{rme::runtime::ObjectState bad[]{{2,{},0},{2,{},0}};world.synchronize(bad);}catch(const std::invalid_argument&){rejected=true;}
    check(rejected&&world.size()==1,"invalid scene synchronization preserves registry");
    rme::input::ActionInput input;rme::input::GamepadState pad;bool held=false;
    auto sample=[&](bool focus=true,bool modal=false){return input.sample([&](int key){return held&&key=='W';},pad,focus,modal);};
    sample();held=true;check(sample().wasPressed(rme::Key::Forward),"mapped press produces action edge");
    sample(false);check(!sample().active(rme::Key::Forward),"held key blocked across focus restore");
    held=false;sample();held=true;check(sample().wasPressed(rme::Key::Forward),"key rearmed after physical release");
    sample(true,true);check(!sample().active(rme::Key::Forward),"modal consumes held gameplay action");
    std::istringstream config("Forward 90\n");check(input.load(config),"runtime input reuses configurable ActionMap");
    held=false;sample();auto remapped=input.sample([](int key){return key==90;},pad,true);check(remapped.active(rme::Key::Forward),"remapped action reaches runtime");
    return errors?1:0;
}
