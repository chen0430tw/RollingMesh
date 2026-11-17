#include "rme/render/ParticleField.hpp"
#include <iostream>
#include <stdexcept>
using namespace rme;
using namespace rme::rs;
void check(bool b, const char *m) {
  if (!b)
    throw std::runtime_error(m);
  std::cout << "PASS " << m << '\n';
}
int main() {
  try {
    check(std::abs(dielectricFresnel(1, 1, 1.5f) - .04f) < 1e-6,
          "dielectric Fresnel normal incidence reference");
    check(dielectricFresnel(.01f, 1, 1) == 0,
          "equal refractive indices remain reflection-free at grazing angles");
    check(dielectricFresnel(.2f, 1.5f, 1) == 1,
          "Fresnel total internal reflection has unit reflectance");
    check(std::abs(transmittance(2, .5f) - std::exp(-1.f)) < 1e-6,
          "Beer Lambert reference path");
    check(std::abs(transmittance(2, .3f) * transmittance(2, .7f) -
                   transmittance(2, 1)) < 1e-6,
          "transmittance segment composition");
    auto direction = refract({.6f, 0, -.8f}, {0, 0, 1}, 1 / 1.5f);
    check(direction && std::abs(direction->x - .4f) < 1e-6,
          "Snell refraction into dielectric");
    check(!refract({.9f, 0, -std::sqrt(.19f)}, {0, 0, 1}, 1.5f),
          "total internal reflection detected");
    std::vector<Vertex> v(4);
    v[0].position = {0, 0, 0};
    v[1].position = {1, 0, 0};
    v[2].position = {0, 1, 0};
    v[3].position = {1, 1, 0};
    std::vector<uint32_t> idx{0, 1, 2, 1, 3, 2};
    Cloud cloud;
    cloud.reset(v, idx);
    check(cloud.samples.size() == 64 && std::abs(cloud.areaRatio - 1) < 1e-5 &&
              cloud.strain < 1e-5,
          "surface-area sampling and identity TM metric");
    check(cloud.curvature < 1e-5,
          "planar adjacency has zero dihedral curvature");
    check(cloud.density({.5f, .5f, 0}, .4f) > 0 &&
              cloud.density({50, 50, 0}, .4f) == 0,
          "normalized particle kernel has compact support");
    for (auto &p : v)
      p.position = p.position + Vec3{2, 3, 4};
    cloud.update(v);
    check(cloud.strain < 1e-5 && std::abs(cloud.areaRatio - 1) < 1e-5,
          "rigid translation does not create strain");
    for (auto &p : v)
      p.position.x *= 2;
    cloud.update(v);
    check(std::abs(cloud.areaRatio - 2) < 1e-4 &&
              std::abs(cloud.strain - std::log(2.f)) < 1e-4,
          "anisotropic stretch drives TM principal strain and area");
    v[3].position.z += 1;
    cloud.update(v);
    check(cloud.curvature > .1f,
          "folded adjacent triangles produce bending signal");
    for (auto &p : v)
      p.position = {};
    cloud.update(v);
    check(cloud.strain == 5 && cloud.areaRatio == 0,
          "collapsed faces have bounded maximum strain without NaNs");
    Lighting lights;
    lights.lights.clear();
    check(lights.data().counts[0] == 0, "zero-light scene is representable");
    Light p;
    p.intensity = 50;
    lights.lights.push_back(p);
    check(lights.data().lights[0].color[3] == 50,
          "point intensity reaches GPU layout");
    bool rejected = false;
    lights.lights[0].range = 0;
    try {
      lights.validate();
    } catch (...) {
      rejected = true;
    }
    check(rejected, "invalid light range rejected");
    Medium m;
    m.enabled = true;
    m.target = 42;
    m.coupling = 3;
    m.validate();
    check(sizeof(LightData) == 400, "shared GPU light layout stable");
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
