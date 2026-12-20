#include "rme/editor/EditorProject.hpp"
#include "rme/io/AtomicFile.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
namespace rme::editor {
namespace fs = std::filesystem;
std::string utf8(const fs::path &p) {
  auto s = p.generic_u8string();
  return {reinterpret_cast<const char *>(s.data()), s.size()};
}
bool isImporterSource(const std::string &csFile) {
  auto path = fs::path(std::u8string(csFile.begin(), csFile.end()));
  std::error_code ec;
  if (!fs::is_regular_file(path, ec) || fs::file_size(path, ec) > (16u << 20))
    return false;
  std::ifstream f(path, std::ios::binary);
  std::string source((std::istreambuf_iterator<char>(f)), {});
  return source.find("class Importer") != std::string::npos && source.find("Extensions()") != std::string::npos &&
         source.find("Import(string") != std::string::npos;
}
namespace {
void require(bool v, const char *s) {
  if (!v)
    throw std::invalid_argument(s);
}
void write(const std::string &p, const std::string &s) {
  if (!writeTextAtomically(p, s))
    throw std::runtime_error("项目文件保存失败: " + p);
}
std::string ext(const fs::path &p) {
  auto s = utf8(p.extension());
  for (auto &c : s)
    c = char(std::tolower((unsigned char)c));
  return s;
}
std::string kind(const fs::path &p) {
  auto e = ext(p);
  if (e == ".obj" || e == ".dff" || e == ".ini" || e == ".pmx" || e == ".pmd" ||
      e == ".gltf" || e == ".glb" || e == ".vrm" || e == ".fbx")
    return "model";
  if (e == ".mtl" || e == ".rmemat")
    return "material";
  if (e == ".vmd" || e == ".vpd" || e == ".rmeanim")
    return "motion";
  if (e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".dds")
    return "texture";
  if(e==".rmeprefab")return "prefab";
  if(e==".wav"||e==".flac"||e==".mp3")return "audio";
  if (e == ".unity" || e == ".prefab")
    return "scene";
  // Files read by importer plugins (Minecraft structures and schematics).
  if (e == ".nbt" || e == ".schem" || e == ".odr" || e == ".mesh" || e == ".wft" || e == ".wdr" || e == ".wdd")
    return "data";
  if (e == ".rmeavg")
    return "story";
  if (e == ".cs" || e == ".rmeplugin")
    return "plugin";
  throw std::invalid_argument("不支持的资源格式: " + e);
}
std::ifstream input(const std::string &p) {
  std::ifstream f(fromUtf8(p));
  if (!f)
    throw std::runtime_error("无法读取文件: " + p);
  return f;
}
} // namespace
void Material::validate() const {
  for (float x : color)
    require(std::isfinite(x) && x >= 0 && x <= 1, "颜色必须为 0..1");
  require(std::isfinite(metallic) && metallic >= 0 && metallic <= 1,
          "金属度必须为 0..1");
  require(std::isfinite(roughness) && roughness >= .04f && roughness <= 1,
          "粗糙度必须为 0.04..1");
  for (float x : shadow)
    require(std::isfinite(x) && x >= 0 && x <= 1, "影色必须为 0..1");
  for (float x : ink)
    require(std::isfinite(x) && x >= 0 && x <= 1, "线色必须为 0..1");
  require(std::isfinite(threshold) && threshold >= -1 && threshold <= 1,
          "明暗交界必须为 -1..1");
  require(std::isfinite(highlight) && highlight >= 0 && highlight <= 1,
          "高光必须为 0..1");
}
Material readMaterial(const std::string &p) {
  auto f = input(p);
  Material m;
  std::string line;
  bool recognized = false, first = false;
  while (std::getline(f, line)) {
    std::istringstream s(line);
    std::string k;
    s >> k;
    if (k.empty() || k[0] == '#')
      continue;
    if (k == "newmtl") {
      if (first)
        break;
      first = true;
      continue;
    }
    if (k == "Kd" || k == "color") {
      require(bool(s >> m.color[0] >> m.color[1] >> m.color[2]),
              "无效材质颜色");
      recognized = true;
    } else if (k == "Pm" || k == "metallic") {
      require(bool(s >> m.metallic), "无效金属度");
      recognized = true;
    } else if (k == "Pr" || k == "roughness") {
      require(bool(s >> m.roughness), "无效粗糙度");
      recognized = true;
    } else if (k == "shade") { // RollingAnime 色指定 of this material
      require(bool(s >> m.shadow[0] >> m.shadow[1] >> m.shadow[2] >> m.threshold >> m.highlight),
              "无效影色");
      m.toon = true;
      recognized = true;
    } else if (k == "ink") {
      require(bool(s >> m.ink[0] >> m.ink[1] >> m.ink[2]), "无效线色");
      m.inked = true;
      recognized = true;
    } else if (k == "map_Kd" || k == "texture") {
      std::string t;
      s >> std::quoted(t);
      if (!t.empty())
        m.texture = utf8(fs::absolute(fromUtf8(p).parent_path() / fromUtf8(t))
                             .lexically_normal());
      recognized = true;
    }
  }
  require(recognized, "文件没有可识别的材质参数");
  m.validate();
  return m;
}
void saveMaterial(const std::string &p, const Material &m) {
  m.validate();
  std::ostringstream s;
  s << "# RME material 1\ncolor " << m.color[0] << ' ' << m.color[1] << ' '
    << m.color[2] << "\nmetallic " << m.metallic << "\nroughness "
    << m.roughness << "\ntexture " << std::quoted(m.texture) << '\n';
  if (m.toon)
    s << "shade " << m.shadow[0] << ' ' << m.shadow[1] << ' ' << m.shadow[2] << ' ' << m.threshold << ' '
      << m.highlight << '\n';
  if (m.inked)
    s << "ink " << m.ink[0] << ' ' << m.ink[1] << ' ' << m.ink[2] << '\n';
  write(p, s.str());
}
void Clip::validate() const {
  require(std::isfinite(duration) && duration > .001 && duration <= 3600,
          "动作时长必须为 0.001..3600 秒");
  require(keys.size() <= 10000, "动作最多 10000 个关键帧");
  for (auto &k : keys) {
    require(std::isfinite(k.time) && k.time >= 0 && k.time <= duration,
            "关键帧时间超出动作范围");
    require(k.bone < 65536, "无效骨骼编号");
    for (float v : k.euler)
      require(std::isfinite(v) && std::abs(v) <= 3600, "无效旋转角度");
  }
}
void Clip::put(Key k) {
  auto copy = *this;
  copy.keys.push_back(k);
  copy.validate();
  erase(k.time, k.bone);
  keys.push_back(k);
  std::sort(keys.begin(), keys.end(), [](auto &a, auto &b) {
    return a.time == b.time ? a.bone < b.bone : a.time < b.time;
  });
}
void Clip::erase(double time, unsigned bone) {
  std::erase_if(keys, [&](auto &k) {
    return k.bone == bone && std::abs(k.time - time) < .00001;
  });
}
std::vector<Key> Clip::sample(double time) const {
  validate();
  require(std::isfinite(time), "无效动作时间");
  std::map<unsigned, std::vector<Key>> tracks;
  for (auto &k : keys)
    tracks[k.bone].push_back(k);
  std::vector<Key> out;
  for (auto &[bone, t] : tracks) {
    std::sort(t.begin(), t.end(),
              [](auto &a, auto &b) { return a.time < b.time; });
    auto hi =
        std::upper_bound(t.begin(), t.end(), time,
                         [](double v, const Key &k) { return v < k.time; });
    Key k = hi == t.begin() ? t.front() : *(hi - 1);
    if (hi != t.end() && hi != t.begin()) {
      auto a = *(hi - 1);
      double u = (time - a.time) / (hi->time - a.time);
      for (int i = 0; i < 3; ++i)
        k.euler[i] = float(a.euler[i] + (hi->euler[i] - a.euler[i]) * u);
    }
    k.time = time;
    out.push_back(k);
  }
  return out;
}
Clip readClip(const std::string &p) {
  auto f = input(p);
  Clip c;
  std::string version;
  unsigned v = 0;
  require(bool(f >> version >> v) && version == "RME_ANIMATION" && v == 1,
          "无效 RME 动作文件");
  require(bool(f >> c.duration), "动作缺少时长");
  Key k;
  while (f >> k.time) {
    require(bool(f >> k.bone >> k.euler[0] >> k.euler[1] >> k.euler[2]),
            "损坏的动作关键帧");
    c.put(k);
  }
  require(f.eof(), "损坏的动作文件");
  c.validate();
  return c;
}
void saveClip(const std::string &p, const Clip &c) {
  c.validate();
  std::ostringstream s;
  s << std::setprecision(12) << "RME_ANIMATION 1\n" << c.duration << '\n';
  for (auto &k : c.keys)
    s << k.time << ' ' << k.bone << ' ' << k.euler[0] << ' ' << k.euler[1]
      << ' ' << k.euler[2] << '\n';
  write(p, s.str());
}
Project::Project(const std::string &p)
    : root_(fs::weakly_canonical(fs::absolute(fromUtf8(p)))) {
  for (auto name : {"Assets", "Materials", "Motions", "Plugins", "Scenes", "Prefabs"})
    fs::create_directories(root_ / name);
}
std::string Project::root() const { return utf8(root_); }
std::string Project::path(const std::string &relative) const {
  auto p = fs::weakly_canonical(root_ / fromUtf8(relative));
  auto rel = p.lexically_relative(root_);
  require(!rel.empty() && *rel.begin() != fs::path(".."), "项目路径越界");
  return utf8(p);
}
Asset Project::import(const std::string &source) {
  auto p = fs::weakly_canonical(fs::absolute(fromUtf8(source)));
  require(fs::is_regular_file(p), "资源不存在");
  Asset a{utf8(p.filename()), utf8(p), kind(p), {}};
  for (auto &old : assets())
    if (old.source == a.source)
      return old;
  unsigned id = 1;
  fs::path record;
  do {
    record = root_ / "Assets" / ("asset_" + std::to_string(id++) + ".rmeasset");
  } while (fs::exists(record));
  a.record = utf8(record);
  std::ostringstream s;
  s << "RME_ASSET 1\n"
    << std::quoted(a.kind) << ' ' << std::quoted(a.name) << ' '
    << std::quoted(a.source) << '\n';
  write(a.record, s.str());
  return a;
}
Asset Project::removeAsset(const std::string &record) {
  auto requested = fs::absolute(fromUtf8(record)).lexically_normal();
  auto catalog = fs::weakly_canonical(root_ / "Assets");
  require(catalog == root_ / "Assets", "资源登记目录不能重定向到其他位置");
  require(requested.parent_path() == catalog && ext(requested) == ".rmeasset",
          "只能删除本项目 Assets 目录中的资源登记");
  require(!fs::is_symlink(fs::symlink_status(requested)), "不能删除符号链接资源登记");
  for (const auto &asset : assets()) if (fromUtf8(asset.record) == requested) {
    require(fs::remove(requested), "资源登记不存在或已被删除");
    return asset;
  }
  throw std::invalid_argument("资源列表已变，请刷新后重试");
}
std::vector<Asset> Project::assets() const {
  std::vector<Asset> out;
  for (auto &e : fs::directory_iterator(root_ / "Assets")) {
    if (ext(e.path()) != ".rmeasset" || !e.is_regular_file())
      continue;
    auto f = input(utf8(e.path()));
    Asset a;
    std::string magic;
    unsigned v = 0;
    require(bool(f >> magic >> v) && magic == "RME_ASSET" && v == 1,
            "无效资源登记文件");
    require(bool(f >> std::quoted(a.kind) >> std::quoted(a.name) >>
                 std::quoted(a.source)),
            "资源登记文件损坏");
    a.record = utf8(e.path());
    out.push_back(a);
  }
  std::sort(out.begin(), out.end(),
            [](auto &a, auto &b) { return a.record < b.record; });
  return out;
}
std::vector<File> Project::files() const {
  std::vector<File> out;
  for (auto i = fs::recursive_directory_iterator(
           root_, fs::directory_options::skip_permission_denied);
       i != fs::recursive_directory_iterator(); ++i) {
    if (i->is_symlink()) {
      i.disable_recursion_pending();
      continue;
    }
    require(out.size() < 10000, "项目文件过多，请使用独立项目目录");
    out.push_back(
        {utf8(i->path().lexically_relative(root_)), i->is_directory()});
  }
  std::sort(out.begin(), out.end(),
            [](auto &a, auto &b) { return a.relative < b.relative; });
  return out;
}
std::vector<Plugin> Project::plugins() const {
  std::vector<Plugin> out{{"GPU Sparks", "particles", ""},
                          {"Mono 脚本编辑器", "editor", ""}};
  for (auto &p : readPlugins(utf8(root_ / "Plugins"), false))
    out.push_back(p);
  return out;
}
std::vector<Plugin> readPlugins(const std::string &folder, bool global) {
  std::vector<Plugin> out;
  auto base = fs::weakly_canonical(fromUtf8(folder));
  std::error_code missing;
  if (!fs::is_directory(base, missing))
    return out;
  for (auto &e : fs::directory_iterator(base)) {
    if (ext(e.path()) != ".rmeplugin")
      continue;
    auto f = input(utf8(e.path()));
    Plugin p;
    std::string key;
    while (f >> key) {
      if (key == "name")
        f >> std::quoted(p.name);
      else if (key == "kind")
        f >> p.kind;
      else if (key == "entry")
        f >> std::quoted(p.entry);
      else {
        std::string ignored;
        std::getline(f, ignored);
      }
    }
    require(!p.name.empty() && (p.kind == "mono" || p.kind == "importer") && !p.entry.empty(),
            "插件需要 name / kind（mono 或 importer）/ entry");
    auto target =
        fs::weakly_canonical(e.path().parent_path() / fromUtf8(p.entry));
    auto rel = target.lexically_relative(base);
    require(!rel.empty() && *rel.begin() != fs::path(".."),
            "插件入口必须在插件文件夹内");
    require((ext(target) == ".cs" || ext(target) == ".dll") &&
                fs::is_regular_file(target),
            "插件入口须为存在的 .cs/.dll");
    p.entry = utf8(target);
    p.manifest = utf8(e.path());
    p.global = global;
    // Installed from a bare .cs before importers were recognised: list it as what it is.
    if (p.kind == "mono" && ext(target) == ".cs" && isImporterSource(p.entry))
      p.kind = "importer";
    out.push_back(p);
  }
  return out;
}
} // namespace rme::editor
