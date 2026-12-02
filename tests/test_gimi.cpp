// GIMI / 3DMigoto ini loading: merged mods with $swapvar variants and texture slots.
#include "rme/asset/AssetImport.hpp"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>
namespace fs = std::filesystem;
static void check(bool ok, const char *what) {
  if (!ok)
    throw std::runtime_error(what);
  std::printf("PASS %s\n", what);
}
static void write(const fs::path &p, const void *data, size_t n) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary).write(static_cast<const char *>(data), std::streamsize(n));
}
// Variant v: `vertices` positions at x = v (so a mix-up shows), one triangle list.
static void variant(const fs::path &dir, int v, size_t vertices, const std::vector<uint32_t> &indices) {
  std::vector<float> position(vertices * 10, 0.f), texcoord(vertices * 5, 0.f);
  for (size_t i = 0; i < vertices; ++i) {
    position[i * 10] = float(v);
    position[i * 10 + 1] = float(i);
    position[i * 10 + 4] = 1;
  }
  write(dir / "Position.buf", position.data(), position.size() * 4);
  write(dir / "Texcoord.buf", texcoord.data(), texcoord.size() * 4);
  write(dir / "Body.ib", indices.data(), indices.size() * 4);
  write(dir / "BodyDiffuse.dds", "x", 1);
  write(dir / "BodyLightMap.dds", "x", 1);
  write(dir / "BodyShadow.dds", "x", 1);
}
static std::string ini(int swapvar) {
  std::string s = "[Constants]\nglobal persist $swapvar = " + std::to_string(swapvar) + "\n\n";
  s += "[TextureOverridePosition]\nhash = 1\nrun = CommandListPosition\n\n";
  s += "[TextureOverrideBody]\nhash = 2\nrun = CommandListBody\n\n";
  s += "[CommandListPosition]\nif $swapvar == 0\n\tvb0 = ResourcePosition.0\n\tvb1 = ResourceTexcoord.0\nelse if $swapvar == 1\n\tvb0 = ResourcePosition.1\n\tvb1 = ResourceTexcoord.1\nendif\n\n";
  s += "[CommandListBody]\nif $swapvar == 0\n\tib = ResourceBodyIB.0\n\tps-t0 = ResourceBodyDiffuse.0\n\tps-t1 = ResourceBodyLightMap.0\n\tps-t2 = ResourceBodyShadow.0\nelse if $swapvar == 1\n\tib = ResourceBodyIB.1\n\tps-t0 = ResourceBodyDiffuse.1\n\tps-t1 = ResourceBodyLightMap.1\n\tps-t2 = ResourceBodyShadow.1\nendif\n\n";
  for (int v = 0; v < 2; ++v) {
    auto n = std::to_string(v);
    s += "[ResourcePosition." + n + "]\ntype = Buffer\nstride = 40\nfilename = .\\0" + n + "\\Position.buf\n";
    s += "[ResourceTexcoord." + n + "]\ntype = Buffer\nstride = 20\nfilename = .\\0" + n + "\\Texcoord.buf\n";
    s += "[ResourceBodyIB." + n + "]\ntype = Buffer\nformat = DXGI_FORMAT_R32_UINT\nfilename = .\\0" + n + "\\Body.ib\n";
    s += "[ResourceBodyDiffuse." + n + "]\nfilename = .\\0" + n + "\\BodyDiffuse.dds\n";
    s += "[ResourceBodyLightMap." + n + "]\nfilename = .\\0" + n + "\\BodyLightMap.dds\n";
    s += "[ResourceBodyShadow." + n + "]\nfilename = .\\0" + n + "\\BodyShadow.dds\n";
  }
  return s;
}
int main() {
  try {
    auto root = fs::temp_directory_path() / "rme_gimi_merged";
    fs::remove_all(root);
    // Variant 0: 3 vertices, 1 triangle. Variant 1: 6 vertices, 2 triangles that index past 3.
    variant(root / "00", 0, 3, {0, 1, 2});
    variant(root / "01", 1, 6, {0, 1, 2, 3, 4, 5});
    auto path = root / "merged.ini";
    for (int swapvar : {0, 1}) {
      std::ofstream(path) << ini(swapvar);
      auto m = rme::loadGimi(std::string(reinterpret_cast<const char *>(path.u8string().c_str())));
      bool sameVariant = !m.mesh.vertices.empty();
      for (auto &v : m.mesh.vertices)
        sameVariant = sameVariant && v.position.x == float(swapvar);
      size_t tris = swapvar ? 2 : 1, verts = swapvar ? 6 : 3;
      check(sameVariant && m.mesh.vertices.size() == verts && m.mesh.triangles.size() == tris,
            swapvar ? "$swapvar = 1 reads variant 1 only" : "$swapvar = 0 reads variant 0 only");
      // Like real merged mods, the labels are off by one slot: ps-t0 "Diffuse" is the normal map,
      // ps-t1 "LightMap" the colour, ps-t2 "Shadow" the lightmap. Slots decide, not names.
      check(m.surfaces.size() == 1 && m.surfaces[0].texture.find("0" + std::to_string(swapvar) + "/BodyLightMap") != std::string::npos &&
                m.surfaces[0].lightmap.find("0" + std::to_string(swapvar) + "/BodyShadow") != std::string::npos,
            "colour from ps-t1 and lightmap from ps-t2 of the same variant");
    }
    fs::remove_all(root);
    return 0;
  } catch (const std::exception &e) {
    std::printf("FAIL %s\n", e.what());
    return 1;
  }
}
