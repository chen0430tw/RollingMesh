#pragma once
#include "rme/math/Vec.hpp"
#include "rme/input/Input.hpp"

namespace rme {

// v0.8 player/camera controller — owns position + look angles, advanced by an
// InputState each tick. Replaces the viewport's hard-coded fly-camera logic.
// fly = free flight; otherwise horizontal-only movement (gravity/ground handled
// by the caller via collision in v0.9).

struct PlayerController {
    Vec3  position{3.0f, 2.25f, 3.5f};
    float yaw   = 0.0f;
    float pitch = 0.0f;
    float moveSpeed = 3.0f;
    float lookSpeed = 1.7f;
    float radius    = 0.45f;   // collision sphere radius (v0.9)
    bool  fly       = true;

    void update(const InputState& in, float dt);

    Vec3 forward() const;      // view direction from yaw/pitch
    Vec3 right()   const;      // right vector (horizontal)
    Vec3 target()  const { return position + forward(); }
};

} // namespace rme
