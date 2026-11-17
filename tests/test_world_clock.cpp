#include "rme/runtime/AssetStream.hpp"
#include "rme/runtime/WorldClock.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace rme::time;
void check(bool b, const char *s)
{
    if (!b)
        throw std::runtime_error(s);
    std::cout << "PASS " << s << std::endl;
}
void near(double a, double b, double eps, const char *s)
{
    check(std::abs(a - b) < eps, s);
}
int main()
{
    try
    {
        for (unsigned fps : {30u, 60u, 144u})
        {
            WorldClock clock;
            uint64_t steps = 0;
            Frame f;
            for (unsigned i = 0; i < fps * 10; ++i)
            {
                f = clock.advance(1. / fps);
                steps += f.steps;
            }
            check(f.tick == 600 && steps == 600 && clock.dropped() == 0, "fixed tick count independent of render FPS");
            near(f.world, 10, 1e-8, "world seconds independent of render FPS");
        }
        WorldClock stalled;
        auto f = stalled.advance(1);
        check(f.tick == 60 && f.steps == 8 && f.dropped == 52 && f.world == 1,
              "stall keeps world timeline while bounding simulation work");
        f = stalled.advance(1. / 60);
        check(f.steps == 1 && f.tick == 61, "no unbounded catch-up debt next frame");
        stalled.setScale(0);
        auto paused = stalled.advance(1);
        near(paused.world, f.world, 1e-9, "pause freezes world time");
        check(paused.real > f.real && paused.steps == 0, "real time continues while world paused");
        stalled.setScale(.5);
        auto half = stalled.advance(.1);
        near(half.world - paused.world, .05, 1e-9, "half-speed world time");
        WorldClock capture;
        for (int i = 0; i < 60; ++i)
            f = capture.advance(.003, 1. / 60);
        near(f.world, 1, 1e-8, "deterministic capture world delta");
        near(f.real, .18, 1e-8, "capture does not replace real IO clock");
        WorldClock large(1000000000.123456);
        f = large.advance(1. / 60);
        near(f.world, 1000000000.123456 + 1. / 60, 1e-6, "large world epoch retains subsecond resolution");
        near(seconds(micros(f.world)), f.world, 1e-6, "64-bit microsecond wire round trip");
        WorldClock follower;
        f = follower.follow(.1, 100);
        f = follower.follow(.1, 100.1);
        near(f.world, 100.1, 1e-8, "authoritative world adoption");
        auto old = f.world;
        f = follower.follow(.1, 99.9);
        check(f.world >= old, "within-epoch time never rewinds");
        follower.adopt(5);
        f = follower.follow(.1, 5.1);
        near(f.world, 5.1, 1e-8, "new server epoch can explicitly reset world origin");
        SynchronizedClock sync;
        check(sync.observe(100, 110.01, 110.012, 100.022, 50, 1), "four-timestamp sample accepted");
        near(sync.status().rtt, .02, 1e-8, "server processing excluded from RTT");
        near(sync.status().offset, 10, 1e-8, "monotonic clock-domain offset estimated");
        near(sync.worldSeconds(), 50.01, 1e-8, "symmetric path delay applied to world anchor");
        check(!sync.observe(101, 111.01, 111.012, 101.8, 51, 1), "high-delay outlier rejected");
        sync.advance(6);
        check(sync.observe(107, 117.1, 117.11, 107.4, 57, 1), "delay filter refreshes after holdover");
        SynchronizedClock slew;
        slew.seed(10, 1);
        slew.observe(0, 10, 10, .02, 9.9, 1);
        double before = slew.worldSeconds();
        slew.advance(.1);
        check(slew.worldSeconds() > before && slew.worldSeconds() < before + .1,
              "negative clock correction slews without rewind");
        SynchronizedClock freeze;
        freeze.seed(123, 0);
        freeze.advance(2);
        near(freeze.worldSeconds(), 123, 1e-9, "synchronized pause remains frozen");
        freeze.setScale(2);
        freeze.advance(.1);
        near(freeze.worldSeconds(), 123.2, 1e-9, "synchronized rate change");
        check(!freeze.observe(2, 5, 4, 3, 6, 1), "reversed server timestamps rejected");
        bool invalid = false;
        try
        {
            stalled.advance(-1);
        }
        catch (const std::invalid_argument &)
        {
            invalid = true;
        }
        check(invalid, "invalid deltas rejected");
        DistanceSchedule cadence;
        unsigned scans = 0;
        for (unsigned i = 0; i <= 100; ++i)
            scans += cadence.sample(double(i) / 100, {}).due;
        check(scans == 11, "distance scan cadence is 10Hz rather than render FPS");
        DistanceSchedule travel;
        Interest interest;
        for (unsigned i = 0; i <= 100; ++i)
            interest = travel.sample(double(i) / 100, {float(i) * .02f, 0, 0}, .1);
        check(interest.predicted.x > 2.5f && interest.velocity.x > 1.5f,
              "movement and latency predict preload distance");
        interest = travel.sample(1.01, {100, 0, 0});
        near(interest.predicted.x, 100, 1e-6, "teleport clears velocity prediction");
        check(interest.due, "teleport triggers immediate interest scan");
        rme::stream::Options options;
        options.loadRadius = 5;
        options.unloadRadius = 7;
        rme::stream::AssetStream assets({{0, 0, 0}, {20, 0, 0}}, options, [](size_t) {
            rme::stream::Asset a;
            a.model.mesh.vertices.resize(3);
            a.model.mesh.triangles.push_back({0, 1, 2, 0});
            return a;
        });
        assets.update({}, rme::Vec3{20, 0, 0});
        auto end = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (assets.statistics().ready != 2 && std::chrono::steady_clock::now() < end)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        check(assets.statistics().ready == 2, "prefetch keeps both current and forward interest regions");
        assets.update({}, rme::Vec3{});
        check(assets.statistics().ready == 1, "retracted prediction discards future-only result");
        MonotonicTimer timer;
        check(timer.sample() >= 0 && timer.sample() >= 0, "monotonic platform timer");
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << "FAIL " << e.what() << std::endl;
        return 1;
    }
}
