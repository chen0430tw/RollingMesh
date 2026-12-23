#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "rme/avg/AvgCanvas.hpp"
#include "rme/editor/EditorAssets.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
namespace rme::avg {
namespace {
std::wstring wide(const std::u32string &s) {
  std::wstring out;
  for (char32_t c : s) {
    if (c >= 0x10000) {
      c -= 0x10000;
      out.push_back(wchar_t(0xD800 + (c >> 10)));
      out.push_back(wchar_t(0xDC00 + (c & 0x3FF)));
    } else
      out.push_back(wchar_t(c));
  }
  return out;
}
std::wstring wide(const std::string &s) {
  if (s.empty())
    return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  std::wstring out(size_t(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n);
  return out;
}
struct Color {
  float r, g, b, a;
};
} // namespace
struct Canvas::Impl {
  std::map<std::string, TxdTexture> pictures;
  std::vector<uint8_t> out;
  uint32_t w = 0, h = 0;
  HDC dc = CreateCompatibleDC(nullptr);
  HBITMAP bitmap = nullptr;
  uint8_t *bits = nullptr;
  uint32_t bw = 0, bh = 0;
  ~Impl() {
    if (bitmap)
      DeleteObject(bitmap);
    DeleteDC(dc);
  }
  const TxdTexture *picture(const std::string &path) {
    auto it = pictures.find(path);
    if (it == pictures.end()) {
      if (pictures.size() > 48)
        pictures.clear();
      it = pictures.emplace(path, editor::loadTexture(path)).first;
    }
    return it->second.rgba.empty() ? nullptr : &it->second;
  }
  void blend(size_t i, Color c, float coverage) {
    float a = std::clamp(c.a * coverage, 0.f, 1.f);
    if (a <= 0)
      return;
    auto *p = &out[i * 4];
    float da = p[3] / 255.f, oa = a + da * (1 - a);
    for (int k = 0; k < 3; ++k) {
      float src = (&c.r)[k] * 255, dst = p[k];
      p[k] = uint8_t(std::lround(oa > 0 ? (src * a + dst * da * (1 - a)) / oa : 0));
    }
    p[3] = uint8_t(std::lround(oa * 255));
  }
  void fill(RECT r, Color c) {
    r.left = std::max(0L, r.left), r.top = std::max(0L, r.top);
    r.right = std::min(LONG(w), r.right), r.bottom = std::min(LONG(h), r.bottom);
    for (LONG y = r.top; y < r.bottom; ++y)
      for (LONG x = r.left; x < r.right; ++x)
        blend(size_t(y) * w + x, c, 1);
  }
  // Scaled picture into a destination rectangle (may extend past the image).
  void image(const TxdTexture &t, double x0, double y0, double width, double height) {
    int ys = std::max(0, int(std::floor(y0))), ye = std::min(int(h), int(std::ceil(y0 + height)));
    int xs = std::max(0, int(std::floor(x0))), xe = std::min(int(w), int(std::ceil(x0 + width)));
    for (int y = ys; y < ye; ++y) {
      double v = (y + .5 - y0) / height * t.height - .5;
      int v0 = std::clamp(int(std::floor(v)), 0, t.height - 1), v1 = std::min(v0 + 1, t.height - 1);
      float fv = float(std::clamp(v - v0, 0., 1.));
      for (int x = xs; x < xe; ++x) {
        double u = (x + .5 - x0) / width * t.width - .5;
        int u0 = std::clamp(int(std::floor(u)), 0, t.width - 1), u1 = std::min(u0 + 1, t.width - 1);
        float fu = float(std::clamp(u - u0, 0., 1.));
        float c[4];
        for (int k = 0; k < 4; ++k) {
          auto at = [&](int px, int py) { return float(t.rgba[(size_t(py) * t.width + px) * 4 + k]); };
          c[k] = (at(u0, v0) * (1 - fu) + at(u1, v0) * fu) * (1 - fv) + (at(u0, v1) * (1 - fu) + at(u1, v1) * fu) * fv;
        }
        blend(size_t(y) * w + x, {c[0] / 255, c[1] / 255, c[2] / 255, 1}, c[3] / 255);
      }
    }
  }
  void surface(uint32_t width, uint32_t height) {
    if (bitmap && bw == width && bh == height)
      return;
    if (bitmap)
      DeleteObject(bitmap);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), LONG(width), -LONG(height), 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void *memory = nullptr;
    bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &memory, nullptr, 0);
    if (!bitmap)
      throw std::runtime_error("无法创建 AVG 画布");
    bits = static_cast<uint8_t *>(memory);
    bw = width, bh = height;
    SelectObject(dc, bitmap);
  }
  static HFONT font(int size, int weight) {
    return CreateFontW(-size, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
  }
  SIZE measure(const std::wstring &s, int size, int weight) {
    auto face = font(size, weight);
    auto old = SelectObject(dc, face);
    RECT r{};
    DrawTextW(dc, s.c_str(), int(s.size()), &r, DT_CALCRECT | DT_NOPREFIX);
    SelectObject(dc, old);
    DeleteObject(face);
    return {r.right, r.bottom};
  }
  // Text is drawn white on black with grayscale smoothing; the result is coverage.
  void text(const std::wstring &s, RECT r, int size, int weight, Color c, UINT flags,
            bool shadow = true) {
    if (s.empty())
      return;
    auto face = font(size, weight);
    auto old = SelectObject(dc, face);
    std::fill(bits, bits + size_t(bw) * bh * 4, uint8_t(0));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    DrawTextW(dc, s.c_str(), int(s.size()), &r, flags | DT_NOPREFIX);
    SelectObject(dc, old);
    DeleteObject(face);
    int offset = std::max(1, size / 14);
    for (int pass = shadow ? 0 : 1; pass < 2; ++pass) {
      int dx = pass ? 0 : offset;
      for (LONG y = std::max(0L, r.top); y < std::min(LONG(h), r.bottom + offset); ++y)
        for (LONG x = std::max(0L, r.left); x < std::min(LONG(w), r.right + offset); ++x) {
          LONG sx = x - dx, sy = y - dx;
          if (sx < 0 || sy < 0 || sx >= LONG(bw) || sy >= LONG(bh))
            continue;
          float coverage = bits[(size_t(sy) * bw + sx) * 4 + 1] / 255.f;
          if (coverage > 0)
            blend(size_t(y) * w + x, pass ? c : Color{0, 0, 0, .7f * c.a}, coverage);
        }
    }
  }
};
Canvas::Canvas() : impl(std::make_unique<Impl>()) {}
Canvas::~Canvas() = default;
Canvas::Image Canvas::draw(const View &v, uint32_t width, uint32_t height, int hover) {
  auto &p = *impl;
  if (!width || !height || width > 8192 || height > 8192)
    throw std::invalid_argument("AVG 画布尺寸无效");
  p.w = width, p.h = height;
  p.out.assign(size_t(width) * height * 4, 0);
  p.surface(width, height);
  Image result;
  const double W = width, H = height, unit = std::min(W / 16, H / 9) / 80; // 1280x720 -> 1
  auto px = [&](double x) { return int(std::lround(x * unit)); };
  if (!v.background.empty())
    if (auto t = p.picture(v.background)) {
      double scale = std::max(W / t->width, H / t->height); // cover
      p.image(*t, (W - t->width * scale) / 2, (H - t->height * scale) / 2, t->width * scale, t->height * scale);
    }
  for (auto &picture : v.pictures)
    if (auto t = p.picture(picture.path)) {
      double tall = H * .92, scale = tall / t->height, wide = t->width * scale;
      double centre = W * (picture.position == 0 ? .22 : picture.position == 2 ? .78 : .5);
      p.image(*t, centre - wide / 2, H - tall, wide, tall);
    }
  bool talking = !v.text.empty() || !v.speaker.empty();
  if (talking) {
    RECT box{px(60), LONG(H) - px(200), LONG(W) - px(60), LONG(H) - px(24)};
    p.fill(box, {.05f, .06f, .1f, .78f});
    p.fill({box.left, box.top, box.right, box.top + std::max(1, px(2))}, {.55f, .7f, 1, .9f});
    if (!v.speaker.empty()) {
      RECT tag{box.left, box.top - px(42), box.left + px(240), box.top};
      p.fill(tag, {.12f, .3f, .62f, .92f});
      p.text(wide(v.speaker), {tag.left + px(18), tag.top, tag.right - px(10), tag.bottom}, px(24), FW_SEMIBOLD,
             {1, 1, 1, 1}, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS, false);
    }
    auto shown = wide(v.text.substr(0, v.visible));
    p.text(shown, {box.left + px(30), box.top + px(24), box.right - px(30), box.bottom - px(16)}, px(27),
           FW_NORMAL, {.96f, .97f, 1, 1}, DT_WORDBREAK | DT_EDITCONTROL);
    if (v.waiting && v.choices.empty())
      p.text(L"▼", {box.right - px(44), box.bottom - px(40), box.right - px(14), box.bottom - px(8)}, px(18),
             FW_NORMAL, {.7f, .82f, 1, 1}, DT_SINGLELINE | DT_CENTER | DT_VCENTER, false);
  }
  if (!v.choices.empty()) {
    double rowH = 58, gap = 14, total = v.choices.size() * rowH + (v.choices.size() - 1) * gap;
    double top = (talking ? 500 : 720) / 2.0 - total / 2 - (v.prompt.empty() ? 0 : 24);
    if (!v.prompt.empty() && !talking)
      p.text(wide(v.prompt), {0, px(top - 56), LONG(W), px(top - 8)}, px(28), FW_SEMIBOLD, {1, 1, 1, 1},
             DT_SINGLELINE | DT_CENTER | DT_VCENTER);
    for (size_t i = 0; i < v.choices.size(); ++i) {
      double y = top + i * (rowH + gap);
      RECT r{LONG(W / 2) - px(300), px(y), LONG(W / 2) + px(300), px(y + rowH)};
      bool hot = int(i) == hover;
      p.fill(r, hot ? Color{.2f, .45f, .9f, .95f} : Color{.06f, .08f, .14f, .86f});
      p.fill({r.left, r.top, r.left + std::max(1, px(4)), r.bottom}, {.55f, .7f, 1, .95f});
      p.text(std::to_wstring(i + 1) + L".  " + wide(v.choices[i]), r, px(25), FW_NORMAL, {1, 1, 1, 1},
             DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_END_ELLIPSIS, false);
      result.choices.push_back({int(r.left), int(r.top), int(r.right), int(r.bottom)});
    }
  }
  result.width = width, result.height = height;
  result.rgba = std::move(p.out);
  return result;
}
Canvas::Image Canvas::drawMenu(const MenuScreen &m, uint32_t width, uint32_t height, int hover) {
  auto &p = *impl;
  if (!width || !height || width > 8192 || height > 8192)
    throw std::invalid_argument("菜单画布尺寸无效");
  p.w = width, p.h = height;
  p.out.assign(size_t(width) * height * 4, 0);
  p.surface(width, height);
  Image result;
  const double W = width, H = height, unit = std::min(W / 16, H / 9) / 80;
  auto px = [&](double x) { return int(std::lround(x * unit)); };
  if (!m.background.empty())
    if (auto t = p.picture(m.background)) {
      double scale = std::max(W / t->width, H / t->height);
      p.image(*t, (W - t->width * scale) / 2, (H - t->height * scale) / 2, t->width * scale, t->height * scale);
    }
  p.fill({0, 0, LONG(W), LONG(H)}, {0, 0, 0, m.dim});
  LONG left = m.left ? px(110) : 0, right = m.left ? LONG(W) - px(110) : LONG(W);
  UINT align = m.left ? DT_LEFT : DT_CENTER;
  double top = H * .2;
  p.text(wide(m.title), {left, LONG(top), right, LONG(top) + px(90)}, px(64), FW_BOLD, {1, 1, 1, 1},
         DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | align);
  p.text(wide(m.subtitle), {left, LONG(top) + px(92), right, LONG(top) + px(132)}, px(24), FW_NORMAL,
         {.82f, .88f, 1, .9f}, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | align);
  double y = H * .5;
  for (size_t i = 0; i < m.buttons.size(); ++i) {
    LONG x0 = m.left ? px(110) : LONG(W / 2) - px(190);
    RECT r{x0, LONG(y), x0 + px(380), LONG(y) + px(52)};
    bool hot = int(i) == hover;
    p.fill(r, hot ? Color{.2f, .45f, .9f, .95f} : Color{.05f, .07f, .12f, .72f});
    p.fill({r.left, r.top, r.left + std::max(1, px(4)), r.bottom}, {.55f, .7f, 1, .95f});
    p.text(wide(m.buttons[i].label), {r.left + px(24), r.top, r.right - px(16), r.bottom}, px(25), FW_NORMAL,
           {1, 1, 1, 1}, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | (m.left ? DT_LEFT : DT_CENTER), false);
    result.choices.push_back({int(r.left), int(r.top), int(r.right), int(r.bottom)});
    y += px(64);
  }
  result.width = width, result.height = height;
  result.rgba = std::move(p.out);
  return result;
}
Canvas::Image Canvas::drawHud(const std::string &status, const std::string &banner, uint32_t width, uint32_t height) {
  auto &p = *impl;
  if (!width || !height || width > 8192 || height > 8192)
    throw std::invalid_argument("文字画布尺寸无效");
  p.w = width, p.h = height;
  p.out.assign(size_t(width) * height * 4, 0);
  p.surface(width, height);
  const double W = width, H = height, unit = std::min(W / 16, H / 9) / 80;
  auto px = [&](double x) { return LONG(std::lround(x * unit)); };
  if (!status.empty()) {
    auto s = wide(status);
    auto size = p.measure(s, int(px(24)), FW_SEMIBOLD);
    RECT box{px(24), px(20), px(24) + size.cx + px(44), px(20) + size.cy + px(22)};
    p.fill(box, {.04f, .06f, .12f, .62f});
    p.fill({box.left, box.top, box.left + std::max(LONG(1), px(4)), box.bottom}, {.45f, .85f, 1, .95f});
    p.text(s, {box.left + px(24), box.top + px(11), box.right, box.bottom}, int(px(24)), FW_SEMIBOLD, {1, 1, 1, 1}, DT_LEFT);
  }
  if (!banner.empty()) {
    auto split = banner.find('\n');
    auto head = wide(banner.substr(0, split));
    auto rest = split == std::string::npos ? std::wstring{} : wide(banner.substr(split + 1));
    LONG body = rest.empty() ? 0 : p.measure(rest, int(px(24)), FW_NORMAL).cy + px(14);
    LONG top = LONG(H * .3), bottom = top + px(110) + body;
    p.fill({0, top, LONG(W), bottom}, {.03f, .05f, .1f, .6f});
    p.text(head, {0, top + px(16), LONG(W), top + px(96)}, int(px(54)), FW_BOLD, {1, 1, 1, 1},
           DT_SINGLELINE | DT_CENTER | DT_VCENTER);
    p.text(rest, {0, top + px(100), LONG(W), bottom}, int(px(24)), FW_NORMAL, {.85f, .92f, 1, 1}, DT_CENTER);
  }
  Image result;
  result.width = width, result.height = height;
  result.rgba = std::move(p.out);
  return result;
}
} // namespace rme::avg
