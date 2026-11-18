#pragma once
#include <array>
#include <cstddef>
#include <algorithm>

namespace rme {

// Platform-independent input state (v0.8). The platform layer (Win32 in the
// viewport) fills this each frame; gameplay code only ever queries it, so no
// GetAsyncKeyState / WndProc leaks into the engine.

enum class Key {
    Forward, Back, StrafeLeft, StrafeRight, Up, Down,
    LookLeft, LookRight, LookUp, LookDown,
    ToggleFly, ToggleView, NextAnimation, Interact, Sprint,
    Pause, SaveGame, LoadGame, Quit,
    Count
};

struct InputState {
    std::array<bool, size_t(Key::Count)> down{};
    std::array<bool, size_t(Key::Count)> pressed{}, released{};
    std::array<float, size_t(Key::Count)> analog{};
    float value(Key k) const { return std::max(analog[size_t(k)], isDown(k) ? 1.0f : 0.0f); }

    bool  isDown(Key k) const { return down[size_t(k)]; }
    // Returns +1 / 0 / -1 for a pair of opposing keys.
    float axis(Key neg, Key pos) const {
        return value(pos) - value(neg);
    }
    void set(Key k, bool v) { down[size_t(k)] = v; }
    void addAnalog(Key k, float value) { analog[size_t(k)] = std::max(analog[size_t(k)], std::clamp(value,0.0f,1.0f)); }
    bool active(Key k) const { return value(k) > 0.05f; }
    void edgesFrom(const InputState& previous) {
        for (size_t i=0;i<size_t(Key::Count);++i) {
            bool now=active(Key(i)), before=previous.active(Key(i));
            pressed[i]=now && !before; released[i]=!now && before;
        }
    }
    bool wasPressed(Key k) const { return pressed[size_t(k)]; }
};

} // namespace rme
