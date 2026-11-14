#include "rme/io/AtomicFile.hpp"
#include <filesystem>
#include <fstream>
#include <atomic>
#include <chrono>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
namespace rme {
bool writeTextAtomically(const std::string& path,const std::string& text) {
    namespace fs=std::filesystem;
    static std::atomic<unsigned long long> counter=0;
    auto target=fs::u8path(path),parent=target.parent_path();
    if(target.filename().empty())return false;
    if(parent.empty())parent=".";
    std::error_code error;if(!fs::is_directory(parent,error))return false;
    auto temp=parent/(target.filename().wstring()+L"."+std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count())+L"."+std::to_wstring(counter++)+L".tmp");
    {
        std::ofstream file(temp,std::ios::binary|std::ios::trunc);
        if(!file)return false;
        file.write(text.data(),std::streamsize(text.size()));file.flush();
        if(!file) { file.close();fs::remove(temp,error);return false; }
        file.close();if(!file) {fs::remove(temp,error);return false;}
    }
#ifdef _WIN32
    bool replaced=MoveFileExW(temp.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
#else
    fs::rename(temp,target,error);bool replaced=!error;
#endif
    if(!replaced)fs::remove(temp,error);
    return replaced;
}
}
