#pragma once
#include "rme/game/Level.hpp"
#include <string>
#include <array>

namespace rme {

// Load a `.rmscene` text scene file into a Level (geometry + colliders + goal +
// spawn). Returns false if the file cannot be opened (caller may fall back to a
// built-in level) or if any line is malformed — an unknown directive included —
// in which case the caller's scene is left as it was. A model the file names but
// that is missing is warned about and skipped, and the rest of the scene builds.
// See docs/SCENE_FORMAT.md for the format.
//
// Model paths inside the scene are resolved relative to the current working
// directory (run the viewer from the project root / the dir that holds assets/).
// Actor: a skinned glTF figure the anime timeline poses (三渲二). It is not part of the
// level mesh — the viewer gives each one its own skinned renderer.
enum class SceneItemType { Box, Model, Prop, Gimi, Actor };
struct SceneItem {
    SceneItemType type=SceneItemType::Box;
    Vec3 position{},halfExtent{.5f,.5f,.5f}; // non-box models use x/z and rest on floorY
    Color color{1,1,1,1};
    std::string asset,texture;
    float fit=2,metallic=0,roughness=.6f,yawDegrees=0;
    bool solid=false;
};
struct SceneDocument {
    float floorY=0;
    Vec2 spawn{},goal{};
    bool hasGoal=false,hasLight=false,hasBounds=false;
    std::array<float,4> bounds{-6.35f,6.35f,-6.35f,6.35f}; // minX,maxX,minZ,maxZ for network worlds
    std::string assetRoot; // Optional root relative to the scene file; empty keeps the legacy working-directory contract.
    Vec3 light{};
    std::vector<SceneItem> items;
};
// Parse/save independent of asset availability; malformed input leaves out unchanged.
bool readSceneDocument(const std::string& path,SceneDocument& out);
bool saveSceneDocument(const std::string& path,const SceneDocument& scene);
bool buildScene(const SceneDocument& scene,Level& out);
bool loadScene(const std::string& path, Level& out);

} // namespace rme
