#include "rme/anime/Cel.hpp"
#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <stdexcept>

namespace rme::anime {
namespace {
// Straight-alpha "src over dst" for one pixel; coverage scales the source alpha.
void blend(uint8_t *d, const uint8_t *s, float coverage = 1) {
  float sa = s[3] / 255.f * coverage;
  if (sa <= 0)
    return;
  float da = d[3] / 255.f, oa = sa + da * (1 - sa);
  for (int c = 0; c < 3; ++c) {
    float v = (s[c] * sa + d[c] * da * (1 - sa)) / std::max(oa, 1e-6f);
    d[c] = uint8_t(std::clamp(v + .5f, 0.f, 255.f));
  }
  d[3] = uint8_t(std::clamp(oa * 255 + .5f, 0.f, 255.f));
}
bool sameColor(const uint8_t *a, const Color &b, int tolerance) {
  return std::abs(a[0] - b[0]) <= tolerance && std::abs(a[1] - b[1]) <= tolerance &&
         std::abs(a[2] - b[2]) <= tolerance && std::abs(a[3] - b[3]) <= tolerance;
}
struct Affine {
  float ax = 1, bx = 0, cx = 0, ay = 0, by = 1, cy = 0; // src = (ax*x + bx*y + cx, ay*x + by*y + cy)
};
// Bilinear sample with premultiplied weights; returns straight RGBA.
bool sample(const Image &img, float x, float y, float out[4]) {
  x -= .5f;
  y -= .5f;
  int x0 = int(std::floor(x)), y0 = int(std::floor(y));
  float fx = x - x0, fy = y - y0;
  float acc[4]{};
  bool any = false;
  for (int j = 0; j < 2; ++j)
    for (int i = 0; i < 2; ++i) {
      int px = x0 + i, py = y0 + j;
      if (px < 0 || py < 0 || px >= img.width || py >= img.height)
        continue;
      float w = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
      auto p = img.at(px, py);
      float a = p[3] / 255.f * w;
      if (a <= 0)
        continue;
      any = true;
      acc[0] += p[0] * a;
      acc[1] += p[1] * a;
      acc[2] += p[2] * a;
      acc[3] += a;
    }
  if (!any || acc[3] <= 1e-5f)
    return false;
  out[0] = acc[0] / acc[3];
  out[1] = acc[1] / acc[3];
  out[2] = acc[2] / acc[3];
  out[3] = acc[3] * 255;
  return true;
}
void blit(Image &out, const Image &src, const Affine &m) {
  if (src.empty())
    return;
  for (int y = 0; y < out.height; ++y)
    for (int x = 0; x < out.width; ++x) {
      float sx = m.ax * (x + .5f) + m.bx * (y + .5f) + m.cx, sy = m.ay * (x + .5f) + m.by * (y + .5f) + m.cy;
      if (sx < -1 || sy < -1 || sx > src.width + 1 || sy > src.height + 1)
        continue;
      float c[4];
      if (!sample(src, sx, sy, c))
        continue;
      uint8_t s[4]{uint8_t(c[0] + .5f), uint8_t(c[1] + .5f), uint8_t(c[2] + .5f),
                   uint8_t(std::min(255.f, c[3] + .5f))};
      blend(out.at(x, y), s);
    }
}
} // namespace

Image::Image(int w, int h, Color fill) : width(w), height(h) {
  if (w <= 0 || h <= 0 || w > 16384 || h > 16384)
    throw std::invalid_argument("image size out of range");
  rgba.resize(size_t(w) * h * 4);
  for (size_t i = 0; i < rgba.size(); i += 4)
    std::copy(fill.begin(), fill.end(), rgba.begin() + std::ptrdiff_t(i));
}

std::vector<StrokePoint> stabilize(const std::vector<StrokePoint> &in, float strength) {
  strength = std::clamp(strength, 0.f, 1.f);
  if (in.size() < 3 || strength <= 0)
    return in;
  float follow = 1 - strength * .9f;
  std::vector<StrokePoint> out;
  out.reserve(in.size() + 1);
  out.push_back(in.front());
  for (size_t i = 1; i < in.size(); ++i) {
    auto &p = out.back();
    out.push_back({p.x + (in[i].x - p.x) * follow, p.y + (in[i].y - p.y) * follow,
                   p.pressure + (in[i].pressure - p.pressure) * follow});
  }
  out.push_back(in.back()); // the line still ends where the pen lifted
  return out;
}

void stroke(Image &img, const std::vector<StrokePoint> &points, const Brush &brush) {
  if (img.empty() || points.empty() || !(brush.size > 0))
    return;
  auto radius = [&](float pressure) {
    return std::max(.35f, brush.size * .5f * (brush.pressureSize ? .15f + .85f * std::clamp(pressure, 0.f, 1.f) : 1.f));
  };
  float maxR = brush.size * .5f + 2;
  float x0 = points[0].x, x1 = x0, y0 = points[0].y, y1 = y0;
  for (auto &p : points) {
    x0 = std::min(x0, p.x), x1 = std::max(x1, p.x), y0 = std::min(y0, p.y), y1 = std::max(y1, p.y);
  }
  int bx0 = std::max(0, int(std::floor(x0 - maxR))), by0 = std::max(0, int(std::floor(y0 - maxR)));
  int bx1 = std::min(img.width - 1, int(std::ceil(x1 + maxR))), by1 = std::min(img.height - 1, int(std::ceil(y1 + maxR)));
  if (bx0 > bx1 || by0 > by1)
    return;
  int bw = bx1 - bx0 + 1, bh = by1 - by0 + 1;
  // Coverage of the whole stroke first, so overlapping dabs do not darken it.
  std::vector<float> cover(size_t(bw) * bh, 0.f);
  auto dab = [&](float cx, float cy, float r) {
    int ix0 = std::max(bx0, int(std::floor(cx - r - 1))), ix1 = std::min(bx1, int(std::ceil(cx + r + 1)));
    int iy0 = std::max(by0, int(std::floor(cy - r - 1))), iy1 = std::min(by1, int(std::ceil(cy + r + 1)));
    for (int y = iy0; y <= iy1; ++y)
      for (int x = ix0; x <= ix1; ++x) {
        float d = std::hypot(x + .5f - cx, y + .5f - cy);
        float c = std::clamp(r + .5f - d, 0.f, 1.f);
        auto &v = cover[size_t(y - by0) * bw + (x - bx0)];
        v = std::max(v, c);
      }
  };
  dab(points[0].x, points[0].y, radius(points[0].pressure));
  for (size_t i = 1; i < points.size(); ++i) {
    auto &a = points[i - 1], &b = points[i];
    float len = std::hypot(b.x - a.x, b.y - a.y);
    float step = std::max(.3f, std::min(radius(a.pressure), radius(b.pressure)) * .3f);
    int n = std::max(1, int(std::ceil(len / step)));
    for (int k = 1; k <= n; ++k) {
      float t = float(k) / n;
      dab(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, radius(a.pressure + (b.pressure - a.pressure) * t));
    }
  }
  for (int y = by0; y <= by1; ++y)
    for (int x = bx0; x <= bx1; ++x) {
      float c = cover[size_t(y - by0) * bw + (x - bx0)];
      if (c <= 0)
        continue;
      auto p = img.at(x, y);
      if (brush.erase)
        p[3] = uint8_t(std::clamp(p[3] * (1 - c) + .5f, 0.f, 255.f));
      else
        blend(p, brush.color.data(), c);
    }
}

Color pick(const Image &img, int x, int y) {
  if (x < 0 || y < 0 || x >= img.width || y >= img.height)
    return {0, 0, 0, 0};
  auto p = img.at(x, y);
  return {p[0], p[1], p[2], p[3]};
}

size_t fill(Image &img, int sx, int sy, Color color, const FillOptions &o) {
  if (sx < 0 || sy < 0 || sx >= img.width || sy >= img.height)
    return 0;
  const int w = img.width, h = img.height;
  const size_t n = size_t(w) * h;
  auto seed = pick(img, sx, sy);
  bool clear = seed[3] < o.lineAlpha;
  if (!clear && sameColor(img.at(sx, sy), color, 0))
    return 0;
  // Region: transparent paper (and faint antialiasing), or one flat paint colour.
  auto inside = [&](size_t i) {
    auto p = img.rgba.data() + i * 4;
    // A painted area or a line: the same colour, its soft (semi-transparent) edge included.
    return clear ? p[3] < o.lineAlpha : p[3] > 0 && sameColor(p, {seed[0], seed[1], seed[2], p[3]}, 8);
  };
  std::vector<uint8_t> region(n);
  for (size_t i = 0; i < n; ++i)
    region[i] = inside(i);
  // Distance (in pixels, chessboard) to the nearest barrier, capped.
  const int cap = std::max(o.gap, o.bleed) + 2;
  std::vector<int> dist(n, cap);
  std::deque<size_t> queue;
  for (size_t i = 0; i < n; ++i)
    if (!region[i]) {
      dist[i] = 0;
      queue.push_back(i);
    }
  auto neighbours = [&](size_t i, auto &&visit) {
    int x = int(i % w), y = int(i / w);
    for (int dy = -1; dy <= 1; ++dy)
      for (int dx = -1; dx <= 1; ++dx) {
        if (!dx && !dy)
          continue;
        int nx = x + dx, ny = y + dy;
        if (nx >= 0 && ny >= 0 && nx < w && ny < h)
          visit(size_t(ny) * w + nx);
      }
  };
  while (!queue.empty()) {
    auto i = queue.front();
    queue.pop_front();
    if (dist[i] + 1 >= cap)
      continue;
    neighbours(i, [&](size_t j) {
      if (dist[j] > dist[i] + 1) {
        dist[j] = dist[i] + 1;
        queue.push_back(j);
      }
    });
  }
  // Flood through pixels further than `gap` from any line: small gaps stay closed.
  size_t start = size_t(sy) * w + sx;
  if (!region[start])
    return 0;
  int gap = dist[start] > o.gap ? o.gap : 0;
  std::vector<int> painted(n, -1); // steps from the flooded core; -1 = not painted
  std::vector<size_t> core;
  auto open = [&](size_t i) { return region[i] && dist[i] > gap; };
  painted[start] = 0;
  queue.push_back(start);
  while (!queue.empty()) {
    auto i = queue.front();
    queue.pop_front();
    core.push_back(i);
    int x = int(i % w), y = int(i / w);
    const int dx[]{1, -1, 0, 0}, dy[]{0, 0, 1, -1};
    for (int k = 0; k < 4; ++k) {
      int nx = x + dx[k], ny = y + dy[k];
      if (nx < 0 || ny < 0 || nx >= w || ny >= h)
        continue;
      size_t j = size_t(ny) * w + nx;
      if (painted[j] < 0 && open(j)) {
        painted[j] = 0;
        queue.push_back(j);
      }
    }
  }
  // Grow back over the margin kept from the lines, then under the line edges.
  for (auto i : core)
    queue.push_back(i);
  const int reach = gap + o.bleed;
  while (!queue.empty()) {
    auto i = queue.front();
    queue.pop_front();
    if (painted[i] >= reach)
      continue;
    bool fromRegion = region[i] != 0;
    neighbours(i, [&](size_t j) {
      if (painted[j] >= 0)
        return;
      // Paint never crosses a line: open pixels are reached from open pixels only, and the
      // bleed goes at most `bleed` pixels under the edge of a line.
      // Open pixels only through edges (4-neighbours): a diagonal step would slip through a
      // one-pixel staircase line.
      bool edge = (j % w == i % w) || (j / w == i / w);
      bool ok = fromRegion && (region[j] ? edge && painted[i] < gap : painted[i] < reach);
      if (!region[j] && img.rgba[j * 4 + 3] == 0)
        ok = false;
      if (ok) {
        painted[j] = painted[i] + 1;
        queue.push_back(j);
      }
    });
  }
  size_t count = 0;
  for (size_t i = 0; i < n; ++i) {
    if (painted[i] < 0)
      continue;
    auto p = img.rgba.data() + i * 4;
    if (region[i] && !clear) {
      p[0] = color[0], p[1] = color[1], p[2] = color[2]; // recolour, keeping the antialiased edge
    } else {
      // Paper or a line edge: the old pixel (line) stays on top of the paint.
      uint8_t old[4]{p[0], p[1], p[2], p[3]};
      std::copy(color.begin(), color.end(), p);
      blend(p, old);
    }
    ++count;
  }
  return count;
}

Camera2D camera2d(const Timeline &t, double frame) {
  Camera2D c;
  if (int i = t.find("camera2d"); i >= 0 && !t.tracks[size_t(i)].hidden)
    if (auto v = t.sample(t.tracks[size_t(i)], frame)) {
      c.x = (*v)[0];
      c.y = (*v)[1];
      c.zoom = std::clamp((*v)[2], .05f, 50.f);
      c.rotation = (*v)[3];
    }
  return c;
}
int exposedDrawing(const Timeline &t, const std::string &layer, double frame) {
  int i = t.find("cel:" + layer);
  if (i < 0)
    return 0;
  auto v = t.sample(t.tracks[size_t(i)], frame);
  return v ? int((*v)[0]) : 0;
}
int neighbourDrawing(const Timeline &t, const std::string &layer, double frame, int direction) {
  int i = t.find("cel:" + layer);
  if (i < 0)
    return 0;
  auto &keys = t.tracks[size_t(i)].keys;
  int current = exposedDrawing(t, layer, frame);
  int f = t.exposed(int(std::floor(frame)));
  if (direction < 0) {
    for (auto k = keys.rbegin(); k != keys.rend(); ++k)
      if (k->frame <= f && int(k->value[0]) != current && k->value[0] != 0) {
        // skip the key that shows the current drawing
        return int(k->value[0]);
      }
  } else {
    for (auto &k : keys)
      if (k.frame > f && int(k.value[0]) != current && k.value[0] != 0)
        return int(k.value[0]);
  }
  return 0;
}
Image tinted(const Image &src, Color tint, float opacity) {
  Image out = src;
  for (size_t i = 0; i < out.rgba.size(); i += 4) {
    out.rgba[i] = tint[0];
    out.rgba[i + 1] = tint[1];
    out.rgba[i + 2] = tint[2];
    out.rgba[i + 3] = uint8_t(out.rgba[i + 3] * std::clamp(opacity, 0.f, 1.f));
  }
  return out;
}
void over(Image &dst, const Image &src) {
  if (dst.width != src.width || dst.height != src.height)
    throw std::invalid_argument("over: sizes differ");
  for (size_t i = 0; i < dst.rgba.size(); i += 4)
    blend(dst.rgba.data() + i, src.rgba.data() + i);
}

Image compose(const Timeline &t, double frame, const Drawings &drawings, int width, int height, Color paper) {
  Image out(width, height, paper);
  auto cam = camera2d(t, frame);
  const float W = float(t.paperWidth), H = float(t.paperHeight);
  // Output pixel -> paper: the camera frame at zoom 1 shows the whole paper width.
  float scale = W / float(width) / cam.zoom;
  float r = cam.rotation * 3.14159265f / 180, c = std::cos(r), s = std::sin(r);
  float cx = W * .5f + cam.x, cy = H * .5f + cam.y;
  for (size_t k = t.tracks.size(); k-- > 0;) {
    auto &track = t.tracks[k];
    if (!isCel(track.target) || track.hidden)
      continue;
    int number = exposedDrawing(t, celLayer(track.target), frame);
    if (number <= 0)
      continue;
    const Image *img = drawings(celLayer(track.target), number);
    if (!img || img->empty())
      continue;
    // Drawings are made on the paper; an image of another size is stretched to it.
    float sxImg = img->width / W, syImg = img->height / H;
    Affine m;
    m.ax = c * scale * sxImg;
    m.bx = -s * scale * sxImg;
    m.cx = (cx - (c * width * .5f - s * height * .5f) * scale) * sxImg;
    m.ay = s * scale * syImg;
    m.by = c * scale * syImg;
    m.cy = (cy - (s * width * .5f + c * height * .5f) * scale) * syImg;
    blit(out, *img, m);
  }
  return out;
}
} // namespace rme::anime
