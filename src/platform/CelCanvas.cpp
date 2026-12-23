#include "CelCanvas.hpp"
#include "rme/platform/Localization.hpp"
#include <commctrl.h>
#include "rme/editor/EditorAssets.hpp"
#include <algorithm>
#include <cmath>
#include <commdlg.h>
#include <filesystem>
#include <sstream>
#include <windowsx.h>
// GDI+ wants min / max in its own namespace when NOMINMAX is set.
namespace Gdiplus {
using std::max;
using std::min;
} // namespace Gdiplus
#include <gdiplus.h>
#pragma comment(lib, "msimg32.lib")

namespace rme::gui {
namespace {
const wchar_t *className = L"RME_AnimeCanvas";
std::wstring wideText(const std::string &s) {
  if (s.empty())
    return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  std::wstring w(size_t(std::max(0, n)), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
  return w;
}
std::string utf8Text(const std::wstring &w) {
  if (w.empty())
    return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
  std::string s(size_t(std::max(0, n)), '\0');
  WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
  return s;
}
// The paint colours are the project's own 色指定表 (anime::Timeline::palette); 自定义 sits
// after it as the one colour that is not in the table.
} // namespace

CelCanvas::CelCanvas(HWND parent, unsigned id, HFONT font, unsigned dpi, Emit emit)
    : font_(font), dpi_(dpi), emit_(std::move(emit)) {
  static bool registered = [] {
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_CROSS);
    wc.lpszClassName = className;
    return RegisterClassW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
  }();
  if (!registered)
    throw std::runtime_error("cannot register the drawing canvas");
  hwnd_ = CreateWindowExW(0, className, L"2D 作画", WS_CHILD | WS_TABSTOP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0,
                          10, 10, parent, reinterpret_cast<HMENU>(UINT_PTR(id)), GetModuleHandleW(nullptr), this);
  if (!hwnd_)
    throw std::runtime_error("cannot create the drawing canvas");
  create();
}
CelCanvas::~CelCanvas() {
  release(strokeDib_);
  release(currentDib_);
  release(stackDib_);
  release(selectionDib_);
  release(checkDib_);
  for (auto &[_, d] : dibs_)
    release(d);
  if (hwnd_ && IsWindow(hwnd_)) {
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    DestroyWindow(hwnd_);
  }
}

void CelCanvas::create() {
  auto add = [&](const wchar_t *cls, const wchar_t *text, unsigned id, DWORD style = 0) {
    auto h = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, 0, 0, 10, 10, hwnd_,
                             reinterpret_cast<HMENU>(UINT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(h, WM_SETFONT, WPARAM(font_), TRUE);
    return h;
  };
  unsigned label = CvLabelFirst;
  auto caption = [&](const wchar_t *text) { add(L"STATIC", text, label++, SS_RIGHT); };
  // Tools and one-click actions are icons (owner-drawn, see drawButton); hovering names them.
  add(L"BUTTON", L"笔", CvPen, BS_OWNERDRAW | WS_GROUP);
  add(L"BUTTON", L"橡皮", CvEraser, BS_OWNERDRAW);
  add(L"BUTTON", L"填充", CvFill, BS_OWNERDRAW);
  add(L"BUTTON", L"吸管", CvPicker, BS_OWNERDRAW);
  add(L"BUTTON", L"选区", CvSelect, BS_OWNERDRAW);
  add(L"BUTTON", L"套索", CvLasso, BS_OWNERDRAW);
  add(L"BUTTON", L"魔棒", CvWand, BS_OWNERDRAW);
  add(L"COMBOBOX", L"", CvColor, CBS_DROPDOWNLIST | WS_VSCROLL | WS_GROUP);
  add(L"BUTTON", L"自定义色…", CvCustomColor, BS_OWNERDRAW);
  add(L"BUTTON", L"改色…", CvRestyle);
  caption(L"粗细");
  add(L"EDIT", L"4", CvSize);
  caption(L"手抖修正");
  add(L"EDIT", L"40", CvStabilizer, ES_NUMBER);
  add(L"BUTTON", L"入り抜き", CvTaper, BS_AUTOCHECKBOX);
  SendMessageW(GetDlgItem(hwnd_, CvTaper), BM_SETCHECK, BST_CHECKED, 0);
  caption(L"补间隙");
  add(L"EDIT", L"2", CvGap, ES_NUMBER);
  caption(L"层");
  add(L"COMBOBOX", L"", CvLayer, CBS_DROPDOWNLIST | WS_VSCROLL);
  add(L"BUTTON", L"新层", CvNewLayer, BS_OWNERDRAW);
  add(L"BUTTON", L"新画", CvNewDrawing, BS_OWNERDRAW);
  add(L"BUTTON", L"空白", CvBlank, BS_OWNERDRAW);
  add(L"BUTTON", L"删曝光", CvRemoveExposure, BS_OWNERDRAW);
  add(L"EDIT", L"1", CvNumber, ES_NUMBER);
  add(L"BUTTON", L"曝光 #", CvExpose);
  add(L"BUTTON", L"光桌", CvLightTable, BS_AUTOCHECKBOX);
  SendMessageW(GetDlgItem(hwnd_, CvLightTable), BM_SETCHECK, BST_CHECKED, 0);
  add(L"BUTTON", L"导入图片…", CvImport, BS_OWNERDRAW);
  caption(L"镜头/层 X");
  add(L"EDIT", L"0", CvCamX);
  caption(L"Y");
  add(L"EDIT", L"0", CvCamY);
  caption(L"缩放");
  add(L"EDIT", L"1", CvCamZoom);
  caption(L"旋转");
  add(L"EDIT", L"0", CvCamRotate);
  add(L"BUTTON", L"镜头关键帧", CvCamKey, BS_OWNERDRAW);
  add(L"BUTTON", L"层关键帧", CvPegKey);
  caption(L"移动 X");
  add(L"EDIT", L"0", CvMoveX);
  caption(L"Y");
  add(L"EDIT", L"0", CvMoveY);
  caption(L"缩放");
  add(L"EDIT", L"1", CvScale);
  caption(L"旋转");
  add(L"EDIT", L"0", CvRotate);
  add(L"BUTTON", L"应用变形", CvApplyTransform);
  add(L"BUTTON", L"取消选区", CvDeselect);
  add(L"BUTTON", L"自动中割", CvInbetween);
  add(L"EDIT", L"150", CvThreshold, ES_NUMBER);
  add(L"BUTTON", L"清理", CvCleanup);
  add(L"BUTTON", L"漏涂", CvFillCheck, BS_AUTOCHECKBOX);
  add(L"STATIC", L"", CvInfo, SS_ENDELLIPSIS | SS_NOPREFIX);
  tips_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0,
                          hwnd_, nullptr, GetModuleHandleW(nullptr), nullptr);
  retranslate();
}
void CelCanvas::tooltips() {
  if (!tips_)
    return;
  const std::pair<unsigned, const wchar_t *> tips[]{
      {CvPen, L"笔 (B)"},           {CvEraser, L"橡皮 (E)"},        {CvFill, L"填充 (G)"},
      {CvPicker, L"吸管 (I)"},      {CvCustomColor, L"自定义颜色"}, {CvNewLayer, L"新建层"},
      {CvNewDrawing, L"新建原画"},  {CvBlank, L"在当前帧放空白赛璐璐"},
      {CvRemoveExposure, L"删除这一帧的曝光"}, {CvExpose, L"在当前帧重新曝光原画"},
      {CvLightTable, L"光桌（前后原画）"},     {CvImport, L"导入图片到当前层…"},
      {CvRestyle, L"改这一色：色指定表里换颜色，画过的地方全跟着变"},
      {CvCamKey, L"记录 2D 镜头关键帧"},
      {CvPegKey, L"把这四个数记成本层的動画台关键帧（只动这一层）"},
      {CvSelect, L"矩形选区 (M)"},  {CvLasso, L"套索选区 (L)"},     {CvWand, L"魔棒选区 (W)"},
      {CvApplyTransform, L"把选区内的画移动 / 缩放 / 旋转"},
      {CvDeselect, L"取消选区（Delete 清空选区内的画）"},
      {CvInbetween, L"用前后两张原画生成这一帧的中间张"},
      {CvCleanup, L"线稿清理：去掉纸底，线条留抗锯齿边，颜色用当前色指定"},
      {CvThreshold, L"线稿清理的阈值：越大，留下的线越多"},
      {CvFillCheck, L"塗り残しチェック：线里还没上色的地方标红"}};
  for (auto [id, zh] : tips) {
    std::wstring text = rme::gui::tr(zh);
    TTTOOLINFOW info{sizeof(info)};
    info.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    info.hwnd = hwnd_;
    info.uId = reinterpret_cast<UINT_PTR>(GetDlgItem(hwnd_, id));
    info.lpszText = text.data();
    SendMessageW(tips_, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&info));
    SendMessageW(tips_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info));
  }
}
void CelCanvas::retranslate() {
  // Words on the desk come from the table; the icon buttons keep their Chinese name as the
  // window text (automation and screen readers find them by it) and show a translated tip.
  for (unsigned id = CvLabelFirst; id < CvLabelFirst + 16; ++id)
    if (auto h = GetDlgItem(hwnd_, id)) {
      std::wstring shown(size_t(GetWindowTextLengthW(h)) + 1, L'\0');
      shown.resize(size_t(GetWindowTextW(h, shown.data(), int(shown.size()))));
      if (auto key = rme::gui::untranslated(shown); !key.empty())
        SetWindowTextW(h, rme::gui::tr(key).c_str());
    }
  for (unsigned id : {CvTaper, CvLightTable, CvExpose, CvApplyTransform, CvDeselect, CvInbetween, CvCleanup,
                      CvFillCheck, CvPegKey, CvRestyle})
    if (auto h = GetDlgItem(hwnd_, id)) {
      std::wstring shown(size_t(GetWindowTextLengthW(h)) + 1, L'\0');
      shown.resize(size_t(GetWindowTextW(h, shown.data(), int(shown.size()))));
      if (auto key = rme::gui::untranslated(shown); !key.empty())
        SetWindowTextW(h, rme::gui::tr(key).c_str());
    }
  refreshPalette();
  tooltips();
  layout();
  invalidate();
}
// Icons drawn with GDI+ (antialiased) at the button's size: a pencil, an eraser, a paint
// bucket, an eyedropper, the current colour, and sheets for the layer and exposure actions.
void CelCanvas::drawButton(const DRAWITEMSTRUCT &d) {
  using namespace Gdiplus;
  static ULONG_PTR token = [] {
    ULONG_PTR t = 0;
    GdiplusStartupInput input;
    GdiplusStartup(&t, &input, nullptr);
    return t;
  }();
  (void)token;
  RECT r = d.rcItem;
  unsigned id = d.CtlID;
  bool active = (id == CvPen && tool_ == Tool::Pen) || (id == CvEraser && tool_ == Tool::Eraser) ||
                (id == CvFill && tool_ == Tool::Fill) || (id == CvPicker && tool_ == Tool::Picker) ||
                (id == CvSelect && tool_ == Tool::Select) || (id == CvLasso && tool_ == Tool::Lasso) ||
                (id == CvWand && tool_ == Tool::Wand);
  bool pressed = d.itemState & ODS_SELECTED, disabled = d.itemState & ODS_DISABLED;
  Graphics g(d.hDC);
  g.SetSmoothingMode(SmoothingModeAntiAlias);
  g.SetPixelOffsetMode(PixelOffsetModeHalf);
  auto rgb = [](int r_, int g_, int b_, int a = 255) { return Gdiplus::Color(BYTE(a), BYTE(r_), BYTE(g_), BYTE(b_)); };
  // Button face: a rounded tile, blue when the tool is in use.
  {
    SolidBrush back(rgb(240, 240, 240));
    g.FillRectangle(&back, REAL(r.left), REAL(r.top), REAL(r.right - r.left), REAL(r.bottom - r.top));
    REAL x = REAL(r.left) + .5f, y = REAL(r.top) + .5f, w = REAL(r.right - r.left) - 1, h = REAL(r.bottom - r.top) - 1;
    REAL c = REAL(px(5));
    GraphicsPath tile;
    tile.AddArc(x, y, c, c, 180, 90);
    tile.AddArc(x + w - c, y, c, c, 270, 90);
    tile.AddArc(x + w - c, y + h - c, c, c, 0, 90);
    tile.AddArc(x, y + h - c, c, c, 90, 90);
    tile.CloseFigure();
    SolidBrush face(active ? rgb(206, 226, 252) : pressed ? rgb(214, 218, 224) : rgb(250, 250, 251));
    Pen edge(active ? rgb(52, 120, 220) : rgb(178, 184, 194), 1);
    g.FillPath(&face, &tile);
    g.DrawPath(&edge, &tile);
  }
  REAL s = REAL(std::min(r.right - r.left, r.bottom - r.top) - px(8));
  REAL x0 = (r.left + r.right) / 2.f - s / 2, y0 = (r.top + r.bottom) / 2.f - s / 2;
  auto P = [&](double fx, double fy) { return PointF(x0 + REAL(fx) * s, y0 + REAL(fy) * s); };
  Gdiplus::Color ink = disabled ? rgb(160, 164, 170) : rgb(48, 52, 60);
  Pen outline(ink, std::max(1.f, s / 18));
  outline.SetLineJoin(LineJoinRound);
  outline.SetStartCap(LineCapRound);
  outline.SetEndCap(LineCapRound);
  auto shape = [&](Gdiplus::Color fill, std::initializer_list<PointF> pts, bool edge = true) {
    std::vector<PointF> v(pts);
    SolidBrush b(fill);
    g.FillPolygon(&b, v.data(), INT(v.size()));
    if (edge)
      g.DrawPolygon(&outline, v.data(), INT(v.size()));
  };
  auto line = [&](std::initializer_list<PointF> pts) {
    std::vector<PointF> v(pts);
    g.DrawLines(&outline, v.data(), INT(v.size()));
  };
  auto sheet = [&](double ox, double oy, double sw, double sh, Gdiplus::Color c) {
    shape(c, {P(ox, oy), P(ox + sw, oy), P(ox + sw, oy + sh), P(ox, oy + sh)});
  };
  auto plus = [&](double cx, double cy, double h) {
    SolidBrush b(rgb(46, 160, 90));
    g.FillEllipse(&b, x0 + REAL(cx - h) * s, y0 + REAL(cy - h) * s, REAL(2 * h) * s, REAL(2 * h) * s);
    Pen white(rgb(255, 255, 255), std::max(1.f, s / 14));
    g.DrawLine(&white, P(cx - h * .55, cy), P(cx + h * .55, cy));
    g.DrawLine(&white, P(cx, cy - h * .55), P(cx, cy + h * .55));
  };
  // A point along a diagonal tool: `along` from its tip (0..1 of the length), `across` its width.
  auto diagonal = [&](double tipX, double tipY, double length, double width) {
    return [=](double along, double across) {
      const double k = .70710678;
      return P(tipX + (along * length + across * width) * k, tipY + (-along * length + across * width) * k);
    };
  };
  switch (id) {
  case CvPen: { // pencil: graphite point, sharpened wood, yellow body, metal band, eraser
    auto Q = diagonal(.1, .9, 1.06, .24);
    shape(rgb(244, 214, 170), {Q(0, 0), Q(.24, -.5), Q(.24, .5)}, false);     // wood
    shape(rgb(58, 60, 66), {Q(0, 0), Q(.09, -.19), Q(.09, .19)}, false);       // graphite
    shape(rgb(255, 196, 46), {Q(.24, -.5), Q(.76, -.5), Q(.76, .5), Q(.24, .5)}, false);
    shape(rgb(230, 160, 20), {Q(.24, .17), Q(.76, .17), Q(.76, .5), Q(.24, .5)}, false); // body shade
    shape(rgb(186, 192, 202), {Q(.76, -.5), Q(.86, -.5), Q(.86, .5), Q(.76, .5)}, false);
    shape(rgb(240, 128, 140), {Q(.86, -.5), Q(.97, -.5), Q(1, -.3), Q(1, .3), Q(.97, .5), Q(.86, .5)}, false);
    shape(Gdiplus::Color(0, 0, 0, 0), {Q(0, 0), Q(.24, -.5), Q(.97, -.5), Q(1, -.3), Q(1, .3), Q(.97, .5), Q(.24, .5)});
    line({Q(.24, -.5), Q(.24, .5)});
    break;
  }
  case CvEraser: { // eraser block over a rubbed line
    auto Q = diagonal(.18, .78, .78, .42);
    shape(rgb(120, 162, 232), {Q(0, -.5), Q(.38, -.5), Q(.38, .5), Q(0, .5)});
    shape(rgb(250, 182, 196), {Q(.38, -.5), Q(1, -.5), Q(1, .5), Q(.38, .5)});
    line({P(.5, .94), P(.96, .94)});
    break;
  }
  case CvFill: { // tipped bucket with paint pouring out
    shape(rgb(226, 230, 236), {P(.1, .42), P(.48, .08), P(.86, .46), P(.48, .84)});
    shape(rgb(70, 150, 240), {P(.1, .42), P(.48, .42), P(.48, .84)}, false);
    g.DrawPolygon(&outline, std::vector<PointF>{P(.1, .42), P(.48, .08), P(.86, .46), P(.48, .84)}.data(), 4);
    SolidBrush drop(rgb(70, 150, 240));
    GraphicsPath tear;
    tear.AddBezier(P(.84, .56), P(.74, .76), P(.78, .92), P(.86, .92));
    tear.AddBezier(P(.86, .92), P(.94, .92), P(.98, .76), P(.84, .56));
    g.FillPath(&drop, &tear);
    break;
  }
  case CvPicker: { // eyedropper: bulb, collar, glass tube
    auto Q = diagonal(.1, .9, 1.0, .2);
    shape(rgb(226, 240, 252), {Q(0, 0), Q(.12, -.32), Q(.6, -.32), Q(.6, .32), Q(.12, .32)});
    shape(rgb(70, 150, 240), {Q(0, 0), Q(.12, -.32), Q(.3, -.32), Q(.3, .32), Q(.12, .32)}, false);
    shape(rgb(96, 102, 114), {Q(.6, -.6), Q(.7, -.6), Q(.7, .6), Q(.6, .6)});
    shape(rgb(60, 64, 74), {Q(.7, -.42), Q(.92, -.42), Q(1, 0), Q(.92, .42), Q(.7, .42)});
    break;
  }
  case CvCustomColor: { // the colour in use
    auto c = color();
    SolidBrush b(rgb(c[0], c[1], c[2]));
    GraphicsPath chip;
    REAL k = s * .2f;
    chip.AddArc(x0, y0, k, k, 180, 90);
    chip.AddArc(x0 + s - k, y0, k, k, 270, 90);
    chip.AddArc(x0 + s - k, y0 + s - k, k, k, 0, 90);
    chip.AddArc(x0, y0 + s - k, k, k, 90, 90);
    chip.CloseFigure();
    g.FillPath(&b, &chip);
    g.DrawPath(&outline, &chip);
    break;
  }
  case CvSelect: { // marquee: a dashed rectangle with corner handles
    Pen dash(ink, std::max(1.f, s / 18));
    dash.SetDashStyle(DashStyleDash);
    g.DrawRectangle(&dash, x0 + .08f * s, y0 + .18f * s, .84f * s, .64f * s);
    SolidBrush handle(ink);
    for (auto corner : {PointF(.08f, .18f), PointF(.92f, .18f), PointF(.08f, .82f), PointF(.92f, .82f)})
      g.FillRectangle(&handle, x0 + corner.X * s - .06f * s, y0 + corner.Y * s - .06f * s, .12f * s, .12f * s);
    break;
  }
  case CvLasso: { // lasso: a dashed loop with a tail
    Pen dash(ink, std::max(1.f, s / 18));
    dash.SetDashStyle(DashStyleDash);
    g.DrawEllipse(&dash, x0 + .1f * s, y0 + .06f * s, .8f * s, .56f * s);
    line({P(.5, .62), P(.42, .82), P(.6, .96)});
    break;
  }
  case CvWand: { // wand: a diagonal stick with sparkles
    auto Q = diagonal(.12, .9, .9, .2);
    shape(rgb(186, 192, 202), {Q(0, -.5), Q(.3, -.5), Q(.3, .5), Q(0, .5)}, false);
    shape(rgb(96, 102, 114), {Q(.3, -.5), Q(1, -.5), Q(1, .5), Q(.3, .5)}, false);
    shape(Gdiplus::Color(0, 0, 0, 0), {Q(0, -.5), Q(1, -.5), Q(1, .5), Q(0, .5)});
    {
      SolidBrush spark(rgb(255, 196, 46));
      for (auto star : {PointF(.74f, .12f), PointF(.92f, .4f), PointF(.56f, .3f)}) {
        PointF pts[]{P(star.X, star.Y - .13), P(star.X + .09, star.Y), P(star.X, star.Y + .13),
                     P(star.X - .09, star.Y)};
        g.FillPolygon(&spark, pts, 4);
      }
    }
    break;
  }
  case CvNewLayer:
    sheet(.06, .3, .62, .48, rgb(206, 218, 236));
    sheet(.18, .14, .62, .48, rgb(255, 255, 255));
    plus(.76, .76, .21);
    break;
  case CvNewDrawing:
    sheet(.12, .06, .6, .8, rgb(255, 255, 255));
    line({P(.24, .52), P(.36, .34), P(.5, .5)});
    plus(.76, .76, .21);
    break;
  case CvBlank: // empty cel: a sheet crossed out (the timesheet's ×)
    sheet(.14, .08, .72, .84, rgb(255, 255, 255));
    line({P(.32, .32), P(.68, .68)});
    line({P(.68, .32), P(.32, .68)});
    break;
  case CvRemoveExposure: // timesheet cell with a minus
    sheet(.08, .08, .84, .84, rgb(238, 240, 244));
    line({P(.08, .36), P(.92, .36)});
    line({P(.08, .64), P(.92, .64)});
    {
      Pen red(rgb(220, 70, 70), std::max(1.5f, s / 10));
      red.SetStartCap(LineCapRound);
      red.SetEndCap(LineCapRound);
      g.DrawLine(&red, P(.3, .5), P(.7, .5));
    }
    break;
  case CvImport: // picture with an arrow coming in
    sheet(.04, .24, .72, .66, rgb(255, 255, 255));
    shape(rgb(110, 184, 112), {P(.1, .84), P(.32, .52), P(.48, .72), P(.58, .6), P(.7, .84)}, false);
    {
      SolidBrush sun(rgb(255, 196, 64));
      g.FillEllipse(&sun, x0 + .14f * s, y0 + .32f * s, .14f * s, .14f * s);
    }
    line({P(.88, .04), P(.88, .44)});
    line({P(.76, .32), P(.88, .44), P(1, .32)});
    break;
  case CvCamKey: { // camera with a key diamond
    shape(rgb(96, 102, 114), {P(.02, .26), P(.6, .26), P(.6, .7), P(.02, .7)});
    shape(rgb(96, 102, 114), {P(.6, .4), P(.74, .3), P(.74, .66), P(.6, .56)});
    SolidBrush lens(rgb(200, 220, 240));
    g.FillEllipse(&lens, x0 + .2f * s, y0 + .36f * s, .22f * s, .22f * s);
    shape(rgb(255, 196, 64), {P(.82, .56), P(.98, .74), P(.82, .92), P(.66, .74)});
    break;
  }
  }
  if (d.itemState & ODS_FOCUS) {
    RECT f{r.left + 2, r.top + 2, r.right - 2, r.bottom - 2};
    DrawFocusRect(d.hDC, &f);
  }
}
void CelCanvas::layout() {
  RECT c;
  GetClientRect(hwnd_, &c);
  int x = px(6), y = px(2);
  // Words widen their control to fit the current language; icons and fields keep their size.
  auto dc = GetDC(hwnd_);
  auto oldFont = SelectObject(dc, font_);
  // Three rows of tools now, so they are drawn a little tighter: every pixel the toolbar takes
  // is one the paper loses, and the desk has no zoom of its own yet.
  auto put = [&](unsigned id, int w, int gap = 4, int dy = 0, int h = 24) {
    auto c = GetDlgItem(hwnd_, id);
    int width = px(w);
    wchar_t cls[32]{};
    GetClassNameW(c, cls, 32);
    auto style = GetWindowLongW(c, GWL_STYLE) & 0xF;
    bool label = !_wcsicmp(cls, L"Static"), box = !_wcsicmp(cls, L"Button") && style == BS_AUTOCHECKBOX,
         button = !_wcsicmp(cls, L"Button") && style != BS_OWNERDRAW && !box;
    if (label || box || button) {
      std::wstring t(size_t(GetWindowTextLengthW(c)) + 1, L'\0');
      t.resize(size_t(GetWindowTextW(c, t.data(), int(t.size()))));
      SIZE size{};
      GetTextExtentPoint32W(dc, t.c_str(), int(t.size()), &size);
      width = std::max(width, int(size.cx) + (label ? px(4) : box ? px(24) : px(16)));
    }
    MoveWindow(c, x, y + px(dy), width, px(h), FALSE);
    x += width + px(gap);
  };
  unsigned label = CvLabelFirst;
  put(CvPen, 28, 2);
  put(CvEraser, 28, 2);
  put(CvFill, 28, 2);
  put(CvPicker, 28, 12);
  put(CvSelect, 28, 2);
  put(CvLasso, 28, 2);
  put(CvWand, 28, 12);
  put(CvColor, 150, 4, 0, 400);
  put(CvCustomColor, 28, 4);
  put(CvRestyle, 56, 12);
  put(label++, 48, 4, 5, 20);
  put(CvSize, 40, 8);
  put(label++, 70, 4, 5, 20);
  put(CvStabilizer, 36, 8);
  put(CvTaper, 80, 8);
  put(label++, 72, 4, 5, 20);
  put(CvGap, 30, 8);
  x = px(6);
  y = px(30);
  put(label++, 48, 4, 5, 20);
  put(CvLayer, 90, 4, 0, 300);
  put(CvNewLayer, 28, 8);
  put(CvNewDrawing, 28, 2);
  put(CvBlank, 28, 2);
  put(CvRemoveExposure, 28, 8);
  put(CvNumber, 36, 2);
  put(CvExpose, 72, 10);
  put(CvLightTable, 100, 6);
  put(CvImport, 28, 14);
  put(label++, 60, 4, 5, 20);
  put(CvCamX, 46, 4);
  put(label++, 12, 4, 5, 20);
  put(CvCamY, 46, 4);
  put(label++, 44, 4, 5, 20);
  put(CvCamZoom, 40, 4);
  put(label++, 44, 4, 5, 20);
  put(CvCamRotate, 40, 6);
  put(CvCamKey, 28, 4);
  put(CvPegKey, 80, 10);
  x = px(6);
  y = px(58);
  put(label++, 60, 4, 5, 20);
  put(CvMoveX, 46, 4);
  put(label++, 12, 4, 5, 20);
  put(CvMoveY, 46, 4);
  put(label++, 44, 4, 5, 20);
  put(CvScale, 40, 4);
  put(label++, 44, 4, 5, 20);
  put(CvRotate, 40, 6);
  put(CvApplyTransform, 80, 6);
  put(CvDeselect, 80, 8);
  put(CvInbetween, 80, 10);
  put(CvThreshold, 34, 4);
  put(CvCleanup, 56, 6);
  put(CvFillCheck, 60, 10);
  // The paper gets every pixel the toolbar does not need: where the window is wide enough the
  // status line sits beside the selection row, and only a narrow desk spends a row on it.
  bool beside = c.right - x > px(180);
  if (beside)
    MoveWindow(GetDlgItem(hwnd_, CvInfo), x, px(60), std::max(10L, c.right - x - px(6)), px(20), FALSE);
  else
    MoveWindow(GetDlgItem(hwnd_, CvInfo), px(6), px(84), std::max(10L, c.right - px(12)), px(20), FALSE);
  SelectObject(dc, oldFont);
  ReleaseDC(hwnd_, dc);
  toolbarHeight_ = beside ? px(86) : px(106);
  RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}
void CelCanvas::dpi(unsigned value) {
  dpi_ = std::max(96u, value);
  layout();
}
void CelCanvas::store(anime::CelStore *s) {
  store_ = s;
  for (auto &[_, d] : dibs_)
    release(d);
  dibs_.clear();
  uploaded_.clear();
  undo_.clear();
  redo_.clear();
  invalidate();
}
void CelCanvas::timeline(const anime::Timeline &t) {
  bool paperChanged = t.paperWidth != timeline_.paperWidth || t.paperHeight != timeline_.paperHeight;
  bool paletteChanged = t.palette != timeline_.palette;
  timeline_ = t;
  if (paperChanged)
    strokeLayer_ = {};
  if (paletteChanged) {
    refreshPalette();
    stackKey_.clear(); // 色指定 changes repaint the drawings themselves
  }
  refreshLayers();
  refreshCamera();
  invalidate();
}
void CelCanvas::cursor(double frame, bool playing) {
  int f = std::clamp(int(std::floor(frame)), 0, std::max(0, timeline_.frames - 1));
  if (f == frame_ && playing == playing_)
    return;
  frame_ = f;
  playing_ = playing;
  if (!selection_.empty())
    select({}); // a selection belongs to the drawing it was made on
  refreshCamera();
  invalidate();
}
void CelCanvas::refreshLayers() {
  std::vector<std::string> names;
  for (auto &t : timeline_.tracks)
    if (anime::isCel(t.target))
      names.push_back(anime::celLayer(t.target));
  if (std::find(names.begin(), names.end(), layer_) == names.end())
    layer_ = names.empty() ? std::string() : names.front();
  auto box = GetDlgItem(hwnd_, CvLayer);
  SendMessageW(box, CB_RESETCONTENT, 0, 0);
  for (size_t i = 0; i < names.size(); ++i) {
    auto w = wideText(names[i]);
    SendMessageW(box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(w.c_str()));
    if (names[i] == layer_)
      SendMessageW(box, CB_SETCURSEL, i, 0);
  }
}
void CelCanvas::refreshCamera() {
  auto cam = anime::camera2d(timeline_, frame_);
  auto put = [&](unsigned id, float v) {
    auto h = GetDlgItem(hwnd_, id);
    if (GetFocus() == h)
      return;
    std::wostringstream s;
    s << std::round(v * 100) / 100;
    SetWindowTextW(h, s.str().c_str());
  };
  put(CvCamX, cam.x);
  put(CvCamY, cam.y);
  put(CvCamZoom, cam.zoom);
  put(CvCamRotate, cam.rotation);
}
int CelCanvas::frameDrawing() const { return layer_.empty() ? 0 : anime::exposedDrawing(timeline_, layer_, frame_); }
void CelCanvas::invalidate() {
  if (!hwnd_)
    return;
  std::wstring info;
  if (layer_.empty())
    info = rme::gui::tr(L"没有赛璐璐层：点「新层」开始作画");
  else {
    int n = frameDrawing();
    using rme::gui::tr;
    info = tr(L"层 ") + wideText(layer_) + L" · " +
           (n ? tr(L"原画 ") + std::to_wstring(n) : tr(std::wstring(L"空白（下笔即新建原画）"))) + tr(L" · 帧 ") +
           std::to_wstring(frame_ + 1) + L" / " + std::to_wstring(timeline_.frames) + tr(L" · 画纸 ") +
           std::to_wstring(timeline_.paperWidth) + L"×" + std::to_wstring(timeline_.paperHeight) +
           tr(L"   Ctrl+Z 撤销笔画 · Ctrl+Y 重做");
  }
  SetWindowTextW(GetDlgItem(hwnd_, CvInfo), info.c_str());
  InvalidateRect(hwnd_, nullptr, FALSE);
}

RECT CelCanvas::paperRect() const {
  RECT c;
  GetClientRect(hwnd_, &c);
  int margin = px(14), top = toolbarHeight_ + margin;
  int aw = std::max(1, int(c.right) - 2 * margin), ah = std::max(1, int(c.bottom) - top - margin);
  double s = std::min(aw / double(timeline_.paperWidth), ah / double(timeline_.paperHeight));
  int w = std::max(1, int(timeline_.paperWidth * s)), h = std::max(1, int(timeline_.paperHeight * s));
  int x = margin + (aw - w) / 2, y = top + (ah - h) / 2;
  return {x, y, x + w, y + h};
}
float CelCanvas::paperX(int x) const {
  auto r = paperRect();
  return float((x + .5 - r.left) * timeline_.paperWidth / double(r.right - r.left));
}
float CelCanvas::paperY(int y) const {
  auto r = paperRect();
  return float((y + .5 - r.top) * timeline_.paperHeight / double(r.bottom - r.top));
}

// 色指定表 of the project in the combo, 自定义 last; the entry in hand keeps its place.
void CelCanvas::refreshPalette() {
  auto colors = GetDlgItem(hwnd_, CvColor);
  if (!colors)
    return;
  auto selected = SendMessageW(colors, CB_GETCURSEL, 0, 0);
  SendMessageW(colors, CB_RESETCONTENT, 0, 0);
  for (auto &s : timeline_.palette) {
    auto name = wideText(s.name);
    SendMessageW(colors, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(rme::gui::tr(name).c_str()));
  }
  std::wstring customName = rme::gui::tr(L"自定义");
  SendMessageW(colors, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(customName.c_str()));
  int last = int(timeline_.palette.size());
  SendMessageW(colors, CB_SETCURSEL, WPARAM(std::clamp(int(selected), 0, last)), 0);
}
// The style number a drawing records for what this colour paints: 0 means 自定义, a colour
// the 色指定表 does not know, so changing the table will never touch it.
uint8_t CelCanvas::paintStyle() const {
  int i = styleIndex();
  return i >= 0 && i < 255 ? uint8_t(i + 1) : 0;
}
int CelCanvas::styleIndex() const {
  auto i = int(SendMessageW(GetDlgItem(hwnd_, CvColor), CB_GETCURSEL, 0, 0));
  return i >= 0 && i < int(timeline_.palette.size()) ? i : -1; // -1 = 自定义, outside the table
}
anime::Color CelCanvas::color() const {
  int i = styleIndex();
  if (i < 0)
    return custom_;
  return timeline_.palette[size_t(i)].color;
}
void CelCanvas::setTool(Tool t) {
  tool_ = t;
  for (unsigned id : {CvPen, CvEraser, CvFill, CvPicker, CvSelect, CvLasso, CvWand})
    InvalidateRect(GetDlgItem(hwnd_, id), nullptr, FALSE);
}
void CelCanvas::select(anime::Selection s) {
  selection_ = std::move(s);
  release(selectionDib_);
  if (!selection_.empty()) {
    // Only the edge of the selection is drawn, so the art under it stays visible.
    anime::Image edge(selection_.width, selection_.height);
    for (int y = 0; y < selection_.height; ++y)
      for (int x = 0; x < selection_.width; ++x) {
        auto in = [&](int px_, int py_) {
          return px_ >= 0 && py_ >= 0 && px_ < selection_.width && py_ < selection_.height &&
                 selection_.at(selection_.x + px_, selection_.y + py_) >= 128;
        };
        if (!in(x, y) || (in(x - 1, y) && in(x + 1, y) && in(x, y - 1) && in(x, y + 1)))
          continue;
        // Dashes along the edge, as marching ants are drawn in a paint program.
        anime::Color c = ((x + y) / 4) % 2 ? anime::Color{250, 250, 255, 230} : anime::Color{20, 20, 30, 230};
        std::copy_n(c.data(), 4, edge.at(x, y));
      }
    upload(selectionDib_, edge);
  }
  invalidate();
}
void CelCanvas::clearSelected() {
  if (selection_.empty())
    throw std::invalid_argument("请先框选一块画");
  auto *img = target(false);
  if (!img)
    throw std::invalid_argument("这一帧在此层还没有原画");
  int n = frameDrawing();
  snapshot(layer_, n, L"清空选区");
  anime::cutSelection(*img, selection_, true);
  store_->touched(layer_, n);
  ++changes_[{layer_, n}];
  emit_({ActionType::AnimeDrawn, double(n), 0, layer_});
  invalidate();
}
void CelCanvas::applyTransform() {
  if (selection_.empty())
    throw std::invalid_argument("请先框选一块画");
  auto *img = target(false);
  if (!img)
    throw std::invalid_argument("这一帧在此层还没有原画");
  anime::Transform move;
  move.dx = float(field(CvMoveX, L"移动 X"));
  move.dy = float(field(CvMoveY, L"移动 Y"));
  move.scale = float(field(CvScale, L"缩放"));
  move.rotation = float(field(CvRotate, L"旋转"));
  if (!(move.scale > 0))
    throw std::invalid_argument("缩放必须大于 0");
  if (move.dx == 0 && move.dy == 0 && move.scale == 1 && move.rotation == 0)
    throw std::invalid_argument("填好移动 / 缩放 / 旋转再按「应用变形」");
  int n = frameDrawing();
  snapshot(layer_, n, L"选区变形");
  anime::transformSelection(*img, selection_, move);
  store_->touched(layer_, n);
  ++changes_[{layer_, n}];
  emit_({ActionType::AnimeDrawn, double(n), 0, layer_});
  // A plain move keeps the selection on what moved, so it can be nudged again; scaling or
  // turning changes its shape, so the selection is dropped.
  if (move.scale == 1 && move.rotation == 0) {
    auto moved = selection_;
    moved.x += int(std::lround(move.dx));
    moved.y += int(std::lround(move.dy));
    select(std::move(moved));
  } else
    select({});
  SetWindowTextW(GetDlgItem(hwnd_, CvMoveX), L"0");
  SetWindowTextW(GetDlgItem(hwnd_, CvMoveY), L"0");
  SetWindowTextW(GetDlgItem(hwnd_, CvScale), L"1");
  SetWindowTextW(GetDlgItem(hwnd_, CvRotate), L"0");
}
// クリンナップ: the drawing in hand becomes clean line art in the colour now in hand.
void CelCanvas::cleanupDrawing() {
  auto *img = target(false);
  if (!img)
    throw std::invalid_argument("这一帧在此层还没有原画");
  double t = field(CvThreshold, L"线阈值");
  if (!(t >= 1 && t <= 250))
    throw std::invalid_argument("线阈值需要 1–250");
  anime::CleanupOptions o;
  o.ink = uint8_t(std::lround(t));
  o.paper = uint8_t(std::min(255.0, std::lround(t) + 75.0));
  o.color = color();
  o.style = paintStyle();
  int n = frameDrawing();
  snapshot(layer_, n, L"线稿清理");
  *img = anime::cleanup(*img, o);
  store_->touched(layer_, n);
  ++changes_[{layer_, n}];
  checkKey_.clear();
  emit_({ActionType::AnimeDrawn, double(n), 0, layer_});
  invalidate();
}
void CelCanvas::autoInbetween() {
  if (!store_ || layer_.empty())
    throw std::invalid_argument("请先新建一个赛璐璐层");
  int i = timeline_.find("cel:" + layer_);
  if (i < 0)
    throw std::invalid_argument("此层还没有曝光");
  auto &keys = timeline_.tracks[size_t(i)].keys;
  int here = timeline_.exposed(timeline_.tracks[size_t(i)], frame_);
  const anime::Key *before = nullptr, *after = nullptr;
  for (auto &k : keys) {
    if (k.value[0] == 0)
      continue;
    if (k.frame < here)
      before = &k;
    else if (k.frame > here && !after)
      after = &k;
  }
  if (!before || !after)
    throw std::invalid_argument("自动中割需要这一帧前后各有一张原画");
  const auto *a = store_->get(layer_, int(before->value[0]));
  const auto *b = store_->get(layer_, int(after->value[0]));
  if (!a || !b || a->empty() || b->empty())
    throw std::invalid_argument("前后的原画读取失败");
  if (a->width != b->width || a->height != b->height)
    throw std::invalid_argument("前后的原画尺寸不同，无法中割");
  float t = float(here - before->frame) / float(after->frame - before->frame);
  auto made = anime::inbetween(*a, *b, t);
  int number = store_->next(layer_);
  snapshot(layer_, number, L"自动中割");
  store_->put(layer_, number, std::move(made));
  ++changes_[{layer_, number}];
  expose(number);
  emit_({ActionType::AnimeDrawn, double(number), 0, layer_});
}
std::wstring CelCanvas::fieldText(unsigned id) const {
  auto h = GetDlgItem(hwnd_, id);
  std::wstring s(size_t(GetWindowTextLengthW(h)) + 1, L'\0');
  s.resize(size_t(GetWindowTextW(h, s.data(), int(s.size()))));
  return s;
}
double CelCanvas::field(unsigned id, const wchar_t *what) const {
  auto s = fieldText(id);
  try {
    size_t used = 0;
    double v = std::stod(s, &used);
    if (used == s.size() && std::isfinite(v))
      return v;
  } catch (...) {
  }
  throw std::invalid_argument(utf8Text(rme::gui::tr(std::wstring(what)) + rme::gui::tr(std::wstring(L"需要数字"))));
}

// The drawing under the pen; a blank frame gets a new drawing exposed when create is set.
anime::Image *CelCanvas::target(bool create) {
  if (!store_ || layer_.empty())
    return nullptr;
  int n = frameDrawing();
  if (!n) {
    if (!create)
      return nullptr;
    n = store_->next(layer_);
    expose(n);
  }
  return &store_->edit(layer_, n, timeline_.paperWidth, timeline_.paperHeight);
}
void CelCanvas::expose(int number) {
  if (layer_.empty())
    throw std::invalid_argument("请先新建一个赛璐璐层");
  if (!selection_.empty())
    select({}); // the frame now shows another drawing
  // Shown here at once; the engine echoes the same timeline back.
  auto i = timeline_.ensure("cel:" + layer_, layer_);
  if (number < 0)
    timeline_.erase(i, frame_);
  else
    timeline_.put(i, {frame_, anime::Ease::Hold, {float(number)}});
  Action a{ActionType::AnimeExpose, double(frame_), double(number), layer_};
  emit_(std::move(a));
  invalidate();
}
void CelCanvas::snapshot(const std::string &layer, int number, const wchar_t *label) {
  auto *img = store_ ? store_->get(layer, number) : nullptr;
  undo_.push_back({layer, number, img ? *img : anime::Image{}, label});
  if (undo_.size() > 64)
    undo_.erase(undo_.begin());
  redo_.clear();
  if (stepped)
    stepped();
}
std::wstring CelCanvas::stepLabel(bool redo) const {
  auto &from = redo ? redo_ : undo_;
  return from.empty() ? std::wstring() : std::wstring(from.back().label);
}
bool CelCanvas::undo(bool redo) {
  auto &from = redo ? redo_ : undo_;
  auto &to = redo ? undo_ : redo_;
  if (from.empty() || !store_)
    return false;
  auto step = std::move(from.back());
  from.pop_back();
  auto *now = store_->get(step.layer, step.number);
  to.push_back({step.layer, step.number, now ? *now : anime::Image{}, step.label});
  if (step.image.empty())
    step.image = anime::Image(timeline_.paperWidth, timeline_.paperHeight);
  store_->put(step.layer, step.number, std::move(step.image));
  ++changes_[{step.layer, step.number}];
  emit_({ActionType::AnimeDrawn, double(step.number), 0, step.layer});
  invalidate();
  return true;
}

std::vector<anime::StrokePoint> CelCanvas::tapered(const std::vector<anime::StrokePoint> &in) const {
  if (SendMessageW(GetDlgItem(hwnd_, CvTaper), BM_GETCHECK, 0, 0) != BST_CHECKED || in.size() < 2)
    return in;
  // 入り抜き: the line starts and ends thin over the first and last ~15 % (at most 40 paper px).
  std::vector<float> along(in.size(), 0.f);
  for (size_t i = 1; i < in.size(); ++i)
    along[i] = along[i - 1] + std::hypot(in[i].x - in[i - 1].x, in[i].y - in[i - 1].y);
  float total = along.back(), ramp = std::min(40.f, total * .15f);
  // A closed shape (the pen comes back to where it started) keeps full width, so it stays
  // closed for the paint bucket.
  float size = float(std::clamp(field(CvSize, L"粗细"), .5, 400.0));
  if (std::hypot(in.back().x - in.front().x, in.back().y - in.front().y) <= std::max(3.f, size * 1.5f))
    return in;
  auto out = in;
  if (ramp <= .5f)
    return out;
  for (size_t i = 0; i < out.size(); ++i) {
    float edge = std::min(along[i], total - along[i]) / ramp;
    out[i].pressure *= std::clamp(.15f + .85f * edge, .15f, 1.f);
  }
  return out;
}
void CelCanvas::begin(float x, float y, float pressure) {
  if (playing_)
    return;
  if (tool_ == Tool::Fill || tool_ == Tool::Picker) {
    click(x, y);
    return;
  }
  if (tool_ == Tool::Select || tool_ == Tool::Lasso || tool_ == Tool::Wand) {
    auto *drawn = target(false);
    if (!drawn)
      throw std::invalid_argument("这一帧在此层还没有原画：先用笔画线稿，再框选");
    if (tool_ == Tool::Wand) {
      anime::FillOptions o;
      o.gap = int(std::clamp(field(CvGap, L"补间隙"), 0.0, 20.0));
      auto picked = anime::wandSelection(*drawn, int(x * drawn->width / timeline_.paperWidth),
                                         int(y * drawn->height / timeline_.paperHeight), o);
      if (picked.empty())
        MessageBeep(MB_OK);
      select(std::move(picked));
      return;
    }
    selecting_ = true;
    selX_ = x;
    selY_ = y;
    lasso_ = {{x, y, 1}};
    SetCapture(hwnd_);
    return;
  }
  if (!store_ || layer_.empty())
    throw std::invalid_argument("请先新建一个赛璐璐层");
  int had = frameDrawing();
  auto *img = target(tool_ == Tool::Pen);
  if (!img)
    throw std::invalid_argument("这一帧在此层没有原画可擦");
  (void)had; // a new drawing undoes to blank paper
  int n = frameDrawing();
  snapshot(layer_, n, tool_ == Tool::Eraser ? L"橡皮" : L"笔画");
  drawing_ = true;
  points_ = {{x, y, pressure}};
  lastRaw_ = points_[0];
  strokeLayer_ = anime::Image(img->width, img->height);
  release(strokeDib_);
  SetCapture(hwnd_);
}
void CelCanvas::extend(float x, float y, float pressure) {
  if (selecting_) {
    auto &last = lasso_.back();
    if (std::hypot(x - last.x, y - last.y) >= .5f)
      lasso_.push_back({x, y, 1});
    InvalidateRect(hwnd_, nullptr, FALSE);
    return;
  }
  if (!drawing_)
    return;
  // Live 手ブレ補正: each point follows the pen part of the way.
  float strength = float(std::clamp(field(CvStabilizer, L"手抖修正"), 0.0, 100.0) / 100);
  lastRaw_ = {x, y, pressure};
  auto &last = points_.back();
  float follow = 1 - strength * .85f;
  anime::StrokePoint p{last.x + (x - last.x) * follow, last.y + (y - last.y) * follow,
                       last.pressure + (pressure - last.pressure) * follow};
  if (std::hypot(p.x - last.x, p.y - last.y) < .4f)
    return;
  anime::Brush brush;
  brush.size = float(std::clamp(field(CvSize, L"粗细"), .5, 400.0));
  brush.color = color();
  brush.style = paintStyle();
  brush.erase = tool_ == Tool::Eraser;
  std::vector<anime::StrokePoint> segment{last, p};
  points_.push_back(p);
  float pad = brush.size + 3;
  RECT dirty{LONG(std::floor(std::min(segment[0].x, p.x) - pad)), LONG(std::floor(std::min(segment[0].y, p.y) - pad)),
             LONG(std::ceil(std::max(segment[0].x, p.x) + pad)), LONG(std::ceil(std::max(segment[0].y, p.y) + pad))};
  if (brush.erase) {
    auto *img = target(false);
    if (!img)
      return;
    anime::stroke(*img, segment, brush);
    ++changes_[{layer_, frameDrawing()}];
  } else {
    anime::stroke(strokeLayer_, segment, brush);
    upload(strokeDib_, strokeLayer_, dirty);
  }
  RECT r = paperRect();
  double s = (r.right - r.left) / double(timeline_.paperWidth);
  RECT screen{LONG(r.left + dirty.left * s) - 2, LONG(r.top + dirty.top * s) - 2, LONG(r.left + dirty.right * s) + 2,
              LONG(r.top + dirty.bottom * s) + 2};
  InvalidateRect(hwnd_, &screen, FALSE);
}
void CelCanvas::finish() {
  if (selecting_) {
    selecting_ = false;
    if (GetCapture() == hwnd_)
      ReleaseCapture();
    auto *drawn = target(false);
    auto points = std::move(lasso_);
    lasso_.clear();
    if (drawn) {
      if (tool_ == Tool::Select) {
        auto &end = points.back();
        select(anime::rectSelection(*drawn, int(std::lround(std::min(selX_, end.x))),
                                    int(std::lround(std::min(selY_, end.y))),
                                    int(std::lround(std::abs(end.x - selX_))),
                                    int(std::lround(std::abs(end.y - selY_)))));
      } else
        select(anime::lassoSelection(*drawn, points));
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
    return;
  }
  if (!drawing_)
    return;
  drawing_ = false;
  ReleaseCapture();
  int n = frameDrawing();
  auto *img = target(false);
  if (img && tool_ == Tool::Pen) {
    anime::Brush brush;
    brush.size = float(std::clamp(field(CvSize, L"粗细"), .5, 400.0));
    brush.color = color();
    brush.style = paintStyle();
    if (std::hypot(lastRaw_.x - points_.back().x, lastRaw_.y - points_.back().y) > .4f)
      points_.push_back(lastRaw_); // the line ends where the pen lifted
    auto line = tapered(points_);
    if (line.size() == 1)
      line.push_back({line[0].x + .01f, line[0].y, line[0].pressure}); // a dot
    anime::stroke(*img, line, brush);
  }
  if (img) {
    store_->touched(layer_, n);
    ++changes_[{layer_, n}];
    emit_({ActionType::AnimeDrawn, double(n), 0, layer_});
  }
  strokeLayer_ = {};
  release(strokeDib_);
  points_.clear();
  invalidate();
}
void CelCanvas::click(float x, float y) {
  if (tool_ == Tool::Picker) {
    anime::Color c{0, 0, 0, 0};
    if (auto *img = target(false))
      c = anime::pick(*img, int(x * img->width / timeline_.paperWidth), int(y * img->height / timeline_.paperHeight));
    if (c[3] == 0) {
      MessageBeep(MB_OK);
      return;
    }
    custom_ = {c[0], c[1], c[2], 255};
    int match = int(timeline_.palette.size()); // 自定义, unless the colour is in the 色指定表
    for (size_t i = 0; i < timeline_.palette.size(); ++i)
      if (timeline_.palette[i].color == custom_)
        match = int(i);
    SendMessageW(GetDlgItem(hwnd_, CvColor), CB_SETCURSEL, WPARAM(match), 0);
    setTool(Tool::Fill);
    invalidate();
    return;
  }
  auto *img = target(false);
  if (!img)
    throw std::invalid_argument("这一帧在此层还没有原画：先用笔画线稿，再上色");
  int n = frameDrawing();
  anime::Image before = *img;
  anime::FillOptions o;
  o.gap = int(std::clamp(field(CvGap, L"补间隙"), 0.0, 20.0));
  o.style = paintStyle();
  auto painted = anime::fill(*img, int(x * img->width / timeline_.paperWidth), int(y * img->height / timeline_.paperHeight),
                             color(), o);
  if (!painted) {
    MessageBeep(MB_OK);
    return;
  }
  undo_.push_back({layer_, n, std::move(before), L"填充"});
  if (undo_.size() > 64)
    undo_.erase(undo_.begin());
  redo_.clear();
  if (stepped)
    stepped();
  store_->touched(layer_, n);
  ++changes_[{layer_, n}];
  emit_({ActionType::AnimeDrawn, double(n), 0, layer_});
  invalidate();
}

void CelCanvas::release(Dib &d) {
  if (d.bitmap)
    DeleteObject(d.bitmap);
  d = {};
}
std::string CelCanvas::stackKey() const {
  bool needed = false;
  for (auto &t : timeline_.tracks) {
    needed |= anime::isCel(t.target) && !t.hidden && (t.blend != anime::Blend::Normal || t.opacity < 1);
    needed |= anime::isPegbar(t.target) && !t.hidden && !t.keys.empty();
  }
  if (!needed || !store_)
    return {};
  bool lightTable = SendMessageW(GetDlgItem(hwnd_, CvLightTable), BM_GETCHECK, 0, 0) == BST_CHECKED && !playing_;
  std::string key = std::to_string(frame_) + '/' + std::to_string(store_->revision()) + '/' + layer_ + '/' +
                    (lightTable ? "lt" : "") + (playing_ ? "p" : "") + '/' + std::to_string(timeline_.paperWidth) + 'x' +
                    std::to_string(timeline_.paperHeight);
  for (auto &t : timeline_.tracks)
    if (anime::isCel(t.target) && !t.hidden)
      key += '/' + t.target + '=' + std::to_string(anime::exposedDrawing(timeline_, anime::celLayer(t.target), frame_)) +
             '*' + std::to_string(t.opacity) + anime::blendName(t.blend);
  for (auto &t : timeline_.tracks)
    if (anime::isPegbar(t.target) && !t.hidden) {
      auto p = anime::pegbar(timeline_, anime::pegbarLayer(t.target), frame_);
      key += '/' + t.target + '=' + std::to_string(p.x) + ',' + std::to_string(p.y) + ',' + std::to_string(p.zoom) +
             ',' + std::to_string(p.rotation);
    }
  return key;
}
void CelCanvas::upload(Dib &d, const anime::Image &img, std::optional<RECT> dirty) {
  if (img.empty())
    return;
  if (!d.bitmap || d.width != img.width || d.height != img.height) {
    release(d);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = img.width;
    bi.bmiHeader.biHeight = -img.height;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    d.bitmap = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &d.bits, nullptr, 0);
    if (!d.bitmap)
      throw std::runtime_error("out of GDI memory for the canvas");
    d.width = img.width;
    d.height = img.height;
    dirty.reset();
  }
  RECT r = dirty.value_or(RECT{0, 0, img.width, img.height});
  r.left = std::clamp(r.left, 0L, LONG(img.width));
  r.right = std::clamp(r.right, 0L, LONG(img.width));
  r.top = std::clamp(r.top, 0L, LONG(img.height));
  r.bottom = std::clamp(r.bottom, 0L, LONG(img.height));
  auto *out = static_cast<uint8_t *>(d.bits);
  for (int y = r.top; y < r.bottom; ++y)
    for (int x = r.left; x < r.right; ++x) {
      auto s = img.at(x, y);
      auto o = out + (size_t(y) * img.width + x) * 4;
      unsigned a = s[3];
      o[0] = uint8_t(s[2] * a / 255);
      o[1] = uint8_t(s[1] * a / 255);
      o[2] = uint8_t(s[0] * a / 255);
      o[3] = uint8_t(a);
    }
  GdiFlush();
}

void CelCanvas::paint(HDC target, RECT client) {
  HDC dc = CreateCompatibleDC(target);
  HBITMAP frame = CreateCompatibleBitmap(target, std::max(1L, client.right), std::max(1L, client.bottom));
  auto oldFrame = SelectObject(dc, frame);
  auto fillRect = [&](RECT r, COLORREF c) {
    auto b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
  };
  fillRect(client, RGB(96, 100, 110));
  fillRect({0, 0, client.right, toolbarHeight_}, GetSysColor(COLOR_BTNFACE));
  RECT paper = paperRect();
  fillRect(paper, RGB(255, 255, 255));
  HDC src = CreateCompatibleDC(dc);
  SetStretchBltMode(dc, HALFTONE);
  auto draw = [&](Dib &d, BYTE opacity = 255) {
    if (!d.bitmap)
      return;
    auto old = SelectObject(src, d.bitmap);
    BLENDFUNCTION bf{AC_SRC_OVER, 0, opacity, AC_SRC_ALPHA};
    AlphaBlend(dc, paper.left, paper.top, paper.right - paper.left, paper.bottom - paper.top, src, 0, 0, d.width,
               d.height, bf);
    SelectObject(src, old);
  };
  auto drawing = [&](const std::string &layer, int number, const char *variant) -> Dib * {
    if (!store_ || number <= 0)
      return nullptr;
    auto *img = store_->get(layer, number);
    if (!img || img->empty())
      return nullptr;
    auto key = std::make_pair(layer + variant, number);
    size_t version = changes_[{layer, number}] + 1;
    auto &d = dibs_[key];
    if (!d.bitmap || uploaded_[key] != version) {
      if (*variant == 'b')
        upload(d, anime::tinted(*img, {40, 90, 240, 255}, .45f));
      else if (*variant == 'n')
        upload(d, anime::tinted(*img, {30, 170, 70, 255}, .45f));
      else
        upload(d, *img);
      uploaded_[key] = version;
    }
    return &d;
  };
  bool lightTable = SendMessageW(GetDlgItem(hwnd_, CvLightTable), BM_GETCHECK, 0, 0) == BST_CHECKED && !playing_;
  // Layers whose blend mode GDI cannot draw are composed on the CPU, as the exported frame is.
  // While the pen is down the pile is drawn layer by layer instead, so the stroke stays fast.
  auto key = drawing_ ? std::string() : stackKey();
  if (!key.empty()) {
    if (key != stackKey_ || !stackDib_.bitmap) {
      anime::Image pile(timeline_.paperWidth, timeline_.paperHeight, {255, 255, 255, 255});
      for (size_t k = timeline_.tracks.size(); k-- > 0;) {
        auto &t = timeline_.tracks[k];
        if (!anime::isCel(t.target) || t.hidden)
          continue;
        auto layer = anime::celLayer(t.target);
        bool current = layer == layer_;
        auto peg = anime::pegbar(timeline_, layer, frame_); // 動画台 of this layer alone
        auto lay = [&](const anime::Image &img, anime::Blend blend, float opacity) {
          anime::layOnPaper(pile, img, peg, blend, opacity);
        };
        if (current && lightTable && store_) {
          for (int direction : {-1, 1})
            if (auto *g = store_->get(layer, anime::neighbourDrawing(timeline_, layer, frame_, direction)))
              lay(anime::tinted(*g, direction < 0 ? anime::Color{40, 90, 240, 255} : anime::Color{30, 170, 70, 255},
                                .45f),
                  anime::Blend::Normal, 1);
        }
        if (!store_)
          continue;
        if (auto *img = store_->get(layer, anime::exposedDrawing(timeline_, layer, frame_)))
          lay(*img, t.blend, std::clamp(t.opacity, 0.f, 1.f) * (current || playing_ ? 1.f : 235 / 255.f));
      }
      upload(stackDib_, pile);
      stackKey_ = key;
    }
    draw(stackDib_);
  } else {
    for (size_t k = timeline_.tracks.size(); k-- > 0;) {
      auto &t = timeline_.tracks[k];
      if (!anime::isCel(t.target) || t.hidden)
        continue;
      auto layer = anime::celLayer(t.target);
      bool current = layer == layer_;
      if (current && lightTable) {
        if (auto *d = drawing(layer, anime::neighbourDrawing(timeline_, layer, frame_, -1), "b"))
          draw(*d);
        if (auto *d = drawing(layer, anime::neighbourDrawing(timeline_, layer, frame_, 1), "n"))
          draw(*d);
      }
      BYTE opacity = BYTE(std::lround(std::clamp(t.opacity, 0.f, 1.f) * (current || playing_ ? 255 : 235)));
      if (auto *d = drawing(layer, anime::exposedDrawing(timeline_, layer, frame_), ""))
        draw(*d, opacity);
      if (current && strokeDib_.bitmap)
        draw(strokeDib_);
    }
  }
  // 塗り残しチェック: the paper still enclosed by the lines of the drawing in hand.
  if (SendMessageW(GetDlgItem(hwnd_, CvFillCheck), BM_GETCHECK, 0, 0) == BST_CHECKED && !drawing_) {
    int n = frameDrawing();
    auto key = layer_ + '/' + std::to_string(n) + '/' + std::to_string(changes_[{layer_, n}]);
    if (key != checkKey_ || !checkDib_.bitmap) {
      release(checkDib_);
      if (auto *img = store_ ? store_->get(layer_, n) : nullptr)
        upload(checkDib_, anime::unpainted(*img));
      checkKey_ = key;
    }
    if (checkDib_.bitmap)
      draw(checkDib_);
  }
  // Selection: its edge over the paper, plus the marquee or lasso being dragged.
  {
    double s = (paper.right - paper.left) / double(timeline_.paperWidth);
    if (selectionDib_.bitmap && !selection_.empty()) {
      auto old = SelectObject(src, selectionDib_.bitmap);
      BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
      AlphaBlend(dc, LONG(paper.left + selection_.x * s), LONG(paper.top + selection_.y * s),
                 std::max(1L, LONG(selection_.width * s)), std::max(1L, LONG(selection_.height * s)), src, 0, 0,
                 selectionDib_.width, selectionDib_.height, bf);
      SelectObject(src, old);
    }
    if (selecting_ && !lasso_.empty()) {
      auto pen = CreatePen(PS_DOT, 1, RGB(24, 24, 32));
      auto oldPen = SelectObject(dc, pen);
      auto oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
      auto toClient = [&](const anime::StrokePoint &p) {
        return POINT{LONG(paper.left + p.x * s), LONG(paper.top + p.y * s)};
      };
      if (tool_ == Tool::Select) {
        auto a = toClient({selX_, selY_, 1}), b = toClient(lasso_.back());
        Rectangle(dc, std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x), std::max(a.y, b.y));
      } else {
        std::vector<POINT> pts;
        pts.reserve(lasso_.size() + 1);
        for (auto &p : lasso_)
          pts.push_back(toClient(p));
        pts.push_back(pts.front());
        Polyline(dc, pts.data(), int(pts.size()));
      }
      SelectObject(dc, oldBrush);
      SelectObject(dc, oldPen);
      DeleteObject(pen);
    }
  }
  DeleteDC(src);
  // Camera frame (撮影枠): what the 2D camera sees at this frame.
  if (!playing_) {
    auto cam = anime::camera2d(timeline_, frame_);
    float W = float(timeline_.paperWidth), H = float(timeline_.paperHeight);
    float aspect = timeline_.exportWidth ? float(timeline_.exportHeight) / timeline_.exportWidth : H / W;
    float hw = W * .5f / cam.zoom, hh = hw * aspect;
    float rad = cam.rotation * 3.14159265f / 180, c = std::cos(rad), s = std::sin(rad);
    double scale = (paper.right - paper.left) / double(W);
    POINT pts[5];
    const float corner[4][2]{{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}};
    for (int i = 0; i < 4; ++i) {
      float x = W * .5f + cam.x + corner[i][0] * c - corner[i][1] * s;
      float y = H * .5f + cam.y + corner[i][0] * s + corner[i][1] * c;
      pts[i] = {LONG(paper.left + x * scale), LONG(paper.top + y * scale)};
    }
    pts[4] = pts[0];
    auto pen = CreatePen(PS_DASH, 1, RGB(230, 40, 60));
    auto oldPen = SelectObject(dc, pen);
    SetBkMode(dc, TRANSPARENT);
    Polyline(dc, pts, 5);
    SelectObject(dc, oldPen);
    DeleteObject(pen);
    SetTextColor(dc, RGB(230, 40, 60));
    auto oldFont = SelectObject(dc, font_);
    std::wstring camLabel = rme::gui::tr(L"镜头");
    TextOutW(dc, pts[0].x + px(3), pts[0].y + px(2), camLabel.c_str(), int(camLabel.size()));
    SelectObject(dc, oldFont);
  }
  BitBlt(target, 0, 0, client.right, client.bottom, dc, 0, 0, SRCCOPY);
  SelectObject(dc, oldFrame);
  DeleteObject(frame);
  DeleteDC(dc);
}

void CelCanvas::command(unsigned id, unsigned notification) {
  switch (id) {
  case CvPen: setTool(Tool::Pen); break;
  case CvEraser: setTool(Tool::Eraser); break;
  case CvFill: setTool(Tool::Fill); break;
  case CvPicker: setTool(Tool::Picker); break;
  case CvColor:
    if (notification == CBN_SELCHANGE && tool_ == Tool::Eraser)
      setTool(Tool::Pen);
    break;
  case CvCustomColor: {
    static COLORREF saved[16]{};
    CHOOSECOLORW cc{sizeof(cc)};
    cc.hwndOwner = hwnd_;
    cc.rgbResult = RGB(custom_[0], custom_[1], custom_[2]);
    cc.lpCustColors = saved;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (ChooseColorW(&cc)) {
      custom_ = {GetRValue(cc.rgbResult), GetGValue(cc.rgbResult), GetBValue(cc.rgbResult), 255};
      SendMessageW(GetDlgItem(hwnd_, CvColor), CB_SETCURSEL, WPARAM(timeline_.palette.size()), 0);
    }
    break;
  }
  case CvRestyle: { // 色指定: change this colour of the 色指定表 and repaint what used it
    int i = styleIndex();
    if (i < 0)
      throw std::invalid_argument("自定义色不在色指定表里，改不了；请先选表里的一色");
    auto now = timeline_.palette[size_t(i)].color;
    static COLORREF saved[16]{};
    CHOOSECOLORW cc{sizeof(cc)};
    cc.hwndOwner = hwnd_;
    cc.rgbResult = RGB(now[0], now[1], now[2]);
    cc.lpCustColors = saved;
    cc.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (!ChooseColorW(&cc))
      break;
    Action a{ActionType::AnimePalette, double(i), 0, timeline_.palette[size_t(i)].name};
    a.values = {double(GetRValue(cc.rgbResult)), double(GetGValue(cc.rgbResult)), double(GetBValue(cc.rgbResult)),
                double(now[3])};
    emit_(std::move(a));
    break;
  }
  case CvLayer:
    if (notification == CBN_SELCHANGE) {
      auto box = GetDlgItem(hwnd_, CvLayer);
      auto i = SendMessageW(box, CB_GETCURSEL, 0, 0);
      std::wstring name(size_t(SendMessageW(box, CB_GETLBTEXTLEN, i, 0)) + 1, L'\0');
      name.resize(size_t(SendMessageW(box, CB_GETLBTEXT, i, reinterpret_cast<LPARAM>(name.data()))));
      layer_ = utf8Text(name);
      if (!selection_.empty())
        select({});
      invalidate();
    }
    break;
  case CvNewLayer: {
    std::string name;
    for (char c = 'A'; c <= 'Z' && name.empty(); ++c)
      if (timeline_.find(std::string("cel:") + c) < 0)
        name = std::string(1, c);
    for (int i = 1; name.empty(); ++i)
      if (timeline_.find("cel:L" + std::to_string(i)) < 0)
        name = "L" + std::to_string(i);
    layer_ = name;
    if (!selection_.empty())
      select({});
    emit_({ActionType::AnimeLayer, 0, 0, name, {}, "add"});
    break;
  }
  case CvNewDrawing:
    if (!store_ || layer_.empty())
      throw std::invalid_argument("请先新建一个赛璐璐层");
    expose(store_->next(layer_));
    store_->edit(layer_, frameDrawing(), timeline_.paperWidth, timeline_.paperHeight);
    break;
  case CvBlank: expose(0); break;
  case CvRemoveExposure: expose(-1); break;
  case CvExpose: {
    double n = field(CvNumber, L"原画编号");
    if (n < 1 || n > 9999 || n != std::floor(n))
      throw std::invalid_argument("原画编号需要 1–9999");
    if (!store_ || !store_->get(layer_, int(n)))
      throw std::invalid_argument("此层还没有原画 " + std::to_string(int(n)));
    expose(int(n));
    break;
  }
  case CvLightTable: invalidate(); break;
  case CvSelect: setTool(Tool::Select); break;
  case CvLasso: setTool(Tool::Lasso); break;
  case CvWand: setTool(Tool::Wand); break;
  case CvApplyTransform: applyTransform(); break;
  case CvDeselect: select({}); break;
  case CvInbetween: autoInbetween(); break;
  case CvCleanup: cleanupDrawing(); break;
  case CvFillCheck:
    checkKey_.clear();
    invalidate();
    break;
  case CvCamKey:
  case CvPegKey: {
    if (id == CvPegKey && layer_.empty())
      throw std::invalid_argument("请先新建一个赛璐璐层");
    Action a{ActionType::AnimeKey, double(frame_), 0, id == CvPegKey ? "pegbar:" + layer_ : "camera2d"};
    a.values = {field(CvCamX, L"镜头 X"), field(CvCamY, L"镜头 Y"), field(CvCamZoom, L"镜头缩放"), field(CvCamRotate, L"镜头旋转")};
    if (!(a.values[2] > 0))
      throw std::invalid_argument("镜头缩放必须大于 0");
    emit_(std::move(a));
    break;
  }
  case CvImport: {
    if (!store_ || layer_.empty())
      throw std::invalid_argument("请先新建一个赛璐璐层");
    wchar_t file[32768]{};
    std::wstring answer;
    if (auto test = _wgetenv(L"RME_TEST_OPEN"); test && *test)
      answer = test;
    else {
      OPENFILENAMEW dialog{sizeof(dialog)};
      dialog.hwndOwner = hwnd_;
      dialog.lpstrFile = file;
      dialog.nMaxFile = 32768;
      dialog.lpstrFilter = rme::gui::tr(L"图片\0*.png;*.jpg;*.jpeg;*.bmp;*.tga\0");
      dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
      if (!GetOpenFileNameW(&dialog))
        break;
      answer = file;
    }
    auto t = editor::loadTexture(utf8Text(answer));
    anime::Image src;
    src.width = t.width;
    src.height = t.height;
    src.rgba = std::move(t.rgba);
    // Stretched onto the paper through the compositor (identity camera, transparent paper).
    anime::Timeline single;
    single.paperWidth = src.width;
    single.paperHeight = src.height;
    single.put(single.ensure("cel:x", "x"), {0, anime::Ease::Hold, {1}});
    auto look = [&](const std::string &, int) -> const anime::Image * { return &src; };
    auto fitted = anime::compose(single, 0, look, timeline_.paperWidth, timeline_.paperHeight, {0, 0, 0, 0});
    int n = store_->next(layer_);
    store_->put(layer_, n, std::move(fitted));
    ++changes_[{layer_, n}];
    expose(n);
    emit_({ActionType::AnimeDrawn, double(n), 0, layer_});
    break;
  }
  default: break;
  }
}

LRESULT CALLBACK CelCanvas::proc(HWND hwnd, UINT message, WPARAM w, LPARAM l) {
  if (message == WM_NCCREATE) {
    auto *self = static_cast<CelCanvas *>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams);
    self->hwnd_ = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
  }
  auto *self = reinterpret_cast<CelCanvas *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  if (!self)
    return DefWindowProcW(hwnd, message, w, l);
  try {
    return self->handle(message, w, l);
  } catch (const std::exception &e) {
    self->drawing_ = false;
    self->selecting_ = false;
    if (GetCapture() == hwnd)
      ReleaseCapture();
    Action a{ActionType::AnimeDrawn, -1, 0, e.what()};
    a.extra = "error";
    self->emit_(std::move(a));
    return 0;
  }
}
LRESULT CelCanvas::handle(UINT message, WPARAM w, LPARAM l) {
  switch (message) {
  case WM_SIZE: layout(); return 0;
  case WM_ERASEBKGND: return 1;
  case WM_PAINT: {
    PAINTSTRUCT ps;
    auto dc = BeginPaint(hwnd_, &ps);
    RECT c;
    GetClientRect(hwnd_, &c);
    paint(dc, c);
    EndPaint(hwnd_, &ps);
    return 0;
  }
  case WM_COMMAND:
    command(LOWORD(w), HIWORD(w));
    if (LOWORD(w) == CvColor || LOWORD(w) == CvCustomColor)
      InvalidateRect(GetDlgItem(hwnd_, CvCustomColor), nullptr, FALSE);
    return 0;
  case WM_DRAWITEM: drawButton(*reinterpret_cast<const DRAWITEMSTRUCT *>(l)); return TRUE;
  case WM_CTLCOLORSTATIC: {
    SetBkMode(HDC(w), TRANSPARENT);
    return LRESULT(GetSysColorBrush(COLOR_BTNFACE));
  }
  case WM_POINTERDOWN:
  case WM_POINTERUPDATE:
  case WM_POINTERUP: {
    POINTER_INPUT_TYPE type = PT_POINTER;
    UINT32 id = GET_POINTERID_WPARAM(w);
    if (!GetPointerType(id, &type) || type != PT_PEN)
      break;
    POINTER_PEN_INFO pen{};
    if (!GetPointerPenInfo(id, &pen))
      break;
    POINT p = pen.pointerInfo.ptPixelLocation;
    ScreenToClient(hwnd_, &p);
    float pressure = (pen.penMask & PEN_MASK_PRESSURE) ? pen.pressure / 1024.f : 1.f;
    if (message == WM_POINTERDOWN) {
      SetFocus(hwnd_);
      if (p.y > toolbarHeight_)
        begin(paperX(p.x), paperY(p.y), pressure);
    } else if (message == WM_POINTERUPDATE)
      extend(paperX(p.x), paperY(p.y), pressure);
    else
      finish();
    return 0;
  }
  case WM_LBUTTONDOWN: {
    SetFocus(hwnd_);
    int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
    if (y > toolbarHeight_)
      begin(paperX(x), paperY(y), 1.f);
    return 0;
  }
  case WM_MOUSEMOVE:
    if ((drawing_ || selecting_) && (w & MK_LBUTTON))
      extend(paperX(GET_X_LPARAM(l)), paperY(GET_Y_LPARAM(l)), 1.f);
    return 0;
  case WM_LBUTTONUP: finish(); return 0;
  case WM_CAPTURECHANGED:
    if ((drawing_ || selecting_) && HWND(l) != hwnd_)
      finish();
    return 0;
  case WM_KEYDOWN:
    if (GetKeyState(VK_CONTROL) < 0 && (w == 'Z' || w == 'Y')) {
      SendMessageW(GetParent(hwnd_), WM_COMMAND, MAKEWPARAM(w == 'Y' ? RedoEdit : UndoEdit, BN_CLICKED), 0);
      return 0;
    }
    if (GetKeyState(VK_CONTROL) < 0 && w == 'A') {
      if (auto *img = target(false))
        select(anime::rectSelection(*img, 0, 0, img->width, img->height));
      return 0;
    }
    if (w == 'B')
      setTool(Tool::Pen);
    else if (w == 'E')
      setTool(Tool::Eraser);
    else if (w == 'G')
      setTool(Tool::Fill);
    else if (w == 'I')
      setTool(Tool::Picker);
    else if (w == 'M')
      setTool(Tool::Select);
    else if (w == 'L')
      setTool(Tool::Lasso);
    else if (w == 'W')
      setTool(Tool::Wand);
    else if ((w == VK_DELETE || w == VK_BACK) && !selection_.empty())
      clearSelected();
    else if (w == VK_ESCAPE && !selection_.empty())
      select({});
    return 0;
  case CanvasPaperOrigin: {
    auto r = paperRect();
    return MAKELONG(r.left, r.top);
  }
  case CanvasPaperScale: {
    auto r = paperRect();
    return LRESULT((r.right - r.left) * 10000.0 / timeline_.paperWidth);
  }
  case CanvasSetColor:
    custom_ = {GetRValue(COLORREF(l)), GetGValue(COLORREF(l)), GetBValue(COLORREF(l)), 255};
    SendMessageW(GetDlgItem(hwnd_, CvColor), CB_SETCURSEL, WPARAM(timeline_.palette.size()), 0);
    return 0;
  case CanvasSelection:
    return selection_.empty() ? 0 : MAKELONG(selection_.width, selection_.height);
  case CanvasRestyle: { // the 改色 command with the colour given, so a check needs no dialog
    int i = styleIndex();
    if (i < 0)
      return 0;
    Action a{ActionType::AnimePalette, double(i), 0, timeline_.palette[size_t(i)].name};
    a.values = {double(GetRValue(COLORREF(l))), double(GetGValue(COLORREF(l))), double(GetBValue(COLORREF(l))),
                double(timeline_.palette[size_t(i)].color[3])};
    emit_(std::move(a));
    return 1;
  }
  case CanvasProbe: {
    auto *img = target(false);
    if (!img)
      return 0;
    auto c = anime::pick(*img, int(w) * img->width / timeline_.paperWidth, int(l) * img->height / timeline_.paperHeight);
    return LRESULT(uint32_t(c[0]) | uint32_t(c[1]) << 8 | uint32_t(c[2]) << 16 | uint32_t(c[3]) << 24);
  }
  case WM_GETDLGCODE: return DLGC_WANTALLKEYS;
  default: break;
  }
  return DefWindowProcW(hwnd_, message, w, l);
}
} // namespace rme::gui
