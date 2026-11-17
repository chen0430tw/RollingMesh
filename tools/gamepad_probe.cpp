#include "rme/input/Gamepad.hpp"
#include <chrono>
#include <iostream>
#include <thread>
int main(int argc, char **argv)
{
    try
    {
        rme::input::GamepadConfig config;
        double seconds = 0;
        for (int i = 1; i < argc; ++i)
        {
            std::string arg = argv[i];
            if (config.parse(arg))
                continue;
            if (arg.rfind("--seconds=", 0) == 0)
            {
                size_t n = 0;
                seconds = std::stod(arg.substr(10), &n);
                if (n != arg.size() - 10 || !std::isfinite(seconds) || seconds < 0 || seconds > 120)
                    throw std::invalid_argument("seconds must be 0..120");
            }
            else
                throw std::invalid_argument("unknown probe argument");
        }
        rme::input::Gamepad pad(config);
        auto start = std::chrono::steady_clock::now();
        rme::input::GamepadState before;
        bool first = true;
        do
        {
            const auto &s = pad.poll(true);
            if (first || s.connected != before.connected || s.slot != before.slot || s.buttons != before.buttons ||
                std::abs(s.left.x - before.left.x) > .01f || std::abs(s.left.y - before.left.y) > .01f ||
                std::abs(s.right.x - before.right.x) > .01f || std::abs(s.right.y - before.right.y) > .01f ||
                std::abs(s.leftTrigger - before.leftTrigger) > .01f ||
                std::abs(s.rightTrigger - before.rightTrigger) > .01f)
            {
                std::cout << "[pad] connected=" << s.connected << " count=" << s.connectedCount << " slot=" << s.slot
                          << " packet=" << s.packet << " buttons=" << s.buttons << " pressed=" << s.pressed
                          << " released=" << s.released << " left=" << s.left.x << ',' << s.left.y
                          << " right=" << s.right.x << ',' << s.right.y << " triggers=" << s.leftTrigger << ','
                          << s.rightTrigger << std::endl;
                before = s;
                first = false;
            }
            if (seconds == 0)
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
        } while (std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() < seconds);
        std::cout << "[pad] API=" << pad.apiName() << std::endl;
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
