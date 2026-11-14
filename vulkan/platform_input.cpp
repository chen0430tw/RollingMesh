#include "vk_engine.hpp"
#include "rme/input/ActionMap.hpp"
#include <Xinput.h>

namespace rmevk {
namespace {
rme::ActionMap bindings;
rme::InputState previous;
using GetState=DWORD(WINAPI*)(DWORD,XINPUT_STATE*);
HMODULE library=nullptr;
GetState getState=nullptr;
void stick(SHORT x,SHORT y,float deadzone,float& ox,float& oy) {
    float fx=float(x),fy=float(y),magnitude=std::sqrt(fx*fx+fy*fy);
    if(magnitude<=deadzone) { ox=oy=0;return; }
    float strength=std::clamp((magnitude-deadzone)/(32767.0f-deadzone),0.0f,1.0f);
    ox=fx/magnitude*strength;oy=fy/magnitude*strength;
}
void axis(rme::InputState& in,float value,rme::Key negative,rme::Key positive) {
    in.addAnalog(value<0?negative:positive,std::fabs(value));
}
}
void createInput() {
    const int codes[]={ 'W','S','A','D','E','Q', VK_LEFT,VK_RIGHT,VK_UP,VK_DOWN,'F','V','K',VK_SPACE,VK_SHIFT };
    for(size_t i=0;i<size_t(rme::Key::Count);++i) bindings.bind(rme::Key(i),codes[i]);
    const char* path=std::getenv("RME_INPUT_CONFIG");
    std::ifstream file(path?path:"config/input.cfg");
    if(file && !bindings.load(file)) std::printf("[input] invalid bindings; defaults retained\n");
    for(const wchar_t* name:{L"xinput1_4.dll",L"xinput9_1_0.dll"}) {
        library=LoadLibraryW(name);
        if(library) { getState=reinterpret_cast<GetState>(GetProcAddress(library,"XInputGetState"));if(getState) break;FreeLibrary(library);library=nullptr; }
    }
    std::printf("[input] action bindings ready; XInput %s\n",getState?"available":"unavailable");
}
rme::InputState pollInput() {
    rme::InputState in;
    if(GetForegroundWindow()==gHwnd) {
        in=bindings.sample([](int code){return (GetAsyncKeyState(code)&0x8000)!=0;});
        XINPUT_STATE state{};
        if(getState && getState(0,&state)==ERROR_SUCCESS) {
            const auto& pad=state.Gamepad;
            float x,y;stick(pad.sThumbLX,pad.sThumbLY,XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE,x,y);
            axis(in,x,rme::Key::StrafeLeft,rme::Key::StrafeRight);axis(in,y,rme::Key::Back,rme::Key::Forward);
            stick(pad.sThumbRX,pad.sThumbRY,XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE,x,y);
            axis(in,x,rme::Key::LookLeft,rme::Key::LookRight);axis(in,y,rme::Key::LookDown,rme::Key::LookUp);
            const std::pair<WORD,rme::Key> buttons[]={
                {XINPUT_GAMEPAD_LEFT_SHOULDER,rme::Key::Down},{XINPUT_GAMEPAD_RIGHT_SHOULDER,rme::Key::Up},
                {XINPUT_GAMEPAD_BACK,rme::Key::ToggleFly},{XINPUT_GAMEPAD_Y,rme::Key::ToggleView},
                {XINPUT_GAMEPAD_X,rme::Key::NextAnimation},{XINPUT_GAMEPAD_A,rme::Key::Interact},
                {XINPUT_GAMEPAD_LEFT_THUMB,rme::Key::Sprint}};
            for(auto [mask,key]:buttons) if(pad.wButtons&mask) in.set(key,true);
        }
    }
    in.edgesFrom(previous);previous=in;return in;
}
void destroyInput() { if(library) FreeLibrary(library);library=nullptr;getState=nullptr; }
} // namespace rmevk
