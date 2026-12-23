#pragma once
// RollingAnime timeline strip: a Flash / Animate style grid of tracks (rows) and
// frames (columns) with keyframes, tween spans and a playhead. It only draws and
// turns mouse / keyboard input into editor actions; the engine owns the timeline.
#include "rme/anime/Timeline.hpp"
#include "rme/platform/ControlGui.hpp"
#include <functional>
#include <optional>
#include <string>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace rme::gui {
class TimelineView {
public:
  using Emit = std::function<void(Action)>;
  TimelineView(HWND parent, unsigned id, HFONT font, unsigned dpi, Emit emit);
  ~TimelineView();
  TimelineView(const TimelineView &) = delete;
  TimelineView &operator=(const TimelineView &) = delete;
  HWND hwnd() const { return hwnd_; }
  void timeline(const anime::Timeline &);
  void cursor(double frame, bool playing);
  void dpi(unsigned value);
  const anime::Timeline &timeline() const { return timeline_; }
  int frame() const { return frame_; }
  // Target of the highlighted track ("" when none).
  const std::string &track() const { return track_; }
  // Frame of the highlighted key on that track.
  std::optional<int> key() const { return key_; }
  // Opens the right-click menu for the highlighted track at the current frame.
  void menu(POINT screen);

private:
  static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
  LRESULT handle(UINT, WPARAM, LPARAM);
  void paint(HDC, RECT);
  int px(int v) const { return MulDiv(v, int(dpi_), 96); }
  int column(int x) const;   // frame under x (may be outside the timeline)
  int row(int y) const;      // track index under y, -1 for none
  void seek(int frame);
  void select(int track, std::optional<int> key);
  const anime::Key *keyAt(int track, int frame) const;
  void scrollToFrame();

  HWND hwnd_ = nullptr;
  HFONT font_ = nullptr;
  unsigned dpi_ = 96;
  Emit emit_;
  anime::Timeline timeline_;
  int frame_ = 0;
  bool playing_ = false;
  std::string track_;
  std::optional<int> key_;
  int scroll_ = 0, rowScroll_ = 0, cell_ = 10; // first visible frame, first visible row, cell width (96-dpi)
  enum class Drag { None, Scrub, Key } drag_ = Drag::None;
  std::wstring typed_; // 律表: the drawing number being typed into the cell in hand
  int dragFrom_ = 0, dragTo_ = 0;
};
} // namespace rme::gui
