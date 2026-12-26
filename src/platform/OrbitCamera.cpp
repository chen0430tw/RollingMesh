#include "rme/platform/OrbitCamera.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <numbers>
#include <sstream>
#include <stdexcept>
namespace rme::preview
{
namespace
{
constexpr float pi = std::numbers::pi_v<float>, limit = 89 * pi / 180;
constexpr float nearest = .15f, farthest = 1000, narrowest = 5 * pi / 180, widest = 120 * pi / 180, reach = 10000;
void require(bool ok, const char *msg)
{
    if (!ok)
        throw std::invalid_argument(msg);
}
float number(const std::string &s)
{
    size_t n = 0;
    float x = std::stof(s, &n);
    require(n == s.size() && std::isfinite(x), "invalid preview camera number");
    return x;
}
unsigned dimension(const std::string &s)
{
    unsigned n = 0;
    auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), n);
    require(error == std::errc{} && end == s.data() + s.size() && n >= 128 && n <= 4096,
            "preview extent must be 128..4096");
    return n;
}
void valid(const CameraState &s)
{
    require(std::isfinite(s.yaw) && std::isfinite(s.pitch) && std::abs(s.pitch) <= limit,
            "camera pitch must be between -89 and 89 degrees");
    require(std::isfinite(s.distance) && s.distance >= nearest && s.distance <= farthest, "camera distance must be .15..1000");
    require(std::isfinite(s.fov) && s.fov >= narrowest && s.fov <= widest,
            "camera FOV must be 5..120 degrees");
    for (float x : {s.target.x, s.target.y, s.target.z})
        require(std::isfinite(x) && std::abs(x) <= reach, "invalid camera target");
}
} // namespace
CameraState CameraState::limited() const
{
    CameraState s;
    auto fit = [](float &to, float from, float low, float high) {
        if (std::isfinite(from))
            to = std::clamp(from, low, high);
    };
    fit(s.target.x, target.x, -reach, reach);
    fit(s.target.y, target.y, -reach, reach);
    fit(s.target.z, target.z, -reach, reach);
    if (std::isfinite(yaw))
        s.yaw = yaw;
    fit(s.pitch, pitch, -limit, limit);
    fit(s.distance, distance, nearest, farthest);
    fit(s.fov, fov, narrowest, widest);
    return s;
}
Options Options::character()
{
    Options o;
    o.camera.target = {0, .9f, 0};
    o.camera.yaw = 0;
    o.camera.pitch = .08f;
    o.camera.distance = 3.15f;
    o.camera.fov = pi / 4;
    return o;
}
void Options::validate() const
{
    valid(camera);
    gamepad.validate();
    require(width >= 128 && width <= 4096 && height >= 128 && height <= 4096, "invalid preview extent");
}
bool Options::parse(const std::string &a)
{
    if (gamepad.parse(a))
        return true;
    if (a == "--preview")
    {
        enabled = true;
        return true;
    }
    if (a == "--preview-only")
    {
        only = true;
        enabled = true;
        return true;
    }
    if (a == "--preview-report")
    {
        report = true;
        return true;
    }
    if (a.rfind("--preview=", 0) == 0)
    {
        auto v = a.substr(10);
        require(v == "0" || v == "1", "preview expects 0/1");
        enabled = v == "1";
        if (!enabled)
            only = false;
        return true;
    }
    if (a.rfind("--preview-size=", 0) == 0)
    {
        auto value = a.substr(15);
        auto at = value.find('x');
        require(at != std::string::npos, "preview size must be WIDTHxHEIGHT");
        width = dimension(value.substr(0, at));
        height = dimension(value.substr(at + 1));
        return true;
    }
    if (a.rfind("--preview-camera=", 0) == 0)
    {
        auto v = a.substr(17);
        if (v == "front")
        {
            camera.yaw = 0;
            camera.pitch = 0;
        }
        else if (v == "back")
        {
            camera.yaw = pi;
            camera.pitch = 0;
        }
        else if (v == "left")
        {
            camera.yaw = -pi / 2;
            camera.pitch = 0;
        }
        else if (v == "right")
        {
            camera.yaw = pi / 2;
            camera.pitch = 0;
        }
        else if (v == "top")
        {
            camera.yaw = 0;
            camera.pitch = limit;
        }
        else if (v == "iso")
        {
            camera.yaw = pi / 4;
            camera.pitch = pi / 6;
        }
        else
            throw std::invalid_argument("camera preset must be front/back/left/right/top/iso");
        return true;
    }
    if (a.rfind("--preview-yaw=", 0) == 0)
        camera.yaw = std::remainder(number(a.substr(14)), 360.f) * pi / 180;
    else if (a.rfind("--preview-pitch=", 0) == 0)
        camera.pitch = number(a.substr(16)) * pi / 180;
    else if (a.rfind("--preview-distance=", 0) == 0)
        camera.distance = number(a.substr(19));
    else if (a.rfind("--preview-fov=", 0) == 0)
        camera.fov = number(a.substr(14)) * pi / 180;
    else if (a.rfind("--preview-target=", 0) == 0)
    {
        auto v = a.substr(17);
        std::array<float, 3> xyz{};
        size_t start = 0;
        for (int i = 0; i < 3; ++i)
        {
            auto end = v.find(',', start);
            require((i == 2) == (end == std::string::npos), "camera target must be x,y,z");
            xyz[i] = number(v.substr(start, end == std::string::npos ? end : end - start));
            start = end + 1;
        }
        camera.target = {xyz[0], xyz[1], xyz[2]};
    }
    else
        return false;
    valid(camera);
    return true;
}
OrbitCamera::OrbitCamera(CameraState s) : state_(s), initial_(s)
{
    valid(s);
}
void OrbitCamera::restore(CameraState s){valid(s);state_=initial_=s;}
void OrbitCamera::set(CameraState s){valid(s);state_=s;}
Vec3 OrbitCamera::eye() const
{
    auto &s = state_;
    float p = pitch(), y = yaw();
    return s.target + Vec3{std::sin(y) * s.distance * std::cos(p), s.distance * std::sin(p),
                           std::cos(y) * s.distance * std::cos(p)};
}
void OrbitCamera::rotate(float dx, float dy)
{
    if (!std::isfinite(dx) || !std::isfinite(dy))
        return;
    if (!yawLocked_)
        state_.yaw = std::remainder(state_.yaw - dx * .006f, 2 * pi);
    if (lockedPitch_ < 0)
        state_.pitch = std::clamp(state_.pitch + dy * .006f, -limit, limit);
}
void OrbitCamera::pan(float dx, float dy, unsigned height)
{
    if (!height || !std::isfinite(dx) || !std::isfinite(dy))
        return;
    // Right comes from the yaw, so panning also works when looking straight down.
    auto forward = normalize(state_.target - eye()), right = Vec3{std::cos(yaw()), 0, -std::sin(yaw())},
         up = normalize(cross(right, forward));
    float s = 2 * state_.distance * std::tan(state_.fov * .5f) / height;
    auto v = state_.target + right * (-dx * s) + up * (dy * s);
    for (float x : {v.x, v.y, v.z})
        if (!std::isfinite(x) || std::abs(x) > 10000)
            return;
    state_.target = v;
}
void OrbitCamera::zoom(float steps)
{
    if (!std::isfinite(steps))
        return;
    state_.distance = std::clamp(state_.distance * std::exp(std::clamp(-steps * .12f, -20.f, 20.f)), .15f, 1000.f);
}
void OrbitCamera::keys(float horizontal, float vertical, float dolly, float dt)
{
    dt = std::clamp(dt, 0.f, .1f);
    if (!yawLocked_)
        state_.yaw = std::remainder(state_.yaw + horizontal * dt, 2 * pi);
    if (lockedPitch_ < 0)
        state_.pitch = std::clamp(state_.pitch + vertical * dt, -limit, limit);
    zoom(dolly * dt * 8);
}

void OrbitCamera::gamepad(const input::GamepadState &pad, float dt)
{
    if (!pad.active || !std::isfinite(dt))
        return;
    dt = std::clamp(dt, 0.f, .1f);
    float speed = pad.down(input::PadButton::RightShoulder)  ? 3.f
                  : pad.down(input::PadButton::LeftShoulder) ? .35f
                                                             : 1.f;
    pan(-pad.left.x * 420 * dt * speed, pad.left.y * 420 * dt * speed, 720);
    keys(-pad.right.x * 1.8f, pad.right.y * 1.4f, (pad.rightTrigger - pad.leftTrigger) * speed, dt);
    if (pad.wasPressed(input::PadButton::A))
        reset();
}
} // namespace rme::preview
