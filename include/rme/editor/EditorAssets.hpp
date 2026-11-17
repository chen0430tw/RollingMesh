#pragma once
#include "rme/editor/EditorProject.hpp"
#include "rme/runtime/AssetStream.hpp"
namespace rme::editor {
stream::Asset loadModel(const std::string &);
TxdTexture loadTexture(const std::string &);
} // namespace rme::editor
