#include "rme/scene/SceneFile.hpp"
#include "rme/asset/AssetImport.hpp"
#include <fstream>
#include <sstream>
#include <cstdio>
#include <iomanip>
#include <limits>
#include <cmath>
#include <filesystem>
#include "rme/io/AtomicFile.hpp"

namespace rme {

namespace {
bool finite(Vec3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
bool valid(const SceneDocument& scene) {
    if(!std::isfinite(scene.floorY)||!std::isfinite(scene.spawn.x)||!std::isfinite(scene.spawn.y)||
       !std::isfinite(scene.goal.x)||!std::isfinite(scene.goal.y)||!finite(scene.light))return false;
    if(scene.hasBounds){for(auto value:scene.bounds)if(!std::isfinite(value)||std::abs(value)>1e6f)return false;if(scene.bounds[1]-scene.bounds[0]<1||scene.bounds[3]-scene.bounds[2]<1)return false;}
    for(const auto& item:scene.items) {
        if(!finite(item.position)||!finite(item.halfExtent)||!std::isfinite(item.color.r)||!std::isfinite(item.color.g)||
           !std::isfinite(item.color.b)||!std::isfinite(item.fit)||!std::isfinite(item.yawDegrees)||
           !std::isfinite(item.metallic)||!std::isfinite(item.roughness))return false;
        if(item.type==SceneItemType::Box) {if(item.halfExtent.x<=0||item.halfExtent.y<=0||item.halfExtent.z<=0)return false;}
        else if(item.asset.empty()||item.fit<=0)return false;
        if(item.metallic<0||item.metallic>1||item.roughness<0||item.roughness>1)return false;
    }
    return true;
}
std::string uncomment(std::string line) {
    bool quoted=false,escaped=false;
    for(size_t i=0;i<line.size();++i) {
        char c=line[i];if(quoted && c=='\\' && !escaped){escaped=true;continue;}
        if(c=='"'&&!escaped)quoted=!quoted;
        if(c=='#'&&!quoted){line.erase(i);break;}
        escaped=false;
    }
    return line;
}
void flag(std::istringstream& row,bool& solid) {
    std::string word;if(row>>word) { if(word=="solid")solid=true;else row.setstate(std::ios::failbit); }
    else if(row.eof())row.clear();
}
}
bool readSceneDocument(const std::string& path,SceneDocument& out) {
    std::ifstream file(std::filesystem::u8path(path));if(!file)return false;
    SceneDocument scene;std::string line;size_t number=0;
    while(std::getline(file,line)) {
        ++number;
        if(number==1 && line.rfind("\xEF\xBB\xBF",0)==0)line.erase(0,3);
        std::istringstream row(uncomment(line));std::string command;if(!(row>>command))continue;
        if(command=="floor")row>>scene.floorY;
        else if(command=="asset_root")row>>std::quoted(scene.assetRoot);
        else if(command=="spawn")row>>scene.spawn.x>>scene.spawn.y;
        else if(command=="bounds"){for(auto&value:scene.bounds)row>>value;scene.hasBounds=true;}
        else if(command=="light"){row>>scene.light.x>>scene.light.y>>scene.light.z;scene.hasLight=true;}
        else if(command=="goal"){row>>scene.goal.x>>scene.goal.y;scene.hasGoal=true;}
        else {
            SceneItem item;
            if(command=="box") {
                item.type=SceneItemType::Box;
                row>>item.position.x>>item.position.y>>item.position.z>>item.halfExtent.x>>item.halfExtent.y>>item.halfExtent.z>>item.color.r>>item.color.g>>item.color.b;
            } else if(command=="model") {
                item.type=SceneItemType::Model;
                row>>std::quoted(item.asset)>>item.position.x>>item.position.z>>item.fit>>item.color.r>>item.color.g>>item.color.b;
            } else if(command=="prop") {
                item.type=SceneItemType::Prop;
                row>>std::quoted(item.asset)>>std::quoted(item.texture)>>item.position.x>>item.position.z>>item.fit>>item.metallic>>item.roughness;
            } else if(command=="actor") {
                item.type=SceneItemType::Actor;
                row>>std::quoted(item.asset)>>item.position.x>>item.position.z>>item.fit>>item.yawDegrees;
            } else if(command=="gimi") {
                item.type=SceneItemType::Gimi;
                row>>std::quoted(item.asset)>>item.position.x>>item.position.z>>item.fit>>item.yawDegrees;
            } else row.setstate(std::ios::failbit);
            if(row)flag(row,item.solid);
            scene.items.push_back(item);
        }
        if(!row || (row>>std::ws,!row.eof())) {
            std::printf("[scene] malformed directive at %s:%zu\n",path.c_str(),number);return false;
        }
    }
    if(file.bad()||!valid(scene))return false;
    if(!scene.assetRoot.empty())try{
        auto base=(std::filesystem::absolute(std::filesystem::u8path(path)).parent_path()/std::filesystem::u8path(scene.assetRoot)).lexically_normal();
        auto resolve=[&](std::string&value){if(value.empty())return;auto file=std::filesystem::u8path(value);if(file.is_relative()){auto encoded=(base/file).lexically_normal().generic_u8string();value.assign(reinterpret_cast<const char*>(encoded.data()),encoded.size());}};
        for(auto&item:scene.items){resolve(item.asset);resolve(item.texture);}
    }catch(const std::exception&){return false;}
    out=std::move(scene);return true;
}
bool saveSceneDocument(const std::string& path,const SceneDocument& scene) {
    if(!valid(scene))return false;
    std::ostringstream text;text<<std::setprecision(std::numeric_limits<float>::max_digits10);
    text<<"# RME scene v1; canonical editable representation\nfloor "<<scene.floorY<<"\nspawn "<<scene.spawn.x<<' '<<scene.spawn.y<<'\n';
    if(!scene.assetRoot.empty())text<<"asset_root "<<std::quoted(scene.assetRoot)<<'\n';
    if(scene.hasBounds){text<<"bounds";for(auto value:scene.bounds)text<<' '<<value;text<<'\n';}
    if(scene.hasLight)text<<"light "<<scene.light.x<<' '<<scene.light.y<<' '<<scene.light.z<<'\n';
    for(const auto& item:scene.items) {
        if(item.type==SceneItemType::Box)
            text<<"box "<<item.position.x<<' '<<item.position.y<<' '<<item.position.z<<' '<<item.halfExtent.x<<' '<<item.halfExtent.y<<' '<<item.halfExtent.z<<' '<<item.color.r<<' '<<item.color.g<<' '<<item.color.b;
        else {
            text<<(item.type==SceneItemType::Model?"model ":item.type==SceneItemType::Prop?"prop ":item.type==SceneItemType::Actor?"actor ":"gimi ")<<std::quoted(item.asset)<<' ';
            if(item.type==SceneItemType::Prop)text<<std::quoted(item.texture)<<' ';
            text<<item.position.x<<' '<<item.position.z<<' '<<item.fit;
            if(item.type==SceneItemType::Model)text<<' '<<item.color.r<<' '<<item.color.g<<' '<<item.color.b;
            if(item.type==SceneItemType::Prop)text<<' '<<item.metallic<<' '<<item.roughness;
            if(item.type==SceneItemType::Gimi||item.type==SceneItemType::Actor)text<<' '<<item.yawDegrees;
        }
        if(item.solid)text<<" solid";text<<'\n';
    }
    if(scene.hasGoal)text<<"goal "<<scene.goal.x<<' '<<scene.goal.y<<'\n';
    return writeTextAtomically(path,text.str());
}
bool buildScene(const SceneDocument& scene,Level& out) {
    if(!valid(scene))return false;
    Level level;level.floorY=scene.floorY;level.spawn={scene.spawn.x,scene.floorY+1.6f,scene.spawn.y};
    level.hasLight=scene.hasLight;level.lightPos=scene.light;level.hasGoal=scene.hasGoal;
    for(const auto& item:scene.items) {
        if(item.type==SceneItemType::Box) {
            appendBox(level.renderMesh,item.position,item.halfExtent,item.color);
            if(item.solid)level.colliders.push_back({item.position-item.halfExtent,item.position+item.halfExtent});
        } else if(item.type==SceneItemType::Actor) {
            continue; // 三渲二 actors are skinned figures, not level geometry
        } else if(item.type==SceneItemType::Model) {
            Mesh mesh=loadModelAsset(item.asset);
            if(mesh.vertices.empty()){std::printf("[scene] model missing/empty: %s\n",item.asset.c_str());continue;}
            auto bounds=appendModelOnFloor(level.renderMesh,mesh,{item.position.x,scene.floorY,item.position.z},item.fit,item.color);
            if(item.solid)level.colliders.push_back(bounds);
        } else {
            Level::PropPlacement prop;prop.dff=item.asset;prop.txd=item.texture;
            prop.pos={item.position.x,scene.floorY,item.position.z};prop.fit=item.fit;prop.solid=item.solid;
            prop.metallic=item.metallic;prop.roughness=item.roughness;prop.gimi=item.type==SceneItemType::Gimi;
            prop.yaw=item.yawDegrees*3.14159265f/180.0f;if(prop.gimi)prop.roughness=.85f;
            level.props.push_back(prop);
        }
    }
    if(scene.hasGoal) {
        Vec3 center{scene.goal.x,scene.floorY+.04f,scene.goal.y};
        appendBox(level.renderMesh,center,{1.2f,.04f,1.2f},{.2f,.95f,.4f});
        level.goal={{center.x-1.2f,scene.floorY,center.z-1.2f},{center.x+1.2f,scene.floorY+2.4f,center.z+1.2f}};
        level.goalCenter={center.x,scene.floorY+1.2f,center.z};
    }
    out=std::move(level);return true;
}
bool loadScene(const std::string& path,Level& out) {
    SceneDocument document;if(!readSceneDocument(path,document))return false;
    return buildScene(document,out);
}
} // namespace rme
