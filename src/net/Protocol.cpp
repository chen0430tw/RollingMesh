#include "rme/net/Network.hpp"
#include "rme/scene/SceneFile.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <set>
#include <stdexcept>
namespace rme::net
{
namespace
{
void require(bool b, const char *s)
{
    if (!b)
        throw std::invalid_argument(s);
}
bool finite(float x)
{
    return std::isfinite(x) && std::abs(x) <= 10000;
}
struct Writer
{
    std::vector<uint8_t> b;
    void u8(uint8_t x)
    {
        b.push_back(x);
    }
    void u16(uint16_t x)
    {
        u8(uint8_t(x >> 8));
        u8(uint8_t(x));
    }
    void u32(uint32_t x)
    {
        u16(uint16_t(x >> 16));
        u16(uint16_t(x));
    }
    void u64(uint64_t x)
    {
        u32(uint32_t(x >> 32));
        u32(uint32_t(x));
    }
    void f(float x)
    {
        require(finite(x), "nonfinite/out-of-range network float");
        u32(std::bit_cast<uint32_t>(x));
    }
};
struct Reader
{
    std::span<const uint8_t> b;
    size_t p = 0;
    uint8_t u8()
    {
        if (p == b.size())
            throw std::invalid_argument("short packet");
        return b[p++];
    }
    uint16_t u16()
    {
        auto x = u8();
        return uint16_t((uint16_t(x) << 8) | u8());
    }
    uint32_t u32()
    {
        auto x = u16();
        return (uint32_t(x) << 16) | u16();
    }
    uint64_t u64()
    {
        auto x = u32();
        return (uint64_t(x) << 32) | u32();
    }
    float f()
    {
        float x = std::bit_cast<float>(u32());
        require(finite(x), "invalid network float");
        return x;
    }
};
void validInput(MoveInput in)
{
    require(std::isfinite(in.x) && std::isfinite(in.z) && std::abs(in.x) <= 1 && std::abs(in.z) <= 1,
            "input axes must be finite and in [-1,1]");
}
} // namespace
bool newerSequence(uint32_t a, uint32_t b)
{
    return a != b && uint32_t(a - b) < 0x80000000u;
}
Address parseAddress(const std::string &s, bool zero)
{
    auto at = s.rfind(':');
    require(at != std::string::npos && at > 0 && s.find(':') == at, "address must be IPv4-or-hostname:port");
    Address a;
    a.host = s.substr(0, at);
    require(a.host.size() <= 253 && a.host.find_first_of(" \t\r\n") == std::string::npos, "invalid hostname");
    size_t n = 0;
    auto port = s.substr(at + 1);
    require(!port.empty() && port.find_first_not_of("0123456789") == std::string::npos, "invalid port");
    auto p = std::stoul(port, &n);
    require(n == s.size() - at - 1 && p <= 65535 && (zero || p > 0), "invalid port");
    a.port = uint16_t(p);
    return a;
}
bool Options::parse(const std::string &a)
{
    if (a == "--host")
    {
        require(!enabled || host, "cannot combine --host and --connect");
        enabled = host = true;
        return true;
    }
    if (a == "--net-report")
    {
        report = true;
        return true;
    }
    if (a.rfind("--host=", 0) == 0)
    {
        require(!enabled || host, "cannot combine --host and --connect");
        enabled = host = true;
        address = parseAddress(a.substr(7), true);
        return true;
    }
    if (a.rfind("--connect=", 0) == 0)
    {
        require(!enabled || !host, "cannot combine --host and --connect");
        enabled = true;
        host = false;
        address = parseAddress(a.substr(10));
        return true;
    }
    return false;
}
std::vector<uint8_t> encode(const Message &m)
{
    Writer w;
    w.u32(0x524d4531);
    w.u16(2);
    w.u8(uint8_t(m.type));
    w.u8(0);
    auto worldTime = [&] {
        time::seconds(m.worldTime);
        require(std::isfinite(m.timeScale) && m.timeScale >= 0 && m.timeScale <= 8, "invalid world rate");
        w.u64(m.worldTime);
        w.f(m.timeScale);
    };
    switch (m.type)
    {
    case MessageType::Hello:
        w.u64(m.world);
        break;
    case MessageType::Welcome:
        require(m.id != 0, "zero player id");
        w.u32(m.id);
        w.u64(m.world);
        w.u64(m.tick);
        worldTime();
        break;
    case MessageType::Input:
        validInput(m.input);
        w.u32(m.sequence);
        w.f(m.input.x);
        w.f(m.input.z);
        w.u8(m.input.sprint ? 1 : 0);
        break;
    case MessageType::Snapshot: {
        require(m.players.size() <= maxPlayers, "snapshot too large");
        w.u64(m.tick);
        w.u64(m.world);
        w.u32(m.sequence);
        worldTime();
        w.u16(uint16_t(m.players.size()));
        std::set<uint32_t> ids;
        for (auto &p : m.players)
        {
            require(p.id && ids.insert(p.id).second, "duplicate/zero player id");
            w.u32(p.id);
            w.u32(p.lastInput);
            w.f(p.position.x);
            w.f(p.position.y);
            w.f(p.position.z);
            w.f(p.yaw);
        }
        break;
    }
    case MessageType::ClockRequest:
        time::seconds(m.clientTime);
        w.u64(m.world);
        w.u32(m.sequence);
        w.u64(m.clientTime);
        break;
    case MessageType::ClockReply:
        time::seconds(m.clientTime);
        time::seconds(m.serverReceive);
        time::seconds(m.serverSend);
        require(m.serverSend >= m.serverReceive, "reversed clock reply");
        w.u64(m.world);
        w.u32(m.sequence);
        w.u64(m.clientTime);
        w.u64(m.serverReceive);
        w.u64(m.serverSend);
        worldTime();
        break;
    default:
        throw std::invalid_argument("unknown message type");
    }
    require(w.b.size() <= 1200, "packet exceeds MTU budget");
    return w.b;
}
bool decode(std::span<const uint8_t> bytes, Message &out)
{
    if (bytes.size() < 8 || bytes.size() > 1200)
        return false;
    try
    {
        Reader r{bytes};
        Message m;
        if (r.u32() != 0x524d4531 || r.u16() != 2)
            return false;
        m.type = MessageType(r.u8());
        if (r.u8() != 0)
            return false;
        auto worldTime = [&] {
            m.worldTime = r.u64();
            time::seconds(m.worldTime);
            m.timeScale = r.f();
            require(m.timeScale >= 0 && m.timeScale <= 8, "invalid world rate");
        };
        switch (m.type)
        {
        case MessageType::Hello:
            m.world = r.u64();
            break;
        case MessageType::Welcome:
            m.id = r.u32();
            m.world = r.u64();
            m.tick = r.u64();
            worldTime();
            require(m.id != 0, "zero id");
            break;
        case MessageType::Input:
            m.sequence = r.u32();
            m.input.x = r.f();
            m.input.z = r.f();
            {
                auto b = r.u8();
                require(b <= 1, "invalid bool");
                m.input.sprint = b != 0;
            }
            validInput(m.input);
            break;
        case MessageType::Snapshot: {
            m.tick = r.u64();
            m.world = r.u64();
            m.sequence = r.u32();
            worldTime();
            auto n = r.u16();
            require(n <= maxPlayers, "snapshot too large");
            std::set<uint32_t> ids;
            for (unsigned i = 0; i < n; ++i)
            {
                PlayerState p;
                p.id = r.u32();
                p.lastInput = r.u32();
                p.position = {r.f(), r.f(), r.f()};
                p.yaw = r.f();
                require(p.id && ids.insert(p.id).second && std::abs(p.yaw) <= std::numbers::pi_v<float> + .001f,
                        "invalid actor");
                m.players.push_back(p);
            }
            break;
        }
        case MessageType::ClockRequest:
            m.world = r.u64();
            m.sequence = r.u32();
            m.clientTime = r.u64();
            time::seconds(m.clientTime);
            break;
        case MessageType::ClockReply:
            m.world = r.u64();
            m.sequence = r.u32();
            m.clientTime = r.u64();
            m.serverReceive = r.u64();
            m.serverSend = r.u64();
            time::seconds(m.clientTime);
            time::seconds(m.serverReceive);
            time::seconds(m.serverSend);
            require(m.serverSend >= m.serverReceive, "reversed clock reply");
            worldTime();
            break;
        default:
            return false;
        }
        if (r.p != bytes.size())
            return false;
        out = std::move(m);
        return true;
    }
    catch (const std::exception &)
    {
        return false;
    }
}
void World::validate() const
{
    for (float x : {floor, minX, maxX, minZ, maxZ, spawn.x, spawn.y, spawn.z})
        require(finite(x), "invalid network world");
    require(maxX - minX >= 1 && maxZ - minZ >= 1 && boxes.size() <= 1024, "invalid world bounds/budget");
    for (auto &b : boxes)
        for (int i = 0; i < 3; ++i)
        {
            float a = i == 0 ? b.mn.x : i == 1 ? b.mn.y : b.mn.z, c = i == 0 ? b.mx.x : i == 1 ? b.mx.y : b.mx.z;
            require(finite(a) && finite(c) && a <= c, "invalid world box");
        }
}
uint64_t World::hash() const
{
    validate();
    Writer w;
    for (float x : {floor, minX, maxX, minZ, maxZ, spawn.x, spawn.y, spawn.z})
        w.f(x);
    w.u32(uint32_t(boxes.size()));
    for (auto &b : boxes)
        for (float x : {b.mn.x, b.mn.y, b.mn.z, b.mx.x, b.mx.y, b.mx.z})
            w.f(x);
    uint64_t hash = 14695981039346656037ull;
    for (auto b : w.b)
        hash = (hash ^ b) * 1099511628211ull;
    return hash;
}
void World::simulate(PlayerState &p, MoveInput in, float dt) const
{
    validInput(in);
    require(std::isfinite(dt) && dt >= 0 && dt <= 1.f / 30 + .00001f, "invalid authoritative tick");
    float n = std::sqrt(in.x * in.x + in.z * in.z);
    if (n > 1)
    {
        in.x /= n;
        in.z /= n;
    }
    if (n > .001f)
        p.yaw = std::atan2(in.x, in.z);
    float speed = in.sprint ? 6.f : 3.f;
    p.position.x += in.x * speed * dt;
    p.position.z += in.z * speed * dt;
    p.position.y = floor;
    constexpr float radius = .35f;
    for (int iter = 0; iter < 3; ++iter)
        for (auto &b : boxes)
        {
            if (b.mx.y <= floor + .05f || b.mn.y >= floor + 1.8f)
                continue;
            float qx = std::clamp(p.position.x, b.mn.x, b.mx.x), qz = std::clamp(p.position.z, b.mn.z, b.mx.z),
                  dx = p.position.x - qx, dz = p.position.z - qz, d2 = dx * dx + dz * dz;
            if (d2 >= radius * radius)
                continue;
            if (d2 > 1e-12f)
            {
                float s = (radius - std::sqrt(d2)) / std::sqrt(d2);
                p.position.x += dx * s;
                p.position.z += dz * s;
            }
            else
            {
                float d[] = {p.position.x - b.mn.x, b.mx.x - p.position.x, p.position.z - b.mn.z,
                             b.mx.z - p.position.z};
                auto i = std::min_element(d, d + 4) - d;
                if (i == 0)
                    p.position.x = b.mn.x - radius;
                else if (i == 1)
                    p.position.x = b.mx.x + radius;
                else if (i == 2)
                    p.position.z = b.mn.z - radius;
                else
                    p.position.z = b.mx.z + radius;
            }
        }
    p.position.x = std::clamp(p.position.x, minX, maxX);
    p.position.z = std::clamp(p.position.z, minZ, maxZ);
}
World loadWorld(const std::string &path)
{
    SceneDocument doc;
    if (!readSceneDocument(path, doc))
        throw std::runtime_error("cannot read network scene: " + path);
    World w;
    w.floor = doc.floorY;
    if(doc.hasBounds){w.minX=doc.bounds[0];w.maxX=doc.bounds[1];w.minZ=doc.bounds[2];w.maxZ=doc.bounds[3];}
    w.spawn = {doc.spawn.x, doc.floorY, doc.spawn.y};
    for (auto &item : doc.items)
        if (item.type == SceneItemType::Box && item.solid)
            w.boxes.push_back({item.position - item.halfExtent, item.position + item.halfExtent});
    w.validate();
    return w;
}
const char *connectionName(Connection c)
{
    switch (c)
    {
    case Connection::Connecting:
        return "connecting";
    case Connection::Connected:
        return "connected";
    case Connection::Disconnecting:
        return "disconnecting";
    case Connection::Failed:
        return "failed";
    default:
        return "disconnected";
    }
}
} // namespace rme::net
