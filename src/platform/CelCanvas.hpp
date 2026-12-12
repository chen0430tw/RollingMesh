#pragma once
// RollingAnime 2D drawing desk (作画机): the paper of the current frame with its cel
// layers, a light table (previous drawing blue, next green), the 2D camera frame, and
// the pen / eraser / paint bucket / eyedropper of a RETAS / Clip Studio style workflow.
// Drawings live in the shared CelStore; exposures go to the engine as actions.
#include "rme/anime/CelStore.hpp"
#include "rme/platform/ControlGui.hpp"
#include <functional>
#include <map>
#include <string>
#include <vector>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace rme::gui {
// Child control ids inside the canvas (scripted checks find them with GetDlgItem).
enum CanvasControl : unsigned {
  CvPen = 100,
  CvEraser,
  CvFill,
  CvPicker,
  CvColor,      // palette combo
  CvCustomColor,
  CvSize,
  CvStabilizer,
  CvTaper,      // 入り抜き checkbox
  CvGap,
  CvLayer,      // layer combo
  CvNewLayer,
  CvNewDrawing,
  CvBlank,
  CvRemoveExposure,
  CvLightTable,
  CvCamX,
  CvCamY,
  CvCamZoom,
  CvCamRotate,
  CvCamKey,
  CvImport,
  CvInfo,
  CvNumber,     // drawing number to expose
  CvExpose,
  CvLabelFirst = 140
};
// Messages for automated checks: paper → client mapping and the active drawing.
constexpr UINT CanvasPaperOrigin = WM_APP + 40; // returns MAKELONG(left, top) of the paper in client pixels
constexpr UINT CanvasPaperScale = WM_APP + 41;  // returns client pixels per paper pixel × 10000
constexpr UINT CanvasSetColor = WM_APP + 42;    // lParam = 0x00BBGGRR (opaque)
constexpr UINT CanvasProbe = WM_APP + 43;       // wParam, lParam = paper x, y: RGBA of the active drawing (A in the top byte)

class CelCanvas {
public:
  using Emit = std::function<void(Action)>;
  CelCanvas(HWND parent, unsigned id, HFONT font, unsigned dpi, Emit emit);
  ~CelCanvas();
  CelCanvas(const CelCanvas &) = delete;
  CelCanvas &operator=(const CelCanvas &) = delete;
  HWND hwnd() const { return hwnd_; }
  void store(anime::CelStore *s);
  void timeline(const anime::Timeline &);
  void cursor(double frame, bool playing);
  void dpi(unsigned value);
  void retranslate(); // labels, tooltips and lists in the current UI language
  // Stroke history (pen, eraser, fill). The window decides when to undo: it keeps these steps
  // in one order with the project's edits. stepped runs whenever a new step is recorded.
  bool undo(bool redo);
  std::wstring stepLabel(bool redo) const; // Chinese name of the next undo / redo step
  void dropRedo() { redo_.clear(); }
  std::function<void()> stepped;
  const std::string &layer() const { return layer_; }

private:
  enum class Tool { Pen, Eraser, Fill, Picker };
  struct Dib {
    HBITMAP bitmap = nullptr;
    void *bits = nullptr;
    int width = 0, height = 0;
  };
  static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
  LRESULT handle(UINT, WPARAM, LPARAM);
  void create();
  void layout();
  void paint(HDC, RECT);
  int px(int v) const { return MulDiv(v, int(dpi_), 96); }
  RECT paperRect() const;
  POINT toPaper(int x, int y) const;
  float paperX(int x) const;
  float paperY(int y) const;
  void command(unsigned id, unsigned notification);
  void refreshLayers();
  void refreshCamera();
  int frameDrawing() const; // drawing of the current layer at the frame
  anime::Image *target(bool create);
  void begin(float x, float y, float pressure);
  void extend(float x, float y, float pressure);
  void finish();
  void click(float x, float y);
  void snapshot(const std::string &layer, int number, const wchar_t *label);
  void expose(int number);
  anime::Color color() const;
  void setTool(Tool);
  void drawButton(const DRAWITEMSTRUCT &);
  void tooltips();
  void invalidate();
  // Premultiplied BGRA copies of images for fast scaled drawing.
  void upload(Dib &, const anime::Image &, std::optional<RECT> dirty = std::nullopt);
  void release(Dib &);
  std::vector<anime::StrokePoint> tapered(const std::vector<anime::StrokePoint> &) const;
  std::wstring fieldText(unsigned id) const;
  double field(unsigned id, const wchar_t *what) const;

  HWND hwnd_ = nullptr, tips_ = nullptr;
  HFONT font_ = nullptr;
  unsigned dpi_ = 96;
  Emit emit_;
  anime::CelStore *store_ = nullptr;
  anime::Timeline timeline_;
  int frame_ = 0;
  bool playing_ = false;
  std::string layer_;
  Tool tool_ = Tool::Pen;
  anime::Color custom_{30, 30, 36, 255};
  bool drawing_ = false;
  std::vector<anime::StrokePoint> points_;
  anime::StrokePoint lastRaw_; // where the pen really is (the stabilized line trails it)
  anime::Image strokeLayer_; // live preview of the stroke being drawn
  Dib strokeDib_, currentDib_;
  std::map<std::pair<std::string, int>, Dib> dibs_; // uploaded drawings
  std::map<std::pair<std::string, int>, size_t> uploaded_; // change counter seen when uploaded
  std::map<std::pair<std::string, int>, size_t> changes_;
  struct Undo {
    std::string layer;
    int number = 0;
    anime::Image image;
    const wchar_t *label = L"";
  };
  std::vector<Undo> undo_, redo_;
  int toolbarHeight_ = 0;
};
} // namespace rme::gui
