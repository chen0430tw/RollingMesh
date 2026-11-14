#pragma once
#include "rme/game/PlayerController.hpp"
#include <string>
namespace rme {
struct SaveGame {
    std::string scene;
    PlayerController player;
    bool thirdPerson=false,won=false;
    int animation=0;
};
bool saveGame(const std::string& path,const SaveGame& state);
bool loadGame(const std::string& path,SaveGame& out);
}
