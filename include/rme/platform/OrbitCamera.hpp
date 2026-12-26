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
    // The nearest view the camera accepts, for values that come from animation keys.
    CameraState limited() const;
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
    float lockedPitch_ = -1;
    bool yawLocked_ = false;
    float lockedYaw_ = 0;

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
    // Fixed elevation (radians) for 2.5D; a negative value releases it. While it is
    // fixed, rotating and look keys leave the stored pitch alone, so leaving 2.5D
    // returns to the elevation the 3D view had.
    void lockPitch(float radians) { lockedPitch_ = radians; }
    float pitch() const { return lockedPitch_ >= 0 ? lockedPitch_ : state_.pitch; }
    // Fixed heading (radians) for the 2.5D side view; turning leaves the stored yaw alone.
    void lockYaw(bool locked, float radians = 0) { yawLocked_ = locked; lockedYaw_ = radians; }
    float yaw() const { return yawLocked_ ? lockedYaw_ : state_.yaw; }
    // Makes s the current view and the one reset() returns to (project open, undo).
    void restore(CameraState);
    // Changes only the current view; reset() still returns to the restored one.
    void set(CameraState);
    void reset()
    {
        state_ = initial_;
    }
};
} // namespace rme::preview
