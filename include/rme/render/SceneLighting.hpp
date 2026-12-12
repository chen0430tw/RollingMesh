#pragma once
#include "rme/math/Vec.hpp"
#include <array>
#include <cmath>
#include <stdexcept>
#include <vector>
namespace rme::rs {
struct Light {
  bool enabled = true, directional = false;
  Vec3 position{2, 3, 2}, direction{.35f, .55f, .45f};
  std::array<float, 3> color{1, .95f, .85f};
  float intensity = 30, range = 15;
  void validate() const {
    auto check = [](float x, float a, float b) {
      if (!std::isfinite(x) || x < a || x > b)
        throw std::invalid_argument("Light parameter out of range");
    };
    for (float x : {position.x, position.y, position.z})
      check(x, -10000, 10000);
    for (float x : {direction.x, direction.y, direction.z})
      check(x, -1e4f, 1e4f);
    for (float x : color)
      check(x, 0, 1);
    check(intensity, 0, 10000);
    check(range, .01f, 10000);
    if (directional && dot(direction, direction) < 1e-8f)
      throw std::invalid_argument("Light direction cannot be zero");
  }
};
struct LightData {
  std::array<float, 4> counts{};
  struct Record {
    std::array<float, 4> position{}, direction{}, color{};
  };
  std::array<Record, 8> lights{};
};
static_assert(sizeof(LightData) == 400);
struct Lighting {
  float ambient = .12f;
  std::vector<Light> lights;
  // RollingAnime 色指定 for cel shading, packed for the shader (both 0 = the plain toon look):
  // toonShade = shadow colour as 8-bit r + g*256 + b*65536, toonShape = border and highlight.
  float toonShade = 0, toonShape = 0;
  Lighting() {
    Light sun;
    sun.directional = true;
    sun.intensity = 2;
    lights.push_back(sun);
  }
  void validate() const {
    if (!std::isfinite(ambient) || ambient < 0 || ambient > 2 ||
        lights.size() > 8)
      throw std::invalid_argument(
          "Lighting supports ambient 0..2 and at most eight lights");
    for (auto &l : lights)
      l.validate();
  }
  LightData data() const {
    validate();
    LightData d;
    d.counts = {float(lights.size()), ambient, toonShade, toonShape};
    for (size_t i = 0; i < lights.size(); ++i) {
      auto &l = lights[i];
      auto &r = d.lights[i];
      r.position = {l.position.x, l.position.y, l.position.z,
                    l.directional ? 1.f : 0.f};
      auto n = normalize(l.direction);
      r.direction = {n.x, n.y, n.z, l.range};
      r.color = {l.color[0], l.color[1], l.color[2],
                 l.enabled ? l.intensity : 0};
    }
    return d;
  }
};
} // namespace rme::rs
