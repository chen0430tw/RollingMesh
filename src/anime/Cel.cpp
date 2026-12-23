#include "rme/anime/Cel.hpp"
#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <stdexcept>

namespace rme::anime {
namespace {
// Straight-alpha "src over dst" for one pixel in the given blend mode; coverage scales the
// source alpha. The blend is the usual compositing model: the mode only acts where the
// backdrop is there, so a cel over bare paper keeps its own colour at the edges.
void blend(uint8_t *d, const uint8_t *s, float coverage = 1, Blend mode = Blend::Normal) {
  float sa = s[3] / 255.f * coverage;
  if (sa <= 0)
    return;
  float da = d[3] / 255.f, oa = sa + da * (1 - sa);
  for (int c = 0; c < 3; ++c) {
    float cs = s[c] / 255.f, cd = d[c] / 255.f, b = cs;
    switch (mode) {
    case Blend::Add: b = std::min(1.f, cd + cs); break;
    case Blend::Screen: b = cd + cs - cd * cs; break;
    case Blend::Multiply: b = cd * cs; break;
    case Blend::Normal: break;
    }
    float src = cs + (b - cs) * da;
    float v = (src * sa + cd * da * (1 - sa)) / std::max(oa, 1e-6f);
    d[c] = uint8_t(std::clamp(v * 255 + .5f, 0.f, 255.f));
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
void blit(Image &out, const Image &src, const Affine &m, Blend mode = Blend::Normal, float opacity = 1) {
  if (src.empty() || !(opacity > 0))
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
      blend(out.at(x, y), s, opacity, mode);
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
void Image::track() {
  if (tracked())
    return;
  style.assign(size_t(width) * height, 0);
  share.assign(size_t(width) * height, 0);
}
void Image::untrack() {
  style.clear();
  share.clear();
}
void Image::painted(size_t pixel, uint8_t s, uint8_t amount) {
  if (!s && !tracked())
    return; // nothing to record and no record to spoil
  track();
  if (pixel >= style.size())
    return;
  if (!s || !amount) { // a colour outside the palette: this pixel is no longer any style's
    style[pixel] = 0;
    share[pixel] = 0;
  } else {
    style[pixel] = s;
    share[pixel] = amount;
  }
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
      size_t pixel = size_t(y) * img.width + x;
      if (brush.erase) {
        p[3] = uint8_t(std::clamp(p[3] * (1 - c) + .5f, 0.f, 255.f));
        if (img.tracked() && p[3] == 0)
          img.painted(pixel, 0, 0);
      } else {
        blend(p, brush.color.data(), c);
        // How much of the pixel's colour is now the brush's: all of it over bare paper, only
        // its coverage where a solid pixel was already there.
        if (brush.style || img.tracked()) {
          float a = p[3] / 255.f;
          float mine = a > 0 ? std::clamp(c / a, 0.f, 1.f) : 0.f;
          img.painted(pixel, brush.style, uint8_t(std::lround(mine * 255)));
        }
      }
    }
}

Color pick(const Image &img, int x, int y) {
  if (x < 0 || y < 0 || x >= img.width || y >= img.height)
    return {0, 0, 0, 0};
  auto p = img.at(x, y);
  return {p[0], p[1], p[2], p[3]};
}

Image cleanup(const Image &src, const CleanupOptions &o) {
  if (o.paper <= o.ink)
    throw std::invalid_argument("清理阈值：纸底必须比线亮");
  Image out(src.width, src.height);
  if (src.empty())
    return out;
  float span = float(o.paper - o.ink);
  for (size_t i = 0; i < size_t(src.width) * src.height; ++i) {
    auto p = src.rgba.data() + i * 4;
    float a = p[3] / 255.f;
    // The scan as it looks on white paper, so a transparent corner counts as paper.
    float grey = (p[0] * .299f + p[1] * .587f + p[2] * .114f) * a + 255 * (1 - a);
    float cover = std::clamp((o.paper - grey) / span, 0.f, 1.f);
    if (cover <= 0)
      continue;
    if (o.style && !o.keepColor)
      out.painted(i, o.style, 255); // the whole of a cleaned line is the ink colour
    auto q = out.rgba.data() + i * 4;
    if (o.keepColor && a > 0) {
      // The pencil's own colour, taken back out of the paper it was scanned on.
      for (int c = 0; c < 3; ++c)
        q[c] = uint8_t(std::clamp((p[c] - 255.f * (1 - cover)) / std::max(cover, 1e-3f), 0.f, 255.f));
      q[3] = uint8_t(std::lround(cover * 255));
    } else {
      q[0] = o.color[0], q[1] = o.color[1], q[2] = o.color[2];
      q[3] = uint8_t(std::lround(cover * o.color[3]));
    }
  }
  return out;
}

size_t recolor(Image &img, uint8_t style, Color from, Color to) {
  if (!style || !img.tracked())
    return 0;
  size_t count = 0;
  for (size_t i = 0; i < img.style.size(); ++i) {
    if (img.style[i] != style || !img.share[i])
      continue;
    auto p = img.rgba.data() + i * 4;
    float s = img.share[i] / 255.f;
    // The pixel is the style's colour mixed with whatever lies over it; swapping the style's
    // colour moves it by the style's share of the mix, so the soft edge stays as it is.
    for (int c = 0; c < 4; ++c)
      p[c] = uint8_t(std::clamp(std::lround(p[c] + (to[size_t(c)] - from[size_t(c)]) * s), 0L, 255L));
    ++count;
  }
  return count;
}

Image unpainted(const Image &img, Color highlight, const FillOptions &o) {
  Image out(img.width, img.height);
  if (img.empty())
    return out;
  const int w = img.width, h = img.height;
  const size_t n = size_t(w) * h;
  std::vector<uint8_t> paper(n), outside(n);
  for (size_t i = 0; i < n; ++i)
    paper[i] = img.rgba[i * 4 + 3] < o.lineAlpha;
  // Everything the paper reaches from the edge of the sheet is around the drawing, not in it.
  std::deque<size_t> queue;
  auto reach = [&](size_t i) {
    if (paper[i] && !outside[i]) {
      outside[i] = 1;
      queue.push_back(i);
    }
  };
  for (int x = 0; x < w; ++x) {
    reach(size_t(x));
    reach(size_t(h - 1) * w + x);
  }
  for (int y = 0; y < h; ++y) {
    reach(size_t(y) * w);
    reach(size_t(y) * w + w - 1);
  }
  while (!queue.empty()) {
    auto i = queue.front();
    queue.pop_front();
    int x = int(i % w), y = int(i / w);
    if (x > 0)
      reach(i - 1);
    if (x + 1 < w)
      reach(i + 1);
    if (y > 0)
      reach(i - w);
    if (y + 1 < h)
      reach(i + w);
  }
  for (size_t i = 0; i < n; ++i)
    if (paper[i] && !outside[i])
      std::copy_n(highlight.data(), 4, out.rgba.data() + i * 4);
  return out;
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
    uint8_t amount = 255;
    if (region[i] && !clear) {
      p[0] = color[0], p[1] = color[1], p[2] = color[2]; // recolour, keeping the antialiased edge
    } else {
      // Paper or a line edge: the old pixel (line) stays on top of the paint, so only what it
      // does not cover is the new colour's.
      uint8_t old[4]{p[0], p[1], p[2], p[3]};
      std::copy(color.begin(), color.end(), p);
      blend(p, old);
      amount = uint8_t(255 - old[3]);
    }
    if (o.style || img.tracked())
      img.painted(i, o.style, amount);
    ++count;
  }
  return count;
}

uint8_t Selection::at(int px, int py) const {
  px -= x;
  py -= y;
  if (px < 0 || py < 0 || px >= width || py >= height)
    return 0;
  return mask.empty() ? 255 : mask[size_t(py) * width + px];
}

Selection rectSelection(const Image &img, int x, int y, int width, int height) {
  if (width < 0) {
    x += width;
    width = -width;
  }
  if (height < 0) {
    y += height;
    height = -height;
  }
  int x0 = std::max(0, x), y0 = std::max(0, y);
  int x1 = std::min(img.width, x + width), y1 = std::min(img.height, y + height);
  Selection s;
  s.x = x0;
  s.y = y0;
  s.width = std::max(0, x1 - x0);
  s.height = std::max(0, y1 - y0);
  return s;
}

Selection lassoSelection(const Image &img, const std::vector<StrokePoint> &polygon) {
  Selection s;
  if (polygon.size() < 3 || img.empty())
    return s;
  float x0 = polygon[0].x, x1 = x0, y0 = polygon[0].y, y1 = y0;
  for (auto &p : polygon) {
    x0 = std::min(x0, p.x);
    x1 = std::max(x1, p.x);
    y0 = std::min(y0, p.y);
    y1 = std::max(y1, p.y);
  }
  s.x = std::max(0, int(std::floor(x0)));
  s.y = std::max(0, int(std::floor(y0)));
  s.width = std::min(img.width, int(std::ceil(x1)) + 1) - s.x;
  s.height = std::min(img.height, int(std::ceil(y1)) + 1) - s.y;
  if (s.width <= 0 || s.height <= 0) {
    s.width = s.height = 0;
    return s;
  }
  // Even-odd rule on a 2x2 grid inside each pixel, which antialiases the lasso's edge.
  constexpr int sub = 2;
  s.mask.assign(size_t(s.width) * s.height, 0);
  for (int py = 0; py < s.height; ++py)
    for (int px = 0; px < s.width; ++px) {
      int hits = 0;
      for (int jy = 0; jy < sub; ++jy)
        for (int jx = 0; jx < sub; ++jx) {
          float sx = s.x + px + (jx + .5f) / sub, sy = s.y + py + (jy + .5f) / sub;
          bool in = false;
          for (size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
            auto &p = polygon[i], &q = polygon[j];
            if ((p.y > sy) != (q.y > sy) && sx < (q.x - p.x) * (sy - p.y) / (q.y - p.y) + p.x)
              in = !in;
          }
          hits += in;
        }
      s.mask[size_t(py) * s.width + px] = uint8_t(hits * 255 / (sub * sub));
    }
  return s;
}

Selection wandSelection(const Image &img, int x, int y, const FillOptions &o) {
  Selection s;
  if (img.empty())
    return s;
  // The paint bucket decides what belongs together; painting a scratch copy marks it.
  Image probe = img;
  const Color marker{1, 2, 3, 255};
  if (!fill(probe, x, y, marker, o))
    return s;
  int x0 = img.width, y0 = img.height, x1 = -1, y1 = -1;
  std::vector<uint8_t> hit(size_t(img.width) * img.height, 0);
  for (int py = 0; py < img.height; ++py)
    for (int px = 0; px < img.width; ++px) {
      const uint8_t *a = img.at(px, py);
      const uint8_t *b = probe.at(px, py);
      if (a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3])
        continue;
      hit[size_t(py) * img.width + px] = 255;
      x0 = std::min(x0, px);
      y0 = std::min(y0, py);
      x1 = std::max(x1, px);
      y1 = std::max(y1, py);
    }
  if (x1 < x0)
    return s;
  s.x = x0;
  s.y = y0;
  s.width = x1 - x0 + 1;
  s.height = y1 - y0 + 1;
  s.mask.assign(size_t(s.width) * s.height, 0);
  for (int py = 0; py < s.height; ++py)
    for (int px = 0; px < s.width; ++px)
      s.mask[size_t(py) * s.width + px] = hit[size_t(py + y0) * img.width + (px + x0)];
  return s;
}

Image cutSelection(Image &img, const Selection &sel, bool erase) {
  if (sel.empty() || img.empty())
    return {};
  Image piece(sel.width, sel.height);
  for (int py = 0; py < sel.height; ++py)
    for (int px = 0; px < sel.width; ++px) {
      int ix = sel.x + px, iy = sel.y + py;
      if (ix < 0 || iy < 0 || ix >= img.width || iy >= img.height)
        continue;
      float cover = sel.at(ix, iy) / 255.f;
      if (cover <= 0)
        continue;
      auto src = img.at(ix, iy);
      auto dst = piece.at(px, py);
      dst[0] = src[0];
      dst[1] = src[1];
      dst[2] = src[2];
      dst[3] = uint8_t(std::clamp(src[3] * cover + .5f, 0.f, 255.f));
      if (erase)
        src[3] = uint8_t(std::clamp(src[3] * (1 - cover) + .5f, 0.f, 255.f));
    }
  // Pixels that moved or went away no longer match the 色指定 record, so the drawing loses it
  // until it is painted again.
  if (erase)
    img.untrack();
  return piece;
}

bool transformSelection(Image &img, const Selection &sel, const Transform &move) {
  if (sel.empty() || img.empty())
    return false;
  if (!std::isfinite(move.dx) || !std::isfinite(move.dy) || !std::isfinite(move.rotation) ||
      !std::isfinite(move.scale))
    throw std::invalid_argument("transform must be finite");
  float scale = std::clamp(move.scale, .01f, 100.f);
  Image piece = cutSelection(img, sel, true);
  if (piece.empty())
    return false;
  // Output pixel -> piece pixel: turn and scale around the centre of the selection box.
  float cx = sel.x + sel.width * .5f + move.dx, cy = sel.y + sel.height * .5f + move.dy;
  float r = move.rotation * 3.14159265f / 180, c = std::cos(r) / scale, s = std::sin(r) / scale;
  Affine m;
  m.ax = c;
  m.bx = s;
  m.ay = -s;
  m.by = c;
  m.cx = piece.width * .5f - (c * cx + s * cy);
  m.cy = piece.height * .5f - (-s * cx + c * cy);
  blit(img, piece, m);
  return true;
}

namespace {
// 8SSEDT: for every pixel, the offset to the nearest marked pixel (far away when there is none).
struct Field {
  int w = 0, h = 0;
  std::vector<int> dx, dy;
  float distance(size_t i) const { return std::hypot(float(dx[i]), float(dy[i])); }
};
Field nearestMarked(const std::vector<uint8_t> &mark, int w, int h) {
  constexpr int far = 1 << 13;
  Field f;
  f.w = w;
  f.h = h;
  f.dx.assign(size_t(w) * h, far);
  f.dy.assign(size_t(w) * h, far);
  for (size_t i = 0; i < mark.size(); ++i)
    if (mark[i]) {
      f.dx[i] = 0;
      f.dy[i] = 0;
    }
  auto square = [](int a, int b) { return double(a) * a + double(b) * b; };
  auto compare = [&](int x, int y, int ox, int oy) {
    int nx = x + ox, ny = y + oy;
    if (nx < 0 || ny < 0 || nx >= w || ny >= h)
      return;
    size_t i = size_t(y) * w + x, j = size_t(ny) * w + nx;
    int cdx = f.dx[j] + ox, cdy = f.dy[j] + oy;
    if (square(cdx, cdy) < square(f.dx[i], f.dy[i])) {
      f.dx[i] = cdx;
      f.dy[i] = cdy;
    }
  };
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      compare(x, y, -1, 0);
      compare(x, y, 0, -1);
      compare(x, y, -1, -1);
      compare(x, y, 1, -1);
    }
    for (int x = w - 1; x >= 0; --x)
      compare(x, y, 1, 0);
  }
  for (int y = h - 1; y >= 0; --y) {
    for (int x = w - 1; x >= 0; --x) {
      compare(x, y, 1, 0);
      compare(x, y, 0, 1);
      compare(x, y, 1, 1);
      compare(x, y, -1, 1);
    }
    for (int x = 0; x < w; ++x)
      compare(x, y, -1, 0);
  }
  return f;
}
// The drawn pixels of a drawing as a signed distance field: negative inside, positive outside,
// plus the offset to the nearest drawn pixel so its colour can be carried along.
struct Shape {
  Field in;
  std::vector<float> signedDistance;
  float cx = 0, cy = 0; // centroid of the drawn pixels
  bool any = false;
};
Shape shapeOf(const Image &img) {
  const size_t n = size_t(img.width) * img.height;
  std::vector<uint8_t> drawn(n), blank(n);
  double sx = 0, sy = 0, count = 0;
  for (size_t i = 0; i < n; ++i) {
    drawn[i] = img.rgba[i * 4 + 3] >= 128;
    blank[i] = !drawn[i];
    if (drawn[i]) {
      sx += double(i % size_t(img.width));
      sy += double(i / size_t(img.width));
      ++count;
    }
  }
  Shape s;
  s.any = count > 0;
  s.cx = count > 0 ? float(sx / count) : img.width * .5f;
  s.cy = count > 0 ? float(sy / count) : img.height * .5f;
  s.in = nearestMarked(drawn, img.width, img.height);
  auto out = nearestMarked(blank, img.width, img.height);
  s.signedDistance.resize(n);
  for (size_t i = 0; i < n; ++i)
    s.signedDistance[i] = drawn[i] ? -out.distance(i) : s.in.distance(i);
  return s;
}
} // namespace

Image inbetween(const Image &a, const Image &b, float t) {
  if (a.empty() || b.empty() || a.width != b.width || a.height != b.height)
    throw std::invalid_argument("inbetween: the two drawings must be the same size");
  t = std::clamp(t, 0.f, 1.f);
  auto sa = shapeOf(a), sb = shapeOf(b);
  if (!sa.any || !sb.any) {
    // Nothing to morph towards: hold the drawing that has something on it.
    if (sa.any && t < .5f)
      return a;
    if (sb.any && t >= .5f)
      return b;
    return Image(a.width, a.height);
  }
  // Register the two drawings on their centroids first: mixing the fields where they lie turns
  // one shape into the other, while the centroid itself travels from a to b. Mixing them where
  // they were drawn would make a far-away shape fade out and the other fade in, not move.
  float mx = sa.cx + (sb.cx - sa.cx) * t, my = sa.cy + (sb.cy - sa.cy) * t;
  // Distance field of a shape read at the point matching (x, y), with the colour carried along.
  auto readShape = [](const Image &img, const Shape &s, float fx, float fy, float *rgb) {
    int x = int(std::lround(fx)), y = int(std::lround(fy));
    int cx = std::clamp(x, 0, img.width - 1), cy = std::clamp(y, 0, img.height - 1);
    size_t i = size_t(cy) * img.width + cx;
    int nx = std::clamp(cx + s.in.dx[i], 0, img.width - 1), ny = std::clamp(cy + s.in.dy[i], 0, img.height - 1);
    auto p = img.at(nx, ny);
    rgb[0] = p[0];
    rgb[1] = p[1];
    rgb[2] = p[2];
    // Off the paper the shape is not there: keep moving away from its edge.
    float outside = float(std::abs(x - cx) + std::abs(y - cy));
    return s.signedDistance[i] + outside;
  };
  Image out(a.width, a.height);
  for (int y = 0; y < out.height; ++y)
    for (int x = 0; x < out.width; ++x) {
      float ca[3], cb[3];
      float da = readShape(a, sa, x - mx + sa.cx, y - my + sa.cy, ca);
      float db = readShape(b, sb, x - mx + sb.cx, y - my + sb.cy, cb);
      float cover = std::clamp(.5f - (da * (1 - t) + db * t), 0.f, 1.f);
      if (cover <= 0)
        continue;
      auto p = out.at(x, y);
      for (int k = 0; k < 3; ++k)
        p[k] = uint8_t(std::clamp(ca[k] + (cb[k] - ca[k]) * t + .5f, 0.f, 255.f));
      p[3] = uint8_t(std::clamp(cover * 255 + .5f, 0.f, 255.f));
    }
  return out;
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
void layOnPaper(Image &dst, const Image &src, const Camera2D &peg, Blend mode, float opacity) {
  if (src.empty() || dst.empty())
    return;
  bool still = peg.x == 0 && peg.y == 0 && peg.zoom == 1 && peg.rotation == 0;
  if (still && src.width == dst.width && src.height == dst.height) {
    overBlend(dst, src, mode, opacity);
    return;
  }
  float W = float(dst.width), H = float(dst.height);
  float sx = src.width / W, sy = src.height / H;
  float pr = -peg.rotation * 3.14159265f / 180, pc = std::cos(pr), ps = std::sin(pr);
  float iz = 1 / std::max(peg.zoom, 1e-4f);
  float ux = -(peg.x + W * .5f), uy = -(peg.y + H * .5f);
  Affine m;
  m.ax = pc * iz * sx;
  m.bx = -ps * iz * sx;
  m.cx = ((pc * ux - ps * uy) * iz + W * .5f) * sx;
  m.ay = ps * iz * sy;
  m.by = pc * iz * sy;
  m.cy = ((ps * ux + pc * uy) * iz + H * .5f) * sy;
  blit(dst, src, m, mode, opacity);
}
Camera2D pegbar(const Timeline &t, const std::string &layer, double frame) {
  Camera2D c;
  if (int i = t.find("pegbar:" + layer); i >= 0 && !t.tracks[size_t(i)].hidden)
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
void over(Image &dst, const Image &src) { overBlend(dst, src, Blend::Normal, 1); }
void overBlend(Image &dst, const Image &src, Blend mode, float opacity) {
  if (dst.width != src.width || dst.height != src.height)
    throw std::invalid_argument("over: sizes differ");
  opacity = std::clamp(opacity, 0.f, 1.f);
  if (opacity <= 0)
    return;
  for (size_t i = 0; i < dst.rgba.size(); i += 4)
    blend(dst.rgba.data() + i, src.rgba.data() + i, opacity, mode);
}

Image compose(const Timeline &t, double frame, const Drawings &drawings, int width, int height, Color paper,
              bool camera, const std::string *skipLayer) {
  Image out(width, height, paper);
  auto cam = camera ? camera2d(t, frame) : Camera2D{};
  const float W = float(t.paperWidth), H = float(t.paperHeight);
  // Output pixel -> paper: the camera frame at zoom 1 shows the whole paper width.
  float scale = W / float(width) / cam.zoom;
  float r = cam.rotation * 3.14159265f / 180, c = std::cos(r), s = std::sin(r);
  float cx = W * .5f + cam.x, cy = H * .5f + cam.y;
  for (size_t k = t.tracks.size(); k-- > 0;) {
    auto &track = t.tracks[k];
    if (!isCel(track.target) || track.hidden)
      continue;
    auto name = celLayer(track.target);
    if (skipLayer && *skipLayer == name)
      continue;
    int number = exposedDrawing(t, name, frame);
    if (number <= 0)
      continue;
    const Image *img = drawings(name, number);
    if (!img || img->empty())
      continue;
    // Drawings are made on the paper; an image of another size is stretched to it.
    float sxImg = img->width / W, syImg = img->height / H;
    // Output pixel -> paper, then this layer's own 動画台 undone, then paper -> drawing.
    float a = c * scale, b = -s * scale, e = s * scale, f = c * scale;
    float tx = cx - (c * width * .5f - s * height * .5f) * scale;
    float ty = cy - (s * width * .5f + c * height * .5f) * scale;
    auto peg = pegbar(t, name, frame);
    float pr = -peg.rotation * 3.14159265f / 180, pc = std::cos(pr), ps = std::sin(pr);
    float iz = 1 / std::max(peg.zoom, 1e-4f);
    float ux = tx - (peg.x + W * .5f), uy = ty - (peg.y + H * .5f);
    Affine m;
    m.ax = (pc * a - ps * e) * iz * sxImg;
    m.bx = (pc * b - ps * f) * iz * sxImg;
    m.cx = ((pc * ux - ps * uy) * iz + W * .5f) * sxImg;
    m.ay = (ps * a + pc * e) * iz * syImg;
    m.by = (ps * b + pc * f) * iz * syImg;
    m.cy = ((ps * ux + pc * uy) * iz + H * .5f) * syImg;
    blit(out, *img, m, track.blend, std::clamp(track.opacity, 0.f, 1.f));
  }
  return out;
}
} // namespace rme::anime
