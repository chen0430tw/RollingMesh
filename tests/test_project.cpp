#include "rme/editor/ProjectDocument.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
namespace fs = std::filesystem;
using namespace rme;
using namespace rme::editor;
void check(bool b, const char *s) {
  if (!b)
    throw std::runtime_error(s);
  std::cout << "PASS " << s << '\n';
}
template <class F> void rejects(F fn, const char *s) {
  bool b = false;
  try {
    fn();
  } catch (const std::exception &) {
    b = true;
  }
  check(b, s);
}
int main() {
  try {
    for (unsigned mode = 1; mode <= 6; ++mode) {
      auto state = rme::rs::State::preset(mode);
      state.validate();
      check(state.constants()[0] == mode,
            "six RS presets produce valid GPU state");
    }
    auto invalid = rme::rs::State{};
    invalid.mode = 7;
    rejects([&] { invalid.validate(); }, "unknown RS mode rejected");
    invalid = rme::rs::State{};
    invalid.palette[0] = 2;
    rejects([&] { invalid.validate(); },
            "palette color outside display range rejected");
    auto dir =
        fs::temp_directory_path() /
        ("rme_project_" +
         std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir / "Saved");
    Project workspace(utf8(dir / fromUtf8("中文工作区")));
    auto model = workspace.path("Assets/模型.obj"),
         scene = workspace.path("Scenes/背景.rmscene");
    std::ofstream(fromUtf8(model)) << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
    std::ofstream(fromUtf8(scene)) << "floor 0\nbox 0 -.1 0 4 .1 4 .2 .3 .4\n";
    ProjectDocument doc;
    doc.root = workspace.root();
    doc.scene = scene;
    Object o;
    o.id = 42;
    o.name = "模型";
    o.source = model;
    o.localBounds = {{0, 0, 0}, {1, 1, 0}};
    o.placement.position = {3, 0, 2};
    SceneItem import;
    import.type = SceneItemType::Model;
    import.asset = model;
    import.fit = 3;
    import.color = {.2f, .5f, .8f, 1};
    o.import = import;
    Material material;
    material.color = {.7f, .2f, .3f, 1};
    // RollingAnime 色指定 of this object alone: its own 影色, 明暗交界, 高光 and 線色.
    material.toon = true;
    material.shadow = {.5f, .45f, .7f};
    material.threshold = .12f;
    material.highlight = .4f;
    material.inked = true;
    material.ink = {.1f, .05f, .2f};
    material.validate();
    o.material = material;
    doc.objects.push_back(o);
    Object m = o;
    m.id = 71;
    m.kind = "mmd";
    m.source = workspace.path("Assets/model.pmx");
    m.import.reset();
    m.material.reset();
    doc.objects.push_back(m);
    doc.selection = {42};
    doc.clip.put({0, 0, {0, 0, 0}});
    doc.clip.put({1, 0, {0, 45, 0}});
    doc.motionTime = .5;
    doc.motionPlaying = false;
    doc.worldTime = 123.25;
    doc.timeScale = .5;
    doc.camera.yaw = .3f;
    doc.placementMode = true;
    doc.plane = 2;
    doc.snap = .5;
    doc.streaming.enabled = true;
    doc.streaming.loadRadius = 18;
    doc.particleRate = 1700;
    doc.particleOrigin = {1, 2, 3};
    doc.activeMotion = workspace.path("Motions/dance.vmd");
    auto file = utf8(dir / "Saved" / fromUtf8("我的项目.rmeproj"));
    doc.spectrum = rme::rs::State::preset(2);
    doc.spectrum.paletteMix = .7f;
    doc.lighting.lights.push_back(rs::Light{});doc.lighting.lights.back().intensity=25;
    doc.medium.enabled=true;doc.medium.target=42;doc.medium.ior=1.6f;doc.medium.coupling=2;
    saveProject(file, doc);
    auto loaded = readProject(file);
    check(loaded.lighting.lights.size()==2&&loaded.lighting.lights[1].intensity==25&&loaded.medium.enabled&&loaded.medium.target==42&&loaded.medium.ior==1.6f&&loaded.medium.coupling==2,"lighting and DPFMS optics round-trip");
    check(loaded.spectrum.enabled && loaded.spectrum.mode == 2 &&
              loaded.spectrum.paletteMix == .7f,
          "spectrum and palette survive project round-trip");
    auto legacy = dir / "Saved/Legacy.rmeproj";
    {
      std::ifstream in(fromUtf8(file));
      std::string payload((std::istreambuf_iterator<char>(in)), {});
      payload.replace(0, 13, "RME_PROJECT 1");
      size_t end=payload.size();for(size_t i=0;i<3+doc.lighting.lights.size();++i)end=payload.rfind('\n',end-2)+1;payload.erase(end);
      std::ofstream(legacy) << payload;
    }
    check(!readProject(utf8(legacy)).spectrum.enabled,
          "version-one projects retain original rendering");
    auto badRs = doc;
    badRs.spectrum.blend = std::nanf("");
    rejects([&] { saveProject(file, badRs); },
            "invalid spectrum state cannot overwrite project");
    check(loaded.objects.size() == 2 && loaded.objects[0].id == 42 &&
              loaded.selection == doc.selection,
          "project restores object IDs and selection");
    check(loaded.objects[0].source == model &&
              loaded.root == workspace.root() && loaded.scene == scene,
          "UTF-8 relative references resolve from project location");
    check(loaded.objects[0].import && loaded.objects[0].import->fit == 3 &&
              loaded.objects[0].material->color == material.color,
          "scene import settings and material overrides persist");
    check(*loaded.objects[0].material == material && loaded.objects[0].material->anime(),
          "per-object 色指定 persists");
    check(loaded.clip.keys.size() == 2 &&
              loaded.clip.sample(.5)[0].euler[1] == 22.5f &&
              loaded.motionTime == .5 && !loaded.motionPlaying,
          "unsaved animation keyframes and scrub state persist");
    check(loaded.worldTime == 123.25 && loaded.timeScale == .5 &&
              loaded.camera.yaw == .3f && loaded.snap == .5 &&
              loaded.plane == 2,
          "clock camera and placement settings persist");
    check(loaded.particleRate == 1700 && loaded.particleOrigin.y == 2 &&
              loaded.streaming.loadRadius == 18,
          "particle and streaming configuration persists");
    std::ifstream raw(fromUtf8(file));
    std::string data((std::istreambuf_iterator<char>(raw)), {});
    check(data.find("../") != std::string::npos &&
              data.find("中文工作区") != std::string::npos,
          "project stores portable relative references with Chinese text");
    auto playable=doc;playable.character=workspace.path("Assets/机器人.glb");playable.gameplayAssembly=workspace.path("Scripts/Gameplay.dll");playable.locomotionClips={2,0,1};
    auto playFile=utf8(dir/"Saved"/fromUtf8("游玩项目.rmeproj"));saveProject(playFile,playable);auto playLoaded=readProject(playFile);
    check(playLoaded.character==playable.character&&playLoaded.gameplayAssembly==playable.gameplayAssembly&&playLoaded.locomotionClips==playable.locomotionClips,"version-four gameplay references and clip mapping round-trip through UTF-8 relative paths");
    playable.locomotionClips[1]=-1;rejects([&]{saveProject(playFile,playable);},"invalid locomotion mapping preserves saved project");
    check(readProject(playFile).locomotionClips[1]==0,"rejected gameplay save leaves previous mapping intact");
    {
      // Background and floor (version 7): written only when they differ from the default.
      auto coloured=doc;coloured.scenery.background={1,.5f,0};coloured.scenery.floorColored=true;coloured.scenery.floorColor={.1f,.6f,.2f};
      coloured.scenery.backgroundImage=workspace.path("Assets/天空.png");coloured.scenery.floorImage=workspace.path("Assets/草地.png");
      auto colourFile=utf8(dir/"Saved"/fromUtf8("底色.rmeproj"));saveProject(colourFile,coloured);
      std::ifstream in(fromUtf8(colourFile));std::string head;std::getline(in,head);
      auto back=readProject(colourFile);
      check(head=="RME_PROJECT 7"&&back.scenery==coloured.scenery,"background and floor round-trip in version 7");
      std::ifstream raw(fromUtf8(colourFile));std::string all((std::istreambuf_iterator<char>(raw)),{});
      check(all.find("\"../")!=std::string::npos||all.find("Assets")!=std::string::npos,"scenery images are stored relative to the project");
      check(readProject(file).scenery==Scenery{},"older projects keep the default background and floor");
      coloured.scenery.floorColor={0,-1,0};rejects([&]{saveProject(colourFile,coloured);},"floor colour outside 0..1 rejected");
      coloured.scenery.floorColor={0,0,0};coloured.scenery.background={2,0,0};rejects([&]{saveProject(colourFile,coloured);},"background outside 0..1 rejected");
    }
    doc.clip.duration = -1;
    rejects([&] { saveProject(file, doc); },
            "invalid project cannot overwrite saved version");
    check(readProject(file).objects.size() == 2,
          "good project survives rejected save");
    PlacementScene placements;
    placements.restore(loaded.objects, loaded.selection);
    auto next = placements.add(o);
    check(next == 72, "new object IDs remain unique after restore");
    auto bad = loaded.objects;
    bad[1].id = 42;
    rejects([&] { placements.restore(bad); }, "duplicate restore IDs rejected");
    check(placements.objects().size() == 3,
          "failed restore preserves current scene");
    auto broken = utf8(dir / "Saved" / "broken.rmeproj");
    std::ofstream(fromUtf8(broken)) << "RME_PROJECT 88\n";
    rejects([&] { readProject(broken); },
            "unsupported project version rejected");
    check(projectFilename("C:/Foo/My Project.RMEPROJ") &&
              !projectFilename("test.rmscene"),
          "project file extension recognized case-insensitively");
    std::cout << "Project fixtures retained at " << utf8(dir) << '\n';
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
