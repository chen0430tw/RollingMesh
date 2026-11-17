#define NOMINMAX
#include "rme/script/ScriptSession.hpp"
#include "rme/mmd/MmdModel.hpp"
#include "rme/script/MonoHost.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <windows.h>
namespace rme::script
{
namespace fs = std::filesystem;
namespace
{
std::wstring wide(const std::string &value)
{
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), int(value.size()), nullptr, 0);
    if (n == 0 && !value.empty())
        throw std::runtime_error("invalid UTF-8");
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), int(value.size()), out.data(), n);
    return out;
}
std::wstring quote(const std::wstring &v)
{
    std::wstring q = L"\"";
    size_t slashes = 0;
    for (wchar_t c : v)
    {
        if (c == L'\\')
        {
            ++slashes;
            continue;
        }
        q.append(slashes * (c == L'"' ? 2 : 1), L'\\');
        slashes = 0;
        if (c == L'"')
            q += L'\\';
        q += c;
    }
    q.append(slashes * 2, L'\\');
    return q + L'"';
}
std::string read(const fs::path &p)
{
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
} // namespace
struct ScriptSession::Impl
{
    mmd::Model &model;
    std::unique_ptr<MonoHost> host;
    HANDLE process = nullptr, log = nullptr;
    fs::path folder;
    uint64_t generation = 0, applied = 0, change = 0;
    bool enabled = false, pause = false, accept = true;
    float time = 0;
    std::string state = "未运行", text = "在编辑器编写 C#，点击“编译并应用”或按 F5。";
    explicit Impl(mmd::Model &m) : model(m)
    {
    }
    void report(std::string status, std::string message)
    {
        state = std::move(status);
        text = std::move(message);
        ++change;
    }
    void append(std::string message)
    {
        if (message.empty())
            return;
        text += '\n' + message;
        if (text.size() > 65536)
        {
            auto at = text.find('\n', text.size() - 60000);
            text.erase(0, at == std::string::npos ? text.size() : at + 1);
        }
        ++change;
    }
    ~Impl()
    {
        if (host)
            host->clearEdits();
        if (process)
        {
            if (WaitForSingleObject(process, 30000) == WAIT_TIMEOUT)
                TerminateProcess(process, 1);
            CloseHandle(process);
        }
        if (log)
            CloseHandle(log);
    }
};
ScriptSession::ScriptSession(mmd::Model &m) : impl(std::make_unique<Impl>(m))
{
}
ScriptSession::~ScriptSession() = default;
bool ScriptSession::compile(const std::string &source)
{
    auto &p = *impl;
    if (p.process)
        return false;
    try
    {
        if (source.size() > 256 * 1024)
            throw std::runtime_error("脚本超过 256 KiB 限制");
        auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        p.folder = fs::path(RME_SCRIPT_CACHE_DIR) / std::to_string(GetCurrentProcessId()) /
                   (std::to_string(stamp) + "_" + std::to_string(++p.generation));
        fs::create_directories(p.folder);
        std::ofstream f(p.folder / "RigScript.cs", std::ios::binary);
        f.write(source.data(), source.size());
        f.close();
        if (!f)
            throw std::runtime_error("cannot write compile snapshot");
        fs::copy_file(fs::path(RME_SCRIPT_API), p.folder / "Rme.ScriptAPI.dll", fs::copy_options::none);
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        p.log = CreateFileW((p.folder / "compiler.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, nullptr);
        if (p.log == INVALID_HANDLE_VALUE)
        {
            p.log = nullptr;
            throw std::runtime_error("cannot open compiler log");
        }
        std::wstring mono = fs::path(RME_MONO_ROOT).append("bin/mono.exe").wstring();
        std::wstring command = quote(mono) + L" " +
                               quote(fs::path(RME_MONO_ROOT).append("lib/mono/4.5/mcs.exe").wstring()) +
                               L" -nologo -utf8output -debug -target:library " +
                               quote(L"-r:" + (p.folder / "Rme.ScriptAPI.dll").wstring()) + L" " +
                               quote(L"-out:" + (p.folder / "RigScript.dll").wstring()) + L" " +
                               quote((p.folder / "RigScript.cs").wstring());
        STARTUPINFOW startup{sizeof(startup)};
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdOutput = startup.hStdError = p.log;
        startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(mono.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr,
                            &startup, &process))
            throw std::runtime_error("cannot start Mono C# compiler");
        CloseHandle(process.hThread);
        p.process = process.hProcess;
        p.accept = true;
        p.report("编译中", "正在后台编译；当前场景和已运行脚本继续更新。");
        return true;
    }
    catch (const std::exception &e)
    {
        if (p.log)
        {
            CloseHandle(p.log);
            p.log = nullptr;
        }
        p.report("编译失败", e.what());
        return false;
    }
}
void ScriptSession::loadAssembly(const std::string &file)
{
    auto &p = *impl;
    auto candidate = std::make_unique<MonoHost>(p.model, file);
    if (p.host)
        p.host->clearEdits();
    p.host = std::move(candidate);
    p.enabled = true;
    p.pause = false;
    p.time = 0;
    ++p.applied;
    p.report("运行中", "已加载程序集：" + file);
}
void ScriptSession::poll()
{
    auto &p = *impl;
    if (!p.process || WaitForSingleObject(p.process, 0) == WAIT_TIMEOUT)
        return;
    DWORD code = 1;
    GetExitCodeProcess(p.process, &code);
    CloseHandle(p.process);
    p.process = nullptr;
    CloseHandle(p.log);
    p.log = nullptr;
    auto output = read(p.folder / "compiler.log");
    if (code)
    {
        p.report("编译失败（原脚本保留）", output);
        return;
    }
    if (!p.accept)
    {
        p.report("已停止", "编译已完成，本次结果未应用。");
        return;
    }
    try
    {
        auto u8 = (p.folder / "RigScript.dll").u8string();
        auto candidate =
            std::make_unique<MonoHost>(p.model, std::string(reinterpret_cast<const char *>(u8.c_str()), u8.size()));
        if (p.host)
            p.host->clearEdits();
        p.host = std::move(candidate);
        p.enabled = true;
        p.pause = false;
        p.time = 0;
        ++p.applied;
        p.report("运行中", "编译成功，已应用第 " + std::to_string(p.applied) + " 次修改。\n" + output);
    }
    catch (const std::exception &e)
    {
        p.report("加载失败（原脚本保留）", e.what());
    }
}
void ScriptSession::update(float dt)
{
    auto &p = *impl;
    poll();
    if (!running())
        return;
    try
    {
        p.host->update(p.time, dt);
        p.time += dt;
        p.append(p.host->takeLog());
    }
    catch (const std::exception &e)
    {
        p.enabled = false;
        p.host->clearEdits();
        p.report("运行异常（脚本已停止）", e.what());
    }
}
void ScriptSession::togglePause()
{
    auto &p = *impl;
    if (!p.host || !p.enabled)
        return;
    p.pause = !p.pause;
    p.report(p.pause ? "已暂停" : "运行中", p.text);
}
void ScriptSession::stop()
{
    auto &p = *impl;
    p.accept = false;
    p.enabled = false;
    p.pause = false;
    if (p.host)
        p.host->clearEdits();
    p.host.reset();
    p.report("已停止", "脚本已停止；恢复该脚本覆盖前的骨骼和表情设置。");
}
bool ScriptSession::busy() const
{
    return impl->process != nullptr;
}
bool ScriptSession::running() const
{
    return impl->host && impl->enabled && !impl->pause;
}
bool ScriptSession::paused() const
{
    return impl->pause;
}
bool ScriptSession::hasScript() const
{
    return bool(impl->host);
}
uint64_t ScriptSession::revision() const
{
    return impl->applied;
}
uint64_t ScriptSession::changed() const
{
    return impl->change;
}
const std::string &ScriptSession::status() const
{
    return impl->state;
}
const std::string &ScriptSession::diagnostics() const
{
    return impl->text;
}
} // namespace rme::script
