#include "rme/render/ParticleField.hpp"
#include "rme/rhi/UploadRing.hpp"
#include <algorithm>
#include <fstream>
#include <map>
#include <numbers>
#include <tuple>
namespace rme::rs {
using namespace rhi;
using physics::tmamts::measure;
namespace {
std::array<Vec3, 3> face(std::span<const Vertex> v, std::array<uint32_t, 3> i) {
  return {v[i[0]].position, v[i[1]].position, v[i[2]].position};
}
uint64_t edge(uint32_t a, uint32_t b) {
  return uint64_t(std::min(a, b)) << 32 | std::max(a, b);
}
float strainOf(const physics::tmamts::Metric &a,
               const physics::tmamts::Metric &b) {
  double det = a.gram[0] * a.gram[3] - a.gram[1] * a.gram[2];
  if (det < 1e-20)
    return 0;
  if (!b.nondegenerate)
    return 5;
  double trace = (a.gram[3] * b.gram[0] + a.gram[0] * b.gram[3] -
                  a.gram[1] * b.gram[2] - a.gram[2] * b.gram[1]) /
                 det;
  double determinant = (b.gram[0] * b.gram[3] - b.gram[1] * b.gram[2]) / det;
  double disc = std::sqrt(std::max(0., trace * trace - 4 * determinant));
  return float(std::min(
      5.,
      std::max(std::abs(.5 * std::log(std::max(1e-10, (trace + disc) * .5))),
               std::abs(.5 * std::log(std::max(1e-10, (trace - disc) * .5))))));
}
void inverse(const float *m, float *out) {
  double a[4][8]{};
  for (int r = 0; r < 4; ++r) {
    for (int c = 0; c < 4; ++c)
      a[r][c] = m[c * 4 + r];
    a[r][r + 4] = 1;
  }
  for (int c = 0; c < 4; ++c) {
    int pivot = c;
    for (int r = c + 1; r < 4; ++r)
      if (std::abs(a[r][c]) > std::abs(a[pivot][c]))
        pivot = r;
    if (std::abs(a[pivot][c]) < 1e-15)
      throw std::runtime_error("singular view projection");
    for (int j = 0; j < 8; ++j)
      std::swap(a[c][j], a[pivot][j]);
    double s = a[c][c];
    for (auto &x : a[c])
      x /= s;
    for (int r = 0; r < 4; ++r)
      if (r != c) {
        double x = a[r][c];
        for (int j = 0; j < 8; ++j)
          a[r][j] -= a[c][j] * x;
      }
  }
  for (int r = 0; r < 4; ++r)
    for (int c = 0; c < 4; ++c)
      out[c * 4 + r] = float(a[r][c + 4]);
}
struct Data {
  float vp[16], inv[16];
  std::array<float, 4> eye, minimum, maximum, optics, config, absorption,
      metrics;
  LightData lighting;
  std::array<Cloud::Particle, 64> particles;
};
std::vector<uint8_t> shader(const std::string &dir, const char *name,
                            const char *stage, Backend b) {
  std::ifstream f(dir + "/" + name + "." + stage +
                      (b == Backend::Vulkan ? ".vk" : ".dx"),
                  std::ios::binary);
  if (!f)
    throw std::runtime_error("missing volume shader");
  return {std::istreambuf_iterator<char>(f), {}};
}
} // namespace
void Cloud::reset(std::span<const Vertex> v, std::span<const uint32_t> idx) {
  if (v.empty() || idx.empty() || idx.size() % 3)
    throw std::invalid_argument("DPFMS requires a triangle mesh");
  std::vector<double> cdf;
  double total = 0;
  for (size_t i = 0; i < idx.size(); i += 3) {
    if (idx[i] >= v.size() || idx[i + 1] >= v.size() || idx[i + 2] >= v.size())
      throw std::invalid_argument("DPFMS invalid index");
    total += measure(face(v, {idx[i], idx[i + 1], idx[i + 2]})).area;
    cdf.push_back(total);
  }
  if (total < 1e-10)
    throw std::invalid_argument("DPFMS mesh has zero area");
  samples.clear();
  std::map<uint64_t, std::vector<size_t>> wanted;
  for (size_t i = 0; i < 64; ++i) {
    size_t f = std::lower_bound(cdf.begin(), cdf.end(), total * (i + .5) / 64) -
               cdf.begin();
    Sample s;
    s.triangle = {idx[f * 3], idx[f * 3 + 1], idx[f * 3 + 2]};
    s.neighbor = s.triangle;
    float t = std::sqrt(float(std::fmod((i + .5) * .61803398875, 1.)));
    s.u = 1 - t;
    s.v = t * float(std::fmod((i + .5) * .41421356237, 1.));
    s.mass = float(total / 64) * .04f;
    s.rest = measure(face(v, s.triangle));
    samples.push_back(s);
    for (int e = 0; e < 3; ++e)
      wanted[edge(s.triangle[e], s.triangle[(e + 1) % 3])].push_back(i);
  }
  for (size_t i = 0; i < idx.size(); i += 3)
    for (int e = 0; e < 3; ++e)
      if (auto it = wanted.find(edge(idx[i + e], idx[i + (e + 1) % 3]));
          it != wanted.end())
        for (auto s : it->second) {
          std::array<uint32_t, 3> t{idx[i], idx[i + 1], idx[i + 2]};
          if (t != samples[s].triangle)
            samples[s].neighbor = t;
        }
  update(v);
}
void Cloud::update(std::span<const Vertex> v) {
  if (samples.empty())
    throw std::logic_error("DPFMS cloud not initialized");
  minimum = {INFINITY, INFINITY, INFINITY};
  maximum = {-INFINITY, -INFINITY, -INFINITY};
  for (auto &p : v) {
    for (float x : {p.position.x, p.position.y, p.position.z})
      if (!std::isfinite(x))
        throw std::invalid_argument("nonfinite DPFMS vertex");
    minimum = {std::min(minimum.x, p.position.x),
               std::min(minimum.y, p.position.y),
               std::min(minimum.z, p.position.z)};
    maximum = {std::max(maximum.x, p.position.x),
               std::max(maximum.y, p.position.y),
               std::max(maximum.z, p.position.z)};
  }
  strain = curvature = areaRatio = 0;
  for (size_t i = 0; i < samples.size(); ++i) {
    auto &s = samples[i];
    for (auto j : s.triangle)
      if (j >= v.size())
        throw std::invalid_argument("DPFMS topology changed");
    auto t = face(v, s.triangle);
    auto m = measure(t);
    auto n = measure(face(v, s.neighbor));
    float eps = strainOf(s.rest, m),
          k = m.nondegenerate && n.nondegenerate
                  ? std::acos(std::clamp(dot(m.normal, n.normal), -1.f, 1.f)) /
                        std::numbers::pi_v<float>
                  : 0;
    auto p = t[0] * s.u + t[1] * s.v + t[2] * (1 - s.u - s.v);
    particles[i].position = {p.x, p.y, p.z, s.mass};
    particles[i].shape = {eps, k, float(m.area / std::max(s.rest.area, 1e-20)),
                          0};
    strain += eps / 64;
    curvature += k / 64;
    areaRatio += particles[i].shape[2] / 64;
  }
}
float Cloud::density(Vec3 p, float h) const {
  if (h <= 0)
    return 0;
  float d = 0;
  for (auto &s : particles) {
    auto q = p - Vec3{s.position[0], s.position[1], s.position[2]};
    float r = dot(q, q) / (h * h);
    if (r < 1)
      d += s.position[3] * 315 / (64 * std::numbers::pi_v<float> * h * h * h) *
           float(std::pow(1 - r, 3));
  }
  return d;
}
struct Volume::Impl {
  RenderDevice &d;
  Cloud cloud;
  UploadRing ring;
  Buffer field;
  Pipeline compute, render;
  Data data{};
  UploadRing::Allocation upload{};
  bool prepared = false;
  std::map<uint64_t, BindingGroup> computeGroups;
  std::map<std::tuple<uint64_t, uint64_t, uint64_t>, BindingGroup> groups;
  Impl(RenderDevice &dev, const std::string &dir) : d(dev), ring(dev, 16384) {
    field = d.createBuffer({32 * 32 * 32 * 16, BufferUsage::Storage,
                            Memory::DeviceLocal, "DPFMS density field"});
    PipelineDesc p;
    p.compute = shader(dir, "spectrum_field", "cs", d.backend());
    p.bindings = {{4, BindingType::UniformBuffer},
                  {6, BindingType::StorageBufferWrite}};
    compute = d.createPipeline(p);
    p = {};
    p.vertex = shader(dir, "spectrum_volume", "vs", d.backend());
    p.pixel = shader(dir, "spectrum_volume", "ps", d.backend());
    p.colors = {Format::RGBA8};
    p.depthTest = p.depthWrite = false;
    p.bindings = {{0, BindingType::Texture},
                  {2, BindingType::Texture},
                  {4, BindingType::UniformBuffer},
                  {6, BindingType::StorageBufferRead},
                  {8, BindingType::Sampler, {Filter::Linear, Address::Clamp}}};
    render = d.createPipeline(p);
  }
  ~Impl() {
    d.graphicsQueue().waitIdle();
    for (auto &[_, g] : groups)
      d.destroy(g);
    for (auto &[_, g] : computeGroups)
      d.destroy(g);
    d.destroy(render);
    d.destroy(compute);
    d.destroy(field);
  }
};
Volume::Volume(RenderDevice &d, const std::string &dir)
    : impl(std::make_unique<Impl>(d, dir)) {}
Volume::~Volume() = default;
void Volume::mesh(std::span<const Vertex> v, std::span<const uint32_t> i) {
  impl->cloud.reset(v, i);
}
const Cloud &Volume::cloud() const { return impl->cloud; }
void Volume::prepare(GraphicsCommandList &c, const Medium &m, const Lighting &l,
                     const float *vp, Vec3 eye, std::span<const Vertex> v) {
  m.validate();
  auto &p = *impl;
  p.cloud.update(v);
  auto &cloud = p.cloud;
  auto &data = p.data;
  std::copy(vp, vp + 16, data.vp);
  inverse(vp, data.inv);
  float h = m.kernel * std::max({cloud.maximum.x - cloud.minimum.x,
                                 cloud.maximum.y - cloud.minimum.y,
                                 cloud.maximum.z - cloud.minimum.z, .1f});
  auto lo = cloud.minimum - Vec3{h, h, h}, hi = cloud.maximum + Vec3{h, h, h};
  data.eye = {eye.x, eye.y, eye.z, 0};
  data.minimum = {lo.x, lo.y, lo.z, 0};
  data.maximum = {hi.x, hi.y, hi.z, 0};
  data.optics = {m.density, m.ior, m.scattering, m.anisotropy};
  data.config = {h, 64, float(m.steps), m.roughness};
  data.absorption = {m.absorption[0], m.absorption[1], m.absorption[2],
                     m.coupling};
  data.metrics = {cloud.strain, cloud.curvature, cloud.areaRatio, 0};
  data.lighting = l.data();
  data.particles = cloud.particles;
  p.ring.begin();
  p.prepared = true;
  p.upload = p.ring.upload(bytes(data), 256);
  c.transition(p.upload.buffer, BufferState::UniformRead);
  auto &group = p.computeGroups[p.upload.buffer.value];
  if (!group) {
    Binding b[]{{4, {}, p.upload.buffer, p.upload.offset, sizeof(Data)},
                {6, {}, p.field, 0, 32 * 32 * 32 * 16, 16}};
    group = p.d.createBindings(p.compute, b);
  }
  c.transition(p.field, BufferState::StorageReadWrite);
  c.setPipeline(p.compute);
  c.setBindings(group);
  c.dispatch(8, 8, 8);
  c.transition(p.field, BufferState::ShaderRead);
}
FrameGraph::Resource Volume::addPass(FrameGraph &g, FrameGraph::Resource input,
                                     Texture source, FrameGraph::Resource depth,
                                     Texture z, Texture target) {
  auto &p = *impl;
  auto key = std::make_tuple(p.upload.buffer.value, source.value, z.value);
  auto &group = p.groups[key];
  if (!group) {
    Binding b[]{{0, source},
                {2, z},
                {4, {}, p.upload.buffer, p.upload.offset, sizeof(Data)},
                {6, {}, p.field, 0, 32 * 32 * 32 * 16, 16}};
    group = p.d.createBindings(p.render, b);
  }
  auto output = g.importTexture("DPFMS optical output", target);
  g.addPass("DPFMS refraction and single scattering",
            {FrameGraph::read(input),
             FrameGraph::read(depth, ResourceState::DepthRead),
             FrameGraph::write(output)},
            [this, group, target](CommandList &base) {
              auto &c = static_cast<GraphicsCommandList &>(base);
              Rendering r;
              r.colors = {{target}};
              c.beginRendering(r);
              c.setPipeline(impl->render);
              c.setBindings(group);
              c.draw(3);
              c.endRendering();
            });
  return output;
}
void Volume::discardBindings() {
  for (auto &[_, g] : impl->groups)
    impl->d.destroy(g);
  impl->groups.clear();
}
void Volume::submitted(uint64_t ticket) {
  if (impl->prepared) {
    impl->ring.submitted(ticket);
    impl->prepared = false;
  }
}
} // namespace rme::rs
