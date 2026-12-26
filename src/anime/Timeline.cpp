#include "rme/anime/Timeline.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>

namespace rme::anime {
namespace {
std::filesystem::path pathOf(const std::string &utf8) {
  return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(utf8.data()), utf8.size()));
}
void require(bool ok, const char *what) {
  if (!ok)
    throw std::invalid_argument(what);
}
const char *const easeNames[]{"hold", "linear", "in", "out", "inout", "tame", "tsume"};
const char *const blendNames[]{"normal", "add", "screen", "multiply"};
bool unit(float x) { return std::isfinite(x) && x >= 0 && x <= 1; }
} // namespace

const char *easeName(Ease e) { return easeNames[std::min<size_t>(size_t(e), easeCount - 1)]; }
std::optional<Ease> easeFromName(std::string_view n) {
  for (size_t i = 0; i < easeCount; ++i)
    if (n == easeNames[i])
      return Ease(i);
  return std::nullopt;
}
const char *blendName(Blend b) { return blendNames[std::min<size_t>(size_t(b), blendCount - 1)]; }
std::optional<Blend> blendFromName(std::string_view n) {
  for (size_t i = 0; i < blendCount; ++i)
    if (n == blendNames[i])
      return Blend(i);
  return std::nullopt;
}
float ease(Ease e, float t) {
  t = std::clamp(t, 0.f, 1.f);
  switch (e) {
  case Ease::Hold: return 0;
  case Ease::Linear: return t;
  case Ease::EaseIn: return t * t;
  case Ease::EaseOut: return 1 - (1 - t) * (1 - t);
  case Ease::EaseInOut: return t * t * (3 - 2 * t);
  case Ease::Tame: return t * t * t;
  case Ease::Tsume: return 1 - (1 - t) * (1 - t) * (1 - t);
  }
  return t;
}

size_t valueWidth(std::string_view target) {
  if (target.starts_with("object:"))
    return 5;
  if (target == "camera")
    return 7;
  if (target.starts_with("morph:") && target.size() > 6)
    return 1;
  if (lightIndex(target))
    return 7;
  if (boneIndex(target))
    return 3;
  if (actorIndex(target))
    return 5;
  if (isCel(target))
    return 1;
  if (target == "camera2d" || isPegbar(target))
    return 4;
  if (target == "photo")
    return 3;
  return 0;
}
namespace {
// "<prefix>:<digits>" as a number, within a sane width.
std::optional<int> numbered(std::string_view target, std::string_view prefix, size_t digits) {
  if (!target.starts_with(prefix) || target.size() == prefix.size() || target.size() > prefix.size() + digits)
    return std::nullopt;
  int n = 0;
  for (char c : target.substr(prefix.size())) {
    if (c < '0' || c > '9')
      return std::nullopt;
    n = n * 10 + (c - '0');
  }
  return n;
}
} // namespace
std::optional<int> lightIndex(std::string_view target) { return numbered(target, "light:", 4); }
std::string boneTarget(unsigned bone) { return "bone:" + std::to_string(bone); }
std::optional<int> boneIndex(std::string_view target) { return numbered(target, "bone:", 5); }
std::string actorTarget(unsigned actor) { return "actor:" + std::to_string(actor); }
std::optional<int> actorIndex(std::string_view target) { return numbered(target, "actor:", 4); }
bool isCel(std::string_view target) { return target.starts_with("cel:") && target.size() > 4; }
std::string celLayer(std::string_view target) { return isCel(target) ? std::string(target.substr(4)) : std::string(); }
const char *stylePresetName(size_t preset) {
  static const char *names[stylePresetCount]{"低画质", "アニメ風", "高画质"};
  return preset < stylePresetCount ? names[preset] : "";
}
RenderStyle stylePreset(size_t preset) {
  RenderStyle r; // the default is アニメ風, the standard TV 正片 look
  if (preset == 0) {
    // リミテッド: one flat shadow, a plain line of even weight, nothing in 撮影.
    r.outlineWidth = 1;
    r.shadow = {.66f, .64f, .7f};
    r.threshold = 0;
    r.highlight = 0;
    r.trace = 0;
    r.taper = 0;
    r.inner = 0;
  } else if (preset == 2) {
    // 劇場版: finer lines that thin with distance, a soft 明暗交界 with a hard highlight, and
    // 撮影 doing the rest — glow on the bright parts, a little diffusion and a warm パラ.
    r.outlineWidth = 1.2f;
    r.shadow = {.58f, .55f, .76f};
    r.threshold = .02f;
    r.highlight = .35f;
    r.trace = .45f;
    r.taper = .8f;
    r.inner = 1.4f;
    r.glow = 1.2f;
    r.diffusion = .25f;
    r.para = .2f;
    r.paraColor = {1, .72f, .5f};
    r.paraAngle = 0;
  }
  return r;
}
std::optional<size_t> matchStylePreset(const RenderStyle &look) {
  auto near = [](float a, float b) { return std::fabs(a - b) <= 1e-3f; };
  for (size_t i = 0; i < stylePresetCount; ++i) {
    auto p = stylePreset(i);
    bool same = p.toon == look.toon && p.outline == look.outline && near(p.outlineWidth, look.outlineWidth) &&
                near(p.threshold, look.threshold) && near(p.highlight, look.highlight) && near(p.trace, look.trace) &&
                near(p.taper, look.taper) && near(p.inner, look.inner) && near(p.glow, look.glow) &&
                near(p.diffusion, look.diffusion) && near(p.para, look.para) && near(p.paraAngle, look.paraAngle);
    for (size_t c = 0; c < 3; ++c)
      same = same && near(p.shadow[c], look.shadow[c]) && near(p.ink[c], look.ink[c]) &&
             (p.para == 0 || near(p.paraColor[c], look.paraColor[c]));
    if (same)
      return i;
  }
  return std::nullopt;
}
const std::vector<PaletteStyle> &defaultPalette() {
  static const std::vector<PaletteStyle> table{
      {"主线 黑", {30, 30, 36, 255}},     {"色线 影（红）", {214, 52, 60, 255}},
      {"色线 高光（蓝）", {40, 110, 220, 255}}, {"肤 普通", {255, 228, 212, 255}},
      {"肤 影", {236, 182, 170, 255}},    {"肤 腮红", {248, 170, 170, 255}},
      {"发 普通", {92, 74, 120, 255}},    {"发 影", {62, 48, 92, 255}},
      {"发 高光", {168, 150, 206, 255}},  {"眼 白", {255, 255, 255, 255}},
      {"眼 虹膜", {70, 130, 196, 255}},   {"眼 虹膜影", {36, 70, 130, 255}},
      {"眼 瞳", {20, 24, 40, 255}},       {"口 内", {170, 60, 70, 255}},
      {"衣 普通", {236, 238, 246, 255}},  {"衣 影", {176, 182, 206, 255}},
      {"领结 红", {220, 60, 70, 255}},    {"背景 天空", {126, 192, 240, 255}},
      {"背景 云", {250, 252, 255, 255}},  {"背景 草地", {120, 186, 96, 255}},
      {"背景 远山", {120, 150, 190, 255}}};
  return table;
}
bool isPegbar(std::string_view target) { return target.starts_with("pegbar:") && target.size() > 7; }
std::string pegbarLayer(std::string_view target) {
  return isPegbar(target) ? std::string(target.substr(7)) : std::string();
}
std::string objectTarget(uint64_t id) { return "object:" + std::to_string(id); }
std::optional<uint64_t> objectId(std::string_view target) {
  if (!target.starts_with("object:") || target.size() == 7)
    return std::nullopt;
  uint64_t id = 0;
  for (char c : target.substr(7)) {
    if (c < '0' || c > '9')
      return std::nullopt;
    id = id * 10 + uint64_t(c - '0');
  }
  return id;
}

int Timeline::find(std::string_view target) const {
  for (size_t i = 0; i < tracks.size(); ++i)
    if (tracks[i].target == target)
      return int(i);
  return -1;
}
size_t Timeline::ensure(std::string_view target, std::string_view name) {
  require(valueWidth(target) > 0, "unknown animation target");
  if (auto i = find(target); i >= 0)
    return size_t(i);
  Track t;
  t.target = target;
  t.name = name.empty() ? std::string(target) : std::string(name);
  tracks.push_back(std::move(t));
  return tracks.size() - 1;
}
void Timeline::put(size_t track, Key key) {
  auto &t = tracks.at(track);
  require(key.frame >= 0 && key.frame < frames, "key frame outside the timeline");
  require(key.value.size() == valueWidth(t.target), "key value does not fit its track");
  for (float v : key.value)
    require(std::isfinite(v), "key value must be finite");
  auto at = std::lower_bound(t.keys.begin(), t.keys.end(), key.frame,
                             [](const Key &k, int f) { return k.frame < f; });
  if (at != t.keys.end() && at->frame == key.frame)
    *at = std::move(key);
  else
    t.keys.insert(at, std::move(key));
}
bool Timeline::erase(size_t track, int frame) {
  auto &keys = tracks.at(track).keys;
  auto at = std::find_if(keys.begin(), keys.end(), [&](const Key &k) { return k.frame == frame; });
  if (at == keys.end())
    return false;
  keys.erase(at);
  return true;
}
bool Timeline::move(size_t track, int from, int to) {
  auto &keys = tracks.at(track).keys;
  require(to >= 0 && to < frames, "key frame outside the timeline");
  auto at = std::find_if(keys.begin(), keys.end(), [&](const Key &k) { return k.frame == from; });
  if (at == keys.end() || from == to)
    return false;
  Key k = std::move(*at);
  keys.erase(at);
  k.frame = to;
  put(track, std::move(k)); // a key already at `to` is replaced, as when dragging in Animate
  return true;
}
size_t Timeline::shift(size_t track, int at, int by) {
  auto &keys = tracks.at(track).keys;
  require(at >= 0 && at < frames, "frame outside the timeline");
  if (by == 0)
    return 0;
  std::vector<Key> moved, kept;
  for (auto &k : keys)
    (k.frame >= at ? moved : kept).push_back(k);
  size_t count = 0;
  for (auto &k : moved) {
    int to = k.frame + by;
    if (to < at || to >= frames) // off the end, or pulled before the gap it is closing
      continue;
    k.frame = to;
    kept.push_back(std::move(k));
    ++count;
  }
  std::sort(kept.begin(), kept.end(), [](const Key &a, const Key &b) { return a.frame < b.frame; });
  keys = std::move(kept);
  return count;
}
bool Timeline::setEase(size_t track, int frame, Ease e) {
  for (auto &k : tracks.at(track).keys)
    if (k.frame == frame) {
      k.ease = e;
      return true;
    }
  return false;
}
int Timeline::exposed(int frame) const {
  frame = std::clamp(frame, 0, frames - 1);
  return frame - frame % std::max(1, onN);
}
int Timeline::exposed(const Track &t, int frame) const {
  frame = std::clamp(frame, 0, frames - 1);
  return frame - frame % std::max(1, exposure(t));
}
bool Timeline::mixedExposure() const {
  return std::any_of(tracks.begin(), tracks.end(), [&](auto &t) { return t.onN > 0 && t.onN != onN; });
}
bool Timeline::held(int frame) const {
  if (frame <= 0 || frame >= frames)
    return false;
  for (auto &t : tracks)
    if (!t.hidden && !t.keys.empty() && frame % std::max(1, exposure(t)) == 0)
      return false;
  return true;
}
RenderStyle Timeline::style(double frame) const {
  RenderStyle s = render;
  if (int i = find("photo"); i >= 0 && !tracks[size_t(i)].hidden)
    if (auto v = sample(tracks[size_t(i)], frame)) {
      s.glow = std::clamp((*v)[0], 0.f, 4.f);
      s.diffusion = std::clamp((*v)[1], 0.f, 1.f);
      s.para = std::clamp((*v)[2], 0.f, 1.f);
    }
  return s;
}
size_t Timeline::bake(size_t index, int step) {
  auto &t = tracks.at(index);
  require(!isCel(t.target), "cel layers are already held drawings");
  require(step >= 1 && step <= 100, "bake step must be 1..100 frames");
  if (t.keys.size() < 2)
    return t.keys.size();
  Track smooth = t;
  smooth.onN = 1; // sample the motion itself, not its exposure
  int first = t.keys.front().frame, last = t.keys.back().frame;
  std::set<int> at;
  for (int f = first; f <= last; f += step)
    at.insert(f);
  for (auto &k : t.keys)
    at.insert(k.frame);
  // Turning points: a component changes direction there, so the pose is an extreme (原画).
  std::vector<float> before = *sample(smooth, first);
  for (int f = first + 1; f < last; ++f) {
    auto now = *sample(smooth, f), next = *sample(smooth, f + 1);
    for (size_t c = 0; c < now.size(); ++c) {
      float a = now[c] - before[c], b = next[c] - now[c];
      if ((a > 1e-6f && b < -1e-6f) || (a < -1e-6f && b > 1e-6f)) {
        at.insert(f);
        break;
      }
    }
    before = now;
  }
  std::vector<Key> keys;
  for (int f : at)
    keys.push_back({f, Ease::Hold, *sample(smooth, f)});
  keys.back().ease = t.keys.back().ease;
  t.keys = std::move(keys);
  t.onN = 0;
  return t.keys.size();
}
std::optional<std::vector<float>> Timeline::sample(const Track &t, double frame) const {
  if (t.keys.empty())
    return std::nullopt;
  double f = exposure(t) > 1 ? double(exposed(t, int(std::floor(frame)))) : std::clamp(frame, 0.0, double(frames - 1));
  if (f <= t.keys.front().frame)
    return t.keys.front().value;
  if (f >= t.keys.back().frame)
    return t.keys.back().value;
  auto next = std::upper_bound(t.keys.begin(), t.keys.end(), f,
                               [](double v, const Key &k) { return v < k.frame; });
  auto &b = *next, &a = *(next - 1);
  if (isCel(t.target))
    return a.value; // a drawing stays until the next one is exposed
  float s = ease(a.ease, float((f - a.frame) / double(b.frame - a.frame)));
  std::vector<float> out(a.value.size());
  for (size_t i = 0; i < out.size(); ++i)
    out[i] = a.value[i] + (b.value[i] - a.value[i]) * s;
  return out;
}
std::vector<int> Timeline::keyFrames() const {
  std::set<int> all;
  for (auto &t : tracks)
    for (auto &k : t.keys)
      all.insert(k.frame);
  return {all.begin(), all.end()};
}
void Timeline::validate() const {
  require(fps >= 1 && fps <= 120, "frame rate must be 1..120");
  require(frames >= 1 && frames <= 100000, "length must be 1..100000 frames");
  require(onN >= 1 && onN <= 4, "exposure must be on 1s..4s");
  require(std::isfinite(render.outlineWidth) && render.outlineWidth >= 0 && render.outlineWidth <= 8,
          "outline width must be 0..8");
  require(onion.before >= 0 && onion.before <= 5 && onion.after >= 0 && onion.after <= 5 && onion.spacing >= 1 &&
              onion.spacing <= 100,
          "onion skin: up to 5 ghosts each side, spacing 1..100");
  require((exportWidth == 0 && exportHeight == 0) ||
              (exportWidth >= 16 && exportWidth <= 7680 && exportHeight >= 16 && exportHeight <= 4320),
          "export size must be 16..7680 x 16..4320 (or 0 x 0)");
  require(paperWidth >= 64 && paperWidth <= 4096 && paperHeight >= 64 && paperHeight <= 4096,
          "paper size must be 64..4096");
  auto &r = render;
  require(std::all_of(r.shadow.begin(), r.shadow.end(), unit) && std::all_of(r.ink.begin(), r.ink.end(), unit) &&
              std::all_of(r.paraColor.begin(), r.paraColor.end(), unit),
          "colours must be 0..1");
  require(std::isfinite(r.threshold) && r.threshold >= -1 && r.threshold <= 1, "shadow threshold must be -1..1");
  require(unit(r.highlight) && unit(r.trace) && unit(r.taper) && unit(r.diffusion) && unit(r.para),
          "highlight, colour trace, taper, diffusion and gradient must be 0..1");
  require(std::isfinite(r.inner) && r.inner >= 0 && r.inner <= 2, "inner line strength must be 0..2");
  require(std::isfinite(r.glow) && r.glow >= 0 && r.glow <= 4, "glow must be 0..4");
  require(std::isfinite(r.paraAngle) && r.paraAngle >= -360 && r.paraAngle <= 360, "gradient angle must be -360..360");
  require(palette.size() <= 255, "色指定表 holds at most 255 colours"); // style ids are one byte
  for (auto &s : palette) {
    require(!s.name.empty() && s.name.size() <= 64, "色指定 needs a name of at most 64 bytes");
    require(s.name.find('\n') == std::string::npos, "色指定 name cannot span lines");
  }
  std::set<std::string> seen;
  for (auto &t : tracks) {
    require(valueWidth(t.target) > 0, "unknown animation target");
    require(seen.insert(t.target).second, "two tracks animate the same target");
    require(t.onN >= 0 && t.onN <= 4, "track exposure must be on 1s..4s (0 = the timeline's)");
    require(unit(t.opacity), "layer opacity must be 0..1");
    require(size_t(t.blend) < blendCount, "unknown layer blend mode");
    for (size_t i = 0; i < t.keys.size(); ++i) {
      auto &k = t.keys[i];
      require(k.frame >= 0 && k.frame < frames, "key frame outside the timeline");
      require(i == 0 || t.keys[i - 1].frame < k.frame, "keys out of order");
      require(k.value.size() == valueWidth(t.target), "key value does not fit its track");
      require(size_t(k.ease) < easeCount, "unknown ease");
      for (float v : k.value)
        require(std::isfinite(v), "key value must be finite");
      if (isCel(t.target))
        require(k.value[0] >= 0 && k.value[0] <= 9999 && k.value[0] == std::floor(k.value[0]),
                "cel drawing number must be 0..9999");
    }
  }
}

Timeline parseTimeline(const std::string &text) {
  std::istringstream f(text);
  std::string magic;
  int version = 0;
  require(bool(f >> magic >> version) && magic == "rmetimeline" && version >= 1 && version <= 6,
          "not a RollingAnime timeline");
  Timeline t;
  std::string word;
  size_t count = 0;
  require(bool(f >> word >> t.fps >> word >> t.frames >> word >> t.onN), "timeline header damaged");
  int toon = 1, outline = 1;
  require(bool(f >> word >> toon >> outline >> t.render.outlineWidth) && word == "render", "render style damaged");
  t.render.toon = toon != 0;
  t.render.outline = outline != 0;
  if (version >= 2) {
    int onion = 0, mode = 0;
    require(bool(f >> word >> onion >> t.onion.before >> t.onion.after >> t.onion.spacing) && word == "onion",
            "onion settings damaged");
    require(bool(f >> word >> t.exportWidth >> t.exportHeight) && word == "export", "export size damaged");
    require(bool(f >> word >> t.paperWidth >> t.paperHeight >> mode) && word == "paper", "paper settings damaged");
    t.onion.enabled = onion != 0;
    t.mode2d = mode != 0;
  }
  if (version >= 3) {
    auto &r = t.render;
    int layers = 0, over = 0;
    require(bool(f >> word >> r.shadow[0] >> r.shadow[1] >> r.shadow[2] >> r.threshold >> r.highlight) &&
                word == "shade",
            "shade settings damaged");
    require(bool(f >> word >> r.ink[0] >> r.ink[1] >> r.ink[2] >> r.trace >> r.taper >> r.inner) && word == "ink",
            "line settings damaged");
    require(bool(f >> word >> r.glow >> r.diffusion >> r.para >> r.paraColor[0] >> r.paraColor[1] >> r.paraColor[2] >>
                 r.paraAngle) &&
                word == "photo",
            "photo settings damaged");
    require(bool(f >> word >> layers >> over) && word == "layers", "layer settings damaged");
    t.exportLayers = layers != 0;
    t.celsOver3d = over != 0;
    if (version >= 6) { // 赛璐璐吃撮影 joined the line in the sixth version
      int inPhoto = 0;
      require(bool(f >> inPhoto), "layer settings damaged");
      t.celsInPhoto = inPhoto != 0;
    }
  }
  if (version >= 5) {
    size_t styles = 0;
    require(bool(f >> word >> styles) && word == "palette" && styles <= 255, "色指定表 damaged");
    t.palette.clear();
    for (size_t i = 0; i < styles; ++i) {
      PaletteStyle s;
      int rgba[4]{};
      require(bool(f >> std::quoted(s.name) >> rgba[0] >> rgba[1] >> rgba[2] >> rgba[3]), "色指定 damaged");
      for (int c = 0; c < 4; ++c) {
        require(rgba[c] >= 0 && rgba[c] <= 255, "色指定 colour out of range");
        s.color[size_t(c)] = uint8_t(rgba[c]);
      }
      t.palette.push_back(std::move(s));
    }
  }
  require(bool(f >> word >> count) && word == "tracks" && count <= 10000, "track list damaged");
  for (size_t i = 0; i < count; ++i) {
    Track track;
    int hidden = 0, locked = 0;
    size_t keys = 0;
    std::string blend;
    require(bool(f >> std::quoted(track.name) >> std::quoted(track.target) >> hidden >> locked) &&
                (version < 3 || bool(f >> track.onN)) &&
                (version < 4 || bool(f >> track.opacity >> blend)) && bool(f >> keys) && keys <= 100000,
            "track damaged");
    if (version >= 4) {
      auto parsed = blendFromName(blend);
      require(bool(parsed), "unknown layer blend mode");
      track.blend = *parsed;
    }
    track.hidden = hidden != 0;
    track.locked = locked != 0;
    auto width = valueWidth(track.target);
    for (size_t k = 0; k < keys; ++k) {
      Key key;
      std::string e;
      require(bool(f >> key.frame >> e), "key damaged");
      auto parsed = easeFromName(e);
      require(bool(parsed), "unknown ease");
      key.ease = *parsed;
      key.value.resize(width);
      for (auto &v : key.value)
        require(bool(f >> v), "key value damaged");
      track.keys.push_back(std::move(key));
    }
    t.tracks.push_back(std::move(track));
  }
  t.validate();
  return t;
}
std::string timelineText(const Timeline &t) {
  t.validate();
  std::ostringstream f;
  f << "rmetimeline 6\n"
    << "fps " << t.fps << " frames " << t.frames << " on " << t.onN << '\n'
    << "render " << int(t.render.toon) << ' ' << int(t.render.outline) << ' ' << t.render.outlineWidth << '\n'
    << "onion " << int(t.onion.enabled) << ' ' << t.onion.before << ' ' << t.onion.after << ' ' << t.onion.spacing
    << '\n'
    << "export " << t.exportWidth << ' ' << t.exportHeight << '\n'
    << "paper " << t.paperWidth << ' ' << t.paperHeight << ' ' << int(t.mode2d) << '\n';
  f << std::setprecision(9);
  auto &r = t.render;
  f << "shade " << r.shadow[0] << ' ' << r.shadow[1] << ' ' << r.shadow[2] << ' ' << r.threshold << ' ' << r.highlight
    << '\n'
    << "ink " << r.ink[0] << ' ' << r.ink[1] << ' ' << r.ink[2] << ' ' << r.trace << ' ' << r.taper << ' ' << r.inner
    << '\n'
    << "photo " << r.glow << ' ' << r.diffusion << ' ' << r.para << ' ' << r.paraColor[0] << ' ' << r.paraColor[1] << ' '
    << r.paraColor[2] << ' ' << r.paraAngle << '\n'
    << "layers " << int(t.exportLayers) << ' ' << int(t.celsOver3d) << ' ' << int(t.celsInPhoto) << '\n'
    << "palette " << t.palette.size() << '\n';
  for (auto &s : t.palette)
    f << std::quoted(s.name) << ' ' << int(s.color[0]) << ' ' << int(s.color[1]) << ' ' << int(s.color[2]) << ' '
      << int(s.color[3]) << '\n';
  f << "tracks " << t.tracks.size() << '\n';
  for (auto &track : t.tracks) {
    f << std::quoted(track.name) << ' ' << std::quoted(track.target) << ' ' << int(track.hidden) << ' '
      << int(track.locked) << ' ' << track.onN << ' ' << track.opacity << ' ' << blendName(track.blend) << ' '
      << track.keys.size() << '\n';
    for (auto &k : track.keys) {
      f << ' ' << k.frame << ' ' << easeName(k.ease);
      for (float v : k.value)
        f << ' ' << v;
      f << '\n';
    }
  }
  return f.str();
}
Timeline readTimeline(const std::string &path) {
  std::ifstream f(pathOf(path), std::ios::binary);
  if (!f)
    throw std::runtime_error("cannot open timeline: " + path);
  std::ostringstream all;
  all << f.rdbuf();
  return parseTimeline(all.str());
}
void saveTimeline(const std::string &path, const Timeline &t) {
  auto text = timelineText(t);
  auto file = pathOf(path);
  if (file.has_parent_path())
    std::filesystem::create_directories(file.parent_path());
  auto temp = file;
  temp += L".tmp";
  {
    std::ofstream f(temp, std::ios::binary | std::ios::trunc);
    if (!f)
      throw std::runtime_error("cannot write timeline: " + path);
    f << text;
    if (!f)
      throw std::runtime_error("cannot write timeline: " + path);
  }
  std::filesystem::rename(temp, file);
}
std::string timesheetCsv(const Timeline &t) {
  t.validate();
  auto cell = [](std::string s) {
    if (s.find_first_of(",\"\n") == std::string::npos)
      return s;
    std::string q = "\"";
    for (char c : s)
      q += c == '"' ? std::string("\"\"") : std::string(1, c);
    return q + "\"";
  };
  std::ostringstream out;
  out << "\xEF\xBB\xBF"; // UTF-8 BOM so spreadsheet programs read the Chinese headings
  out << "RollingAnime 律表,fps," << t.fps << ",拍," << t.onN << ",总帧数," << t.frames << '\n';
  out << "帧,秒+帧";
  for (auto &track : t.tracks)
    out << ',' << cell(track.name);
  out << '\n';
  for (int f = 0; f < t.frames; ++f) {
    out << f + 1 << ',' << f / t.fps << '+' << f % t.fps;
    for (auto &track : t.tracks) {
      out << ',';
      for (size_t i = 0; i < track.keys.size(); ++i) {
        auto &k = track.keys[i];
        bool cel = isCel(track.target);
        if (k.frame == f) {
          if (cel && k.value[0] == 0)
            out << "×"; // blank cel
          else if (cel)
            out << int(k.value[0]);
          else
            out << i + 1;
          break;
        }
        bool last = i + 1 == track.keys.size();
        bool inside = k.frame < f && (last ? cel && k.value[0] != 0 : track.keys[i + 1].frame > f);
        if (inside) {
          if (k.ease != Ease::Hold || (cel && k.value[0] != 0))
            out << '|';
          break;
        }
      }
    }
    out << '\n';
  }
  return out.str();
}
} // namespace rme::anime
