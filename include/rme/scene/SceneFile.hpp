#pragma once
#include "rme/game/Level.hpp"
#include <string>

namespace rme {

// Load a `.rmscene` text scene file into a Level (geometry + colliders + goal +
// spawn). Returns false if the file cannot be opened (caller may fall back to a
// built-in level). Unknown directives and missing models are warned and skipped.
// See SCENE_FORMAT.md for the format.
//
// Model paths inside the scene are resolved relative to the current working
// directory (run the viewer from the project root / the dir that holds assets/).
bool loadScene(const std::string& path, Level& out);

} // namespace rme
