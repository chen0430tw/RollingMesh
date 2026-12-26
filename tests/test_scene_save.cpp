#include "rme/scene/SceneFile.hpp"
#include "rme/game/SaveGame.hpp"
#include <filesystem>
#include <fstream>
#include <chrono>
#include <limits>
#include <cmath>
#include <cstdio>
using namespace rme;
namespace fs=std::filesystem;
int failures=0;
void check(bool ok,const char* name){std::printf("%s %s\n",ok?"PASS":"FAIL",name);if(!ok)++failures;}
std::string content(const fs::path& p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
int main(){
    auto folder=fs::temp_directory_path()/("rme_save_"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));fs::create_directory(folder);
    auto scenePath=folder/"scene.rmscene",gamePath=folder/"player.rmesave";
    {std::ofstream file(scenePath);file<<"spawn -2 4\nfloor 3\nbox 0 2 0 1 2 1 .2 .3 .4 solid\nmodel \"assets/name # one.obj\" 1 2 3 .1 .2 .3\nprop a.dff a.txd 1 2 3 .4 .5 solid\ngimi \"assets/character one.ini\" -3 4 2 90 solid\nactor \"cast/Shuji.glb\" -1.5 .5 1.72 160\ngoal 5 6\n";}
    SceneDocument a,b;
    check(readSceneDocument(scenePath.string(),a)&&a.items.size()==5,"all scene directives and quoted paths parse");
    check(a.items[1].asset=="assets/name # one.obj","quoted hash is not a comment");
    check(saveSceneDocument(scenePath.string(),a)&&readSceneDocument(scenePath.string(),b),"atomic scene replacement and reload");
    check(b.items.size()==5&&b.items[3].yawDegrees==90&&b.items[2].solid&&std::fabs(b.items[2].roughness-.5f)<1e-6f,"material/rotation/solid fields round trip");
    // 三渲二: an actor keeps its asset, its place on the floor, its height and which way it faces,
    // and never becomes level geometry — the viewer gives it a skinned renderer of its own.
    auto&actor=b.items[4];
    check(actor.type==SceneItemType::Actor&&actor.asset=="cast/Shuji.glb"&&actor.position.x==-1.5f&&actor.position.z==.5f&&
          std::fabs(actor.fit-1.72f)<1e-6f&&actor.yawDegrees==160,"actor round trips through save and load");
    {SceneDocument only;only.floorY=0;only.items.push_back(actor);Level empty;
     check(buildScene(only,empty)&&empty.renderMesh.triangles.empty()&&empty.props.empty()&&empty.colliders.empty(),
           "an actor adds no level geometry");}
    auto previous=content(scenePath);a.items[0].halfExtent.x=-1;
    check(!saveSceneDocument(scenePath.string(),a)&&content(scenePath)==previous,"invalid scene cannot overwrite prior file");
    {std::ofstream f(scenePath);f<<"floor 7\nbox broken\n";}
    float oldFloor=b.floorY;
    check(!readSceneDocument(scenePath.string(),b)&&b.floorY==oldFloor,"malformed scene load is transactional");
    SceneDocument simple;simple.floorY=3;simple.spawn={1,2};simple.items.push_back({});Level level;
    check(buildScene(simple,level)&&std::fabs(level.spawn.y-4.6f)<1e-5f&&!level.hasGoal,"build uses final floor and explicitly absent goal");
    simple.hasGoal=true;simple.goal={5,6};check(buildScene(simple,level)&&level.hasGoal&&level.renderMesh.triangles.size()==24,"goal geometry and trigger rebuilt");
    SaveGame game;game.scene="scenes/test scene.rmscene";game.player.position={1,2,3};game.player.yaw=.7f;game.player.pitch=-.2f;game.player.fly=false;game.won=true;game.animation=2;
    check(saveGame(gamePath.string(),game),"game save writes");SaveGame loaded;
    check(loadGame(gamePath.string(),loaded)&&loaded.scene==game.scene&&loaded.player.position.z==3&&loaded.won&&!loaded.player.fly&&loaded.animation==2,"game state round trip");
    previous=content(gamePath);game.player.position.x=std::numeric_limits<float>::quiet_NaN();
    check(!saveGame(gamePath.string(),game)&&content(gamePath)==previous,"non-finite save cannot replace valid data");
    {std::ofstream file(gamePath);file<<"RME_SAVE 99\n";}
    check(!loadGame(gamePath.string(),loaded)&&loaded.won,"unknown version rejected without mutating state");
    for(const auto& file:fs::directory_iterator(folder))fs::remove(file.path());fs::remove(folder);
    return failures?1:0;
}
