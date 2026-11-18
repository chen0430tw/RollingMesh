#include "rme/script/MonoHost.hpp"
#include "rme/script/GameplayApi.hpp"
#include <cstdio>
#include <stdexcept>
int main(){using namespace rme;script::GameplayApi api;int sounds=0;api.playSound=[&](const script::SoundRequest&request){if(request.path!="fixture.wav"||request.position.x!=1||request.volume!=.5f)throw std::runtime_error("invalid sound request");++sounds;return true;};Vec3 position{0,1,2};api.objects=[](){return std::vector<uint64_t>{42};};api.position=[&](uint64_t id)->std::optional<Vec3>{if(id!=42)return {};return position;};api.apply=[&](std::span<const script::SceneCommand>commands){auto candidate=position;for(auto&c:commands){if(c.id!=42||c.kind!=script::SceneCommand::Kind::Position)throw std::runtime_error("invalid command");candidate=c.position;}position=candidate;};
    try{script::MonoHost host(api,RME_GAMEPLAY_SCRIPT);host.update(0,.016f);if(position.x!=1||sounds!=1)throw std::runtime_error("scene transform did not commit");bool rejected=false;try{host.update(1,.016f);}catch(const std::runtime_error&){rejected=true;}if(!rejected||position.x!=1||sounds!=1)throw std::runtime_error("failed script leaked partial scene edit");std::printf("PASS general C# scene API and exception transaction isolation\n");return 0;}catch(const std::exception&e){std::fprintf(stderr,"%s\n",e.what());return 1;}
}
