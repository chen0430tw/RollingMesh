#include "rme/audio/Audio.hpp"
#include <vector>
#include <cmath>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <map>
#define NOMINMAX
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_ENCODING
#ifdef _WIN32
#define MA_ENABLE_ONLY_SPECIFIC_BACKENDS
#define MA_ENABLE_WASAPI
#endif
#include "../../third_party/miniaudio/miniaudio.h"
namespace rme {
namespace {
bool validVector(Vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z)&&std::abs(v.x)<1e6f&&std::abs(v.y)<1e6f&&std::abs(v.z)<1e6f;}
bool validSound(const SpatialSound&s){return validVector(s.position)&&validVector(s.velocity)&&std::isfinite(s.volume)&&s.volume>=0&&s.volume<=1&&std::isfinite(s.minDistance)&&s.minDistance>0&&std::isfinite(s.maxDistance)&&s.maxDistance>=s.minDistance&&s.maxDistance<=1e6f&&std::isfinite(s.rolloff)&&s.rolloff>=0&&s.rolloff<=16;}
void configure(ma_sound&sound,const SpatialSound&s){
    ma_sound_set_position(&sound,s.position.x,s.position.y,s.position.z);ma_sound_set_velocity(&sound,s.velocity.x,s.velocity.y,s.velocity.z);
    ma_sound_set_volume(&sound,s.volume);ma_sound_set_looping(&sound,s.looping?MA_TRUE:MA_FALSE);
    ma_sound_set_attenuation_model(&sound,ma_attenuation_model_inverse);ma_sound_set_min_distance(&sound,s.minDistance);ma_sound_set_max_distance(&sound,s.maxDistance);ma_sound_set_rolloff(&sound,s.rolloff);
}
}

struct AudioSystem::Impl {
    struct Cue {
        std::vector<float> samples;
        ma_audio_buffer buffer{};
        ma_sound sound{};
        bool bufferReady=false,soundReady=false;
    };
    ma_engine engine{};
    bool ready=false,device=false;
    struct Voice{ma_sound sound{};bool ready=false;~Voice(){if(ready)ma_sound_uninit(&sound);}};
    std::map<AudioVoice,std::unique_ptr<Voice>> voices;AudioVoice nextVoice=1;bool paused=false;
    Cue click,success;
    struct Music{ma_sound sound{};bool ready=false;std::string path;float volume=1;~Music(){if(ready)ma_sound_uninit(&sound);}};
    // The engine volume (master) is kept low for the built-in cues and the scene voices;
    // music plays at the volume the project asks for, so its gain undoes the master.
    float master=.25f;
    float musicGain(float volume)const{return master>0?volume/master:0.f;}
    void applyMusicVolumes(){for(auto&m:music)if(m)ma_sound_set_volume(&m->sound,musicGain(m->volume));}
    std::unique_ptr<Music> music[MusicChannels];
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
    p.ready=true;p.device=device;p.paused=false;p.master=.25f;ma_engine_set_volume(&p.engine,p.master);
    if(!p.initCue(p.click,880,.06f,false)||!p.initCue(p.success,660,.35f,true)){shutdown();return false;}
    std::printf("[audio] %s ready: 48 kHz stereo\n",device?"WASAPI":"offline mixer");return true;
}
void AudioSystem::shutdown() {
    auto& p=*impl_;if(!p.ready)return;
    ma_engine_stop(&p.engine);p.voices.clear();for(auto&m:p.music)m.reset();p.paused=false;p.release(p.click);p.release(p.success);ma_engine_uninit(&p.engine);p.ready=false;
}
bool AudioSystem::active()const{return impl_->ready;}
void AudioSystem::setVolume(float volume){if(active()&&std::isfinite(volume)){impl_->master=std::clamp(volume,0.0f,1.0f);ma_engine_set_volume(&impl_->engine,impl_->master);impl_->applyMusicVolumes();}}
void AudioSystem::playClick(){impl_->play(impl_->click);}
void AudioSystem::playSuccess(){impl_->play(impl_->success);}
bool AudioSystem::playFile(const std::string& path){return active()&&ma_engine_play_sound(&impl_->engine,path.c_str(),nullptr)==MA_SUCCESS;}
bool AudioSystem::render(float* frames,uint32_t count){if(!active()||impl_->device||!frames)return false;if(impl_->paused){std::fill_n(frames,size_t(count)*2,0.f);return true;}bool ok=ma_engine_read_pcm_frames(&impl_->engine,frames,count,nullptr)==MA_SUCCESS;collectVoices();return ok;}
bool AudioSystem::setListener(const AudioListener&listener){
    if(!active()||!validVector(listener.position)||!validVector(listener.forward)||!validVector(listener.up)||!validVector(listener.velocity)||length(listener.forward)<1e-5f||length(cross(listener.forward,listener.up))<1e-5f)return false;
    auto forward=normalize(listener.forward),up=normalize(cross(normalize(cross(forward,listener.up)),forward));auto&engine=impl_->engine;
    ma_engine_listener_set_position(&engine,0,listener.position.x,listener.position.y,listener.position.z);ma_engine_listener_set_direction(&engine,0,forward.x,forward.y,forward.z);ma_engine_listener_set_world_up(&engine,0,up.x,up.y,up.z);ma_engine_listener_set_velocity(&engine,0,listener.velocity.x,listener.velocity.y,listener.velocity.z);return true;
}
AudioVoice AudioSystem::playSpatialFile(const std::string&path,const SpatialSound&settings){
    if(!active()||!validSound(settings)||path.empty()||path.find('\0')!=std::string::npos||!impl_->nextVoice)return 0;
    collectVoices();if(impl_->voices.size()>=128)return 0;auto voice=std::make_unique<Impl::Voice>();ma_result result;
    try{
#ifdef _WIN32
        auto filename=std::filesystem::u8path(path);result=ma_sound_init_from_file_w(&impl_->engine,filename.c_str(),MA_SOUND_FLAG_DECODE,nullptr,nullptr,&voice->sound);
#else
        result=ma_sound_init_from_file(&impl_->engine,path.c_str(),MA_SOUND_FLAG_DECODE,nullptr,nullptr,&voice->sound);
#endif
    }catch(...){return 0;}
    if(result!=MA_SUCCESS)return 0;voice->ready=true;configure(voice->sound,settings);if(ma_sound_start(&voice->sound)!=MA_SUCCESS)return 0;
    auto id=impl_->nextVoice++;impl_->voices.emplace(id,std::move(voice));return id;
}
bool AudioSystem::updateSpatial(AudioVoice id,const SpatialSound&settings){if(!active()||!validSound(settings))return false;auto found=impl_->voices.find(id);if(found==impl_->voices.end())return false;configure(found->second->sound,settings);return true;}
bool AudioSystem::voicePlaying(AudioVoice id)const{auto found=impl_->voices.find(id);return active()&&found!=impl_->voices.end()&&ma_sound_is_playing(&found->second->sound);}
bool AudioSystem::stopVoice(AudioVoice id){return impl_->voices.erase(id)!=0;}
void AudioSystem::stopAllSpatial(){impl_->voices.clear();}
void AudioSystem::collectVoices(){for(auto i=impl_->voices.begin();i!=impl_->voices.end();)if(ma_sound_at_end(&i->second->sound))i=impl_->voices.erase(i);else ++i;}
bool AudioSystem::playMusic(const std::string&path,float volume,bool looping,float fade,unsigned channel){
    if(!active()||channel>=MusicChannels||path.empty()||path.find('\0')!=std::string::npos||!std::isfinite(volume)||!std::isfinite(fade))return false;
    volume=std::clamp(volume,0.f,1.f);
    auto&m=impl_->music[channel];
    if(m&&m->path==path&&ma_sound_is_playing(&m->sound)){m->volume=volume;ma_sound_set_volume(&m->sound,impl_->musicGain(volume));ma_sound_set_looping(&m->sound,looping?MA_TRUE:MA_FALSE);return true;}
    // Streamed from disk on a device; the offline mixer runs faster than real time, so it
    // decodes up front instead of outrunning the streaming thread.
    auto next=std::make_unique<Impl::Music>();ma_result result;ma_uint32 flags=(impl_->device?MA_SOUND_FLAG_STREAM:MA_SOUND_FLAG_DECODE)|MA_SOUND_FLAG_NO_SPATIALIZATION;
    try{
#ifdef _WIN32
        auto filename=std::filesystem::u8path(path);result=ma_sound_init_from_file_w(&impl_->engine,filename.c_str(),flags,nullptr,nullptr,&next->sound);
#else
        result=ma_sound_init_from_file(&impl_->engine,path.c_str(),flags,nullptr,nullptr,&next->sound);
#endif
    }catch(...){return false;}
    if(result!=MA_SUCCESS)return false;
    next->ready=true;next->path=path;ma_sound_set_looping(&next->sound,looping?MA_TRUE:MA_FALSE);
    next->volume=volume;ma_sound_set_volume(&next->sound,impl_->musicGain(volume));
    if(fade>0)ma_sound_set_fade_in_milliseconds(&next->sound,0,1,ma_uint64(std::clamp(fade,0.f,10.f)*1000));   // the fader is its own gain stage
    if(ma_sound_start(&next->sound)!=MA_SUCCESS)return false;
    m=std::move(next);return true;
}
void AudioSystem::stopMusic(unsigned channel){if(channel<MusicChannels)impl_->music[channel].reset();}
bool AudioSystem::musicPlaying(unsigned channel)const{if(channel>=MusicChannels)return false;auto&m=impl_->music[channel];return active()&&m&&ma_sound_is_playing(&m->sound);}
const std::string& AudioSystem::musicPath(unsigned channel)const{static const std::string none;if(channel>=MusicChannels)return none;auto&m=impl_->music[channel];return m&&ma_sound_is_playing(&m->sound)?m->path:none;}
void AudioSystem::setMusicVolume(float volume,unsigned channel){if(channel>=MusicChannels)return;auto&m=impl_->music[channel];if(m&&std::isfinite(volume)){m->volume=std::clamp(volume,0.f,1.f);ma_sound_set_volume(&m->sound,impl_->musicGain(m->volume));}}
void AudioSystem::setPaused(bool value){if(!active()||value==impl_->paused)return;if(impl_->device&&(value?ma_engine_stop(&impl_->engine):ma_engine_start(&impl_->engine))!=MA_SUCCESS)return;impl_->paused=value;}
bool AudioSystem::paused()const{return impl_->paused;}

}
