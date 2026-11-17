#pragma once
#include "rme/math/Vec.hpp"
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace rme::time
{
constexpr unsigned frequency = 60;
class MonotonicTimer
{
    std::chrono::steady_clock::time_point previous_ = std::chrono::steady_clock::now();

  public:
    double sample();
};
struct Frame
{
    double real = 0, world = 0, delta = 0, simulationDelta = 0, alpha = 0;
    uint64_t tick = 0, dropped = 0;
    unsigned steps = 0;
};
struct Options
{
    double start = 0, scale = 1;
    bool report = false, overridden = false;
    bool parse(const std::string &);
};
// Continuous world timeline with bounded fixed-step work. Skipping expensive
// simulation steps does not slow the authoritative clock or spin indefinitely.
class WorldClock
{
    double real_ = 0, origin_ = 0, fraction_ = 0, scale_ = 1;
    uint64_t ticks_ = 0, dropped_ = 0;
    bool following_ = false;
    Frame append(double realDelta, double worldDelta);

  public:
    explicit WorldClock(double start = 0, double scale = 1);
    Frame advance(double realDelta, std::optional<double> deterministicDelta = {});
    // The first authoritative sample starts a new world epoch, without resetting real time.
    Frame follow(double realDelta, double authoritativeSeconds);
    void adopt(double authoritativeSeconds);
    void setScale(double);
    double scale() const
    {
        return scale_;
    }
    double realSeconds() const
    {
        return real_;
    }
    double seconds() const
    {
        return origin_ + double(ticks_) / frequency + fraction_;
    }
    uint64_t tick() const
    {
        return ticks_;
    }
    uint64_t dropped() const
    {
        return dropped_;
    }
};
uint64_t micros(double seconds);
double seconds(uint64_t microseconds);
struct SyncStatus
{
    bool initialized = false;
    uint64_t samples = 0, rejected = 0;
    double rtt = 0, offset = 0, error = 0, scale = 1;
};
class SynchronizedClock
{
    double real_ = 0, world_ = 0, bestRtt_ = 1e30, bestAge_ = 0;
    SyncStatus status_;

  public:
    void reset();
    void advance(double elapsed);
    void seed(double world, double scale);
    void setScale(double);
    // c1/c4: this client's monotonic time; s2/s3: server monotonic time.
    // worldAtSend is separately mapped into the authoritative world timeline.
    bool observe(double c1, double s2, double s3, double c4, double worldAtSend, double scale);
    double realSeconds() const
    {
        return real_;
    }
    double worldSeconds() const
    {
        return world_;
    }
    const SyncStatus &status() const
    {
        return status_;
    }
};
struct Interest
{
    bool due = false;
    Vec3 predicted{}, velocity{};
};
// Distance hysteresis is handled by the residency system; this controls WHEN
// to re-evaluate interest, based on one caller-provided monotonic clock.
class DistanceSchedule
{
    double interval_, lookahead_, last_ = -1, next_ = 0;
    Vec3 previous_{}, scanned_{}, velocity_{};

  public:
    explicit DistanceSchedule(double interval = .1, double lookahead = .5);
    Interest sample(double realSeconds, Vec3 focus, double latency = 0);
};
} // namespace rme::time
