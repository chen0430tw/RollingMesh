#include "rme/editor/ProjectDocument.hpp"
#include "rme/avg/Menu.hpp"
#include "rme/io/AtomicFile.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>
namespace rme::editor {
namespace fs = std::filesystem;
namespace {
void require(bool b, const char *s) {
  if (!b)
    throw std::invalid_argument(s);
}
std::string relative(const std::string &s, const fs::path &base) {
  if (s.empty())
    return s;
  auto p = fs::weakly_canonical(fs::absolute(fromUtf8(s)));
  auto r = p.lexically_relative(base);
  return utf8(r.empty() ? p : r);
}
std::string resolved(const std::string &s, const fs::path &base) {
  return s.empty() ? s : utf8(fs::weakly_canonical(base / fromUtf8(s)));
}
void paths(Object &o, const fs::path &base, bool writing) {
  auto map = [&](std::string &s) {
    s = writing ? relative(s, base) : resolved(s, base);
  };
  map(o.source);
  map(o.motion);
  if (o.material)
    map(o.material->texture);
  if (o.import) {
    map(o.import->asset);
    map(o.import->texture);
  }
}
} // namespace
bool projectFilename(const std::string &name) {
  auto ext = utf8(fromUtf8(name).extension());
  for (char &c : ext)
    c = char(std::tolower((unsigned char)c));
  // .raeproj is RollingAnime's name for the same project format.
  return ext == ".rmeproj" || ext == ".raeproj";
}
void ProjectAudio::validate() const {
  for (float v : {bgmVolume, ambientVolume, effectsVolume})
    require(std::isfinite(v) && v >= 0 && v <= 1, "音量须在 0..1 之间");
  for (auto *p : {&bgm, &ambient, &jump, &footstep, &menu})
    require(p->size() <= 32767, "音频路径过长");
}
void ProjectDocument::validate() const {
  streaming.validate();
  require(character.size() <= 32767 && gameplayAssembly.size() <= 32767, "游玩资源路径过长");
  for(auto index:locomotionClips)require(index>=0 && index<=4095, "无效移动动作片段编号");
  spectrum.validate();
  lighting.validate();
  medium.validate();
  scenery.validate();
  stack.validate();
  audio.validate();
  require(particleRate <= 20000, "无效粒子发射率");
  for (float v : {particleOrigin.x, particleOrigin.y, particleOrigin.z})
    require(std::isfinite(v) && std::abs(v) < 10000, "无效粒子位置");
  require(!root.empty() && !scene.empty(), "项目缺少工作区或场景引用");
  require(objects.size() <= 10000, "项目最多 10000 个对象");
  std::set<uint64_t> ids;
  unsigned mmd = 0, emitters = 0;
  for (auto &o : objects) {
    validateObject(o);
    require(o.id > 0 && o.id < 1000000000 && ids.insert(o.id).second,
            "项目对象编号无效或重复");
    mmd += o.kind == "mmd";
    emitters += o.kind == "particles";
  }
  require(mmd <= 1 && emitters <= 1,
          "当前项目最多一个动态 MMD 和一个 Sparks 发射器");
  std::set<uint64_t> selected;
  for (auto id : selection)
    require(ids.contains(id) && selected.insert(id).second,
            "项目选择引用无效或重复");
  if (medium.enabled)
    require(std::any_of(objects.begin(), objects.end(),
                        [&](const auto &o) {
                          return o.id == medium.target &&
                                 (o.kind == "model" || o.kind == "mmd");
                        }),
            "介质目标须为现有模型或 MMD");
  clip.validate();
  require(mmd || clip.keys.empty(), "动作轨道没有 MMD 目标");
  require(std::isfinite(motionTime) && motionTime >= 0 && motionTime <= 3600,
          "无效动作时间");
  require(std::isfinite(worldTime) && worldTime >= 0 && worldTime <= 1e12 &&
              std::isfinite(timeScale) && timeScale >= 0 && timeScale <= 8,
          "无效世界时间");
  for (float x : {camera.target.x, camera.target.y, camera.target.z, camera.yaw,
                  camera.pitch, camera.distance, camera.fov, plane, snap})
    require(std::isfinite(x), "项目视角或摆放参数不是有效数值");
  require(std::abs(camera.target.x) <= 10000 &&
              std::abs(camera.target.y) <= 10000 &&
              std::abs(camera.target.z) <= 10000 &&
              std::abs(camera.pitch) <= 1.553344f && camera.distance >= .15f &&
              camera.distance <= 1000 && camera.fov >= .0872664f &&
              camera.fov <= 2.094396f,
          "项目相机参数超出范围");
  require(std::abs(plane) <= 100000 && snap >= 0 && snap <= 10000,
          "无效摆放平面或网格间隔");
  for (float x : particlePhysics)
    require(std::isfinite(x), "无效粒子参数");
  require(particleCapacity >= 256 && particleCapacity <= 262144 &&
              (particleCapacity & (particleCapacity - 1)) == 0,
          "无效粒子容量");
  require(std::abs(particlePhysics[0]) < 10000 && particlePhysics[1] >= -100 &&
              particlePhysics[1] <= 100 && particlePhysics[2] >= 0 &&
              particlePhysics[2] <= 20 && particlePhysics[3] >= 0 &&
              particlePhysics[3] <= 1 && particlePhysics[4] >= 0 &&
              particlePhysics[4] <= 1 &&
              (particlePhysics[5] == 0 || particlePhysics[5] == 1),
          "粒子参数超出范围");
}
void saveProject(const std::string &path, const ProjectDocument &doc) {
  require(projectFilename(path), "项目副档名须为 .rmeproj 或 .raeproj");
  doc.validate();
  auto base = fs::weakly_canonical(fs::absolute(fromUtf8(path))).parent_path();
  std::ostringstream f;
  const bool backdrop=!(doc.scenery==Scenery{});
  const bool stacked=backdrop||!(doc.stack==stack::Options{})||!(doc.audio==ProjectAudio{});
  const bool story=stacked||!doc.avgScript.empty()||!doc.menuDesign.empty();
  const bool gameplay=story||!doc.character.empty()||!doc.gameplayAssembly.empty()||doc.locomotionClips!=std::array<int,3>{0,1,2};
  f << std::setprecision(17) << (backdrop?"RME_PROJECT 7\n":stacked?"RME_PROJECT 6\n":story?"RME_PROJECT 5\n":gameplay?"RME_PROJECT 4\n":"RME_PROJECT 3\n")
    << std::quoted(relative(doc.root, base)) << ' '
    << std::quoted(relative(doc.scene, base)) << ' '
    << std::quoted(relative(doc.activeMotion, base)) << ' '
    << std::quoted(relative(doc.activePose, base)) << ' '
    << doc.sceneModelsIncluded << '\n';
  auto &c = doc.camera;
  f << c.target.x << ' ' << c.target.y << ' ' << c.target.z << ' ' << c.yaw
    << ' ' << c.pitch << ' ' << c.distance << ' ' << c.fov << '\n'
    << doc.worldTime << ' ' << doc.timeScale << ' ' << doc.motionTime << ' '
    << doc.motionPlaying << ' ' << doc.placementMode << ' ' << doc.plane << ' '
    << doc.snap << '\n'
    << doc.particleCapacity << ' ' << doc.particleSeed;
  for (auto x : doc.particlePhysics)
    f << ' ' << x;
  f << ' ' << doc.particleRate << ' ' << doc.particleOrigin.x << ' '
    << doc.particleOrigin.y << ' ' << doc.particleOrigin.z << ' '
    << doc.particleSmoke << ' ' << doc.particleMeshCollision << '\n';
  auto &options = doc.streaming;
  f << options.enabled << ' ' << options.loadRadius << ' '
    << options.unloadRadius << ' ' << options.updateInterval << ' '
    << options.lookahead << ' ' << options.gpuBudget << ' '
    << options.readyBudget << ' ' << options.uploadBudget << ' '
    << options.uploadsPerFrame << ' ' << options.readyLimit << '\n'
    << doc.objects.size() << '\n';
  for (auto object : doc.objects) {
    paths(object, base, true);
    f << object.id << '\n';
    writeObject(f, object);
  }
  f << doc.selection.size();
  for (auto id : doc.selection)
    f << ' ' << id;
  f << '\n' << doc.clip.duration << ' ' << doc.clip.keys.size() << '\n';
  for (auto &k : doc.clip.keys)
    f << k.time << ' ' << k.bone << ' ' << k.euler[0] << ' ' << k.euler[1]
      << ' ' << k.euler[2] << '\n';
  const auto &rs = doc.spectrum;
  f << rs.enabled << ' ' << rs.mode << ' ' << rs.blend << ' ' << rs.exposure
    << ' ' << rs.saturation << ' ' << rs.contrast << ' ' << rs.levels << ' '
    << rs.edge << ' ' << rs.paletteMix;
  for (float color : rs.palette)
    f << ' ' << color;
  f << '\n';
  f << doc.lighting.ambient << ' ' << doc.lighting.lights.size() << '\n';
  for (auto &l : doc.lighting.lights) {
    f << l.enabled << ' ' << l.directional << ' ' << l.position.x << ' '
      << l.position.y << ' ' << l.position.z << ' ' << l.direction.x << ' '
      << l.direction.y << ' ' << l.direction.z;
    for (float channel : l.color)
      f << ' ' << channel;
    f << ' ' << l.intensity << ' ' << l.range << '\n';
  }
  auto &m = doc.medium;
  f << m.enabled << ' ' << m.target << ' ' << m.density << ' ' << m.ior << ' '
    << m.scattering << ' ' << m.anisotropy << ' ' << m.kernel << ' '
    << m.coupling << ' ' << m.roughness;
  for (float x : m.absorption)
    f << ' ' << x;
  f << ' ' << m.steps << '\n';
  if(gameplay){f << std::quoted(relative(doc.character,base)) << ' ' << std::quoted(relative(doc.gameplayAssembly,base));for(auto clip:doc.locomotionClips)f << ' ' << clip;f << '\n';}
  if(story){
    auto menus=doc.menuDesign.empty()?std::string{}:avg::MenuDesign::parse(doc.menuDesign,"").save(path);
    f << std::quoted(relative(doc.avgScript,base)) << ' ' << doc.avgEnabled << ' ' << std::quoted(menus) << '\n';
  }
  if(stacked){auto&s=doc.stack;f << "stack " << s.enabled << ' ' << s.voxel << ' ' << s.maxSize << ' ' << s.shade << ' ' << s.pitchDegrees << ' ' << s.sideScroll << '\n';
    auto&a=doc.audio;f << "audio " << std::quoted(relative(a.bgm,base)) << ' ' << a.bgmVolume << ' ' << a.bgmLoop << ' ' << std::quoted(relative(a.ambient,base)) << ' ' << a.ambientVolume
      << ' ' << std::quoted(relative(a.jump,base)) << ' ' << std::quoted(relative(a.footstep,base)) << ' ' << std::quoted(relative(a.menu,base)) << ' ' << a.effectsVolume << '\n';}
  if(backdrop){auto&s=doc.scenery;
    f << "background " << s.background[0] << ' ' << s.background[1] << ' ' << s.background[2] << ' ' << std::quoted(relative(s.backgroundImage,base)) << '\n'
      << "floor " << s.floorColored << ' ' << s.floorColor[0] << ' ' << s.floorColor[1] << ' ' << s.floorColor[2] << ' ' << std::quoted(relative(s.floorImage,base)) << '\n';}
  auto payload = f.str();
  require(payload.size() <= 16 * 1024 * 1024, "项目描述文件过大");
  if (!writeTextAtomically(path, payload))
    throw std::runtime_error("项目保存失败: " + path);
}
void Scenery::validate() const {
  for (auto *colour : {&background, &floorColor})
    for (float c : *colour)
      require(std::isfinite(c) && c >= 0 && c <= 1, "背景和地板颜色须为 0–1");
  require(backgroundImage.size() <= 32767 && floorImage.size() <= 32767, "背景或地板图片路径过长");
}
ProjectDocument readProject(const std::string &path) {
  require(projectFilename(path), "请选择 .rmeproj 或 .raeproj 项目文件");
  std::ifstream f(fromUtf8(path), std::ios::binary);
  require(bool(f), "无法读取项目文件");
  f.seekg(0, std::ios::end);
  require(f.tellg() <= 16 * 1024 * 1024, "项目描述文件过大");
  f.seekg(0);
  std::string magic;
  unsigned version = 0;
  require(bool(f >> magic >> version) && magic == "RME_PROJECT" &&
              (version >= 1 && version <= 7),
          "项目格式或版本无效");
  ProjectDocument d;
  auto &c = d.camera;
  require(bool(f >> std::quoted(d.root) >> std::quoted(d.scene) >>
               std::quoted(d.activeMotion) >> std::quoted(d.activePose) >>
               d.sceneModelsIncluded >> c.target.x >> c.target.y >>
               c.target.z >> c.yaw >> c.pitch >> c.distance >> c.fov >>
               d.worldTime >> d.timeScale >> d.motionTime >> d.motionPlaying >>
               d.placementMode >> d.plane >> d.snap >> d.particleCapacity >>
               d.particleSeed),
          "项目头部损坏");
  for (auto &x : d.particlePhysics)
    require(bool(f >> x), "粒子参数损坏");
  auto &options = d.streaming;
  require(
      bool(f >> d.particleRate >> d.particleOrigin.x >> d.particleOrigin.y >>
           d.particleOrigin.z >> d.particleSmoke >> d.particleMeshCollision >>
           options.enabled >> options.loadRadius >> options.unloadRadius >>
           options.updateInterval >> options.lookahead >> options.gpuBudget >>
           options.readyBudget >> options.uploadBudget >>
           options.uploadsPerFrame >> options.readyLimit),
      "项目流送或粒子设置损坏");
  size_t n = 0;
  require(bool(f >> n) && n <= 10000, "无效项目对象数");
  for (size_t i = 0; i < n; ++i) {
    uint64_t id = 0;
    require(bool(f >> id), "对象缺少编号");
    auto o = readObject(f, 2);
    o.id = id;
    d.objects.push_back(std::move(o));
  }
  require(bool(f >> n) && n <= d.objects.size(), "无效项目选择");
  for (size_t i = 0; i < n; ++i) {
    uint64_t id;
    require(bool(f >> id), "项目选择损坏");
    d.selection.push_back(id);
  }
  require(bool(f >> d.clip.duration >> n) && n <= 10000, "动作轨道损坏");
  for (size_t i = 0; i < n; ++i) {
    Key k;
    require(
        bool(f >> k.time >> k.bone >> k.euler[0] >> k.euler[1] >> k.euler[2]),
        "动作关键帧损坏");
    d.clip.put(k);
  }
  if (version >= 2) {
    auto &rs = d.spectrum;
    require(bool(f >> rs.enabled >> rs.mode >> rs.blend >> rs.exposure >>
                 rs.saturation >> rs.contrast >> rs.levels >> rs.edge >>
                 rs.paletteMix),
            "渲染光谱参数损坏");
    for (float &color : rs.palette)
      require(bool(f >> color), "调色盘数据损坏");
  }
  if (version >= 3) {
    size_t count = 0;
    require(bool(f >> d.lighting.ambient >> count) && count <= 8,
            "灯光数据损坏");
    d.lighting.lights.clear();
    for (size_t i = 0; i < count; ++i) {
      rs::Light l;
      require(bool(f >> l.enabled >> l.directional >> l.position.x >>
                   l.position.y >> l.position.z >> l.direction.x >>
                   l.direction.y >> l.direction.z),
              "灯光位置损坏");
      for (float &x : l.color)
        require(bool(f >> x), "灯光颜色损坏");
      require(bool(f >> l.intensity >> l.range), "灯光强度损坏");
      d.lighting.lights.push_back(l);
    }
    auto &m = d.medium;
    require(bool(f >> m.enabled >> m.target >> m.density >> m.ior >>
                 m.scattering >> m.anisotropy >> m.kernel >> m.coupling >>
                 m.roughness),
            "介质配置损坏");
    for (float &x : m.absorption)
      require(bool(f >> x), "介质吸收损坏");
    require(bool(f >> m.steps), "介质步数损坏");
  }
  if(version>=4){require(bool(f >> std::quoted(d.character) >> std::quoted(d.gameplayAssembly)), "游玩资源配置损坏");for(auto&clip:d.locomotionClips)require(bool(f>>clip), "移动动作片段损坏");}
  if(version>=5)require(bool(f >> std::quoted(d.avgScript) >> d.avgEnabled >> std::quoted(d.menuDesign)), "AVG 剧本配置损坏");
  if(!d.menuDesign.empty())d.menuDesign=avg::MenuDesign::parse(d.menuDesign,path).save("");
  if(version>=6){std::string tag;auto&s=d.stack;require(bool(f >> tag >> s.enabled >> s.voxel >> s.maxSize >> s.shade >> s.pitchDegrees >> s.sideScroll) && tag=="stack", "2.5D 配置损坏");s.validate();
    auto&a=d.audio;require(bool(f >> tag >> std::quoted(a.bgm) >> a.bgmVolume >> a.bgmLoop >> std::quoted(a.ambient) >> a.ambientVolume >> std::quoted(a.jump) >> std::quoted(a.footstep) >> std::quoted(a.menu) >> a.effectsVolume) && tag=="audio", "音乐与音效配置损坏");a.validate();}
  if(version>=7){std::string tag,floor;auto&s=d.scenery;
    require(bool(f >> tag >> s.background[0] >> s.background[1] >> s.background[2] >> std::quoted(s.backgroundImage)) && tag=="background", "场景底色损坏");
    require(bool(f >> floor >> s.floorColored >> s.floorColor[0] >> s.floorColor[1] >> s.floorColor[2] >> std::quoted(s.floorImage)) && floor=="floor", "地板设置损坏");}
  f >> std::ws;
  require(f.eof(), "项目文件有多余数据");
  auto base = fs::weakly_canonical(fs::absolute(fromUtf8(path))).parent_path();
  d.root = resolved(d.root, base);
  d.scene = resolved(d.scene, base);
  d.activeMotion = resolved(d.activeMotion, base);
  d.activePose = resolved(d.activePose, base);
  for(auto*p:{&d.audio.bgm,&d.audio.ambient,&d.audio.jump,&d.audio.footstep,&d.audio.menu,&d.scenery.backgroundImage,&d.scenery.floorImage})*p=resolved(*p,base);
  d.character=resolved(d.character,base);d.gameplayAssembly=resolved(d.gameplayAssembly,base);d.avgScript=resolved(d.avgScript,base);
  for (auto &o : d.objects)
    paths(o, base, false);
  d.validate();
  return d;
}
} // namespace rme::editor
