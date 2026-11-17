#include "rme/net/Network.hpp"
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>
#include <thread>

using namespace rme::net;
using Clock = std::chrono::steady_clock;
void check(bool v, const char *why)
{
    if (!v)
        throw std::runtime_error(why);
    std::cout << "PASS " << why << std::endl;
}
template <class F> void until(Server &s, Client &a, Client &b, F condition, double seconds = 2)
{
    auto start = Clock::now(), previous = start;
    do
    {
        auto now = Clock::now();
        double dt = std::chrono::duration<double>(now - previous).count();
        previous = now;
        s.update(dt);
        a.update(dt);
        b.update(dt);
        if (condition())
            return;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::duration<double>(Clock::now() - start).count() < seconds);
    throw std::runtime_error("network wait deadline");
}
void pump(Server &s, Client *a, Client *b, double seconds, MoveInput input = {})
{
    auto start = Clock::now(), previous = start;
    while (std::chrono::duration<double>(Clock::now() - start).count() < seconds)
    {
        auto now = Clock::now();
        double dt = std::chrono::duration<double>(now - previous).count();
        previous = now;
        s.update(dt);
        if (a)
            a->update(dt, input);
        if (b)
            b->update(dt);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
int main()
{
    try
    {
        Message m;
        m.type = MessageType::Snapshot;
        m.tick = 123;
        m.world = 456;
        m.players = {{1, 2, {1, 2, 3}, .2f}, {3, 4, {-1, 0, 2}, -.5f}};
        Message decoded;
        auto bytes = encode(m);
        check(decode(bytes, decoded) && decoded.players.size() == 2 && decoded.tick == 123 &&
                  decoded.players[1].position.x == -1,
              "codec snapshot round trip");
        for (size_t n = 0; n < bytes.size(); ++n)
            if (decode(std::span(bytes).first(n), decoded))
                throw std::runtime_error("truncated packet accepted");
        check(true, "all truncated packet lengths rejected");
        bytes.push_back(0);
        check(!decode(bytes, decoded), "trailing data rejected");
        bytes = encode(m);
        bytes[4] = 0xff;
        check(!decode(bytes, decoded), "wrong protocol rejected");
        m.type = MessageType::Input;
        m.input.x = std::numeric_limits<float>::quiet_NaN();
        bool thrown = false;
        try
        {
            encode(m);
        }
        catch (const std::invalid_argument &)
        {
            thrown = true;
        }
        check(thrown, "NaN movement rejected");
        check(newerSequence(0, 0xffffffffu) && !newerSequence(0xffffffffu, 0) && !newerSequence(1, 1),
              "input sequence wrap ordering");
        std::mt19937 rng(17);
        for (int i = 0; i < 2000; ++i)
        {
            std::vector<uint8_t> b(rng() % 1300);
            for (auto &x : b)
                x = uint8_t(rng());
            decode(b, decoded);
        }
        check(true, "bounded malformed-packet fuzz");
        Options opts;
        opts.parse("--connect=127.0.0.1:7777");
        thrown = false;
        try
        {
            opts.parse("--host");
        }
        catch (const std::invalid_argument &)
        {
            thrown = true;
        }
        check(thrown, "host/connect conflict rejected");
        World world;
        world.spawn = {0, 0, 0};
        PlayerState p;
        p.id = 1;
        p.position = {0, 0, 0};
        world.simulate(p, {1, 1, false}, 1.f / 60);
        check(std::abs(rme::length(p.position) - .05f) < .00001f, "authoritative diagonal speed bounded");
        auto blocked = world;
        blocked.boxes.push_back({{.8f, -1, -1}, {1.2f, 2, 1}});
        p.position = {0, 0, 0};
        for (int i = 0; i < 120; ++i)
            blocked.simulate(p, {1, 0, false}, 1.f / 60);
        check(p.position.x <= .451f, "authoritative solid-box collision");
        Server server({"127.0.0.1", 0}, world);
        Client a(world.hash()), b(world.hash());
        a.connect({"127.0.0.1", server.port()});
        b.connect({"127.0.0.1", server.port()});
        until(server, a, b, [&] { return a.players().size() == 2 && b.players().size() == 2; });
        check(a.id() != 0 && b.id() != 0 && a.id() != b.id(), "two real ENet clients assigned distinct IDs");
        const auto first = a.id();
        auto actorX = [&] {
            for (auto &q : server.players())
                if (q.id == a.id())
                    return q.position.x;
            throw std::runtime_error("missing actor");
        };
        float before = actorX();
        pump(server, &a, &b, .45, {1, 0, false});
        auto players = server.players();
        auto actor = std::find_if(players.begin(), players.end(), [&](auto &q) { return q.id == a.id(); });
        check(actor != players.end() && actor->position.x > before + .8f, "server authoritative movement propagated");
        auto view = b.players(false);
        auto remote = std::find_if(view.begin(), view.end(), [&](auto &q) { return q.id == a.id(); });
        check(remote != view.end() && std::abs(remote->position.x - actor->position.x) < .2f,
              "other client receives moving actor");
        pump(server, nullptr, &b, .4);
        float stopped = actorX();
        pump(server, nullptr, &b, .15);
        check(std::abs(stopped - actorX()) < .001f, "stale input lease stops movement");
        a.disconnect();
        until(server, a, b, [&] {
            return a.connection() == Connection::Disconnected && server.players().size() == 1 &&
                   b.players().size() == 1;
        });
        check(true, "disconnect removes remote ghost");
        a.connect({"127.0.0.1", server.port()});
        until(server, a, b, [&] { return a.players().size() == 2 && b.players().size() == 2; });
        check(a.id() > first, "same client reconnects with a new server ID");
        Server limited({"127.0.0.1", 0}, world, 1);
        Client one(world.hash()), two(world.hash());
        one.connect({"127.0.0.1", limited.port()});
        until(limited, one, two, [&] { return one.connection() == Connection::Connected; });
        two.connect({"127.0.0.1", limited.port()});
        until(limited, one, two, [&] { return two.connection() == Connection::Failed; });
        check(two.disconnectReason() == 3 && limited.players().size() == 1, "full room rejection");
        Server mismatch({"127.0.0.1", 0}, world);
        Client wrong(world.hash() ^ 1), idle(world.hash());
        wrong.connect({"127.0.0.1", mismatch.port()});
        until(mismatch, wrong, idle, [&] { return wrong.connection() == Connection::Failed; });
        check(wrong.disconnectReason() == 2 && mismatch.players().empty(), "world mismatch rejection");
        Client cancelled(world.hash());
        cancelled.connect({"127.0.0.1", mismatch.port()});
        cancelled.disconnect();
        cancelled.update(.01);
        check(cancelled.connection() == Connection::Disconnected, "connecting client can cancel immediately");
        pump(server, &a, &b, .15);
        check(a.connection() == Connection::Connected && b.connection() == Connection::Connected,
              "clock comparison uses live connections");
        check(a.clockStatus().samples > 0 && b.clockStatus().samples > 0, "actual ENet clock probes exchanged");
        std::cout << "[clock-test] a_error=" << a.worldSeconds() - server.worldSeconds()
                  << " b_error=" << b.worldSeconds() - server.worldSeconds() << std::endl;
        check(std::abs(a.worldSeconds() - server.worldSeconds()) < .08 &&
                  std::abs(b.worldSeconds() - server.worldSeconds()) < .08,
              "two clients align with authoritative world time");
        server.setTimeScale(0);
        pump(server, &a, &b, .1);
        auto paused = server.worldSeconds();
        auto snapshots = b.statistics().snapshots;
        pump(server, &a, &b, .2);
        check(server.worldSeconds() == paused && b.clockStatus().scale == 0,
              "paused server rate propagates to clients");
        check(b.statistics().snapshots > snapshots, "paused world still broadcasts membership and clock metadata");
        Client late(world.hash());
        late.connect({"127.0.0.1", server.port()});
        until(server, late, b, [&] { return late.players().size() == 3 && b.players().size() == 3; });
        check(std::abs(late.worldSeconds() - paused) < .08, "late join adopts paused world epoch");
        late.disconnect();
        until(server, late, b, [&] { return server.players().size() == 2 && b.players().size() == 2; });
        check(true, "disconnect membership updates while tick is paused");
        server.setTimeScale(.5);
        auto resume = server.worldSeconds();
        pump(server, &a, &b, .3);
        check(server.worldSeconds() > resume + .1 && server.worldSeconds() < resume + .2 && b.clockStatus().scale == .5,
              "server slow motion drives shared world time");
        server.setTimeScale(1);
        Server silent({"127.0.0.1", 0}, world);
        Client waiting(world.hash());
        waiting.connect({"127.0.0.1", silent.port()});
        auto began = Clock::now(), last = began;
        while (waiting.connection() != Connection::Failed &&
               std::chrono::duration<double>(Clock::now() - began).count() < 6)
        {
            auto now = Clock::now();
            waiting.update(std::chrono::duration<double>(now - last).count());
            last = now;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        check(waiting.connection() == Connection::Failed && waiting.disconnectReason() == 4,
              "silent server handshake times out");
        Message clockPacket;
        clockPacket.type = MessageType::ClockReply;
        clockPacket.world = world.hash();
        clockPacket.sequence = 12;
        clockPacket.clientTime = 100;
        clockPacket.serverReceive = 200;
        clockPacket.serverSend = 201;
        clockPacket.worldTime = rme::time::micros(86400.5);
        clockPacket.timeScale = .5;
        auto wire = encode(clockPacket);
        Message response;
        check(decode(wire, response) && response.serverSend == 201 && response.worldTime == clockPacket.worldTime &&
                  response.timeScale == .5,
              "clock packet timestamp round trip");
        wire[5] = 1;
        check(!decode(wire, response), "legacy v1 packet is explicitly rejected");
        auto tick = server.tick();
        server.update(1);
        check(server.tick() - tick == 60 && server.statistics().droppedTicks >= 50, "catch-up tick budget bounded");
        check(a.statistics().snapshots > 0 && b.statistics().snapshots > 0, "actual snapshot counters");
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << "FAIL " << e.what() << std::endl;
        return 1;
    }
}
