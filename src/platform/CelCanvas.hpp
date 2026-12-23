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
  CvSelect,      // rectangle selection (選択範囲)
  CvLasso,
  CvWand,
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
  CvMoveX,      // transform of the selection
  CvMoveY,
  CvScale,
  CvRotate,
  CvApplyTransform,
  CvDeselect,
  CvInbetween,  // 自動中割 between the drawings around this frame
  CvThreshold,  // scan cleanup: the grey at which a line is solid
  CvCleanup,    // クリンナップ of the drawing: paper away, lines cleaned
  CvFillCheck,  // 塗り残しチェック overlay
  CvPegKey,     // 動画台: key the four fields on this layer instead of the camera
  CvRestyle,    // 色指定: change the colour of the style in hand across the project
  CvLabelFirst = 160 // keeps room for new tools above
};
// Messages for automated checks: paper → client mapping and the active drawing.
constexpr UINT CanvasPaperOrigin = WM_APP + 40; // returns MAKELONG(left, top) of the paper in client pixels
constexpr UINT CanvasPaperScale = WM_APP + 41;  // returns client pixels per paper pixel × 10000
constexpr UINT CanvasSetColor = WM_APP + 42;    // lParam = 0x00BBGGRR (opaque)
constexpr UINT CanvasProbe = WM_APP + 43;       // wParam, lParam = paper x, y: RGBA of the active drawing (A in the top byte)
constexpr UINT CanvasSelection = WM_APP + 44;   // returns the selection box as MAKELONG(width, height), 0 when none
constexpr UINT CanvasRestyle = WM_APP + 45;     // lParam = 0x00BBGGRR: 改色 of the style in hand, without the dialog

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
  enum class Tool { Pen, Eraser, Fill, Picker, Select, Lasso, Wand };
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
  // Selection (選択範囲): marquee, lasso and wand, then move / scale / turn what is inside.
  void select(anime::Selection);
  void applyTransform();
  void clearSelected();
  void autoInbetween();
  void cleanupDrawing();
  void refreshPalette();
  int styleIndex() const;     // 色指定表 entry in hand, -1 for 自定义
  uint8_t paintStyle() const; // what a drawing records for it (0 = outside the table) // 自動中割 from the drawings before and after this frame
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
  // Key of what the composed pile shows; empty when no layer needs composing.
  std::string stackKey() const;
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
  // Whole cel pile composed on the CPU, for layers whose blend mode GDI cannot draw.
  // Rebuilt when stackKey_ changes; while the pen is down the layers are drawn one by one
  // instead, so a stroke stays responsive (blend modes then show as plain stacking).
  Dib stackDib_;
  std::string stackKey_;
  anime::Selection selection_;
  Dib selectionDib_;   // the edge of the selection, drawn over the paper
  Dib checkDib_;       // 塗り残しチェック: the paper still left inside the lines
  std::string checkKey_;
  bool selecting_ = false;
  float selX_ = 0, selY_ = 0;                 // where a marquee drag started, in paper pixels
  std::vector<anime::StrokePoint> lasso_;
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
