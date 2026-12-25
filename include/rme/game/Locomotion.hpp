#pragma once
#include "rme/game/AnimationPlayer.hpp"
#include <stdexcept>
namespace rme {
enum class MotionState {Idle,Walk,Run};
struct LocomotionClips {int idle=0,walk=1,run=2;};
class Locomotion {
    MotionState state_=MotionState::Idle;
    LocomotionClips clips_;
public:
    AnimationPlayer animation;
    explicit Locomotion(LocomotionClips clips={}):clips_(clips){animation.clip=animation.target=clips.idle;}
    MotionState state()const{return state_;}
    void update(float speed,float dt){
        if(!std::isfinite(speed)||speed<0||!std::isfinite(dt)||dt<0)throw std::invalid_argument("invalid locomotion sample");
        if(dt==0)return;
        // Separate enter/exit thresholds avoid oscillation at rest and run speed.
        if(state_==MotionState::Idle){if(speed>.15f)state_=speed>3.2f?MotionState::Run:MotionState::Walk;}
        else if(speed<.08f)state_=MotionState::Idle;
        else if(state_==MotionState::Walk&&speed>3.2f)state_=MotionState::Run;
        else if(state_==MotionState::Run&&speed<2.8f)state_=MotionState::Walk;
        animation.request(state_==MotionState::Idle?clips_.idle:state_==MotionState::Walk?clips_.walk:clips_.run);
        // One clip for both gaits: running plays it faster.
        animation.update(state_==MotionState::Run&&clips_.run==clips_.walk&&clips_.walk!=clips_.idle?dt*1.6f:dt);
    }
};
}
