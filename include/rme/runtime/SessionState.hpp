#pragma once
#include "rme/runtime/RuntimeWorld.hpp"
#include <string>
namespace rme::runtime {
struct SessionState {
    std::string scene,character,project;
    uint64_t sceneSignature=0;
    Vec3 player{};float yaw=0;double worldTime=0;
    std::vector<ObjectState> objects;
    void validate()const;
};
void saveSession(const std::string& path,const SessionState&);
SessionState loadSession(const std::string& path);
uint64_t sessionSourceSignature(const std::string& scenePath);
}
