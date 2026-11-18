#include "rme/physics/PhysicsWorld.hpp"
#include "rme/game/Locomotion.hpp"
#include <cstdio>
#include <cmath>
#include <algorithm>
using namespace rme;using namespace rme::physics;
int main(){int errors=0;auto check=[&](bool b,const char*n){std::printf("%s %s\n",b?"PASS":"FAIL",n);errors+=!b;};
    World world;world.addBox({1,{0,-.5f,0},{20,.5f,20}});BodyDesc ball{2,{0,4,0},{.5f,.5f,.5f}};ball.mass=1;world.addBox(ball);
    world.addBox({3,{2,1,0},{.25f,1,10}});CharacterDesc character;character.id=4;character.feet={0,.1f,0};world.addCharacter(character);
    for(int i=0;i<240;++i){world.moveCharacter(4,{.025f,0,0});world.step(1.f/120);}
    check(std::abs(world.position(2).y-.5f)<.06f,"dynamic body settles on static floor");check(world.position(4).x<1.6f&&world.position(4).x>.5f,"swept capsule cannot walk through wall");
    check(std::abs(world.position(4).y)<.06f,"upright capsule feet rest at floor height");
    world.position(4,{-5,2,-5});for(int i=0;i<240;++i){world.moveCharacter(4,{});world.step(1.f/120);}check(std::abs(world.position(4).y)<.06f&&world.grounded(4),"teleport preserves capsule orientation and resets fall state");
    world.jump(4);for(int i=0;i<30;++i){world.moveCharacter(4,{});world.step(1.f/120);}check(world.position(4).y>.3f&&!world.grounded(4),"jump leaves the floor without reporting grounded during ascent");for(int i=0;i<210;++i){world.moveCharacter(4,{});world.step(1.f/120);}check(std::abs(world.position(4).y)<.06f&&world.grounded(4),"jump lands and rearms physical ground contact");
    world.moveCharacter(4,{20,0,0});world.step(1.f/120);check(world.position(4).x<1.6f,"single high-speed sweep cannot tunnel through wall");
    auto hit=world.raycast({-2,2,0},{-2,-2,0});check(hit&&hit->id==1,"ray query returns persistent body ID");
    BodyDesc trigger{5,{0,1,0},{1,1,1}};trigger.trigger=true;world.addBox(trigger);world.position(2,{0,1,0});auto overlaps=world.overlaps(5);check(std::find(overlaps.begin(),overlaps.end(),2)!=overlaps.end(),"trigger performs narrowphase overlap query");
    auto snapshot=world.snapshot();World restored;for(auto&b:snapshot)restored.addBox(b);check(length(restored.position(2)-world.position(2))<1e-6f,"rigid body snapshot restores positions");
    world.remove(2);overlaps=world.overlaps(5);check(std::find(overlaps.begin(),overlaps.end(),2)==overlaps.end(),"removed body disappears from trigger");
    Locomotion motion;motion.update(2,.25f);check(motion.state()==MotionState::Walk&&motion.animation.clip==1,"actual speed selects walking clip");motion.update(4,.25f);check(motion.state()==MotionState::Run&&motion.animation.clip==2,"actual speed selects running clip");motion.update(3,.1f);check(motion.state()==MotionState::Run,"run hysteresis prevents speed boundary flicker");motion.update(0,.25f);check(motion.state()==MotionState::Idle&&motion.animation.clip==0,"blocked character returns to idle");
    return errors?1:0;
}
