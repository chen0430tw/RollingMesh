#define NOMINMAX
#include "rme/editor/GameExport.hpp"
#include "rme/avg/Avg.hpp"
#include "rme/avg/Menu.hpp"
#include "rme/asset/FbxImport.hpp"
#include "rme/runtime/LaunchConfig.hpp"
#include "rme/net/Network.hpp"
#include "../../third_party/cgltf/cgltf.h"
#ifdef RME_EXPORT_MMD
#include "rme/mmd/MmdModel.hpp"
#endif
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cctype>
#include <cwctype>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
namespace rme::exporting {
namespace fs=std::filesystem;
using editor::utf8;using editor::fromUtf8;
namespace {
void require(bool value,const std::string&message){if(!value)throw std::runtime_error(message);}
std::string lower(std::string text){for(auto&c:text)c=char(std::tolower(static_cast<unsigned char>(c)));return text;}
fs::path canonicalPath(const fs::path&p){auto path=fs::weakly_canonical(fs::absolute(p));auto native=path.native();if(native.size()>1&&native[1]==L':')native[0]=wchar_t(std::towupper(native[0]));return fs::path(native);}
bool within(const fs::path&file,const fs::path&base){auto r=file.lexically_relative(base);return !r.empty()&&*r.begin()!=L".."&&!r.is_absolute();}
std::string text(const fs::path&file){require(fs::is_regular_file(file),"missing dependency: "+utf8(file));require(fs::file_size(file)<512ull*1024*1024,"dependency too large to inspect: "+utf8(file));std::ifstream stream(file,std::ios::binary);require(bool(stream),"cannot read dependency: "+utf8(file));return {std::istreambuf_iterator<char>(stream),{}};}
std::string json(const std::string&value){std::ostringstream out;out<<'"';for(unsigned char c:value){if(c=='"'||c=='\\')out<<'\\'<<char(c);else if(c<32)out<<"\\u00"<<std::hex<<std::setw(2)<<std::setfill('0')<<unsigned(c)<<std::dec;else out<<char(c);}out<<'"';return out.str();}
void write(const fs::path&file,const std::string&value){fs::create_directories(file.parent_path());std::ofstream stream(file,std::ios::binary);stream<<value;require(bool(stream),"cannot write "+utf8(file));}
void copyFile(const fs::path&source,const fs::path&destination){require(fs::is_regular_file(source),"missing dependency: "+utf8(source));fs::create_directories(destination.parent_path());fs::copy_file(source,destination,fs::copy_options::overwrite_existing);}
std::string digest(const fs::path&file){
    BCRYPT_ALG_HANDLE algorithm{};BCRYPT_HASH_HANDLE hash{};
    require(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0,"cannot open SHA256 provider");
    struct Cleanup{BCRYPT_ALG_HANDLE&a;BCRYPT_HASH_HANDLE&h;~Cleanup(){if(h)BCryptDestroyHash(h);if(a)BCryptCloseAlgorithmProvider(a,0);}} cleanup{algorithm,hash};
    require(BCryptCreateHash(algorithm,&hash,nullptr,0,nullptr,0,0)>=0,"cannot create SHA256 hash");
    std::ifstream stream(file,std::ios::binary);require(bool(stream),"cannot hash file");std::array<char,65536> buffer{};
    while(stream){stream.read(buffer.data(),buffer.size());auto count=stream.gcount();if(count)require(BCryptHashData(hash,reinterpret_cast<PUCHAR>(buffer.data()),ULONG(count),0)>=0,"cannot hash bytes");}
    require(stream.eof(),"incomplete file hash");std::array<unsigned char,32> bytes{};require(BCryptFinishHash(hash,bytes.data(),ULONG(bytes.size()),0)>=0,"cannot finish SHA256 hash");
    std::ostringstream out;for(auto byte:bytes)out<<std::hex<<std::setfill('0')<<std::setw(2)<<unsigned(byte);return out.str();
}
struct Assets {
    fs::path legacyDirectory;
    std::set<fs::path> files;
    std::map<fs::path,fs::path> destinations;
    void reference(const fs::path&base,std::string name){
        if(name.empty()||name.rfind("data:",0)==0)return;
        require(name.find("://")==std::string::npos,"remote asset URI must be downloaded before export: "+name);
        auto path=fromUtf8(name);require(!path.is_absolute(),"asset-internal dependency must use a relative path: "+name);add(base/path);
    }
    void add(const fs::path&input){
        auto path=canonicalPath(input);require(fs::is_regular_file(path),"missing dependency: "+utf8(path));if(!files.insert(path).second)return;
        auto extension=lower(utf8(path.extension()));
        if(extension==".glb"||extension==".gltf"||extension==".vrm"){
            auto bytes=text(path);cgltf_options options{};cgltf_data*data=nullptr;
            require(cgltf_parse(&options,bytes.data(),bytes.size(),&data)==cgltf_result_success,"cannot parse glTF dependencies: "+utf8(path));
            struct Release{cgltf_data*data;~Release(){cgltf_free(data);}} release{data};
            auto uri=[&](const char*value){if(!value)return;std::string name=value;if(name.rfind("data:",0)==0)return;name.resize(cgltf_decode_uri(name.data()));reference(path.parent_path(),name);};
            for(size_t i=0;i<data->buffers_count;++i)uri(data->buffers[i].uri);
            for(size_t i=0;i<data->images_count;++i)uri(data->images[i].uri);
        }else if(extension==".obj"||extension==".mtl"){
            std::istringstream source(text(path));std::string line;
            while(std::getline(source,line)){std::istringstream row(line);std::string key;row>>key;
                if(extension==".obj"&&key=="mtllib"){std::string name;while(row>>std::quoted(name))reference(path.parent_path(),name);}
                if(extension==".mtl"&&(key.rfind("map_",0)==0||key=="bump"||key=="norm"||key=="disp"||key=="decal")){
                    std::string name;row>>std::ws;require(row.peek()!='-',"material map options need cooking before export: "+utf8(path));row>>std::quoted(name);reference(path.parent_path(),name);
                }
            }
        }else if(extension==".rmemat"){auto material=editor::readMaterial(utf8(path));if(!material.texture.empty())add(fromUtf8(material.texture));
        }else if(extension==".ini"){
            std::istringstream source(text(path));std::string line;
            auto trim=[](std::string value){auto first=value.find_first_not_of(" \t\r");if(first==std::string::npos)return std::string{};return value.substr(first,value.find_last_not_of(" \t\r")-first+1);};
            while(std::getline(source,line)){auto separator=line.find('=');if(separator==std::string::npos)continue;auto key=lower(trim(line.substr(0,separator)));if(key!="filename"&&key!="include")continue;auto value=trim(line.substr(separator+1));auto comment=value.find(';');if(comment!=std::string::npos)value=trim(value.substr(0,comment));if(value.size()>=2&&value.front()=='"'&&value.back()=='"')value=value.substr(1,value.size()-2);reference(path.parent_path(),value);}
        }else if(extension==".fbx"){for(auto&part:loadFbx(utf8(path)))if(!part.texture.empty())add(fromUtf8(part.texture));
        }else if(extension==".rmeavg"){for(auto&file:avg::Script::load(utf8(path)).references())add(fromUtf8(file));
        }else if(extension==".rmeprefab"){
            auto prefab=editor::readPrefab(utf8(path));auto asset=[&](const std::string&value){if(!value.empty()){auto input=fromUtf8(value);add(input.is_relative()?legacyDirectory/input:input);}};
            for(auto&member:prefab.members){asset(member.source);asset(member.motion);if(member.material)asset(member.material->texture);if(member.import){asset(member.import->asset);asset(member.import->texture);}}
        }
#ifdef RME_EXPORT_MMD
        else if(extension==".pmx"||extension==".pmd"){
            mmd::Model model(utf8(path));for(auto&material:model.materials())for(auto&image:{material.texture,material.toon,material.sphere})if(!image.empty()&&fs::is_regular_file(fromUtf8(image)))add(fromUtf8(image));
        }
#endif
    }
    void plan(const fs::path&content){
        std::map<fs::path,fs::path> roots;
        for(auto&file:files){auto key=file.root_path();auto [it,inserted]=roots.try_emplace(key,file.parent_path());if(!inserted)while(!within(file,it->second)){auto parent=it->second.parent_path();require(parent!=it->second,"cannot find dependency root");it->second=parent;}}
        unsigned group=0;for(auto&[drive,base]:roots){auto destination=content/"assets"/("group"+std::to_string(group++));for(auto&file:files)if(file.root_path()==drive)destinations[file]=destination/file.lexically_relative(base);}
    }
    fs::path mapped(const std::string&file)const{if(file.empty())return {};auto input=fromUtf8(file);auto it=destinations.find(canonicalPath(input.is_relative()?legacyDirectory/input:input));require(it!=destinations.end(),"unplanned dependency: "+file);return it->second;}
};
void licenses(const fs::path&root,const fs::path&output){
    copyFile(root/"LICENSE",output/"LICENSE");for(auto vendor:{"directxmath","cgltf","stb","bullet","saba","ozz","enet","ufbx"}){auto directory=root/"third_party"/vendor;if(fs::is_directory(directory))for(auto&file:fs::directory_iterator(directory)){auto name=lower(utf8(file.path().filename()));if(file.is_regular_file()&&(name.rfind("license",0)==0||name.rfind("licence",0)==0||name.rfind("copying",0)==0))copyFile(file.path(),output/"licenses"/(std::string(vendor)+"-"+utf8(file.path().filename())));}}
    auto header=text(root/"third_party/miniaudio/miniaudio.h");auto begin=header.rfind("This software is available as a choice of the following licenses.");require(begin!=std::string::npos,"missing miniaudio license");auto end=header.find("*/",begin);require(end!=std::string::npos,"invalid miniaudio license");write(output/"licenses/miniaudio-LICENSE",header.substr(begin,end-begin));
}
size_t manifest(const fs::path&directory){
    std::map<std::string,std::string> hashes;for(auto&file:fs::recursive_directory_iterator(directory))if(file.is_regular_file()&&file.path()!=directory/"manifest.json")hashes.emplace(utf8(file.path().lexically_relative(directory)),digest(file.path()));
    std::ostringstream stream;stream<<"{\n";bool first=true;for(auto&[file,hash]:hashes){if(!first)stream<<",\n";first=false;stream<<"  "<<json(file)<<": "<<json(hash);}stream<<"\n}\n";write(directory/"manifest.json",stream.str());return hashes.size();
}
void zip(const fs::path&directory,const fs::path&output){
    struct Entry{std::string name;uint32_t crc,size,offset;};std::vector<Entry> entries;std::ofstream file(output,std::ios::binary);
    auto u16=[&](uint16_t value){file.put(char(value));file.put(char(value>>8));};auto u32=[&](uint32_t value){for(int i=0;i<4;++i)file.put(char(value>>(i*8)));};
    for(auto&item:fs::recursive_directory_iterator(directory))if(item.is_regular_file()){
        auto name=utf8(item.path().lexically_relative(directory));require(name.size()<65536&&fs::file_size(item.path())<UINT32_MAX&&uint64_t(file.tellp())<UINT32_MAX,"ZIP64 export is not implemented");
        auto bytes=text(item.path());uint32_t crc=~0u;for(unsigned char byte:bytes){crc^=byte;for(int bit=0;bit<8;++bit)crc=(crc>>1)^(0xedb88320u&uint32_t(-int32_t(crc&1)));}crc=~crc;
        Entry entry{name,crc,uint32_t(bytes.size()),uint32_t(file.tellp())};u32(0x04034b50);u16(20);u16(0x800);u16(0);u16(0);u16(0x21);u32(crc);u32(entry.size);u32(entry.size);u16(uint16_t(name.size()));u16(0);file.write(name.data(),name.size());file.write(bytes.data(),bytes.size());entries.push_back(entry);
    }
    require(entries.size()<65536&&uint64_t(file.tellp())<UINT32_MAX,"ZIP64 export is not implemented");auto start=uint32_t(file.tellp());
    for(auto&entry:entries){u32(0x02014b50);u16(20);u16(20);u16(0x800);u16(0);u16(0);u16(0x21);u32(entry.crc);u32(entry.size);u32(entry.size);u16(uint16_t(entry.name.size()));u16(0);u16(0);u16(0);u16(0);u32(0);u32(entry.offset);file.write(entry.name.data(),entry.name.size());}
    auto length=uint32_t(file.tellp())-start;u32(0x06054b50);u16(0);u16(0);u16(uint16_t(entries.size()));u16(uint16_t(entries.size()));u32(length);u32(start);u16(0);require(bool(file),"cannot write export ZIP");
}
}
std::string blocker(const std::string&target){
    if(target=="windows"||target=="online-windows")return {};
    if(target=="android")return "Android APK/AAB 尚不可构建：缺少 GameActivity、Android 窗口／输入／生命周期与 Vulkan surface 适配，以及 NDK/Gradle 和签名接入。";
    if(target=="ios")return "iOS IPA 尚不可构建：缺少 Apple 窗口与 Metal/MoltenVK 后端适配，需要 macOS/Xcode 构建和签名。";
    if(target=="xbox")return "Xbox 开发机导出尚不可构建：缺少 Xbox GDK 平台适配、打包与开发机部署模块，需要对应平台工具与接入条件。";
    if(target=="playstation")return "PlayStation 开发机导出尚不可构建：缺少平台运行时／工具链适配，需要 PlayStation Partners 提供的 SDK 与开发机。";
    if(target=="switch")return "Nintendo Switch 开发机导出尚不可构建：缺少平台运行时／工具链适配，需要 Nintendo 平台访问许可、SDK 与开发机。";
    return "unknown export target: "+target;
}
void game(const editor::ProjectDocument&source,const Options&options){
    require(blocker(options.target).empty(),blocker(options.target));source.validate();
    auto name=options.name;require(!name.empty()&&name.size()<=120&&name.find_first_of("\\/:*?\"<>|\r\n") == std::string::npos&&name.back()!='.'&&name.back()!=' ',"invalid game executable name");
    auto stem=lower(name.substr(0,name.find('.')));require(stem!="con"&&stem!="prn"&&stem!="aux"&&stem!="nul"&&!(stem.size()==4&&(stem.rfind("com",0)==0||stem.rfind("lpt",0)==0)&&stem[3]>='1'&&stem[3]<='9'),"reserved executable name");
    require(!options.output.empty(),"export destination is empty");auto output=canonicalPath(options.output),build=canonicalPath(options.build),root=canonicalPath(options.source);
    require(!fs::exists(output),"export destination already exists; choose a new directory");
    require(output!=root&&output!=build&&!within(root,output)&&!within(build,output)&&!within(output,build),"export destination overlaps source or build directory");
    auto archive=fs::path(output.native()+L".zip");if(options.archive)require(!fs::exists(archive),"ZIP destination already exists");
    require(fs::is_regular_file(build/"rhi_viewer.exe")&&fs::is_directory(build/"rhi_shaders"),"build the RHI runtime before exporting");
    auto endpoint=net::parseAddress(options.endpoint);bool online=options.target=="online-windows";
    if(online){require(source.gameplayAssembly.empty(),"general Gameplay DLL execution is not yet authoritative/synchronized on the network server");require(fs::is_regular_file(build/"enet_server.exe"),"build enet_server before online export");}
    std::ifstream featuresFile(build/"runtime_features.rme");std::string featureMagic;unsigned featureVersion=0;require(bool(featuresFile>>featureMagic>>featureVersion)&&featureMagic=="RME_FEATURES"&&featureVersion==1,"reconfigure/build the runtime to generate its export feature metadata");
    std::map<std::string,int> features;std::string feature;int enabled=0;while(featuresFile>>feature>>enabled)features[feature]=enabled;
    require(online||features["physics"]==1,"this runtime was built without the local-play Bullet world");
    require(source.gameplayAssembly.empty()||features["mono"]==1,"this runtime was built without Mono Gameplay support");
    for(auto&object:source.objects)require(object.kind!="mmd"||features["mmd"]==1,"this runtime was built without MMD support");
    auto doc=source;SceneDocument scene;require(readSceneDocument(doc.scene,scene),"cannot parse source scene");Assets assets;assets.legacyDirectory=root/"vulkan";
    auto add=[&](const std::string&file){if(!file.empty())assets.add(fromUtf8(file));};
    if(!doc.menuDesign.empty())for(auto&file:avg::MenuDesign::parse(doc.menuDesign,"").references())add(file);
    for(auto*p:{&doc.audio.bgm,&doc.audio.ambient,&doc.audio.jump,&doc.audio.footstep,&doc.audio.menu,&doc.scenery.backgroundImage,&doc.scenery.floorImage})add(*p);
    add(doc.character);add(doc.avgScript);add(doc.activeMotion);add(doc.activePose);add(doc.gameplayAssembly);
    auto itemFiles=[&](SceneItem&item){if(item.type!=SceneItemType::Box){if(fromUtf8(item.asset).is_relative())item.asset=utf8(canonicalPath(root/"vulkan"/fromUtf8(item.asset)));add(item.asset);}if(!item.texture.empty()){if(fromUtf8(item.texture).is_relative())item.texture=utf8(canonicalPath(root/"vulkan"/fromUtf8(item.texture)));add(item.texture);}};
    for(auto&item:scene.items)itemFiles(item);
    for(auto&object:doc.objects){add(object.source);add(object.motion);if(object.material)add(object.material->texture);if(object.import)itemFiles(*object.import);}
    editor::Project project(doc.root);for(auto&asset:project.assets())add(asset.source);
    if(!doc.gameplayAssembly.empty())for(auto&file:fs::directory_iterator(fromUtf8(doc.gameplayAssembly).parent_path()))if(file.is_regular_file()&&lower(utf8(file.path().extension()))==".dll")assets.add(file.path());
    for(auto&file:assets.files)if(lower(utf8(file.extension()))==".pmx"||lower(utf8(file.extension()))==".pmd")require(features["mmd"]==1,"the selected runtime cannot load MMD assets");
    auto id=std::to_string(GetCurrentProcessId())+"-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    auto stage=output.parent_path()/(".rme-export-"+id);require(!fs::exists(stage),"export staging collision");fs::create_directories(stage/"content/scenes");fs::create_directories(stage/"out");
    std::cout<<"[export] staging="<<utf8(stage)<<" assets="<<assets.files.size()<<std::endl;
    assets.plan(stage/"content");for(auto&[file,destination]:assets.destinations)copyFile(file,destination);
    for(auto&[file,destination]:assets.destinations){
        if(lower(utf8(file.extension()))==".rmeprefab"){auto prefab=editor::readPrefab(utf8(file));auto remap=[&](std::string&value){if(!value.empty())value=utf8(assets.mapped(value).lexically_relative(stage/"content"));};for(auto&member:prefab.members){remap(member.source);remap(member.motion);if(member.material)remap(member.material->texture);if(member.import){remap(member.import->asset);remap(member.import->texture);}}editor::savePrefab(utf8(destination),prefab);}
        if(lower(utf8(file.extension()))==".rmemat"){auto material=editor::readMaterial(utf8(file));if(!material.texture.empty())material.texture=utf8(assets.mapped(material.texture).lexically_relative(destination.parent_path()));editor::saveMaterial(utf8(destination),material);}
#ifdef RME_EXPORT_MMD
        if(lower(utf8(file.extension()))==".pmx"||lower(utf8(file.extension()))==".pmd"){mmd::Model model(utf8(destination));for(auto&material:model.materials())for(auto&image:{material.texture,material.toon,material.sphere})if(!image.empty()&&fs::is_regular_file(fromUtf8(image)))require(within(canonicalPath(fromUtf8(image)),canonicalPath(stage/"content")),"MMD texture resolves outside the cooked package: "+image);}
#endif
    }
    auto mapped=[&](std::string&file){if(!file.empty())file=utf8(assets.mapped(file));};
    auto rewriteItem=[&](SceneItem&item){if(item.type!=SceneItemType::Box)item.asset=utf8(assets.mapped(item.asset).lexically_relative(stage/"content"));if(!item.texture.empty())item.texture=utf8(assets.mapped(item.texture).lexically_relative(stage/"content"));};
    // Network physics uses the same edited placement bounds as the local proxy world.
    SceneDocument network=scene;
    if(!network.hasBounds){
        bool found=false;float minX=0,maxX=0,minZ=0,maxZ=0;
        for(auto&item:scene.items)if(item.type==SceneItemType::Box&&item.position.y+item.halfExtent.y<=scene.floorY+.05f){auto x0=item.position.x-item.halfExtent.x,x1=item.position.x+item.halfExtent.x,z0=item.position.z-item.halfExtent.z,z1=item.position.z+item.halfExtent.z;if(!found){minX=x0;maxX=x1;minZ=z0;maxZ=z1;found=true;}else{minX=std::min(minX,x0);maxX=std::max(maxX,x1);minZ=std::min(minZ,z0);maxZ=std::max(maxZ,z1);}}
        network.hasBounds=true;network.bounds=found?std::array<float,4>{minX+.35f,maxX-.35f,minZ+.35f,maxZ-.35f}:std::array<float,4>{scene.spawn.x-6.35f,scene.spawn.x+6.35f,scene.spawn.y-6.35f,scene.spawn.y+6.35f};
    }
    network.items.erase(std::remove_if(network.items.begin(),network.items.end(),[](const SceneItem&i){return i.type!=SceneItemType::Box||!i.solid;}),network.items.end());
    for(auto&object:doc.objects)if(object.kind=="model"){auto bounds=editor::worldBounds(object);auto half=(bounds.mx-bounds.mn)*.5f;if(half.x>0&&half.y>0&&half.z>0){SceneItem item;item.position=(bounds.mn+bounds.mx)*.5f;item.halfExtent=half;item.solid=true;network.items.push_back(item);}}
    scene.assetRoot="..";network.assetRoot.clear();
    for(auto&item:scene.items)rewriteItem(item);
    for(auto&object:doc.objects){mapped(object.source);mapped(object.motion);if(object.material)mapped(object.material->texture);if(object.import){mapped(object.import->asset);mapped(object.import->texture);}}
    if(!doc.menuDesign.empty()){auto menus=avg::MenuDesign::parse(doc.menuDesign,"");for(auto*screen:{&menus.title,&menus.pause})mapped(screen->background);doc.menuDesign=menus.save("");}
    for(auto*p:{&doc.audio.bgm,&doc.audio.ambient,&doc.audio.jump,&doc.audio.footstep,&doc.audio.menu,&doc.scenery.backgroundImage,&doc.scenery.floorImage})mapped(*p);
    mapped(doc.avgScript);mapped(doc.character);mapped(doc.activeMotion);mapped(doc.activePose);mapped(doc.gameplayAssembly);doc.root=utf8(stage/"content");doc.scene=utf8(stage/"content/scenes/main.rmscene");
    require(saveSceneDocument(doc.scene,scene),"cannot cook scene");require(saveSceneDocument(utf8(stage/"content/scenes/network.rmscene"),network),"cannot cook network world");
    require(!online||network.items.size()<=1024,"network collision budget exceeds 1024 boxes");
    editor::saveProject(utf8(stage/"content/game.rmeproj"),doc);
    copyFile(build/"rhi_viewer.exe",stage/fromUtf8(name+".exe"));for(auto&file:fs::directory_iterator(build))if(file.is_regular_file()&&lower(utf8(file.path().extension()))==".dll")copyFile(file.path(),stage/file.path().filename());
    fs::copy(build/"rhi_shaders",stage/"rhi_shaders",fs::copy_options::recursive);
    if(fs::is_regular_file(build/"sample_content/assets/robot.glb"))copyFile(build/"sample_content/assets/robot.glb",stage/"content/assets/robot.glb");
    if(!doc.gameplayAssembly.empty()){
        for(auto&file:fs::directory_iterator(options.mono/"bin"))if(file.is_regular_file()&&lower(utf8(file.path().extension()))==".dll")copyFile(file.path(),stage/file.path().filename());
        require(fs::is_directory(options.mono/"lib/mono/4.5"),"Mono runtime framework missing; supply the configured Mono SDK root");
        for(auto&file:fs::recursive_directory_iterator(options.mono/"lib/mono/4.5"))if(file.is_regular_file()&&lower(utf8(file.path().extension()))==".dll")copyFile(file.path(),stage/"mono/lib/mono/4.5"/file.path().lexically_relative(options.mono/"lib/mono/4.5"));
        if(fs::is_directory(options.mono/"etc"))fs::copy(options.mono/"etc",stage/"mono/etc",fs::copy_options::recursive);
        copyFile(build/"scripts/Rme.ScriptAPI.dll",fromUtf8(doc.gameplayAssembly).parent_path()/"Rme.ScriptAPI.dll");
    }
    std::vector<std::string> launch{"--runtime","--project=content/game.rmeproj","--backend=d3d12"};
    if(online){
        launch.push_back("--connect="+options.endpoint);launch.push_back("--net-scene=content/scenes/network.rmscene");
        copyFile(build/"enet_server.exe",stage/"server/GameServer.exe");copyFile(stage/"content/scenes/network.rmscene",stage/"server/network.rmscene");
        runtime::writeLaunch(stage/"server/GameServer.rmerun",{"--scene=network.rmscene","--listen=127.0.0.1:"+std::to_string(endpoint.port),"--seconds=0","--capacity=32"});
        licenses(root,stage/"server");write(stage/"server/README.txt","Copy this entire server directory to a Windows server. It needs no GPU, shaders or client assets. Run GameServer.exe; Ctrl+C exits. Override --listen=0.0.0.0:port to accept non-local clients.\n");manifest(stage/"server");
        write(stage/"StartServer.cmd","@echo off\r\ncd /d \"%~dp0\"\r\nserver\\GameServer.exe %*\r\n");
    }else launch.push_back("--play");
    runtime::writeLaunch(stage/fromUtf8(name+".rmerun"),launch);licenses(root,stage);
    write(stage/"README.txt","Run "+name+".exe. Keep content, rhi_shaders, DLLs and .rmerun files beside it.\nThis is an EXE plus data directory, not a single-file executable.\n"+(online?"StartServer.cmd starts the dedicated ENet server. Ctrl+C stops it. Client endpoint: "+options.endpoint+"; server binds loopback by default.\nThe server/ directory can be deployed separately without graphics resources.\nOverride the client with --connect=host:port; server with --listen=host:port.\nUp to 32 players; no account/lobby/persistence/anti-cheat services are included.\n":"WASD moves; Space jumps; Shift runs; Esc pauses; F9/F10 save/load; F12 exits.\n"));
    std::ostringstream info;info<<"{\n  \"target\": "<<json(options.target)<<",\n  \"executable\": "<<json(name+".exe")<<",\n  \"layout\": \"exe-and-content\",\n  \"network\": "<<(online?"true":"false")<<",\n  \"endpoint\": "<<json(options.endpoint)<<",\n  \"max_players\": "<<(online?32:1)<<"\n}\n";write(stage/"export.json",info.str());
    auto fileCount=manifest(stage);
    fs::path zipStage=fs::path(stage.native()+L".zip");if(options.archive)zip(stage,zipStage);
    require(!fs::exists(output),"destination appeared during export");fs::rename(stage,output);if(options.archive){require(!fs::exists(archive),"ZIP destination appeared during export");fs::rename(zipStage,archive);}
    std::cout<<"[export] complete target="<<options.target<<" output="<<utf8(output)<<" files="<<fileCount<<"\n";
}
}
