#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "rme/net/Network.hpp"
#include "rme/runtime/LaunchConfig.hpp"
#include <atomic>
#include <chrono>
#include <cmath>
#include <iostream>
#include <thread>
#include <windows.h>

using namespace rme::net;
namespace
{
std::atomic_bool stopped=false;
BOOL WINAPI stopServer(DWORD event){if(event==CTRL_C_EVENT||event==CTRL_BREAK_EVENT||event==CTRL_CLOSE_EVENT||event==CTRL_SHUTDOWN_EVENT){stopped=true;return TRUE;}return FALSE;}
double number(const std::string &s)
{
    size_t used = 0;
    double value = std::stod(s, &used);
    if (used != s.size() || !std::isfinite(value))
        throw std::invalid_argument("invalid numeric argument");
    return value;
}
std::string utf8(const wchar_t *s)
{
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s, -1, nullptr, 0, nullptr, nullptr);
    if (!n)
        throw std::invalid_argument("invalid Unicode argument");
    std::string result(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s, -1, result.data(), n, nullptr, nullptr);
    result.pop_back();
    return result;
}
void players(const std::vector<PlayerState> &states, uint32_t local = 0)
{
    for (auto &p : states)
        std::cout << "[enet-player] id=" << p.id << " pos=" << p.position.x << ',' << p.position.y << ','
                  << p.position.z << " local=" << (p.id == local) << " input=" << p.lastInput << '\n';
}
} // namespace
int wmain(int argc, wchar_t **argv)
{
    std::cout << std::unitbuf;
    try
    {
        wchar_t executable[32768]{};auto length=GetModuleFileNameW(nullptr,executable,32768);if(!length||length>=32768)throw std::runtime_error("cannot locate network executable");
        auto path=std::filesystem::path(executable);if(std::filesystem::is_regular_file(path.parent_path()/L"manifest.json")&&!std::filesystem::is_regular_file(path.parent_path()/(path.stem().wstring()+L".rmerun")))throw std::runtime_error("packaged network runtime requires its .rmerun configuration");std::vector<std::wstring> storage{argv[0]};std::vector<wchar_t*> pointers;
        for(auto&argument:rme::runtime::readLaunch(path.parent_path()/(path.stem().wstring()+L".rmerun")))storage.push_back(std::filesystem::u8path(argument).wstring());
        for(int i=1;i<argc;++i)storage.emplace_back(argv[i]);for(auto&argument:storage)pointers.push_back(argument.data());argc=int(pointers.size());argv=pointers.data();
        Address endpoint;
        rme::time::Options clockOptions;
        double seconds = 8;
        unsigned capacity = maxPlayers;
        std::string scene = std::string(RME_SOURCE_DIR) + "/vulkan/scenes/mini.rmscene";
        MoveInput input;
        for (int i = 1; i < argc; ++i)
        {
            auto a = utf8(argv[i]);
            if (clockOptions.parse(a))
                continue;
            if (a.rfind("--seconds=", 0) == 0)
                seconds = number(a.substr(10));
            else if (a.rfind("--scene=", 0) == 0)
                scene = a.substr(8);
#ifdef RME_ENET_SERVER
            else if (a.rfind("--listen=", 0) == 0)
                endpoint = parseAddress(a.substr(9), true);
            else if (a.rfind("--capacity=", 0) == 0)
            {
                auto n = number(a.substr(11));
                if (n < 1 || n > maxPlayers || std::floor(n) != n)
                    throw std::invalid_argument("invalid capacity");
                capacity = unsigned(n);
            }
#else
            else if (a.rfind("--connect=", 0) == 0)
                endpoint = parseAddress(a.substr(10));
            else if (a.rfind("--move=", 0) == 0)
            {
                auto at = a.find(',', 7);
                if (at == std::string::npos)
                    throw std::invalid_argument("move must be x,z");
                input.x = float(number(a.substr(7, at - 7)));
                input.z = float(number(a.substr(at + 1)));
                if (std::abs(input.x) > 1 || std::abs(input.z) > 1)
                    throw std::invalid_argument("input outside [-1,1]");
            }
            else if (a == "--sprint")
                input.sprint = true;
#endif
            else
                throw std::invalid_argument("unknown argument: " + a);
        }
#ifdef RME_ENET_SERVER
        if(seconds!=0&&(seconds<.1||seconds>86400))throw std::invalid_argument("server seconds must be 0 (until Ctrl+C) or .1..86400");
        if(!SetConsoleCtrlHandler(stopServer,TRUE))throw std::runtime_error("cannot install server shutdown handler");
#else
        if (seconds < .1 || seconds > 86400)throw std::invalid_argument("client seconds must be .1..86400");
#endif
        auto world = loadWorld(scene);
#ifdef RME_ENET_SERVER
        Server server(endpoint, world, capacity, clockOptions);
        std::cout << "[enet-server] listen=" << endpoint.host << ':' << server.port() << " hash=" << world.hash()
                  << '\n';
#else
        if (clockOptions.overridden)
            throw std::invalid_argument("client world time is server-controlled");
        Client client(world.hash());
        client.connect(endpoint);
        auto state = client.connection();
#endif
        auto start = std::chrono::steady_clock::now(), previous = start;
        double reportAt = 0;
        size_t maxSeen = 0;
        for (;;)
        {
            auto now = std::chrono::steady_clock::now();
            double elapsed = std::chrono::duration<double>(now - start).count();
            double dt = std::chrono::duration<double>(now - previous).count();
            previous = now;
#ifdef RME_ENET_SERVER
            server.update(dt);
            auto states = server.players();
#else
            client.update(dt, input);
            if (state != client.connection())
            {
                state = client.connection();
                std::cout << "[enet-client] state=" << connectionName(state) << " id=" << client.id()
                          << " reason=" << client.disconnectReason() << '\n';
            }
            if (state == Connection::Failed)
                throw std::runtime_error("ENet connection failed, reason=" + std::to_string(client.disconnectReason()));
            auto states = client.players();
#endif
            maxSeen = std::max(maxSeen, states.size());
            if (elapsed >= reportAt)
            {
                std::cout << "[enet] players=" << states.size() << '\n';
#ifdef RME_ENET_SERVER
                players(states);
                if (clockOptions.report)
                {
                    std::cout.precision(15);
                    std::cout << "[world-clock] world=" << server.worldSeconds() << " scale=" << server.timeScale()
                              << std::endl;
                }
#else
                players(states, client.id());
                if (clockOptions.report)
                {
                    auto &sync = client.clockStatus();
                    std::cout.precision(15);
                    std::cout << "[clock-sync] world=" << client.worldSeconds() << " samples=" << sync.samples
                              << " rtt=" << sync.rtt << " offset=" << sync.offset << " error=" << sync.error
                              << " scale=" << sync.scale << std::endl;
                }
#endif
                reportAt = elapsed + .5;
            }
            if (stopped || seconds>0&&elapsed >= seconds)
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
#ifndef RME_ENET_SERVER
        if (client.connection() != Connection::Connected)
            throw std::runtime_error("never completed ENet handshake");
        client.disconnect();
        for (unsigned i = 0; i < 1000 && client.connection() == Connection::Disconnecting; ++i)
        {
            client.update(.002);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (client.connection() != Connection::Disconnected)
            throw std::runtime_error("ENet graceful disconnect incomplete");
        std::cout << "[enet-client] disconnected graceful=1 snapshots=" << client.statistics().snapshots << '\n';
#endif
        std::cout << "[enet] max_players=" << maxSeen << '\n';
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << "[enet-error] " << e.what() << '\n';
        return 1;
    }
}
