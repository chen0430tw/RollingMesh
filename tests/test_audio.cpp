#include "rme/audio/Audio.hpp"
#include <vector>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <chrono>
int main(){
    int failures=0;auto check=[&](bool ok,const char* name){std::printf("%s %s\n",ok?"PASS":"FAIL",name);if(!ok)++failures;};
    rme::AudioSystem audio;
    check(audio.initialize(false),"offline audio initializes without device");
    std::vector<float> pcm(48000*2,0);
    check(audio.render(pcm.data(),512),"silent render succeeds");
    check(std::all_of(pcm.begin(),pcm.begin()+1024,[](float v){return v==0;}),"idle engine outputs silence");
    audio.playClick();audio.playSuccess();check(audio.render(pcm.data(),24000),"multiple cues mix");
    float peak=0;bool finite=true;for(size_t i=0;i<48000;++i){finite&=std::isfinite(pcm[i]);peak=std::max(peak,std::fabs(pcm[i]));}
    check(finite&&peak>.001f&&peak<.2f,"mixed PCM is finite, nonzero and within volume budget");
    audio.setVolume(0);audio.playClick();check(audio.render(pcm.data(),4096),"muted render succeeds");
    peak=0;for(size_t i=0;i<8192;++i)peak=std::max(peak,std::fabs(pcm[i]));
    check(peak<1e-6f,"master mute produces silence");
    check(!audio.playFile("rme_missing_audio_fixture.wav"),"missing audio file fails cleanly");
    // Render actual miniaudio spatialization into PCM; no audio device is required.
    auto fixture=std::filesystem::temp_directory_path()/("rme_audio_"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(fixture);fixture/=std::filesystem::path(u8"\u7a7a\u95f4\u58f0\u97f3.wav");
    {
        std::ofstream file(fixture,std::ios::binary);auto u16=[&](uint16_t v){file.put(char(v));file.put(char(v>>8));};auto u32=[&](uint32_t v){for(int i=0;i<4;++i)file.put(char(v>>(i*8)));};
        file.write("RIFF",4);u32(36+48000);file.write("WAVEfmt ",8);u32(16);u16(1);u16(1);u32(48000);u32(96000);u16(2);u16(16);file.write("data",4);u32(48000);
        for(int i=0;i<24000;++i)u16(uint16_t(int16_t(std::sin(i*6.283185307*440/48000)*12000)));
    }
    auto encoded=fixture.u8string();std::string path(reinterpret_cast<const char*>(encoded.data()),encoded.size());
    audio.setVolume(1);check(audio.setListener({}),"spatial listener initializes with right-handed camera axes");
    auto measure=[&](rme::Vec3 position){rme::SpatialSound sound;sound.position=position;sound.looping=true;auto voice=audio.playSpatialFile(path,sound);check(voice!=0,"UTF-8 spatial WAV loads");audio.render(pcm.data(),8192);double left=0,right=0;for(size_t i=256;i<8192;++i){left+=double(pcm[i*2])*pcm[i*2];right+=double(pcm[i*2+1])*pcm[i*2+1];}audio.stopVoice(voice);return std::pair{left,right};};
    auto left=measure({-3,0,-1}),right=measure({3,0,-1});
    check(left.first>left.second*1.2&&right.second>right.first*1.2,"actual spatial mixer pans left and right emitters to corresponding channels");
    auto near=measure({0,0,-1}),far=measure({0,0,-10});
    check(near.first+near.second>(far.first+far.second)*20,"actual spatial mixer attenuates distant emitters");
    rme::AudioListener rotated;rotated.forward={0,0,1};check(audio.setListener(rotated),"listener can rotate with the camera");auto turned=measure({3,0,-1});
    check(turned.first>turned.second*1.2,"listener rotation reverses spatial pan");
    auto invalid=rotated;invalid.up=invalid.forward;check(!audio.setListener(invalid),"parallel listener axes are rejected");
    rme::SpatialSound settings;settings.looping=true;settings.position={0,0,-2};auto voice=audio.playSpatialFile(path,settings);check(voice&&audio.voicePlaying(voice),"spatial voice has a live persistent handle");
    settings.volume=0;check(audio.updateSpatial(voice,settings),"live spatial parameters update by handle");audio.render(pcm.data(),8192);double energy=0;for(size_t i=1024;i<16384;++i)energy+=pcm[i]*pcm[i];check(energy<1e-8,"per-voice mute affects actual mixed PCM");
    settings.volume=1;audio.updateSpatial(voice,settings);audio.setPaused(true);audio.render(pcm.data(),4096);check(audio.paused()&&std::all_of(pcm.begin(),pcm.begin()+8192,[](float x){return x==0;}),"paused mixer outputs silence without consuming voice time");
    audio.setPaused(false);audio.render(pcm.data(),4096);energy=0;for(size_t i=0;i<8192;++i)energy+=pcm[i]*pcm[i];check(energy>.01&&audio.voicePlaying(voice),"paused spatial voice resumes instead of being discarded");
    settings.minDistance=-1;check(!audio.updateSpatial(voice,settings)&&!audio.playSpatialFile(path,settings),"invalid distance configuration is rejected without disturbing a live voice");
    check(audio.stopVoice(voice)&&!audio.voicePlaying(voice)&&!audio.stopVoice(voice),"stopped handles reject further use");
    auto old=audio.playSpatialFile(path);audio.render(pcm.data(),48000);audio.collectVoices();check(!audio.voicePlaying(old),"completed one-shot voices are reclaimed");
    auto fresh=audio.playSpatialFile(path);check(fresh&&fresh!=old,"voice IDs are not reused after natural completion");audio.stopAllSpatial();check(!audio.voicePlaying(fresh),"scene stop releases all spatial voices");
    // Background music: streamed, looping, untouched by stopAllSpatial, replaced or stopped on request.
    auto energyOf=[&](size_t frames){double e=0;for(size_t i=0;i<frames*2;++i)e+=double(pcm[i])*pcm[i];return e;};
    check(!audio.playMusic("rme_missing_music.wav"),"missing music file fails cleanly");
    check(audio.playMusic(path,1,true,0)&&audio.musicPlaying()&&audio.musicPath()==path,"music starts");
    for(int i=0;i<4;++i)audio.render(pcm.data(),24000);
    check(audio.musicPlaying()&&energyOf(24000)>.01,"looping music keeps playing past the end of the file");
    audio.stopAllSpatial();audio.render(pcm.data(),4096);check(audio.musicPlaying()&&energyOf(4096)>.001,"stopping scene voices leaves the music");
    check(audio.playMusic(path,.5f,true)&&audio.musicPlaying(),"the same track only takes the new volume");
    audio.setMusicVolume(0);audio.render(pcm.data(),4096);check(energyOf(4096)<1e-8,"music volume reaches the mix");
    // Music keeps its own level under a low master volume; master 0 still mutes everything.
    audio.setMusicVolume(1);audio.setVolume(.25f);audio.render(pcm.data(),4096);double quietMaster=energyOf(4096);
    audio.setVolume(1);audio.render(pcm.data(),4096);double fullMaster=energyOf(4096);
    check(quietMaster>fullMaster*.8&&quietMaster<fullMaster*1.25,"music level does not drop with the master volume");
    audio.setVolume(0);audio.render(pcm.data(),4096);check(energyOf(4096)<1e-8,"master volume 0 mutes the music too");audio.setVolume(1);
    audio.stopMusic();audio.render(pcm.data(),4096);check(!audio.musicPlaying()&&audio.musicPath().empty()&&energyOf(4096)<1e-8,"stopped music is silent");
    // A second channel for ambience runs beside the music with its own volume.
    check(audio.playMusic(path,1,true,0,rme::AudioSystem::MusicBgm)&&audio.playMusic(path,.5f,true,0,rme::AudioSystem::MusicAmbient)&&audio.musicPlaying(rme::AudioSystem::MusicAmbient),"ambient channel plays beside the music");
    audio.stopMusic(rme::AudioSystem::MusicBgm);audio.render(pcm.data(),4096);check(!audio.musicPlaying()&&audio.musicPlaying(rme::AudioSystem::MusicAmbient)&&energyOf(4096)>.001,"stopping the music leaves the ambience");
    audio.stopMusic(rme::AudioSystem::MusicAmbient);check(!audio.playMusic(path,1,true,0,7),"unknown channel is rejected");
    check(audio.playMusic(path,1,false,0),"one-shot music");for(int i=0;i<4;++i)audio.render(pcm.data(),24000);check(!audio.musicPlaying(),"non-looping music ends");
    audio.shutdown();check(!audio.active()&&!audio.render(pcm.data(),64),"shutdown releases engine and rejects render");
    check(audio.initialize(false),"audio can initialize again after shutdown");
    return failures?1:0;
}
