#pragma once
#include "rme/editor/EditorProject.hpp"
#include "rme/editor/Placement.hpp"
#include "rme/runtime/AssetStream.hpp"
namespace rme::editor {
stream::Asset loadModel(const std::string &);
stream::Asset loadModel(const Object &);
stream::Asset loadPlacedModel(const Object &);
TxdTexture loadTexture(const std::string &);
} // namespace rme::editor
