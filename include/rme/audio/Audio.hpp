#pragma once
#include <memory>
#include <string>
#include <cstdint>
namespace rme {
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
    bool render(float* stereoFrames,uint32_t count); // offline only, 48 kHz float stereo
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
