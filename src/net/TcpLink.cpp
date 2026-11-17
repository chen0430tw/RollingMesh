// Include Winsock2 before any header that could transitively include Windows.h.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include "rme/net/TcpLink.hpp"
#include <array>
#include <chrono>
#include <stdexcept>
#include <utility>
#include <vector>

namespace rme::net::tcp
{
namespace
{
using Clock = std::chrono::steady_clock;
using Deadline = Clock::time_point;
[[noreturn]] void fail(const char* operation, int error = WSAGetLastError())
{
    throw std::runtime_error(std::string(operation) + " failed (Winsock " + std::to_string(error) + ")");
}
void require(bool condition, const char* reason)
{
    if (!condition) throw std::runtime_error(reason);
}
void validateTimeout(unsigned ms) { require(ms >= 20 && ms <= 60000, "timeout must be 20..60000 ms"); }
struct Runtime
{
    Runtime()
    {
        WSADATA data{};
        const int result = WSAStartup(MAKEWORD(2, 2), &data);
        if (result) fail("WSAStartup", result);
        if (data.wVersion != MAKEWORD(2, 2))
        {
            WSACleanup();
            throw std::runtime_error("Winsock 2.2 unavailable");
        }
    }
    ~Runtime() { WSACleanup(); }
};
struct Socket
{
    // Runtime outlives the socket, including accepted channels after listener destruction.
    std::shared_ptr<Runtime> runtime;
    SOCKET value = INVALID_SOCKET;
    explicit Socket(std::shared_ptr<Runtime> r) : runtime(std::move(r)) {}
    ~Socket() { if (value != INVALID_SOCKET) closesocket(value); }
    void create()
    {
        value = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (value == INVALID_SOCKET) fail("socket");
    }
    void nonblocking()
    {
        u_long mode = 1;
        if (ioctlsocket(value, FIONBIO, &mode) == SOCKET_ERROR) fail("ioctlsocket");
    }
};
sockaddr_in address(const std::string& ipv4, uint16_t port)
{
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    require(InetPtonA(AF_INET, ipv4.c_str(), &a.sin_addr) == 1, "expected numeric IPv4 address");
    return a;
}
void wait(SOCKET s, bool writing, Deadline deadline)
{
    const auto left = std::chrono::duration_cast<std::chrono::microseconds>(deadline - Clock::now()).count();
    require(left > 0, "TCP operation timed out");
    timeval tv{static_cast<long>(left / 1000000), static_cast<long>(left % 1000000)};
    fd_set ready, errors;
    FD_ZERO(&ready); FD_SET(s, &ready);
    FD_ZERO(&errors); FD_SET(s, &errors);
    const int result = select(0, writing ? nullptr : &ready, writing ? &ready : nullptr, &errors, &tv);
    if (result == SOCKET_ERROR) fail("select");
    require(result != 0, "TCP operation timed out");
    if (FD_ISSET(s, &errors))
    {
        int error = 0, size = sizeof(error);
        if (getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&error), &size) == SOCKET_ERROR)
            fail("getsockopt");
        fail("socket readiness", error);
    }
}
bool readExact(SOCKET s, char* data, size_t bytes, Deadline deadline, bool allowEof)
{
    size_t done = 0;
    while (done < bytes)
    {
        wait(s, false, deadline);
        const int n = recv(s, data + done, static_cast<int>(bytes - done), 0);
        if (n == 0)
        {
            if (allowEof && done == 0) return false;
            throw std::runtime_error("truncated TCP frame");
        }
        if (n == SOCKET_ERROR)
        {
            const int error = WSAGetLastError();
            if (error == WSAEWOULDBLOCK) continue;
            fail("recv", error);
        }
        done += static_cast<size_t>(n);
    }
    return true;
}
void writeAll(SOCKET s, const char* data, size_t bytes, Deadline deadline)
{
    size_t done = 0;
    while (done < bytes)
    {
        wait(s, true, deadline);
        const int n = ::send(s, data + done, static_cast<int>(bytes - done), 0);
        if (n == SOCKET_ERROR)
        {
            const int error = WSAGetLastError();
            if (error == WSAEWOULDBLOCK) continue;
            fail("send", error);
        }
        require(n > 0, "send made no progress");
        done += static_cast<size_t>(n);
    }
}
void put16(char* p, uint16_t x) { p[0] = char(x >> 8); p[1] = char(x); }
void put32(char* p, uint32_t x) { for (int i = 0; i < 4; ++i) p[i] = char(x >> (24 - i * 8)); }
uint16_t get16(const char* p) { return (uint16_t(uint8_t(p[0])) << 8) | uint8_t(p[1]); }
uint32_t get32(const char* p)
{
    uint32_t x = 0;
    for (int i = 0; i < 4; ++i) x = (x << 8) | uint8_t(p[i]);
    return x;
}
void validType(Type type)
{
    require(type >= Type::Hello && type <= Type::Goodbye, "unknown TCP message type");
}
} // namespace

struct Channel::Impl : Socket
{
    unsigned timeout;
    bool ended = false;
    Impl(std::shared_ptr<Runtime> r, unsigned t) : Socket(std::move(r)), timeout(t) {}
    Deadline deadline() const { return Clock::now() + std::chrono::milliseconds(timeout); }
};
struct Listener::Impl : Socket
{
    unsigned timeout;
    uint16_t boundPort = 0;
    explicit Impl(unsigned t) : Socket(std::make_shared<Runtime>()), timeout(t) {}
};
Channel::Channel() = default;
Channel::Channel(std::unique_ptr<Impl> p) : impl(std::move(p)) {}
Channel::~Channel() = default;
Channel::Channel(Channel&&) noexcept = default;
Channel& Channel::operator=(Channel&&) noexcept = default;
Channel Channel::connect(const std::string& ipv4, uint16_t port, unsigned timeoutMs)
{
    validateTimeout(timeoutMs);
    require(port != 0, "connect port must not be zero");
    auto p = std::make_unique<Impl>(std::make_shared<Runtime>(), timeoutMs);
    const auto a = address(ipv4, port);
    p->create(); p->nonblocking();
    const int result = ::connect(p->value, reinterpret_cast<const sockaddr*>(&a), sizeof(a));
    if (result == SOCKET_ERROR)
    {
        const int error = WSAGetLastError();
        if (error != WSAEWOULDBLOCK && error != WSAEINPROGRESS) fail("connect", error);
        wait(p->value, true, p->deadline());
        int status = 0, size = sizeof(status);
        if (getsockopt(p->value, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&status), &size) == SOCKET_ERROR)
            fail("connect status");
        if (status) fail("connect", status);
    }
    const BOOL noDelay = TRUE;
    if (setsockopt(p->value, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay)) == SOCKET_ERROR)
        fail("TCP_NODELAY");
    return Channel(std::move(p));
}
void Channel::send(const Frame& frame)
{
    require(impl && !impl->ended, "channel not open for sending");
    require(frame.payload.size() <= maxPayload, "TCP payload exceeds 65536 bytes");
    validType(frame.type);
    std::array<char, 16> header{};
    put32(header.data(), 0x524d4554); // RMET, network byte order.
    put16(header.data() + 4, 1);
    put16(header.data() + 6, uint16_t(frame.type));
    put32(header.data() + 8, frame.sequence);
    put32(header.data() + 12, uint32_t(frame.payload.size()));
    const auto deadline = impl->deadline();
    writeAll(impl->value, header.data(), header.size(), deadline);
    writeAll(impl->value, frame.payload.data(), frame.payload.size(), deadline);
}
bool Channel::receive(Frame& output)
{
    require(bool(impl), "channel is not connected");
    std::array<char, 16> header{};
    const auto deadline = impl->deadline();
    if (!readExact(impl->value, header.data(), header.size(), deadline, true)) return false;
    require(get32(header.data()) == 0x524d4554 && get16(header.data() + 4) == 1,
            "TCP protocol magic/version mismatch");
    Frame result;
    result.type = Type(get16(header.data() + 6));
    validType(result.type);
    result.sequence = get32(header.data() + 8);
    const uint32_t length = get32(header.data() + 12);
    require(length <= maxPayload, "TCP payload exceeds 65536 bytes");
    result.payload.resize(length);
    readExact(impl->value, result.payload.data(), length, deadline, false);
    output = std::move(result);
    return true;
}
void Channel::endSend()
{
    require(bool(impl), "channel is not connected");
    if (!impl->ended)
    {
        if (shutdown(impl->value, SD_SEND) == SOCKET_ERROR) fail("shutdown");
        impl->ended = true;
    }
}
Listener::Listener(const std::string& ipv4, uint16_t port, unsigned timeoutMs)
{
    validateTimeout(timeoutMs);
    auto p = std::make_unique<Impl>(timeoutMs);
    const auto a = address(ipv4, port);
    p->create();
    const BOOL exclusive = TRUE;
    if (setsockopt(p->value, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                   reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) == SOCKET_ERROR)
        fail("SO_EXCLUSIVEADDRUSE");
    if (bind(p->value, reinterpret_cast<const sockaddr*>(&a), sizeof(a)) == SOCKET_ERROR) fail("bind");
    if (listen(p->value, 4) == SOCKET_ERROR) fail("listen");
    p->nonblocking();
    sockaddr_in bound{}; int size = sizeof(bound);
    if (getsockname(p->value, reinterpret_cast<sockaddr*>(&bound), &size) == SOCKET_ERROR) fail("getsockname");
    p->boundPort = ntohs(bound.sin_port);
    impl = std::move(p);
}
Listener::~Listener() = default;
uint16_t Listener::port() const { return impl->boundPort; }
Channel Listener::accept()
{
    const auto deadline = Clock::now() + std::chrono::milliseconds(impl->timeout);
    for (;;)
    {
        wait(impl->value, false, deadline);
        auto p = std::make_unique<Channel::Impl>(impl->runtime, impl->timeout);
        p->value = ::accept(impl->value, nullptr, nullptr);
        if (p->value == INVALID_SOCKET)
        {
            const int error = WSAGetLastError();
            if (error == WSAEWOULDBLOCK) continue;
            fail("accept", error);
        }
        p->nonblocking();
        const BOOL noDelay = TRUE;
        if (setsockopt(p->value, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&noDelay), sizeof(noDelay)) == SOCKET_ERROR)
            fail("TCP_NODELAY");
        return Channel(std::move(p));
    }
}
} // namespace rme::net::tcp
