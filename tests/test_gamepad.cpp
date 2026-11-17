#include "rme/game/PlayerController.hpp"
#include "rme/input/Gamepad.hpp"
#include "rme/platform/OrbitCamera.hpp"
#include <iostream>
#include <stdexcept>
using namespace rme;
using namespace rme::input;
void check(bool v, const char *s)
{
    if (!v)
        throw std::runtime_error(s);
    std::cout << "PASS " << s << std::endl;
}
struct Fake : GamepadSource
{
    std::array<bool, 4> online{};
    std::array<GamepadRaw, 4> values{};
    std::array<unsigned, 4> calls{};
    bool read(unsigned i, GamepadRaw &r) override
    {
        ++calls[i];
        r = values[i];
        return online[i];
    }
};
int main()
{
    try
    {
        check(normalizeStick(1041, 497, .24f).x == 0 && normalizeStick(1368, 427, .265f).y == 0,
              "observed physical stick noise is inside deadzone");
        check(normalizeStick(-32768, 0, .24f).x == -1 && normalizeStick(32767, 0, .24f).x == 1,
              "signed stick endpoints are symmetric");
        auto diagonal = normalizeStick(32767, 32767, .24f);
        check(std::abs(diagonal.x * diagonal.x + diagonal.y * diagonal.y - 1) < 1e-6,
              "diagonal magnitude stays at one");
        check(normalizeTrigger(30, 30.f / 255) == 0 && normalizeTrigger(255, .12f) == 1,
              "trigger threshold and full range");
        auto f = std::make_shared<Fake>();
        Gamepad pad({}, f);
        check(!pad.pollAt(0, true).connected, "no controller is a neutral state");
        pad.pollAt(.1, true);
        check(f->calls[0] == 1 && f->calls[3] == 1, "missing slots do not trigger per-frame expensive discovery");
        f->online[2] = true;
        f->values[2].leftY = 20000;
        auto s = pad.pollAt(.5, true);
        check(s.connected && s.slot == 2 && s.left.y > 0 && s.left.y < 1, "auto discovery selects any of four slots");
        f->values[2].buttons = uint16_t(PadButton::A);
        s = pad.pollAt(.51, true);
        check(s.wasPressed(PadButton::A), "button press edge");
        check(!pad.pollAt(.52, true).wasPressed(PadButton::A), "holding does not repeat");
        f->values[2].buttons = 0;
        s = pad.pollAt(.53, true);
        check((s.released & uint16_t(PadButton::A)) != 0, "button release edge");
        f->online[0] = true;
        pad.pollAt(1, true);
        check(pad.state().slot == 2 && pad.state().connectedCount == 2,
              "auto selection stays stable when another controller connects");
        f->online[2] = false;
        s = pad.pollAt(1.01, true);
        check(s.slot == 0 && s.active, "disconnect immediately falls back to another connected controller");
        f->values[0].buttons = uint16_t(PadButton::Y);
        f->values[0].rightX = 32767;
        s = pad.pollAt(1.02, false);
        check(!s.active && s.buttons == 0 && s.right.x == 0, "background/editor focus suppresses all input");
        s = pad.pollAt(1.03, true);
        check(!s.wasPressed(PadButton::Y) && !s.down(PadButton::Y), "focus regain blocks held shortcut until release");
        f->values[0].buttons = 0;
        pad.pollAt(1.04, true);
        f->values[0].buttons = uint16_t(PadButton::Y);
        check(pad.pollAt(1.05, true).wasPressed(PadButton::Y), "fresh button after focus regain works");
        pad.blockButtons(uint16_t(PadButton::Y));
        check(!pad.pollAt(1.06, true).down(PadButton::Y), "modal consumption suppresses held buttons");
        f->values[0].buttons = 0;
        pad.pollAt(1.07, true);
        f->values[0].buttons = uint16_t(PadButton::Y);
        check(pad.pollAt(1.08, true).wasPressed(PadButton::Y), "modal button becomes available after release");
        f->online[0] = false;
        s = pad.pollAt(1.09, true);
        check(!s.connected && s.buttons == 0 && s.left.y == 0, "disconnect cannot leave stuck axes or buttons");
        f->online[0] = true;
        f->values[0].buttons = uint16_t(PadButton::A);
        pad.pollAt(1.7, true);
        check(!pad.state().down(PadButton::A), "reconnect with held A does not trigger an action");
        auto missing = std::make_shared<Fake>();
        GamepadConfig cfg;
        cfg.slot = 1;
        missing->online[0] = true;
        Gamepad fixed(cfg, missing);
        check(!fixed.pollAt(0, true).connected, "explicit slot does not silently use a different device");
        cfg.enabled = false;
        auto disabledSource = std::make_shared<Fake>();
        Gamepad disabled(cfg, disabledSource);
        disabled.pollAt(0, true);
        check(disabledSource->calls[0] == 0, "disabled input makes no OS polling calls");
        GamepadState analog;
        analog.active = analog.connected = true;
        analog.left.y = .25f;
        analog.right.x = .5f;
        analog.buttons = uint16_t(PadButton::A);
        InputState input;
        mergeGameplay(input, analog);
        check(input.value(Key::Forward) == .25f && input.isDown(Key::Interact),
              "generic action mapping preserves analog strength");
        input.set(Key::Forward, true);
        mergeGameplay(input, analog);
        check(input.value(Key::Forward) == 1, "keyboard and controller combine without reducing held keyboard input");
        PlayerController player;
        player.position = {};
        player.fly = false;
        InputState motion;
        mergeGameplay(motion, analog);
        player.update(motion, 1);
        check(length(player.position) > .74f && length(player.position) < .76f,
              "gameplay player responds to partial stick input");
        auto run = [&](int fps) {
            preview::OrbitCamera camera(preview::Options::character().camera);
            GamepadState p;
            p.active = true;
            p.right = {.5f, .2f};
            for (int i = 0; i < fps; ++i)
                camera.gamepad(p, 1.f / fps);
            return camera.state();
        };
        auto a = run(30), b = run(144);
        check(std::abs(a.yaw - b.yaw) < 1e-5 && std::abs(a.pitch - b.pitch) < 1e-5,
              "gamepad orbit is frame-rate independent");
        preview::OrbitCamera camera(preview::Options::character().camera);
        auto initial = camera.eye();
        GamepadState p;
        p.active = true;
        p.left = {1, .5f};
        p.rightTrigger = 1;
        camera.gamepad(p, .1f);
        check(length(camera.eye() - initial) > .1f, "left stick and trigger affect preview camera");
        p.pressed = uint16_t(PadButton::A);
        camera.gamepad(p, .1f);
        check(length(camera.eye() - initial) < 1e-5, "gamepad A restores initial view");
        GamepadConfig options;
        check(options.parse("--gamepad-slot=3") && options.slot == 3, "slot CLI");
        check(options.parse("--gamepad-deadzone=0.2") && options.rightDeadzone == .2f, "shared deadzone CLI");
        check(options.parse("--gamepad-trigger-deadzone=0.1") && options.triggerDeadzone == .1f,
              "trigger deadzone CLI");
        for (auto arg : {"--gamepad-slot=4", "--gamepad-slot=1.5", "--gamepad-deadzone=1", "--gamepad=2",
                         "--gamepad-left-deadzone=nan"})
        {
            bool rejected = false;
            try
            {
                options.parse(arg);
            }
            catch (const std::exception &)
            {
                rejected = true;
            }
            check(rejected, arg);
        }
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
