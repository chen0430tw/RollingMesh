#pragma once
#include "rme/math/Vec.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
namespace rme::editor {
struct PrimitiveName {
  const char *file, *label;
};
inline constexpr std::array<PrimitiveName, 6> primitiveNames{{{"Cube", "立方体"},
                                                              {"Pyramid", "角锥"},
                                                              {"Cone", "圆锥"},
                                                              {"Cylinder", "圆柱"},
                                                              {"Sphere", "球体"},
                                                              {"Plane", "平面"}}};
// OBJ text with outward normals and counter-clockwise faces, resting on y=0.
// Texture coordinates are written unless the first released form, without them, is requested.
// imageAspect > 0 makes an upright picture board of that width / height instead.
inline std::string primitiveObj(size_t type, bool textured = true,
                                float imageAspect = 0) {
  if (type >= primitiveNames.size())
    throw std::invalid_argument("未知的基本体");
  using Uv = std::pair<float, float>;
  std::ostringstream vertices, normals, coordinates, faces;
  size_t points = 0, directions = 0;
  // Convex shapes only: faces are oriented away from the shape's centre.
  auto face = [&](std::vector<Vec3> p, Vec3 centre, std::vector<Vec3> smooth,
                  std::vector<Uv> uv = {}) {
    auto flat = normalize(cross(p[1] - p[0], p[2] - p[0]));
    if (dot(flat, p[0] - centre) < 0) {
      p = {p.rbegin(), p.rend()};
      smooth = {smooth.rbegin(), smooth.rend()};
      uv = {uv.rbegin(), uv.rend()};
      flat = flat * -1.f;
    }
    if (uv.empty()) {
      // Upright and unmirrored as seen from outside, filling 0..1.
      Vec3 up = std::abs(flat.y) > .99f ? Vec3{0, 0, flat.y > 0 ? -1.f : 1.f}
                                        : Vec3{0, 1, 0};
      auto right = normalize(cross(up, flat));
      up = cross(flat, right);
      float u0 = INFINITY, u1 = -INFINITY, v0 = INFINITY, v1 = -INFINITY;
      for (auto &q : p) {
        float u = dot(q, right), v = dot(q, up);
        uv.push_back({u, v});
        u0 = std::min(u0, u), u1 = std::max(u1, u);
        v0 = std::min(v0, v), v1 = std::max(v1, v);
      }
      for (auto &q : uv)
        q = {(q.first - u0) / (u1 - u0), (q.second - v0) / (v1 - v0)};
    }
    faces << 'f';
    for (size_t i = 0; i < p.size(); ++i) {
      auto n = smooth.empty() ? flat : smooth[i];
      vertices << "v " << p[i].x << ' ' << p[i].y << ' ' << p[i].z << '\n';
      normals << "vn " << n.x << ' ' << n.y << ' ' << n.z << '\n';
      // Images are sampled top-down by the engine.
      coordinates << "vt " << uv[i].first << ' ' << 1 - uv[i].second << '\n';
      ++points;
      if (textured)
        faces << ' ' << points << '/' << points << '/' << ++directions;
      else
        faces << ' ' << points << "//" << ++directions;
    }
    faces << '\n';
  };
  auto box = [&](float half, float height, float depth) {
    const Vec3 c{0, height / 2, 0};
    auto v = [&](int x, int y, int z) {
      return Vec3{x ? half : -half, y ? height : 0, z ? depth : -depth};
    };
    for (int s = 0; s < 2; ++s) {
      face({v(s, 0, 0), v(s, 1, 0), v(s, 1, 1), v(s, 0, 1)}, c, {});
      face({v(0, s, 0), v(1, s, 0), v(1, s, 1), v(0, s, 1)}, c, {});
      face({v(0, 0, s), v(1, 0, s), v(1, 1, s), v(0, 1, s)}, c, {});
    }
  };
  constexpr int segments = 32, rings = 16;
  constexpr float pi = 3.14159265f;
  auto ring = [&](int i, float y, float radius = 1) {
    float a = 2 * pi * float(i % segments) / segments;
    return Vec3{radius * std::cos(a), y, radius * std::sin(a)};
  };
  auto cap = [&](float y, Vec3 centre) {
    std::vector<Vec3> p;
    for (int i = 0; i < segments; ++i)
      p.push_back(ring(i, y));
    face(std::move(p), centre, {});
  };
  auto around = [&](float i) { return 1 - i / segments; };
  if (imageAspect > 0)
    box(imageAspect, 2, .02f);
  else switch (type) {
  case 0: box(1, 2, 1); break;
  case 1: {
    const Vec3 c{0, .5f, 0}, top{0, 2, 0};
    const Vec3 b[]{{-1, 0, -1}, {1, 0, -1}, {1, 0, 1}, {-1, 0, 1}};
    face({b[0], b[1], b[2], b[3]}, c, {});
    for (int i = 0; i < 4; ++i)
      face({b[i], b[(i + 1) % 4], top}, c, {});
    break;
  }
  case 2: {
    const Vec3 c{0, .5f, 0};
    cap(0, c);
    auto normal = [&](float i) {
      float a = 2 * pi * i / segments;
      return normalize(Vec3{2 * std::cos(a), 1, 2 * std::sin(a)});
    };
    for (int i = 0; i < segments; ++i)
      face({ring(i, 0), ring(i + 1, 0), {0, 2, 0}}, c,
           {normal(float(i)), normal(i + 1.f), normal(i + .5f)},
           {{around(float(i)), 0.f}, {around(i + 1.f), 0.f}, {around(i + .5f), 1.f}});
    break;
  }
  case 3: {
    const Vec3 c{0, 1, 0};
    cap(0, c);
    cap(2, c);
    for (int i = 0; i < segments; ++i)
      face({ring(i, 0), ring(i + 1, 0), ring(i + 1, 2), ring(i, 2)}, c,
           {ring(i, 0), ring(i + 1, 0), ring(i + 1, 0), ring(i, 0)},
           {{around(float(i)), 0.f}, {around(i + 1.f), 0.f}, {around(i + 1.f), 1.f}, {around(float(i)), 1.f}});
    break;
  }
  case 4: {
    const Vec3 c{0, 1, 0};
    auto at = [&](int i, int j) {
      float b = pi * float(j) / rings;
      return ring(i, 1 - std::cos(b), j == 0 || j == rings ? 0 : std::sin(b));
    };
    for (int j = 0; j < rings; ++j)
      for (int i = 0; i < segments; ++i) {
        std::vector<Vec3> p;
        std::vector<Uv> uv;
        auto add = [&](int a, int b, float shift = 0) {
          p.push_back(at(a, b));
          uv.push_back({around(a + shift), float(b) / rings});
        };
        if (j == 0)
          add(i, 0, .5f), add(i, 1), add(i + 1, 1);
        else if (j == rings - 1)
          add(i, j), add(i + 1, j), add(i, rings, .5f);
        else
          add(i, j), add(i + 1, j), add(i + 1, j + 1), add(i, j + 1);
        std::vector<Vec3> n;
        for (auto &v : p)
          n.push_back(normalize(v - c));
        face(std::move(p), c, std::move(n), std::move(uv));
      }
    break;
  }
  case 5: box(1, .02f, 1); break;
  }
  return "# RollingMesh Studio primitive\n" + vertices.str() + normals.str() +
         (textured ? coordinates.str() : "") + faces.str();
}
} // namespace rme::editor
