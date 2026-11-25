#include "rme/editor/EditorAssets.hpp"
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
      if (!g.texRgba.empty()) {
        TxdTexture t;
        t.name = "baseColor";
        t.width = g.texW;
        t.height = g.texH;
        t.rgba = std::move(g.texRgba);
        out.images.push_back(std::move(t));
      }
      out.model.surfaces.push_back({0, uint32_t(g.indices.size()),
                                    out.images.empty() ? "" : "baseColor"});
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
    throw std::invalid_argument("当前静态模型格式不支持");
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
