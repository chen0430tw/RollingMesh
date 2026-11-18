#include "rme/editor/EditorAssets.hpp"
#include "rme/editor/StudioProject.hpp"
#include "rme/editor/ProjectDocument.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
namespace fs = std::filesystem;
using namespace rme::editor;
void check(bool b, const char *s) {
  if (!b)
    throw std::runtime_error(s);
  std::cout << "PASS " << s << '\n';
}
template <class F> void rejects(F f, const char *s) {
  bool bad = false;
  try {
    f();
  } catch (const std::exception &) {
    bad = true;
  }
  check(bad, s);
}
int main() {
  try {
    auto dir =
        fs::temp_directory_path() /
        ("rme_editor_" +
         std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()));
    Project p(utf8(dir));
    auto obj = dir / fromUtf8("中文模型.obj");
    std::ofstream(obj) << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    auto a = p.import(utf8(obj));
    check(a.kind == "model" && fs::exists(fromUtf8(a.record)),
          "Unicode source registered with durable metadata");
    check(p.import(utf8(obj)).record == a.record &&
              Project(utf8(dir)).assets().size() == 1,
          "duplicate imports reuse record across reopen");
    auto mesh = loadModel(utf8(obj));
    check(mesh.model.mesh.triangles.size() == 1, "Unicode OBJ really decodes");
    rejects([&] { p.path("../escape.rmemat"); },
            "project path traversal rejected");
    rejects([&] { p.import(utf8(dir / "missing.obj")); },
            "missing asset rejected before writing");
    Project other(utf8(dir / "other"));auto otherAsset=other.import(utf8(obj));
    rejects([&]{p.removeAsset(otherAsset.record);},"cannot remove another project asset record");
    check(fs::exists(fromUtf8(otherAsset.record)),"foreign asset record preserved");
    const auto removed=p.removeAsset(a.record);
    check(removed.source==a.source && p.assets().empty() && fs::exists(obj),"asset removal deletes registration and preserves source");
    check(Project(utf8(dir)).assets().empty(),"asset removal persists after reopening catalog");
    rejects([&]{p.removeAsset(utf8(obj));},"source files cannot be deleted through asset removal");
    check(p.import(utf8(obj)).source==a.source,"removed source can be imported again");
    auto newFile=utf8(dir/"starter"/"测试项目.rmeproj");createStudioProject(newFile,utf8(obj));auto starter=readProject(newFile);
    check(fs::is_regular_file(fromUtf8(starter.scene)) && starter.character==utf8(obj) && fs::is_directory(dir/"starter"/"Scripts"),"Studio initializer creates scene, workspace and character configuration");
    rejects([&]{createStudioProject(newFile,utf8(obj));},"Studio initializer never replaces existing project");
    auto missing=p.import(utf8(obj));fs::rename(obj,dir/"temporarily-moved.obj");p.removeAsset(missing.record);fs::rename(dir/"temporarily-moved.obj",obj);
    check(p.assets().empty(),"broken source reference can still be removed");
    Material m;
    m.color = {.1f, .8f, .2f, 1};
    m.metallic = .5f;
    auto mat = p.path("Materials/测试.rmemat");
    saveMaterial(mat, m);
    auto loaded = readMaterial(mat);
    check(loaded.color == m.color && loaded.metallic == .5f,
          "material UTF-8 round trip");
    m.roughness = -1;
    rejects([&] { saveMaterial(mat, m); },
            "invalid material cannot overwrite good file");
    check(readMaterial(mat).roughness == .6f,
          "previous material preserved on invalid edit");
    std::ofstream(dir / "first.mtl")
        << "newmtl red\nKd 1 0 0\nPr .3\nnewmtl green\nKd 0 1 0\n";
    check(readMaterial(utf8(dir / "first.mtl")).color[0] == 1 &&
              readMaterial(utf8(dir / "first.mtl")).color[1] == 0,
          "MTL first material imported");
    Clip c;
    c.put({0, 2, {0, 0, 0}});
    c.put({2, 2, {0, 90, 0}});
    check(c.sample(1)[0].euler[1] == 45,
          "bone tracks interpolate local angles");
    c.put({2, 2, {0, 60, 0}});
    check(c.keys.size() == 2 && c.sample(1)[0].euler[1] == 30,
          "editing same bone/time replaces key");
    auto clip = p.path("Motions/测试.rmeanim");
    saveClip(clip, c);
    check(readClip(clip).sample(1)[0].euler[1] == 30,
          "edited motion persists and reloads");
    rejects([&] { c.put({9, 2, {0, 0, 0}}); }, "out of range key rejected");
    check(c.keys.size() == 2, "failed key edit leaves clip intact");
    c.erase(2, 2);
    check(c.keys.size() == 1, "key deletion edits track");
    std::ofstream(dir / "Plugins" / "test.cs") << "class Test {}";
    std::ofstream(dir / "Plugins" / "test.rmeplugin")
        << "name \"测试插件\"\nkind mono\nentry \"test.cs\"\n";
    check(p.plugins().size() == 3,
          "plugin manifest discovered alongside builtins");
    std::ofstream(dir / "Plugins" / "bad.rmeplugin")
        << "name bad\nkind mono\nentry ../../escape.cs\n";
    rejects([&] { p.plugins(); }, "plugin entry cannot escape project");
    check(!p.files().empty(), "project tree enumerates persisted files");
    std::cout << "Editor fixtures retained at " << utf8(dir) << '\n';
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
