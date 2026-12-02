#include "rme/stack/StackRenderer.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <map>
#include <stdexcept>
namespace rme::stack {
using namespace rme::rhi;
namespace {
std::vector<uint8_t> shader(const std::string &dir, const char *stage, Backend b) {
  std::ifstream f(dir + "/stack." + stage + (b == Backend::Vulkan ? ".vk" : ".dx"), std::ios::binary);
  if (!f)
    throw std::runtime_error("missing 2.5D stack shader in " + dir);
  return {std::istreambuf_iterator<char>(f), {}};
}
template <class T> std::span<const std::byte> bytes(const std::vector<T> &v) { return std::as_bytes(std::span(v)); }
struct Constants {
  float mvp[16];
  float place[4];
  float params[4];
};
} // namespace
struct Renderer::Impl {
  RenderDevice &d;
  Pipeline pipeline{};
  struct Stack {
    Texture atlas{};
    Buffer vertices{}, indices{};
    BindingGroup group{};
    uint32_t count = 0;
  };
  std::map<std::string, Stack> stacks;
  Impl(RenderDevice &device, const std::string &dir) : d(device) {
    PipelineDesc p;
    p.vertex = shader(dir, "vs", d.backend());
    p.pixel = shader(dir, "ps", d.backend());
    p.colors = {Format::RGBA16Float};
    p.depth = Format::Depth32;
    p.constants = sizeof(Constants);
    p.stride = sizeof(Vertex);
    p.attributes = {{"POSITION", 0, 0, offsetof(Vertex, position), VertexFormat::Float3},
                    {"NORMAL", 0, 1, offsetof(Vertex, normal), VertexFormat::Float3},
                    {"COLOR", 0, 2, offsetof(Vertex, color), VertexFormat::Float4},
                    {"TEXCOORD", 0, 3, offsetof(Vertex, uv), VertexFormat::Float2}};
    p.bindings = {{0, BindingType::Texture}, {8, BindingType::Sampler, {Filter::Nearest, Address::Clamp}}};
    p.name = "2.5D sprite stack";
    pipeline = d.createPipeline(p);
  }
  void release(Stack &s) {
    if (s.group)
      d.destroy(s.group);
    if (s.atlas)
      d.destroy(s.atlas);
    if (s.vertices)
      d.destroy(s.vertices);
    if (s.indices)
      d.destroy(s.indices);
    s = {};
  }
  ~Impl() {
    d.graphicsQueue().waitIdle();
    for (auto &[_, s] : stacks)
      release(s);
    if (pipeline)
      d.destroy(pipeline);
  }
};
Renderer::Renderer(RenderDevice &d, const std::string &dir) : impl(std::make_unique<Impl>(d, dir)) {}
Renderer::~Renderer() = default;
bool Renderer::has(const std::string &key) const { return impl->stacks.contains(key); }
size_t Renderer::count() const { return impl->stacks.size(); }
void Renderer::upload(const std::string &key, const Slices &s) {
  if (s.layers <= 0 || s.rgba.size() != size_t(s.width) * s.depth * s.layers * 4)
    throw std::invalid_argument("2.5D：切片数据无效");
  // Layers in a near-square grid of cells.
  int columns = std::max(1, int(std::ceil(std::sqrt(double(s.layers) * s.depth / s.width))));
  columns = std::min(columns, s.layers);
  int rows = (s.layers + columns - 1) / columns;
  uint32_t w = uint32_t(s.width * columns), h = uint32_t(s.depth * rows);
  if (w > 16384 || h > 16384)
    throw std::invalid_argument("2.5D：切片贴图过大，请增大切片厚度或降低最大分辨率");
  std::vector<uint8_t> atlas(size_t(w) * h * 4, 0);
  std::vector<Vertex> vertices;
  std::vector<uint32_t> indices;
  for (int k = 0; k < s.layers; ++k) {
    int cx = (k % columns) * s.width, cy = (k / columns) * s.depth;
    auto src = s.layer(k);
    for (int r = 0; r < s.depth; ++r)
      std::copy_n(src + size_t(r) * s.width * 4, size_t(s.width) * 4, atlas.data() + (size_t(cy + r) * w + cx) * 4);
    // Layer position along the slicing axis, and the extent of its rows.
    float y = s.origin.y + (k + .5f) * s.voxel, x0 = s.origin.x, x1 = s.origin.x + s.width * s.voxel,
          z0 = s.origin.z, z1 = s.origin.z + s.depth * s.voxel;
    float u0 = float(cx) / w, u1 = float(cx + s.width) / w, v0 = float(cy) / h, v1 = float(cy + s.depth) / h;
    float f = s.layers > 1 ? float(k) / float(s.layers - 1) : 1.f;   // 0 bottom .. 1 top, shaded in the shader
    uint32_t base = uint32_t(vertices.size());
    for (auto [px, pz, u, v] : {std::array<float, 4>{x0, z0, u0, v0}, {x1, z0, u1, v0}, {x1, z1, u1, v1}, {x0, z1, u0, v1}}) {
      Vertex vertex;
      // Top-down: horizontal quad at height y. Side: vertical quad at depth y, rows up the y axis.
      vertex.position = s.side ? Vec3{px, pz, y} : Vec3{px, y, pz};
      vertex.normal = s.side ? Vec3{0, 0, -1} : Vec3{0, -1, 0};
      vertex.color = {f, f, f, 1};
      vertex.uv = {u, v};
      vertices.push_back(vertex);
    }
    indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
  }
  Impl::Stack stack;
  try {
    stack.atlas = impl->d.createTexture({w, h, 1, 1, Format::RGBA8Srgb, TextureUsage::Sampled, "2.5D slices " + key},
                                        bytes(atlas));
    stack.vertices = impl->d.createBuffer({vertices.size() * sizeof(Vertex), BufferUsage::Vertex, Memory::DeviceLocal, "2.5D quads"},
                                          bytes(vertices));
    stack.indices = impl->d.createBuffer({indices.size() * 4, BufferUsage::Index, Memory::DeviceLocal, "2.5D quad indices"},
                                         bytes(indices));
    Binding binding{0, stack.atlas};
    stack.group = impl->d.createBindings(impl->pipeline, std::span(&binding, 1));
    stack.count = uint32_t(indices.size());
  } catch (...) {
    impl->release(stack);
    throw;
  }
  auto old = impl->stacks.find(key);
  if (old != impl->stacks.end()) {
    impl->d.graphicsQueue().waitIdle();
    impl->release(old->second);
  }
  impl->stacks[key] = stack;
}
void Renderer::retain(const std::set<std::string> &keys) {
  bool waited = false;
  for (auto i = impl->stacks.begin(); i != impl->stacks.end();) {
    if (keys.contains(i->first)) {
      ++i;
      continue;
    }
    if (!waited)
      impl->d.graphicsQueue().waitIdle(), waited = true;
    impl->release(i->second);
    i = impl->stacks.erase(i);
  }
}
void Renderer::prepare(GraphicsCommandList &c) {
  for (auto &[_, s] : impl->stacks) {
    c.transition(s.atlas, ResourceState::ShaderRead);
    c.transition(s.vertices, BufferState::Vertex);
    c.transition(s.indices, BufferState::Index);
  }
}
void Renderer::draw(GraphicsCommandList &c, const float *vp, const std::string &key, Vec3 position, float yaw, float scale,
                    float shade) {
  auto found = impl->stacks.find(key);
  if (found == impl->stacks.end() || !found->second.count)
    return;
  Constants k{};
  std::copy(vp, vp + 16, k.mvp);
  k.place[0] = position.x, k.place[1] = position.y, k.place[2] = position.z, k.place[3] = yaw;
  k.params[0] = scale, k.params[1] = shade;
  c.setPipeline(impl->pipeline);
  c.setBindings(found->second.group);
  c.setConstants(std::as_bytes(std::span(&k, 1)));
  c.setVertexBuffer(found->second.vertices, sizeof(Vertex));
  c.setIndexBuffer(found->second.indices);
  c.drawIndexed(found->second.count);
}
} // namespace rme::stack
