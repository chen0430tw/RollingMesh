// Prints what importUnityScene makes of a scene, as one JSON object per line.
// tools/validate_unity.py builds a small Unity project and checks the output.
#include "rme/editor/UnityImport.hpp"
#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>
// Windows command lines are UTF-16; the importer takes UTF-8.
static std::string utf8(const wchar_t *s) {
  auto u = std::filesystem::path(s).u8string();
  return std::string(u.begin(), u.end());
}
int wmain(int argc, wchar_t **argv) {
  if (argc < 3) {
    std::printf("usage: test_unity scene.unity output-folder\n");
    return 2;
  }
  try {
    auto scene = rme::editor::importUnityScene(utf8(argv[1]), utf8(argv[2]));
    for (auto &o : scene.objects) {
      auto &p = o.placement.position;
      auto &b = o.localBounds;
      auto &m = *o.material;
      std::printf("{\"name\":\"%s\",\"x\":%.4f,\"y\":%.4f,\"z\":%.4f,\"sx\":%.4f,\"sy\":%.4f,\"sz\":%.4f,"
                  "\"r\":%.3f,\"g\":%.3f,\"b\":%.3f,\"texture\":\"%s\"}\n",
                  o.name.c_str(), p.x, p.y, p.z, b.mx.x - b.mn.x, b.mx.y - b.mn.y, b.mx.z - b.mn.z, m.color[0],
                  m.color[1], m.color[2], m.texture.empty() ? "" : "yes");
    }
    for (auto &n : scene.notes)
      std::printf("NOTE %s\n", n.c_str());
    std::printf("MESHES %zu\n", scene.meshFiles);
    return 0;
  } catch (const std::exception &e) {
    std::printf("ERROR %s\n", e.what());
    return 1;
  }
}
