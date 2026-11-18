#pragma once
#include "rme/input/ActionMap.hpp"
#include "rme/input/Gamepad.hpp"
#include <array>
namespace rme::input {
// One sampled action state per display frame, shared by preview and gameplay.
class ActionInput {
    ActionMap map_;
    InputState previous_;
    std::array<bool, size_t(Key::Count)> blocked_{};
    bool active_ = false;
public:
    ActionInput() {
        constexpr int codes[] = {'W','S','A','D','E','Q',0x25,0x27,0x26,0x28,'F','V','K',0x20,0x10,0x1b,0x78,0x79,0x7b};
        for(size_t i=0;i<size_t(Key::Count);++i) map_.bind(Key(i),codes[i]);
    }
    bool load(std::istream& stream) { return map_.load(stream); }
    template<class Query> InputState sample(Query query,const GamepadState& pad,bool focused,bool modal=false) {
        auto raw=map_.sample(query);
        mergeGameplay(raw,pad);
        bool enabled=focused&&!modal;
        if(!enabled || !active_) {
            for(size_t i=0;i<blocked_.size();++i) blocked_[i]=raw.active(Key(i));
        }
        InputState result;
        if(enabled) {
            result=raw;
            for(size_t i=0;i<blocked_.size();++i) {
                if(!raw.active(Key(i))) blocked_[i]=false;
                if(blocked_[i]) {result.down[i]=false;result.analog[i]=0;}
            }
        }
        result.edgesFrom(previous_);previous_=result;active_=enabled;
        return result;
    }
};
}
