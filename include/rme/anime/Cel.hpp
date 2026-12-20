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
  // 色指定表の記録: for each pixel, which palette style painted it (0 = none, else the style's
  // 1-based number) and how much of the pixel's colour is that style's (255 = all of it, less
  // where a line is blended over it). With these, changing a palette colour repaints the
  // drawing exactly. Empty until a tool paints with a style; both planes are width*height.
  std::vector<uint8_t> style, share;
  Image() = default;
  Image(int w, int h, Color fill = {0, 0, 0, 0});
  bool empty() const { return width == 0 || height == 0; }
  bool tracked() const { return style.size() == size_t(width) * height && share.size() == style.size(); }
  void track();   // make the planes (all zero) if they are not there yet
  void untrack(); // drop them: after pixels move, the record no longer fits the picture
  // Records that a style painted this pixel (style 0 = a colour outside the 色指定表).
  void painted(size_t pixel, uint8_t style, uint8_t share);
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
  uint8_t style = 0;        // which 色指定表 colour this is, 0 = outside the palette
};
// 手ブレ補正: pulls each point towards the running average; 0 = raw input, 1 = heavy.
std::vector<StrokePoint> stabilize(const std::vector<StrokePoint> &, float strength);
// Anti-aliased round brush along the polyline; the line tapers with pressure.
void stroke(Image &, const std::vector<StrokePoint> &, const Brush &);

struct FillOptions {
  int gap = 2;      // line gaps up to this many pixels still close the area (隙間閉じ)
  int bleed = 2;    // paint creeps this far under the line so no white halo remains
  uint8_t lineAlpha = 96; // pixels at least this opaque count as line
  uint8_t style = 0;      // which 色指定表 colour the paint is, 0 = outside the palette
};
// Paint bucket (PaintMan style): fills the area around (x, y) bounded by line pixels
// of the same image. Returns the number of pixels painted (0 when (x, y) is a line).
size_t fill(Image &, int x, int y, Color, const FillOptions & = {});

// The colour under (x, y), or transparent outside.
Color pick(const Image &, int x, int y);

// 線撮り / クリンナップ of a scanned pencil drawing (what Studio Ghibli's GTS does at the
// scanner): the paper goes away and the lines become clean ink, keeping the grey ramp
// between the two thresholds as an antialiased edge.
struct CleanupOptions {
  uint8_t style = 0;        // which 色指定表 colour the lines become, 0 = outside the palette
  uint8_t ink = 150;        // grey at or below this is a solid line
  uint8_t paper = 225;      // grey at or above this is bare paper
  Color color{20, 20, 28, 255}; // the line colour, unless the scan's own is kept
  bool keepColor = false;   // keep the scan's colours (blue pencil 下書き, red 影線)
};
Image cleanup(const Image &, const CleanupOptions & = {});

// 塗り残しチェック: the paper left inside the lines, as a mask to show over the drawing.
// Paper that reaches the edge of the sheet is the outside, so only enclosed holes show.
Image unpainted(const Image &, Color highlight = {255, 40, 40, 150}, const FillOptions & = {});

// 色指定: every pixel the drawing records as painted with `style` goes from `from` to `to`,
// the soft edge under a line included. Returns how many pixels changed. A drawing with no
// record (an imported image, or one transformed since) is left alone.
size_t recolor(Image &, uint8_t style, Color from, Color to);

// A selection on a drawing (選択範囲): a box, with optional per-pixel coverage inside it for
// a lasso or a wand. Coverage is antialiased, so a rotated cut-out keeps a soft edge.
struct Selection {
  int x = 0, y = 0, width = 0, height = 0;
  std::vector<uint8_t> mask; // width*height, row major; empty means the whole box
  bool empty() const { return width <= 0 || height <= 0; }
  uint8_t at(int px, int py) const; // coverage of the pixel in image coordinates, 0 outside
};
// Rectangle, clipped to the image.
Selection rectSelection(const Image &, int x, int y, int width, int height);
// Lasso (なげなわ): the closed polygon, filled by the even-odd rule and antialiased.
Selection lassoSelection(const Image &, const std::vector<StrokePoint> &polygon);
// Magic wand: everything the paint bucket would reach from (x, y), lines included as its edge.
Selection wandSelection(const Image &, int x, int y, const FillOptions & = {});

// Move, scale and turn a selection, around the centre of its box.
struct Transform {
  float dx = 0, dy = 0; // in image pixels
  float scale = 1;
  float rotation = 0; // degrees
};
// The selected pixels as an image of their own (the selection's box). `erase` also takes them
// out of the source, leaving transparent paper behind.
Image cutSelection(Image &, const Selection &, bool erase);
// 選択範囲の変形: lifts the selection out and lays it back transformed. The pixels it leaves
// show through, so moving a cel part does not smear it. False when nothing is selected.
bool transformSelection(Image &, const Selection &, const Transform &);

// 自動中割: a drawing between a and b (t = 0 is a, 1 is b), the same size as both. The drawn
// pixels of each become a signed distance field; the fields are mixed and re-inked, so lines
// travel across the paper instead of fading through one another, and each pixel takes the
// colour of the nearest drawn pixel of either drawing. Meant as a first 中割り for the
// animator to correct, not a finished drawing.
Image inbetween(const Image &a, const Image &b, float t);

struct Camera2D {
  float x = 0, y = 0, zoom = 1, rotation = 0; // pan in paper pixels, rotation in degrees
};
Camera2D camera2d(const Timeline &, double frame);
// 動画台 of one cel layer at frame: how that layer alone is panned, zoomed and turned on the
// paper. Without a "pegbar:<layer>" track the layer sits still.
Camera2D pegbar(const Timeline &, const std::string &layer, double frame);
// Lays one drawing on paper-sized dst through its 動画台 alone (no 2D camera): what the
// drawing desk shows. A still layer is laid on pixel for pixel, with no resampling.
void layOnPaper(Image &dst, const Image &src, const Camera2D &pegbar, Blend = Blend::Normal, float opacity = 1);

// Drawing lookup: the image of drawing `number` of `layer`, or nullptr.
using Drawings = std::function<const Image *(const std::string &layer, int number)>;
// Final frame (撮影): cel layers of the timeline at frame, the first track on top, each laid
// on the ones under it with its own opacity and blend mode, seen through the 2D camera, at
// width x height. Paper colour shows where no cel covers.
// `camera` false ignores the 2D camera and lays the paper straight over the output (the
// drawing desk); `skipLayer`, when given, leaves that one layer out (it is drawn live).
Image compose(const Timeline &, double frame, const Drawings &, int width, int height,
              Color paper = {255, 255, 255, 255}, bool camera = true, const std::string *skipLayer = nullptr);
// Drawing number shown on layer at frame (0 = none).
int exposedDrawing(const Timeline &, const std::string &layer, double frame);
// Previous / next different drawing exposed on the layer around frame (light table).
int neighbourDrawing(const Timeline &, const std::string &layer, double frame, int direction);
// Copy of image with every opaque pixel turned into tint at the given opacity (onion skin).
Image tinted(const Image &, Color tint, float opacity);
// src over dst, both the same size.
void over(Image &dst, const Image &src);
// The same with a layer's blend mode and opacity (0..1).
void overBlend(Image &dst, const Image &src, Blend, float opacity = 1);
} // namespace rme::anime
