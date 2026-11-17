#pragma once
#include <cstdint>
#include <memory>
#include <string>

namespace rme::net::tcp
{
constexpr uint32_t maxPayload = 65536;
enum class Type : uint16_t { Hello = 1, Welcome = 2, Data = 3, Reply = 4, Goodbye = 5 };
struct Frame
{
    Type type = Type::Data;
    uint32_t sequence = 0;
    std::string payload;
};

// Move-only, deadline-bounded TCP transport. Call on a network/worker thread,
// not a render thread: operations can wait until their configured deadline.
class Channel
{
    struct Impl;
    std::unique_ptr<Impl> impl;
    explicit Channel(std::unique_ptr<Impl>);
    friend class Listener;
public:
    Channel();
    ~Channel();
    Channel(Channel&&) noexcept;
    Channel& operator=(Channel&&) noexcept;
    Channel(const Channel&) = delete;
    Channel& operator=(const Channel&) = delete;
    static Channel connect(const std::string& ipv4, uint16_t port, unsigned timeoutMs = 10000);
    void send(const Frame&);
    // false only for an orderly EOF before the next frame. Truncation throws.
    bool receive(Frame&);
    void endSend();
};

class Listener
{
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    explicit Listener(const std::string& ipv4 = "127.0.0.1", uint16_t port = 7777,
                      unsigned timeoutMs = 10000);
    ~Listener();
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;
    Channel accept();
    uint16_t port() const;
};
} // namespace rme::net::tcp
