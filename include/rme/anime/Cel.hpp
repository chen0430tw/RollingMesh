#pragma once
// RollingAnime 2D cels: hand-drawn drawings on paper, painted and composited the way
// a Japanese anime pipeline does it (作画 → 仕上げ → 撮影). CPU only and independent
// of any window, so drawing, painting and the final frame are unit tested.
#include "rme/anime/Timeline.hpp"
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace rme::anime {
using Color = std::array<uint8_t, 4>; // straight RGBA

struct Image {
  int width = 0, height = 0;
  std::vector<uint8_t> rgba; // straight alpha, row major, width*height*4
  Image() = default;
  Image(int w, int h, Color fill = {0, 0, 0, 0});
  bool empty() const { return width == 0 || height == 0; }
  uint8_t *at(int x, int y) { return rgba.data() + (size_t(y) * width + x) * 4; }
  const uint8_t *at(int x, int y) const { return rgba.data() + (size_t(y) * width + x) * 4; }
};

struct StrokePoint {
  float x = 0, y = 0, pressure = 1;
};
struct Brush {
  float size = 4;         // diameter in paper pixels at full pressure
  Color color{20, 20, 28, 255};
  bool erase = false;
  bool pressureSize = true; // pen pressure thins the line (入り抜き)
};
// 手ブレ補正: pulls each point towards the running average; 0 = raw input, 1 = heavy.
std::vector<StrokePoint> stabilize(const std::vector<StrokePoint> &, float strength);
// Anti-aliased round brush along the polyline; the line tapers with pressure.
void stroke(Image &, const std::vector<StrokePoint> &, const Brush &);

struct FillOptions {
  int gap = 2;      // line gaps up to this many pixels still close the area (隙間閉じ)
  int bleed = 2;    // paint creeps this far under the line so no white halo remains
  uint8_t lineAlpha = 96; // pixels at least this opaque count as line
};
// Paint bucket (PaintMan style): fills the area around (x, y) bounded by line pixels
// of the same image. Returns the number of pixels painted (0 when (x, y) is a line).
size_t fill(Image &, int x, int y, Color, const FillOptions & = {});

// The colour under (x, y), or transparent outside.
Color pick(const Image &, int x, int y);

struct Camera2D {
  float x = 0, y = 0, zoom = 1, rotation = 0; // pan in paper pixels, rotation in degrees
};
Camera2D camera2d(const Timeline &, double frame);

// Drawing lookup: the image of drawing `number` of `layer`, or nullptr.
using Drawings = std::function<const Image *(const std::string &layer, int number)>;
// Final frame (撮影): cel layers of the timeline at frame, the first track on top, seen
// through the 2D camera, at width x height. Paper colour shows where no cel covers.
Image compose(const Timeline &, double frame, const Drawings &, int width, int height,
              Color paper = {255, 255, 255, 255});
// Drawing number shown on layer at frame (0 = none).
int exposedDrawing(const Timeline &, const std::string &layer, double frame);
// Previous / next different drawing exposed on the layer around frame (light table).
int neighbourDrawing(const Timeline &, const std::string &layer, double frame, int direction);
// Copy of image with every opaque pixel turned into tint at the given opacity (onion skin).
Image tinted(const Image &, Color tint, float opacity);
// src over dst, both the same size.
void over(Image &dst, const Image &src);
} // namespace rme::anime
