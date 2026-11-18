#include "rme/editor/GameExport.hpp"
#include "rme/runtime/LaunchConfig.hpp"
#include "rme/net/Network.hpp"
#include <chrono>
#include <iostream>
#include <fstream>
namespace fs=std::filesystem;
void check(bool value,const char*message){if(!value)throw std::runtime_error(message);std::cout<<"PASS "<<message<<'\n';}
template<class F>void rejects(F function,const char*message){bool rejected=false;try{function();}catch(const std::exception&){rejected=true;}check(rejected,message);}
void write(const fs::path&file,const std::string&text){fs::create_directories(file.parent_path());std::ofstream stream(file,std::ios::binary);stream<<text;}
std::string read(const fs::path&file){std::ifstream stream(file,std::ios::binary);return {std::istreambuf_iterator<char>(stream),{}};}
int main(){try{
    using namespace rme;using namespace rme::editor;
    auto directory=fs::temp_directory_path()/("rme_export_test_"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));fs::create_directories(directory);
    auto launch=directory/"Game.rmerun";runtime::writeLaunch(launch,{"--runtime","--project=content/中文 项目.rmeproj","--connect=127.0.0.1:7777"});auto arguments=runtime::readLaunch(launch);
    check(arguments.size()==3&&arguments[1]=="--project="+utf8(directory/fromUtf8("content/中文 项目.rmeproj")),"runtime asset arguments resolve beside the executable, including Unicode/spaces");
    write(directory/"bad.rmerun","RME_LAUNCH 99\n");rejects([&]{runtime::readLaunch(directory/"bad.rmerun");},"unsupported launch config is rejected");
    exporting::Options options;options.build=RME_EXPORT_BUILD;options.source=RME_SOURCE_DIR;options.name="测试游戏";options.output=directory/"Windows";options.archive=true;
    for(auto target:{"android","ios","xbox","playstation","switch"}){auto blocked=options;blocked.target=target;blocked.output=directory/target;rejects([&]{exporting::game({},blocked);},"missing mobile/console adapters cannot produce misleading successful exports");check(!fs::exists(blocked.output),"blocked platform does not create an artifact directory");}
    Project workspace(utf8(directory/"Workspace"));auto root=fs::u8path(workspace.root());
    auto model=root/fromUtf8("模型.obj"),material=root/fromUtf8("材料.mtl"),texture=root/fromUtf8("贴图.bmp");
    write(model,"mtllib \"材料.mtl\"\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");write(material,"newmtl surface\nmap_Kd \"贴图.bmp\"\n");
    std::string bmp(58,'\0');bmp[0]='B';bmp[1]='M';bmp[2]=58;bmp[10]=54;bmp[14]=40;bmp[18]=1;bmp[22]=1;bmp[26]=1;bmp[28]=24;bmp[34]=4;bmp[54]=char(200);bmp[55]=char(100);bmp[56]=char(50);write(texture,bmp);
    auto external=root/"gltf/mesh.gltf";write(external,"{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"byteLength\":4,\"uri\":\"mesh.bin\"}],\"images\":[{\"uri\":\"../贴图.bmp\"}]}");write(root/"gltf/mesh.bin",std::string(4,'\0'));workspace.import(utf8(external));
    write(root/"gimi/character.ini","[ResourcePosition]\nfilename = mesh.buf\ninclude = extra.ini\n");write(root/"gimi/mesh.buf","buffer");write(root/"gimi/extra.ini","[ResourceTexture]\nfilename = ../贴图.bmp\n");workspace.import(utf8(root/"gimi/character.ini"));
    SceneDocument scene;SceneItem floor;floor.position={0,-.25f,0};floor.halfExtent={20,.25f,20};scene.items.push_back(floor);SceneItem mesh;mesh.type=SceneItemType::Model;mesh.asset=utf8(model);scene.items.push_back(mesh);
    ProjectDocument project;project.root=workspace.root();project.scene=utf8(root/"main.rmscene");project.character=std::string(RME_EXPORT_BUILD)+"/sample_content/assets/robot.glb";project.timeScale=0;
    check(saveSceneDocument(project.scene,scene),"fixture scene saves");Object object;object.id=42;object.source=utf8(model);object.localBounds={{-1,0,-1},{1,2,1}};object.placement.position={3,0,4};project.objects.push_back(object);
    exporting::game(project,options);auto cooked=readProject(utf8(options.output/"content/game.rmeproj"));
    check(fs::is_regular_file(fs::u8path(cooked.character))&&fs::is_regular_file(fs::u8path(cooked.objects[0].source)),"cooked project references its own relocated character and model");
    auto cookedModel=fs::u8path(cooked.objects[0].source);check(fs::is_regular_file(cookedModel.parent_path()/material.filename())&&fs::is_regular_file(cookedModel.parent_path()/texture.filename()),"OBJ material and texture dependencies are retained together");
    bool externalBuffer=false;for(auto&entry:fs::recursive_directory_iterator(options.output/"content"))if(entry.path().filename()=="mesh.bin")externalBuffer=true;check(externalBuffer,"external glTF buffer and image references are collected");
    bool gimiBuffer=false;for(auto&entry:fs::recursive_directory_iterator(options.output/"content"))if(entry.path().filename()=="mesh.buf")gimiBuffer=true;check(gimiBuffer,"GIMI buffers, textures and recursive INI includes are retained");
    SceneDocument cookedScene;check(readSceneDocument(cooked.scene,cookedScene)&&cookedScene.assetRoot==".."&&fs::is_regular_file(fs::u8path(cookedScene.items[1].asset)),"cooked scene assets resolve relative to their scene file, independent of the editor working directory");
    auto network=net::loadWorld(utf8(options.output/"content/scenes/network.rmscene"));check(network.maxX>19&&network.boxes.size()==1&&network.boxes[0].mn.x==2,"network collision cook preserves edited placements and map bounds");
    check(fs::is_regular_file(fs::path(options.output.native()+L".zip")),"shareable ZIP is produced beside the EXE directory");auto before=read(options.output/"manifest.json");rejects([&]{exporting::game(project,options);},"existing exports are never overwritten");check(read(options.output/"manifest.json")==before,"rejected export preserves the previous package");
    write(material,"newmtl surface\nmap_Kd missing.bmp\n");options.output=directory/"MissingTexture";rejects([&]{exporting::game(project,options);},"missing transitive texture dependency fails export");check(!fs::exists(options.output),"failed dependency validation publishes no partial game");
    std::cout<<"Export fixtures retained at "<<utf8(directory)<<'\n';return 0;
}catch(const std::exception&error){std::cerr<<error.what()<<'\n';return 1;}}
