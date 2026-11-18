#pragma once
#include <memory>
#include <string>
#include <cstdint>
#include "rme/math/Vec.hpp"
namespace rme {
using AudioVoice=uint64_t;
struct AudioListener {Vec3 position{},forward{0,0,-1},up{0,1,0},velocity{};};
struct SpatialSound {Vec3 position{},velocity{};float volume=1,minDistance=1,maxDistance=100,rolloff=1;bool looping=false;};
class AudioSystem {
public:
    AudioSystem();
    ~AudioSystem();
    AudioSystem(const AudioSystem&)=delete;
    AudioSystem& operator=(const AudioSystem&)=delete;
    // device=false is deterministic offline mixing, used by CPU tests.
    bool initialize(bool device=true);
    void shutdown();
    bool active() const;
    void setVolume(float volume);
    void playClick();
    void playSuccess();
    bool playFile(const std::string& path);
    bool setListener(const AudioListener&);
    AudioVoice playSpatialFile(const std::string& path,const SpatialSound& = {}); // 0 on failure
    bool updateSpatial(AudioVoice,const SpatialSound&);
    bool voicePlaying(AudioVoice) const;
    bool stopVoice(AudioVoice);
    void stopAllSpatial();
    void collectVoices();
    void setPaused(bool);
    bool paused() const;
    bool render(float* stereoFrames,uint32_t count); // offline only, 48 kHz float stereo
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
