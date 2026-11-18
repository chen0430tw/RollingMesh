#include "rme/editor/GameExport.hpp"
#include "rme/runtime/LaunchConfig.hpp"
#include <iostream>
int wmain(int argc,wchar_t**argv){try{
    rme::exporting::Options options;options.source=RME_SOURCE_DIR;options.build=RME_EXPORT_BUILD;options.mono=RME_EXPORT_MONO;
    std::string project;bool check=false,sample=false;
    for(int i=1;i<argc;++i){auto argument=rme::runtime::launchUtf8(std::filesystem::path(argv[i]));
        if(argument.rfind("--project=",0)==0)project=argument.substr(10);
        else if(argument.rfind("--output=",0)==0)options.output=std::filesystem::u8path(argument.substr(9));
        else if(argument.rfind("--target=",0)==0)options.target=argument.substr(9);
        else if(argument.rfind("--name=",0)==0)options.name=argument.substr(7);
        else if(argument.rfind("--endpoint=",0)==0)options.endpoint=argument.substr(11);
        else if(argument.rfind("--build=",0)==0)options.build=std::filesystem::u8path(argument.substr(8));
        else if(argument.rfind("--mono=",0)==0)options.mono=std::filesystem::u8path(argument.substr(7));
        else if(argument=="--zip")options.archive=true;
        else if(argument=="--check")check=true;
        else if(argument=="--sample")sample=true;
        else throw std::invalid_argument("unknown export argument: "+argument);
    }
    auto reason=rme::exporting::blocker(options.target);
    if(check&&reason.empty()){
        if(!std::filesystem::is_regular_file(options.build/"rhi_viewer.exe")||!std::filesystem::is_directory(options.build/"rhi_shaders"))reason="Build the RHI runtime and shaders first.";
        else if(options.target=="online-windows"&&!std::filesystem::is_regular_file(options.build/"enet_server.exe"))reason="Build enet_server before exporting a network game.";
    }
    if(check){std::cout<<"[export-target] "<<options.target<<" ready="<<reason.empty()<<'\n'<<(reason.empty()?"Windows native runtime export; an EXE and its content directory are produced.":reason)<<std::endl;return reason.empty()?0:2;}
    if(!reason.empty())throw std::runtime_error(reason);
    rme::editor::ProjectDocument document;
    if(sample){document.root=rme::editor::utf8(options.build/"sample_content");document.scene=rme::editor::utf8(options.build/"sample_content/scenes/mini.rmscene");document.character=rme::editor::utf8(options.build/"sample_content/assets/robot.glb");}
    else {if(project.empty())throw std::invalid_argument("--project=<game.rmeproj> is required, or use --sample");document=rme::editor::readProject(project);}
    rme::exporting::game(document,options);return 0;
}catch(const std::exception&error){std::cerr<<"[export-error] "<<error.what()<<std::endl;return 1;}}
