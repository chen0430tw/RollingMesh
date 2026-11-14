#include "rme/game/SaveGame.hpp"
#include "rme/io/AtomicFile.hpp"
#include <fstream>
#include <sstream>
#include <iomanip>
#include <limits>
#include <filesystem>
#include <cmath>
namespace rme {
namespace {
bool valid(const SaveGame& state) {
    auto& p=state.player;
    return !state.scene.empty()&&state.animation>=0&&std::isfinite(p.position.x)&&std::isfinite(p.position.y)&&
        std::isfinite(p.position.z)&&std::isfinite(p.yaw)&&std::isfinite(p.pitch)&&p.pitch>=-1.5f&&p.pitch<=1.5f;
}
}
bool saveGame(const std::string& path,const SaveGame& state) {
    if(!valid(state))return false;
    std::ostringstream text;text<<std::setprecision(std::numeric_limits<float>::max_digits10);
    const auto& p=state.player;
    text<<"RME_SAVE 1\nscene "<<std::quoted(state.scene)<<"\nposition "<<p.position.x<<' '<<p.position.y<<' '<<p.position.z
        <<"\nlook "<<p.yaw<<' '<<p.pitch<<"\nflags "<<p.fly<<' '<<state.thirdPerson<<' '<<state.won
        <<"\nanimation "<<state.animation<<'\n';
    return writeTextAtomically(path,text.str());
}
bool loadGame(const std::string& path,SaveGame& out) {
    std::ifstream file(std::filesystem::u8path(path));if(!file)return false;
    SaveGame state;std::string tag;int version=0;
    if(!(file>>tag>>version)||tag!="RME_SAVE"||version!=1)return false;
    if(!(file>>tag>>std::quoted(state.scene))||tag!="scene")return false;
    if(!(file>>tag>>state.player.position.x>>state.player.position.y>>state.player.position.z)||tag!="position")return false;
    if(!(file>>tag>>state.player.yaw>>state.player.pitch)||tag!="look")return false;
    if(!(file>>tag>>state.player.fly>>state.thirdPerson>>state.won)||tag!="flags")return false;
    if(!(file>>tag>>state.animation)||tag!="animation"||!valid(state))return false;
    if(file>>tag)return false;
    out=std::move(state);return true;
}
}
