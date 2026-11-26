#include "rme/asset/FbxImport.hpp"
#include "../../third_party/ufbx/ufbx.h"
#include <algorithm>
#include <filesystem>
#include <stdexcept>
namespace rme {
namespace {
namespace fs = std::filesystem;
fs::path path8(const std::string &s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string utf8(const fs::path &p) {
  auto s = p.u8string();
  return std::string(s.begin(), s.end());
}
std::string text(ufbx_string s) { return std::string(s.data, s.length); }
// Exported textures rarely sit where the authoring tool saved them.
std::string findTexture(const ufbx_texture *t, const fs::path &folder) {
  if (!t)
    return {};
  std::vector<fs::path> candidates;
  for (auto s : {t->absolute_filename, t->filename, t->relative_filename}) {
    if (!s.length)
      continue;
    auto p = path8(text(s));
    candidates.push_back(p.is_absolute() ? p : folder / p);
    auto name = p.filename();
    for (auto sub : {".", "Textures", "textures", "../Textures", "../textures", "Texture", "Materials"})
      candidates.push_back(folder / sub / name);
  }
  std::error_code ec;
  for (auto &c : candidates)
    if (fs::is_regular_file(c, ec))
      return utf8(fs::weakly_canonical(c, ec));
  return {};
}
Vec3 vec(ufbx_vec3 v) { return {float(v.x), float(v.y), float(v.z)}; }
} // namespace

std::vector<FbxPart> loadFbx(const std::string &path, const FbxOptions &options) {
  ufbx_load_opts opts{};
  opts.target_axes = ufbx_axes_right_handed_y_up;
  opts.target_unit_meters = 1;
  opts.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
  opts.generate_missing_normals = true;
  ufbx_error error{};
  ufbx_scene *scene = ufbx_load_file_len(path.data(), path.size(), &opts, &error);
  if (!scene)
    throw std::runtime_error("无法读取 FBX：" + path + "（" + std::string(error.description.data, error.description.length) + "）");
  struct Release {
    ufbx_scene *s;
    ~Release() { ufbx_free_scene(s); }
  } release{scene};
  auto folder = path8(path).parent_path();
  std::vector<FbxPart> parts;
  std::vector<uint32_t> corners;
  for (size_t n = 0; n < scene->nodes.count; ++n) {
    const ufbx_node *node = scene->nodes.data[n];
    const ufbx_mesh *mesh = node->mesh;
    if (!mesh || !mesh->num_faces)
      continue;
    auto nodeName = text(node->name), meshName = text(mesh->name);
    if (!options.only.empty() && options.only != nodeName && options.only != meshName)
      continue;
    const ufbx_matrix &place = options.world ? node->geometry_to_world : node->geometry_to_node;
    ufbx_matrix normalPlace = ufbx_matrix_for_normals(&place);
    corners.resize(mesh->max_face_triangles * 3);
    for (size_t p = 0; p < mesh->material_parts.count; ++p) {
      const ufbx_mesh_part &part = mesh->material_parts.data[p];
      if (!part.num_triangles)
        continue;
      FbxPart out;
      out.node = nodeName.empty() ? meshName : nodeName;
      const ufbx_material *material = nullptr;
      if (p < node->materials.count)
        material = node->materials.data[p];
      else if (p < mesh->materials.count)
        material = mesh->materials.data[p];
      if (material) {
        out.material = text(material->name);
        auto &base = material->pbr.base_color, &diffuse = material->fbx.diffuse_color;
        if (base.has_value)
          out.color = {float(base.value_vec4.x), float(base.value_vec4.y), float(base.value_vec4.z), 1};
        else if (diffuse.has_value)
          out.color = {float(diffuse.value_vec3.x), float(diffuse.value_vec3.y), float(diffuse.value_vec3.z), 1};
        for (auto &c : out.color)
          c = std::clamp(c, 0.f, 1.f);
        out.texture = findTexture(base.texture ? base.texture : diffuse.texture, folder);
        if (material->pbr.metalness.has_value)
          out.metallic = std::clamp(float(material->pbr.metalness.value_real), 0.f, 1.f);
        if (material->pbr.roughness.has_value)
          out.roughness = std::clamp(float(material->pbr.roughness.value_real), 0.f, 1.f);
        if (!out.texture.empty())
          out.color = {1, 1, 1, 1}; // the texture carries the colour
      }
      bool flip = place.m00 * (place.m11 * place.m22 - place.m12 * place.m21) -
                      place.m01 * (place.m10 * place.m22 - place.m12 * place.m20) +
                      place.m02 * (place.m10 * place.m21 - place.m11 * place.m20) <
                  0;
      for (size_t f = 0; f < part.face_indices.count; ++f) {
        ufbx_face face = mesh->faces.data[part.face_indices.data[f]];
        uint32_t triangles = ufbx_triangulate_face(corners.data(), corners.size(), mesh, face);
        for (uint32_t k = 0; k < triangles * 3; ++k) {
          uint32_t index = corners[k];
          Vertex v;
          v.position = vec(ufbx_transform_position(&place, ufbx_get_vertex_vec3(&mesh->vertex_position, index)));
          auto normal = mesh->vertex_normal.exists
                            ? ufbx_transform_direction(&normalPlace, ufbx_get_vertex_vec3(&mesh->vertex_normal, index))
                            : ufbx_vec3{0, 1, 0};
          v.normal = normalize(vec(normal)) * -1.f; // engine normals point inward
          if (mesh->vertex_uv.exists) {
            auto uv = ufbx_get_vertex_vec2(&mesh->vertex_uv, index);
            v.uv = {float(uv.x), 1 - float(uv.y)}; // images are sampled top-down
          }
          out.mesh.vertices.push_back(v);
        }
        for (uint32_t t = 0; t < triangles; ++t) {
          uint32_t base = uint32_t(out.mesh.vertices.size()) - triangles * 3 + t * 3;
          // A mirroring transform reverses the winding; keep faces pointing out.
          out.mesh.triangles.push_back(flip ? Triangle{base, base + 2, base + 1, 0} : Triangle{base, base + 1, base + 2, 0});
        }
      }
      if (!out.mesh.triangles.empty())
        parts.push_back(std::move(out));
    }
  }
  return parts;
}
} // namespace rme
