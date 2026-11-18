#pragma once
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <string>
#include <vector>
#include <stdexcept>
namespace rme::runtime {
inline std::string launchUtf8(const std::filesystem::path&p){auto value=p.generic_u8string();return {reinterpret_cast<const char*>(value.data()),value.size()};}
inline std::vector<std::string> readLaunch(const std::filesystem::path&file){
    namespace fs=std::filesystem;
    if(!fs::is_regular_file(file))return {};
    if(fs::file_size(file)>256*1024)throw std::runtime_error("oversized runtime launch configuration");
    std::ifstream stream(file,std::ios::binary);std::string magic;unsigned version=0;
    if(!(stream>>magic>>version)||magic!="RME_LAUNCH"||version!=1)throw std::runtime_error("invalid runtime launch configuration");
    std::vector<std::string> result;
    for(;;){stream>>std::ws;if(stream.eof())break;std::string argument;
        if(!(stream>>std::quoted(argument))||argument.size()>32767||argument.find('\0')!=std::string::npos||argument.rfind("--",0)!=0||result.size()>=128)throw std::runtime_error("invalid runtime launch argument");
        for(auto prefix:{"--project=","--scene=","--character=","--game-script=","--net-scene="})if(argument.rfind(prefix,0)==0){auto value=argument.substr(std::char_traits<char>::length(prefix));auto path=fs::path(std::u8string(value.begin(),value.end()));if(path.empty())throw std::runtime_error("empty runtime asset path");argument=std::string(prefix)+launchUtf8(fs::absolute(file.parent_path()/path).lexically_normal());break;}
        result.push_back(std::move(argument));
    }
    return result;
}
inline void writeLaunch(const std::filesystem::path&file,const std::vector<std::string>&arguments){
    std::ofstream stream(file,std::ios::binary);stream<<"RME_LAUNCH 1\n";for(auto&argument:arguments)stream<<std::quoted(argument)<<'\n';if(!stream)throw std::runtime_error("cannot write runtime launch configuration");
}
}
