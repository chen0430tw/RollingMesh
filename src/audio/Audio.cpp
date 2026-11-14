#include "rme/audio/Audio.hpp"
#include <vector>
#include <cmath>
#include <algorithm>
#include <cstdio>
#define NOMINMAX
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#ifdef _WIN32
#define MA_ENABLE_ONLY_SPECIFIC_BACKENDS
#define MA_ENABLE_WASAPI
#endif
#include "../../third_party/miniaudio/miniaudio.h"
namespace rme {
struct AudioSystem::Impl {
    struct Cue {
        std::vector<float> samples;
        ma_audio_buffer buffer{};
        ma_sound sound{};
        bool bufferReady=false,soundReady=false;
    };
    ma_engine engine{};
    bool ready=false,device=false;
    Cue click,success;
    bool initCue(Cue& cue,float frequency,float duration,bool chord) {
        cue.samples.resize(size_t(duration*48000));
        for(size_t i=0;i<cue.samples.size();++i) {
            float time=float(i)/48000;
            float envelope=std::min(time/.005f,1.0f)*std::min((duration-time)/.02f,1.0f);
            float signal=std::sin(time*frequency*6.2831853f);
            if(chord)signal=(signal+std::sin(time*frequency*1.25f*6.2831853f)+std::sin(time*frequency*1.5f*6.2831853f))/3;
            cue.samples[i]=signal*std::max(envelope,0.0f)*.2f;
        }
        auto config=ma_audio_buffer_config_init(ma_format_f32,1,cue.samples.size(),cue.samples.data(),nullptr);
        config.sampleRate=48000;
        if(ma_audio_buffer_init(&config,&cue.buffer)!=MA_SUCCESS)return false;
        cue.bufferReady=true;
        if(ma_sound_init_from_data_source(&engine,&cue.buffer,MA_SOUND_FLAG_NO_SPATIALIZATION,nullptr,&cue.sound)!=MA_SUCCESS)return false;
        cue.soundReady=true;return true;
    }
    void release(Cue& cue) {
        if(cue.soundReady)ma_sound_uninit(&cue.sound);
        if(cue.bufferReady)ma_audio_buffer_uninit(&cue.buffer);
        cue.soundReady=cue.bufferReady=false;cue.samples.clear();
    }
    void play(Cue& cue) {if(ready&&cue.soundReady){ma_sound_seek_to_pcm_frame(&cue.sound,0);ma_sound_start(&cue.sound);}}
};
AudioSystem::AudioSystem():impl_(std::make_unique<Impl>()){}
AudioSystem::~AudioSystem(){shutdown();}
bool AudioSystem::initialize(bool device) {
    shutdown();auto& p=*impl_;
    auto config=ma_engine_config_init();config.channels=2;config.sampleRate=48000;config.noDevice=device?MA_FALSE:MA_TRUE;
    auto result=ma_engine_init(&config,&p.engine);
    if(result!=MA_SUCCESS){std::printf("[audio] initialization unavailable (%d); continuing silently\n",int(result));return false;}
    p.ready=true;p.device=device;ma_engine_set_volume(&p.engine,.25f);
    if(!p.initCue(p.click,880,.06f,false)||!p.initCue(p.success,660,.35f,true)){shutdown();return false;}
    std::printf("[audio] %s ready: 48 kHz stereo\n",device?"WASAPI":"offline mixer");return true;
}
void AudioSystem::shutdown() {
    auto& p=*impl_;if(!p.ready)return;
    ma_engine_stop(&p.engine);p.release(p.click);p.release(p.success);ma_engine_uninit(&p.engine);p.ready=false;
}
bool AudioSystem::active()const{return impl_->ready;}
void AudioSystem::setVolume(float volume){if(active()&&std::isfinite(volume))ma_engine_set_volume(&impl_->engine,std::clamp(volume,0.0f,1.0f));}
void AudioSystem::playClick(){impl_->play(impl_->click);}
void AudioSystem::playSuccess(){impl_->play(impl_->success);}
bool AudioSystem::playFile(const std::string& path){return active()&&ma_engine_play_sound(&impl_->engine,path.c_str(),nullptr)==MA_SUCCESS;}
bool AudioSystem::render(float* frames,uint32_t count){return active()&&!impl_->device&&frames&&ma_engine_read_pcm_frames(&impl_->engine,frames,count,nullptr)==MA_SUCCESS;}
}
