#pragma once
#include "rme/input/Input.hpp"
#include "rme/math/Vec.hpp"
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>
namespace rme::script {
struct SceneCommand{enum class Kind{Position,Destroy};Kind kind;uint64_t id;Vec3 position{};};
struct SoundRequest{std::string path;Vec3 position{};float volume=1;};
struct SceneHit{uint64_t id=0;Vec3 position{},normal{};float fraction=0;};
// Host-owned callbacks. A script submits one transaction only after Update
// returns successfully. No editor, renderer or physics implementation leaks in.
struct GameplayApi {
    InputState input;
    std::function<bool(const SoundRequest&)> playSound;
    std::function<std::vector<uint64_t>()> objects;
    std::function<std::optional<Vec3>(uint64_t)> position;
    std::function<void(std::span<const SceneCommand>)> apply;
    std::function<std::optional<SceneHit>(Vec3,Vec3)> raycast;
    // The playable character: where its feet are, and putting it somewhere else.
    std::function<std::optional<Vec3>()> player;
    std::function<void(Vec3)> movePlayer;
    // Text over the game: a status panel in the top left corner and a banner in the
    // middle (its first line is large). Stays until replaced; empty hides that part.
    std::function<void(const std::string&,const std::string&)> showText;
};
}
