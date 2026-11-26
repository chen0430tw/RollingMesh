#pragma once
#include "rme/editor/Placement.hpp"
#include <string>
#include <vector>
namespace rme::editor {
struct UnityScene {
  std::vector<Object> objects;  // ready to add to a PlacementScene
  std::vector<std::string> notes; // what could not be brought over, and why
  size_t meshFiles = 0;
};
// Reads a text-serialized Unity .unity scene (or .prefab) from inside a Unity
// project. Each mesh renderer becomes an object whose rotation and scale are baked
// into an OBJ under `output`; built-in cubes, spheres, cylinders, planes and quads
// are recreated. FBX / OBJ models, prefab instances and .mat colours and textures
// are followed through the project's .meta GUIDs.
UnityScene importUnityScene(const std::string &file, const std::string &output);
// A mesh in engine world coordinates (x,y,z triples, counter-clockwise triangles)
// written to `objFile` and returned as an object standing where the mesh is.
Object meshObject(const std::string &name, const std::vector<float> &positions,
                  const std::vector<int> &triangles, const std::array<float, 4> &color,
                  const std::string &objFile, const std::vector<float> &normals = {},
                  const std::vector<float> &uvs = {}, const std::string &texture = {});
} // namespace rme::editor
