#pragma once
#include "rme/input/Gamepad.hpp"
#include "rme/math/Vec.hpp"
#include <string>
namespace rme::preview
{
struct CameraState
{
    Vec3 target{0, .7f, 0};
    float yaw = .78f, pitch = .51f, distance = 12, fov = 1.04719755f;
};
struct Options
{
    bool enabled = false, only = false, report = false;
    unsigned width = 960, height = 540;
    CameraState camera;
    input::GamepadConfig gamepad;
    static Options character();
    bool parse(const std::string &);
    void validate() const;
};
class OrbitCamera
{
    CameraState state_, initial_;

  public:
    explicit OrbitCamera(CameraState);
    const CameraState &state() const
    {
        return state_;
    }
    Vec3 eye() const;
    void rotate(float dx, float dy);
    void pan(float dx, float dy, unsigned viewportHeight);
    void zoom(float wheelSteps);
    void keys(float horizontal, float vertical, float dolly, float dt);
    // Frame-rate independent preview controls; buttons are consumed by the window.
    void gamepad(const input::GamepadState &, float dt);
    void follow(Vec3 target) { state_.target = target; }
    void restore(CameraState);
    void reset()
    {
        state_ = initial_;
    }
};
} // namespace rme::preview
