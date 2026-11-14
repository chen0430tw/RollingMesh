#pragma once
#include "vk_engine.hpp"
namespace rmevk {
inline bool gMenuOpen=false;
HudFrame& sessionUiFrame(int frame);
void updateSessionUi(int frame);
void drawSessionUi(VkCommandBuffer cmd,int frame);
void destroySessionUi();
bool sessionUiKey(WPARAM key,LPARAM flags);
bool sessionUiMouse(int x,int y,bool click);
void processSessionRequests();
void createSessionAudio();
void playGoalAudio();
}
