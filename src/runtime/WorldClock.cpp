#include "rme/runtime/WorldClock.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace rme::time
{
namespace
{
void finite(double n, const char *why)
{
    if (!std::isfinite(n))
        throw std::invalid_argument(why);
}
void delta(double n)
{
    finite(n, "nonfinite clock delta");
    if (n < 0 || n > 3600)
        throw std::invalid_argument("clock delta outside [0,3600]");
}
void validScale(double n)
{
    finite(n, "nonfinite time scale");
    if (n < 0 || n > 8)
        throw std::invalid_argument("time scale outside [0,8]");
}
void stamp(double n)
{
    finite(n, "nonfinite world timestamp");
    if (n < 0 || n > 1e12)
        throw std::invalid_argument("world timestamp outside [0,1e12]");
}
double number(const std::string &s)
{
    size_t used = 0;
    double n = std::stod(s, &used);
    if (used != s.size())
        throw std::invalid_argument("invalid clock number");
    return n;
}
} // namespace
bool Options::parse(const std::string &a)
{
    if (a == "--clock-report")
        report = true;
    else if (a.rfind("--world-time=", 0) == 0)
    {
        start = number(a.substr(13));
        stamp(start);
        overridden = true;
    }
    else if (a.rfind("--time-scale=", 0) == 0)
    {
        scale = number(a.substr(13));
        validScale(scale);
        overridden = true;
    }
    else
        return false;
    return true;
}
WorldClock::WorldClock(double start, double scale) : origin_(start), scale_(scale)
{
    stamp(start);
    validScale(scale);
}
void WorldClock::setScale(double s)
{
    validScale(s);
    scale_ = s;
}
Frame WorldClock::append(double realDelta, double worldDelta)
{
    delta(realDelta);
    delta(worldDelta / 8); // permits up to one hour at max scale.
    real_ += realDelta;
    fraction_ += worldDelta;
    auto whole = uint64_t(std::floor(fraction_ * frequency + 1e-8));
    fraction_ = std::max(0., fraction_ - double(whole) / frequency);
    ticks_ += whole;
    unsigned steps = unsigned(std::min<uint64_t>(whole, 8));
    auto skipped = whole - steps;
    dropped_ += skipped;
    return {real_, seconds(), worldDelta, double(steps) / frequency, fraction_ * frequency, ticks_, skipped, steps};
}
double MonotonicTimer::sample()
{
    auto now = std::chrono::steady_clock::now();
    auto dt = std::chrono::duration<double>(now - previous_).count();
    previous_ = now;
    return dt;
}
Frame WorldClock::advance(double dt, std::optional<double> deterministic)
{
    delta(dt);
    auto worldDelta = deterministic.value_or(dt);
    delta(worldDelta);
    following_ = false;
    return append(dt, worldDelta * scale_);
}
Frame WorldClock::follow(double dt, double target)
{
    delta(dt);
    stamp(target);
    if (!following_)
    {
        following_ = true;
        origin_ = target;
        ticks_ = 0;
        fraction_ = 0;
        return append(dt, 0);
    }
    // Corrected client time never intentionally rewinds within a server epoch.
    return append(dt, std::max(0., target - seconds()));
}
void WorldClock::adopt(double target)
{
    stamp(target);
    following_ = true;
    origin_ = target;
    ticks_ = 0;
    fraction_ = 0;
}
uint64_t micros(double s)
{
    stamp(s);
    return uint64_t(std::llround(s * 1000000));
}
double seconds(uint64_t us)
{
    double s = double(us) / 1000000;
    stamp(s);
    return s;
}
void SynchronizedClock::reset()
{
    *this = SynchronizedClock{};
}
void SynchronizedClock::seed(double world, double scale)
{
    stamp(world);
    validScale(scale);
    world_ = world;
    status_.initialized = true;
    status_.scale = scale;
    status_.error = 0;
}
void SynchronizedClock::setScale(double scale)
{
    validScale(scale);
    status_.scale = scale;
}
void SynchronizedClock::advance(double dt)
{
    delta(dt);
    real_ += dt;
    bestAge_ += dt;
    if (!status_.initialized)
        return;
    auto nominal = dt * status_.scale;
    // Slew at <=100ms per real second, without going backwards. Pause stays paused.
    auto correction = status_.scale > 0 ? std::clamp(status_.error, -std::min(nominal * .5, dt * .1), dt * .1) : 0;
    world_ += nominal + correction;
    status_.error -= correction;
}
bool SynchronizedClock::observe(double c1, double s2, double s3, double c4, double world, double scale)
{
    try
    {
        for (double x : {c1, s2, s3, c4, world})
            stamp(x);
        validScale(scale);
        if (c4 < c1 || s3 < s2)
            throw std::invalid_argument("clock timestamps reversed");
        auto rtt = (c4 - c1) - (s3 - s2);
        if (rtt < -.00001 || rtt > 2)
            throw std::invalid_argument("clock RTT outside measurement budget");
        rtt = std::max(0., rtt);
        if (bestAge_ > 5)
            bestRtt_ = 1e30;
        // Keep delayed outliers from pulling the world timeline; refresh the filter after 5s.
        if (rtt > bestRtt_ + .05)
        {
            ++status_.rejected;
            return false;
        }
        if (rtt < bestRtt_)
        {
            bestRtt_ = rtt;
            bestAge_ = 0;
        }
        auto target = world + rtt * .5 * scale;
        if (!status_.initialized)
            seed(target, scale);
        else
        {
            status_.scale = scale;
            status_.error = target - world_;
        }
        status_.rtt = rtt;
        status_.offset = ((s2 - c1) + (s3 - c4)) * .5;
        ++status_.samples;
        return true;
    }
    catch (const std::invalid_argument &)
    {
        ++status_.rejected;
        return false;
    }
}
DistanceSchedule::DistanceSchedule(double interval, double lookahead) : interval_(interval), lookahead_(lookahead)
{
    if (!std::isfinite(interval) || interval < .01 || interval > 10 || !std::isfinite(lookahead) || lookahead < 0 ||
        lookahead > 5)
        throw std::invalid_argument("invalid distance schedule cadence/lookahead");
}
Interest DistanceSchedule::sample(double now, Vec3 focus, double latency)
{
    stamp(now);
    finite(latency, "nonfinite prefetch latency");
    for (float f : {focus.x, focus.y, focus.z})
        finite(f, "nonfinite interest position");
    if (last_ >= 0 && now < last_)
        throw std::invalid_argument("distance schedule time rewound");
    if (last_ >= 0 && now > last_)
    {
        auto travel = focus - previous_;
        travel.y = 0;
        if (length(travel) > 50)
            velocity_ = {}; // Camera/player teleport: don't prefetch an enormous corridor.
        else
        {
            auto measured = travel * float(1 / (now - last_));
            float speed = length(measured);
            if (speed > 100)
                measured = measured * (100 / speed);
            float weight = float(1 - std::exp(-(now - last_) * 8));
            velocity_ = velocity_ * (1 - weight) + measured * weight;
        }
    }
    bool due = last_ < 0 || now + 1e-9 >= next_ || length(focus - scanned_) >= 1;
    if (due)
    {
        scanned_ = focus;
        next_ = (std::floor(now / interval_ + 1e-8) + 1) * interval_;
    }
    last_ = now;
    previous_ = focus;
    return {due, focus + velocity_ * float(lookahead_ + std::clamp(latency, 0., .25)), velocity_};
}
} // namespace rme::time
