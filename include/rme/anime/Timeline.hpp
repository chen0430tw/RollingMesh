#pragma once
// RollingAnime timeline: keyframe tracks over a fixed frame grid, in the manner of
// Flash / Animate layers (keyframes + tweens), RETAS / Clip Studio timesheets
// (frames exposed on 1s, 2s or 3s) and camera work. CPU only, so it is shared by
// the editor window, the renderer loop and the tests.
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rme::anime {
// How the value travels from a key to the next one. Tame (タメ) lingers at the start and
// then moves fast; Tsume (ツメ) packs the in-betweens towards the next key.
enum class Ease : uint8_t { Hold, Linear, EaseIn, EaseOut, EaseInOut, Tame, Tsume };
constexpr size_t easeCount = 7;
const char *easeName(Ease);
std::optional<Ease> easeFromName(std::string_view);
float ease(Ease, float t);

// How a 2D cel layer sits on the layers under it (レイヤー合成). Normal is the plain cel pile;
// the others are the 撮影 modes: Add for 透過光 and flares, Screen for haze and soft light,
// Multiply for shadows and 影ベタ laid over the picture.
enum class Blend : uint8_t { Normal, Add, Screen, Multiply };
constexpr size_t blendCount = 4;
const char *blendName(Blend);
std::optional<Blend> blendFromName(std::string_view);

struct Key {
  int frame = 0;
  Ease ease = Ease::Linear;
  std::vector<float> value;
};
// target:
//   "object:<id>"   placed object: x y z yaw(deg) scale
//   "camera"        view: target x y z, yaw, pitch, distance, fov (radians)
//   "morph:<name>"  expression of the MMD model: weight 0..1
//   "bone:<n>"      bone n of the MMD model (0-based): local rotation x y z in degrees, added
//                   on top of the motion, as the 动作 panel's keys are
//   "pegbar:<name>" 動画台 of one cel layer: pan x y in paper pixels, zoom, rotation in
//                   degrees, around the middle of the paper. Each layer moves on its own,
//                   so a BG can pan while the character layer stays put (multiplane).
//   "light:<n>"     scene light n (0-based): x y z (direction when directional), r g b, intensity
//   "cel:<layer>"   2D cel layer: drawing number exposed (0 = blank); always held, never tweened
//   "camera2d"      2D camera work: pan x, pan y (paper pixels), zoom, rotation (degrees)
//   "actor:<n>"     三渲二 actor n of the scene (0-based): x, z, yaw in degrees, clip number
//                   (stepped, not tweened) and the time in that clip, in seconds. The figure
//                   stands on the floor, so a cut renders the same pose every time.
//   "photo"         撮影 effects: glow (透過光), diffusion (ディフュージョン), gradient overlay (パラ)
struct Track {
  std::string name, target;
  bool hidden = false, locked = false;
  int onN = 0; // own exposure (1..4: on 1s..4s); 0 follows the timeline
  // 2D cel layers only: how the layer is laid over the ones under it.
  float opacity = 1; // 0..1
  Blend blend = Blend::Normal;
  std::vector<Key> keys; // ascending frames, at most one per frame
};
size_t valueWidth(std::string_view target);
std::string objectTarget(uint64_t id);
std::optional<uint64_t> objectId(std::string_view target);
std::optional<int> lightIndex(std::string_view target);
std::string boneTarget(unsigned bone);
std::optional<int> boneIndex(std::string_view target);
std::string actorTarget(unsigned actor);
std::optional<int> actorIndex(std::string_view target);
bool isCel(std::string_view target);
std::string celLayer(std::string_view target); // name after "cel:"
bool isPegbar(std::string_view target);
std::string pegbarLayer(std::string_view target); // name after "pegbar:"

struct RenderStyle {
  bool toon = true, outline = true;
  float outlineWidth = 1.5f; // pixels at 1080p
  // 色指定: colour the shaded side takes (times the surface colour), where the light/shadow
  // border sits (-1..1 on N·L) and how strong the hard highlight is.
  std::array<float, 3> shadow{.62f, .56f, .78f};
  float threshold = .05f, highlight = 0;
  // Lines: colour, how much each line takes the colour of its own surface (色トレス), how much
  // nearer lines get thicker (0..1) and how strong the inner lines (creases) are (0..2).
  std::array<float, 3> ink{.02f, .015f, .025f};
  float trace = .25f, taper = .5f, inner = 1;
  // 撮影: glow on bright parts, overall soft diffusion, gradient overlay of paraColor
  // coming from paraAngle degrees (0 = from the top).
  float glow = 0, diffusion = 0, para = 0;
  std::array<float, 3> paraColor{1, .72f, .5f};
  float paraAngle = 0;
  bool operator==(const RenderStyle &) const = default;
};
// 画风预设: the three looks a cut can be shot in, from the same drawings and the same scene.
//   0 低画质   リミテッド: flat colour, plain lines, no 撮影 — a cheap TV episode.
//   1 アニメ風 TV 正片: the standard look — 色トレス lines, lilac shadow, no bloom.
//   2 高画质   劇場版: thin tapered lines, soft 明暗交界 with a highlight, 撮影 on.
constexpr size_t stylePresetCount = 3;
const char *stylePresetName(size_t preset);  // 低画质 / アニメ風 / 高画质
RenderStyle stylePreset(size_t preset);      // what that preset sets the whole look to
// Which preset a look is, or nothing when it has been changed by hand (自定义).
std::optional<size_t> matchStylePreset(const RenderStyle &);
// 色指定表: one colour of the palette the cut is painted with. A drawing records which style
// painted each of its pixels, so changing a colour here repaints every drawing that used it,
// the way Toonz keeps the painting and the palette apart.
struct PaletteStyle {
  std::string name;
  std::array<uint8_t, 4> color{0, 0, 0, 255};
  bool operator==(const PaletteStyle &) const = default;
};
// The 色指定表 a new cut starts from: line colours first, then the flat and shadow pairs.
const std::vector<PaletteStyle> &defaultPalette();

// Ghosts of animated objects before (blue) and after (green) the current frame.
struct Onion {
  bool enabled = false;
  int before = 2, after = 2, spacing = 3; // ghosts each side, frames between ghosts
};

struct Timeline {
  int fps = 24, frames = 120;
  int onN = 1; // frames exposed on 1s, 2s, 3s or 4s (一拍一 / 一拍二 / 一拍三)
  std::vector<Track> tracks;
  RenderStyle render;
  Onion onion;
  int exportWidth = 0, exportHeight = 0;      // 0 = the viewport (3D) or the paper (2D)
  bool mode2d = false;                        // hand-drawn cel mode
  int paperWidth = 1920, paperHeight = 1080;  // 2D drawing paper
  bool exportLayers = false;                  // also export colour / line / cel layers as transparent PNGs
  bool celsOver3d = false;                    // 3D mode: cel layers composited over the 3D picture
  // 赛璐璐吃撮影: lay those drawings in before the 撮影 pass instead of on the finished frame,
  // so glow, diffusion and the gradient reach them too (and so do the AO and the 3D ink lines).
  bool celsInPhoto = false;
  std::vector<PaletteStyle> palette = defaultPalette(); // 色指定表, styles numbered from 1

  int find(std::string_view target) const;
  // Index of the track for target, made (with name) when missing.
  size_t ensure(std::string_view target, std::string_view name);
  void put(size_t track, Key);
  bool erase(size_t track, int frame);
  bool move(size_t track, int from, int to);
  // 律表 editing: every key of the track from `at` on moves `by` frames (+1 opens a gap at
  // `at`, -1 closes it). Keys pushed off either end are dropped. Returns how many moved.
  size_t shift(size_t track, int at, int by);
  bool setEase(size_t track, int frame, Ease);
  // Frame actually shown for frame under the 1s/2s/3s exposure.
  int exposed(int frame) const;
  // The same for one track (its own exposure when it has one).
  int exposed(const Track &, int frame) const;
  int exposure(const Track &t) const { return t.onN > 0 ? t.onN : onN; }
  // Some track is exposed on other numbers than the timeline.
  bool mixedExposure() const;
  // Frame looks exactly like frame - 1: no track exposes a new drawing on it. (Anything else
  // following the timeline clock, such as an MMD motion, goes by `exposed`.)
  bool held(int frame) const;
  // Look at frame: the render style with the "photo" track applied.
  RenderStyle style(double frame) const;
  // Turns the tweened motion of track into held keys every `step` frames (コマ打ち), keeping
  // the original keys and every turning point (extreme) of the motion. Returns the key count.
  size_t bake(size_t track, int step);
  double seconds(double frame) const { return frame / fps; }
  // Value of track at frame (exposure applied); empty without keys.
  std::optional<std::vector<float>> sample(const Track &, double frame) const;
  std::vector<int> keyFrames() const;
  void validate() const;
};

std::string timelineText(const Timeline &);
Timeline parseTimeline(const std::string &text);
Timeline readTimeline(const std::string &utf8Path);
void saveTimeline(const std::string &utf8Path, const Timeline &);
// Exposure sheet (律表 / X-sheet) as CSV: one row per frame, one column per track.
// A key shows its drawing number, tweened frames "|", held frames stay empty.
std::string timesheetCsv(const Timeline &);
} // namespace rme::anime
