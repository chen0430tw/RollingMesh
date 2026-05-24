#pragma once
#include <array>
#include <cstddef>

namespace rme {

// Platform-independent input state (v0.8). The platform layer (Win32 in the
// viewport) fills this each frame; gameplay code only ever queries it, so no
// GetAsyncKeyState / WndProc leaks into the engine.

enum class Key {
    Forward, Back, StrafeLeft, StrafeRight, Up, Down,
    LookLeft, LookRight, LookUp, LookDown,
    Count
};

struct InputState {
    std::array<bool, size_t(Key::Count)> down{};

    bool  isDown(Key k) const { return down[size_t(k)]; }
    // Returns +1 / 0 / -1 for a pair of opposing keys.
    float axis(Key neg, Key pos) const {
        return (isDown(pos) ? 1.0f : 0.0f) - (isDown(neg) ? 1.0f : 0.0f);
    }
    void set(Key k, bool v) { down[size_t(k)] = v; }
};

} // namespace rme
