#pragma once
#include <algorithm>
#include <cmath>
namespace rme {
// Clip crossfade controller. Rapid requests queue the latest clip until the
// current fade completes, keeping the displayed pose continuous.
class AnimationPlayer {
public:
    int clip=0, target=0;
    float time=0, targetTime=0, fade=0, duration=0.25f;
    bool blending=false;
    void request(int next) {
        if (blending) { queued_ = next==target ? -1 : next; return; }
        if (next==clip) return;
        target=next; targetTime=0; fade=0; blending=true;
    }
    void update(float dt) {
        if (!std::isfinite(dt) || dt<0) return;
        time+=dt;
        if (!blending) return;
        targetTime+=dt; fade+=dt;
        if (fade>=duration) {
            clip=target; time=targetTime; blending=false;
            int next=queued_; queued_=-1;
            if (next>=0) request(next);
        }
    }
    float alpha() const { return blending ? (duration>0 ? std::clamp(fade/duration,0.0f,1.0f) : 1.0f) : 0; }
private:
    int queued_=-1;
};
} // namespace rme
