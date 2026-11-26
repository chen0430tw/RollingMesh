#pragma once
#include "rme/geometry/GeometryTypes.hpp"
#include <array>
#include <string>
#include <vector>
namespace rme {
// One FBX mesh part with a single material, in right-handed Y-up meters.
// Normals follow the engine convention (pointing inward).
struct FbxPart {
  std::string node, material;
  Mesh mesh;
  std::string texture; // absolute path of the base-colour image, or empty
  std::array<float, 4> color{1, 1, 1, 1};
  float metallic = 0, roughness = .6f;
};
struct FbxOptions {
  // Only nodes / meshes with this name (Unity references sub-meshes by name).
  std::string only;
  // false: geometry in its node's own space, for callers that place it themselves.
  bool world = true;
};
// Throws std::runtime_error when the file cannot be read.
std::vector<FbxPart> loadFbx(const std::string &path, const FbxOptions & = {});
} // namespace rme
