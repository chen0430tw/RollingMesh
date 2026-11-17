#include "rme/editor/Placement.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace rme;
using namespace rme::editor;
void check(bool b, const char *s) {
  if (!b)
    throw std::runtime_error(s);
  std::cout << "PASS " << s << '\n';
}
template <class F> void rejects(F f, const char *s) {
  bool b = false;
  try {
    f();
  } catch (const std::exception &) {
    b = true;
  }
  check(b, s);
}
int main() {
  try {
    PlacementScene scene;
    Object o;
    o.source = "cube.obj";
    o.name = "Cube";
    o.localBounds = {{-.5f, 0, -.5f}, {.5f, 1, .5f}};
    auto a = scene.add(o);
    o.placement.position = {3, 0, 0};
    auto b = scene.add(o);
    check(a != b, "one resource can have distinct placement instances");
    scene.selectRegion({{-1, -1, -1}, {1, 2, 1}});
    check(scene.selected().size() == 1 && scene.selected()[0] == a,
          "world range selects intersecting instance");
    scene.selectRegion({{-.1f, .1f, -.1f}, {.1f, .9f, .1f}}, true);
    check(scene.selected().empty(),
          "fully-contained range excludes partial overlap");
    Camera camera({0, 1, 6}, {0, .5f, 0}, {0, 1, 0}, 1.04719755f, 1.5f, .05f,
                  100);
    auto projected = camera.project({0, .5f, 0}, 1000, 1000);
    auto ray = viewRay(camera, projected.x / 1000, projected.y / 1000);
    check(scene.pick(ray) == a, "screen ray agrees with renderer projection");
    scene.selectRect(camera, {.4f, .3f, .6f, .7f});
    check(scene.selected().size() == 1 && scene.selected()[0] == a,
          "viewport rectangle selects projected bounds");
    uint64_t ids[]{a, b};
    scene.select(ids);
    auto before = scene.pivot();
    scene.moveSelection({{5, 0, 5}, 90, 2});
    auto p = scene.object(a).placement.position,
         q = scene.object(b).placement.position;
    check(std::abs(length(q - p) - 6) < .001f,
          "group rotation and scale preserve proportional separation");
    check(length(scene.pivot() - Vec3{5, 0, 5}) < .001f,
          "group lands at specified pivot");
    scene.placeSelection({2.24f, 0, 3.26f}, .5f);
    check(length(scene.pivot() - Vec3{2, 0, 3.5f}) < .001f,
          "grid snap applies to placement anchor");
    Material mat;
    mat.color = {.2f, .7f, .8f, 1};
    auto obj = scene.object(a);
    obj.material = mat;
    scene.replace(a, obj);
    auto prefab = capturePrefab(scene);
    auto copies = instantiate(prefab, {{10, 0, 0}, 0, 1});
    check(copies.size() == 2 && length(copies[0].placement.position -
                                       copies[1].placement.position) > 5.9f,
          "prefab retains members and relative spacing");
    check(copies[0].material && copies[0].material->color == mat.color,
          "prefab retains material override");
    auto file =
        std::filesystem::temp_directory_path() /
        ("rme_prefab_" +
         std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()) +
         ".rmeprefab");
    savePrefab(utf8(file), prefab);
    check(readPrefab(utf8(file)).members.size() == 2,
          "prefab round-trip is durable");
    auto old = scene.pivot();
    rejects([&] { scene.moveSelection({{0, 0, 0}, 0, -1}); },
            "invalid scale rejected");
    check(length(scene.pivot() - old) < .0001f,
          "invalid transform leaves placements intact");
    rejects([&] { scene.selectRegion({{1, 0, 0}, {-1, 1, 1}}); },
            "reversed world range rejected");
    Object emitter;
    emitter.kind = "particles";
    emitter.localBounds = {{-.2f, 0, -.2f}, {.2f, .5f, .2f}};
    prefab.members.push_back(emitter);
    prefab.validate();
    savePrefab(utf8(file), prefab);
    check(readPrefab(utf8(file)).members.back().emitter[0] == 900,
          "prefab persists Sparks preset");
    Object actor = o;
    actor.kind = "mmd";
    prefab.members.push_back(actor);
    prefab.validate();
    prefab.members.push_back(actor);
    rejects([&] { savePrefab(utf8(file), prefab); },
            "unsupported extra dynamic MMD slot is rejected before save");
    check(readPrefab(utf8(file)).members.size() == 3,
          "invalid prefab preserves existing file");
    std::cout << "Placement fixtures retained at " << utf8(file) << '\n';
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
