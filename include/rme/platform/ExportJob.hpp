#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>
#include <stdexcept>
namespace rme::platform {
// No shell interpretation. Destruction releases the process handle; it never
// terminates an export that the user has already started.
class ExportJob {
    HANDLE process_=nullptr;
    std::filesystem::path log_;
    static std::wstring quote(const std::wstring&value){std::wstring out=L"\"";size_t slashes=0;for(auto c:value){if(c==L'\\'){++slashes;continue;}out.append(slashes*(c==L'"'?2:1),L'\\');slashes=0;if(c==L'"')out+=L'\\';out+=c;}out.append(slashes*2,L'\\');return out+L'"';}
public:
    ~ExportJob(){if(process_)CloseHandle(process_);}
    ExportJob()=default;ExportJob(const ExportJob&)=delete;ExportJob&operator=(const ExportJob&)=delete;
    bool active()const{return process_!=nullptr;}
    void start(const std::filesystem::path&tool,const std::vector<std::wstring>&arguments,const std::filesystem::path&log){
        if(active())throw std::runtime_error("an export is already running");
        if(!std::filesystem::is_regular_file(tool))throw std::runtime_error("native exporter is missing; build the Studio rme_export target");
        std::filesystem::create_directories(log.parent_path());SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};
        auto file=CreateFileW(log.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&security,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)throw std::runtime_error("cannot create export log");
        std::wstring command=quote(tool.wstring());for(auto&argument:arguments)command+=L" "+quote(argument);
        STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESTDHANDLES|STARTF_USESHOWWINDOW;startup.wShowWindow=SW_HIDE;startup.hStdOutput=startup.hStdError=file;startup.hStdInput=GetStdHandle(STD_INPUT_HANDLE);
        PROCESS_INFORMATION child{};BOOL ok=CreateProcessW(tool.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,tool.parent_path().c_str(),&startup,&child);CloseHandle(file);
        if(!ok)throw std::runtime_error("cannot start native exporter: "+std::to_string(GetLastError()));
        CloseHandle(child.hThread);process_=child.hProcess;log_=log;
    }
    std::optional<unsigned long> poll(){if(!process_||WaitForSingleObject(process_,0)==WAIT_TIMEOUT)return {};DWORD code=0;if(!GetExitCodeProcess(process_,&code))throw std::runtime_error("cannot query export result");CloseHandle(process_);process_=nullptr;return code;}
    std::string log()const{std::ifstream stream(log_,std::ios::binary);return {std::istreambuf_iterator<char>(stream),{}};}
};
}
