#pragma once
// RollingAnime timeline: keyframe tracks over a fixed frame grid, in the manner of
// Flash / Animate layers (keyframes + tweens), RETAS / Clip Studio timesheets
// (frames exposed on 1s, 2s or 3s) and camera work. CPU only, so it is shared by
// the editor window, the renderer loop and the tests.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rme::anime {
// How the value travels from a key to the next one.
enum class Ease : uint8_t { Hold, Linear, EaseIn, EaseOut, EaseInOut };
const char *easeName(Ease);
std::optional<Ease> easeFromName(std::string_view);
float ease(Ease, float t);

struct Key {
  int frame = 0;
  Ease ease = Ease::Linear;
  std::vector<float> value;
};
// target:
//   "object:<id>"   placed object: x y z yaw(deg) scale
//   "camera"        view: target x y z, yaw, pitch, distance, fov (radians)
//   "morph:<name>"  expression of the MMD model: weight 0..1
//   "light:<n>"     scene light n (0-based): x y z (direction when directional), r g b, intensity
//   "cel:<layer>"   2D cel layer: drawing number exposed (0 = blank); always held, never tweened
//   "camera2d"      2D camera work: pan x, pan y (paper pixels), zoom, rotation (degrees)
struct Track {
  std::string name, target;
  bool hidden = false, locked = false;
  std::vector<Key> keys; // ascending frames, at most one per frame
};
size_t valueWidth(std::string_view target);
std::string objectTarget(uint64_t id);
std::optional<uint64_t> objectId(std::string_view target);
std::optional<int> lightIndex(std::string_view target);
bool isCel(std::string_view target);
std::string celLayer(std::string_view target); // name after "cel:"

struct RenderStyle {
  bool toon = true, outline = true;
  float outlineWidth = 1.5f; // pixels at 1080p
};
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

  int find(std::string_view target) const;
  // Index of the track for target, made (with name) when missing.
  size_t ensure(std::string_view target, std::string_view name);
  void put(size_t track, Key);
  bool erase(size_t track, int frame);
  bool move(size_t track, int from, int to);
  bool setEase(size_t track, int frame, Ease);
  // Frame actually shown for frame under the 1s/2s/3s exposure.
  int exposed(int frame) const;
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
