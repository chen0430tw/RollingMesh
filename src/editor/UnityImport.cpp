#include "rme/editor/UnityImport.hpp"
#include "rme/asset/FbxImport.hpp"
#include "rme/editor/Primitives.hpp"
#include "rme/geometry/ObjLoader.hpp"
#include "rme/io/AtomicFile.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
namespace rme::editor {
namespace {
namespace fs = std::filesystem;
fs::path path8(const std::string &s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string u8(const fs::path &p) {
  auto s = p.u8string();
  return std::string(s.begin(), s.end());
}
std::string lower(std::string s) {
  for (char &c : s)
    c = char(std::tolower((unsigned char)c));
  return s;
}
std::string readFile(const fs::path &p) {
  std::ifstream in(p, std::ios::binary);
  return {(std::istreambuf_iterator<char>(in)), {}};
}
// ---- 4x4 matrices, column-major ----
using M4 = std::array<float, 16>;
M4 identity() { return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; }
M4 mul(const M4 &a, const M4 &b) {
  M4 r{};
  for (int c = 0; c < 4; ++c)
    for (int i = 0; i < 4; ++i)
      for (int k = 0; k < 4; ++k)
        r[c * 4 + i] += a[k * 4 + i] * b[c * 4 + k];
  return r;
}
struct Trs {
  Vec3 position{};
  std::array<float, 4> rotation{0, 0, 0, 1};
  Vec3 scale{1, 1, 1};
  M4 matrix() const {
    auto [x, y, z, w] = rotation;
    float n = std::sqrt(x * x + y * y + z * z + w * w);
    if (n > 1e-8f)
      x /= n, y /= n, z /= n, w /= n;
    M4 m{1 - 2 * (y * y + z * z), 2 * (x * y + z * w),     2 * (x * z - y * w),     0,
         2 * (x * y - z * w),     1 - 2 * (x * x + z * z), 2 * (y * z + x * w),     0,
         2 * (x * z + y * w),     2 * (y * z - x * w),     1 - 2 * (x * x + y * y), 0,
         position.x,              position.y,              position.z,              1};
    for (int i = 0; i < 3; ++i)
      m[i] *= scale.x, m[4 + i] *= scale.y, m[8 + i] *= scale.z;
    return m;
  }
};
// ---- Unity YAML: one document per object ----
struct Ref {
  long long fileID = 0;
  std::string guid;
};
struct Document {
  int type = 0;
  long long id = 0;
  bool stripped = false;
  std::vector<std::string> lines; // flow maps joined onto one line
  std::string value(const std::string &key) const {
    for (auto &l : lines) {
      auto at = l.find_first_not_of(' ');
      if (at == std::string::npos || l.compare(at, key.size() + 1, key + ":") != 0)
        continue;
      auto rest = l.substr(at + key.size() + 1);
      auto first = rest.find_first_not_of(' ');
      return first == std::string::npos ? std::string{} : rest.substr(first);
    }
    return {};
  }
};
std::string field(const std::string &flow, const std::string &key) {
  std::smatch m;
  std::regex r("(?:^|[{,\\s])" + key + ":\\s*([^,}]*)");
  if (std::regex_search(flow, m, r))
    return std::regex_replace(m[1].str(), std::regex("^\\s+|\\s+$"), "");
  return {};
}
float number(const std::string &s, float fallback = 0) {
  try {
    size_t used = 0;
    float v = std::stof(s, &used);
    return std::isfinite(v) ? v : fallback;
  } catch (...) {
    return fallback;
  }
}
Ref unityRef(const std::string &flow) {
  Ref r;
  try {
    r.fileID = std::stoll(field(flow, "fileID"));
  } catch (...) {
  }
  r.guid = field(flow, "guid");
  return r;
}
Vec3 vec3(const std::string &flow, Vec3 fallback) {
  if (flow.empty())
    return fallback;
  return {number(field(flow, "x"), fallback.x), number(field(flow, "y"), fallback.y), number(field(flow, "z"), fallback.z)};
}
std::array<float, 4> quat(const std::string &flow) {
  if (flow.empty())
    return {0, 0, 0, 1};
  return {number(field(flow, "x")), number(field(flow, "y")), number(field(flow, "z")), number(field(flow, "w"), 1)};
}
std::vector<Document> parseYaml(const std::string &text, const std::string &name) {
  if (text.rfind("%YAML", 0) != 0)
    throw std::runtime_error(name + " 不是文本格式。请在 Unity 的 Project Settings > Editor 把 Asset Serialization 设为 Force Text 后重新保存");
  std::vector<Document> docs;
  std::istringstream in(text);
  std::string line, pending;
  static const std::regex header("^--- !u!(\\d+) &(-?\\d+)( stripped)?");
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    std::smatch m;
    if (std::regex_search(line, m, header)) {
      docs.push_back({std::stoi(m[1]), std::stoll(m[2]), m[3].matched});
      pending.clear();
      continue;
    }
    if (docs.empty())
      continue;
    // Flow maps that wrap across lines are joined, so each field stays on one line.
    if (!pending.empty()) {
      pending += ' ' + line.substr(std::min(line.size(), line.find_first_not_of(' ')));
      if (std::count(pending.begin(), pending.end(), '{') <= std::count(pending.begin(), pending.end(), '}')) {
        docs.back().lines.push_back(pending);
        pending.clear();
      }
      continue;
    }
    if (std::count(line.begin(), line.end(), '{') > std::count(line.begin(), line.end(), '}'))
      pending = line;
    else
      docs.back().lines.push_back(line);
  }
  return docs;
}
// Items of a YAML block list "key:" followed by "- ..." lines.
std::vector<std::string> list(const Document &d, const std::string &key) {
  std::vector<std::string> out;
  bool inside = false;
  size_t indent = 0;
  for (auto &l : d.lines) {
    auto at = l.find_first_not_of(' ');
    if (at == std::string::npos)
      continue;
    if (!inside) {
      if (l.compare(at, key.size() + 1, key + ":") == 0)
        inside = true, indent = at;
      continue;
    }
    if (at < indent || (at == indent && l[at] != '-'))
      break;
    if (l[at] == '-')
      out.push_back(l.substr(at + 1));
    else if (!out.empty())
      out.back() += '\n' + l;
  }
  return out;
}

struct Project {
  fs::path root;
  std::map<std::string, fs::path> guids;
  bool scanned = false;
  void scan() {
    if (scanned)
      return;
    scanned = true;
    std::error_code ec;
    for (auto folder : {root / "Assets", root / "Packages", root / "Library" / "PackageCache"}) {
      if (!fs::is_directory(folder, ec))
        continue;
      for (auto it = fs::recursive_directory_iterator(folder, fs::directory_options::skip_permission_denied, ec);
           it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec || !it->is_regular_file(ec) || lower(u8(it->path().extension())) != ".meta")
          continue;
        std::ifstream in(it->path());
        std::string line;
        for (int i = 0; i < 4 && std::getline(in, line); ++i)
          if (line.rfind("guid:", 0) == 0) {
            auto guid = line.substr(5);
            guid.erase(0, guid.find_first_not_of(' '));
            while (!guid.empty() && (guid.back() == '\r' || guid.back() == ' '))
              guid.pop_back();
            auto asset = it->path();
            asset.replace_extension();
            guids[guid] = asset;
            break;
          }
      }
    }
  }
  std::optional<fs::path> find(const std::string &guid) {
    scan();
    auto it = guids.find(guid);
    if (it == guids.end())
      return {};
    return it->second;
  }
};
// fileID -> sub-asset name from a model's .meta (both the old and new tables).
std::map<long long, std::string> subAssetNames(const fs::path &asset) {
  std::map<long long, std::string> names;
  auto text = readFile(fs::path(asset.native() + L".meta"));
  static const std::regex recycle("\\n\\s+(-?\\d+): (.+)");
  auto block = text.find("fileIDToRecycleName:");
  if (block != std::string::npos) {
    auto end = text.find("\n  ", block);
    for (auto it = std::sregex_iterator(text.begin() + block, text.end(), recycle); it != std::sregex_iterator(); ++it) {
      if (it->position() + block > text.size())
        break;
      names[std::stoll((*it)[1])] = std::regex_replace((*it)[2].str(), std::regex("\\s+$"), "");
    }
    (void)end;
  }
  static const std::regex table("first:\\s*\\n\\s*-?\\d+:\\s*(-?\\d+)\\s*\\n\\s*second:\\s*([^\\n]+)");
  for (auto it = std::sregex_iterator(text.begin(), text.end(), table); it != std::sregex_iterator(); ++it)
    names[std::stoll((*it)[1])] = std::regex_replace((*it)[2].str(), std::regex("\\s+$"), "");
  return names;
}
float globalScale(const fs::path &asset) {
  std::smatch m;
  auto text = readFile(fs::path(asset.native() + L".meta"));
  static const std::regex r("globalScale:\\s*([0-9.eE+-]+)");
  return std::regex_search(text, m, r) ? number(m[1], 1) : 1;
}

struct Material {
  std::array<float, 4> color{1, 1, 1, 1};
  std::string texture;
  float metallic = 0, roughness = .6f;
  bool found = false;
};
// Materials and meshes as they enter the scene.
struct Renderable {
  std::string name;
  M4 world;
  enum class From { Builtin, ModelMesh, WholeModel } from;
  long long builtin = 0;
  fs::path model;
  std::string mesh; // sub-asset name inside the model
  std::vector<Material> materials;
};

struct Importer {
  Project project;
  fs::path output;
  UnityScene result;
  std::vector<Renderable> renderables;
  std::map<std::string, Material> materialCache;
  std::map<std::string, std::string> written; // geometry key -> obj file
  std::set<std::string> noted;
  void note(const std::string &s) {
    if (noted.insert(s).second && result.notes.size() < 200)
      result.notes.push_back(s);
  }
  Material material(const Ref &r) {
    Material m;
    if (r.guid.empty())
      return m;
    if (auto it = materialCache.find(r.guid); it != materialCache.end())
      return it->second;
    auto path = project.find(r.guid);
    if (path && lower(u8(path->extension())) == ".mat") {
      try {
        auto docs = parseYaml(readFile(*path), u8(path->filename()));
        for (auto &d : docs) {
          if (d.type != 21)
            continue;
          m.found = true;
          std::string tex;
          bool inEnvs = false;
          std::string current;
          for (auto &l : d.lines) {
            if (l.find("m_TexEnvs:") != std::string::npos)
              inEnvs = true;
            else if (l.find("m_Floats:") != std::string::npos || l.find("m_Ints:") != std::string::npos ||
                     l.find("m_Colors:") != std::string::npos)
              inEnvs = false;
            std::smatch s;
            static const std::regex name("^\\s*- (_\\w+):\\s*(.*)$");
            if (std::regex_search(l, s, name)) {
              current = s[1];
              auto rest = s[2].str();
              if (!inEnvs && (current == "_BaseColor" || current == "_Color") && rest.find("r:") != std::string::npos)
                m.color = {number(field(rest, "r"), 1), number(field(rest, "g"), 1), number(field(rest, "b"), 1), number(field(rest, "a"), 1)};
              if (!inEnvs && current == "_Metallic")
                m.metallic = std::clamp(number(rest), 0.f, 1.f);
              if (!inEnvs && (current == "_Smoothness" || current == "_Glossiness"))
                m.roughness = std::clamp(1 - number(rest, .4f), 0.f, 1.f);
            }
            if (inEnvs && (current == "_BaseMap" || current == "_MainTex") && l.find("m_Texture:") != std::string::npos && tex.empty()) {
              auto texRef = unityRef(l.substr(l.find("m_Texture:") + 10));
              if (!texRef.guid.empty())
                if (auto t = project.find(texRef.guid)) {
                  auto e = lower(u8(t->extension()));
                  if (e == ".png" || e == ".jpg" || e == ".jpeg" || e == ".tga" || e == ".bmp" || e == ".dds")
                    tex = u8(*t);
                  else
                    note("贴图格式暂不支持：" + u8(t->filename()) + "（支持 PNG / JPEG / TGA / BMP / DDS）");
                }
            }
          }
          m.texture = tex;
          for (auto &c : m.color)
            c = std::clamp(c, 0.f, 1.f);
        }
      } catch (const std::exception &e) {
        note(e.what());
      }
    }
    return materialCache[r.guid] = m;
  }
  // A scene or prefab: transforms, mesh renderers and nested prefab instances.
  void container(const fs::path &file, const M4 &parent, const std::optional<Trs> &rootOverride, int depth) {
    if (depth > 8) {
      note("预制件嵌套过深，已略过：" + u8(file.filename()));
      return;
    }
    auto docs = parseYaml(readFile(file), u8(file.filename()));
    std::map<long long, const Document *> byId;
    for (auto &d : docs)
      byId[d.id] = &d;
    struct Node {
      Trs local;
      long long father = 0, go = 0;
      bool rootOfInstance = false;
    };
    std::map<long long, Node> transforms; // transform id -> node
    std::map<long long, long long> goTransform;
    std::map<long long, M4> instanceRoots; // stripped transforms of nested prefab instances
    for (auto &d : docs)
      if ((d.type == 4 || d.type == 224) && !d.stripped) {
        Node n;
        n.local.position = vec3(d.value("m_LocalPosition"), {});
        n.local.rotation = quat(d.value("m_LocalRotation"));
        n.local.scale = vec3(d.value("m_LocalScale"), {1, 1, 1});
        n.father = unityRef(d.value("m_Father")).fileID;
        n.go = unityRef(d.value("m_GameObject")).fileID;
        transforms[d.id] = n;
        goTransform[n.go] = d.id;
      }
    std::function<M4(long long, int)> world = [&](long long id, int guard) -> M4 {
      if (!id || guard > 256)
        return parent;
      if (auto it = instanceRoots.find(id); it != instanceRoots.end())
        return it->second;
      auto it = transforms.find(id);
      if (it == transforms.end())
        return parent;
      auto &n = it->second;
      auto local = (!n.father && rootOverride) ? *rootOverride : n.local;
      return mul(world(n.father, guard + 1), local.matrix());
    };
    std::function<bool(long long)> active = [&](long long id) {
      for (int guard = 0; id && guard < 256; ++guard) {
        auto it = transforms.find(id);
        if (it == transforms.end())
          return true;
        if (auto go = byId.find(it->second.go); go != byId.end() && go->second->value("m_IsActive") == "0")
          return false;
        id = it->second.father;
      }
      return true;
    };
    // Nested prefab instances first, so stripped transforms resolve to their roots.
    for (auto &d : docs) {
      if (d.type != 1001 || d.stripped)
        continue;
      auto source = unityRef(d.value("m_SourcePrefab"));
      if (source.guid.empty())
        source = unityRef(d.value("m_ParentPrefab"));
      std::map<std::string, std::string> mods;
      long long rootTarget = 0;
      std::string current;
      for (auto &item : list(d, "m_Modifications")) {
        auto target = unityRef(item.substr(item.find("target:") + 7)).fileID;
        auto pathAt = item.find("propertyPath:"), valueAt = item.find("value:");
        if (pathAt == std::string::npos || valueAt == std::string::npos)
          continue;
        auto property = item.substr(pathAt + 13, item.find('\n', pathAt) - pathAt - 13);
        auto value = item.substr(valueAt + 6, item.find('\n', valueAt) - valueAt - 6);
        property.erase(0, property.find_first_not_of(' '));
        value.erase(0, value.find_first_not_of(' '));
        if (property.rfind("m_LocalPosition.", 0) == 0 && !rootTarget)
          rootTarget = target;
        if (target == rootTarget || !rootTarget)
          mods[property] = value;
        if (property == "m_IsActive" && value == "0" && target != rootTarget)
          note("预制件内单独隐藏的物体仍会导入：" + property);
      }
      Trs local;
      auto get = [&](const std::string &k, float f) { return mods.count(k) ? number(mods[k], f) : f; };
      local.position = {get("m_LocalPosition.x", 0), get("m_LocalPosition.y", 0), get("m_LocalPosition.z", 0)};
      local.rotation = {get("m_LocalRotation.x", 0), get("m_LocalRotation.y", 0), get("m_LocalRotation.z", 0), get("m_LocalRotation.w", 1)};
      local.scale = {get("m_LocalScale.x", 1), get("m_LocalScale.y", 1), get("m_LocalScale.z", 1)};
      auto parentId = unityRef(d.value("m_TransformParent")).fileID;
      if (!active(parentId))
        continue;
      M4 at = mul(world(parentId, 0), local.matrix());
      for (auto &s : docs)
        if (s.stripped && (s.type == 4 || s.type == 224) && unityRef(s.value("m_PrefabInstance")).fileID == d.id)
          instanceRoots[s.id] = at;
      auto path = project.find(source.guid);
      if (!path) {
        note("找不到预制件或模型（GUID " + source.guid + "）");
        continue;
      }
      auto e = lower(u8(path->extension()));
      if (e == ".prefab")
        container(*path, world(parentId, 0), local, depth + 1);
      else if (e == ".fbx" || e == ".obj") {
        Renderable r;
        r.name = u8(path->stem());
        r.world = at;
        r.from = Renderable::From::WholeModel;
        r.model = *path;
        renderables.push_back(r);
      } else
        note("暂不支持的预制件来源：" + u8(path->filename()));
    }
    for (auto &d : docs) {
      if (d.stripped || (d.type != 33 && d.type != 137))
        continue;
      auto go = unityRef(d.value("m_GameObject")).fileID;
      auto transform = goTransform.count(go) ? goTransform[go] : 0;
      if (!transform || !active(transform))
        continue;
      Renderable r;
      if (auto g = byId.find(go); g != byId.end())
        r.name = g->second->value("m_Name");
      r.world = world(transform, 0);
      const Document *renderer = d.type == 137 ? &d : nullptr;
      for (auto &other : docs)
        if (!renderer && other.type == 23 && unityRef(other.value("m_GameObject")).fileID == go)
          renderer = &other;
      if (!renderer) {
        note("没有 MeshRenderer 的网格已略过：" + r.name);
        continue;
      }
      if (renderer->value("m_Enabled") == "0")
        continue;
      if (d.type == 137)
        note("蒙皮网格按绑定姿势静态导入：" + r.name);
      for (auto &m : list(*renderer, "m_Materials"))
        r.materials.push_back(material(unityRef(m)));
      auto mesh = unityRef(d.value("m_Mesh"));
      if (mesh.guid == "0000000000000000e000000000000000") {
        r.from = Renderable::From::Builtin;
        r.builtin = mesh.fileID;
      } else if (auto path = project.find(mesh.guid)) {
        auto e = lower(u8(path->extension()));
        if (e != ".fbx" && e != ".obj") {
          note("网格资源格式暂不支持：" + u8(path->filename()));
          continue;
        }
        r.from = Renderable::From::ModelMesh;
        r.model = *path;
        auto names = subAssetNames(*path);
        r.mesh = names.count(mesh.fileID) ? names[mesh.fileID] : std::string{};
      } else {
        note("找不到网格（GUID " + mesh.guid + "）：" + r.name);
        continue;
      }
      renderables.push_back(r);
    }
  }
  std::vector<FbxPart> builtin(long long id) {
    // Unity primitives: cube 1 m, sphere 1 m across, cylinder / capsule 2 m tall, plane 10 m, quad 1 m.
    size_t type;
    std::function<Vec3(Vec3)> to;
    switch (id) {
    case 10202: type = 0, to = [](Vec3 p) { return Vec3{p.x * .5f, p.y * .5f - .5f, p.z * .5f}; }; break;
    case 10207: type = 4, to = [](Vec3 p) { return Vec3{p.x * .5f, (p.y - 1) * .5f, p.z * .5f}; }; break;
    case 10206:
    case 10208: type = 3, to = [](Vec3 p) { return Vec3{p.x * .5f, p.y - 1, p.z * .5f}; }; break;
    case 10209: type = 5, to = [](Vec3 p) { return Vec3{p.x * 5, 0, p.z * 5}; }; break;
    case 10210: type = 5, to = [](Vec3 p) { return Vec3{p.x * .5f, p.z * .5f, 0}; }; break;
    default:
      note("未知的 Unity 内置网格 " + std::to_string(id) + "，已略过");
      return {};
    }
    if (id == 10208)
      note("胶囊体以圆柱近似");
    auto file = output / ("_builtin_" + std::to_string(id) + ".obj");
    if (!fs::exists(file) && !writeTextAtomically(u8(file), primitiveObj(type)))
      throw std::runtime_error("无法写入 " + u8(file));
    FbxPart part;
    part.mesh = loadObj(u8(file));
    for (auto &v : part.mesh.vertices) {
      v.position = to(v.position);
      if (id == 10210)
        v.normal = Vec3{v.normal.x, v.normal.z, v.normal.y};
    }
    return {part};
  }
  void bake() {
    // Unity is left-handed: mirror its model space on X and its world on Z, which
    // keeps the winding and gives right-handed engine coordinates.
    M4 flipX = identity(), flipZ = identity();
    flipX[0] = -1, flipZ[10] = -1;
    size_t index = 0;
    for (auto &r : renderables) {
      if (result.objects.size() >= 5000) {
        note("超过 5000 个物体，其余已略过");
        break;
      }
      std::vector<FbxPart> parts;
      try {
        if (r.from == Renderable::From::Builtin)
          parts = builtin(r.builtin);
        else
          parts = loadFbx(u8(r.model), {r.mesh, r.from == Renderable::From::WholeModel || r.mesh.empty()});
        if (r.from == Renderable::From::ModelMesh && parts.empty() && !r.mesh.empty())
          parts = loadFbx(u8(r.model), {});
      } catch (const std::exception &e) {
        note(e.what());
        continue;
      }
      if (parts.empty()) {
        note("模型中没有找到网格「" + r.mesh + "」：" + u8(r.model.filename()));
        continue;
      }
      float scale = r.from == Renderable::From::Builtin ? 1 : globalScale(r.model);
      M4 s = identity();
      s[0] = s[5] = s[10] = scale;
      M4 full = mul(flipZ, mul(r.world, mul(flipX, s)));
      M4 linear = full;
      linear[12] = linear[13] = linear[14] = 0;
      // Normals use the inverse transpose of the linear part.
      std::array<float, 9> n{};
      {
        float a = linear[0], b = linear[4], c = linear[8], d = linear[1], e = linear[5], f = linear[9], g = linear[2], h = linear[6], i = linear[10];
        n = {e * i - f * h, -(d * i - f * g), d * h - e * g, -(b * i - c * h), a * i - c * g, -(a * h - b * g), b * f - c * e, -(a * f - c * d), a * e - b * d};
      }
      for (size_t p = 0; p < parts.size(); ++p) {
        auto &part = parts[p];
        Material m;
        size_t slot = r.from == Renderable::From::WholeModel ? p : std::min(p, r.materials.empty() ? 0 : r.materials.size() - 1);
        if (r.from != Renderable::From::WholeModel && slot < r.materials.size() && r.materials[slot].found)
          m = r.materials[slot];
        else
          m = {part.color, part.texture, part.metallic, part.roughness, true};
        std::ostringstream key;
        key << u8(r.model) << '|' << r.builtin << '|' << r.mesh << '|' << p << std::setprecision(5);
        for (int k = 0; k < 12; ++k)
          key << ' ' << std::round(linear[k] * 1e4f) / 1e4f;
        Vec3 mn{INFINITY, INFINITY, INFINITY}, mx{-INFINITY, -INFINITY, -INFINITY};
        std::vector<Vertex> vertices;
        for (auto v : part.mesh.vertices) {
          auto q = v.position;
          v.position = {linear[0] * q.x + linear[4] * q.y + linear[8] * q.z, linear[1] * q.x + linear[5] * q.y + linear[9] * q.z,
                        linear[2] * q.x + linear[6] * q.y + linear[10] * q.z};
          auto o = v.normal;
          v.normal = normalize(Vec3{n[0] * o.x + n[1] * o.y + n[2] * o.z, n[3] * o.x + n[4] * o.y + n[5] * o.z, n[6] * o.x + n[7] * o.y + n[8] * o.z});
          mn = {std::min(mn.x, v.position.x), std::min(mn.y, v.position.y), std::min(mn.z, v.position.z)};
          mx = {std::max(mx.x, v.position.x), std::max(mx.y, v.position.y), std::max(mx.z, v.position.z)};
          vertices.push_back(v);
        }
        Vec3 size = mx - mn;
        float extent = std::max(size.x, std::max(size.y, size.z));
        if (!(extent > 1e-5f) || extent > 10000) {
          note("尺寸无效的网格已略过：" + r.name);
          continue;
        }
        auto &file = written[key.str()];
        if (file.empty()) {
          file = u8(output / ("mesh_" + std::to_string(++index) + ".obj"));
          std::ostringstream obj;
          obj << std::setprecision(7) << "# Unity import: " << r.name << '\n';
          for (auto &v : vertices)
            obj << "v " << v.position.x << ' ' << v.position.y << ' ' << v.position.z << '\n';
          for (auto &v : vertices)
            obj << "vt " << v.uv.x << ' ' << v.uv.y << '\n';
          for (auto &v : vertices)
            obj << "vn " << -v.normal.x << ' ' << -v.normal.y << ' ' << -v.normal.z << '\n';
          for (auto &t : part.mesh.triangles)
            obj << "f " << t.a + 1 << '/' << t.a + 1 << '/' << t.a + 1 << ' ' << t.b + 1 << '/' << t.b + 1 << '/' << t.b + 1 << ' '
                << t.c + 1 << '/' << t.c + 1 << '/' << t.c + 1 << '\n';
          if (!writeTextAtomically(file, obj.str()))
            throw std::runtime_error("无法写入 " + file);
          ++result.meshFiles;
        }
        // The engine centres a model on its footprint and stands it on its base.
        Object o;
        o.kind = "model";
        o.source = file;
        o.name = (r.name.empty() ? std::string("Unity") : r.name) + (parts.size() > 1 ? " · " + (part.material.empty() ? std::to_string(p + 1) : part.material) : "");
        Vec3 centre = (mn + mx) * .5f;
        Vec3 at{full[12] + centre.x, full[13] + mn.y, full[14] + centre.z};
        o.placement.position = at;
        o.localBounds = {{mn.x - centre.x, 0, mn.z - centre.z}, {mx.x - centre.x, size.y, mx.z - centre.z}};
        SceneItem recipe;
        recipe.type = SceneItemType::Model;
        recipe.asset = file;
        recipe.fit = extent;
        o.import = recipe;
        editor::Material look;
        look.color = m.color;
        look.metallic = m.metallic;
        look.roughness = m.roughness;
        look.texture = m.texture;
        o.material = look;
        result.objects.push_back(std::move(o));
      }
    }
  }
};
} // namespace

Object meshObject(const std::string &name, const std::vector<float> &positions, const std::vector<int> &triangles,
                  const std::array<float, 4> &color, const std::string &objFile, const std::vector<float> &normals,
                  const std::vector<float> &uvs, const std::string &texture) {
  if (positions.size() < 9 || positions.size() % 3 || triangles.size() % 3)
    throw std::invalid_argument("网格数据无效：" + name);
  Vec3 mn{INFINITY, INFINITY, INFINITY}, mx{-INFINITY, -INFINITY, -INFINITY};
  for (size_t i = 0; i < positions.size(); i += 3) {
    mn = {std::min(mn.x, positions[i]), std::min(mn.y, positions[i + 1]), std::min(mn.z, positions[i + 2])};
    mx = {std::max(mx.x, positions[i]), std::max(mx.y, positions[i + 1]), std::max(mx.z, positions[i + 2])};
  }
  Vec3 size = mx - mn;
  float extent = std::max(size.x, std::max(size.y, size.z));
  if (!(extent > 1e-5f) || extent > 10000)
    throw std::invalid_argument("网格尺寸无效：" + name);
  fs::create_directories(path8(objFile).parent_path());
  std::ostringstream obj;
  obj << std::setprecision(7) << "# " << name << '\n';
  for (size_t i = 0; i < positions.size(); i += 3)
    obj << "v " << positions[i] << ' ' << positions[i + 1] << ' ' << positions[i + 2] << '\n';
  bool hasNormals = normals.size() == positions.size(), hasUvs = uvs.size() * 3 == positions.size() * 2;
  if (hasUvs)
    for (size_t i = 0; i < uvs.size(); i += 2)
      obj << "vt " << uvs[i] << ' ' << uvs[i + 1] << '\n';
  if (hasNormals)
    for (size_t i = 0; i < normals.size(); i += 3)
      obj << "vn " << normals[i] << ' ' << normals[i + 1] << ' ' << normals[i + 2] << '\n';
  for (size_t i = 0; i < triangles.size(); i += 3) {
    obj << 'f';
    for (size_t k = 0; k < 3; ++k) {
      auto v = triangles[i + k] + 1;
      obj << ' ' << v;
      if (hasUvs || hasNormals)
        obj << '/' << (hasUvs ? std::to_string(v) : std::string{}) << (hasNormals ? "/" + std::to_string(v) : std::string{});
    }
    obj << '\n';
  }
  if (!writeTextAtomically(objFile, obj.str()))
    throw std::runtime_error("无法写入 " + objFile);
  Object o;
  o.kind = "model";
  o.source = objFile;
  o.name = name.empty() ? "mesh" : name;
  Vec3 centre = (mn + mx) * .5f;
  o.placement.position = {centre.x, mn.y, centre.z};
  o.localBounds = {{mn.x - centre.x, 0, mn.z - centre.z}, {mx.x - centre.x, size.y, mx.z - centre.z}};
  SceneItem recipe;
  recipe.type = SceneItemType::Model;
  recipe.asset = objFile;
  recipe.fit = extent;
  o.import = recipe;
  editor::Material look;
  look.color = color;
  std::error_code missing;
  if (!texture.empty() && fs::is_regular_file(path8(texture), missing))
    look.texture = texture;
  o.material = look;
  return o;
}
UnityScene importUnityScene(const std::string &file, const std::string &output) {
  auto scene = fs::weakly_canonical(path8(file));
  Importer importer;
  std::error_code ec;
  for (auto p = scene.parent_path(); !p.empty(); p = p.parent_path()) {
    if (fs::is_directory(p / "Assets", ec) && (fs::is_directory(p / "ProjectSettings", ec) || fs::exists(p / "Packages", ec))) {
      importer.project.root = p;
      break;
    }
    if (p == p.root_path())
      break;
  }
  if (importer.project.root.empty())
    throw std::runtime_error("场景不在 Unity 项目里（找不到含 Assets 与 ProjectSettings 的文件夹），无法解析 GUID");
  importer.output = path8(output);
  fs::create_directories(importer.output);
  importer.container(scene, identity(), std::nullopt, 0);
  importer.bake();
  if (importer.result.objects.empty())
    importer.note("没有可导入的网格");
  return std::move(importer.result);
}
} // namespace rme::editor
