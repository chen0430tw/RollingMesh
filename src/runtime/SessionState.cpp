#include "rme/runtime/SessionState.hpp"
#include "rme/io/AtomicFile.hpp"
#include <cmath>
#include <fstream>
#include <filesystem>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>
namespace rme::runtime {
namespace{bool valid(Vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z)&&std::abs(v.x)<1e6f&&std::abs(v.y)<1e6f&&std::abs(v.z)<1e6f;}}
void SessionState::validate()const{
    if(scene.empty()||scene.size()>32768||character.size()>32768||project.size()>32768||!sceneSignature||!valid(player)||!std::isfinite(yaw)||!std::isfinite(worldTime)||worldTime<0||objects.size()>100000)throw std::invalid_argument("invalid session state");
    std::set<ObjectId> ids;for(auto&o:objects)if(!o.id||!ids.insert(o.id).second||!valid(o.position)||!std::isfinite(o.yaw))throw std::invalid_argument("invalid saved object");
}
void saveSession(const std::string&path,const SessionState&state){state.validate();std::ostringstream out;out<<std::setprecision(17)<<"RME_SESSION 1\n"<<std::quoted(state.scene)<<'\n'<<std::quoted(state.character)<<'\n'<<std::quoted(state.project)<<'\n'<<state.player.x<<' '<<state.player.y<<' '<<state.player.z<<' '<<state.yaw<<' '<<state.worldTime<<' '<<state.sceneSignature<<'\n'<<state.objects.size()<<'\n';for(auto&o:state.objects)out<<o.id<<' '<<o.position.x<<' '<<o.position.y<<' '<<o.position.z<<' '<<o.yaw<<'\n';if(!writeTextAtomically(path,out.str()))throw std::runtime_error("cannot save runtime session: "+path);}
SessionState loadSession(const std::string&path){std::ifstream file(std::filesystem::u8path(path),std::ios::binary|std::ios::ate);if(!file||file.tellg()>16*1024*1024)throw std::runtime_error("missing or oversized session: "+path);file.seekg(0);std::string text((std::istreambuf_iterator<char>(file)),{});std::istringstream in(text);std::string magic;unsigned version=0;size_t count=0;SessionState s;
    if(!(in>>magic>>version)||magic!="RME_SESSION"||version!=1||!(in>>std::quoted(s.scene)>>std::quoted(s.character)>>std::quoted(s.project)>>s.player.x>>s.player.y>>s.player.z>>s.yaw>>s.worldTime>>s.sceneSignature>>count)||count>100000)throw std::runtime_error("invalid session header");
    s.objects.resize(count);for(auto&o:s.objects)if(!(in>>o.id>>o.position.x>>o.position.y>>o.position.z>>o.yaw))throw std::runtime_error("truncated session objects");std::string extra;if(in>>extra)throw std::runtime_error("trailing session data");s.validate();return s;
}
uint64_t sessionSourceSignature(const std::string&path){std::ifstream file(std::filesystem::u8path(path),std::ios::binary);if(!file)throw std::runtime_error("cannot fingerprint scene");uint64_t signature=14695981039346656037ull;char value;while(file.get(value)){signature^=static_cast<unsigned char>(value);signature*=1099511628211ull;}return signature?signature:1;}
}
