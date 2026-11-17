#pragma once
#include "rme/math/Vec.hpp"
#include "rme/physics/Collision.hpp"
#include "rme/runtime/WorldClock.hpp"
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>
namespace rme::net
{
constexpr unsigned maxPlayers = 32, tickRate = time::frequency, snapshotRate = 30;
constexpr uint32_t protocolTag = 0x524d4502;
struct Address
{
    std::string host = "127.0.0.1";
    uint16_t port = 7777;
};
Address parseAddress(const std::string &, bool allowZero = false);
struct MoveInput
{
    float x = 0, z = 0;
    bool sprint = false;
};
struct PlayerState
{
    uint32_t id = 0, lastInput = 0;
    Vec3 position{};
    float yaw = 0;
};
struct World
{
    float floor = 0, minX = -6.35f, maxX = 6.35f, minZ = -6.35f, maxZ = 6.35f;
    Vec3 spawn{-5, 0, -5};
    std::vector<AABB> boxes;
    void validate() const;
    uint64_t hash() const;
    void simulate(PlayerState &, MoveInput, float dt) const;
};
World loadWorld(const std::string &scene);
enum class MessageType : uint8_t
{
    Hello = 1,
    Welcome = 2,
    Input = 3,
    Snapshot = 4,
    ClockRequest = 5,
    ClockReply = 6
};
struct Message
{
    MessageType type = MessageType::Hello;
    uint32_t id = 0, sequence = 0;
    uint64_t tick = 0, world = 0;
    uint64_t clientTime = 0, serverReceive = 0, serverSend = 0, worldTime = 0;
    float timeScale = 1;
    MoveInput input;
    std::vector<PlayerState> players;
};
std::vector<uint8_t> encode(const Message &);
bool decode(std::span<const uint8_t>, Message &);
bool newerSequence(uint32_t candidate, uint32_t previous);
struct Statistics
{
    uint64_t sent = 0, received = 0, rejected = 0, snapshots = 0, droppedTicks = 0;
};
class Server
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    Server(Address, World = {}, unsigned capacity = maxPlayers, time::Options clock = {});
    ~Server();
    Server(const Server &) = delete;
    Server &operator=(const Server &) = delete;
    void update(double elapsed);
    uint16_t port() const;
    uint64_t tick() const;
    double worldSeconds() const;
    double timeScale() const;
    void setTimeScale(double);
    std::vector<PlayerState> players() const;
    const Statistics &statistics() const;
};
enum class Connection
{
    Disconnected,
    Connecting,
    Connected,
    Disconnecting,
    Failed
};
const char *connectionName(Connection);
class Client
{
    struct Impl;
    std::unique_ptr<Impl> impl;

  public:
    explicit Client(uint64_t worldHash);
    ~Client();
    Client(const Client &) = delete;
    Client &operator=(const Client &) = delete;
    void connect(Address);
    void disconnect();
    void update(double elapsed, MoveInput = {});
    Connection connection() const;
    uint32_t id() const;
    uint64_t serverTick() const;
    double worldSeconds() const;
    double renderSeconds() const;
    const time::SyncStatus &clockStatus() const;
    uint32_t disconnectReason() const;
    const Statistics &statistics() const;
    std::vector<PlayerState> players(bool interpolate = true) const;
};
struct Options
{
    bool enabled = false, host = false, report = false;
    Address address;
    bool parse(const std::string &);
};
} // namespace rme::net
