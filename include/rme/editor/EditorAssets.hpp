#pragma once
#include "rme/editor/EditorProject.hpp"
#include "rme/editor/Placement.hpp"
#include "rme/runtime/AssetStream.hpp"
namespace rme::editor {
// A GIMI .buf / .ib becomes the mod .ini that describes it; other paths are unchanged.
std::string resolveModelPath(const std::string &);
stream::Asset loadModel(const std::string &);
stream::Asset loadModel(const Object &);
stream::Asset loadPlacedModel(const Object &);
TxdTexture loadTexture(const std::string &);
} // namespace rme::editor
