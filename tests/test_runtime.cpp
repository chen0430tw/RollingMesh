#include "rme/game/FixedStep.hpp"
#include "rme/game/AnimationPlayer.hpp"
#include "rme/game/PlayerController.hpp"
#include "rme/input/ActionMap.hpp"
#include <cstdio>
#include <sstream>
#include <cmath>
using namespace rme;
int errors=0;
void check(bool ok,const char* name){ std::printf("%s %s\n",ok?"PASS":"FAIL",name);if(!ok)++errors; }
float move(int fps,float strength) {
    PlayerController player;player.position={0,0,0};player.fly=false;
    InputState in;in.addAnalog(Key::Forward,strength);FixedStep clock;
    for(int frame=0;frame<fps;++frame) clock.advance(1.0/fps,[&](float dt){player.update(in,dt);});
    return player.position.z;
}
int main(){
    check(std::fabs(move(30,1)-3)<1e-4f && std::fabs(move(144,1)-3)<1e-4f,"fixed update preserves distance across 30/144 FPS");
    check(std::fabs(move(60,.25f)-.75f)<1e-4f,"analog input preserves partial stick movement");
    FixedStep clock;unsigned ticks=clock.advance(2.0,[](float){});
    check(ticks==8 && clock.droppedSeconds>1.9,"long hitches cap catch-up and record discarded time");
    check(clock.advance(-1,[](float){})==0,"negative elapsed time ignored");
    ActionMap map;map.bind(Key::Forward,87);
    std::istringstream config("Forward 38\nForward 87\n");check(map.load(config),"multiple keyboard bindings load");
    check(map.sample([](int c){return c==38;}).isDown(Key::Forward),"alternate binding activates action");
    std::istringstream invalid("Forward 65\nTypo 42\n");check(!map.load(invalid),"unknown action rejects entire config");
    check(!map.sample([](int c){return c==65;}).isDown(Key::Forward),"failed reload preserves previous bindings");
    InputState before,now;now.set(Key::NextAnimation,true);now.edgesFrom(before);
    check(now.wasPressed(Key::NextAnimation),"button press edge");before=now;now.edgesFrom(before);
    check(!now.wasPressed(Key::NextAnimation),"holding button does not repeat press edge");
    AnimationPlayer anim;anim.request(1);anim.update(.125f);
    check(anim.clip==0 && std::fabs(anim.alpha()-.5f)<1e-6f,"crossfade has continuous midpoint");
    anim.request(2);anim.update(.125f);
    check(anim.clip==1 && anim.target==2 && anim.alpha()==0,"rapid clip requests queue without pose jumps");
    anim.update(.25f);check(anim.clip==2 && !anim.blending,"queued clip completes");
    return errors?1:0;
}
