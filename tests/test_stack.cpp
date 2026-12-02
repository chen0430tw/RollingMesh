// 2.5D sprite stacking: slicing, solid fill, gradient sheet, PNG and project round trip.
#include "rme/editor/ProjectDocument.hpp"
#include "rme/math/Camera.hpp"
#include "rme/editor/Placement.hpp"
#include "rme/stack/SpriteStack.hpp"
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
using namespace rme;
static void check(bool ok, const char *what) {
  if (!ok)
    throw std::runtime_error(what);
  std::printf("PASS %s\n", what);
}
// Axis-aligned box from mn to mx, rme inward normals, one colour per vertex.
static ImportedModel box(Vec3 mn, Vec3 mx, Color color) {
  ImportedModel m;
  Vec3 c[8];
  for (int i = 0; i < 8; ++i)
    c[i] = {i & 1 ? mx.x : mn.x, i & 2 ? mx.y : mn.y, i & 4 ? mx.z : mn.z};
  int faces[6][4] = {{0, 2, 3, 1}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 6, 7, 3}, {0, 4, 6, 2}, {1, 3, 7, 5}};
  Vec3 inward[6] = {{0, 0, 1}, {0, 0, -1}, {0, 1, 0}, {0, -1, 0}, {1, 0, 0}, {-1, 0, 0}};
  for (int f = 0; f < 6; ++f) {
    uint32_t base = uint32_t(m.mesh.vertices.size());
    for (int k = 0; k < 4; ++k) {
      Vertex v;
      v.position = c[faces[f][k]];
      v.normal = inward[f];
      v.color = color;
      m.mesh.vertices.push_back(v);
    }
    m.mesh.triangles.push_back({base, base + 1, base + 2});
    m.mesh.triangles.push_back({base, base + 2, base + 3});
  }
  return m;
}
static int opaque(const stack::Slices &s, int k) {
  int n = 0;
  auto p = s.layer(k);
  for (int i = 0; i < s.width * s.depth; ++i)
    n += p[i * 4 + 3] != 0;
  return n;
}
int main() {
  try {
    stack::Options o;
    o.voxel = .1f;
    // A 1 x 0.5 x 0.6 m box: 10 x 6 texels, 5 layers, every layer a full rectangle.
    auto b = box({0, 0, 0}, {1, .5f, .6f}, {1, 0, 0, 1});
    auto s = stack::bake(b, {}, o);
    check(s.width == 10 && s.depth == 6 && s.layers == 5 && std::abs(s.voxel - .1f) < 1e-6f, "slice grid follows the voxel size");
    bool solid = true;
    for (int k = 0; k < s.layers; ++k)
      solid = solid && opaque(s, k) == 60;
    check(solid && s.filled > 0, "inside of a closed mesh is filled in every layer");
    auto top = s.layer(s.layers - 1);
    check(top[0] > 100 && top[1] == 0 && top[2] == 0, "colour comes from the mesh (red)");
    // An L shape: a tall post on a wide base; upper layers only show the post.
    auto l = box({0, 0, 0}, {1, .2f, 1}, {0, 0, 1, 1});
    auto post = box({.02f, .2f, .02f}, {.28f, 1, .28f}, {0, 1, 0, 1}); // inside texel bounds: 3 x 3
    uint32_t base = uint32_t(l.mesh.vertices.size());
    l.mesh.vertices.insert(l.mesh.vertices.end(), post.mesh.vertices.begin(), post.mesh.vertices.end());
    for (auto t : post.mesh.triangles)
      l.mesh.triangles.push_back({t.a + base, t.b + base, t.c + base});
    auto ls = stack::bake(l, {}, o);
    check(ls.layers == 10 && opaque(ls, 0) == 100 && opaque(ls, 9) == 9, "upper layers keep only the post");
    // Side-scrolling slices: cut along depth (z), rows up the y axis, sheet upright.
    stack::Options side = o;
    side.sideScroll = true;
    auto ss = stack::bake(b, {}, side);
    check(ss.side && ss.width == 10 && ss.depth == 5 && ss.layers == 6, "side slices run along the depth axis");
    auto sl = stack::bake(l, {}, side);   // base 1 x 0.2 x 1, post 0.26 wide up to 1 m
    auto upright = stack::sheet(sl, 1, 0);
    // The post stands at the back-left (z < 0.28): the front layer only shows the base.
    int front = sl.layers - 1, topRow = 0, bottomRow = 0, postTexels = 0;
    for (int x = 0; x < sl.width; ++x) {
      topRow += upright.rgba[(size_t(0) * upright.width + front * sl.width + x) * 4 + 3] != 0;
      bottomRow += upright.rgba[(size_t(upright.height - 1) * upright.width + front * sl.width + x) * 4 + 3] != 0;
      postTexels += upright.rgba[(size_t(0) * upright.width + 1 * sl.width + x) * 4 + 3] != 0;
    }
    check(topRow == 0 && bottomRow == 10, "side sheet is upright: the base at the bottom of the front layer");
    check(postTexels == 3, "the post shows at the top of a back layer");
    // Textured quad lying flat: the texture is sampled, transparent texels are cut.
    ImportedModel quad;
    for (auto [x, z, u, v] : {std::array<float, 4>{0, 0, 0, 0}, {1, 0, 1, 0}, {1, 1, 1, 1}, {0, 1, 0, 1}}) {
      Vertex vx;
      vx.position = {x, 0, z};
      vx.normal = {0, -1, 0};
      vx.uv = {u, v};
      quad.mesh.vertices.push_back(vx);
    }
    quad.mesh.triangles = {{0, 1, 2}, {0, 2, 3}};
    quad.surfaces.push_back({0, 6, "Checker.PNG"});
    TxdTexture checker{"checker.png", 2, 1, {255, 255, 0, 255, 0, 0, 0, 0}};
    auto qs = stack::bake(quad, {checker}, o);
    check(qs.layers == 1 && opaque(qs, 0) == 50, "texture alpha cuts half of a flat quad");
    // Alpha that holds other data (not clear-or-opaque) is ignored, as the 3D renderer does.
    TxdTexture mask{"checker.png", 2, 1, {255, 255, 0, 40, 0, 0, 0, 200}};
    check(opaque(stack::bake(quad, {mask}, o), 0) == 100, "non-mask texture alpha is not a cut-out");
    // Sheet: one row, bottom layer left, darker toward the bottom.
    auto sheet = stack::sheet(s, .5f, 0);
    check(sheet.width == 50 && sheet.height == 6, "sheet lays layers out in a row");
    check(sheet.rgba[0] < sheet.rgba[(size_t(40)) * 4] && std::abs(stack::layerShade(0, 5, .5f) - .5f) < 1e-6f && stack::layerShade(4, 5, .5f) == 1,
          "gradient darkens lower layers");
    auto grid = stack::sheet(s, 1, 2);
    check(grid.width == 20 && grid.height == 18, "sheet wraps into rows");
    auto png = std::filesystem::temp_directory_path() / "rme_stack_test.png";
    stack::savePng(png.u8string().size() ? std::string(reinterpret_cast<const char *>(png.u8string().c_str())) : "", sheet);
    std::ifstream f(png, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(f)), {});
    f.close();
    check(bytes.size() > 8 + 25 && bytes.compare(1, 3, "PNG") == 0 && bytes.find("IHDR") == 12 && bytes.find("IEND") != std::string::npos,
          "PNG file written");
    std::filesystem::remove(png);
    bool rejected = false;
    try {
      stack::Options bad;
      bad.pitchDegrees = 91;
      bad.validate();
    } catch (const std::invalid_argument &) {
      rejected = true;
    }
    check(rejected, "out-of-range options are rejected");
    stack::Options steep, low;
    steep.pitchDegrees = 90;
    low.pitchDegrees = 10;
    steep.validate();
    low.validate();
    low.pitchDegrees = 0;
    low.validate();
    check(true, "pitch from 0 to 90 degrees is accepted");
    // Straight down: screen up is the horizontal view direction, rays stay finite and vertical.
    auto down = Camera::orthographic({0, 10, 0}, {0, 0, 0}, {0, 0, -1}, 8, 1, -100, 100);
    auto r = editor::viewRay(down, .25f, .75f);
    check(std::isfinite(r.origin.x) && std::abs(r.dir.y + 1) < 1e-5f && r.origin.x < 0 && r.origin.z > 0,
          "straight-down orthographic rays are vertical and finite");
    // Orthographic picking rays are parallel and start behind the view.
    auto cam = Camera::orthographic({0, 10, 10}, {0, 0, 0}, {0, 1, 0}, 8, 1, -100, 100);
    auto a = editor::viewRay(cam, .5f, .5f), c = editor::viewRay(cam, .9f, .1f);
    check(std::abs(dot(a.dir, c.dir) - 1) < 1e-5f && length(a.dir) > .99f, "orthographic rays are parallel");
    Vec3 hit = a.origin + a.dir * (-(a.origin.y) / a.dir.y);
    check(std::abs(hit.x) < 1e-3f && std::abs(hit.z) < 1e-3f, "centre ray reaches the target");
    // Project round trip (version 6).
    auto dir = std::filesystem::temp_directory_path() / "rme_stack_project";
    std::filesystem::create_directories(dir);
    editor::ProjectDocument doc;
    doc.root = std::string(reinterpret_cast<const char *>(dir.u8string().c_str()));
    std::ofstream(dir / "scene.rmscene") << "floor 0\n";
    doc.scene = doc.root + "/scene.rmscene";
    doc.stack.enabled = true;
    doc.stack.voxel = .05f;
    doc.stack.maxSize = 128;
    doc.stack.shade = .3f;
    doc.stack.pitchDegrees = 0;
    doc.stack.sideScroll = true;
    auto file = doc.root + "/stack.rmeproj";
    editor::saveProject(file, doc);
    std::ifstream pf(std::filesystem::path(dir / "stack.rmeproj"));
    std::string head;
    std::getline(pf, head);
    pf.close();
    auto again = editor::readProject(file);
    check(head == "RME_PROJECT 6" && again.stack == doc.stack, "2.5D settings round trip in a version 6 project");
    editor::ProjectDocument plain;
    plain.root = doc.root;
    plain.scene = doc.scene;
    editor::saveProject(file, plain);
    std::ifstream pf2(std::filesystem::path(dir / "stack.rmeproj"));
    std::getline(pf2, head);
    pf2.close();
    check(head == "RME_PROJECT 3" && !editor::readProject(file).stack.enabled, "projects without 2.5D keep the old version");
    std::filesystem::remove_all(dir);
    return 0;
  } catch (const std::exception &e) {
    std::printf("FAIL %s\n", e.what());
    return 1;
  }
}
