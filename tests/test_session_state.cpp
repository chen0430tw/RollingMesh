#include "rme/runtime/SessionState.hpp"
#include <filesystem>
#include <fstream>
#include <cstdio>
int main(){using namespace rme::runtime;int errors=0;auto check=[&](bool b,const char*n){std::printf("%s %s\n",b?"PASS":"FAIL",n);errors+=!b;};
    auto path=std::filesystem::temp_directory_path()/"rme_session_test.rmegame";SessionState state;state.scene="场景 with spaces.rmscene";state.sceneSignature=123;state.character="角色.glb";state.player={1,2,3};state.yaw=.75f;state.worldTime=12.5;state.objects={{42,{4,5,6},.2f}};saveSession(path.string(),state);auto loaded=loadSession(path.string());check(loaded.scene==state.scene&&loaded.character==state.character&&loaded.player.y==2&&loaded.objects.at(0).id==42&&loaded.worldTime==12.5&&loaded.sceneSignature==123,"Unicode session and stable object IDs round trip");
    state.objects.push_back(state.objects[0]);bool rejected=false;try{saveSession(path.string(),state);}catch(...){rejected=true;}check(rejected&&loadSession(path.string()).objects.size()==1,"invalid save preserves previous valid session");
    {std::ofstream file(path,std::ios::app);file<<"garbage";}rejected=false;try{loadSession(path.string());}catch(...){rejected=true;}check(rejected,"trailing session data rejected");std::filesystem::remove(path);return errors?1:0;
}
