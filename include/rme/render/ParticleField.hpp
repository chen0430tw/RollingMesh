#pragma once
#include "rme/physics/TriangleSurface.hpp"
#include "rme/render/FrameGraph.hpp"
#include "rme/render/SceneLighting.hpp"
#include "rme/rhi/RenderDevice.hpp"
#include <algorithm>
#include <span>
namespace rme::rs {
struct Medium {
  bool enabled = false;
  uint64_t target = 0;
  float density = 1, ior = 1.45f, scattering = .4f, anisotropy = .2f,
        kernel = .3f, coupling = 0, roughness = .1f;
  std::array<float, 3> absorption{.15f, .05f, .02f};
  uint32_t steps = 32;
  void validate() const {
    auto r = [](float x, float a, float b) {
      if (!std::isfinite(x) || x < a || x > b)
        throw std::invalid_argument("Medium parameter out of range");
    };
    r(density, 0, 20);
    r(ior, 1, 2.5);
    r(scattering, 0, 10);
    r(anisotropy, -.9f, .9f);
    r(kernel, .02f, 1);
    r(coupling, 0, 10);
    r(roughness, 0, 1);
    for (auto x : absorption)
      r(x, 0, 20);
    if (steps < 16 || steps > 64 || (enabled && !target))
      throw std::invalid_argument(
          "Select a mesh for DPFMS; steps must be 16..64");
  }
};
inline float transmittance(float coefficient, float distance) {
  if (coefficient < 0 || distance < 0)
    throw std::invalid_argument("negative optical path");
  return std::exp(-coefficient * distance);
}
inline std::optional<Vec3> refract(Vec3 incident, Vec3 normal, float eta) {
  incident = normalize(incident);
  normal = normalize(normal);
  float c = dot(normal, incident), k = 1 - eta * eta * (1 - c * c);
  if (k < 0)
    return {};
  return incident * eta - normal * (eta * c + std::sqrt(k));
}
inline float dielectricFresnel(float cosine, float etaI, float etaT) {
  if (etaI <= 0 || etaT <= 0 || !std::isfinite(etaI) || !std::isfinite(etaT) ||
      !std::isfinite(cosine))
    throw std::invalid_argument("invalid dielectric");
  if (etaI == etaT)
    return 0;
  double c = std::clamp(double(std::abs(cosine)), 0., 1.);
  double sinT = double(etaI) * etaI / (double(etaT) * etaT) * (1 - c * c);
  if (sinT >= 1)
    return 1;
  double ct = std::sqrt(1 - sinT),
         s = (etaI * c - etaT * ct) / (etaI * c + etaT * ct),
         p = (etaT * c - etaI * ct) / (etaT * c + etaI * ct);
  return float((s * s + p * p) * .5);
}
struct Cloud {
  struct Sample {
    std::array<uint32_t, 3> triangle{}, neighbor{};
    float u = 0, v = 0, mass = 0;
    physics::tmamts::Metric rest;
  };
  struct Particle {
    std::array<float, 4> position{}, shape{};
  };
  std::vector<Sample> samples;
  std::array<Particle, 64> particles{};
  Vec3 minimum{}, maximum{};
  float strain = 0, curvature = 0, areaRatio = 1;
  void reset(std::span<const Vertex>, std::span<const uint32_t>);
  void update(std::span<const Vertex>);
  float density(Vec3, float radius) const;
};
class Volume {
  struct Impl;
  std::unique_ptr<Impl> impl;

public:
  Volume(rhi::RenderDevice &, const std::string &);
  ~Volume();
  void mesh(std::span<const Vertex>, std::span<const uint32_t>);
  const Cloud &cloud() const;
  void prepare(rhi::GraphicsCommandList &, const Medium &, const Lighting &,
               const float *vp, Vec3 eye, std::span<const Vertex>);
  FrameGraph::Resource addPass(FrameGraph &, FrameGraph::Resource, rhi::Texture,
                               FrameGraph::Resource, rhi::Texture,
                               rhi::Texture);
  void discardBindings();
  void submitted(uint64_t);
};
} // namespace rme::rs
