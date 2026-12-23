#include "rme/editor/EditorAssets.hpp"
#include "rme/asset/FbxImport.hpp"
#include <algorithm>
#include "../../third_party/stb/stb_image.h"
#include "rme/asset/GltfModel.hpp"
#include <algorithm>
#include <fstream>
#include <stdexcept>
namespace rme::editor {
stream::Asset loadModel(const Object &o) {
  return o.import ? stream::loadAsset(*o.import, 0) : loadModel(o.source);
}
TxdTexture loadTexture(const std::string &path) {
  auto p = fromUtf8(path);
  auto ext = utf8(p.extension());
  for (char &c : ext)
    c = char(std::tolower((unsigned char)c));
  if (ext == ".dds") {
    auto t = loadDds(path);
    if (t.rgba.empty())
      throw std::runtime_error("DDS 读取失败");
    return t;
  }
  std::ifstream f(p, std::ios::binary);
  if (!f)
    throw std::runtime_error("纹理不存在: " + path);
  std::vector<uint8_t> b((std::istreambuf_iterator<char>(f)), {});
  if (b.size() > INT_MAX)
    throw std::runtime_error("纹理文件过大");
  int w = 0, h = 0, n = 0;
  auto px = stbi_load_from_memory(b.data(), int(b.size()), &w, &h, &n, 4);
  if (!px)
    throw std::runtime_error("PNG/JPEG 解码失败");
  TxdTexture t;
  t.name = path;
  t.width = w;
  t.height = h;
  try {
    t.rgba.assign(px, px + size_t(w) * h * 4);
  } catch (...) {
    stbi_image_free(px);
    throw;
  }
  stbi_image_free(px);
  return t;
}
std::string resolveModelPath(const std::string &path) {
  auto e = utf8(fromUtf8(path).extension());
  for (char &c : e)
    c = char(std::tolower((unsigned char)c));
  if (e != ".buf" && e != ".ib")
    return path;
  auto ini = findGimiIni(path);
  if (ini.empty())
    throw std::runtime_error(
        ".buf / .ib 只是原始顶点或索引数据，需要同一模组里引用它的 .ini；"
        "在此文件夹及上两层没有找到");
  return utf8(fromUtf8(ini).lexically_normal());
}
stream::Asset loadModel(const std::string &path) {
  auto p = fromUtf8(path);
  auto ext = utf8(p.extension());
  for (char &c : ext)
    c = char(std::tolower((unsigned char)c));
  stream::Asset out;
  if (ext == ".gltf" || ext == ".glb" || ext == ".vrm") {
    auto g = loadGltf(path);
    if (!g.valid())
      throw std::runtime_error("无法读取 glTF 模型，或其中没有三角网格");
    try {
      if (g.composed) {
        std::vector<float> joints(size_t(g.numJoints) * 16);
        gltfPose(g, 0, -1, joints.data(), 1, 0, 0, 0);
        for (auto &v : g.vertices)
          gltfSkinVertex(v, joints.data());
      }
      out.model.mesh.vertices.resize(g.vertices.size());
      for (size_t i = 0; i < g.vertices.size(); ++i) {
        auto &s = g.vertices[i];
        auto &v = out.model.mesh.vertices[i];
        v.position = {s.pos[0], s.pos[1], s.pos[2]};
        v.normal = {-s.nrm[0], -s.nrm[1], -s.nrm[2]};
        v.uv = {s.uv[0], s.uv[1]};
        v.color = {1, 1, 1, 1};
      }
      for (size_t i = 0; i + 2 < g.indices.size(); i += 3)
        out.model.mesh.triangles.push_back(
            {g.indices[i], g.indices[i + 1], g.indices[i + 2], 0});
      // Every primitive keeps its own material: base colour and, if it has one, its texture.
      std::vector<std::string> names(g.materials.size());
      for (auto &part : g.primitives) {
        ModelSurface surface{part.first, part.count, ""};
        if (part.material < g.materials.size()) {
          auto &m = g.materials[part.material];
          surface.color = {m.color[0], m.color[1], m.color[2], m.color[3]};
          auto &name = names[part.material];
          if (name.empty() && !m.rgba.empty()) {
            name = "baseColor" + std::to_string(part.material);
            TxdTexture t;
            t.name = name;
            t.width = m.width;
            t.height = m.height;
            t.rgba = std::move(m.rgba);
            out.images.push_back(std::move(t));
          }
          surface.texture = name;
        }
        out.model.surfaces.push_back(std::move(surface));
      }
      gltfFree(g);
    } catch (...) {
      gltfFree(g);
      throw;
    }
    Mesh placed;
    appendModelOnFloor(placed, out.model.mesh, {0, 0, 0}, 2, {1, 1, 1, 1});
    out.model.mesh = std::move(placed);
    return out;
  }
  if (ext == ".fbx") {
    // Every mesh part keeps its own material; textures are loaded once by path.
    for (auto &part : loadFbx(path)) {
      uint32_t base = uint32_t(out.model.mesh.vertices.size()), first = uint32_t(out.model.mesh.triangles.size() * 3);
      out.model.mesh.vertices.insert(out.model.mesh.vertices.end(), part.mesh.vertices.begin(), part.mesh.vertices.end());
      for (auto t : part.mesh.triangles)
        out.model.mesh.triangles.push_back({t.a + base, t.b + base, t.c + base, 0});
      out.model.surfaces.push_back({first, uint32_t(part.mesh.triangles.size() * 3), part.texture,
                                    Color{part.color[0], part.color[1], part.color[2], part.color[3]}});
      if (!part.texture.empty() &&
          std::none_of(out.images.begin(), out.images.end(), [&](auto &i) { return i.name == part.texture; }))
        try {
          auto image = loadTexture(part.texture);
          image.name = part.texture;
          out.images.push_back(std::move(image));
        } catch (const std::exception &) {
        }
    }
    if (out.model.mesh.triangles.empty())
      throw std::runtime_error("FBX 中没有可显示的网格");
    Mesh placed;
    appendModelOnFloor(placed, out.model.mesh, {0, 0, 0}, 2, {1, 1, 1, 1});
    out.model.mesh = std::move(placed);
    return out;
  }
  SceneItem item;
  item.asset = path;
  item.fit = 2;
  if (ext == ".obj")
    item.type = SceneItemType::Model;
  else if (ext == ".ini")
    item.type = SceneItemType::Gimi;
  else if (ext == ".dff") {
    item.type = SceneItemType::Prop;
    auto txd = p;
    txd.replace_extension(".txd");
    if (std::filesystem::exists(txd))
      item.texture = utf8(txd);
  } else
    throw std::invalid_argument("不支持 " + ext + " 文件；如果有能处理它的导入插件，请在「插件」页启用");
  return stream::loadAsset(item, 0);
}
stream::Asset loadPlacedModel(const Object &o) {
  auto data = loadModel(o);
  if (o.material) {
    auto &m = *o.material;
    data.metallic = m.metallic;
    data.roughness = m.roughness;
    if (data.model.surfaces.empty())
      data.model.surfaces.push_back(
          {0, uint32_t(data.model.mesh.triangles.size() * 3), ""});
    for (auto &s : data.model.surfaces) {
      s.color = {m.color[0], m.color[1], m.color[2], m.color[3]};
      s.texture = m.texture;
    }
    data.images.clear();
    if (!m.texture.empty()) {
      auto t = loadTexture(m.texture);
      t.name = m.texture;
      data.images.push_back(std::move(t));
    }
  }
  for (auto &v : data.model.mesh.vertices) {
    v.position = o.placement.point(v.position);
    v.normal = o.placement.normal(v.normal);
  }
  return data;
}
} // namespace rme::editor
