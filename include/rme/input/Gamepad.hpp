#pragma once
#include "rme/input/Input.hpp"
#include "rme/math/Vec.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <string>
namespace rme::input
{
enum class PadButton : uint16_t
{
    Up = 0x0001,
    Down = 0x0002,
    Left = 0x0004,
    Right = 0x0008,
    Start = 0x0010,
    Back = 0x0020,
    LeftThumb = 0x0040,
    RightThumb = 0x0080,
    LeftShoulder = 0x0100,
    RightShoulder = 0x0200,
    A = 0x1000,
    B = 0x2000,
    X = 0x4000,
    Y = 0x8000
};
struct GamepadRaw
{
    uint32_t packet = 0;
    uint16_t buttons = 0;
    uint8_t leftTrigger = 0, rightTrigger = 0;
    int16_t leftX = 0, leftY = 0, rightX = 0, rightY = 0;
};
struct GamepadState
{
    bool connected = false, active = false;
    int slot = -1;
    unsigned connectedCount = 0;
    uint32_t packet = 0;
    uint16_t buttons = 0, pressed = 0, released = 0;
    Vec2 left{}, right{};
    float leftTrigger = 0, rightTrigger = 0;
    bool down(PadButton b) const
    {
        return (buttons & uint16_t(b)) != 0;
    }
    bool wasPressed(PadButton b) const
    {
        return (pressed & uint16_t(b)) != 0;
    }
};
struct GamepadConfig
{
    bool enabled = true, report = false;
    int slot = -1;
    float leftDeadzone = 7849.f / 32767, rightDeadzone = 8689.f / 32767, triggerDeadzone = 30.f / 255;
    bool parse(const std::string &);
    void validate() const;
};
class GamepadSource
{
  public:
    virtual ~GamepadSource() = default;
    virtual bool read(unsigned slot, GamepadRaw &) = 0;
    virtual bool available() const
    {
        return true;
    }
    virtual const char *name() const
    {
        return "injected";
    }
};
std::shared_ptr<GamepadSource> systemGamepadSource();
Vec2 normalizeStick(int16_t x, int16_t y, float deadzone);
float normalizeTrigger(uint8_t, float deadzone);
// Missing slots retry twice per second; connected slots are read every update.
class Gamepad
{
    GamepadConfig config_;
    std::shared_ptr<GamepadSource> source_;
    std::array<GamepadRaw, 4> raw_{};
    std::array<bool, 4> online_{};
    std::array<double, 4> retry_{};
    GamepadState state_{};
    uint16_t previous_ = 0, blocked_ = 0;
    double lastTime_ = -1;

  public:
    explicit Gamepad(GamepadConfig = {}, std::shared_ptr<GamepadSource> = {});
    // Modal UI consumes held buttons until physically released.
    void blockButtons(uint16_t);
    const GamepadState &poll(bool focused);
    const GamepadState &pollAt(double seconds, bool focused);
    const GamepadState &state() const
    {
        return state_;
    }
    bool available() const
    {
        return source_ && source_->available();
    }
    const char *apiName() const
    {
        return source_ ? source_->name() : "disabled";
    }
    const GamepadRaw *raw(unsigned slot) const
    {
        return slot < 4 && online_[slot] ? &raw_[slot] : nullptr;
    }
};
// Merge into the existing gameplay action abstraction, preserving analog strengths.
void mergeGameplay(InputState &, const GamepadState &);
} // namespace rme::input
