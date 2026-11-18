#include "rme/input/ActionMap.hpp"
#include "rme/input/Gamepad.hpp"
#include "runtime_session.hpp"
#include "vk_engine.hpp"
namespace rmevk
{
namespace
{
rme::ActionMap bindings;
rme::InputState previous;
std::unique_ptr<rme::input::Gamepad> gamepad;
} // namespace
void createInput()
{
    bindings = {};
    previous = {};
    const int codes[] = {'W',   'S',     'A', 'D', 'E', 'Q',      VK_LEFT, VK_RIGHT,
                         VK_UP, VK_DOWN, 'F', 'V', 'K', VK_SPACE, VK_SHIFT, VK_ESCAPE,VK_F9,VK_F10,VK_F12};
    for (size_t i = 0; i < size_t(rme::Key::Count); ++i)
        bindings.bind(rme::Key(i), codes[i]);
    const char *path = std::getenv("RME_INPUT_CONFIG");
    std::ifstream file(path ? path : "config/input.cfg");
    if (file && !bindings.load(file))
        std::printf("[input] invalid bindings; defaults retained\n");
    rme::input::GamepadConfig cfg;
    if (auto v = std::getenv("RME_GAMEPAD"))
        cfg.parse(std::string("--gamepad=") + v);
    if (auto v = std::getenv("RME_GAMEPAD_SLOT"))
        cfg.parse(std::string("--gamepad-slot=") + v);
    if (auto v = std::getenv("RME_GAMEPAD_DEADZONE"))
        cfg.parse(std::string("--gamepad-deadzone=") + v);
    cfg.report = std::getenv("RME_GAMEPAD_REPORT") != nullptr;
    gamepad = std::make_unique<rme::input::Gamepad>(cfg);
    std::printf("[input] action bindings ready; %s\n", gamepad->apiName());
}
rme::InputState pollInput()
{
    rme::InputState in;
    bool focused = GetForegroundWindow() == gHwnd;
    const auto &pad = gamepad->poll(focused);
    if (focused)
    {
        using rme::input::PadButton;
        bool menuBefore = gMenuOpen;
        if (pad.wasPressed(PadButton::Start))
            sessionUiKey(VK_ESCAPE, 0);
        if (menuBefore && gMenuOpen)
        {
            if (pad.wasPressed(PadButton::Up))
                sessionUiKey(VK_UP, 0);
            if (pad.wasPressed(PadButton::Down))
                sessionUiKey(VK_DOWN, 0);
            if (pad.wasPressed(PadButton::A))
                sessionUiKey(VK_RETURN, 0);
            if (pad.wasPressed(PadButton::B))
                sessionUiKey(VK_ESCAPE, 0);
        }
        if (menuBefore || gMenuOpen)
            gamepad->blockButtons(pad.buttons);
        if (!menuBefore && !gMenuOpen)
        {
            in = bindings.sample([](int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; });
            rme::input::mergeGameplay(in, pad);
        }
    }
    in.edgesFrom(previous);
    previous = in;
    return in;
}
void destroyInput()
{
    gamepad.reset();
    previous = {};
}
} // namespace rmevk
