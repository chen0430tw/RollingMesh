#include "rme/game/PlayerController.hpp"
#include <cmath>
#include <algorithm>

namespace rme {

Vec3 PlayerController::forward() const {
    return { std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch) };
}

Vec3 PlayerController::right() const {
    Vec3 f = forward();
    return normalize(cross(f, Vec3{0.0f, 1.0f, 0.0f}));
}

void PlayerController::update(const InputState& in, float dt) {
    // Look (arrow keys here; a mouse delta could feed yaw/pitch the same way).
    yaw   += in.axis(Key::LookLeft, Key::LookRight) * lookSpeed * dt;
    pitch += in.axis(Key::LookDown, Key::LookUp)    * lookSpeed * dt;
    pitch = std::clamp(pitch, -1.5f, 1.5f);

    Vec3 f = forward();
    Vec3 r = right();
    Vec3 moveDir{0, 0, 0};

    if (fly) {
        moveDir = f * in.axis(Key::Back, Key::Forward) + r * in.axis(Key::StrafeLeft, Key::StrafeRight);
    } else {
        // Ground movement: ignore vertical component of forward.
        Vec3 fFlat = normalize(Vec3{f.x, 0.0f, f.z});
        moveDir = fFlat * in.axis(Key::Back, Key::Forward) + r * in.axis(Key::StrafeLeft, Key::StrafeRight);
    }
    float vlen = length(moveDir);
    if (vlen > 1e-5f) moveDir = moveDir * (1.0f / vlen);   // normalize so diagonals aren't faster

    position = position + moveDir * (moveSpeed * dt);
    position.y += in.axis(Key::Down, Key::Up) * (moveSpeed * dt);   // Q/E vertical (fly + free-look)
}

} // namespace rme
