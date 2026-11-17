#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "rme/net/TcpLink.hpp"
#include <chrono>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace rme::net::tcp;
namespace
{
void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
unsigned number(const std::string& s, unsigned low, unsigned high)
{
    check(!s.empty() && s.find_first_not_of("0123456789") == std::string::npos, "invalid numeric argument");
    size_t end = 0;
    auto n = std::stoul(s, &end);
    check(end == s.size() && n >= low && n <= high, "numeric argument out of range");
    return unsigned(n);
}
std::string utf8(const wchar_t* s)
{
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s, -1, nullptr, 0, nullptr, nullptr);
    check(n > 0, "invalid Unicode command line");
    std::string out(size_t(n), '\0');
    check(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s, -1, out.data(), n, nullptr, nullptr) == n,
          "Unicode conversion failed");
    out.pop_back();
    return out;
}
void expect(Channel& channel, Type type, uint32_t sequence, const std::string& payload)
{
    Frame frame;
    check(channel.receive(frame), "peer closed before response");
    check(frame.type == type && frame.sequence == sequence && frame.payload == payload,
          "unexpected protocol response");
}
std::string preview(const std::string& bytes)
{
    const bool validUtf8 = bytes.empty() || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
        bytes.data(), int(bytes.size()), nullptr, 0) != 0;
    constexpr char hex[] = "0123456789abcdef";
    std::string out;
    size_t i = 0;
    for (; i < bytes.size(); ++i)
    {
        const auto c = static_cast<unsigned char>(bytes[i]);
        // Preserve complete UTF-8 code points and keep binary/control bytes out of logs.
        if (i >= 256 && (!validUtf8 || (c & 0xc0) != 0x80)) break;
        if (c < 32 || c == 127 || (!validUtf8 && c >= 128))
        {
            out += "\\x"; out += hex[c >> 4]; out += hex[c & 15];
        }
        else out += char(c);
    }
    if (i < bytes.size()) out += "...[truncated]";
    return out;
}
}
int wmain(int argc, wchar_t** argv)
{
    SetConsoleCP(CP_UTF8); SetConsoleOutputCP(CP_UTF8);
    std::cout << std::unitbuf;
    try
    {
        std::string host = "127.0.0.1";
        unsigned port = 7777, timeout = 10000;
#ifdef RME_NET_SERVER
        unsigned sessions = 1;
#else
        std::string message = "hello from RME";
        unsigned count = 3;
        bool interactive = false;
#endif
        for (int i = 1; i < argc; ++i)
        {
            std::string a = utf8(argv[i]);
            if (a == "--help")
            {
#ifdef RME_NET_SERVER
                std::cout << "rme_server [--listen=127.0.0.1] [--port=7777] [--sessions=1] [--timeout-ms=10000]\n";
#else
                std::cout << "rme_client [--connect=127.0.0.1] [--port=7777] [--message=text] [--count=3] [--interactive] [--timeout-ms=10000]\n";
#endif
                return 0;
            }
            if (a.rfind("--port=", 0) == 0) port = number(a.substr(7), 0, 65535);
            else if (a.rfind("--timeout-ms=", 0) == 0) timeout = number(a.substr(13), 20, 60000);
#ifdef RME_NET_SERVER
            else if (a.rfind("--listen=", 0) == 0) host = a.substr(9);
            else if (a.rfind("--sessions=", 0) == 0) sessions = number(a.substr(11), 1, 1024);
#else
            else if (a.rfind("--connect=", 0) == 0) host = a.substr(10);
            else if (a.rfind("--message=", 0) == 0) message = a.substr(10);
            else if (a.rfind("--count=", 0) == 0) count = number(a.substr(8), 1, 10000);
            else if (a == "--interactive") interactive = true;
#endif
            else throw std::runtime_error("unknown argument: " + a);
        }
#ifdef RME_NET_SERVER
        Listener listener(host, uint16_t(port), timeout);
        std::cout << "LISTEN address=" << host << " port=" << listener.port() << '\n';
        unsigned failed = 0;
        for (unsigned session = 1; session <= sessions; ++session)
        {
            auto peer = listener.accept();
            std::cout << "CONNECTED session=" << session << '\n';
            try
            {
                expect(peer, Type::Hello, 0, "RME/1");
                peer.send({Type::Welcome, 0, "RME server connected"});
                std::cout << "WELCOME session=" << session << '\n';
                uint32_t expected = 1;
                for (;;)
                {
                    Frame frame;
                    check(peer.receive(frame), "peer disconnected before Goodbye");
                    check(frame.sequence == expected && expected <= 10001, "invalid message sequence/budget");
                    if (frame.type == Type::Goodbye)
                    {
                        check(frame.payload.empty(), "Goodbye must be empty");
                        peer.send({Type::Goodbye, expected, {}});
                        peer.endSend();
                        check(!peer.receive(frame), "unexpected data after Goodbye");
                        std::cout << "CLOSED session=" << session << " messages=" << expected - 1 << " graceful=1\n";
                        break;
                    }
                    check(frame.type == Type::Data && expected <= 10000, "expected Data or Goodbye");
                    std::cout << "RECV session=" << session << " seq=" << expected << " bytes=" << frame.payload.size()
                              << " text=" << std::quoted(preview(frame.payload)) << '\n';
                    peer.send({Type::Reply, expected, frame.payload});
                    ++expected;
                }
            }
            catch (const std::exception& e)
            {
                ++failed;
                std::cerr << "SESSION_ERROR session=" << session << " reason=" << e.what() << '\n';
            }
        }
        return failed ? 1 : 0;
#else
        check(port != 0, "client port cannot be zero");
        check(message.size() <= maxPayload, "message too large");
        auto peer = Channel::connect(host, uint16_t(port), timeout);
        std::cout << "CONNECTED address=" << host << " port=" << port << '\n';
        peer.send({Type::Hello, 0, "RME/1"});
        expect(peer, Type::Welcome, 0, "RME server connected");
        std::cout << "WELCOME text=\"RME server connected\"\n";
        if (interactive) std::cout << "Enter text; /quit or EOF disconnects. Server idle timeout applies.\n";
        uint32_t sequence = 1;
        for (; sequence <= 10000; ++sequence)
        {
            if (interactive)
            {
                if (!std::getline(std::cin, message) || message == "/quit") break;
                check(message.size() <= maxPayload, "message too large");
            }
            else if (sequence > count) break;
            const auto start = std::chrono::steady_clock::now();
            peer.send({Type::Data, sequence, message});
            expect(peer, Type::Reply, sequence, message);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            std::cout << "REPLY seq=" << sequence << " bytes=" << message.size() << " rtt_ms=" << std::fixed
                      << std::setprecision(3) << ms << " text=" << std::quoted(preview(message)) << '\n';
        }
        peer.send({Type::Goodbye, sequence, {}});
        expect(peer, Type::Goodbye, sequence, {});
        peer.endSend();
        Frame extra;
        check(!peer.receive(extra), "unexpected data after Goodbye");
        std::cout << "CLOSED messages=" << sequence - 1 << " graceful=1\n";
        return 0;
#endif
    }
    catch (const std::exception& e)
    {
        std::cerr << "ERROR " << e.what() << '\n';
        return 1;
    }
}
