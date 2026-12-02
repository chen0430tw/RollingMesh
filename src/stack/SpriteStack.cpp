#include "rme/stack/SpriteStack.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <unordered_map>
namespace rme::stack {
namespace {
std::string lower(std::string s) {
  for (auto &c : s)
    c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}
struct Accumulator {
  float r = 0, g = 0, b = 0, a = 0;
  float weight = 0;
};
const TxdTexture *find(const std::vector<TxdTexture> &images, const std::string &name) {
  if (name.empty())
    return nullptr;
  auto key = lower(name);
  for (auto &i : images)
    if (!i.rgba.empty() && i.width > 0 && i.height > 0 && lower(i.name) == key)
      return &i;
  return nullptr;
}
// Texture alpha counts as a cut-out mask only when it is one: some texels fully clear and
// nearly all either clear or opaque. Many game textures keep other data in alpha
// (specular, dirt masks), and the 3D renderer ignores it too.
bool cutout(const TxdTexture &t) {
  size_t clear = 0, binary = 0, n = size_t(t.width) * t.height;
  for (size_t i = 0; i < n; ++i) {
    auto a = t.rgba[i * 4 + 3];
    clear += a < 8;
    binary += a < 8 || a > 247;
  }
  return clear > 0 && binary * 100 >= n * 95;
}
std::array<float, 4> sample(const TxdTexture *t, Vec2 uv) {
  if (!t)
    return {1, 1, 1, 1};
  // Repeat outside [0, 1]; an edge at exactly 1 stays on the last texel instead of wrapping to the first.
  float u = uv.x < 0 || uv.x > 1 ? uv.x - std::floor(uv.x) : uv.x, v = uv.y < 0 || uv.y > 1 ? uv.y - std::floor(uv.y) : uv.y;
  int x = std::clamp(int(u * t->width), 0, t->width - 1), y = std::clamp(int(v * t->height), 0, t->height - 1);
  auto p = t->rgba.data() + (size_t(y) * t->width + x) * 4;
  return {p[0] / 255.f, p[1] / 255.f, p[2] / 255.f, p[3] / 255.f};
}
} // namespace
void Options::validate() const {
  auto finite = [](float v) { return std::isfinite(v); };
  if (!finite(voxel) || voxel < .001f || voxel > 10)
    throw std::invalid_argument("2.5D：切片厚度需在 0.001–10 米之间");
  if (maxSize < 4 || maxSize > 1024)
    throw std::invalid_argument("2.5D：最大分辨率需在 4–1024 之间");
  if (!finite(shade) || shade < 0 || shade > 1)
    throw std::invalid_argument("2.5D：底层亮度需在 0–1 之间");
  if (!finite(pitchDegrees) || pitchDegrees < 0 || pitchDegrees > 90)
    throw std::invalid_argument("2.5D：俯角需在 0–90 度之间（90 为正上方俯视，0 为正侧面）");
}
namespace {
Slices bakeLayers(const ImportedModel &model, const std::vector<TxdTexture> &images, const Options &options, Vec3 lightDirection);
}
Slices bake(const ImportedModel &model, const std::vector<TxdTexture> &images, const Options &options) {
  options.validate();
  if (!options.sideScroll)
    return bakeLayers(model, images, options, {.35f, .55f, .45f});
  // Side slices: swap y and z, slice as usual, and keep the light in the same frame.
  auto swapped = model;
  for (auto &v : swapped.mesh.vertices) {
    std::swap(v.position.y, v.position.z);
    std::swap(v.normal.y, v.normal.z);
  }
  auto s = bakeLayers(swapped, images, options, {.35f, .45f, .55f});
  s.side = true;
  return s;
}
namespace {
Slices bakeLayers(const ImportedModel &model, const std::vector<TxdTexture> &images, const Options &options, Vec3 lightDirection) {
  auto &mesh = model.mesh;
  if (mesh.vertices.empty() || mesh.triangles.empty())
    throw std::invalid_argument("2.5D：模型没有三角形");
  Vec3 mn{INFINITY, INFINITY, INFINITY}, mx{-INFINITY, -INFINITY, -INFINITY};
  for (auto &v : mesh.vertices) {
    if (!std::isfinite(v.position.x) || !std::isfinite(v.position.y) || !std::isfinite(v.position.z))
      throw std::invalid_argument("2.5D：顶点坐标无效");
    mn = {std::min(mn.x, v.position.x), std::min(mn.y, v.position.y), std::min(mn.z, v.position.z)};
    mx = {std::max(mx.x, v.position.x), std::max(mx.y, v.position.y), std::max(mx.z, v.position.z)};
  }
  Slices s;
  float extent = std::max({mx.x - mn.x, mx.y - mn.y, mx.z - mn.z, 1e-6f});
  s.voxel = std::max(options.voxel, extent / float(options.maxSize));
  s.width = std::clamp(int(std::ceil((mx.x - mn.x) / s.voxel)), 1, options.maxSize);
  s.depth = std::clamp(int(std::ceil((mx.z - mn.z) / s.voxel)), 1, options.maxSize);
  s.layers = std::clamp(int(std::ceil((mx.y - mn.y) / s.voxel)), 1, options.maxSize);
  // Centre the grid on the model so the spare fraction of a texel is split evenly.
  s.origin = {(mn.x + mx.x - s.width * s.voxel) * .5f, mn.y, (mn.z + mx.z - s.depth * s.voxel) * .5f};
  size_t cells = size_t(s.width) * s.depth * s.layers;
  std::vector<Accumulator> grid(cells);
  auto index = [&](Vec3 p, size_t &out) {
    int x = int(std::floor((p.x - s.origin.x) / s.voxel)), y = int(std::floor((p.y - s.origin.y) / s.voxel)),
        z = int(std::floor((p.z - s.origin.z) / s.voxel));
    x = std::clamp(x, 0, s.width - 1), y = std::clamp(y, 0, s.layers - 1), z = std::clamp(z, 0, s.depth - 1);
    out = (size_t(y) * s.depth + z) * s.width + x;
  };
  const Vec3 light = normalize(lightDirection);
  std::vector<uint32_t> indices;
  indices.reserve(mesh.triangles.size() * 3);
  for (auto &t : mesh.triangles)
    indices.insert(indices.end(), {t.a, t.b, t.c});
  auto surfaces = model.surfaces;
  if (surfaces.empty())
    surfaces.push_back({0, uint32_t(indices.size()), ""});
  for (auto &surface : surfaces) {
    if (uint64_t(surface.firstIndex) + surface.indexCount > indices.size())
      throw std::invalid_argument("2.5D：材质分组超出索引范围");
    auto texture = find(images, surface.texture);
    bool cut = texture && cutout(*texture);
    for (uint32_t i = surface.firstIndex; i + 2 < surface.firstIndex + surface.indexCount; i += 3) {
      if (indices[i] >= mesh.vertices.size() || indices[i + 1] >= mesh.vertices.size() || indices[i + 2] >= mesh.vertices.size())
        throw std::invalid_argument("2.5D：三角形引用了不存在的顶点");
      auto &a = mesh.vertices[indices[i]], &b = mesh.vertices[indices[i + 1]], &c = mesh.vertices[indices[i + 2]];
      float longest = std::max({length(b.position - a.position), length(c.position - b.position), length(a.position - c.position)});
      // Two samples per texel along the longest edge keeps thin walls closed.
      int n = std::clamp(int(std::ceil(longest / (s.voxel * .5f))), 1, 2048);
      for (int p = 0; p <= n; ++p)
        for (int q = 0; q <= n - p; ++q) {
          float wb = float(p) / n, wc = float(q) / n, wa = 1 - wb - wc;
          Vec3 pos = a.position * wa + b.position * wb + c.position * wc;
          Vec2 uv{a.uv.x * wa + b.uv.x * wb + c.uv.x * wc, a.uv.y * wa + b.uv.y * wb + c.uv.y * wc};
          auto texel = sample(texture, uv);
          float alpha = (cut ? texel[3] : 1.f) * (a.color.a * wa + b.color.a * wb + c.color.a * wc) * surface.color.a;
          if (alpha < .5f)
            continue;
          // rme normals point inward; light the outward side.
          Vec3 normal = a.normal * wa + b.normal * wb + c.normal * wc;
          float len = length(normal);
          float lit = len > 1e-6f ? .55f + .45f * std::max(0.f, dot(normal * (-1.f / len), light)) : 1.f;
          size_t cell;
          index(pos, cell);
          auto &acc = grid[cell];
          acc.r += texel[0] * (a.color.r * wa + b.color.r * wb + c.color.r * wc) * surface.color.r * lit;
          acc.g += texel[1] * (a.color.g * wa + b.color.g * wb + c.color.g * wc) * surface.color.g * lit;
          acc.b += texel[2] * (a.color.b * wa + b.color.b * wb + c.color.b * wc) * surface.color.b * lit;
          acc.a += 1;
          acc.weight += 1;
        }
    }
  }
  s.rgba.assign(cells * 4, 0);
  auto put = [&](size_t cell, float r, float g, float b) {
    auto o = s.rgba.data() + cell * 4;
    o[0] = uint8_t(std::clamp(r, 0.f, 1.f) * 255 + .5f);
    o[1] = uint8_t(std::clamp(g, 0.f, 1.f) * 255 + .5f);
    o[2] = uint8_t(std::clamp(b, 0.f, 1.f) * 255 + .5f);
    o[3] = 255;
  };
  for (size_t i = 0; i < cells; ++i)
    if (grid[i].weight > 0) {
      put(i, grid[i].r / grid[i].weight, grid[i].g / grid[i].weight, grid[i].b / grid[i].weight);
      ++s.surface;
    }
  // Solid inside: in every column, empty cells between the lowest and highest surface
  // take the colour of the nearest surface above them, a little darker.
  size_t layerCells = size_t(s.width) * s.depth;
  for (size_t column = 0; column < layerCells; ++column) {
    int top = -1, bottom = -1;
    for (int y = 0; y < s.layers; ++y)
      if (grid[y * layerCells + column].weight > 0) {
        if (bottom < 0)
          bottom = y;
        top = y;
      }
    if (bottom < 0)
      continue;
    std::array<float, 3> carried{};
    for (int y = top; y >= bottom; --y) {
      size_t cell = y * layerCells + column;
      auto o = s.rgba.data() + cell * 4;
      if (grid[cell].weight > 0)
        carried = {o[0] / 255.f, o[1] / 255.f, o[2] / 255.f};
      else {
        put(cell, carried[0] * .85f, carried[1] * .85f, carried[2] * .85f);
        ++s.filled;
      }
    }
  }
  return s;
}
} // namespace
TxdTexture sheet(const Slices &s, float shade, int columns) {
  if (s.layers <= 0 || s.width <= 0 || s.depth <= 0 || s.rgba.size() != size_t(s.width) * s.depth * s.layers * 4)
    throw std::invalid_argument("2.5D：切片数据无效");
  if (columns <= 0 || columns > s.layers)
    columns = s.layers;
  int rows = (s.layers + columns - 1) / columns;
  TxdTexture out;
  out.width = s.width * columns;
  out.height = s.depth * rows;
  if (out.width > 16384 || out.height > 16384)
    throw std::invalid_argument("2.5D：切片图超过 16384 像素，请减少每行层数或增大切片厚度");
  out.rgba.assign(size_t(out.width) * out.height * 4, 0);
  for (int k = 0; k < s.layers; ++k) {
    int cx = (k % columns) * s.width, cy = (k / columns) * s.depth;
    float f = layerShade(k, s.layers, shade);
    auto src = s.layer(k);
    for (int r = 0; r < s.depth; ++r)
      for (int x = 0; x < s.width; ++x) {
        auto i = src + (size_t(r) * s.width + x) * 4;
        int row = s.side ? s.depth - 1 - r : r;   // side slices: highest row at the top
        auto o = out.rgba.data() + (size_t(cy + row) * out.width + cx + x) * 4;
        o[0] = uint8_t(i[0] * f + .5f), o[1] = uint8_t(i[1] * f + .5f), o[2] = uint8_t(i[2] * f + .5f), o[3] = i[3];
      }
  }
  return out;
}
void savePng(const std::string &path, const TxdTexture &image) {
  if (image.width <= 0 || image.height <= 0 || image.rgba.size() != size_t(image.width) * image.height * 4)
    throw std::invalid_argument("PNG：图像数据无效");
  static const auto table = [] {
    std::array<uint32_t, 256> t{};
    for (uint32_t n = 0; n < 256; ++n) {
      uint32_t c = n;
      for (int k = 0; k < 8; ++k)
        c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      t[n] = c;
    }
    return t;
  }();
  std::vector<uint8_t> out{0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  auto be = [](std::vector<uint8_t> &v, uint32_t x) {
    v.insert(v.end(), {uint8_t(x >> 24), uint8_t(x >> 16), uint8_t(x >> 8), uint8_t(x)});
  };
  auto chunk = [&](const char *type, const std::vector<uint8_t> &data) {
    be(out, uint32_t(data.size()));
    size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = start; i < out.size(); ++i)
      crc = table[(crc ^ out[i]) & 0xFF] ^ (crc >> 8);
    be(out, crc ^ 0xFFFFFFFFu);
  };
  std::vector<uint8_t> header;
  be(header, uint32_t(image.width));
  be(header, uint32_t(image.height));
  header.insert(header.end(), {8, 6, 0, 0, 0});
  chunk("IHDR", header);
  std::vector<uint8_t> raw;
  size_t row = size_t(image.width) * 4;
  raw.reserve((row + 1) * image.height);
  for (int y = 0; y < image.height; ++y) {
    raw.push_back(0);
    raw.insert(raw.end(), image.rgba.begin() + y * row, image.rgba.begin() + (y + 1) * row);
  }
  // zlib stream of stored (uncompressed) deflate blocks.
  std::vector<uint8_t> z{0x78, 0x01};
  for (size_t at = 0; at < raw.size() || raw.empty();) {
    size_t n = std::min<size_t>(65535, raw.size() - at);
    bool last = at + n >= raw.size();
    z.insert(z.end(), {uint8_t(last ? 1 : 0), uint8_t(n), uint8_t(n >> 8), uint8_t(~n), uint8_t((~n) >> 8)});
    z.insert(z.end(), raw.begin() + at, raw.begin() + at + n);
    at += n;
    if (last)
      break;
  }
  uint32_t a = 1, b = 0;
  for (auto c : raw)
    a = (a + c) % 65521, b = (b + a) % 65521;
  be(z, (b << 16) | a);
  chunk("IDAT", z);
  chunk("IEND", {});
  auto file = std::filesystem::path(std::u8string(path.begin(), path.end()));
  if (file.has_parent_path())
    std::filesystem::create_directories(file.parent_path());
  std::ofstream f(file, std::ios::binary);
  f.write(reinterpret_cast<const char *>(out.data()), std::streamsize(out.size()));
  if (!f)
    throw std::runtime_error("无法写入 " + path);
}
} // namespace rme::stack
