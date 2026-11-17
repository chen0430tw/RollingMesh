#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "rme/net/Network.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <enet/enet.h>
#include <map>
#include <stdexcept>

namespace rme::net
{
namespace
{
using Clock = std::chrono::steady_clock;
enum Reason : uint32_t
{
    Normal = 0,
    Protocol = 1,
    WrongWorld = 2,
    Full = 3,
    Timeout = 4,
    Rate = 5
};
struct Runtime
{
    Runtime()
    {
        if (enet_initialize() != 0)
            throw std::runtime_error("ENet initialization failed");
    }
    ~Runtime()
    {
        enet_deinitialize();
    }
};
void runtime()
{
    static Runtime initialized;
}
void validDelta(double dt)
{
    if (!std::isfinite(dt) || dt < 0 || dt > 3600)
        throw std::invalid_argument("invalid network elapsed time");
}
ENetAddress resolve(Address address, bool server)
{
    ENetAddress result{};
    result.port = address.port;
    if (server && address.host == "0.0.0.0")
        result.host = ENET_HOST_ANY;
    else if (enet_address_set_host(&result, address.host.c_str()) != 0)
        throw std::runtime_error("cannot resolve network host: " + address.host);
    if (!server && !address.port)
        throw std::invalid_argument("connect port cannot be zero");
    return result;
}
ENetHost *host(const ENetAddress *address, unsigned capacity)
{
    runtime();
    auto *result = enet_host_create(address, capacity, 2, 0, 0);
    if (!result)
        throw std::runtime_error("ENet host creation/bind failed");
    result->maximumPacketSize = 1200;
    result->maximumWaitingData = 65536;
    result->checksum = enet_crc32;
    return result;
}
void send(ENetPeer *peer, const Message &message, bool reliable, Statistics &stats)
{
    auto bytes = encode(message);
    auto *packet = enet_packet_create(bytes.data(), bytes.size(), reliable ? ENET_PACKET_FLAG_RELIABLE : 0);
    if (!packet)
        throw std::runtime_error("ENet packet allocation failed");
    if (enet_peer_send(peer, reliable ? 0 : 1, packet) != 0)
    {
        enet_packet_destroy(packet);
        throw std::runtime_error("ENet send queue failed");
    }
    ++stats.sent;
}
void timeoutPeer(ENetPeer *peer)
{
    enet_peer_timeout(peer, 8, 1000, 5000);
}
double age(Clock::time_point start)
{
    return std::chrono::duration<double>(Clock::now() - start).count();
}
} // namespace

struct Server::Impl
{
    struct Peer
    {
        PlayerState player;
        MoveInput input;
        bool active = false, hasSequence = false;
        Clock::time_point received = Clock::now(), inputTime = Clock::now(), window = Clock::now();
        unsigned packets = 0;
    };
    ENetHost *net;
    World world;
    time::WorldClock clock;
    Clock::time_point started = Clock::now(), frameStart = Clock::now();
    uint32_t snapshotSequence = 0;
    uint64_t worldHash, ticks = 0;
    uint32_t nextId = 1;
    unsigned capacity;
    double snapshotDebt = 0;
    Statistics stats;
    std::map<ENetPeer *, Peer> peers;
    Impl(Address a, World w, unsigned c, time::Options o)
        : net(nullptr), world(std::move(w)), clock(o.start, o.scale), worldHash(world.hash()), capacity(c)
    {
        if (!c || c > maxPlayers)
            throw std::invalid_argument("server capacity must be 1..32");
        runtime();
        auto address = resolve(a, true);
        net = host(&address, c + 4);
    }
    ~Impl()
    {
        for (auto &[peer, state] : peers)
            enet_peer_disconnect_now(peer, Normal);
        enet_host_destroy(net);
    }
    void reject(ENetPeer *peer, Reason reason)
    {
        ++stats.rejected;
        enet_peer_disconnect_now(peer, reason);
        peers.erase(peer);
    }
    std::vector<PlayerState> players() const
    {
        std::vector<PlayerState> result;
        for (const auto &[_, state] : peers)
            if (state.active)
                result.push_back(state.player);
        std::sort(result.begin(), result.end(), [](auto &a, auto &b) { return a.id < b.id; });
        return result;
    }
    void receive(ENetEvent &event)
    {
        auto it = peers.find(event.peer);
        if (it == peers.end())
            return;
        auto &state = it->second;
        if (age(state.window) >= 1)
        {
            state.window = Clock::now();
            state.packets = 0;
        }
        if (++state.packets > 240)
        {
            reject(event.peer, Rate);
            return;
        }
        Message message;
        if (!decode({event.packet->data, event.packet->dataLength}, message))
        {
            reject(event.peer, Protocol);
            return;
        }
        ++stats.received;
        if (message.type == MessageType::Hello && event.channelID == 0 && !state.active)
        {
            if (message.world != worldHash)
            {
                reject(event.peer, WrongWorld);
                return;
            }
            if (players().size() >= capacity)
            {
                reject(event.peer, Full);
                return;
            }
            state.active = true;
            state.player.id = nextId++;
            // IDs are monotonic within this session, with bounded local spawn offsets.
            state.player.position = world.spawn;
            state.player.position.x += float((state.player.id - 1) % 4) * .85f;
            state.player.position.z += float(((state.player.id - 1) / 4) % 4) * .85f;
            world.simulate(state.player, {}, 0);
            Message welcome;
            welcome.type = MessageType::Welcome;
            welcome.id = state.player.id;
            welcome.world = worldHash;
            welcome.tick = ticks;
            welcome.worldTime = time::micros(clock.seconds());
            welcome.timeScale = float(clock.scale());
            send(event.peer, welcome, true, stats);
        }
        else if (message.type == MessageType::ClockRequest && event.channelID == 1 && state.active)
        {
            if (message.world != worldHash)
            {
                reject(event.peer, WrongWorld);
                return;
            }
            auto receiveAt = time::micros(age(started));
            Message reply;
            reply.type = MessageType::ClockReply;
            reply.world = worldHash;
            reply.sequence = message.sequence;
            reply.clientTime = message.clientTime;
            reply.serverReceive = receiveAt;
            reply.serverSend = time::micros(age(started));
            reply.worldTime = time::micros(clock.seconds() + age(frameStart) * clock.scale());
            reply.timeScale = float(clock.scale());
            send(event.peer, reply, false, stats);
        }
        else if (message.type == MessageType::Input && event.channelID == 1 && state.active)
        {
            if (!state.hasSequence || newerSequence(message.sequence, state.player.lastInput))
            {
                state.input = message.input;
                state.player.lastInput = message.sequence;
                state.hasSequence = true;
                state.inputTime = Clock::now();
            }
        }
        else
        {
            reject(event.peer, Protocol);
            return;
        }
        state.received = Clock::now();
    }
    void update(double dt)
    {
        validDelta(dt);
        auto frame = clock.advance(dt);
        frameStart = Clock::now();
        ticks = frame.tick;
        stats.droppedTicks += frame.dropped;
        ENetEvent event{};
        for (unsigned i = 0; i < 256; ++i)
        {
            const int result = enet_host_service(net, &event, 0);
            if (result < 0)
                throw std::runtime_error("ENet server service failed");
            if (!result)
                break;
            if (event.type == ENET_EVENT_TYPE_CONNECT)
            {
                if (event.data != protocolTag)
                {
                    reject(event.peer, Protocol);
                    continue;
                }
                timeoutPeer(event.peer);
                peers[event.peer] = Peer{};
            }
            else if (event.type == ENET_EVENT_TYPE_DISCONNECT)
                peers.erase(event.peer);
            else if (event.type == ENET_EVENT_TYPE_RECEIVE)
            {
                // Packet ownership is released even if decoding or response creation throws.
                std::unique_ptr<ENetPacket, decltype(&enet_packet_destroy)> packet(event.packet, enet_packet_destroy);
                receive(event);
            }
        }
        for (auto it = peers.begin(); it != peers.end();)
        {
            if (age(it->second.received) > 5)
            {
                enet_peer_disconnect_now(it->first, Timeout);
                it = peers.erase(it);
            }
            else
                ++it;
        }
        for (unsigned i = 0; i < frame.steps; ++i)
            for (auto &[_, state] : peers)
                if (state.active)
                    world.simulate(state.player, age(state.inputTime) <= .25 ? state.input : MoveInput{},
                                   1.f / tickRate);
        // Membership/time-rate changes still propagate when world time is paused.
        snapshotDebt += dt;
        if (snapshotDebt >= 1. / snapshotRate)
        {
            snapshotDebt = std::fmod(snapshotDebt, 1. / snapshotRate);
            Message snapshot;
            snapshot.type = MessageType::Snapshot;
            snapshot.world = worldHash;
            snapshot.tick = ticks;
            snapshot.sequence = ++snapshotSequence;
            snapshot.worldTime = time::micros(clock.seconds());
            snapshot.timeScale = float(clock.scale());
            snapshot.players = players();
            for (auto &[peer, state] : peers)
                if (state.active)
                    send(peer, snapshot, false, stats);
            ++stats.snapshots;
        }
        enet_host_flush(net);
    }
};
Server::Server(Address a, World w, unsigned c, time::Options o) : impl(std::make_unique<Impl>(a, std::move(w), c, o))
{
}
Server::~Server() = default;
void Server::update(double dt)
{
    impl->update(dt);
}
uint16_t Server::port() const
{
    return impl->net->address.port;
}
uint64_t Server::tick() const
{
    return impl->ticks;
}
double Server::worldSeconds() const
{
    return impl->clock.seconds();
}
double Server::timeScale() const
{
    return impl->clock.scale();
}
void Server::setTimeScale(double scale)
{
    impl->clock.setScale(scale);
}
std::vector<PlayerState> Server::players() const
{
    return impl->players();
}
const Statistics &Server::statistics() const
{
    return impl->stats;
}

struct Client::Impl
{
    struct Snapshot
    {
        double worldTime;
        std::vector<PlayerState> players;
    };
    ENetHost *net;
    ENetPeer *peer = nullptr;
    uint64_t worldHash, tick = 0;
    uint32_t id = 0, sequence = 0, reason = 0;
    Connection state = Connection::Disconnected;
    Statistics stats;
    double debt = 0, syncDebt = 1;
    time::SynchronizedClock timeline;
    uint32_t syncSequence = 0, snapshotSequence = 0;
    bool hasSnapshot = false;
    std::map<uint32_t, uint64_t> probes;
    Clock::time_point received = Clock::now();
    std::deque<Snapshot> snapshots;
    explicit Impl(uint64_t hash) : net(host(nullptr, 1)), worldHash(hash)
    {
    }
    ~Impl()
    {
        if (peer)
            enet_peer_disconnect_now(peer, Normal);
        enet_host_destroy(net);
    }
    void fail(uint32_t why)
    {
        reason = why;
        state = Connection::Failed;
        if (peer)
            enet_peer_reset(peer);
        peer = nullptr;
        snapshots.clear();
        id = 0;
    }
    void connect(Address a)
    {
        if (peer)
            throw std::logic_error("already connecting/connected");
        const auto address = resolve(a, false);
        peer = enet_host_connect(net, &address, 2, protocolTag);
        if (!peer)
            throw std::runtime_error("ENet connect allocation failed");
        timeoutPeer(peer);
        state = Connection::Connecting;
        reason = 0;
        tick = id = sequence = 0;
        debt = 0;
        syncDebt = 1;
        syncSequence = snapshotSequence = 0;
        hasSnapshot = false;
        probes.clear();
        timeline.reset();
        snapshots.clear();
        received = Clock::now();
        enet_host_flush(net);
    }
    void update(double dt, MoveInput input)
    {
        validDelta(dt);
        if (!std::isfinite(input.x) || !std::isfinite(input.z) || std::abs(input.x) > 1 || std::abs(input.z) > 1)
            throw std::invalid_argument("invalid client input");
        // An idle ENet host has not sent/bound its UDP socket yet on Windows.
        if (!peer)
            return;
        timeline.advance(dt);
        ENetEvent event{};
        for (unsigned i = 0; i < 128; ++i)
        {
            const int result = enet_host_service(net, &event, 0);
            if (result < 0)
                throw std::runtime_error("ENet client service failed");
            if (!result)
                break;
            if (event.type == ENET_EVENT_TYPE_CONNECT && state == Connection::Connecting)
            {
                Message hello;
                hello.type = MessageType::Hello;
                hello.world = worldHash;
                send(peer, hello, true, stats);
            }
            else if (event.type == ENET_EVENT_TYPE_DISCONNECT)
            {
                reason = event.data;
                state = state == Connection::Disconnecting ? Connection::Disconnected : Connection::Failed;
                peer = nullptr;
                id = 0;
                snapshots.clear();
            }
            else if (event.type == ENET_EVENT_TYPE_RECEIVE)
            {
                std::unique_ptr<ENetPacket, decltype(&enet_packet_destroy)> packet(event.packet, enet_packet_destroy);
                Message message;
                if (!decode({event.packet->data, event.packet->dataLength}, message) || message.world != worldHash)
                {
                    ++stats.rejected;
                    fail(Protocol);
                    continue;
                }
                ++stats.received;
                if (message.type == MessageType::Welcome && event.channelID == 0 && state == Connection::Connecting)
                {
                    id = message.id;
                    tick = message.tick;
                    timeline.seed(time::seconds(message.worldTime), message.timeScale);
                    state = Connection::Connected;
                }
                else if (message.type == MessageType::Snapshot && event.channelID == 1 &&
                         state == Connection::Connected)
                {
                    if (!hasSnapshot || newerSequence(message.sequence, snapshotSequence))
                    {
                        tick = message.tick;
                        hasSnapshot = true;
                        snapshotSequence = message.sequence;
                        timeline.setScale(message.timeScale);
                        snapshots.push_back({time::seconds(message.worldTime), std::move(message.players)});
                        while (snapshots.size() > 32)
                            snapshots.pop_front();
                        // Stay ~100ms behind server; no extrapolation/prediction.
                        // The presentation timestamp is derived from the synchronized world clock.
                        ++stats.snapshots;
                    }
                }
                else if (message.type == MessageType::ClockReply && event.channelID == 1 &&
                         state == Connection::Connected)
                {
                    auto probe = probes.find(message.sequence);
                    if (probe != probes.end() && probe->second == message.clientTime)
                    {
                        timeline.observe(time::seconds(message.clientTime), time::seconds(message.serverReceive),
                                         time::seconds(message.serverSend), timeline.realSeconds(),
                                         time::seconds(message.worldTime), message.timeScale);
                        probes.erase(probe);
                    }
                }
                // The snapshot channel can arrive before reliable Welcome: ignore it.
                else if (!((message.type == MessageType::Snapshot || message.type == MessageType::ClockReply) &&
                           (state == Connection::Connecting || state == Connection::Disconnecting)))
                {
                    ++stats.rejected;
                    fail(Protocol);
                    continue;
                }
                received = Clock::now();
            }
        }
        if (peer && age(received) > 5)
        {
            if (state == Connection::Disconnecting)
            {
                enet_peer_reset(peer);
                peer = nullptr;
                state = Connection::Disconnected;
                id = 0;
                snapshots.clear();
            }
            else
                fail(Timeout);
        }
        if (state == Connection::Connected)
        {
            syncDebt += dt;
            for (auto it = probes.begin(); it != probes.end();)
            {
                if (timeline.realSeconds() - time::seconds(it->second) > 2)
                    it = probes.erase(it);
                else
                    ++it;
            }
            if (syncDebt >= 1 && probes.size() < 4)
            {
                syncDebt = 0;
                Message request;
                request.type = MessageType::ClockRequest;
                request.world = worldHash;
                request.sequence = ++syncSequence;
                request.clientTime = time::micros(timeline.realSeconds());
                probes[request.sequence] = request.clientTime;
                send(peer, request, false, stats);
            }
            debt += dt;
            if (debt >= 1. / snapshotRate)
            {
                debt = std::fmod(debt, 1. / snapshotRate);
                Message movement;
                movement.type = MessageType::Input;
                movement.sequence = ++sequence;
                movement.input = input;
                send(peer, movement, false, stats);
            }
        }
        enet_host_flush(net);
    }
    std::vector<PlayerState> players(bool interpolate) const
    {
        if (snapshots.empty())
            return {};
        auto result = snapshots.back().players;
        if (!interpolate || snapshots.size() < 2)
            return result;
        const double renderTime = std::max(0., timeline.worldSeconds() - .1 * timeline.status().scale);
        const Snapshot *a = &snapshots.front(), *b = &snapshots.back();
        for (size_t i = 1; i < snapshots.size(); ++i)
            if (snapshots[i].worldTime >= renderTime)
            {
                a = &snapshots[i - 1];
                b = &snapshots[i];
                break;
            }
        const float t = b->worldTime > a->worldTime
                            ? float(std::clamp((renderTime - a->worldTime) / (b->worldTime - a->worldTime), 0., 1.))
                            : 1.f;
        // Membership comes from the latest snapshot, preventing stale disconnect ghosts.
        for (auto &p : result)
            if (p.id != id)
            {
                auto old = std::find_if(a->players.begin(), a->players.end(), [&](auto &q) { return q.id == p.id; });
                auto next = std::find_if(b->players.begin(), b->players.end(), [&](auto &q) { return q.id == p.id; });
                if (old != a->players.end() && next != b->players.end())
                {
                    p.position = old->position * (1 - t) + next->position * t;
                    p.yaw = old->yaw + std::remainder(next->yaw - old->yaw, 6.2831853f) * t;
                }
            }
        return result;
    }
};
Client::Client(uint64_t hash) : impl(std::make_unique<Impl>(hash))
{
}
Client::~Client() = default;
void Client::connect(Address a)
{
    impl->connect(a);
}
void Client::disconnect()
{
    if (!impl->peer)
        return;
    if (impl->state == Connection::Connecting)
    {
        enet_peer_reset(impl->peer);
        impl->peer = nullptr;
        impl->state = Connection::Disconnected;
        impl->id = 0;
        impl->snapshots.clear();
        return;
    }
    enet_peer_disconnect(impl->peer, Normal);
    impl->state = Connection::Disconnecting;
    impl->received = Clock::now();
    enet_host_flush(impl->net);
}
void Client::update(double dt, MoveInput input)
{
    impl->update(dt, input);
}
Connection Client::connection() const
{
    return impl->state;
}
uint32_t Client::id() const
{
    return impl->id;
}
uint64_t Client::serverTick() const
{
    return impl->tick;
}
double Client::worldSeconds() const
{
    return impl->timeline.worldSeconds();
}
double Client::renderSeconds() const
{
    return std::max(0., worldSeconds() - .1 * impl->timeline.status().scale);
}
const time::SyncStatus &Client::clockStatus() const
{
    return impl->timeline.status();
}
uint32_t Client::disconnectReason() const
{
    return impl->reason;
}
const Statistics &Client::statistics() const
{
    return impl->stats;
}
std::vector<PlayerState> Client::players(bool interpolate) const
{
    return impl->players(interpolate);
}
} // namespace rme::net
