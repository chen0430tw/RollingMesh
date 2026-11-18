#include "rme/input/Gamepad.hpp"
#include <chrono>
#include <cmath>
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
// clang-format off
#include <windows.h>
#include <Xinput.h>
// clang-format on
#endif
namespace rme::input
{
namespace
{
void require(bool v, const char *s)
{
    if (!v)
        throw std::invalid_argument(s);
}
float scalar(const std::string &s)
{
    size_t n = 0;
    float v = std::stof(s, &n);
    require(n == s.size() && std::isfinite(v), "invalid gamepad option number");
    return v;
}
class NativeSource final : public GamepadSource
{
#ifdef _WIN32
    using Read = DWORD(WINAPI *)(DWORD, XINPUT_STATE *);
    HMODULE dll_{};
    Read read_{};
    const char *name_ = "unavailable";

  public:
    NativeSource()
    {
        for (auto pair : {std::pair{L"xinput1_4.dll", "XInput 1.4"}, std::pair{L"xinput9_1_0.dll", "XInput 9.1.0"}})
        {
            dll_ = LoadLibraryExW(pair.first, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!dll_)
                continue;
            read_ = reinterpret_cast<Read>(GetProcAddress(dll_, "XInputGetState"));
            if (read_)
            {
                name_ = pair.second;
                break;
            }
            FreeLibrary(dll_);
            dll_ = nullptr;
        }
    }
    ~NativeSource() override
    {
        if (dll_)
            FreeLibrary(dll_);
    }
    bool available() const override
    {
        return read_ != nullptr;
    }
    const char *name() const override
    {
        return name_;
    }
    bool read(unsigned slot, GamepadRaw &result) override
    {
        if (!read_ || slot >= 4)
            return false;
        XINPUT_STATE s{};
        if (read_(slot, &s) != ERROR_SUCCESS)
            return false;
        auto &p = s.Gamepad;
        result = {s.dwPacketNumber, p.wButtons, p.bLeftTrigger, p.bRightTrigger,
                  p.sThumbLX,       p.sThumbLY, p.sThumbRX,     p.sThumbRY};
        return true;
    }
#else
  public:
    bool available() const override
    {
        return false;
    }
    const char *name() const override
    {
        return "unsupported platform";
    }
    bool read(unsigned, GamepadRaw &) override
    {
        return false;
    }
#endif
};
} // namespace
std::shared_ptr<GamepadSource> systemGamepadSource()
{
    return std::make_shared<NativeSource>();
}
void GamepadConfig::validate() const
{
    require(slot >= -1 && slot < 4, "gamepad slot must be auto or 0..3");
    for (float v : {leftDeadzone, rightDeadzone, triggerDeadzone})
        require(std::isfinite(v) && v >= 0 && v < 1, "gamepad deadzone must be in [0,1)");
}
bool GamepadConfig::parse(const std::string &a)
{
    if (a == "--gamepad")
    {
        enabled = true;
        return true;
    }
    if (a == "--gamepad-report")
    {
        report = true;
        return true;
    }
    if (a.rfind("--gamepad=", 0) == 0)
    {
        auto v = a.substr(10);
        require(v == "0" || v == "1", "gamepad expects 0/1");
        enabled = v == "1";
    }
    else if (a.rfind("--gamepad-slot=", 0) == 0)
    {
        auto v = a.substr(15);
        if (v == "auto")
            slot = -1;
        else
        {
            float x = scalar(v);
            require(x >= 0 && x <= 3 && x == std::floor(x), "gamepad slot must be auto or 0..3");
            slot = int(x);
        }
    }
    else if (a.rfind("--gamepad-deadzone=", 0) == 0)
        leftDeadzone = rightDeadzone = scalar(a.substr(19));
    else if (a.rfind("--gamepad-left-deadzone=", 0) == 0)
        leftDeadzone = scalar(a.substr(24));
    else if (a.rfind("--gamepad-right-deadzone=", 0) == 0)
        rightDeadzone = scalar(a.substr(25));
    else if (a.rfind("--gamepad-trigger-deadzone=", 0) == 0)
        triggerDeadzone = scalar(a.substr(27));
    else
        return false;
    validate();
    return true;
}
Vec2 normalizeStick(int16_t x, int16_t y, float dz)
{
    require(std::isfinite(dz) && dz >= 0 && dz < 1, "invalid stick deadzone");
    float fx = float(x) / (x < 0 ? 32768.f : 32767.f), fy = float(y) / (y < 0 ? 32768.f : 32767.f),
          m = std::sqrt(fx * fx + fy * fy);
    if (m <= dz)
        return {};
    float strength = std::clamp((m - dz) / (1 - dz), 0.f, 1.f);
    return {fx / m * strength, fy / m * strength};
}
float normalizeTrigger(uint8_t value, float dz)
{
    require(std::isfinite(dz) && dz >= 0 && dz < 1, "invalid trigger deadzone");
    return std::clamp((float(value) / 255 - dz) / (1 - dz), 0.f, 1.f);
}
Gamepad::Gamepad(GamepadConfig cfg, std::shared_ptr<GamepadSource> source) : config_(cfg), source_(std::move(source))
{
    config_.validate();
    if (config_.enabled && !source_)
        source_ = systemGamepadSource();
    if (config_.report)
        std::cout << "[gamepad] API=" << apiName() << " selection=" << config_.slot << std::endl;
}
void Gamepad::blockButtons(uint16_t mask)
{
    blocked_ |= mask;
    previous_ &= ~mask;
    state_.buttons &= ~mask;
    state_.pressed &= ~mask;
}
const GamepadState &Gamepad::poll(bool focus)
{
    return pollAt(std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), focus);
}
const GamepadState &Gamepad::pollAt(double now, bool focus)
{
    require(std::isfinite(now) && now >= 0, "invalid gamepad clock");
    if (now < lastTime_)
        retry_ = {};
    lastTime_ = now;
    if (!config_.enabled || !source_ || !source_->available())
    {
        online_ = {};
        raw_ = {};
    }
    if (config_.enabled && source_ && source_->available())
        for (unsigned i = 0; i < 4; ++i)
        {
            if (!online_[i] && now < retry_[i])
                continue;
            bool before = online_[i];
            GamepadRaw raw;
            online_[i] = source_->read(i, raw);
            if (online_[i])
                raw_[i] = raw;
            else
                raw_[i] = {};
            retry_[i] = online_[i] ? now : now + .5;
            if (config_.report && before != online_[i])
                std::cout << "[gamepad] slot=" << i << ' ' << (online_[i] ? "connected" : "disconnected") << std::endl;
        }
    GamepadState next;
    for (bool v : online_)
        next.connectedCount += v;
    int slot = config_.slot;
    if (slot < 0)
    {
        slot = state_.slot;
        if (slot < 0 || !online_[slot])
        {
            slot = -1;
            for (int i = 0; i < 4; ++i)
                if (online_[i])
                {
                    slot = i;
                    break;
                }
        }
    }
    if (slot >= 0 && online_[slot])
    {
        next.slot = slot;
        next.connected = true;
        next.packet = raw_[slot].packet;
    }
    next.active = config_.enabled && next.connected && focus;
    if (next.active)
    {
        const auto &r = raw_[slot];
        if (!state_.active || state_.slot != slot)
        {
            blocked_ = r.buttons;
            previous_ = 0;
        }
        blocked_ &= r.buttons;
        next.buttons = r.buttons & ~blocked_;
        next.pressed = next.buttons & ~previous_;
        next.released = previous_ & ~next.buttons;
        next.left = normalizeStick(r.leftX, r.leftY, config_.leftDeadzone);
        next.right = normalizeStick(r.rightX, r.rightY, config_.rightDeadzone);
        next.leftTrigger = normalizeTrigger(r.leftTrigger, config_.triggerDeadzone);
        next.rightTrigger = normalizeTrigger(r.rightTrigger, config_.triggerDeadzone);
        previous_ = next.buttons;
    }
    else
    {
        if (focus && state_.active)
            next.released = previous_;
        previous_ = blocked_ = 0;
    }
    state_ = next;
    return state_;
}
void mergeGameplay(InputState &in, const GamepadState &pad)
{
    if (!pad.active)
        return;
    auto axis = [&](float value, Key neg, Key pos) { in.addAnalog(value < 0 ? neg : pos, std::abs(value)); };
    axis(pad.left.x, Key::StrafeLeft, Key::StrafeRight);
    axis(pad.left.y, Key::Back, Key::Forward);
    axis(pad.right.x, Key::LookLeft, Key::LookRight);
    axis(pad.right.y, Key::LookDown, Key::LookUp);
    in.addAnalog(Key::Down, pad.leftTrigger);
    in.addAnalog(Key::Up, pad.rightTrigger);
    const std::pair<PadButton, Key> map[] = {
        {PadButton::LeftShoulder, Key::Down}, {PadButton::RightShoulder, Key::Up}, {PadButton::Back, Key::ToggleFly},
        {PadButton::Y, Key::ToggleView},      {PadButton::X, Key::NextAnimation},  {PadButton::A, Key::Interact},
        {PadButton::LeftThumb, Key::Sprint},  {PadButton::Up, Key::Forward},       {PadButton::Down, Key::Back},
        {PadButton::Left, Key::StrafeLeft},   {PadButton::Right, Key::StrafeRight}, {PadButton::Start,Key::Pause}};
    for (auto [b, k] : map)
        if (pad.down(b))
            in.set(k, true);
}
} // namespace rme::input
