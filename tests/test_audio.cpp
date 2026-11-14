#include "rme/audio/Audio.hpp"
#include <vector>
#include <cmath>
#include <cstdio>
#include <algorithm>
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
    audio.shutdown();check(!audio.active()&&!audio.render(pcm.data(),64),"shutdown releases engine and rejects render");
    check(audio.initialize(false),"audio can initialize again after shutdown");
    return failures?1:0;
}
