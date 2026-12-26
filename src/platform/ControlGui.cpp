#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
// clang-format off
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
// clang-format on
#include "rme/platform/ControlGui.hpp"
#include "CelCanvas.hpp"
#include "CharacterExport.hpp"
#include "rme/platform/Localization.hpp"
#include "TimelineView.hpp"
#include "rme/platform/WindowsIcon.hpp"
#include "rme/editor/EditorAssets.hpp"
#include "rme/avg/Menu.hpp"
#include "rme/editor/Primitives.hpp"
#include "rme/editor/ProjectDocument.hpp"
#include "rme/editor/EngineSettings.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <map>
#include <mutex>
#include <sstream>
#include <stdexcept>

namespace rme::gui {
namespace {
std::wstring wide(const std::string &s) {
  if (s.empty())
    return {};
  int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
                              int(s.size()), nullptr, 0);
  if (!n)
    throw std::invalid_argument("GUI text is not UTF-8");
  std::wstring out(size_t(n), L'\0');
  MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()),
                      out.data(), n);
  return out;
}
std::string utf8(const std::wstring &s) {
  if (s.empty())
    return {};
  int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(),
                              int(s.size()), nullptr, 0, nullptr, nullptr);
  if (!n)
    throw std::invalid_argument("GUI contains invalid Unicode");
  std::string out(size_t(n), '\0');
  WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), int(s.size()),
                      out.data(), n, nullptr, nullptr);
  return out;
}
// Labels are written in Chinese; set() shows them in the current UI language.
void set(HWND h, const std::wstring &s) {
  if (h)
    SetWindowTextW(h, tr(s).c_str());
}
std::wstring text(HWND h) {
  int n = GetWindowTextLengthW(h);
  std::wstring out(size_t(n) + 1, L'\0');
  GetWindowTextW(h, out.data(), n + 1);
  out.resize(n);
  return out;
}
std::wstring decimal(double x) {
  std::wostringstream s;
  s << std::setprecision(6) << x;
  return s.str();
}
double number(HWND h) {
  auto s = text(h);
  size_t used = 0;
  double x = std::stod(s, &used);
  if (used != s.size() || !std::isfinite(x))
    throw std::invalid_argument("请输入有效数值");
  return x;
}
} // namespace
bool Options::parse(const std::string &a) {
  if (a == "--gui" || a == "--gui=1")
    enabled = true;
  else if (a == "--gui=0")
    enabled = false;
  else if (a == "--gui-floating")
    integrated = false;
  else if (a == "--gui-suite") {
    enabled = true;
    integrated = true;
  } else if (a.starts_with("--project="))
    project = a.substr(10);
  else if (a == "--gui-report")
    report = true;
  else
    return false;
  return true;
}
struct Window::Impl {
  struct Panel {
    const char *name;
    HWND hwnd = nullptr;
  };
  HWND owner = nullptr, hwnd = nullptr, summary = nullptr,
       feedbackLabel = nullptr;
  std::array<Panel, 13> panels{{{"world"},
                                {"stream"},
                                {"network"},
                                {"assets"},
                                {"materials"},
                                {"motion"},
                                {"particles"},
                                {"project"},
                                {"plugins"},
                                {"placement"},
                                {"spectrum"},
                                {"lights"},
                                {"medium"}}};
  Content content;
  rs::State spectrumState;
  bool syncingSpectrum = false;
  rs::Lighting lightState;
  rs::Medium mediumState;
  COLORREF customColors[16]{};
  int dockTabsEnd = 0; // right edge of the bottom dock's tabs (layoutSuite)
  editor::Scenery scenery;
  HMENU sceneryMenu() {
    auto m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, MenuSceneColor, tr(L"背景颜色…"));
    AppendMenuW(m, MF_STRING, MenuSceneImage, tr(L"背景图片…"));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, MenuFloorColor, tr(L"地板颜色…"));
    AppendMenuW(m, MF_STRING, MenuFloorImage, tr(L"地板图片…"));
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, MenuSceneColorReset, tr(L"恢复默认背景和地板"));
    return m;
  }
  // Colour for the background (0) or floor (1): RME_TEST_COLOR "r g b" (0..255) in automated checks.
  void pickScenery(int target) {
    COLORREF chosen = 0;
    bool picked = false;
    if (auto given = _wgetenv(L"RME_TEST_COLOR"); given && *given) {
      int r = 0, g = 0, b = 0;
      if (swscanf_s(given, L"%d %d %d", &r, &g, &b) == 3) {
        chosen = RGB(r, g, b);
        picked = true;
      }
    } else {
      auto &c = target ? scenery.floorColor : scenery.background;
      CHOOSECOLORW dialog{sizeof(dialog)};
      dialog.hwndOwner = suite ? suite : hwnd;
      dialog.rgbResult = RGB(int(c[0] * 255 + .5f), int(c[1] * 255 + .5f), int(c[2] * 255 + .5f));
      dialog.lpCustColors = customColors;
      dialog.Flags = CC_FULLOPEN | CC_RGBINIT;
      picked = ChooseColorW(&dialog) != 0;
      chosen = dialog.rgbResult;
    }
    if (!picked)
      return;
    Action a{ActionType::SetBackground, double(target)};
    a.values = {GetRValue(chosen) / 255.0, GetGValue(chosen) / 255.0, GetBValue(chosen) / 255.0};
    queue(std::move(a));
  }
  // Image for the background (0) or floor (1): RME_TEST_OPEN gives the file in automated checks.
  void pickSceneryImage(int target) {
    std::wstring file;
    if (auto given = _wgetenv(L"RME_TEST_OPEN"); given && *given)
      file = given;
    else {
      wchar_t name[32768]{};
      OPENFILENAMEW dialog{sizeof(dialog)};
      dialog.hwndOwner = suite ? suite : hwnd;
      dialog.lpstrFile = name;
      dialog.nMaxFile = 32768;
      dialog.lpstrFilter = L"图片\0*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.dds\0全部文件\0*.*\0";
      dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
      if (!GetOpenFileNameW(&dialog))
        return;
      file = name;
    }
    queue({ActionType::SetBackground, double(target), 0, utf8(file)});
  }
  // RollingAnime look colours (shadow 影色, line 線色, gradient パラ), as the timeline has them.
  std::array<float, 3> lookShade{.62f, .56f, .78f}, lookInk{.02f, .015f, .025f}, lookPara{1, .72f, .5f};
  bool updatingTimeline = false;
  std::array<HWND, 13> tabs{};
  HWND suite = nullptr;
  bool integrated = true, playing = false;
  HFONT font = nullptr, boldFont = nullptr, titleFont = nullptr;
  HWND title = nullptr;
  std::vector<HWND> navHeadings;
  std::array<bool, 4> navCollapsed{};
  static constexpr unsigned navGroupOf(unsigned page) {
    return page == 9 || page == 11 || page == 0 ? 0 : page >= 3 && page <= 6 ? 1 : page == 10 || page == 12 ? 2 : 3;
  }
  std::vector<std::string> treeFiles;
  std::vector<uint64_t> observedSelection;
  std::string undoLabel, redoLabel;
  // RollingAnime: one undo order over project edits ('P') and drawing-desk strokes ('C').
  std::vector<char> undoOrder, redoOrder;
  uint64_t projectSerial = 0;
  unsigned dpi = 96;
  Status status;
  std::vector<Action> actions;
  unsigned selected = 0;
  uint64_t queued = 0;
  double previousScale = 1, lastRefresh = -1, observedDuration = -1;
  double observedScale = -1, observedLoad = -1, observedUnload = -1;
  bool hidden = false, registered = false, initialized = false;
  std::string previousAddress, projectFile;
  bool projectDirty = false;
  std::exception_ptr error;
  static LRESULT CALLBACK closeOwner(HWND h, UINT m, WPARAM w, LPARAM l,
                                     UINT_PTR id, DWORD_PTR data) {
    auto p = reinterpret_cast<Impl *>(data);
    if (m == WM_CLOSE) {
      p->queue({ActionType::CloseEditor});
      return 0;
    }
    if (m == WM_NCDESTROY)
      RemoveWindowSubclass(h, closeOwner, id);
    return DefSubclassProc(h, m, w, l);
  }
  static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto p = reinterpret_cast<Impl *>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (m == WM_NCCREATE) {
      p = static_cast<Impl *>(
          reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams);
      SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
    }
    if (p)
      try {
        LRESULT result = 0;
        if (p->themed(h, m, w, l, result))
          return result;
        if ((m == WM_VSCROLL || m == WM_MOUSEWHEEL) && p->panelScroll(h, m, w))
          return 0;
        if (m == WM_DPICHANGED && h == p->hwnd) {
          p->dpiChanged(h, HIWORD(w), *reinterpret_cast<RECT *>(l));
          return 0;
        }
        if (m == WM_HSCROLL &&
            p->spectrumScroll(reinterpret_cast<HWND>(l), LOWORD(w)))
          return 0;
        if (m == WM_HSCROLL &&
            p->item(5, MotionTimeline) == reinterpret_cast<HWND>(l) &&
            !p->updatingTimeline) {
          double value = double(SendMessageW(p->item(5, MotionTimeline),
                                             TBM_GETPOS, 0, 0)) /
                         1000 * p->status.motionDuration;
          set(p->item(5, SeekTime), decimal(value));
          p->queue({ActionType::SeekMotion, value});
          return 0;
        }
        if (m == WM_DRAWITEM && (w == AddPlugin || w == RemovePluginButton)) {
          auto item = reinterpret_cast<DRAWITEMSTRUCT *>(l);
          auto r = item->rcItem;
          bool add = w == AddPlugin, down = item->itemState & ODS_SELECTED,
               off = item->itemState & ODS_DISABLED;
          auto color = off ? RGB(170, 170, 170)
                       : add ? (down ? RGB(26, 127, 55) : RGB(46, 160, 67))
                             : (down ? RGB(164, 14, 38) : RGB(207, 34, 46));
          FillRect(item->hDC, &r, GetSysColorBrush(COLOR_BTNFACE));
          auto brush = CreateSolidBrush(color);
          auto pen = CreatePen(PS_SOLID, 1, color);
          auto oldBrush = SelectObject(item->hDC, brush), oldPen = SelectObject(item->hDC, pen);
          int radius = std::max(4, int(r.bottom - r.top) / 4);
          RoundRect(item->hDC, r.left, r.top, r.right, r.bottom, radius, radius);
          SelectObject(item->hDC, oldBrush);
          SelectObject(item->hDC, oldPen);
          DeleteObject(brush);
          DeleteObject(pen);
          // The sign is drawn as bars so it stays crisp at any DPI.
          int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
          int half = std::max(4, int(std::min(r.right - r.left, r.bottom - r.top)) * 3 / 10);
          int thick = std::max(2, half / 3);
          RECT bar{cx - half, cy - thick / 2, cx + half, cy - thick / 2 + thick};
          FillRect(item->hDC, &bar, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
          if (add) {
            RECT stem{cx - thick / 2, cy - half, cx - thick / 2 + thick, cy + half};
            FillRect(item->hDC, &stem, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
          }
          if (item->itemState & ODS_FOCUS) {
            auto focus = r;
            InflateRect(&focus, -3, -3);
            DrawFocusRect(item->hDC, &focus);
          }
          return TRUE;
        }
        if (m == WM_DRAWITEM && w >= PickDark && w <= PickLight) {
          auto item = reinterpret_cast<DRAWITEMSTRUCT *>(l);
          auto c = p->spectrumState.palette.data() + (w - PickDark) * 3;
          auto color = RGB(int(c[0] * 255), int(c[1] * 255), int(c[2] * 255));
          auto brush = CreateSolidBrush(color);
          FillRect(item->hDC, &item->rcItem, brush);
          DeleteObject(brush);
          FrameRect(item->hDC, &item->rcItem,
                    GetSysColorBrush(COLOR_BTNSHADOW));
          SetBkMode(item->hDC, TRANSPARENT);
          SetTextColor(item->hDC,
                       (c[0] * .21f + c[1] * .72f + c[2] * .07f) > .5f
                           ? RGB(0, 0, 0)
                           : RGB(255, 255, 255));
          auto rect = item->rcItem;
          DrawTextW(item->hDC, L"选色…", -1, &rect,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE);
          if (item->itemState & ODS_FOCUS)
            DrawFocusRect(item->hDC, &rect);
          return TRUE;
        }
        if (m == WM_NOTIFY) {
          auto n = reinterpret_cast<NMHDR *>(l);
          if (n->idFrom == ProjectTree && n->code == NM_DBLCLK) {
            auto tree = p->item(7, ProjectTree);
            auto selected = TreeView_GetSelection(tree);
            TVITEMW v{};
            v.mask = TVIF_PARAM;
            v.hItem = selected;
            if (selected &&
                SendMessageW(tree, TVM_GETITEMW, 0,
                             reinterpret_cast<LPARAM>(&v)) && v.lParam > 0 &&
                size_t(v.lParam) <= p->content.files.size()) {
              auto &f = p->content.files[size_t(v.lParam) - 1];
              if (!f.directory) {
                std::string path = p->content.root + "/" + f.relative;
                for (auto &a : p->content.assets)
                  if (a.record == path) {
                    path = a.source;
                    break;
                  }
                if (editor::projectFilename(path))
                  p->queue({ActionType::OpenProject, 0, 0, path});
                else {
                  set(p->item(3, ImportPath), wide(path));
                  p->select(3);
                }
              }
            }
            return 0;
          }
        }
        if (m == WM_COMMAND) {
          p->command(LOWORD(w), HIWORD(w));
          return 0;
        }
        if (m == WM_CLOSE && h == p->hwnd) {
          ShowWindow(h, SW_HIDE);
          p->layoutSuite();
          return 0;
        }
        if (m == WM_SIZE && h == p->hwnd) {
          p->layout();
          return 0;
        }
        if (m == WM_GETMINMAXINFO && h == p->hwnd) {
          auto info = reinterpret_cast<MINMAXINFO *>(l);
          info->ptMinTrackSize = {p->px(480), p->px(520)};
          return 0;
        }
        if (m == WM_NCDESTROY) {
          if (h == p->hwnd)
            p->hwnd = nullptr;
          for (auto &f : p->panels)
            if (f.hwnd == h)
              f.hwnd = nullptr;
          SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        }
      } catch (...) {
        p->error = std::current_exception();
      }
    return DefWindowProcW(h, m, w, l);
  }
  Layout startLayout;
  Impl(void *o, Options options, bool hide)
      : owner(static_cast<HWND>(o)), integrated(options.integrated),
        hidden(hide), startLayout(options.layout) {
    language(Language(std::clamp(options.layout.language, 0, 2)));
    anime = options.anime;
    if (anime) {
      showTimeline = true;
      bottomHeight = 360;
    }
    if (!IsWindow(owner))
      throw std::invalid_argument("GUI needs a valid engine owner window");
    if (!SetWindowSubclass(owner, closeOwner, reinterpret_cast<UINT_PTR>(this),
                           reinterpret_cast<DWORD_PTR>(this)))
      throw std::runtime_error("cannot attach project close guard");
    try {
      if (options.enabled)
        show();
    } catch (...) {
      RemoveWindowSubclass(owner, closeOwner, reinterpret_cast<UINT_PTR>(this));
      if (hwnd)
        DestroyWindow(hwnd);
      releaseGraphics();
      throw;
    }
  }
  ~Impl() {
    characterExport.reset();
    if (IsWindow(owner))
      RemoveWindowSubclass(owner, closeOwner, reinterpret_cast<UINT_PTR>(this));
    if (suite && IsWindow(suite))
      DestroyWindow(suite);
    if (hwnd && IsWindow(hwnd))
      DestroyWindow(hwnd);
    releaseGraphics();
  }
  void releaseGraphics() {
    for (auto f : {font, boldFont, titleFont})
      if (f)
        DeleteObject(f);
    DeleteObject(pageBrush);
    DeleteObject(frameBrush);
  }
  HWND control(HWND parent, const wchar_t *cls, const wchar_t *label,
               unsigned id, int x, int y, int width, int height,
               DWORD style = 0) {
    auto h =
        CreateWindowExW(cls == std::wstring(L"EDIT") ? WS_EX_CLIENTEDGE : 0,
                        cls, label, WS_CHILD | WS_VISIBLE | style, x, y, width,
                        height, parent, reinterpret_cast<HMENU>(UINT_PTR(id)),
                        GetModuleHandleW(nullptr), nullptr);
    if (!h)
      throw std::runtime_error("cannot create GUI control");
    SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    if (cls == std::wstring(L"EDIT"))
      SendMessageW(h, EM_SETLIMITTEXT, 256, 0);
    return h;
  }
  HWND item(unsigned panel, unsigned id) const {
    return panels[panel].hwnd ? GetDlgItem(panels[panel].hwnd, int(id))
                              : nullptr;
  }
  void create() {
    if (hwnd)
      return;
    static std::once_flag once;
    std::call_once(once, [] {
      INITCOMMONCONTROLSEX common{sizeof(common), ICC_STANDARD_CLASSES |
                                                      ICC_TREEVIEW_CLASSES |
                                                      ICC_BAR_CLASSES};
      InitCommonControlsEx(&common);
      WNDCLASSW wc{};
      wc.lpfnWndProc = proc;
      wc.hInstance = GetModuleHandleW(nullptr);
      wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
      wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
      wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(101));
      wc.lpszClassName = L"RME_Gui";
      if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        throw std::runtime_error("GUI class registration failed");
      wc.lpszClassName = L"RME_GuiFrame";
      if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        throw std::runtime_error("GUI frame registration failed");
    });
    dpi = std::max(96u, GetDpiForWindow(owner));
    if (!font)
      makeFonts();
    RECT rect{};
    GetWindowRect(owner, &rect);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST),
                    &monitor);
    int x = std::clamp(
        int(rect.right) + 8, int(monitor.rcWork.left),
        std::max(int(monitor.rcWork.left), int(monitor.rcWork.right) - px(640)));
    int y = std::clamp(
        int(rect.top), int(monitor.rcWork.top),
        std::max(int(monitor.rcWork.top), int(monitor.rcWork.bottom) - px(820)));
    hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT, L"RME_Gui",
                           L"RME Editor — 项目工作台", WS_OVERLAPPEDWINDOW, x,
                           y, px(640), px(820), owner, nullptr,
                           GetModuleHandleW(nullptr), this);
    if (!hwnd)
      throw std::runtime_error("cannot create GUI window");
    rme::platform::setWindowIcon(hwnd);
    for (unsigned i = 0; i < panels.size(); ++i)
      tabs[i] = control(hwnd, L"BUTTON", pageName(i), WorldTab + i, 0, 0, 10,
                        10, WS_TABSTOP | BS_OWNERDRAW);
    // Group headers: they hold no page of their own; a click folds or unfolds the group.
    unsigned groupId = NavGroupFirst;
    for (auto group : {L"场景", L"资产", L"画面", L"项目"})
      navHeadings.push_back(control(hwnd, L"BUTTON", group, groupId++, 0, 0, 10, 10,
                                    WS_TABSTOP | BS_OWNERDRAW));
    for (unsigned g = 0; g < 4; ++g)
      navCollapsed[g] = (startLayout.collapsedGroups >> g) & 1;
    title = control(hwnd, L"STATIC", L"", 0, 0, 0, 10, 10);
    SendMessageW(title, WM_SETFONT, reinterpret_cast<WPARAM>(titleFont), TRUE);
    summary = control(hwnd, L"STATIC", L"引擎准备中…", 0, 14, 52, 360, 42);
    control(hwnd, L"EDIT", L"", ProjectFile, 12, 58, 380, 28,
            WS_TABSTOP | ES_AUTOHSCROLL);
    SendMessageW(GetDlgItem(hwnd, ProjectFile), EM_SETLIMITTEXT, 32767, 0);
    SendMessageW(GetDlgItem(hwnd, ProjectFile), EM_SETCUEBANNER, 0,
                 reinterpret_cast<LPARAM>(tr(anime ? L"项目文件 .raeproj" : L"项目文件 .rmeproj")));
    control(hwnd, L"BUTTON", L"打开项目", OpenProject, 405, 58, 95, 29,
            WS_TABSTOP);
    control(hwnd, L"BUTTON", L"保存项目", SaveProject, 510, 58, 95, 29,
            WS_TABSTOP);
    control(hwnd, L"BUTTON", L"另存为…", SaveProjectAs, 615, 58, 110, 29,
            WS_TABSTOP);
    control(hwnd, L"BUTTON", L"关联扩展名", RegisterProject, 738, 58, 145, 29,
            WS_TABSTOP);
    feedbackLabel = control(hwnd, L"STATIC", L"F8 显示／隐藏面板", Feedback, 14,
                            560, 360, 48);
    for (auto &p : panels) {
      p.hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, L"RME_GuiFrame",
                               wide(p.name).c_str(), WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN |
                                   WS_VSCROLL,
                               12, 104, 370, 440, hwnd, nullptr,
                               GetModuleHandleW(nullptr), this);
      if (!p.hwnd)
        throw std::runtime_error("cannot create named GUI frame");
    }
    createWorldPages();
    createEditorPages();
    createPlacementPage();
    createSpectrumPage();
    createOpticalPages();
    populate();
    registered = true;
    layout();
    select(0);
    refresh(true);
    integrate();
  }
  static LRESULT CALLBACK suiteProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto p = reinterpret_cast<Impl *>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (m == WM_NCCREATE) {
      p = static_cast<Impl *>(
          reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams);
      SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
      p->suite = h;
    }
    if (p) {
      LRESULT result = 0;
      if (p->themed(h, m, w, l, result))
        return result;
      if (m == WM_HSCROLL && l && GetDlgCtrlID(reinterpret_cast<HWND>(l)) == TlMorphWeight) {
        try {
          p->morphSlider(LOWORD(w) == TB_ENDTRACK);
        } catch (...) {
          p->error = std::current_exception();
        }
        return 0;
      }
      if (m == WM_INITMENUPOPUP) {
        p->syncMenuChecks(reinterpret_cast<HMENU>(w));
        return 0;
      }
      if (m == WM_COMMAND) {
        auto source = reinterpret_cast<HWND>(l);
        try {
          if (!p->suiteCommand(LOWORD(w), HIWORD(w), source))
            p->command(LOWORD(w), HIWORD(w));
        } catch (...) {
          p->error = std::current_exception();
        }
        // Toolbar clicks must leave viewport shortcuts working.
        if (source && ofClass(source, L"Button") && GetFocus() == source)
          SetFocus(p->owner);
        return 0;
      }
      if (m == WM_PAINT) {
        p->paintSuite();
        return 0;
      }
      if (m == WM_DPICHANGED) {
        p->dpiChanged(h, HIWORD(w), *reinterpret_cast<RECT *>(l));
        return 0;
      }
      if (m == WM_SETCURSOR && reinterpret_cast<HWND>(w) == h &&
          LOWORD(l) == HTCLIENT) {
        POINT at{};
        GetCursorPos(&at);
        ScreenToClient(h, &at);
        if (int s = p->splitter(at)) {
          SetCursor(LoadCursor(nullptr, s == 3 ? IDC_SIZENS : IDC_SIZEWE));
          return TRUE;
        }
      }
      if (m == WM_LBUTTONDOWN || (m == WM_MOUSEMOVE && p->dragging)) {
        POINT at{short(LOWORD(l)), short(HIWORD(l))};
        if (m == WM_LBUTTONDOWN) {
          p->dragging = p->splitter(at);
          if (p->dragging)
            SetCapture(h);
        } else
          p->dragSplitter(at);
        return 0;
      }
      if (m == WM_LBUTTONUP && p->dragging) {
        ReleaseCapture();
        return 0;
      }
      if (m == WM_CAPTURECHANGED)
        p->dragging = 0;
      if (m == WM_SIZE) {
        p->layoutSuite();
        return 0;
      }
      if (m == WM_GETMINMAXINFO) {
        reinterpret_cast<MINMAXINFO *>(l)->ptMinTrackSize = {
            p->px(1230), p->px(620)};
        return 0;
      }
      if (m == WM_CLOSE) {
        p->queue({ActionType::CloseEditor});
        return 0;
      }
      if (m == WM_NCDESTROY) {
        p->suite = nullptr;
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
      }
    }
    return DefWindowProcW(h, m, w, l);
  }
  // ---- Adaptive page layout -------------------------------------------------
  // Pages are described as rows of weighted cells in 96-dpi units. layoutPanel
  // turns them into pixels for the current width and DPI, and scrolls the page
  // when it is taller than the dock.
  struct Cell {
    HWND window = nullptr;
    int fixed = 0; // > 0 takes that many units of width; otherwise shares.
  };
  struct Row {
    int height = 0;
    std::vector<Cell> cells;
    bool grow = false, wrap = false;
    int gap = 6;
  };
  std::array<std::vector<Row>, 13> rows;
  std::array<int, 13> scroll{}, contentHeight{};
  int px(int units) const { return MulDiv(units, int(dpi), 96); }
  HWND make(unsigned page, const wchar_t *cls, const wchar_t *label,
            unsigned id, DWORD style = 0) {
    return control(panels[page].hwnd, cls, label, id, 0, 0, 10, 10, style);
  }
  HWND caption(unsigned page, const wchar_t *label) {
    return make(page, L"STATIC", label, 0, SS_ENDELLIPSIS | SS_CENTERIMAGE);
  }
  HWND edit(unsigned page, const wchar_t *value, unsigned id) {
    return make(page, L"EDIT", value, id, WS_TABSTOP | ES_AUTOHSCROLL);
  }
  HWND button(unsigned page, const wchar_t *label, unsigned id) {
    return make(page, L"BUTTON", label, id, WS_TABSTOP);
  }
  HWND checkbox(unsigned page, const wchar_t *label, unsigned id) {
    return make(page, L"BUTTON", label, id, WS_TABSTOP | BS_AUTOCHECKBOX);
  }
  HWND listbox(unsigned page, unsigned id, DWORD style = 0) {
    return make(page, L"LISTBOX", L"", id,
                WS_BORDER | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY |
                    LBS_NOINTEGRALHEIGHT | style);
  }
  HWND combobox(unsigned page, unsigned id) {
    return make(page, L"COMBOBOX", L"", id,
                WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL);
  }
  void row(unsigned page, int height, std::vector<Cell> cells,
           bool grow = false, int gap = 6) {
    rows[page].push_back({height, std::move(cells), grow, false, gap});
  }
  void buttons(unsigned page, std::initializer_list<HWND> list) {
    std::vector<Cell> cells;
    for (auto h : list)
      cells.push_back({h});
    row(page, 28, std::move(cells));
  }
  void pathRow(unsigned page, const wchar_t *value, unsigned id,
               unsigned browseId) {
    auto field = edit(page, value, id);
    row(page, 26, {{field}, {button(page, L"浏览…", browseId), 72}});
  }
  void heading(unsigned page, const wchar_t *label) {
    auto h = caption(page, label);
    headings.push_back(h);
    SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(boldFont), TRUE);
    if (!rows[page].empty())
      rows[page].back().gap = 14;
    row(page, 20, {{h}});
  }
  void note(unsigned page, const wchar_t *label) {
    auto h = make(page, L"STATIC", label, 0);
    notes.push_back(h);
    rows[page].push_back({18, {{h}}, false, true, 8});
  }
  struct Field {
    const wchar_t *label, *value;
    unsigned id;
  };
  void fields(unsigned page, const std::vector<Field> &list, size_t columns) {
    for (size_t i = 0; i < list.size(); i += columns) {
      std::vector<Cell> labels, edits;
      for (size_t j = i; j < i + columns; ++j) {
        bool used = j < list.size();
        labels.push_back({used ? caption(page, list[j].label) : nullptr});
        edits.push_back(
            {used ? edit(page, list[j].value, list[j].id) : nullptr});
      }
      row(page, 18, std::move(labels), false, 2);
      row(page, 26, std::move(edits), false, 8);
    }
  }
  static bool ofClass(HWND h, const wchar_t *name) {
    wchar_t cls[64]{};
    GetClassNameW(h, cls, 64);
    return lstrcmpiW(cls, name) == 0;
  }
  int wrappedHeight(HWND h, int width) {
    auto dc = GetDC(h);
    auto old = SelectObject(dc, font);
    RECT r{0, 0, width, 0};
    auto s = text(h);
    DrawTextW(dc, s.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    ReleaseDC(h, dc);
    return int(r.bottom);
  }
  // Rows move past each other while scrolling, so reusing on-screen pixels
  // would leave pieces of one control inside another.
  static void relocate(HWND h, int x, int y, int w, int height) {
    SetWindowPos(h, nullptr, x, y, w, height,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS | SWP_NOREDRAW);
  }
  void layoutPanel(unsigned index) {
    auto h = panels[index].hwnd;
    if (!h || rows[index].empty())
      return;
    const int margin = px(10);
    RECT r{};
    GetWindowRect(h, &r);
    // Reserve the scrollbar width so its appearance never changes the layout.
    const int full = r.right - r.left, client = r.bottom - r.top;
    const int width =
        std::max(px(120), full - 2 * margin - GetSystemMetrics(SM_CXVSCROLL));
    std::vector<int> heights;
    int total = margin, growing = 0;
    for (auto &line : rows[index]) {
      int height = px(line.height);
      if (line.wrap)
        height = std::max(height, wrappedHeight(line.cells[0].window, width));
      heights.push_back(height);
      growing += line.grow;
      total += height + px(line.gap);
    }
    int extra = growing && client > total ? (client - total) / growing : 0;
    if (extra)
      total = client;
    contentHeight[index] = total;
    scroll[index] = std::clamp(scroll[index], 0, std::max(0, total - client));
    SCROLLINFO info{};
    info.cbSize = sizeof(info);
    info.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    info.nMax = std::max(0, total - 1);
    info.nPage = UINT(std::max(1, client));
    info.nPos = scroll[index];
    SetScrollInfo(h, SB_VERT, &info, TRUE);
    int y = margin - scroll[index];
    for (size_t i = 0; i < rows[index].size(); ++i) {
      auto &line = rows[index][i];
      int height = heights[i] + (line.grow ? extra : 0), gap = px(6);
      int available = width - gap * int(line.cells.size() - 1), shares = 0;
      for (auto &c : line.cells) {
        if (c.fixed)
          available -= px(c.fixed);
        else
          ++shares;
      }
      int x = margin, used = 0, seen = 0;
      for (auto &c : line.cells) {
        int w = px(c.fixed);
        if (!c.fixed) {
          int end = std::max(0, available) * ++seen / shares;
          w = end - used;
          used = end;
        }
        // Single-line edits draw at the top, so keep them snug to the text.
        int h2 = ofClass(c.window, L"ComboBox") ? px(260)
                 : ofClass(c.window, L"Edit")   ? std::min(height, px(23))
                                                : height;
        if (c.window)
          relocate(c.window, x, y + std::max(0, height - h2) / 2, w, h2);
        x += w + gap;
      }
      y += height + px(line.gap);
    }
    RedrawWindow(h, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
  }
  void scrollPanel(unsigned index, int position) {
    RECT r{};
    GetClientRect(panels[index].hwnd, &r);
    position = std::clamp(position, 0,
                          std::max(0, contentHeight[index] - int(r.bottom)));
    if (position == scroll[index])
      return;
    scroll[index] = position;
    layoutPanel(index);
    UpdateWindow(panels[index].hwnd);
  }
  bool panelScroll(HWND h, UINT m, WPARAM w) {
    for (unsigned i = 0; i < panels.size(); ++i)
      if (panels[i].hwnd == h) {
        RECT r{};
        GetClientRect(h, &r);
        int p = scroll[i];
        if (m == WM_MOUSEWHEEL) {
          scrollPanel(i, p - GET_WHEEL_DELTA_WPARAM(w) * px(60) / WHEEL_DELTA);
          return true;
        }
        SCROLLINFO info{};
        info.cbSize = sizeof(info);
        info.fMask = SIF_ALL;
        GetScrollInfo(h, SB_VERT, &info);
        switch (LOWORD(w)) {
        case SB_LINEUP: p -= px(24); break;
        case SB_LINEDOWN: p += px(24); break;
        case SB_PAGEUP: p -= int(r.bottom); break;
        case SB_PAGEDOWN: p += int(r.bottom); break;
        case SB_THUMBTRACK:
        case SB_THUMBPOSITION: p = info.nTrackPos; break;
        case SB_TOP: p = 0; break;
        case SB_BOTTOM: p = contentHeight[i]; break;
        }
        scrollPanel(i, p);
        return true;
      }
    return false;
  }
  // Keyboard navigation must not move focus to a clipped control.
  void revealFocus() {
    auto focus = GetFocus(), panel = panels[selected].hwnd;
    if (!focus || !panel || GetParent(focus) != panel)
      return;
    RECT f{}, r{};
    GetWindowRect(focus, &f);
    MapWindowPoints(nullptr, panel, reinterpret_cast<POINT *>(&f), 2);
    GetClientRect(panel, &r);
    if (f.top < 0)
      scrollPanel(selected, scroll[selected] + f.top - px(8));
    else if (f.bottom > r.bottom && f.bottom - f.top < r.bottom)
      scrollPanel(selected, scroll[selected] + f.bottom - r.bottom + px(8));
  }

  // ---- Fonts and colours ----------------------------------------------------
  static constexpr COLORREF pageColor = RGB(250, 250, 251),
                            frameColor = RGB(232, 234, 238),
                            lineColor = RGB(205, 209, 216),
                            accent = RGB(0, 103, 192),
                            mutedText = RGB(96, 102, 112);
  HBRUSH pageBrush = CreateSolidBrush(pageColor),
         frameBrush = CreateSolidBrush(frameColor);
  std::vector<HWND> headings, notes;
  void makeFonts() {
    auto f = [&](int size, int weight) {
      return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE,
                         DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                         CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                         L"Microsoft YaHei UI");
    };
    font = f(13, FW_NORMAL);
    boldFont = f(13, FW_SEMIBOLD);
    titleFont = f(17, FW_SEMIBOLD);
  }
  static BOOL CALLBACK applyFont(HWND h, LPARAM data) {
    auto p = reinterpret_cast<Impl *>(data);
    if (h == p->owner || IsChild(p->owner, h))
      return TRUE;
    bool bold = std::find(p->headings.begin(), p->headings.end(), h) !=
                p->headings.end();
    auto f = h == p->title ? p->titleFont : bold ? p->boldFont : p->font;
    SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);
    return TRUE;
  }
  void applyFonts() {
    if (hwnd)
      EnumChildWindows(hwnd, applyFont, reinterpret_cast<LPARAM>(this));
    if (suite)
      EnumChildWindows(suite, applyFont, reinterpret_cast<LPARAM>(this));
  }
  void dpiChanged(HWND h, unsigned value, RECT r) {
    dpi = value;
    HFONT old[]{font, boldFont, titleFont};
    makeFonts();
    applyFonts();
    if (timelineView)
      timelineView->dpi(dpi);
    if (celCanvas)
      celCanvas->dpi(dpi);
    for (auto f : old)
      DeleteObject(f);
    if (auto list = suiteItem(DockAssetList))
      SendMessageW(list, LB_SETCOLUMNWIDTH, px(220), 0);
    SetWindowPos(h, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    layoutSuite();
    layout();
  }
  bool themed(HWND h, UINT m, WPARAM w, LPARAM l, LRESULT &result) {
    if (m == WM_CTLCOLORSTATIC || m == WM_CTLCOLORBTN) {
      auto dc = reinterpret_cast<HDC>(w);
      auto child = reinterpret_cast<HWND>(l);
      if (ofClass(child, L"Edit"))
        return false;
      auto in = [&](const std::vector<HWND> &v) {
        return std::find(v.begin(), v.end(), child) != v.end();
      };
      bool frame = h == suite || h == hwnd;
      bool failed = feedbackError && (child == feedbackLabel ||
                                      child == suiteItem(StatusText));
      SetTextColor(dc, failed ? RGB(196, 43, 28)
                       : in(notes) || in(navHeadings) ? mutedText
                                                      : RGB(28, 30, 34));
      SetBkColor(dc, frame ? frameColor : pageColor);
      result = reinterpret_cast<LRESULT>(frame ? frameBrush : pageBrush);
      return true;
    }
    if (m == WM_ERASEBKGND) {
      RECT r{};
      GetClientRect(h, &r);
      FillRect(reinterpret_cast<HDC>(w), &r,
               h == suite || h == hwnd ? frameBrush : pageBrush);
      result = 1;
      return true;
    }
    if (m == WM_DRAWITEM && w == DockPreview) {
      drawThumbnail(*reinterpret_cast<DRAWITEMSTRUCT *>(l));
      result = TRUE;
      return true;
    }
    if (m == WM_DRAWITEM && w >= NavGroupFirst && w <= NavGroupLast) {
      drawGroup(*reinterpret_cast<DRAWITEMSTRUCT *>(l));
      result = TRUE;
      return true;
    }
    if (m == WM_DRAWITEM && ((w >= WorldTab && w <= MediumTab) ||
                             w == DockAssets || w == DockOutput || w == DockTimeline)) {
      drawTab(*reinterpret_cast<DRAWITEMSTRUCT *>(l));
      result = TRUE;
      return true;
    }
    return false;
  }
  // A small muted caption with a rule above it and a fold arrow on the right, so it
  // reads as a section title rather than a page button.
  void drawGroup(const DRAWITEMSTRUCT &d) {
    unsigned g = d.CtlID - NavGroupFirst;
    auto r = d.rcItem;
    FillRect(d.hDC, &r, frameBrush);
    if (g > 0) {
      auto line = CreateSolidBrush(lineColor);
      RECT rule{r.left + px(12), r.top, r.right - px(10), r.top + std::max(1, px(1))};
      FillRect(d.hDC, &rule, line);
      DeleteObject(line);
    }
    bool hot = (d.itemState & ODS_SELECTED) != 0;
    auto old = SelectObject(d.hDC, boldFont);
    SetBkMode(d.hDC, TRANSPARENT);
    SetTextColor(d.hDC, hot ? RGB(45, 48, 54) : mutedText);
    RECT label = r;
    label.left += px(12);
    label.top += px(3);
    auto caption = text(d.hwndItem);
    DrawTextW(d.hDC, caption.c_str(), -1, &label, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    // Fold arrow: a small filled triangle, right for folded, down for open.
    int cx = r.right - px(18), cy = (r.top + px(3) + r.bottom) / 2, a = px(4);
    POINT tri[3];
    if (navCollapsed[g])
      tri[0] = {cx - a / 2, cy - a}, tri[1] = {cx - a / 2, cy + a}, tri[2] = {cx + a, cy};
    else
      tri[0] = {cx - a, cy - a / 2}, tri[1] = {cx + a, cy - a / 2}, tri[2] = {cx, cy + a};
    auto brush = CreateSolidBrush(mutedText);
    auto pen = CreatePen(PS_SOLID, 1, mutedText);
    auto ob = SelectObject(d.hDC, brush), op = SelectObject(d.hDC, pen);
    Polygon(d.hDC, tri, 3);
    SelectObject(d.hDC, ob);
    SelectObject(d.hDC, op);
    DeleteObject(brush);
    DeleteObject(pen);
    SelectObject(d.hDC, old);
    if ((d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT)) {
      auto focus = d.rcItem;
      InflateRect(&focus, -px(2), -px(2));
      DrawFocusRect(d.hDC, &focus);
    }
  }
  void drawTab(const DRAWITEMSTRUCT &d) {
    bool dock = d.CtlID == DockAssets || d.CtlID == DockOutput || d.CtlID == DockTimeline;
    bool active = !dock ? d.CtlID - WorldTab == selected
                  : d.CtlID == DockTimeline ? showTimeline
                  : d.CtlID == DockOutput   ? showOutput && !showTimeline
                                            : !showOutput && !showTimeline;
    auto r = d.rcItem;
    FillRect(d.hDC, &r, active ? pageBrush : frameBrush);
    if (active) {
      auto brush = CreateSolidBrush(accent);
      RECT bar = r;
      if (dock)
        bar.bottom = bar.top + px(2);
      else
        bar.right = bar.left + px(3);
      FillRect(d.hDC, &bar, brush);
      DeleteObject(brush);
    }
    auto label = text(d.hwndItem);
    auto old = SelectObject(d.hDC, active ? boldFont : font);
    SetBkMode(d.hDC, TRANSPARENT);
    SetTextColor(d.hDC, active ? accent : RGB(45, 48, 54));
    if (!dock)
      r.left += px(12);
    DrawTextW(d.hDC, label.c_str(), -1, &r,
              (dock ? DT_CENTER : DT_LEFT) | DT_VCENTER | DT_SINGLELINE |
                  DT_NOPREFIX);
    SelectObject(d.hDC, old);
    if ((d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT)) {
      auto focus = d.rcItem;
      InflateRect(&focus, -px(2), -px(2));
      DrawFocusRect(d.hDC, &focus);
    }
  }

  // ---- Integrated workspace -------------------------------------------------
  // Sizes are 96-dpi units; the user drags the gaps between docks.
  int leftWidth = 220, rightWidth = 470, bottomHeight = 190;
  // RollingAnime: timeline tab of the bottom dock.
  bool anime = false, showTimeline = false, timelinePlaying = false;
  std::unique_ptr<TimelineView> timelineView;
  std::unique_ptr<CelCanvas> celCanvas;
  std::unique_ptr<CharacterExport> characterExport;
  // A GLB chosen in the asset list is what the window starts with.
  void openCharacterExport() {
    try {
      if (!characterExport)
        characterExport = std::make_unique<CharacterExport>(
            suite ? suite : hwnd, [this](const std::wstring &line, bool failed) { feedback(utf8(line), failed); });
      std::wstring model;
      auto index = SendMessageW(item(3, AssetList), LB_GETCURSEL, 0, 0);
      if (index >= 0 && size_t(index) < content.assets.size()) {
        std::filesystem::path source = wide(content.assets[size_t(index)].source);
        auto ext = source.extension().wstring();
        if (!_wcsicmp(ext.c_str(), L".glb") || !_wcsicmp(ext.c_str(), L".gltf"))
          model = std::filesystem::absolute(source).wstring();
      }
      characterExport->open(model);
    } catch (const std::exception &e) {
      feedback(e.what(), true);
    }
  }
  bool canvas2d = false; // the timeline is in hand-drawn 2D mode: the drawing desk replaces the 3D view
  std::vector<std::string> morphNames;
  int dragging = 0;
  bool showOutput = false, syncingDock = false, feedbackError = false;
  std::wstring outputText;
  struct SuiteAreas {
    RECT toolbar{}, left{}, view{}, bottom{}, right{}, status{};
    bool docks = false;
  };
  SuiteAreas areas() const {
    SuiteAreas a;
    RECT r{};
    GetClientRect(suite, &r);
    int w = r.right, h = r.bottom, bar = px(40), gap = px(5);
    a.docks = hwnd && (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_VISIBLE);
    a.toolbar = {0, 0, w, bar};
    int bottom = std::max(bar + 1, h - px(26));
    a.status = {0, bottom, w, h};
    if (!a.docks) {
      a.view = {0, bar, w, bottom};
      return a;
    }
    // Docks give way before the viewport becomes unusable.
    int right = std::clamp(px(rightWidth), px(360),
                           std::max(px(360), w - px(480) - 2 * gap));
    int left = std::clamp(px(leftWidth), px(140),
                          std::max(px(140), w - right - px(320) - 2 * gap));
    int low = std::clamp(px(bottomHeight), px(110),
                         std::max(px(110), bottom - bar - px(200) - gap));
    a.right = {w - right, bar, w, bottom};
    a.bottom = {0, bottom - low, w - right - gap, bottom};
    a.left = {0, bar, left, bottom - low - gap};
    a.view = {left + gap, bar, w - right - gap, bottom - low - gap};
    return a;
  }
  HWND suiteItem(unsigned id) const {
    return suite ? GetDlgItem(suite, int(id)) : nullptr;
  }
  // Button width that fits its label in the current language, at least `least` pixels.
  int fit(unsigned id, int least) {
    auto c = suiteItem(id);
    if (!c)
      return least;
    // Labels need a little air, check boxes room for the box, buttons their frame.
    wchar_t cls[32]{};
    GetClassNameW(c, cls, 32);
    auto style = GetWindowLongW(c, GWL_STYLE);
    bool box = !_wcsicmp(cls, L"Button") && ((style & 0xF) == BS_AUTOCHECKBOX || (style & 0xF) == BS_CHECKBOX);
    int pad = !_wcsicmp(cls, L"Static") ? px(6) : box ? px(24) : !_wcsicmp(cls, L"Button") ? px(16) : -1;
    if (pad < 0)
      return least;
    auto label = text(c);
    auto dc = GetDC(c);
    auto old = SelectObject(dc, font);
    SIZE size{};
    GetTextExtentPoint32W(dc, label.c_str(), int(label.size()), &size);
    SelectObject(dc, old);
    ReleaseDC(c, dc);
    return std::max(least, int(size.cx) + pad);
  }
  void place(unsigned id, int x, int y, int w, int h, bool visible = true) {
    auto c = suiteItem(id);
    if (!c)
      return;
    SetWindowPos(c, nullptr, x, y, std::max(0, w), std::max(0, h),
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    ShowWindow(c, visible ? SW_SHOWNA : SW_HIDE);
  }
  void layoutSuite() {
    if (!suite || !IsWindow(owner) || IsIconic(suite))
      return;
    auto a = areas();
    struct Tool {
      unsigned id;
      int width, gap;
    };
    const Tool tools[]{{OpenProject, 60, 4},  {SaveProject, 60, 16},
                       {UndoEdit, 70, 4},     {RedoEdit, 70, 16},
                       {TogglePlay, 110, 4},  {Pause, 82, 16},
                       {CameraReset, 82, 4},  {Preview, 82, 4},
                       {MenuScript, 82, 16},  {ToggleDocks, 118, 4}};
    int x = px(8);
    for (auto &t : tools) {
      bool game = t.id == TogglePlay || t.id == Pause || t.id == MenuScript;
      if (anime && game) {
        place(t.id, 0, 0, 0, 0, false);
        continue;
      }
      int width = fit(t.id, px(t.width));
      place(t.id, x, px(6), width, px(28));
      x += width + px(t.gap);
    }
    place(FpsText, x + px(8), px(11), px(216), px(20));
    x += px(224);
    int deviceWidth = int(a.toolbar.right) - x - px(18);
    place(DeviceText, x + px(8), px(11), deviceWidth, px(20),
          deviceWidth > px(100));
    place(StatusText, px(10), a.status.top + px(4), a.status.right - px(20),
          px(18));
    MoveWindow(owner, a.view.left, a.view.top,
               std::max(1L, a.view.right - a.view.left),
               std::max(1L, a.view.bottom - a.view.top), TRUE);
    if (celCanvas) {
      bool desk = anime && canvas2d;
      MoveWindow(celCanvas->hwnd(), a.view.left, a.view.top, std::max(1L, a.view.right - a.view.left),
                 std::max(1L, a.view.bottom - a.view.top), TRUE);
      ShowWindow(celCanvas->hwnd(), desk ? SW_SHOW : SW_HIDE);
      ShowWindow(owner, desk ? SW_HIDE : SW_SHOW);
    }
    if (hwnd && a.docks)
      MoveWindow(hwnd, a.right.left, a.right.top, a.right.right - a.right.left,
                 a.right.bottom - a.right.top, TRUE);
    int lw = a.left.right, lt = a.left.top, lh = a.left.bottom - a.left.top;
    int lights = std::clamp(lh / 4, px(54), px(120)), head = px(28);
    place(HierarchyTitle, px(10), lt + px(6), lw - px(84), px(20), a.docks);
    place(AddObject, lw - px(70), lt + px(2), px(68), px(25), a.docks);
    place(HierarchyList, 0, lt + head, lw, lh - lights - 2 * head, a.docks);
    place(LightTitle, px(10), a.left.bottom - lights - head + px(6),
          lw - px(16), px(20), a.docks);
    place(DockLights, 0, a.left.bottom - lights, lw, lights, a.docks);
    int bt = a.bottom.top, bw = a.bottom.right, bh = a.bottom.bottom - bt;
    bool assets = a.docks && !showOutput && !showTimeline;
    // Dock tabs as wide as their (translated) names, at least 84 px; the tools follow them.
    int tabs = 0;
    for (unsigned id : {unsigned(DockAssets), unsigned(DockOutput), unsigned(DockTimeline)}) {
      if (id == DockTimeline && !anime)
        continue;
      int width = fit(id, px(84));
      place(id, tabs, bt, width, px(30), a.docks);
      tabs += width;
    }
    dockTabsEnd = tabs;
    int dx = tabs + px(10);
    for (auto [id, least, shown] : {std::tuple{unsigned(DockImport), 72, true}, {unsigned(LoadAsset), 90, true},
                                    {unsigned(UseAsCharacter), 82, !anime}, {unsigned(DockDelete), 60, true}}) {
      int width = fit(id, px(least));
      place(id, dx, bt + px(2), width, px(26), assets && shown);
      if (shown)
        dx += width + px(4);
    }
    place(DockFilter, dx + px(4), bt + px(3), std::min(px(220), bw - dx - px(8)),
          px(24), assets && bw > dx + px(70));
    bool picture = assets && !thumbnail.empty() && bw > px(420);
    int side = picture ? std::min(px(300), bw / 3) : 0;
    place(DockAssetList, 0, bt + px(31), bw - side, bh - px(31), assets);
    place(DockPreview, bw - side + px(6), bt + px(35), side - px(12),
          bh - px(62), picture);
    place(DockPreviewText, bw - side + px(6), bt + bh - px(24), side - px(12),
          px(20), picture);
    place(DockLog, 0, bt + px(31), bw, bh - px(31), a.docks && showOutput && !showTimeline);
    if (anime)
      layoutTimeline(a.docks, a.docks && showTimeline, bt, bw, bh);
    InvalidateRect(suite, nullptr, TRUE);
  }
  // 1 = left dock, 2 = right dock, 3 = bottom dock.
  int splitter(POINT p) const {
    auto a = areas();
    if (!a.docks)
      return 0;
    if (p.y >= a.right.top && p.y < a.right.bottom && p.x >= a.view.right &&
        p.x < a.right.left)
      return 2;
    if (p.x < a.bottom.right && p.y >= a.view.bottom && p.y < a.bottom.top)
      return 3;
    if (p.y >= a.left.top && p.y < a.left.bottom && p.x >= a.left.right &&
        p.x < a.view.left)
      return 1;
    return 0;
  }
  void dragSplitter(POINT p) {
    auto a = areas();
    auto units = [&](int pixels) { return MulDiv(pixels, 96, int(dpi)); };
    if (dragging == 1)
      leftWidth = std::clamp(units(p.x), 140, 600);
    if (dragging == 2)
      rightWidth = std::clamp(units(a.toolbar.right - p.x), 360, 1000);
    if (dragging == 3)
      bottomHeight = std::clamp(units(a.status.top - p.y), 110, 700);
    layoutSuite();
    UpdateWindow(suite);
  }
  // ---- RollingAnime timeline dock ------------------------------------------
  template <class Add> void createTimelineControls(Add &add) {
    INITCOMMONCONTROLSEX bars{sizeof(bars), ICC_BAR_CLASSES};
    InitCommonControlsEx(&bars);
    add(L"BUTTON", L"时间轴", DockTimeline, BS_OWNERDRAW);
    add(L"BUTTON", L"|◀", TlFirst);
    add(L"BUTTON", L"◀◆", TlPrevKey);
    add(L"BUTTON", L"▶ 播放", TlPlay);
    add(L"BUTTON", L"◆▶", TlNextKey);
    add(L"BUTTON", L"▶|", TlLast);
    add(L"BUTTON", L"◆ 关键帧", TlKey);
    add(L"BUTTON", L"镜头关键帧", TlCameraKey);
    add(L"BUTTON", L"删除关键帧", TlDeleteKey);
    auto ease = add(L"COMBOBOX", L"", TlEase, CBS_DROPDOWNLIST | WS_VSCROLL);
    for (auto name : {L"保持", L"线性", L"缓入", L"缓出", L"缓入缓出", L"タメ", L"ツメ"})
      SendMessageW(ease, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
    SendMessageW(ease, CB_SETCURSEL, 1, 0);
    add(L"BUTTON", L"自动关键帧", TlAutoKey, BS_AUTOCHECKBOX);
    add(L"STATIC", L"帧 1 / 120", TlFrame, SS_ENDELLIPSIS | SS_NOPREFIX);
    add(L"STATIC", L"帧率", TlFpsLabel, SS_RIGHT);
    add(L"EDIT", L"24", TlFps, ES_NUMBER);
    add(L"STATIC", L"总帧数", TlLengthLabel, SS_RIGHT);
    add(L"EDIT", L"120", TlLength, ES_NUMBER);
    auto on = add(L"COMBOBOX", L"", TlOnN, CBS_DROPDOWNLIST | WS_VSCROLL);
    for (auto name : {L"逐帧（一拍一）", L"一拍二", L"一拍三", L"一拍四"})
      SendMessageW(on, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
    SendMessageW(on, CB_SETCURSEL, 0, 0);
    add(L"BUTTON", L"应用", TlApply);
    add(L"BUTTON", L"卡通着色", TlToon, BS_AUTOCHECKBOX);
    add(L"BUTTON", L"描边", TlOutline, BS_AUTOCHECKBOX);
    add(L"STATIC", L"粗细", TlWidthLabel, SS_RIGHT);
    add(L"EDIT", L"1.5", TlOutlineWidth);
    add(L"BUTTON", L"导出视频…", TlExportVideo);
    add(L"BUTTON", L"导出律表…", TlExportSheet);
    add(L"STATIC", L"MMD 表情", TlMorphLabel, SS_RIGHT);
    add(L"COMBOBOX", L"", TlMorph, CBS_DROPDOWNLIST | WS_VSCROLL);
    auto slider = add(TRACKBAR_CLASSW, L"", TlMorphWeight, TBS_HORZ | TBS_NOTICKS | WS_TABSTOP);
    SendMessageW(slider, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    add(L"BUTTON", L"表情关键帧", TlMorphKey);
    add(L"BUTTON", L"光源关键帧", TlLightKey);
    add(L"BUTTON", L"洋葱皮", TlOnion, BS_AUTOCHECKBOX);
    add(L"STATIC", L"间隔", TlOnionLabel, SS_RIGHT);
    add(L"EDIT", L"3", TlOnionSpacing, ES_NUMBER);
    add(L"STATIC", L"导出尺寸", TlExportLabel, SS_RIGHT);
    add(L"EDIT", L"0", TlExportWidth, ES_NUMBER);
    add(L"EDIT", L"0", TlExportHeight, ES_NUMBER);
    add(L"BUTTON", L"2D 作画", TlMode2D, BS_AUTOCHECKBOX);
    add(L"STATIC", L"画风", TlPresetLabel, SS_RIGHT);
    {
      auto presets = add(L"COMBOBOX", L"", TlPreset, CBS_DROPDOWNLIST | WS_VSCROLL);
      for (size_t i = 0; i < rme::anime::stylePresetCount; ++i) {
        auto name = wide(rme::anime::stylePresetName(i));
        SendMessageW(presets, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(tr(name).c_str()));
      }
      std::wstring own = tr(L"自定义");
      SendMessageW(presets, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(own.c_str()));
      SendMessageW(presets, CB_SETCURSEL, 1, 0);
    }
    add(L"BUTTON", L"影色…", TlShadeColor);
    add(L"STATIC", L"", TlShadeSwatch, SS_NOPREFIX);
    add(L"STATIC", L"明暗交界", TlThresholdLabel, SS_RIGHT);
    add(L"EDIT", L"0.05", TlThreshold);
    add(L"STATIC", L"高光", TlHighlightLabel, SS_RIGHT);
    add(L"EDIT", L"0", TlHighlight);
    add(L"BUTTON", L"线色…", TlInkColor);
    add(L"STATIC", L"", TlInkSwatch, SS_NOPREFIX);
    add(L"STATIC", L"色トレス", TlTraceLabel, SS_RIGHT);
    add(L"EDIT", L"0.25", TlTrace);
    add(L"STATIC", L"远近粗细", TlTaperLabel, SS_RIGHT);
    add(L"EDIT", L"0.5", TlTaper);
    add(L"STATIC", L"内线", TlInnerLabel, SS_RIGHT);
    add(L"EDIT", L"1", TlInner);
    add(L"BUTTON", L"分层导出", TlLayers, BS_AUTOCHECKBOX);
    add(L"BUTTON", L"2D 叠在 3D 上", TlCelsOver, BS_AUTOCHECKBOX);
    add(L"STATIC", L"透过光", TlGlowLabel, SS_RIGHT);
    add(L"EDIT", L"0", TlGlow);
    add(L"STATIC", L"柔光", TlDiffusionLabel, SS_RIGHT);
    add(L"EDIT", L"0", TlDiffusion);
    add(L"STATIC", L"渐变", TlParaLabel, SS_RIGHT);
    add(L"EDIT", L"0", TlPara);
    add(L"BUTTON", L"渐变色…", TlParaColor);
    add(L"STATIC", L"", TlParaSwatch, SS_NOPREFIX);
    add(L"STATIC", L"角度", TlAngleLabel, SS_RIGHT);
    add(L"EDIT", L"0", TlAngle);
    add(L"BUTTON", L"应用风格", TlLookApply);
    add(L"BUTTON", L"撮影关键帧", TlPhotoKey);
    add(L"BUTTON", L"赛璐璐吃撮影", TlCelsPhoto, BS_AUTOCHECKBOX);
    add(L"BUTTON", L"演员轨道", TlActorTracks);
    add(L"BUTTON", L"色指定→所选物件", TlMaterialApply);
    add(L"BUTTON", L"清除物件色指定", TlMaterialClear);
    celCanvas = std::make_unique<CelCanvas>(suite, CelCanvasId, font, dpi, [this](Action a) {
      if (a.type == ActionType::AnimeDrawn && a.extra == "error") {
        std::cerr << "[gui-error] canvas: " << a.text << std::endl;
        feedback(a.text, true);
        return;
      }
      queue(std::move(a));
    });
    celCanvas->stepped = [this] { canvasStepped(); };
    timelineView = std::make_unique<TimelineView>(suite, TimelineCanvas, font, dpi, [this](Action a) {
      queue(std::move(a));
    });
    SendMessageW(suiteItem(TlToon), BM_SETCHECK, BST_CHECKED, 0);
    SendMessageW(suiteItem(TlOutline), BM_SETCHECK, BST_CHECKED, 0);
  }
  void layoutTimeline(bool docks, bool shown, int bt, int bw, int bh) {
    int x = dockTabsEnd + px(10), y = bt + px(2);
    auto put = [&](unsigned id, int w, int gap = 4, int dy = 0, int h = 26) {
      int width = fit(id, px(w));
      place(id, x, y + px(dy), width, px(h), shown);
      x += width + px(gap);
    };
    put(TlFirst, 30);
    put(TlPrevKey, 36);
    put(TlPlay, 72);
    put(TlNextKey, 36);
    put(TlLast, 30, 14);
    put(TlKey, 84);
    put(TlCameraKey, 90);
    put(TlDeleteKey, 86, 10);
    put(TlEase, 96, 10, 0, 240);
    put(TlAutoKey, 100, 10, 0, 26);
    put(TlFrame, 230, 4, 5, 20);
    x = px(8);
    y = bt + px(33);
    put(TlFpsLabel, 36, 4, 5, 20);
    put(TlFps, 40, 8);
    put(TlLengthLabel, 48, 4, 5, 20);
    put(TlLength, 56, 8);
    put(TlOnN, 120, 6, 0, 200);
    put(TlApply, 54, 18);
    put(TlToon, 86, 4);
    put(TlOutline, 58, 4);
    put(TlWidthLabel, 32, 4, 5, 20);
    put(TlOutlineWidth, 40, 18);
    put(TlExportVideo, 96);
    put(TlExportSheet, 96);
    x = px(8);
    y = bt + px(63);
    put(TlMorphLabel, 70, 6, 5, 20);
    put(TlMorph, 160, 8, 0, 300);
    put(TlMorphWeight, 140, 8);
    put(TlMorphKey, 92, 6);
    put(TlLightKey, 92, 16);
    put(TlOnion, 68, 2);
    put(TlOnionLabel, 30, 4, 5, 20);
    put(TlOnionSpacing, 34, 16);
    put(TlExportLabel, 60, 4, 5, 20);
    put(TlExportWidth, 48, 2);
    put(TlExportHeight, 48, 16);
    put(TlMode2D, 80);
    x = px(8);
    y = bt + px(93);
    put(TlPresetLabel, 30, 4, 5, 20);
    put(TlPreset, 86, 12, 0, 300);
    put(TlShadeColor, 56, 2);
    put(TlShadeSwatch, 58, 8, 5, 20);
    put(TlThresholdLabel, 56, 4, 5, 20);
    put(TlThreshold, 40, 8);
    put(TlHighlightLabel, 30, 4, 5, 20);
    put(TlHighlight, 36, 16);
    put(TlInkColor, 56, 2);
    put(TlInkSwatch, 58, 8, 5, 20);
    put(TlTraceLabel, 50, 4, 5, 20);
    put(TlTrace, 36, 8);
    put(TlTaperLabel, 56, 4, 5, 20);
    put(TlTaper, 36, 8);
    put(TlInnerLabel, 30, 4, 5, 20);
    put(TlInner, 36, 16);
    put(TlLayers, 80, 6);
    put(TlCelsOver, 110);
    x = px(8);
    y = bt + px(123);
    put(TlGlowLabel, 44, 4, 5, 20);
    put(TlGlow, 36, 8);
    put(TlDiffusionLabel, 30, 4, 5, 20);
    put(TlDiffusion, 36, 8);
    put(TlParaLabel, 30, 4, 5, 20);
    put(TlPara, 36, 6);
    put(TlParaColor, 66, 2);
    put(TlParaSwatch, 58, 8, 5, 20);
    put(TlAngleLabel, 30, 4, 5, 20);
    put(TlAngle, 40, 16);
    put(TlLookApply, 76, 6);
    put(TlPhotoKey, 90, 8);
    put(TlCelsPhoto, 104, 16);
    put(TlActorTracks, 72, 16);
    put(TlMaterialApply, 120, 6);
    put(TlMaterialClear, 110);
    place(TimelineCanvas, 0, bt + px(153), bw, std::max(0, bh - px(153)), shown);
  }
  void timelineLabels(double frame, bool running) {
    if (!timelineView)
      return;
    auto &t = timelineView->timeline();
    int f = std::clamp(int(std::floor(frame)), 0, std::max(0, t.frames - 1));
    auto label = tr(L"帧 ") + std::to_wstring(f + 1) + L" / " + std::to_wstring(t.frames) + L"   " +
                 std::to_wstring(f / t.fps) + tr(L" 秒 + ") + std::to_wstring(f % t.fps) + tr(L" 帧");
    set(suiteItem(TlFrame), label);
    if (running != timelinePlaying || text(suiteItem(TlPlay)).empty()) {
      timelinePlaying = running;
      set(suiteItem(TlPlay), running ? L"■ 停止" : L"▶ 播放");
    }
    // The ease box follows the key under the playhead on the chosen track.
    int track = t.find(timelineView->track());
    if (track >= 0)
      for (auto &k : t.tracks[size_t(track)].keys)
        if (k.frame == f)
          SendMessageW(suiteItem(TlEase), CB_SETCURSEL, WPARAM(k.ease), 0);
  }
  const anime::Key *keyUnderPlayhead() const {
    auto &t = timelineView->timeline();
    int track = t.find(timelineView->track());
    if (track < 0)
      return nullptr;
    for (auto &k : t.tracks[size_t(track)].keys)
      if (k.frame == timelineView->frame())
        return &k;
    return nullptr;
  }
  std::wstring saveAs(const wchar_t *suggested, const wchar_t *filter, const wchar_t *extension) {
    // Automated checks name the file (or a folder for the suggested name) in RME_TEST_SAVE_AS.
    if (auto answer = _wgetenv(L"RME_TEST_SAVE_AS"); answer && *answer) {
      std::error_code ignored;
      if (std::filesystem::is_directory(answer, ignored))
        return (std::filesystem::path(answer) / suggested).wstring();
      return answer;
    }
    wchar_t file[32768]{};
    auto folder = wide(content.root);
    std::replace(folder.begin(), folder.end(), L'/', L'\\');
    auto full = folder.empty() ? std::wstring(suggested) : folder + L"\\Anime\\" + suggested;
    if (!folder.empty()) {
      std::error_code ignored;
      std::filesystem::create_directories(std::filesystem::path(folder) / L"Anime", ignored);
    }
    if (full.size() < 32000)
      wcscpy_s(file, full.c_str());
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = suite ? suite : hwnd;
    dialog.lpstrFile = file;
    dialog.nMaxFile = 32768;
    dialog.lpstrFilter = filter;
    dialog.lpstrDefExt = extension;
    dialog.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetSaveFileNameW(&dialog) ? std::wstring(file) : std::wstring();
  }
  // Onion skin and export size from the dock; the paper size stays as the timeline has it.
  void queueOptions() {
    auto &t = timelineView->timeline();
    auto whole = [&](unsigned id, const wchar_t *what) {
      auto s = text(suiteItem(id));
      try {
        size_t used = 0;
        double v = std::stod(s, &used);
        if (used == s.size() && std::isfinite(v))
          return v;
      } catch (...) {
      }
      throw std::invalid_argument(utf8(std::wstring(what) + L"需要数字"));
    };
    Action a{ActionType::AnimeOptions};
    a.values = {SendMessageW(suiteItem(TlOnion), BM_GETCHECK, 0, 0) == BST_CHECKED ? 1.0 : 0.0,
                double(t.onion.before), double(t.onion.after), whole(TlOnionSpacing, L"洋葱皮间隔"),
                whole(TlExportWidth, L"导出宽度"), whole(TlExportHeight, L"导出高度"),
                double(t.paperWidth), double(t.paperHeight)};
    queue(std::move(a));
  }
  void morphSlider(bool released) {
    auto box = suiteItem(TlMorph);
    auto index = SendMessageW(box, CB_GETCURSEL, 0, 0);
    if (index < 0 || size_t(index) >= morphNames.size())
      return;
    double weight = double(SendMessageW(suiteItem(TlMorphWeight), TBM_GETPOS, 0, 0)) / 100;
    (void)released;
    queue({ActionType::AnimeMorph, weight, 0, morphNames[size_t(index)]});
  }
  bool timelineCommand(unsigned id, unsigned notification) {
    if (!timelineView)
      return true;
    auto &t = timelineView->timeline();
    int frame = timelineView->frame();
    auto seek = [&](int f) {
      f = std::clamp(f, 0, std::max(0, t.frames - 1));
      timelineView->cursor(f, timelinePlaying);
      timelineLabels(f, timelinePlaying);
      queue({ActionType::AnimeSeek, double(f)});
    };
    auto number = [&](unsigned control, const wchar_t *what) {
      auto s = text(suiteItem(control));
      try {
        size_t used = 0;
        double v = std::stod(s, &used);
        if (used == s.size() && std::isfinite(v))
          return v;
      } catch (...) {
      }
      throw std::invalid_argument(utf8(tr(std::wstring(what)) + tr(L"需要数字")));
    };
    switch (id) {
    case TlFirst: seek(0); return true;
    case TlLast: seek(t.frames - 1); return true;
    case TlPrevKey:
    case TlNextKey: {
      auto keys = t.keyFrames();
      if (id == TlPrevKey) {
        auto at = std::lower_bound(keys.begin(), keys.end(), frame);
        if (at != keys.begin())
          seek(*(at - 1));
      } else {
        auto at = std::upper_bound(keys.begin(), keys.end(), frame);
        if (at != keys.end())
          seek(*at);
      }
      return true;
    }
    case TlPlay: queue({ActionType::AnimePlay, -1}); return true;
    case TlKey: {
      // Selected scene objects first; otherwise the highlighted track.
      Action a{ActionType::AnimeKey, double(frame)};
      if (content.selection.empty()) {
        if (timelineView->track().empty())
          throw std::invalid_argument("请先在场景中选择要做动画的对象，或在时间轴上选中一条轨道");
        a.text = timelineView->track();
      }
      queue(std::move(a));
      return true;
    }
    case TlCameraKey: queue({ActionType::AnimeKey, double(frame), 0, "camera"}); return true;
    case TlLightKey: {
      auto index = SendMessageW(suiteItem(DockLights), LB_GETCURSEL, 0, 0);
      if (index < 0)
        index = SendMessageW(item(11, LightList), LB_GETCURSEL, 0, 0);
      if (index < 0)
        throw std::invalid_argument("请先在左侧光源列表选一盏灯");
      queue({ActionType::AnimeKey, double(frame), 0, "light:" + std::to_string(index)});
      return true;
    }
    case TlOnion: queueOptions(); return true;
    case TlMode2D:
      queue({ActionType::AnimeMode2D, SendMessageW(suiteItem(TlMode2D), BM_GETCHECK, 0, 0) == BST_CHECKED ? 1.0 : 0.0});
      return true;
    case TlDeleteKey:
      if (!keyUnderPlayhead())
        throw std::invalid_argument("播放头所在帧没有所选轨道的关键帧");
      queue({ActionType::AnimeDeleteKey, double(frame), 0, timelineView->track()});
      return true;
    case TlEase:
      if (notification == CBN_SELCHANGE) {
        if (!keyUnderPlayhead())
          throw std::invalid_argument("先把播放头移到所选轨道的一个关键帧上，再选补间缓动");
        auto e = SendMessageW(suiteItem(TlEase), CB_GETCURSEL, 0, 0);
        queue({ActionType::AnimeEase, double(frame), double(e), timelineView->track()});
      }
      return true;
    case TlAutoKey:
      queue({ActionType::AnimeAutoKey,
             SendMessageW(suiteItem(TlAutoKey), BM_GETCHECK, 0, 0) == BST_CHECKED ? 1.0 : 0.0});
      return true;
    case TlApply: {
      Action a{ActionType::AnimeSettings};
      a.values = {number(TlFps, L"帧率"), number(TlLength, L"总帧数"),
                  double(SendMessageW(suiteItem(TlOnN), CB_GETCURSEL, 0, 0) + 1)};
      queue(std::move(a));
      queueStyle();
      queueOptions();
      return true;
    }
    case TlOnN:
      if (notification == CBN_SELCHANGE)
        timelineCommand(TlApply, BN_CLICKED);
      return true;
    case TlToon:
    case TlOutline: queueStyle(); return true;
    case TlShadeColor:
    case TlInkColor:
    case TlParaColor: {
      auto &c = id == TlShadeColor ? lookShade : id == TlInkColor ? lookInk : lookPara;
      CHOOSECOLORW dialog{sizeof(dialog)};
      dialog.hwndOwner = suite ? suite : hwnd;
      dialog.rgbResult = RGB(int(c[0] * 255 + .5f), int(c[1] * 255 + .5f), int(c[2] * 255 + .5f));
      dialog.lpCustColors = customColors;
      dialog.Flags = CC_FULLOPEN | CC_RGBINIT;
      if (ChooseColorW(&dialog)) {
        c = {GetRValue(dialog.rgbResult) / 255.f, GetGValue(dialog.rgbResult) / 255.f,
             GetBValue(dialog.rgbResult) / 255.f};
        queueLook();
      }
      return true;
    }
    case TlLayers:
    case TlCelsOver:
    case TlCelsPhoto:
    case TlLookApply: queueLook(); return true;
    // 三渲二: give each actor of the scene a track, so the X-sheet can move and pose it.
    case TlActorTracks: queue(Action{ActionType::AnimeActorTracks}); return true;
    case TlPreset: {
      // 画风: one of the three ready-made looks, applied to the whole cut at once.
      if (notification != CBN_SELCHANGE)
        return true;
      auto i = SendMessageW(suiteItem(TlPreset), CB_GETCURSEL, 0, 0);
      if (i < 0 || size_t(i) >= rme::anime::stylePresetCount)
        return true; // 自定义 is what the row shows after a value is changed by hand
      queue(Action{ActionType::AnimeStylePreset, double(i)});
      return true;
    }
    case TlMaterialApply:
    case TlMaterialClear: {
      // 色指定表: the shadow and line colours on the toolbar become this object's own, instead
      // of the whole project's. Clearing puts it back on the project's.
      Action a{ActionType::AnimeMaterial};
      a.extra = id == TlMaterialApply ? "apply" : "clear";
      if (id == TlMaterialApply)
        a.values = {lookShade[0], lookShade[1], lookShade[2], lookNumber(TlThreshold, L"明暗交界"),
                    lookNumber(TlHighlight, L"高光"), lookInk[0], lookInk[1], lookInk[2]};
      queue(std::move(a));
      return true;
    }
    case TlPhotoKey: {
      Action a{ActionType::AnimeKey, double(frame), 0, "photo"};
      a.values = {number(TlGlow, L"透过光"), number(TlDiffusion, L"柔光"), number(TlPara, L"渐变")};
      queue(std::move(a));
      return true;
    }
    case TlMorphKey: {
      auto index = SendMessageW(suiteItem(TlMorph), CB_GETCURSEL, 0, 0);
      if (index < 0 || size_t(index) >= morphNames.size())
        throw std::invalid_argument("请先载入 MMD 模型并在下拉框选一个表情");
      double weight = double(SendMessageW(suiteItem(TlMorphWeight), TBM_GETPOS, 0, 0)) / 100;
      queue({ActionType::AnimeMorph, weight, 1, morphNames[size_t(index)]});
      return true;
    }
    case TlMorph:
      if (notification == CBN_SELCHANGE)
        morphSlider(true);
      return true;
    case TlExportVideo: {
      auto file = saveAs(L"animation.mp4", tr(L"MP4 视频\0*.mp4\0"), L"mp4");
      if (!file.empty())
        queue({ActionType::AnimeExportVideo, 0, 0, utf8(file)});
      return true;
    }
    case TlExportSheet: {
      auto file = saveAs(L"timesheet.csv", tr(L"律表 CSV\0*.csv\0"), L"csv");
      if (!file.empty())
        queue({ActionType::AnimeExportSheet, 0, 0, utf8(file)});
      return true;
    }
    }
    return true;
  }
  double lookNumber(unsigned id, const wchar_t *what) {
    auto s = text(suiteItem(id));
    try {
      size_t used = 0;
      double v = std::stod(s, &used);
      if (used == s.size() && std::isfinite(v))
        return v;
    } catch (...) {
    }
    throw std::invalid_argument(utf8(tr(std::wstring(what)) + tr(L"需要数字")));
  }
  // 色指定, lines, 撮影 and the layer options in one edit.
  void queueLook() {
    auto check = [&](unsigned id) { return SendMessageW(suiteItem(id), BM_GETCHECK, 0, 0) == BST_CHECKED ? 1.0 : 0.0; };
    Action a{ActionType::AnimeLook};
    a.values = {lookShade[0], lookShade[1], lookShade[2], lookNumber(TlThreshold, L"明暗交界"),
                lookNumber(TlHighlight, L"高光"), lookInk[0], lookInk[1], lookInk[2], lookNumber(TlTrace, L"色トレス"),
                lookNumber(TlTaper, L"远近粗细"), lookNumber(TlInner, L"内线"), lookNumber(TlGlow, L"透过光"),
                lookNumber(TlDiffusion, L"柔光"), lookNumber(TlPara, L"渐变"), lookPara[0], lookPara[1], lookPara[2],
                lookNumber(TlAngle, L"角度"), check(TlLayers), check(TlCelsOver), check(TlCelsPhoto)};
    queue(std::move(a));
  }
  void queueStyle() {
    Action a{ActionType::AnimeStyle};
    double width = 1.5;
    try {
      width = std::stod(text(suiteItem(TlOutlineWidth)));
    } catch (...) {
      throw std::invalid_argument("描边粗细需要 0–8 的数字");
    }
    a.values = {SendMessageW(suiteItem(TlToon), BM_GETCHECK, 0, 0) == BST_CHECKED ? 1.0 : 0.0,
                SendMessageW(suiteItem(TlOutline), BM_GETCHECK, 0, 0) == BST_CHECKED ? 1.0 : 0.0, width};
    queue(std::move(a));
  }
  void createSuiteControls() {
    auto add = [&](const wchar_t *cls, const wchar_t *label, unsigned id,
                   DWORD style = 0) {
      return control(suite, cls, label, id, 0, 0, 10, 10, style);
    };
    add(L"BUTTON", L"打开", OpenProject);
    add(L"BUTTON", L"保存", SaveProject);
    add(L"BUTTON", L"↶ 撤销", UndoEdit);
    add(L"BUTTON", L"↷ 重做", RedoEdit);
    updateHistory();
    add(L"BUTTON", L"▶ 游玩 (F4)", TogglePlay);
    add(L"BUTTON", L"暂停世界", Pause);
    add(L"BUTTON", L"重置相机", CameraReset);
    add(L"BUTTON", L"预览 (F7)", Preview);
    add(L"BUTTON", L"C# 脚本", MenuScript);
    add(L"BUTTON", L"收起面板 (F8)", ToggleDocks);
    headings.push_back(add(L"STATIC", L"FPS —", FpsText, SS_ENDELLIPSIS));
    add(L"STATIC", L"", DeviceText, SS_RIGHT | SS_ENDELLIPSIS);
    add(L"STATIC", L"就绪", StatusText, SS_ENDELLIPSIS | SS_NOPREFIX);
    headings.push_back(
        add(L"STATIC", L"场景对象", HierarchyTitle, SS_ENDELLIPSIS));
    headings.push_back(add(L"STATIC", L"光源", LightTitle));
    add(L"BUTTON", L"＋ 添加", AddObject);
    const DWORD list = WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT;
    add(L"LISTBOX", L"", HierarchyList, list | LBS_EXTENDEDSEL);
    add(L"LISTBOX", L"", DockLights, list);
    add(L"BUTTON", L"资产", DockAssets, BS_OWNERDRAW);
    add(L"BUTTON", L"输出", DockOutput, BS_OWNERDRAW);
    if (anime)
      createTimelineControls(add);
    add(L"BUTTON", L"导入…", DockImport);
    add(L"BUTTON", L"放入场景", LoadAsset);
    add(L"BUTTON", L"设为人物", UseAsCharacter);
    add(L"BUTTON", L"移除", DockDelete);
    auto filter = add(L"EDIT", L"", DockFilter, ES_AUTOHSCROLL);
    SendMessageW(filter, EM_SETCUEBANNER, TRUE,
                 reinterpret_cast<LPARAM>(L"筛选资产"));
    auto assets = add(L"LISTBOX", L"", DockAssetList,
                      WS_HSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT |
                          LBS_MULTICOLUMN);
    SendMessageW(assets, LB_SETCOLUMNWIDTH, px(220), 0);
    for (auto box : {assets, item(3, AssetList)})
      SetWindowSubclass(box, assetDragProc, 7,
                        reinterpret_cast<DWORD_PTR>(this));
    add(L"STATIC", L"", DockPreview, SS_OWNERDRAW);
    add(L"STATIC", L"", DockPreviewText, SS_CENTER | SS_ENDELLIPSIS);
    auto log = add(L"EDIT", L"", DockLog,
                   ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL);
    SendMessageW(log, EM_SETLIMITTEXT, 1 << 20, 0);
    // The toolbar, menu and status bar replace these in the workspace.
    for (unsigned id : {ProjectFile, OpenProject, SaveProject, SaveProjectAs,
                        RegisterProject})
      ShowWindow(GetDlgItem(hwnd, int(id)), SW_HIDE);
    ShowWindow(summary, SW_HIDE);
    ShowWindow(feedbackLabel, SW_HIDE);
    applyFonts();
    populateDock();
    populateDockLights();
  }
  void populateDock() {
    auto list = suiteItem(HierarchyList);
    if (!list)
      return;
    syncingDock = true;
    auto top = SendMessageW(list, LB_GETTOPINDEX, 0, 0);
    SendMessageW(list, WM_SETREDRAW, FALSE, 0);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < content.objects.size(); ++i) {
      auto &o = content.objects[i];
      auto label = wide(" " + o.name + "   [" + o.kind + " #" +
                        std::to_string(o.id) + "]");
      SendMessageW(list, LB_ADDSTRING, 0,
                   reinterpret_cast<LPARAM>(label.c_str()));
      if (std::find(content.selection.begin(), content.selection.end(), o.id) !=
          content.selection.end())
        SendMessageW(list, LB_SETSEL, TRUE, LPARAM(i));
    }
    SendMessageW(list, LB_SETTOPINDEX, WPARAM(top), 0);
    SendMessageW(list, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(list, nullptr, TRUE);
    auto caption = tr(L"场景对象  ") + std::to_wstring(content.objects.size());
    if (!content.selection.empty())
      caption += tr(L" · 已选 ") + std::to_wstring(content.selection.size());
    set(suiteItem(HierarchyTitle), caption);
    populateDockAssets();
    showThumbnail();
    syncingDock = false;
  }
  void populateDockAssets() {
    auto list = suiteItem(DockAssetList);
    if (!list)
      return;
    auto lower = [](std::wstring s) {
      if (!s.empty())
        CharLowerBuffW(s.data(), DWORD(s.size()));
      return s;
    };
    auto filter = lower(text(suiteItem(DockFilter)));
    auto current = SendMessageW(item(3, AssetList), LB_GETCURSEL, 0, 0);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    // Columns fit the longest name.
    auto dc = GetDC(list);
    auto oldFont = SelectObject(dc, font);
    int column = px(160);
    for (auto &a : content.assets) {
      auto label = wide(" [" + a.kind + "] " + a.name);
      SIZE size{};
      GetTextExtentPoint32W(dc, label.c_str(), int(label.size()), &size);
      column = std::max(column, int(size.cx) + px(16));
    }
    SelectObject(dc, oldFont);
    ReleaseDC(list, dc);
    SendMessageW(list, LB_SETCOLUMNWIDTH, WPARAM(std::min(column, px(480))), 0);
    for (size_t i = 0; i < content.assets.size(); ++i) {
      auto &a = content.assets[i];
      auto label = wide(" [" + a.kind + "] " + a.name);
      if (!filter.empty() && lower(label).find(filter) == std::wstring::npos)
        continue;
      auto index = SendMessageW(list, LB_ADDSTRING, 0,
                                reinterpret_cast<LPARAM>(label.c_str()));
      SendMessageW(list, LB_SETITEMDATA, WPARAM(index), LPARAM(i));
      if (LRESULT(i) == current)
        SendMessageW(list, LB_SETCURSEL, WPARAM(index), 0);
    }
  }
  void populateDockLights() {
    auto list = suiteItem(DockLights);
    if (!list)
      return;
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < lightState.lights.size(); ++i) {
      auto &l = lightState.lights[i];
      auto label = L" " + std::to_wstring(i + 1) + L" · " + tr(l.directional ? L"方向光" : L"点光") +
                   (l.enabled ? std::wstring() : tr(L"（关闭）"));
      SendMessageW(list, LB_ADDSTRING, 0,
                   reinterpret_cast<LPARAM>(label.c_str()));
    }
    auto current = SendMessageW(item(11, LightList), LB_GETCURSEL, 0, 0);
    SendMessageW(list, LB_SETCURSEL, WPARAM(current), 0);
  }
  // Next step of the joint undo order: a project edit or a stroke on the drawing desk.
  bool nextStep(bool redo, std::string &label) {
    auto &order = redo ? redoOrder : undoOrder;
    while (!order.empty()) {
      if (order.back() == 'C') {
        auto name = celCanvas ? celCanvas->stepLabel(redo) : std::wstring();
        if (!name.empty()) {
          label = utf8(name);
          return true;
        }
        order.pop_back(); // the stroke left the desk's history (trimmed)
        continue;
      }
      // A project step: its label may lag while the engine applies the previous step; the
      // step leaves the order only when the engine reports that history empty.
      label = redo ? redoLabel : undoLabel;
      if (label.empty())
        label = "…";
      return true;
    }
    return false;
  }
  void stepHistory(bool redo) {
    std::string ignored;
    if (!nextStep(redo, ignored)) {
      MessageBeep(MB_OK);
      return;
    }
    auto &from = redo ? redoOrder : undoOrder;
    auto &to = redo ? undoOrder : redoOrder;
    char kind = from.back();
    from.pop_back();
    to.push_back(kind);
    if (kind == 'C')
      celCanvas->undo(redo);
    else
      queue({redo ? ActionType::Redo : ActionType::Undo});
    updateHistory();
  }
  void canvasStepped() {
    undoOrder.push_back('C');
    redoOrder.clear();
    updateHistory();
  }
  void projectHistory(uint64_t serial) {
    if (!celCanvas) {
      projectSerial = serial;
      return;
    }
    for (; projectSerial < serial; ++projectSerial) {
      undoOrder.push_back('P');
      redoOrder.clear();
      celCanvas->dropRedo();
    }
    auto drop = [](std::vector<char> &order) { order.erase(std::remove(order.begin(), order.end(), 'P'), order.end()); };
    if (undoLabel.empty())
      drop(undoOrder);
    if (redoLabel.empty())
      drop(redoOrder);
  }
  void updateHistory() {
    std::string undoName = undoLabel, redoName = redoLabel;
    if (celCanvas) {
      undoName.clear();
      redoName.clear();
      nextStep(false, undoName);
      nextStep(true, redoName);
    }
    bool undo = !playing && !undoName.empty(),
         redo = !playing && !redoName.empty();
    EnableWindow(suiteItem(UndoEdit), undo);
    EnableWindow(suiteItem(RedoEdit), redo);
    if (!suite)
      return;
    auto entry = [&](unsigned id, bool enabled, const wchar_t *name,
                     const std::string &label, const wchar_t *key) {
      auto s = name + (label.empty() ? L"" : L"：" + wide(label)) + key;
      ModifyMenuW(GetMenu(suite), id,
                  MF_BYCOMMAND | MF_STRING | (enabled ? MF_ENABLED : MF_GRAYED),
                  id, s.c_str());
    };
    entry(UndoEdit, undo, L"撤销", undoName, L"\tCtrl+Z");
    entry(RedoEdit, redo, L"重做", redoName, L"\tCtrl+Y");
  }
  void pickAsset(const std::string &source) {
    for (size_t i = 0; i < content.assets.size(); ++i)
      if (content.assets[i].source == source) {
        SendMessageW(item(3, AssetList), LB_SETCURSEL, i, 0);
        populateDockAssets();
        return;
      }
  }
  // Clicking an object anywhere also shows which asset it came from.
  void followSelection() {
    if (content.selection == observedSelection)
      return;
    observedSelection = content.selection;
    if (!content.selection.empty())
      for (auto &o : content.objects)
        if (o.id == content.selection.back())
          pickAsset(o.source);
  }
  // The dock selects in the assets page, so both views act on one asset.
  bool chooseDockAsset() {
    auto list = suiteItem(DockAssetList);
    auto index = SendMessageW(list, LB_GETCURSEL, 0, 0);
    if (index < 0) {
      feedback("请先选择资产", true);
      return false;
    }
    auto asset = SendMessageW(list, LB_GETITEMDATA, WPARAM(index), 0);
    SendMessageW(item(3, AssetList), LB_SETCURSEL, WPARAM(asset), 0);
    return true;
  }
  // No clip numbers: the engine picks them from the new model.
  void replaceCharacter(const std::string &path) {
    if (playing) {
      feedback("请先停止游玩，再替换人物", true);
      return;
    }
    Action a{ActionType::ConfigureGameplay};
    a.text = path;
    a.extra = utf8(text(item(0, GameplayAssembly)));
    queue(std::move(a));
  }
  // Thumbnail of the chosen picture: top-down BGRA, at most 512 pixels a side.
  std::vector<uint32_t> thumbnail;
  int thumbnailWidth = 0, thumbnailHeight = 0;
  std::string thumbnailSource;
  void showThumbnail() {
    std::string source;
    auto index = SendMessageW(item(3, AssetList), LB_GETCURSEL, 0, 0);
    if (index >= 0 && size_t(index) < content.assets.size() &&
        content.assets[size_t(index)].kind == "texture")
      source = content.assets[size_t(index)].source;
    if (source == thumbnailSource)
      return;
    thumbnailSource = source;
    thumbnail.clear();
    if (!source.empty())
      try {
        auto image = editor::loadTexture(source);
        double scale =
            std::min(1., 512. / std::max(1, std::max(image.width, image.height)));
        thumbnailWidth = std::max(1, int(image.width * scale));
        thumbnailHeight = std::max(1, int(image.height * scale));
        thumbnail.resize(size_t(thumbnailWidth) * thumbnailHeight);
        for (int y = 0; y < thumbnailHeight; ++y)
          for (int x = 0; x < thumbnailWidth; ++x) {
            // Box filter over the covered source pixels, on a checkerboard.
            int x0 = int(int64_t(x) * image.width / thumbnailWidth),
                x1 = std::max(x0 + 1, int(int64_t(x + 1) * image.width / thumbnailWidth)),
                y0 = int(int64_t(y) * image.height / thumbnailHeight),
                y1 = std::max(y0 + 1, int(int64_t(y + 1) * image.height / thumbnailHeight));
            unsigned back = ((x / 8 + y / 8) & 1) ? 205 : 240;
            uint64_t sum[3]{}, count = 0;
            for (int sy = y0; sy < y1; ++sy)
              for (int sx = x0; sx < x1; ++sx, ++count) {
                auto c = image.rgba.data() + (size_t(sy) * image.width + sx) * 4;
                for (int k = 0; k < 3; ++k)
                  sum[k] += (c[k] * c[3] + back * (255 - c[3])) / 255;
              }
            thumbnail[size_t(y) * thumbnailWidth + x] =
                uint32_t(sum[0] / count) << 16 | uint32_t(sum[1] / count) << 8 |
                uint32_t(sum[2] / count);
          }
        set(suiteItem(DockPreviewText), std::to_wstring(image.width) + L" × " +
                                            std::to_wstring(image.height));
      } catch (const std::exception &e) {
        thumbnail.clear();
        feedback(std::string("无法预览图片：") + e.what(), true);
      }
    layoutSuite();
  }
  void drawThumbnail(const DRAWITEMSTRUCT &d) {
    auto r = d.rcItem;
    FillRect(d.hDC, &r, pageBrush);
    if (thumbnail.empty())
      return;
    double scale = std::min(double(r.right) / thumbnailWidth,
                            double(r.bottom) / thumbnailHeight);
    int w = std::max(1, int(thumbnailWidth * scale)),
        h = std::max(1, int(thumbnailHeight * scale));
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), thumbnailWidth,
                      -thumbnailHeight, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    SetStretchBltMode(d.hDC, HALFTONE);
    SetBrushOrgEx(d.hDC, 0, 0, nullptr);
    StretchDIBits(d.hDC, (r.right - w) / 2, (r.bottom - h) / 2, w, h, 0, 0,
                  thumbnailWidth, thumbnailHeight, thumbnail.data(), &info,
                  DIB_RGB_COLORS, SRCCOPY);
  }
  // Dragging an asset out of either list into the viewport.
  std::string dragSource;
  HWND dragList = nullptr;
  int dragItem = -1;
  POINT dragStart{};
  bool dragActive = false;
  void beginDragCandidate(HWND list, LPARAM l) {
    dragSource.clear();
    auto hit = SendMessageW(list, LB_ITEMFROMPOINT, 0, l);
    if (HIWORD(hit) || playing)
      return;
    auto index = LRESULT(LOWORD(hit));
    if (index >= SendMessageW(list, LB_GETCOUNT, 0, 0))
      return;
    dragItem = int(index);
    if (list == suiteItem(DockAssetList))
      index = SendMessageW(list, LB_GETITEMDATA, WPARAM(index), 0);
    if (index < 0 || size_t(index) >= content.assets.size())
      return;
    dragSource = content.assets[size_t(index)].source;
    dragList = list;
    dragStart = {short(LOWORD(l)), short(HIWORD(l))};
  }
  void cancelDrag() {
    if (dragSource.empty())
      return;
    bool active = dragActive;
    auto list = dragList;
    dragSource.clear();
    dragActive = false;
    if (active) {
      if (GetCapture() == list)
        ReleaseCapture();
      hint("已取消拖放");
    }
  }
  void dragAsset(POINT at, bool drop) {
    ClientToScreen(dragList, &at);
    ScreenToClient(owner, &at);
    RECT r{};
    GetClientRect(owner, &r);
    bool inside = PtInRect(&r, at) != FALSE;
    Action a{drop ? ActionType::DropAsset : ActionType::DragAsset, -1, -1,
             dragSource};
    if (inside) {
      a.value = (at.x + .5) / std::max(1L, r.right);
      a.second = (at.y + .5) / std::max(1L, r.bottom);
    }
    if (!drop) {
      SetCursor(LoadCursor(nullptr, inside ? IDC_HAND : IDC_NO));
      if (!inside)
        hint("拖到视口中松开；Esc 取消");
    }
    if (drop && !inside) {
      hint("已取消拖放");
      return;
    }
    if (!inside)
      return;
    if (!actions.empty() && actions.back().type == ActionType::DragAsset)
      actions.back() = std::move(a);
    else
      queue(std::move(a));
  }
  static LRESULT CALLBACK assetDragProc(HWND h, UINT m, WPARAM w, LPARAM l,
                                        UINT_PTR id, DWORD_PTR data) {
    auto p = reinterpret_cast<Impl *>(data);
    POINT at{short(LOWORD(l)), short(HIWORD(l))};
    try {
      if (m == WM_NCDESTROY)
        RemoveWindowSubclass(h, assetDragProc, id);
      else if (m == WM_LBUTTONDOWN) {
        p->beginDragCandidate(h, l);
      } else if (m == WM_MOUSEMOVE && h == p->dragList &&
                 !p->dragSource.empty()) {
        if (!(w & MK_LBUTTON)) {
          p->cancelDrag();
        } else if (p->dragActive) {
          p->dragAsset(at, false);
          return 0;
        } else if (std::abs(at.x - p->dragStart.x) > p->px(6) ||
                   std::abs(at.y - p->dragStart.y) > p->px(6)) {
          // Finish the list's own click tracking, then keep the mouse.
          auto source = p->dragSource;
          DefSubclassProc(h, WM_LBUTTONUP, 0,
                          MAKELPARAM(p->dragStart.x, p->dragStart.y));
          SendMessageW(h, LB_SETCURSEL, WPARAM(p->dragItem), 0);
          p->dragSource = source;
          SetCapture(h);
          p->dragActive = true;
          p->dragAsset(at, false);
          return 0;
        }
      } else if (m == WM_LBUTTONUP && h == p->dragList && p->dragActive) {
        p->dragAsset(at, true);
        p->dragSource.clear();
        p->dragActive = false;
        ReleaseCapture();
        return 0;
      } else if (m == WM_LBUTTONUP) {
        p->dragSource.clear();
      } else if ((m == WM_CAPTURECHANGED || m == WM_RBUTTONDOWN) &&
                 p->dragActive) {
        p->cancelDrag();
        return 0;
      }
    } catch (...) {
      p->error = std::current_exception();
    }
    return DefSubclassProc(h, m, w, l);
  }
  void hint(const std::string &message) {
    feedbackError = false;
    set(suiteItem(StatusText), wide(message));
  }
  // ---- 2D menu designer ----
  avg::MenuDesign menuDraft;
  bool menuLoading = false;
  avg::MenuScreen &menuScreen() {
    return SendMessageW(item(0, MenuScreenPick), CB_GETCURSEL, 0, 0) == 1 ? menuDraft.pause : menuDraft.title;
  }
  bool editingTitle() { return SendMessageW(item(0, MenuScreenPick), CB_GETCURSEL, 0, 0) != 1; }
  void menuToFields() {
    menuLoading = true;
    auto &s = menuScreen();
    SendMessageW(item(0, MenuTitleOn), BM_SETCHECK, menuDraft.title.enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(item(0, MenuPauseOn), BM_SETCHECK, menuDraft.pause.enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    set(item(0, MenuTitleText), wide(s.title));
    set(item(0, MenuSubtitle), wide(s.subtitle));
    set(item(0, MenuBackground), wide(s.background));
    set(item(0, MenuDim), decimal(s.dim));
    SendMessageW(item(0, MenuLeft), BM_SETCHECK, s.left ? BST_CHECKED : BST_UNCHECKED, 0);
    auto actionBox = item(0, MenuButtonAction);
    SendMessageW(actionBox, CB_RESETCONTENT, 0, 0);
    for (auto &[key, name] : avg::menuActions(editingTitle()))
      SendMessageW(actionBox, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wide(name).c_str()));
    auto list = item(0, MenuButtons);
    auto current = SendMessageW(list, LB_GETCURSEL, 0, 0);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (auto &b : s.buttons) {
      std::string name;
      for (auto &[key, label] : avg::menuActions(editingTitle()))
        if (key == b.action)
          name = label;
      SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wide(b.label + "    → " + name).c_str()));
    }
    if (!s.buttons.empty())
      SendMessageW(list, LB_SETCURSEL, std::clamp<LRESULT>(current, 0, LRESULT(s.buttons.size()) - 1), 0);
    buttonToFields();
    menuLoading = false;
  }
  void buttonToFields() {
    auto &s = menuScreen();
    auto i = SendMessageW(item(0, MenuButtons), LB_GETCURSEL, 0, 0);
    bool loading = menuLoading;
    menuLoading = true;
    if (i >= 0 && size_t(i) < s.buttons.size()) {
      set(item(0, MenuButtonText), wide(s.buttons[size_t(i)].label));
      auto &kinds = avg::menuActions(editingTitle());
      for (size_t k = 0; k < kinds.size(); ++k)
        if (kinds[k].first == s.buttons[size_t(i)].action)
          SendMessageW(item(0, MenuButtonAction), CB_SETCURSEL, k, 0);
    } else
      set(item(0, MenuButtonText), L"");
    menuLoading = loading;
  }
  // Fields into the draft; numbers are checked here, so a draft is always valid.
  void fieldsToMenu() {
    auto &s = menuScreen();
    menuDraft.title.enabled = SendMessageW(item(0, MenuTitleOn), BM_GETCHECK, 0, 0) == BST_CHECKED;
    menuDraft.pause.enabled = SendMessageW(item(0, MenuPauseOn), BM_GETCHECK, 0, 0) == BST_CHECKED;
    s.title = utf8(text(item(0, MenuTitleText)));
    s.subtitle = utf8(text(item(0, MenuSubtitle)));
    s.background = utf8(text(item(0, MenuBackground)));
    try {
      s.dim = float(std::clamp(number(item(0, MenuDim)), 0., 1.));
    } catch (const std::exception &) {
    }
    s.left = SendMessageW(item(0, MenuLeft), BM_GETCHECK, 0, 0) == BST_CHECKED;
    auto i = SendMessageW(item(0, MenuButtons), LB_GETCURSEL, 0, 0);
    auto k = SendMessageW(item(0, MenuButtonAction), CB_GETCURSEL, 0, 0);
    if (i >= 0 && size_t(i) < s.buttons.size()) {
      auto label = utf8(text(item(0, MenuButtonText)));
      if (!label.empty())
        s.buttons[size_t(i)].label = label;
      auto &kinds = avg::menuActions(editingTitle());
      if (k >= 0 && size_t(k) < kinds.size())
        s.buttons[size_t(i)].action = kinds[size_t(k)].first;
    }
  }
  void previewMenu() {
    bool on = SendMessageW(item(0, MenuPreviewOn), BM_GETCHECK, 0, 0) == BST_CHECKED;
    Action a{ActionType::MenuPreview, on ? double(editingTitle() ? 0 : 1) : -1};
    a.text = menuDraft.save("");
    if (!actions.empty() && actions.back().type == ActionType::MenuPreview)
      actions.back() = std::move(a);
    else
      queue(std::move(a));
  }
  bool menuCommand(unsigned id, unsigned notification) {
    if (id < MenuTitleOn || id > MenuDefaults)
      return false;
    if (menuLoading)
      return true;
    bool edited = notification == EN_CHANGE || notification == BN_CLICKED || notification == CBN_SELCHANGE;
    if (id == MenuScreenPick && notification == CBN_SELCHANGE) {
      // The draft already holds the other screen's edits.
      menuToFields();
      previewMenu();
      return true;
    }
    if (id == MenuButtons && notification == LBN_SELCHANGE) {
      buttonToFields();
      return true;
    }
    if (notification != BN_CLICKED && !(notification == EN_CHANGE && id != MenuDim) &&
        !(id == MenuDim && notification == EN_KILLFOCUS) &&
        !(id == MenuButtonAction && notification == CBN_SELCHANGE))
      return true;
    auto &s = menuScreen();
    auto i = SendMessageW(item(0, MenuButtons), LB_GETCURSEL, 0, 0);
    if (id == BrowseMenuBackground) {
      browse(0, MenuBackground);
      return true;
    }
    if (id == MenuDefaults)
      menuDraft = avg::MenuDesign::defaults();
    else
      fieldsToMenu();
    if (id == MenuAddButton && s.buttons.size() < 12) {
      auto &first = avg::menuActions(editingTitle()).front();
      s.buttons.push_back({first.second, first.first});
      i = LRESULT(s.buttons.size() - 1);
    } else if (id == MenuRemoveButton && i >= 0 && size_t(i) < s.buttons.size())
      s.buttons.erase(s.buttons.begin() + i), i = std::min<LRESULT>(i, LRESULT(s.buttons.size()) - 1);
    else if ((id == MenuButtonUp && i > 0) || (id == MenuButtonDown && i >= 0 && size_t(i) + 1 < s.buttons.size())) {
      auto j = id == MenuButtonUp ? i - 1 : i + 1;
      std::swap(s.buttons[size_t(i)], s.buttons[size_t(j)]);
      i = j;
    }
    if (id == MenuButtonText || id == MenuTitleText || id == MenuSubtitle) {
      // Typing keeps the caret: only the list text changes.
      if (id == MenuButtonText && i >= 0 && size_t(i) < s.buttons.size()) {
        menuLoading = true;
        menuToFields();
        SendMessageW(item(0, MenuButtons), LB_SETCURSEL, i, 0);
        menuLoading = false;
      }
    } else if (edited) {
      menuToFields();
      if (i >= 0)
        SendMessageW(item(0, MenuButtons), LB_SETCURSEL, i, 0), buttonToFields();
    }
    if (id == MenuApply) {
      queue({ActionType::ConfigureMenu, 1, 0, menuDraft.save("")});
      return true;
    }
    previewMenu();
    return true;
  }
  void announceAsset() {
    showThumbnail();
    auto index = SendMessageW(item(3, AssetList), LB_GETCURSEL, 0, 0);
    if (index < 0 || size_t(index) >= content.assets.size())
      return;
    auto &a = content.assets[size_t(index)];
    feedbackError = false;
    set(suiteItem(StatusText),
        tr(L"已选素材：") + wide(a.name) +
            tr(a.kind == "texture" ? L"（拖到模型上贴图，拖到空地放图片板）" : L"（拖进视口放置，或双击）"));
  }
  bool suiteCommand(unsigned id, unsigned notification, HWND source) {
    if (anime && !source &&
        (id == TlAutoKey || id == TlOnion || id == TlToon || id == TlOutline || id == TlMode2D || id == TlLayers ||
         id == TlCelsOver || id == TlCelsPhoto)) {
      auto box = suiteItem(id);
      SendMessageW(box, BM_SETCHECK, SendMessageW(box, BM_GETCHECK, 0, 0) == BST_CHECKED ? BST_UNCHECKED : BST_CHECKED, 0);
    }
    if (anime && ((id >= TlFirst && id <= TlMode2D && id != CelCanvasId) || (id >= TlShadeColor && id <= TlParaSwatch) ||
                  id == TlMaterialApply || id == TlMaterialClear || id == TlPreset || id == TlCelsPhoto ||
                  id == TlActorTracks))
      return timelineCommand(id, notification);
    switch (id) {
    case HierarchyList:
      if (notification == LBN_SELCHANGE && !syncingDock) {
        auto count = SendMessageW(source, LB_GETSELCOUNT, 0, 0);
        std::vector<int> picked(size_t(std::max<LRESULT>(0, count)), 0);
        SendMessageW(source, LB_GETSELITEMS, picked.size(),
                     reinterpret_cast<LPARAM>(picked.data()));
        Action a{ActionType::SelectObjects};
        for (auto i : picked)
          if (i >= 0 && size_t(i) < content.objects.size())
            a.values.push_back(double(content.objects[size_t(i)].id));
        queue(std::move(a));
        select(9);
      }
      return true;
    case DockLights:
      if (notification == LBN_SELCHANGE) {
        auto index = SendMessageW(source, LB_GETCURSEL, 0, 0);
        SendMessageW(item(11, LightList), LB_SETCURSEL, WPARAM(index), 0);
        populateLight();
        select(11);
      }
      return true;
    case DockAssetList:
      if (notification == LBN_DBLCLK && chooseDockAsset())
        command(LoadAsset, BN_CLICKED);
      if (notification == LBN_SELCHANGE && chooseDockAsset())
        announceAsset();
      return true;
    case DockFilter:
      if (notification == EN_CHANGE)
        populateDockAssets();
      return true;
    case DockAssets:
    case DockOutput:
    case DockTimeline:
      showOutput = id == DockOutput;
      showTimeline = id == DockTimeline;
      for (unsigned tab : {DockAssets, DockOutput, DockTimeline})
        InvalidateRect(suiteItem(tab), nullptr, TRUE);
      layoutSuite();
      return true;
    case DockImport:
      set(item(3, ImportPath), L"");
      browse(3, ImportPath);
      if (!text(item(3, ImportPath)).empty())
        command(ImportAsset, BN_CLICKED);
      return true;
    case DockDelete:
      if (chooseDockAsset())
        command(DeleteAsset, BN_CLICKED);
      return true;
    case ToggleDocks:
      toggleDocks();
      return true;
    case UseAsCharacter:
      if (chooseDockAsset())
        command(UseAsCharacter, BN_CLICKED);
      return true;
    case AddObject: {
      auto menu = primitiveMenu();
      RECT r{};
      GetWindowRect(suiteItem(AddObject), &r);
      TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN, r.left, r.bottom, 0,
                     suite, nullptr);
      DestroyMenu(menu);
      return true;
    }
    }
    return id == LoadAsset && source && !chooseDockAsset();
  }
  void toggleDocks() {
    if (hwnd && IsWindowVisible(hwnd))
      ShowWindow(hwnd, SW_HIDE);
    else
      show();
    layoutSuite();
    set(suiteItem(ToggleDocks), hwnd && IsWindowVisible(hwnd)
                                    ? L"收起面板 (F8)"
                                    : L"展开面板 (F8)");
  }
  void paintSuite() {
    PAINTSTRUCT paint{};
    auto dc = BeginPaint(suite, &paint);
    auto a = areas();
    auto line = CreateSolidBrush(lineColor);
    RECT r{0, a.toolbar.bottom - 1, a.toolbar.right, a.toolbar.bottom};
    FillRect(dc, &r, line);
    r = {0, a.status.top, a.status.right, a.status.top + 1};
    FillRect(dc, &r, line);
    DeleteObject(line);
    EndPaint(suite, &paint);
  }
  void logOutput(const std::wstring &message) {
    SYSTEMTIME t{};
    GetLocalTime(&t);
    wchar_t stamp[16];
    swprintf_s(stamp, L"%02d:%02d:%02d  ", t.wHour, t.wMinute, t.wSecond);
    outputText += stamp;
    for (auto c : message) {
      if (c == L'\r')
        continue;
      if (c == L'\n')
        outputText += L'\r';
      outputText += c;
    }
    outputText += L"\r\n";
    if (outputText.size() > 65536) {
      auto end = outputText.find(L'\n', outputText.size() - 49152);
      outputText.erase(0, end + 1);
    }
    if (auto log = suiteItem(DockLog)) {
      set(log, outputText);
      SendMessageW(log, EM_SETSEL, outputText.size(),
                   LPARAM(outputText.size()));
      SendMessageW(log, EM_SCROLLCARET, 0, 0);
    }
  }
  void integrate() {
    if (!integrated || hidden || suite || !hwnd)
      return;
    WNDCLASSW wc{};
    wc.lpfnWndProc = suiteProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(101));
    wc.lpszClassName = L"RME_EditorSuite";
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
      throw std::runtime_error("cannot register editor suite");
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST),
                    &monitor);
    auto area = monitor.rcWork;
    int width = std::min(px(1740), int(area.right - area.left)),
        height = std::min(px(980), int(area.bottom - area.top));
    auto root = CreateWindowExW(
        0, wc.lpszClassName, anime ? L"RollingAnime — 动画与 3D 动漫编辑器" : L"RME Studio — 场景与套装编辑器",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, area.left, area.top, width,
        height, nullptr, nullptr, wc.hInstance, this);
    if (!root)
      throw std::runtime_error("cannot create integrated editor");
    rme::platform::setWindowIcon(root);
    SetMenu(root, studioMenu());
    SetWindowLongPtrW(hwnd, GWLP_HWNDPARENT, 0);
    SetWindowLongPtrW(hwnd, GWL_STYLE,
                      WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN |
                          WS_CLIPSIBLINGS);
    SetParent(hwnd, root);
    SetWindowLongPtrW(owner, GWL_STYLE,
                      WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN |
                          WS_CLIPSIBLINGS);
    SetParent(owner, root);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_FRAMECHANGED);
    SetWindowPos(owner, nullptr, 0, 0, 0, 0,
                 SWP_NOSIZE | SWP_NOMOVE | SWP_NOZORDER | SWP_FRAMECHANGED);
    createSuiteControls();
    if (anime)
      hideGameSections();
    unsigned first = startLayout.panel >= 0 && unsigned(startLayout.panel) < panels.size() ? unsigned(startLayout.panel) : 9;
    if (anime && (first == 1 || first == 2))
      first = 9;
    select(first);
    layout();
    applyLanguage();
    // The remembered placement is used only while it still lies on a monitor.
    auto &w = startLayout.window;
    RECT saved{w[0], w[1], w[0] + w[2], w[1] + w[3]};
    if (w[2] >= 400 && w[3] >= 300 && MonitorFromRect(&saved, MONITOR_DEFAULTTONULL)) {
      WINDOWPLACEMENT placement{sizeof(placement)};
      placement.rcNormalPosition = saved;
      placement.showCmd = startLayout.maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL;
      SetWindowPlacement(root, &placement);
    } else
      ShowWindow(root, startLayout.maximized ? SW_SHOWMAXIMIZED : SW_SHOW);
    if (startLayout.panelsCollapsed)
      toggleDocks();
    SetFocus(owner);
  }
  std::string projectDialog(bool save) {
    namespace fs = std::filesystem;
    // lpstrFile receives a filename; directory and native Windows separators
    // belong in lpstrInitialDir. Engine paths use forward slashes internally.
    auto draft = utf8(text(GetDlgItem(hwnd, ProjectFile)));
    auto initial = editor::fromUtf8(draft.empty() ? projectFile : draft);
    auto folder = fs::absolute(
        editor::fromUtf8(content.root.empty() ? "." : content.root));
    if (initial.has_parent_path())
      folder = fs::absolute(initial.is_absolute() ? initial : folder / initial)
                   .parent_path();
    std::error_code ec;
    while (!folder.empty() && !fs::is_directory(folder, ec)) {
      auto parent = folder.parent_path();
      if (parent == folder)
        break;
      folder = parent;
      ec.clear();
    }
    auto directory = folder.make_preferred().wstring();
    auto filename = initial.filename().wstring();
    if (filename.empty() && save)
      filename = anime ? L"Project.raeproj" : L"Project.rmeproj";
    wchar_t file[32768]{};
    if (filename.size() >= std::size(file))
      throw std::invalid_argument("项目文件名过长");
    std::copy(filename.begin(), filename.end(), file);
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = suite ? suite : GetAncestor(owner, GA_ROOT);
    dialog.lpstrTitle = anime ? tr(save ? L"另存 RollingAnime 项目" : L"打开 RollingAnime 项目")
                              : tr(save ? L"另存 RME 项目" : L"打开 RME 项目");
    dialog.lpstrFile = file;
    dialog.nMaxFile = DWORD(std::size(file));
    // RollingAnime saves .raeproj and still opens Studio's .rmeproj (the same format).
    dialog.lpstrFilter = anime ? tr(L"RollingAnime 项目 (*.raeproj)\0*.raeproj\0RME 项目 (*.rmeproj)\0*.rmeproj\0\0")
                               : tr(L"RME 项目 (*.rmeproj)\0*.rmeproj\0\0");
    dialog.nFilterIndex = 1;
    dialog.lpstrDefExt = anime ? L"raeproj" : L"rmeproj";
    dialog.lpstrInitialDir = directory.empty() ? nullptr : directory.c_str();
    dialog.Flags = OFN_EXPLORER | OFN_ENABLESIZING | OFN_PATHMUSTEXIST |
                   OFN_NOCHANGEDIR | OFN_DONTADDTORECENT |
                   (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))
      return utf8(file);
    auto dialogError = CommDlgExtendedError();
    if (dialogError) {
      std::ostringstream message;
      message << (save ? "无法打开另存为窗口" : "无法打开项目窗口")
              << "（Windows 错误 0x" << std::hex << dialogError << "）";
      throw std::runtime_error(message.str());
    }
    return {}; // Cancellation is not an error and must not change the project.
  }
  bool exportRunning=false;
  void exportAvailability(){
    auto index=SendMessageW(item(7,ExportTarget),CB_GETCURSEL,0,0);
    const wchar_t* targetNotes[]{L"可导出 EXE 与资源目录；可选 ZIP。名称不含 .exe，输出须为新目录。",L"可导出客户端和独立 ENet 服务器；最多 32 玩家，默认本机测试。",L"当前缺少 Android 运行时适配，尚不能生成 APK/AAB。",L"当前缺少 Apple 运行时适配，尚不能生成 IPA。",L"当前缺少 Xbox 平台适配与开发工具接入。",L"当前缺少 PlayStation 平台适配与开发工具接入。",L"当前缺少 Nintendo Switch 平台适配与开发工具接入。"};
    set(item(7,ExportStatus),index>=0&&index<7?targetNotes[index]:L"请选择目标");EnableWindow(item(7,ExportGame),!exportRunning&&index>=0&&index<2);EnableWindow(item(7,CheckExport),!exportRunning);
  }
  bool projectCommand(unsigned id) {
    if(id==BrowseExport){auto comResult=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);struct ComScope{HRESULT result;~ComScope(){if(SUCCEEDED(result))CoUninitialize();}} com{comResult};BROWSEINFOW info{};info.hwndOwner=hwnd;info.lpszTitle=L"选择父目录（将建立以游戏名称命名的新目录）";info.ulFlags=BIF_RETURNONLYFSDIRS|(SUCCEEDED(comResult)?BIF_NEWDIALOGSTYLE:0);auto selection=SHBrowseForFolderW(&info);if(selection){wchar_t folder[32768]{};if(SHGetPathFromIDListW(selection,folder)){auto name=text(item(7,ExportName));if(name.empty())name=L"Game";set(item(7,ExportOutput),(std::filesystem::path(folder)/name).wstring());}CoTaskMemFree(selection);}return true;}
    if(id==ExportGame||id==CheckExport){auto index=SendMessageW(item(7,ExportTarget),CB_GETCURSEL,0,0);if(index<0||index>=7)throw std::invalid_argument("请选择导出目标");const char* targets[]{"windows","online-windows","android","ios","xbox","playstation","switch"};Action a{id==ExportGame?ActionType::ExportProject:ActionType::CheckExportTarget};a.text=utf8(text(item(7,ExportOutput)));a.extra=targets[index];a.value=SendMessageW(item(7,ExportArchive),BM_GETCHECK,0,0)==BST_CHECKED;a.arguments={utf8(text(item(7,ExportName))),utf8(text(item(2,Address)))};queue(std::move(a));return true;}

    if(id==BrowseCharacter){auto before=text(item(0,CharacterPath));browse(0,CharacterPath);auto after=text(item(0,CharacterPath));if(after!=before&&!after.empty())replaceCharacter(utf8(after));return true;}
    if(id==BrowseGameplay){browse(0,GameplayAssembly);return true;}
    if(id==AvgEnabled||id==BrowseAvg||id==PlayAvg){
      if(id==BrowseAvg){auto before=text(item(0,AvgScript));browse(0,AvgScript);if(text(item(0,AvgScript))==before)return true;SendMessageW(item(0,AvgEnabled),BM_SETCHECK,BST_CHECKED,0);}
      if(id==PlayAvg)SendMessageW(item(0,AvgEnabled),BM_SETCHECK,BST_CHECKED,0);
      Action a{ActionType::ConfigureAvg,double(SendMessageW(item(0,AvgEnabled),BM_GETCHECK,0,0)==BST_CHECKED)};a.text=utf8(text(item(0,AvgScript)));
      if(a.value&&a.text.empty()){SendMessageW(item(0,AvgEnabled),BM_SETCHECK,BST_UNCHECKED,0);throw std::invalid_argument("请先选择或新建剧本");}
      queue(std::move(a));
      if(id==PlayAvg&&!playing)command(TogglePlay,BN_CLICKED);
      return true;
    }
    if(id==NewAvg){queue({ActionType::NewAvgScript,1});return true;}
    if(id==EditAvg){
      auto path=text(item(0,AvgScript));if(path.empty())throw std::invalid_argument("请先选择或新建剧本");
      // Plain text: the user's editor for .txt files, falling back to Notepad.
      if(INT_PTR(ShellExecuteW(hwnd,L"open",L"notepad.exe",(L"\""+path+L"\"").c_str(),nullptr,SW_SHOWNORMAL))<=32)throw std::runtime_error("无法打开记事本");
      return true;
    }
    if(id==BrowseBgm||id==BrowseAmbient||id==BrowseJump||id==BrowseStep||id==BrowseMenuSound){
      // A chosen file takes effect at once (no separate Apply needed).
      if(browse(0, id==BrowseBgm?BgmPath:id==BrowseAmbient?AmbientPath:id==BrowseJump?JumpSound:id==BrowseStep?StepSound:MenuSound))
        return editorCommand(AudioApply);
      return true;
    }
    if(id==AudioApply){
      Action a{ActionType::ApplyAudio};
      for(unsigned field:{BgmPath,AmbientPath,JumpSound,StepSound,MenuSound})a.arguments.push_back(utf8(text(item(0,field))));
      a.values={number(item(0,BgmVolume)),SendMessageW(item(0,BgmLoop),BM_GETCHECK,0,0)==BST_CHECKED?1.0:0.0,number(item(0,AmbientVolume)),number(item(0,EffectsVolume))};
      for(unsigned i:{0u,2u,3u})if(!(a.values[i]>=0&&a.values[i]<=1))throw std::invalid_argument("音量须在 0..1 之间");
      queue(std::move(a));return true;
    }
    if(id==PreviewBgm||id==PreviewAmbient){
      bool ambient=id==PreviewAmbient;auto file=utf8(text(item(0,ambient?AmbientPath:BgmPath)));
      if(file.empty())throw std::invalid_argument(ambient?"请先选择环境音文件":"请先选择 BGM 文件");
      double volume=number(item(0,ambient?AmbientVolume:BgmVolume));if(!(volume>=0&&volume<=1))throw std::invalid_argument("音量须在 0..1 之间");
      queue({ActionType::PreviewMusic,volume,ambient?1.0:0.0,file});return true;
    }
    if(id==StopAudioPreview){queue({ActionType::StopPreview});return true;}
    if(id==StackApply||id==StackEnabled||id==StackSide){
      // The checkboxes apply at once, with the numbers currently in the fields.
      bool side=SendMessageW(item(0,StackSide),BM_GETCHECK,0,0)==BST_CHECKED;
      // A side view wants a low camera: switching to it moves the untouched top-down default down.
      if(id==StackSide&&side&&text(item(0,StackPitch))==L"50")set(item(0,StackPitch),L"10");
      if(id==StackSide&&!side&&text(item(0,StackPitch))==L"10")set(item(0,StackPitch),L"50");
      Action a{ActionType::ApplyStack};
      a.values={SendMessageW(item(0,StackEnabled),BM_GETCHECK,0,0)==BST_CHECKED?1.0:0.0,number(item(0,StackVoxel)),number(item(0,StackMaxSize)),number(item(0,StackShade)),number(item(0,StackPitch)),side?1.0:0.0};
      stack::Options o;o.enabled=a.values[0]!=0;o.voxel=float(a.values[1]);o.maxSize=int(a.values[2]);o.shade=float(a.values[3]);o.pitchDegrees=float(a.values[4]);o.sideScroll=side;
      if(a.values[2]!=std::floor(a.values[2]))throw std::invalid_argument("2.5D：最大分辨率须为整数");
      try{o.validate();}catch(...){if(id==StackEnabled||id==StackSide)SendMessageW(item(0,id),BM_SETCHECK,SendMessageW(item(0,id),BM_GETCHECK,0,0)==BST_CHECKED?BST_UNCHECKED:BST_CHECKED,0);throw;}
      queue(std::move(a));return true;
    }
    if(id==StackExport){
      if(content.selection.empty())throw std::invalid_argument("请先在场景中选择要导出的模型");
      wchar_t file[32768]=L"slices.png";
      for(auto&o:content.objects)if(o.id==content.selection.front()){auto name=wide(o.name);auto dot=name.find_last_of(L'.');if(dot!=std::wstring::npos&&dot>0)name.resize(dot);for(auto&c:name)if(wcschr(L"\\/:*?\"<>|",c))c=L'_';name+=L"_slices.png";if(name.size()<32000)wcscpy_s(file,name.c_str());break;}
      OPENFILENAMEW dialog{sizeof(dialog)};dialog.hwndOwner=suite?suite:hwnd;dialog.lpstrFile=file;dialog.nMaxFile=32768;dialog.lpstrFilter=L"PNG 图片\0*.png\0";dialog.lpstrDefExt=L"png";
      // A full default path: Windows otherwise prefers the folder it last used over lpstrInitialDir.
      auto folder=wide(content.root);
      if(!folder.empty()){std::replace(folder.begin(),folder.end(),L'/',L'\\');auto full=folder+L"\\"+std::wstring(file);if(full.size()<32000)wcscpy_s(file,full.c_str());}
      dialog.Flags=OFN_OVERWRITEPROMPT|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
      // Automated checks name the file in RME_TEST_SAVE_AS instead of driving the dialog.
      if(auto answer=_wgetenv(L"RME_TEST_SAVE_AS");answer&&*answer){queue({ActionType::ExportStack,0,0,utf8(answer)});return true;}
      if(GetSaveFileNameW(&dialog))queue({ActionType::ExportStack,0,0,utf8(file)});
      return true;
    }
    if(id==ApplyGameplay||id==TogglePlay){
      Action a{id==ApplyGameplay?ActionType::ConfigureGameplay:ActionType::TogglePlay};
      a.text=utf8(text(item(0,CharacterPath)));a.extra=utf8(text(item(0,GameplayAssembly)));
      for(unsigned i=0;i<3;++i){auto value=number(item(0,IdleClip+i));if(value!=std::floor(value)||value<0||value>4095)throw std::invalid_argument("动作编号须为 0..4095 的整数");a.values.push_back(value);}
      queue(std::move(a));return true;
    }
    if (id == RegisterProject) {
      queue({ActionType::RegisterProject});
      return true;
    }
    if (id == SaveProject || id == SaveProjectAs) {
      auto path = utf8(text(GetDlgItem(hwnd, ProjectFile)));
      if (id == SaveProjectAs || path.empty())
        path = projectDialog(true);
      if (!path.empty()) {
        if (!editor::projectFilename(path))
          path += anime ? ".raeproj" : ".rmeproj";
        queue({ActionType::SaveProject, 0, 0, path});
      }
      return true;
    }
    if (id == OpenProject) {
      auto path = utf8(text(GetDlgItem(hwnd, ProjectFile)));
      if (path.empty() || path == projectFile)
        path = projectDialog(false);
      if (!path.empty())
        queue({ActionType::OpenProject, 0, 0, path});
      return true;
    }
    return false;
  }
  void createWorldPages() {
    heading(0, L"游玩");
    row(0, 30, {{button(0, L"开始游玩 (F4)", TogglePlay)}});
    row(0, 18, {{caption(0, L"游玩人物 GLB / VRM / PMX / OBJ 等（留空用示例）")}},
        false, 2);
    pathRow(0, L"", CharacterPath, BrowseCharacter);
    row(0, 28, {{button(0, L"恢复默认人物", DefaultCharacter)}});
    row(0, 18, {{caption(0, L"Gameplay 程序集 DLL（可留空）")}}, false, 2);
    pathRow(0, L"", GameplayAssembly, BrowseGameplay);
    fields(0,
           {{L"Idle 动作", L"0", IdleClip},
            {L"Walk 动作", L"1", WalkClip},
            {L"Run 动作", L"2", RunClip}},
           3);
    row(0, 28, {{button(0, L"应用游玩设置", ApplyGameplay)}});
    note(0, L"停止游玩后恢复对象、相机与时间。应用设置后可保存到项目。");
    heading(0, L"音乐与音效");
    row(0, 18, {{caption(0, L"背景音乐 BGM（WAV / FLAC / MP3）")}}, false, 2);
    pathRow(0, L"", BgmPath, BrowseBgm);
    {
      auto label = caption(0, L"音量 0..1");
      auto volume = edit(0, L"0.8", BgmVolume);
      row(0, 26, {{label, 72}, {volume, 70}, {checkbox(0, L"循环播放", BgmLoop)}});
      SendMessageW(item(0, BgmLoop), BM_SETCHECK, BST_CHECKED, 0);
    }
    row(0, 18, {{caption(0, L"环境音（循环，例如风声、雨声）")}}, false, 2);
    pathRow(0, L"", AmbientPath, BrowseAmbient);
    {
      auto label = caption(0, L"音量 0..1");
      row(0, 26, {{label, 72}, {edit(0, L"0.6", AmbientVolume), 70}});
    }
    row(0, 18, {{caption(0, L"跳跃音效")}}, false, 2);
    pathRow(0, L"", JumpSound, BrowseJump);
    row(0, 18, {{caption(0, L"脚步音效（每走一步）")}}, false, 2);
    pathRow(0, L"", StepSound, BrowseStep);
    row(0, 18, {{caption(0, L"菜单 / 选项点击音效")}}, false, 2);
    pathRow(0, L"", MenuSound, BrowseMenuSound);
    {
      auto label = caption(0, L"音效音量 0..1");
      row(0, 26, {{label, 110}, {edit(0, L"1", EffectsVolume), 70}});
    }
    // Apply gets a row of its own so its label is never cut; the previews share the next row.
    row(0, 30, {{button(0, L"应用音乐与音效", AudioApply)}});
    auto previewBgm = button(0, L"试听 BGM", PreviewBgm);
    auto previewAmbient = button(0, L"试听环境音", PreviewAmbient);
    buttons(0, {previewBgm, previewAmbient, button(0, L"停止试听", StopAudioPreview)});
    note(0, L"开始游玩时播放 BGM 与环境音，停止游玩时停下；音效在跳跃、走路和点选菜单时播放。随项目保存与导出。AVG 剧本可用 bgm / ambient / sound 命令切换。");
    heading(0, L"AVG / Galgame 剧本");
    row(0, 24, {{checkbox(0, L"开始游玩时运行剧本（对话期间人物不移动）", AvgEnabled)}});
    pathRow(0, L"", AvgScript, BrowseAvg);
    auto newStory = button(0, L"新建示例剧本", NewAvg);
    auto editStory = button(0, L"编辑剧本", EditAvg);
    buttons(0, {newStory, editStory, button(0, L"试玩剧本", PlayAvg)});
    note(0, L"点击、空格或回车继续，数字键或点击选项，按住 Ctrl 快进。剧本写法见 docs/AVG.md。");
    heading(0, L"主画面 / Esc 菜单（2D）");
    auto titleOn = checkbox(0, L"启用主画面", MenuTitleOn);
    buttons(0, {titleOn, checkbox(0, L"启用 Esc 菜单", MenuPauseOn)});
    auto screen = combobox(0, MenuScreenPick);
    for (auto t : {L"设计：主画面", L"设计：Esc 菜单"})
      SendMessageW(screen, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t));
    SendMessageW(screen, CB_SETCURSEL, 0, 0);
    row(0, 28, {{screen}, {checkbox(0, L"2D 预览", MenuPreviewOn), 96}});
    fields(0, {{L"标题", L"", MenuTitleText}, {L"副标题", L"", MenuSubtitle}}, 2);
    row(0, 18, {{caption(0, L"背景图片（留空则显示游戏画面）")}}, false, 2);
    pathRow(0, L"", MenuBackground, BrowseMenuBackground);
    auto dimLabel = caption(0, L"遮罩 0..1");
    auto dim = edit(0, L"0.4", MenuDim);
    row(0, 26, {{dimLabel, 72}, {dim, 70}, {checkbox(0, L"按钮靠左", MenuLeft)}});
    row(0, 96, {{listbox(0, MenuButtons)}});
    auto label = edit(0, L"", MenuButtonText);
    row(0, 28, {{label}, {combobox(0, MenuButtonAction), 130}});
    auto add = button(0, L"添加", MenuAddButton);
    auto remove = button(0, L"删除", MenuRemoveButton);
    auto up = button(0, L"上移", MenuButtonUp);
    buttons(0, {add, remove, up, button(0, L"下移", MenuButtonDown)});
    auto applyMenu = button(0, L"应用菜单", MenuApply);
    buttons(0, {applyMenu, button(0, L"恢复默认设计", MenuDefaults)});
    note(0, L"2D 预览在视口显示所选画面，修改即时可见；应用后随项目保存与导出。游玩时先进主画面，Esc 打开菜单；方向键或鼠标选择。");
    heading(0, L"世界时间");
    row(0, 96, {{make(0, L"STATIC", L"世界时间", WorldStatus)}});
    row(0, 18, {{caption(0, L"时间倍率（0–8）")}}, false, 2);
    auto scale = edit(0, L"1", ScaleEdit);
    auto applyScale = button(0, L"应用倍率", ScaleApply);
    row(0, 28, {{scale}, {applyScale}, {button(0, L"暂停世界", Pause)}});
    note(0, L"联机客户端的时间由服务器控制。相机与资源加载不随世界暂停。");
    heading(0, L"视图");
    auto camera = button(0, L"重置相机", CameraReset);
    buttons(0, {camera, button(0, L"切换预览", Preview)});
    heading(0, L"2.5D 切片模式");
    row(0, 24, {{checkbox(0, L"启用 2.5D（俯视正交镜头 + 模型切片堆叠）", StackEnabled)}});
    row(0, 24, {{checkbox(0, L"横向卷轴（侧视、沿纵深切片；游玩只能左右移动与跳跃）", StackSide)}});
    fields(0,
           {{L"切片厚度（米）", L"0.04", StackVoxel},
            {L"最大分辨率", L"256", StackMaxSize},
            {L"底层亮度 0..1", L"0.45", StackShade},
            {L"俯角 0–90 度", L"50", StackPitch}},
           2);
    auto applyStack = button(0, L"应用 2.5D 设置", StackApply);
    buttons(0, {applyStack, button(0, L"导出所选切片图…", StackExport)});
    note(0, L"勾选或取消立即生效；改数字后点「应用」。每个模型沿高度切成若干层，逐层叠起，越低越暗。镜头固定俯角，只能水平旋转与缩放，关闭后回到原来的 3D 视角。导出把所选对象合成一张切片序列 PNG（底层在左）。");

    heading(1, L"流送状态");
    row(1, 100, {{make(1, L"STATIC", L"资源加载状态", StreamStatus)}});
    fields(1,
           {{L"加载半径", L"25", LoadRadius},
            {L"卸载半径", L"35", UnloadRadius}},
           2);
    row(1, 28, {{button(1, L"应用加载范围", RangeApply)}});
    note(1, L"使用 --stream 启用资产流送。大资源仍可能需要一次完整上传。");

    heading(2, L"会话状态");
    row(2, 80, {{make(2, L"STATIC", L"网络状态", NetworkStatus)}});
    row(2, 18, {{caption(2, L"服务器地址（host:port）")}}, false, 2);
    row(2, 26, {{edit(2, L"127.0.0.1:7777", Address)}});
    auto join = button(2, L"加入服务器", Join);
    buttons(2, {join, button(2, L"本机开房", Host)});
    row(2, 28, {{button(2, L"断开／关闭房间", Leave)}});
    note(2, L"开房默认为本机地址；局域网请填写主机监听地址。TCP "
            L"示例与此处不混用。");
  }
  void createPlacementPage() {
    heading(9, L"变换");
    row(9, 20, {{make(9, L"STATIC", L"尚未选择对象", PlacementStatus)}});
    fields(9,
           {{L"位置 X", L"0", PositionX},
            {L"位置 Y", L"0", PositionY},
            {L"位置 Z", L"0", PositionZ},
            {L"朝向（度）", L"0", PlacementYaw},
            {L"缩放", L"1", PlacementScale},
            {L"吸附步长", L"0", SnapStep}},
           3);
    row(9, 28, {{button(9, L"应用到所选", ApplyPlacement)}});
    heading(9, L"点击摆放");
    auto click = checkbox(9, L"点击地面摆放", PlaceOnClick);
    auto plane = caption(9, L"平面高度 Y");
    row(9, 26, {{click}, {plane, 72}, {edit(9, L"0", PlaneHeight), 70}});
    heading(9, L"对象与选择");
    row(9, 96, {{listbox(9, ObjectList, LBS_EXTENDEDSEL)}}, true);
    auto all = button(9, L"全选", SelectAll);
    auto clear = button(9, L"清除选择", ClearSelection);
    buttons(9, {all, clear, button(9, L"删除所选对象", DeleteObjects)});
    row(9, 18, {{caption(9, L"世界范围：最小 XYZ / 最大 XYZ")}}, false, 2);
    for (unsigned i = 0; i < 2; ++i) {
      std::vector<Cell> cells;
      for (unsigned j = 0; j < 3; ++j)
        cells.push_back({edit(9, i ? L"10" : L"-10", RegionMinX + i * 3 + j)});
      row(9, 26, std::move(cells));
    }
    auto contained = checkbox(9, L"完全包含", RegionContained);
    buttons(9, {contained, button(9, L"按范围选择", SelectRegion)});
    heading(9, L"套装");
    pathRow(9, L"Prefabs/Selection.rmeprefab", PrefabPath, BrowsePrefab);
    auto save = button(9, L"保存选中组合", SavePrefab);
    buttons(9, {save, button(9, L"在坐标处实例化", LoadPrefab)});
    note(9, L"视口左键点选或拖动框选，Shift 增选；仅操作编辑器导入对象。套装包"
            L"含相对变换、材质、一个 MMD 和一个 Sparks 发射器。");
  }
  bool placementCommand(unsigned id, unsigned notification) {
    if ((id == SnapStep || id == PlaneHeight) && notification == EN_KILLFOCUS) {
      Action a{ActionType::PlacementMode,
               double(SendMessageW(item(9, PlaceOnClick), BM_GETCHECK, 0, 0) ==
                      BST_CHECKED),
               number(item(9, PlaneHeight))};
      a.values = {number(item(9, SnapStep))};
      queue(std::move(a));
      return true;
    }

    if (id == ObjectList && notification == LBN_SELCHANGE) {
      int n = int(SendMessageW(item(9, ObjectList), LB_GETSELCOUNT, 0, 0));
      if (n < 0)
        return true;
      std::vector<int> indices(size_t(n), 0);
      SendMessageW(item(9, ObjectList), LB_GETSELITEMS, n,
                   reinterpret_cast<LPARAM>(indices.data()));
      Action a{ActionType::SelectObjects};
      for (auto i : indices)
        if (i >= 0 && size_t(i) < content.objects.size())
          a.values.push_back(double(content.objects[size_t(i)].id));
      queue(std::move(a));
      return true;
    }
    if (notification != BN_CLICKED)
      return false;
    if (id == SelectAll || id == ClearSelection) {
      Action a{ActionType::SelectObjects};
      if (id == SelectAll)
        for (auto &o : content.objects)
          a.values.push_back(double(o.id));
      queue(std::move(a));
      return true;
    }
    if (id == ApplyPlacement) {
      Action a{ActionType::ApplyPlacement};
      for (unsigned i = 0; i < 5; ++i)
        a.values.push_back(number(item(9, PositionX + i)));
      a.values.push_back(number(item(9, SnapStep)));
      queue(std::move(a));
      return true;
    }
    if (id == PlaceOnClick) {
      Action a{ActionType::PlacementMode,
               double(SendMessageW(item(9, PlaceOnClick), BM_GETCHECK, 0, 0) ==
                      BST_CHECKED),
               number(item(9, PlaneHeight))};
      a.values = {number(item(9, SnapStep))};
      queue(std::move(a));
      return true;
    }
    if (id == SelectRegion) {
      Action a{ActionType::SelectRegion,
               double(SendMessageW(item(9, RegionContained), BM_GETCHECK, 0,
                                   0) == BST_CHECKED)};
      for (unsigned i = 0; i < 6; ++i)
        a.values.push_back(number(item(9, RegionMinX + i)));
      queue(std::move(a));
      return true;
    }
    if (id == SavePrefab || id == LoadPrefab) {
      Action a{id == SavePrefab ? ActionType::SavePrefab
                                : ActionType::LoadPrefab,
               0, 0, utf8(text(item(9, PrefabPath)))};
      for (unsigned i = 0; i < 5; ++i)
        a.values.push_back(number(item(9, PositionX + i)));
      queue(std::move(a));
      return true;
    }
    if (id == BrowsePrefab) {
      browse(9, PrefabPath);
      return true;
    }
    return false;
  }
  void populatePlacements() {
    auto list = item(9, ObjectList);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < content.objects.size(); ++i) {
      auto &o = content.objects[i];
      auto label =
          wide("#" + std::to_string(o.id) + " [" + o.kind + "] " + o.name);
      SendMessageW(list, LB_ADDSTRING, 0,
                   reinterpret_cast<LPARAM>(label.c_str()));
      if (std::find(content.selection.begin(), content.selection.end(), o.id) !=
          content.selection.end())
        SendMessageW(list, LB_SETSEL, TRUE, LPARAM(i));
    }
    set(item(9, PlacementStatus),
        tr(L"所选 ") + std::to_wstring(content.selection.size()) + tr(L" / 对象 ") +
            std::to_wstring(content.objects.size()));
    if (!content.selection.empty()) {
      auto &t = content.selectionTransform;
      double values[]{t.position.x, t.position.y, t.position.z, t.yaw, t.scale};
      for (unsigned i = 0; i < 5; ++i)
        set(item(9, PositionX + i), decimal(values[i]));
    }
  }

  struct BarRange {
    int low, high;
    double scale;
  };
  static BarRange spectrumRange(unsigned index) {
    constexpr BarRange ranges[]{
        {0, 1000, 1000}, {-500, 500, 100}, {0, 200, 100},  {0, 200, 100},
        {2, 16, 1},      {0, 1000, 1000},  {0, 1000, 1000}};
    return ranges[index];
  }
  void syncSpectrumBars() {
    if (!hwnd)
      return;
    for (unsigned i = 0; i < 7; ++i)
      try {
        auto v = number(item(10, SpectrumBlend + i));
        auto r = spectrumRange(i);
        if (v >= r.low / r.scale && v <= r.high / r.scale)
          SendMessageW(item(10, SpectrumBarFirst + i), TBM_SETPOS, TRUE,
                       LPARAM(std::lround(v * r.scale)));
      } catch (const std::exception &) {
      }
    for (unsigned i = 0; i < 3; ++i) {
      auto t = text(item(10, PaletteDark + i));
      if (t.size() != 7 || t[0] != L'#' ||
          t.find_first_not_of(L"0123456789abcdefABCDEF", 1) !=
              std::wstring::npos)
        continue;
      auto n = std::stoul(t.substr(1), nullptr, 16);
      for (unsigned j = 0; j < 3; ++j)
        SendMessageW(item(10, PaletteBarFirst + i * 3 + j), TBM_SETPOS, TRUE,
                     (n >> (16 - j * 8)) & 255);
    }
  }
  bool spectrumEditChanged(unsigned id, unsigned notification) {
    if (notification != EN_CHANGE || id < SpectrumBlend || id > PaletteLight)
      return false;
    if (!syncingSpectrum)
      syncSpectrumBars();
    return true;
  }
  bool spectrumScroll(HWND slider, unsigned notification) {
    if (!slider || GetParent(slider) != panels[10].hwnd)
      return false;
    auto id = unsigned(GetDlgCtrlID(slider));
    bool scalar = id >= SpectrumBarFirst && id <= SpectrumBarLast,
         color = id >= PaletteBarFirst && id <= PaletteBarLast;
    if (!scalar && !color)
      return false;
    if (syncingSpectrum || notification == TB_ENDTRACK)
      return true;
    try {
      syncingSpectrum = true;
      if (scalar) {
        auto i = id - SpectrumBarFirst;
        auto r = spectrumRange(i);
        set(item(10, SpectrumBlend + i),
            decimal(double(SendMessageW(slider, TBM_GETPOS, 0, 0)) / r.scale));
      } else {
        unsigned i = (id - PaletteBarFirst) / 3;
        float rgb[3];
        for (unsigned j = 0; j < 3; ++j)
          rgb[j] = float(SendMessageW(item(10, PaletteBarFirst + i * 3 + j),
                                      TBM_GETPOS, 0, 0)) /
                   255;
        set(item(10, PaletteDark + i), colorText(rgb));
      }
      syncingSpectrum = false;
      auto s = readSpectrum();
      s.enabled = true;
      queueSpectrum(s);
    } catch (const std::exception &e) {
      syncingSpectrum = false;
      feedback(e.what(), true);
    }
    return true;
  }

  static std::wstring colorText(const float *c) {
    wchar_t b[8];
    swprintf_s(b, L"#%02X%02X%02X", int(std::round(c[0] * 255)),
               int(std::round(c[1] * 255)), int(std::round(c[2] * 255)));
    return b;
  }
  void setSpectrum(const rs::State &s) {
    s.validate();
    spectrumState = s;
    if (!hwnd)
      return;
    syncingSpectrum = true;
    SendMessageW(item(10, SpectrumMode), CB_SETCURSEL, s.mode - 1, 0);
    SendMessageW(item(10, SpectrumEnabled), BM_SETCHECK,
                 s.enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    float v[]{s.blend,  s.exposure, s.saturation, s.contrast,
              s.levels, s.edge,     s.paletteMix};
    for (unsigned i = 0; i < 7; ++i)
      set(item(10, SpectrumBlend + i), decimal(v[i]));
    for (unsigned i = 0; i < 3; ++i) {
      set(item(10, PaletteDark + i), colorText(s.palette.data() + i * 3));
      InvalidateRect(item(10, PickDark + i), nullptr, TRUE);
    }
    syncingSpectrum = false;
    syncSpectrumBars();
  }
  rs::State readSpectrum() {
    rs::State s;
    s.mode =
        uint32_t(SendMessageW(item(10, SpectrumMode), CB_GETCURSEL, 0, 0) + 1);
    s.enabled = SendMessageW(item(10, SpectrumEnabled), BM_GETCHECK, 0, 0) ==
                BST_CHECKED;
    float *fields[]{&s.blend,  &s.exposure, &s.saturation, &s.contrast,
                    &s.levels, &s.edge,     &s.paletteMix};
    for (unsigned i = 0; i < 7; ++i)
      *fields[i] = float(number(item(10, SpectrumBlend + i)));
    for (unsigned i = 0; i < 3; ++i) {
      auto t = text(item(10, PaletteDark + i));
      if (t.size() != 7 || t[0] != L'#' ||
          t.find_first_not_of(L"0123456789abcdefABCDEF", 1) !=
              std::wstring::npos)
        throw std::invalid_argument("颜色格式须为 #RRGGBB");
      auto n = std::stoul(t.substr(1), nullptr, 16);
      for (unsigned j = 0; j < 3; ++j)
        s.palette[i * 3 + j] = float((n >> (16 - j * 8)) & 255) / 255;
    }
    s.validate();
    return s;
  }
  void queueSpectrum(const rs::State &s) {
    setSpectrum(s);
    Action a{ActionType::ApplySpectrum, double(s.enabled)};
    auto data = s.constants();
    for (float v : data)
      a.values.push_back(v);
    if (!actions.empty() && actions.back().type == ActionType::ApplySpectrum)
      actions.back() = std::move(a);
    else
      queue(std::move(a));
  }
  bool spectrumCommand(unsigned id) {
    if (id < ApplySpectrum && !(id >= PickDark && id <= PickLight))
      return false;
    if (id == ApplySpectrum) {
      queueSpectrum(readSpectrum());
      return true;
    }
    if (id == ResetSpectrum) {
      queueSpectrum(rs::State{});
      return true;
    }
    if (id == SpectrumPreset) {
      auto mode = uint32_t(
          SendMessageW(item(10, SpectrumMode), CB_GETCURSEL, 0, 0) + 1);
      auto s = rs::State::preset(mode);
      s.palette = spectrumState.palette;
      queueSpectrum(s);
      return true;
    }
    if (id >= PaletteWarm && id <= PaletteMono) {
      auto s = readSpectrum();
      s.enabled = true;
      s.paletteMix = .65f;
      if (id == PaletteWarm)
        s.palette = {.13f, .05f, .12f, .65f, .32f, .24f, 1, .90f, .66f};
      if (id == PaletteCool)
        s.palette = {.03f, .08f, .18f, .25f, .52f, .65f, .80f, .96f, 1};
      if (id == PaletteMono)
        s.palette = {.05f, .05f, .05f, .45f, .45f, .45f, 1, 1, 1};
      queueSpectrum(s);
      return true;
    }
    if (id >= PickDark && id <= PickLight) {
      auto s = readSpectrum();
      unsigned i = id - PickDark;
      auto c = s.palette.data() + i * 3;
      CHOOSECOLORW dialog{sizeof(dialog)};
      dialog.hwndOwner = suite ? suite : hwnd;
      dialog.rgbResult = RGB(int(c[0] * 255), int(c[1] * 255), int(c[2] * 255));
      dialog.lpCustColors = customColors;
      dialog.Flags = CC_FULLOPEN | CC_RGBINIT;
      if (ChooseColorW(&dialog)) {
        c[0] = GetRValue(dialog.rgbResult) / 255.f;
        c[1] = GetGValue(dialog.rgbResult) / 255.f;
        c[2] = GetBValue(dialog.rgbResult) / 255.f;
        s.enabled = true;
        queueSpectrum(s);
      }
      return true;
    }
    return false;
  }
  void createSpectrumPage() {
    heading(10, L"风格");
    auto enabled = checkbox(10, L"启用 RS", SpectrumEnabled);
    auto combo = combobox(10, SpectrumMode);
    for (auto t : {L"RS-1 粒子点阵（图像风格）", L"RS-2 赛璐璐（图像量化）",
                   L"RS-3 雕塑（明暗映射）", L"RS-4 拟真（保留原渲染）",
                   L"RS-5 摄影（调色 / 暗角）", L"RS-6 DPFMS（介质面板）"})
      SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t));
    row(10, 28, {{enabled, 84}, {combo}});
    row(10, 28, {{button(10, L"载入风格预设", SpectrumPreset)}});
    heading(10, L"参数");
    const wchar_t *names[]{L"原图→风格 0..1", L"曝光 EV -5..5", L"饱和度 0..2",
                           L"对比度 0..2",    L"色阶 2..16",    L"轮廓 0..1",
                           L"调色盘 0..1"};
    for (unsigned i = 0; i < 7; ++i) {
      auto label = caption(10, names[i]);
      auto bar = make(10, TRACKBAR_CLASSW, L"", SpectrumBarFirst + i,
                      WS_TABSTOP | TBS_HORZ | TBS_NOTICKS);
      auto range = spectrumRange(i);
      SendMessageW(bar, TBM_SETRANGEMIN, FALSE, range.low);
      SendMessageW(bar, TBM_SETRANGEMAX, TRUE, range.high);
      SendMessageW(bar, TBM_SETPAGESIZE, 0,
                   std::max(1, (range.high - range.low) / 10));
      auto value = edit(10, L"", SpectrumBlend + i);
      row(10, 26, {{label, 100}, {bar}, {value, 64}}, false, 2);
    }
    heading(10, L"三段调色盘 #RRGGBB");
    const wchar_t *parts[]{L"暗部", L"中间调", L"亮部"};
    const wchar_t *channel[]{L"R", L"G", L"B"};
    for (unsigned i = 0; i < 3; ++i) {
      auto label = caption(10, parts[i]);
      auto hex = edit(10, L"", PaletteDark + i);
      auto swatch = make(10, L"BUTTON", L"选色…", PickDark + i,
                         WS_TABSTOP | BS_OWNERDRAW);
      row(10, 26, {{label, 50}, {hex}, {swatch, 72}}, false, 2);
      std::vector<Cell> cells;
      for (unsigned j = 0; j < 3; ++j) {
        cells.push_back({caption(10, channel[j]), 12});
        auto bar = make(10, TRACKBAR_CLASSW, L"", PaletteBarFirst + i * 3 + j,
                        WS_TABSTOP | TBS_HORZ | TBS_NOTICKS);
        SendMessageW(bar, TBM_SETRANGE, TRUE, MAKELPARAM(0, 255));
        SendMessageW(bar, TBM_SETPAGESIZE, 0, 16);
        cells.push_back({bar});
      }
      row(10, 24, std::move(cells));
    }
    auto warm = button(10, L"暖色盘", PaletteWarm);
    auto cool = button(10, L"冷色盘", PaletteCool);
    buttons(10, {warm, cool, button(10, L"灰阶盘", PaletteMono)});
    auto apply = button(10, L"应用到画面", ApplySpectrum);
    buttons(10, {apply, button(10, L"恢复原画面", ResetSpectrum)});
    note(10, L"滑条实时预览；输入后按 Enter 或应用。光源与介质在各自面板。");
    setSpectrum(spectrumState);
  }

  void populateLight() {
    auto index = SendMessageW(item(11, LightList), LB_GETCURSEL, 0, 0);
    if (index < 0 || size_t(index) >= lightState.lights.size())
      return;
    auto &l = lightState.lights[size_t(index)];
    SendMessageW(item(11, LightEnabled), BM_SETCHECK,
                 l.enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    float v[]{l.position.x,  l.position.y,  l.position.z, l.direction.x,
              l.direction.y, l.direction.z, l.color[0],   l.color[1],
              l.color[2],    l.intensity,   l.range,      lightState.ambient};
    for (unsigned i = 0; i < 12; ++i)
      set(item(11, LightX + i), decimal(v[i]));
  }
  void setLighting(const rs::Lighting &s) {
    s.validate();
    lightState = s;
    if (!hwnd)
      return;
    auto list = item(11, LightList);
    auto old = SendMessageW(list, LB_GETCURSEL, 0, 0);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < s.lights.size(); ++i) {
      auto name = std::to_wstring(i + 1) + L" · " + tr(s.lights[i].directional ? L"方向光" : L"点光") +
                  (s.lights[i].enabled ? std::wstring() : tr(L"（关闭）"));
      SendMessageW(list, LB_ADDSTRING, 0,
                   reinterpret_cast<LPARAM>(name.c_str()));
    }
    SendMessageW(list, LB_SETCURSEL,
                 std::min<size_t>(old < 0 ? 0 : size_t(old),
                                  s.lights.empty() ? 0 : s.lights.size() - 1),
                 0);
    set(item(11, AmbientLight), decimal(s.ambient));
    populateLight();
    populateDockLights();
  }
  void setMedium(const rs::Medium &m) {
    m.validate();
    mediumState = m;
    if (!hwnd)
      return;
    SendMessageW(item(12, MediumEnabled), BM_SETCHECK,
                 m.enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    float v[]{m.density,       m.ior,           m.scattering,  m.anisotropy,
              m.kernel,        m.coupling,      m.roughness,   m.absorption[0],
              m.absorption[1], m.absorption[2], float(m.steps)};
    for (unsigned i = 0; i < 11; ++i)
      set(item(12, MediumDensity + i), decimal(v[i]));
    set(item(12, MediumStatus),
        wide(m.target ? "目标对象 #" + std::to_string(m.target)
                      : "先选择一个静态模型或 MMD，再启用介质。"));
  }
  bool opticalCommand(unsigned id, unsigned) {
    if (id >= AddPointLight && id <= RemoveLight) {
      queue({ActionType::EditLight,
             double(SendMessageW(item(11, LightList), LB_GETCURSEL, 0, 0)), 0,
             id == AddPointLight ? "point"
             : id == AddSunLight ? "sun"
                                 : "remove"});
      return true;
    }
    if (id == ApplyLight) {
      auto index = SendMessageW(item(11, LightList), LB_GETCURSEL, 0, 0);
      Action a{ActionType::EditLight, double(index),
               double(SendMessageW(item(11, LightEnabled), BM_GETCHECK, 0, 0) ==
                      BST_CHECKED),
               "apply"};
      for (unsigned i = 0; i < 12; ++i)
        a.values.push_back(number(item(11, LightX + i)));
      queue(std::move(a));
      return true;
    }
    if (id == ApplyMedium) {
      Action a{ActionType::ApplyMedium,
               double(SendMessageW(item(12, MediumEnabled), BM_GETCHECK, 0,
                                   0) == BST_CHECKED)};
      for (unsigned i = 0; i < 11; ++i)
        a.values.push_back(number(item(12, MediumDensity + i)));
      queue(std::move(a));
      return true;
    }
    return false;
  }
  void createOpticalPages() {
    heading(11, L"场景光源（最多 8 盏）");
    row(11, 90, {{listbox(11, LightList)}}, true);
    auto point = button(11, L"添加点光", AddPointLight);
    auto sun = button(11, L"添加方向光", AddSunLight);
    buttons(11, {point, sun, button(11, L"删除所选灯", RemoveLight)});
    heading(11, L"光源属性");
    row(11, 24, {{checkbox(11, L"启用所选灯", LightEnabled)}});
    const wchar_t *names[]{
        L"位置 X",     L"位置 Y",        L"位置 Z",       L"朝向光源 X",
        L"朝向光源 Y", L"朝向光源 Z",    L"红 0..1",      L"绿 0..1",
        L"蓝 0..1",    L"强度 0..10000", L"点光范围 (m)", L"环境光 0..2"};
    std::vector<Field> light;
    for (unsigned i = 0; i < 12; ++i)
      light.push_back({names[i], L"0", LightX + i});
    fields(11, light, 3);
    row(11, 28, {{button(11, L"应用照明", ApplyLight)}});
    note(11, L"作用于模型与 MMD。点光按距离平方衰减；方向向量指向光源。强度为引"
             L"擎线性单位。");
    setLighting(lightState);

    heading(12, L"DPFMS 光学介质");
    row(12, 24, {{checkbox(12, L"将所选网格显示为光学介质", MediumEnabled)}});
    row(12, 20, {{make(12, L"STATIC", L"", MediumStatus)}});
    const wchar_t *labels[]{
        L"密度 0..20",     L"折射率 1..2.5",    L"散射系数 0..10",
        L"相位 g -.9...9", L"核半径 / 模型尺寸", L"TM 耦合强度 0..10",
        L"反射模糊 0..1",  L"吸收 R (1/m)",     L"吸收 G (1/m)",
        L"吸收 B (1/m)",   L"积分步数 16..64"};
    std::vector<Field> medium;
    for (unsigned i = 0; i < 11; ++i)
      medium.push_back({labels[i], L"0", MediumDensity + i});
    fields(12, medium, 2);
    row(12, 28, {{button(12, L"应用到所选网格", ApplyMedium)}});
    note(12, L"所选网格 → 64 个面积采样粒子 → 32³ 密度场。");
    note(12, L"Snell / Fresnel + Beer–Lambert + 单次散射；无焦散或多重散射。");
    note(12, L"蒙皮面积、主应变、邻面二面角实时驱动密度与吸收／散射。");
    setMedium(mediumState);
  }

  void createEditorPages() {
    heading(3, L"资源库");
    row(3, 140, {{listbox(3, AssetList)}}, true);
    auto load = button(3, L"打开所选资源", LoadAsset);
    auto rescan = button(3, L"刷新", RefreshAssets);
    buttons(3, {load, rescan, button(3, L"删除所选资产", DeleteAsset)});
    row(3, 28, {{button(3, L"设为游玩人物", UseAsCharacter)}});
    row(3, 24,
        {{checkbox(3, L"同时移除该资源的场景实例", DeleteAssetInstances)}});
    SendMessageW(item(3, DeleteAssetInstances), BM_SETCHECK, BST_CHECKED, 0);
    heading(3, L"导入");
    pathRow(3, L"", ImportPath, BrowseAsset);
    row(3, 28, {{button(3, L"导入并预览", ImportAsset)}});
    note(3, L"引用导入，原文件与依赖保留在原位置；删除只移除资源登记，勾选时移"
            L"除场景实例。");
    note(3, L"模型：OBJ / FBX / DFF / GIMI（INI 或 .buf / .ib）/ PMX / PMD / glTF / GLB / VRM\nUnity 场景：.unity / .prefab（文本格式，整场导入）\n材质：MTL / "
            L"RMEMAT；动作：VMD / VPD / RMEANIM\n音频：WAV / FLAC / "
            L"MP3（导入即在所选位置预听）");

    heading(4, L"导入材质");
    pathRow(4, L"", MaterialPath, BrowseMaterial);
    row(4, 28, {{button(4, L"导入材质", ImportMaterial)}});
    heading(4, L"参数");
    fields(4,
           {{L"底色 R 0..1", L"1", ColorR},
            {L"底色 G 0..1", L"1", ColorG},
            {L"底色 B 0..1", L"1", ColorB}},
           3);
    fields(4,
           {{L"金属度", L"0", Metallic}, {L"粗糙度", L"0.6", Roughness}}, 2);
    row(4, 18, {{caption(4, L"基色纹理 PNG / JPEG / DDS（空白为白纹理）")}},
        false, 2);
    pathRow(4, L"", TexturePath, BrowseTexture);
    row(4, 28, {{button(4, L"应用到模型", ApplyMaterial)}});
    heading(4, L"保存");
    auto materialOut = edit(4, L"Materials/Default.rmemat", MaterialOutput);
    row(4, 28, {{materialOut}, {button(4, L"保存材质", SaveMaterial), 84}});
    note(4, L"参数应用到当前所选静态模型。MTL 读取第一个材质；暂不修改 PMX "
            L"内部多材质。");

    heading(5, L"动作");
    row(5, 38, {{make(5, L"STATIC", L"未加载动画模型", MotionStatus)}});
    pathRow(5, L"", MotionPath, BrowseMotion);
    auto loadMotion = button(5, L"导入动作", LoadMotion);
    buttons(5, {loadMotion, button(5, L"暂停动作", PlayMotion)});
    heading(5, L"时间轴");
    auto slider = make(5, TRACKBAR_CLASSW, L"", MotionTimeline,
                       WS_TABSTOP | TBS_HORZ | TBS_NOTICKS);
    SendMessageW(slider, TBM_SETRANGE, TRUE, MAKELPARAM(0, 1000));
    row(5, 28, {{slider}});
    auto timeLabel = caption(5, L"时间 (s)"), seek = edit(5, L"0", SeekTime);
    auto go = button(5, L"定位", SeekMotion);
    auto lengthLabel = caption(5, L"时长 (s)");
    auto length = edit(5, L"3", MotionDuration);
    row(5, 28,
        {{timeLabel, 52}, {seek}, {go, 52}, {lengthLabel, 52}, {length}});
    heading(5, L"骨骼局部旋转关键帧（度，叠加）");
    row(5, 28, {{combobox(5, BoneList)}});
    fields(5,
           {{L"X", L"0", RotateX}, {L"Y", L"0", RotateY}, {L"Z", L"0", RotateZ}},
           3);
    auto put = button(5, L"写入关键帧", PutKey);
    buttons(5, {put, button(5, L"删除此时此骨骼", DeleteKey)});
    row(5, 28, {{button(5, L"写进时间轴", BoneTimelineKey)}});
    row(5, 90, {{listbox(5, KeyList)}}, true);
    auto motionOut = edit(5, L"Motions/Edited.rmeanim", MotionOutput);
    row(5, 28, {{motionOut}, {button(5, L"保存动作", SaveMotion), 84}});

    heading(6, L"GPU Sparks");
    row(6, 20, {{make(6, L"STATIC", L"GPU Sparks", ParticleStatus)}});
    auto particles = checkbox(6, L"启用粒子", ParticleEnabled);
    buttons(6, {particles, checkbox(6, L"烟雾层", ParticleSmoke)});
    SendMessageW(item(6, ParticleSmoke), BM_SETCHECK, BST_CHECKED, 0);
    fields(6,
           {{L"发射率 /s", L"900", ParticleRate},
            {L"重力 ±100", L"-9.81", ParticleGravity},
            {L"反弹 0..1", L"0.45", ParticleBounce},
            {L"发射位置 X", L"2", ParticleX},
            {L"发射位置 Y", L"0.05", ParticleY},
            {L"发射位置 Z", L"2.5", ParticleZ}},
           3);
    auto applyParticles = button(6, L"应用并重建效果", ApplyParticles);
    buttons(6, {applyParticles, button(6, L"重置模拟", ResetParticles)});
    note(6, L"发射率 0..20000。参数写入 GPU "
            L"模拟；重建时保留场景碰撞，重置不改参数。");

    heading(7, L"项目文件");
    auto root = make(7, L"STATIC", L"项目", ProjectRoot,
                     SS_PATHELLIPSIS | SS_NOPREFIX | SS_CENTERIMAGE);
    row(7, 28, {{root}, {button(7, L"刷新", RefreshProject), 64}});
    auto tree = make(7, WC_TREEVIEWW, L"", ProjectTree,
                     WS_BORDER | WS_VSCROLL | WS_TABSTOP | TVS_HASLINES |
                         TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS);
    row(7, 160, {{tree}}, true);
    heading(7, L"导出游戏");
    auto target = combobox(7, ExportTarget);
    for (auto value : {L"Windows EXE", L"联机游戏：客户端＋独立服务器",
                       L"Android APK / AAB", L"iOS IPA", L"Xbox 开发机",
                       L"PlayStation 开发机", L"Nintendo Switch 开发机"})
      SendMessageW(target, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(value));
    SendMessageW(target, CB_SETCURSEL, 0, 0);
    row(7, 28, {{target}, {button(7, L"检查支持", CheckExport), 84}});
    row(7, 36, {{make(7, L"STATIC", L"", ExportStatus)}});
    row(7, 18, {{caption(7, L"输出目录")}}, false, 2);
    pathRow(7, L"Builds/Game", ExportOutput, BrowseExport);
    auto nameLabel = caption(7, L"名称"), name = edit(7, L"Game", ExportName);
    auto archive = checkbox(7, L"生成 ZIP", ExportArchive);
    row(7, 26, {{nameLabel, 36}, {name}, {archive, 90}});
    row(7, 30, {{button(7, L"导出当前游戏", ExportGame)}});
    exportAvailability();

    heading(8, L"内置模块与 Mono 插件");
    row(8, 120, {{listbox(8, PluginList)}}, true);
    // Green + installs a plugin picked from disk; red - removes the selected one.
    auto add = make(8, L"BUTTON", L"添加插件", AddPlugin, WS_TABSTOP | BS_OWNERDRAW);
    auto remove = make(8, L"BUTTON", L"移除所选插件", RemovePluginButton, WS_TABSTOP | BS_OWNERDRAW);
    auto enable = button(8, L"启用所选", EnablePlugin);
    auto disable = button(8, L"停用所选", DisablePlugin);
    row(8, 28, {{add, 30}, {remove, 30}, {enable}, {disable}, {button(8, L"重新扫描", RefreshPlugins)}});
    row(8, 80, {{make(8, L"STATIC", L"未启用脚本插件", PluginStatus)}});
    heading(8, L"安装");
    pathRow(8, L"", PluginPath, BrowsePlugin);
    row(8, 28, {{button(8, L"安装 C# / 插件清单", InstallPlugin)}});
    note(8, L"安装到引擎插件文件夹，所有项目都能用；启用过的插件下次启动会自动再启用。");
  }
  // Removes a page section (its heading up to the next heading) from the layout and hides it.
  void hideSection(unsigned page, const wchar_t *heading) {
    auto &list = rows[page];
    auto isHeading = [&](const Row &r) {
      return !r.cells.empty() && std::find(headings.begin(), headings.end(), r.cells[0].window) != headings.end();
    };
    for (size_t i = 0; i < list.size(); ++i) {
      if (!isHeading(list[i]) || text(list[i].cells[0].window) != heading)
        continue;
      size_t end = i + 1;
      while (end < list.size() && !isHeading(list[end]))
        ++end;
      for (size_t k = i; k < end; ++k)
        for (auto &c : list[k].cells)
          if (c.window)
            ShowWindow(c.window, SW_HIDE);
      list.erase(list.begin() + std::ptrdiff_t(i), list.begin() + std::ptrdiff_t(end));
      return;
    }
  }
  void hideRowWith(unsigned page, unsigned id) {
    auto &list = rows[page];
    for (size_t i = 0; i < list.size(); ++i)
      for (auto &c : list[i].cells)
        if (c.window && unsigned(GetDlgCtrlID(c.window)) == id) {
          for (auto &d : list[i].cells)
            if (d.window)
              ShowWindow(d.window, SW_HIDE);
          list.erase(list.begin() + std::ptrdiff_t(i));
          return;
        }
  }
  // RollingAnime makes films, not games: no player, AVG, title menus or game export.
  void hideGameSections() {
    for (auto h : {L"游玩", L"AVG / Galgame 剧本", L"主画面 / Esc 菜单（2D）"})
      hideSection(0, h);
    hideSection(7, L"导出游戏");
    hideRowWith(3, UseAsCharacter);
    for (unsigned i = 0; i < panels.size(); ++i)
      layoutPanel(i);
  }
  // Shows every label, menu and list in the current language.
  void applyLanguage() {
    translateWindow(suite ? suite : hwnd);
    if (hwnd && (!suite || GetParent(hwnd) != suite))
      translateWindow(hwnd);
    if (suite) {
      auto old = GetMenu(suite);
      SetMenu(suite, studioMenu());
      if (old)
        DestroyMenu(old);
      SetWindowTextW(suite, tr(anime ? L"RollingAnime — 动画与 3D 动漫编辑器" : L"RME Studio — 场景与套装编辑器"));
      updateHistory();
    }
    if (selected < panels.size())
      set(title, pageName(selected));
    if (suite) {
      populateDock();
      populateDockLights();
      SendMessageW(suiteItem(DockFilter), EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(tr(L"筛选资产")));
    }
    if (hwnd) {
      populatePlacements();
      setLighting(lightState);
      SendMessageW(GetDlgItem(hwnd, ProjectFile), EM_SETCUEBANNER, 0, reinterpret_cast<LPARAM>(tr(anime ? L"项目文件 .raeproj" : L"项目文件 .rmeproj")));
    }
    if (timelineView) {
      InvalidateRect(timelineView->hwnd(), nullptr, FALSE);
      timelineLabels(timelineView->frame(), timelinePlaying);
    }
    if (celCanvas)
      celCanvas->retranslate();
    if (characterExport)
      characterExport->retranslate();
    for (unsigned i = 0; i < panels.size(); ++i)
      layoutPanel(i);
    if (suite)
      layoutSuite();
  }
  void populate() {
    if (!hwnd)
      return;
    populatePlacements();
    auto list = item(3, AssetList);
    auto old = SendMessageW(list, LB_GETCURSEL, 0, 0);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (auto &a : content.assets) {
      auto s = wide("[" + a.kind + "] " + a.name);
      SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
    }
    if (!content.assets.empty())
      SendMessageW(list, LB_SETCURSEL,
                   std::min<LRESULT>(std::max<LRESULT>(old, 0),
                                     LRESULT(content.assets.size() - 1)),
                   0);
    list = item(8, PluginList);
    old = SendMessageW(list, LB_GETCURSEL, 0, 0);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (auto &p : content.plugins) {
      auto s = wide("[" + p.kind + "] " + p.name + (p.manifest.empty() || p.global ? "" : "（本项目）") +
                    (p.enabled ? " · 已启用" : ""));
      SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
    }
    if (!content.plugins.empty())
      SendMessageW(list, LB_SETCURSEL,
                   std::min<LRESULT>(std::max<LRESULT>(old, 0),
                                     LRESULT(content.plugins.size() - 1)),
                   0);
    list = item(5, BoneList);
    old = SendMessageW(list, CB_GETCURSEL, 0, 0);
    SendMessageW(list, CB_RESETCONTENT, 0, 0);
    for (auto &name : content.bones) {
      auto s = wide(name);
      SendMessageW(list, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
    }
    if (!content.bones.empty())
      SendMessageW(list, CB_SETCURSEL,
                   std::min<LRESULT>(std::max<LRESULT>(old, 0),
                                     LRESULT(content.bones.size() - 1)),
                   0);
    list = item(5, KeyList);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (auto &key : content.keys) {
      std::ostringstream s;
      s << key.time << "s   bone " << key.bone << "   XYZ " << key.euler[0]
        << ", " << key.euler[1] << ", " << key.euler[2];
      auto w = wide(s.str());
      SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(w.c_str()));
    }
    followSelection();
    populateDock();
    set(item(7, ProjectRoot), wide(content.root));
    // Keep the tree's expansion and selection while the files are unchanged.
    std::vector<std::string> listed{content.root};
    for (auto &f : content.files)
      listed.push_back(f.relative);
    if (listed == treeFiles)
      return;
    treeFiles = std::move(listed);
    auto tree = item(7, ProjectTree);
    TreeView_DeleteAllItems(tree);
    std::map<std::string, HTREEITEM> nodes;
    nodes[""] = TVI_ROOT;
    for (size_t i = 0; i < content.files.size(); ++i) {
      auto &f = content.files[i];
      auto pos = f.relative.find_last_of('/');
      auto parent = pos == std::string::npos ? "" : f.relative.substr(0, pos);
      auto name =
          pos == std::string::npos ? f.relative : f.relative.substr(pos + 1);
      auto w = wide(name);
      TVINSERTSTRUCTW ins{};
      ins.hParent = nodes.contains(parent) ? nodes[parent] : TVI_ROOT;
      ins.hInsertAfter = TVI_LAST;
      ins.item.mask = TVIF_TEXT | TVIF_PARAM;
      ins.item.pszText = w.data();
      ins.item.lParam = LPARAM(i + 1);
      // The TreeView macros are ANSI here (UNICODE is not defined).
      auto node = reinterpret_cast<HTREEITEM>(SendMessageW(
          tree, TVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&ins)));
      nodes[f.relative] = node;
    }
  }
  bool browse(unsigned panel, unsigned id) {
    wchar_t file[32768]{};
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = hwnd;
    dialog.lpstrFile = file;
    dialog.nMaxFile = 32768;
    dialog.lpstrFilter =
        L"资源文件\0*.obj;*.fbx;*.unity;*.prefab;*.dff;*.ini;*.buf;*.ib;*.pmx;*.pmd;*.gltf;*."
        L"glb;*.vrm;*.mtl;*.rmemat;*.png;*.jpg;*.jpeg;*.dds;*.vmd;*."
        L"vpd;*.rmeanim;*.rmeavg;*.cs;*.nbt;*.schem;*.odr;*.mesh;*.wft;*.wdr;*.wdd;*.rmeplugin;*.rmeprefab;*.wav;*.flac;*.mp3\0全部文件\0*.*\0";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&dialog))
      return false;
    set(item(panel, id), file);
    return true;
  }
  bool editorCommand(unsigned id) {
    if (id == BrowseAsset) {
      browse(3, ImportPath);
      return true;
    }
    if (id == BrowseMaterial) {
      browse(4, MaterialPath);
      return true;
    }
    if (id == BrowseTexture) {
      browse(4, TexturePath);
      return true;
    }
    if (id == BrowseMotion) {
      browse(5, MotionPath);
      return true;
    }
    if (id == BrowsePlugin) {
      browse(8, PluginPath);
      return true;
    }
    if (id == RefreshAssets || id == RefreshProject || id == RefreshPlugins) {
      queue({ActionType::RefreshProject});
      return true;
    }
    if (id == ImportAsset || id == ImportMaterial || id == LoadMotion) {
      unsigned panel = id == ImportAsset ? 3 : id == ImportMaterial ? 4 : 5;
      unsigned field = id == ImportAsset      ? ImportPath
                       : id == ImportMaterial ? MaterialPath
                                              : MotionPath;
      auto path = utf8(text(item(panel, field)));
      if (path.empty())
        throw std::invalid_argument("请先选择资源文件");
      queue(
          {id == LoadMotion ? ActionType::LoadMotion : ActionType::ImportAsset,
           0, 0, path});
      return true;
    }
    if (id == DeleteAsset) {
      if(playing)throw std::runtime_error("请先停止游玩，再删除资产");
      auto index=SendMessageW(item(3,AssetList),LB_GETCURSEL,0,0);
      if(index<0||size_t(index)>=content.assets.size())throw std::invalid_argument("请先选择资产");
      const auto &asset=content.assets[size_t(index)];
      Action action{ActionType::DeleteAsset};action.text=asset.source;action.extra=asset.record;
      action.value=SendMessageW(item(3,DeleteAssetInstances),BM_GETCHECK,0,0)==BST_CHECKED;
      queue(std::move(action));return true;
    }
    if (id == LoadAsset) {
      auto index = SendMessageW(item(3, AssetList), LB_GETCURSEL, 0, 0);
      if (index < 0 || size_t(index) >= content.assets.size())
        throw std::invalid_argument("请先选择资产");
      queue(
          {ActionType::LoadAsset, 0, 0, content.assets[size_t(index)].source});
      return true;
    }
    if (id == ApplyMaterial || id == SaveMaterial) {
      editor::Material m;
      for (unsigned i = 0; i < 3; ++i)
        m.color[i] = float(number(item(4, ColorR + i)));
      m.metallic = float(number(item(4, Metallic)));
      m.roughness = float(number(item(4, Roughness)));
      m.texture = utf8(text(item(4, TexturePath)));
      m.validate();
      Action a{id == SaveMaterial ? ActionType::SaveMaterial
                                  : ActionType::ApplyMaterial,
               0, 0, m.texture};
      for (auto x : m.color)
        a.values.push_back(x);
      a.values.push_back(m.metallic);
      a.values.push_back(m.roughness);
      a.extra = utf8(text(item(4, MaterialOutput)));
      queue(std::move(a));
      return true;
    }
    if (id == PlayMotion) {
      queue({ActionType::PlayMotion});
      return true;
    }
    if (id == SeekMotion) {
      double t = number(item(5, SeekTime));
      if (t < 0 || t > 3600)
        throw std::invalid_argument("时间须为 0..3600 秒");
      queue({ActionType::SeekMotion, t});
      return true;
    }
    if (id == PutKey || id == DeleteKey) {
      auto bone = SendMessageW(item(5, BoneList), CB_GETCURSEL, 0, 0);
      if (bone < 0)
        throw std::invalid_argument("请先加载 MMD 模型并选择骨骼");
      Action a{id == PutKey ? ActionType::PutKey : ActionType::DeleteKey,
               number(item(5, SeekTime)), double(bone)};
      a.values = {number(item(5, RotateX)), number(item(5, RotateY)),
                  number(item(5, RotateZ)), number(item(5, MotionDuration))};
      queue(std::move(a));
      return true;
    }
    if (id == BoneTimelineKey) {
      // The same X/Y/Z, but as a 骨骼 track on the timeline: eased and exposed like every other.
      if (!timelineView)
        throw std::runtime_error("时间轴不可用");
      auto bone = SendMessageW(item(5, BoneList), CB_GETCURSEL, 0, 0);
      if (bone < 0)
        throw std::invalid_argument("请先加载 MMD 模型并选择骨骼");
      Action a{ActionType::AnimeKey, double(timelineView->frame()), 0, "bone:" + std::to_string(bone)};
      a.values = {number(item(5, RotateX)), number(item(5, RotateY)), number(item(5, RotateZ))};
      queue(std::move(a));
      return true;
    }
    if (id == SaveMotion) {
      queue({ActionType::SaveMotion, number(item(5, MotionDuration)), 0,
             utf8(text(item(5, MotionOutput)))});
      return true;
    }
    if (id == ApplyParticles) {
      Action a{ActionType::ApplyParticles,
               double(SendMessageW(item(6, ParticleEnabled), BM_GETCHECK, 0,
                                   0) == BST_CHECKED),
               0};
      a.values = {number(item(6, ParticleRate)),
                  number(item(6, ParticleGravity)),
                  number(item(6, ParticleBounce)),
                  number(item(6, ParticleX)),
                  number(item(6, ParticleY)),
                  number(item(6, ParticleZ)),
                  double(SendMessageW(item(6, ParticleSmoke), BM_GETCHECK, 0,
                                      0) == BST_CHECKED)};
      if (a.values[0] < 0 || a.values[0] > 20000 ||
          std::floor(a.values[0]) != a.values[0])
        throw std::invalid_argument("发射率须为 0..20000 的整数");
      queue(std::move(a));
      return true;
    }
    if (id == ResetParticles) {
      queue({ActionType::ResetParticles});
      return true;
    }
    if (id == EnablePlugin || id == DisablePlugin) {
      auto i = SendMessageW(item(8, PluginList), LB_GETCURSEL, 0, 0);
      if (i < 0 || size_t(i) >= content.plugins.size())
        throw std::invalid_argument("请先选择插件");
      queue({id == EnablePlugin ? ActionType::EnablePlugin
                                : ActionType::DisablePlugin,
             double(i)});
      return true;
    }
    if (id == InstallPlugin) {
      queue({ActionType::InstallPlugin, 0, 0, utf8(text(item(8, PluginPath)))});
      return true;
    }
    if (id == AddPlugin) {
      if (browse(8, PluginPath))
        queue({ActionType::InstallPlugin, 0, 0, utf8(text(item(8, PluginPath)))});
      return true;
    }
    if (id == RemovePluginButton) {
      auto i = SendMessageW(item(8, PluginList), LB_GETCURSEL, 0, 0);
      if (i < 0 || size_t(i) >= content.plugins.size())
        throw std::invalid_argument("请先在列表中选择要移除的插件");
      auto &plugin = content.plugins[size_t(i)];
      if (plugin.kind == "particles" || plugin.kind == "editor")
        throw std::invalid_argument("内置模块不能移除，可以停用");
      auto question = L"移除插件「" + wide(plugin.name) + L"」？\n\n" +
                      (plugin.global ? std::wstring(L"会从引擎插件文件夹删除，所有项目都不再列出它")
                                     : std::wstring(L"会删除本项目 Plugins 文件夹里的这份副本")) +
                      L"；你最初安装时选的原文件不受影响。";
      if (MessageBoxW(hwnd, question.c_str(), L"移除插件", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES)
        queue({ActionType::RemovePlugin, double(i)});
      return true;
    }
    return false;
  }

  void show() {
    create();
    if (!hidden)
      ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    layoutSuite();
  }
  const wchar_t *pageName(unsigned i) const {
    // RollingAnime has no game: its world page keeps music, time, view and 2.5D.
    if (anime && i == 0)
      return L"世界 / 音乐";
    if (anime && i == 7)
      return L"项目文件";
    const wchar_t *names[]{L"世界 / 游玩", L"流式资源", L"联机",
                           L"资产导入",    L"材质",     L"动作",
                           L"粒子",        L"文件 / 导出", L"插件",
                           L"对象 / 套装", L"渲染光谱", L"光源",
                           L"DPFMS 光学"};
    return names[i];
  }
  void layout() {
    if (!hwnd)
      return;
    RECT r{};
    GetClientRect(hwnd, &r);
    const int nav = px(112);
    int top = 0, bottom = r.bottom;
    if (!suite) {
      // Floating tool window: it carries its own project row and feedback.
      MoveWindow(summary, px(12), px(6), int(r.right) - px(24), px(40), TRUE);
      const int widths[]{82, 82, 76, 98};
      const unsigned ids[]{OpenProject, SaveProject, SaveProjectAs,
                           RegisterProject};
      int x = int(r.right) - px(10);
      for (int i = 3; i >= 0; --i) {
        x -= px(widths[i]);
        MoveWindow(GetDlgItem(hwnd, int(ids[i])), x, px(50), px(widths[i]),
                   px(28), TRUE);
        x -= px(4);
      }
      MoveWindow(GetDlgItem(hwnd, ProjectFile), px(10), px(51),
                 std::max(px(40), x - px(10)), px(26), TRUE);
      top = px(86);
      bottom = std::max(top, bottom - px(44));
      MoveWindow(feedbackLabel, px(12), bottom + px(4), int(r.right) - px(24),
                 px(36), TRUE);
    }
    std::vector<unsigned> groups[]{
        {9, 11, 0}, {3, 4, 5, 6}, {10, 12}, {7, 8, 1, 2}};
    if (anime) { // streaming and network are game features
      groups[3] = {7, 8};
      for (unsigned i : {1u, 2u})
        ShowWindow(tabs[i], SW_HIDE);
    }
    int y = top + px(4);
    for (unsigned g = 0; g < 4; ++g) {
      MoveWindow(navHeadings[g], 0, y, nav, px(26), TRUE);
      y += px(26);
      for (auto i : groups[g]) {
        ShowWindow(tabs[i], navCollapsed[g] ? SW_HIDE : SW_SHOW);
        if (navCollapsed[g])
          continue;
        MoveWindow(tabs[i], 0, y, nav, px(28), TRUE);
        y += px(28);
      }
      y += px(4);
    }
    int head = px(34), width = std::max(px(120), int(r.right) - nav);
    MoveWindow(title, nav + px(10), top + px(6), width - px(20), px(26), TRUE);
    for (unsigned i = 0; i < panels.size(); ++i)
      if (panels[i].hwnd) {
        MoveWindow(panels[i].hwnd, nav, top + head, width,
                   std::max(1, bottom - top - head), TRUE);
        layoutPanel(i);
      }
    RedrawWindow(hwnd, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
  }

  static HMENU primitiveMenu() {
    auto menu = CreatePopupMenu();
    for (unsigned i = 0; i < editor::primitiveNames.size(); ++i)
      AppendMenuW(menu, MF_STRING, AddPrimitiveFirst + i,
                  wide(editor::primitiveNames[i].label).c_str());
    return menu;
  }
  HMENU languageMenu() {
    auto m = CreatePopupMenu();
    const wchar_t *names[]{L"中文", L"English", L"日本語"};
    for (unsigned i = 0; i < 3; ++i)
      AppendMenuW(m, MF_STRING, MenuLanguageFirst + i, i == 0 ? tr(names[0]) : names[i]);
    CheckMenuRadioItem(m, MenuLanguageFirst, MenuLanguageLast, MenuLanguageFirst + unsigned(language()), MF_BYCOMMAND);
    return m;
  }
  // RollingAnime: file, edit, animation, window, language and help.
  HMENU animeMenu() {
    auto menu = CreateMenu();
    auto item = [](HMENU m, unsigned id, const wchar_t *zh) { AppendMenuW(m, MF_STRING, id, tr(zh)); };
    auto line = [](HMENU m) { AppendMenuW(m, MF_SEPARATOR, 0, nullptr); };
    auto popup = [](HMENU parent, HMENU child, const wchar_t *zh) {
      AppendMenuW(parent, MF_POPUP, reinterpret_cast<UINT_PTR>(child), tr(zh));
    };
    auto file = CreatePopupMenu();
    item(file, NewProject, L"新建项目…");
    item(file, OpenProject, L"打开项目…\tCtrl+O");
    item(file, SaveProject, L"保存项目\tCtrl+S");
    item(file, SaveProjectAs, L"另存为…\tCtrl+Shift+S");
    line(file);
    item(file, MenuImport, L"导入资产…");
    item(file, MenuCelImport, L"导入图片到当前层…");
    auto exports = CreatePopupMenu();
    item(exports, TlExportVideo, L"导出视频…");
    item(exports, TlExportSheet, L"导出律表…");
    popup(file, exports, L"导出");
    line(file);
    item(file, RegisterProject, L"关联 .raeproj 扩展名");
    line(file);
    item(file, MenuExit, L"退出");
    popup(menu, file, L"文件");
    auto edit = CreatePopupMenu();
    AppendMenuW(edit, MF_STRING | MF_GRAYED, UndoEdit, tr(L"撤销\tCtrl+Z"));
    AppendMenuW(edit, MF_STRING | MF_GRAYED, RedoEdit, tr(L"重做\tCtrl+Y"));
    line(edit);
    popup(edit, primitiveMenu(), L"添加基本体");
    item(edit, DeleteObjects, L"删除场景所选对象\tDel");
    line(edit);
    popup(edit, sceneryMenu(), L"背景和地板");
    popup(menu, edit, L"编辑");
    auto anim = CreatePopupMenu();
    item(anim, TlPlay, L"播放 / 停止");
    item(anim, TlFirst, L"第一帧");
    item(anim, TlLast, L"最后一帧");
    item(anim, TlPrevKey, L"上一个关键帧");
    item(anim, TlNextKey, L"下一个关键帧");
    line(anim);
    item(anim, TlKey, L"插入关键帧（所选对象）");
    item(anim, TlCameraKey, L"镜头关键帧");
    item(anim, TlLightKey, L"光源关键帧");
    item(anim, TlDeleteKey, L"删除关键帧");
    line(anim);
    for (auto [id, zh] : {std::pair{TlAutoKey, L"自动关键帧"}, {TlOnion, L"洋葱皮"}, {TlToon, L"卡通着色"},
                          {TlOutline, L"描边"}, {TlMode2D, L"2D 作画模式"}, {TlCelsOver, L"2D 叠在 3D 上"},
                          {TlLayers, L"分层导出（颜色 / 线条 / 赛璐璐层）"}})
      item(anim, id, zh);
    item(anim, TlPhotoKey, L"撮影关键帧（透过光 / 柔光 / 渐变）");
    item(anim, BoneTimelineKey, L"骨骼关键帧（动作面板选中的骨骼）");
    item(anim, TlActorTracks, L"演员轨道（三渲二角色）");
    line(anim);
    item(anim, TlMaterialApply, L"色指定→所选物件");
    item(anim, TlMaterialClear, L"清除物件色指定");
    popup(menu, anim, L"动画");
    auto view = CreatePopupMenu();
    for (unsigned i = 0; i < panels.size(); ++i)
      if (i != 1 && i != 2)
        AppendMenuW(view, MF_STRING, WorldTab + i, tr(pageName(i)));
    popup(menu, view, L"窗口");
    popup(menu, languageMenu(), L"语言");
    auto help = CreatePopupMenu();
    item(help, MenuSettings, L"打开引擎设定档文件夹");
    line(help);
    item(help, MenuAbout, L"关于 RollingAnime");
    popup(menu, help, L"帮助");
    return menu;
  }
  // Check marks of the animation menu follow the timeline dock's check boxes.
  void syncMenuChecks(HMENU m) {
    for (unsigned id : {TlAutoKey, TlOnion, TlToon, TlOutline, TlMode2D, TlLayers, TlCelsOver})
      if (auto box = suiteItem(id))
        CheckMenuItem(m, id, MF_BYCOMMAND | (SendMessageW(box, BM_GETCHECK, 0, 0) == BST_CHECKED ? MF_CHECKED : MF_UNCHECKED));
    for (unsigned i = 0; i < panels.size(); ++i)
      CheckMenuItem(m, WorldTab + i, MF_BYCOMMAND | (i == selected ? MF_CHECKED : MF_UNCHECKED));
  }
  HMENU studioMenu() {
    if (anime)
      return animeMenu();
    auto menu=CreateMenu();
    auto file=CreatePopupMenu();
    AppendMenuW(file,MF_STRING,NewProject,tr(L"新建项目…"));
    AppendMenuW(file,MF_STRING,OpenProject,tr(L"打开项目…\tCtrl+O"));
    AppendMenuW(file,MF_STRING,SaveProject,tr(L"保存项目\tCtrl+S"));
    AppendMenuW(file,MF_STRING,SaveProjectAs,tr(L"另存为…\tCtrl+Shift+S"));
    AppendMenuW(file,MF_SEPARATOR,0,nullptr);
    AppendMenuW(file,MF_STRING,MenuExport,tr(L"导出游戏…"));
    AppendMenuW(file,MF_STRING,MenuCharacter,tr(L"导出角色…"));
    AppendMenuW(file,MF_STRING,RegisterProject,tr(L"关联 .rmeproj 扩展名"));
    AppendMenuW(file,MF_SEPARATOR,0,nullptr);
    AppendMenuW(file,MF_STRING,MenuExit,tr(L"退出"));
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(file),tr(L"文件"));
    auto edit=CreatePopupMenu();
    AppendMenuW(edit,MF_STRING|MF_GRAYED,UndoEdit,tr(L"撤销\tCtrl+Z"));
    AppendMenuW(edit,MF_STRING|MF_GRAYED,RedoEdit,tr(L"重做\tCtrl+Y"));
    AppendMenuW(edit,MF_SEPARATOR,0,nullptr);
    AppendMenuW(edit,MF_POPUP,reinterpret_cast<UINT_PTR>(primitiveMenu()),tr(L"添加基本体"));
    AppendMenuW(edit,MF_STRING,MenuImport,tr(L"导入资产…"));
    AppendMenuW(edit,MF_STRING,DeleteObjects,tr(L"删除场景所选对象\tDel"));
    AppendMenuW(edit,MF_SEPARATOR,0,nullptr);
    AppendMenuW(edit,MF_POPUP,reinterpret_cast<UINT_PTR>(sceneryMenu()),tr(L"背景和地板"));
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(edit),tr(L"编辑"));
    auto view=CreatePopupMenu();
    for(unsigned i=0;i<panels.size();++i)AppendMenuW(view,MF_STRING,WorldTab+i,tr(pageName(i)));
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(view),tr(L"工具面板"));
    auto run=CreatePopupMenu();
    AppendMenuW(run,MF_STRING,TogglePlay,tr(L"开始 / 停止游玩\tF4"));
    AppendMenuW(run,MF_STRING,MenuScript,tr(L"C# 脚本编辑器"));
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(run),tr(L"运行"));
    auto help=CreatePopupMenu();AppendMenuW(help,MF_STRING,MenuSettings,tr(L"打开引擎设定档文件夹"));AppendMenuW(help,MF_SEPARATOR,0,nullptr);AppendMenuW(help,MF_STRING,MenuAbout,tr(anime?L"关于 RollingAnime":L"关于 RME Studio"));
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(languageMenu()),tr(L"语言"));
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(help),tr(L"帮助"));
    return menu;
  }
  void select(unsigned index) {
    selected = index;
    if (index < panels.size() && navCollapsed[navGroupOf(index)] && hwnd) {
      navCollapsed[navGroupOf(index)] = false;
      layout();
    }
    set(title, pageName(index));
    for (auto t : tabs)
      InvalidateRect(t, nullptr, TRUE);
    set(suiteItem(ToggleDocks), L"收起面板 (F8)");
    if(suite) {ShowWindow(hwnd,SW_SHOW);layoutSuite();for(unsigned i=0;i<panels.size();++i)CheckMenuItem(GetMenu(suite),WorldTab+i,MF_BYCOMMAND|(i==index?MF_CHECKED:MF_UNCHECKED));}
    for (unsigned i = 0; i < panels.size(); ++i)
      if (panels[i].hwnd)
        ShowWindow(panels[i].hwnd, i == index ? SW_SHOW : SW_HIDE);
  }
  void queue(Action action) {
    actions.push_back(std::move(action));
    ++queued;
  }
  void feedback(const std::string &message, bool failed = false) {
    if (!feedbackLabel) return;
    std::wstring converted;
    try { converted = wide(message); }
    catch (const std::invalid_argument &) {
      // Windows filesystem/system exceptions may contain the active ANSI code page.
      int count=MultiByteToWideChar(CP_ACP,0,message.data(),int(message.size()),nullptr,0);
      converted.assign(size_t(count),L'\0');
      if(count)MultiByteToWideChar(CP_ACP,0,message.data(),int(message.size()),converted.data(),count);
    }
    feedbackError = failed;
    set(feedbackLabel, converted);
    set(suiteItem(StatusText), converted.substr(0, converted.find_first_of(L"\r\n")));
    logOutput(converted);
  }
  void command(unsigned id, unsigned notification) {
    if(id==MenuExit){queue({ActionType::CloseEditor});return;}
    if(id>=MenuLanguageFirst&&id<=MenuLanguageLast){language(Language(id-MenuLanguageFirst));applyLanguage();return;}
    if(id==MenuCelImport){if(!celCanvas||!canvas2d){feedback(utf8(tr(L"请先打开「2D 作画」模式")),true);return;}SendMessageW(celCanvas->hwnd(),WM_COMMAND,MAKEWPARAM(CvImport,BN_CLICKED),0);return;}
    if(id==MenuExport){select(7);return;}
    if(id==MenuCharacter){openCharacterExport();return;}
    if(id==MenuSceneColorReset){queue({ActionType::SetBackground,-1});return;}
    if(id==MenuSceneColor||id==MenuFloorColor){pickScenery(id==MenuFloorColor);return;}
    if(id==MenuSceneImage||id==MenuFloorImage){pickSceneryImage(id==MenuFloorImage);return;}
    if(id==MenuScript){queue({ActionType::ShowScriptEditor});return;}
    if(id==MenuAbout){if(anime)MessageBoxW(suite?suite:hwnd,tr(L"RollingAnime\n基于 RollingMesh Engine\n关键帧动画、3D 动漫（卡通着色与描边）、2.5D 动画、MMD 动作与表情、视频与律表导出"),tr(L"关于 RollingAnime"),MB_OK);else MessageBoxW(suite?suite:hwnd,tr(L"RME Studio\nRollingMesh Engine\n场景、资产、动画、光照、脚本、游玩与游戏导出"),tr(L"关于 RME Studio"),MB_OK);return;}
    if(id==MenuImport){select(3);command(BrowseAsset,BN_CLICKED);return;}
    if(id==MenuSettings){try{auto folder=wide(editor::EngineSettings::folder());ShellExecuteW(suite?suite:hwnd,L"open",folder.c_str(),nullptr,nullptr,SW_SHOWNORMAL);}catch(const std::exception&e){feedback(e.what(),true);}return;}
    if(id==NewProject){if(playing){feedback("请先停止游玩，再新建项目");return;}auto path=projectDialog(true);if(!path.empty())queue({ActionType::NewProject,0,0,path});return;}
    if(id==DeleteObjects){if(playing){feedback("请先停止游玩，再删除对象");return;}if(content.selection.empty()){feedback("请先选择场景对象");return;}Action a{ActionType::DeleteObjects};for(auto objectId:content.selection)a.values.push_back(double(objectId));queue(std::move(a));return;}
    if(id==ExportTarget&&notification==CBN_SELCHANGE){exportAvailability();return;}
    if (spectrumEditChanged(id, notification))
      return;
    try {
      if (menuCommand(id, notification))
        return;
    } catch (const std::exception &e) {
      feedback(e.what(), true);
      return;
    }
    try {
      if (notification == BN_CLICKED && projectCommand(id))
        return;
    } catch (const std::exception &e) {
      feedback(e.what(), true);
      return;
    }
    try {
      if (placementCommand(id, notification))
        return;
    } catch (const std::exception &e) {
      feedback(e.what(), true);
      return;
    }
    if (id == LightList && notification == LBN_SELCHANGE) {
      populateLight();
      return;
    }
    if (id == KeyList && notification == LBN_DBLCLK) {
      auto i = SendMessageW(item(5, KeyList), LB_GETCURSEL, 0, 0);
      if (i >= 0 && size_t(i) < content.keys.size()) {
        auto &k = content.keys[size_t(i)];
        set(item(5, SeekTime), decimal(k.time));
        SendMessageW(item(5, BoneList), CB_SETCURSEL, k.bone, 0);
        for (unsigned j = 0; j < 3; ++j)
          set(item(5, RotateX + j), decimal(k.euler[j]));
        queue({ActionType::SeekMotion, k.time});
      }
      return;
    }
    if (id == UseAsCharacter) {
      auto index = SendMessageW(item(3, AssetList), LB_GETCURSEL, 0, 0);
      if (index < 0 || size_t(index) >= content.assets.size())
        feedback("请先选择人物模型", true);
      else if (content.assets[size_t(index)].kind != "model")
        feedback("请选择模型类素材作为人物", true);
      else
        replaceCharacter(content.assets[size_t(index)].source);
      return;
    }
    if (id == DefaultCharacter) {
      replaceCharacter("");
      return;
    }
    if (id >= AddPrimitiveFirst && id <= AddPrimitiveLast) {
      queue({ActionType::AddPrimitive, double(id - AddPrimitiveFirst)});
      return;
    }
    if ((id == UndoEdit || id == RedoEdit) && celCanvas) {
      stepHistory(id == RedoEdit);
      return;
    }
    if (id == UndoEdit || id == RedoEdit) {
      queue({id == UndoEdit ? ActionType::Undo : ActionType::Redo});
      return;
    }
    if (id == AssetList && notification == LBN_SELCHANGE) {
      populateDockAssets();
      announceAsset();
      return;
    }
    if (id == AssetList && notification == LBN_DBLCLK) {
      command(LoadAsset, BN_CLICKED);
      return;
    }
    if (notification != BN_CLICKED)
      return;
    if (id >= WorldTab && id <= MediumTab) {
      select(id - WorldTab);
      return;
    }
    if (id >= NavGroupFirst && id <= NavGroupLast) {
      auto g = id - NavGroupFirst;
      navCollapsed[g] = !navCollapsed[g];
      layout();
      std::cout << "[gui-nav] group=" << g << " collapsed=" << navCollapsed[g] << std::endl;
      return;
    }
    try {
      if (opticalCommand(id, notification))
        return;
      if (spectrumCommand(id))
        return;
      if (editorCommand(id))
        return;
      if (id == ScaleApply || id == Pause) {
        if (!status.clockEditable) {
          feedback("时间由服务器控制");
          return;
        }
        double scale = id == Pause ? (status.scale == 0 ? previousScale : 0)
                                   : number(item(0, ScaleEdit));
        if (scale < 0 || scale > 8)
          throw std::invalid_argument("倍率范围为 0–8");
        queue({ActionType::TimeScale, scale});
      } else if (id == CameraReset)
        queue({ActionType::ResetCamera});
      else if (id == Preview)
        queue({ActionType::TogglePreview});
      else if (id == RangeApply) {
        if (!status.streaming)
          throw std::invalid_argument("请先使用 --stream 启动");
        double load = number(item(1, LoadRadius)),
               unload = number(item(1, UnloadRadius));
        if (load <= 0 || unload < load || unload > 100000)
          throw std::invalid_argument("半径须满足 0 < 加载 ≤ 卸载 ≤ 100000");
        queue({ActionType::StreamRange, load, unload});
      } else if (id == Join || id == Host) {
        if (!status.canStart)
          throw std::invalid_argument("请先断开当前连接");
        auto value = utf8(text(item(2, Address)));
        if (value.empty())
          throw std::invalid_argument("请输入服务器地址");
        queue({id == Join ? ActionType::Join : ActionType::Host, 0, 0, value});
      } else if (id == Leave && status.canLeave)
        queue({ActionType::Leave});
    } catch (const std::exception &e) {
      feedback(e.what(), true);
    }
  }
  void refresh(bool force = false) {
    if (!hwnd)
      return;
    if (!force && lastRefresh >= 0 && status.real - lastRefresh < .1)
      return;
    lastRefresh = status.real;
    set(summary, wide("RME / " + status.backend + " · FPS " +
                      std::to_string(int(std::lround(status.fps))) + "\n" +
                      status.device));
    std::wostringstream rate;
    rate << std::fixed << std::setprecision(0) << L"FPS " << status.fps
         << std::setprecision(1) << L" · " << status.frameMs << tr(L" ms · 最慢 ")
         << status.worstMs;
    set(suiteItem(FpsText), rate.str());
    set(suiteItem(DeviceText), wide(status.backend + " · " + status.device));
    set(suiteItem(Pause), status.scale == 0 ? L"继续世界" : L"暂停世界");
    EnableWindow(suiteItem(Pause), status.clockEditable);
    std::wostringstream world;
    world << std::fixed << std::setprecision(3) << tr(L"世界时间  ") << status.world
          << tr(L" s\n运行时间  ") << status.real << tr(L" s\n逻辑 tick  ")
          << status.tick << tr(L"\n跳过模拟步  ") << status.dropped
          << tr(L"\n当前倍率  ") << status.scale << L"×";
    set(item(0, WorldStatus), world.str());
    for (unsigned id : {ScaleEdit, ScaleApply, Pause})
      EnableWindow(item(0, id), status.clockEditable);
    set(item(0, Pause), status.scale == 0 ? L"继续世界" : L"暂停世界");
    if (status.scale > 0)
      previousScale = status.scale;
    if (!initialized ||
        (observedScale != status.scale && GetFocus() != item(0, ScaleEdit)))
      set(item(0, ScaleEdit), decimal(status.scale));
    observedScale = status.scale;
    std::wostringstream stream;
    stream << L"流式加载  " << (status.streaming ? L"已开启" : L"未开启")
           << L"\n驻留资产  " << status.resident << L"\n排队／读取／待上传  "
           << status.queued << L" / " << status.loading << L" / "
           << status.ready << L"\n加载失败  " << status.failed
           << L"\n逻辑驻留／预算  " << std::fixed << std::setprecision(1)
           << double(status.residentBytes) / 1048576 << L" / "
           << double(status.budgetBytes) / 1048576 << L" MiB";
    set(item(1, StreamStatus), stream.str());
    for (unsigned id : {LoadRadius, UnloadRadius, RangeApply})
      EnableWindow(item(1, id), status.streaming);
    if (!initialized || (observedLoad != status.loadRadius &&
                         GetFocus() != item(1, LoadRadius)))
      set(item(1, LoadRadius), decimal(status.loadRadius));
    if (!initialized || (observedUnload != status.unloadRadius &&
                         GetFocus() != item(1, UnloadRadius)))
      set(item(1, UnloadRadius), decimal(status.unloadRadius));
    observedLoad = status.loadRadius;
    observedUnload = status.unloadRadius;
    std::wostringstream network;
    network << wide(status.network) << L"\n本机玩家 ID  " << status.localId
            << L"\n当前玩家数  " << status.players << L"\n校时 RTT  "
            << std::fixed << std::setprecision(2) << status.rtt * 1000
            << L" ms";
    set(item(2, NetworkStatus), network.str());
    EnableWindow(item(2, Join), status.canStart);
    EnableWindow(item(2, Host), status.canStart);
    EnableWindow(item(2, Leave), status.canLeave);
    if (!initialized ||
        (previousAddress != status.address && GetFocus() != item(2, Address)))
      set(item(2, Address), wide(status.address));
    previousAddress = status.address;
    set(item(5, MotionStatus),
        tr(L"模型: ") + wide(status.model) + tr(L"\n时间 ") +
            std::to_wstring(status.motionTime) + L" / " + std::to_wstring(status.motionDuration) + L" s");
    set(item(5, PlayMotion), status.motionPlaying ? L"暂停动作" : L"播放动作");
    if (observedDuration != status.motionDuration &&
        GetFocus() != item(5, MotionDuration))
      set(item(5, MotionDuration), decimal(status.motionDuration));
    observedDuration = status.motionDuration;
    updatingTimeline = true;
    SendMessageW(item(5, MotionTimeline), TBM_SETPOS, TRUE,
                 LPARAM(status.motionDuration > 0
                            ? status.motionTime / status.motionDuration * 1000
                            : 0));
    updatingTimeline = false;
    set(item(6, ParticleStatus),
        wide(std::string("GPU Sparks: ") +
             (status.particles ? "运行中" : "未启用") + " / ticks " +
             std::to_string(status.particleTicks)));
    set(item(8, PluginStatus), wide(status.pluginState));
    initialized = true;
  }
};
Window::Window(void *owner, Options o, bool hidden)
    : impl(std::make_unique<Impl>(owner, o, hidden)) {}
Window::~Window() = default;
bool Window::message(void *p) {
  auto &m = *static_cast<MSG *>(p);
  if (impl->characterExport && impl->characterExport->message(m))
    return true;
  if (impl->hwnd && m.message == WM_KEYDOWN && m.wParam == VK_RETURN &&
      GetParent(m.hwnd) == impl->panels[10].hwnd) {
    auto id = unsigned(GetDlgCtrlID(m.hwnd));
    if (id >= SpectrumBlend && id <= PaletteLight) {
      impl->command(ApplySpectrum, BN_CLICKED);
      return true;
    }
  }
  if (impl->dragActive && m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE) {
    impl->cancelDrag();
    return true;
  }
  bool own = m.hwnd == impl->owner || m.hwnd == impl->hwnd ||
             m.hwnd == impl->suite ||
             (impl->hwnd && IsChild(impl->hwnd, m.hwnd)) ||
             (impl->suite && IsChild(impl->suite, m.hwnd));
  if(impl->hwnd && own && m.message==WM_KEYDOWN && m.wParam==VK_DELETE && !(m.lParam&(1ll<<30))) {
    if(m.hwnd==impl->item(3,AssetList)){impl->command(DeleteAsset,BN_CLICKED);return true;}
    if(impl->suite&&m.hwnd==impl->suiteItem(DockAssetList)){if(impl->chooseDockAsset())impl->command(DeleteAsset,BN_CLICKED);return true;}
    if(m.hwnd==impl->owner||m.hwnd==impl->item(9,ObjectList)||(impl->suite&&m.hwnd==impl->suiteItem(HierarchyList))){impl->command(DeleteObjects,BN_CLICKED);return true;}
  }
  if(impl->hwnd && own && !impl->anime && m.message==WM_KEYDOWN && m.wParam==VK_F4 && !(m.lParam&(1ll<<30))){impl->command(TogglePlay,BN_CLICKED);return true;}
  if (impl->hwnd && own && m.message == WM_KEYDOWN &&
      (GetKeyState(VK_CONTROL) & 0x8000) && !(m.lParam & (1ll << 30))) {
    if (m.wParam == 'S') {
      if (!(GetKeyState(VK_SHIFT) & 0x8000) && !impl->projectFile.empty())
        impl->queue({ActionType::SaveProject, 0, 0, impl->projectFile});
      else
        impl->command((GetKeyState(VK_SHIFT) & 0x8000) ? SaveProjectAs
                                                       : SaveProject,
                      BN_CLICKED);
      return true;
    }
    // Text fields keep their own character-level undo.
    if ((m.wParam == 'Z' || m.wParam == 'Y') &&
        !Impl::ofClass(m.hwnd, L"Edit")) {
      bool redo = m.wParam == 'Y' || (GetKeyState(VK_SHIFT) & 0x8000);
      impl->command(redo ? RedoEdit : UndoEdit, BN_CLICKED);
      return true;
    }
    if (m.wParam == 'O') {
      auto path = impl->projectDialog(false);
      if (!path.empty())
        impl->queue({ActionType::OpenProject, 0, 0, path});
      return true;
    }
  }
  if (m.message == WM_KEYDOWN && m.wParam == VK_F8 &&
      !(m.lParam & (1ll << 30))) {
    toggle();
    return true;
  }
  if (!impl->hwnd || !IsWindowVisible(impl->hwnd) ||
      (m.hwnd != impl->hwnd && !IsChild(impl->hwnd, m.hwnd)))
    return false;
  bool tab = m.message == WM_KEYDOWN && m.wParam == VK_TAB;
  bool handled = IsDialogMessageW(impl->hwnd, &m);
  if (tab)
    impl->revealFocus();
  return handled;
}
void Window::update(const Status &s) {
  if (impl->error) {
    auto error = impl->error;
    impl->error = nullptr;
    std::rethrow_exception(error);
  }
  bool force = impl->status.backend.empty() ||
               impl->status.clockEditable != s.clockEditable ||
               impl->status.streaming != s.streaming ||
               impl->status.scale != s.scale ||
               impl->status.loadRadius != s.loadRadius ||
               impl->status.unloadRadius != s.unloadRadius;
  impl->status = s;
  impl->refresh(force);
}
std::vector<Action> Window::takeActions() {
  std::vector<Action> out;
  out.swap(impl->actions);
  return out;
}
void Window::content(const Content &c) {
  impl->content = c;
  impl->populate();
}
void Window::lighting(const rs::Lighting &s) { impl->setLighting(s); }
void Window::medium(const rs::Medium &s) { impl->setMedium(s); }
void Window::spectrum(const rs::State &s) { impl->setSpectrum(s); }
void Window::material(const editor::Material &m) {
  for (unsigned i = 0; i < 3; ++i)
    set(impl->item(4, ColorR + i), decimal(m.color[i]));
  set(impl->item(4, Metallic), decimal(m.metallic));
  set(impl->item(4, Roughness), decimal(m.roughness));
  set(impl->item(4, TexturePath), wide(m.texture));
}
void Window::projectInformation(const std::string &file, bool dirty) {
  bool changed = impl->projectFile != file;
  if (!changed && impl->projectDirty == dirty)
    return;
  impl->projectFile = file;
  impl->projectDirty = dirty;
  if (changed && impl->hwnd)
    set(GetDlgItem(impl->hwnd, ProjectFile), wide(file));
  auto title =
      wide(std::string(impl->anime ? "RollingAnime — " : "RME Studio — ") +
           (file.empty() ? "未保存项目"
                         : editor::utf8(editor::fromUtf8(file).filename())) +
           (dirty ? " *" : ""));
  if (impl->suite)
    set(impl->suite, title);
}
void Window::gameplay(const std::string& character,const std::string& assembly,const std::array<int,3>& clips){
  set(impl->item(0,CharacterPath),wide(character));set(impl->item(0,GameplayAssembly),wide(assembly));
  for(unsigned i=0;i<3;++i)set(impl->item(0,IdleClip+i),std::to_wstring(clips[i]));
}
void Window::exportBusy(bool busy){impl->exportRunning=busy;impl->exportAvailability();for(auto id:{ExportTarget,ExportOutput,BrowseExport,ExportName,ExportArchive})EnableWindow(impl->item(7,id),!busy);}
void Window::playState(bool playing){
  bool started=playing&&!impl->playing;
  impl->playing=playing;
  // Every way of starting play hands the keyboard to the viewport.
  if(started&&impl->hwnd&&IsWindowVisible(impl->owner)){
    auto root=GetAncestor(impl->owner,GA_ROOT),front=GetForegroundWindow();
    if(front!=root&&front==impl->hwnd)SetForegroundWindow(root);
    SetFocus(impl->owner);
  }
  EnableWindow(impl->item(3,DeleteAsset),!playing);EnableWindow(impl->item(3,DeleteAssetInstances),!playing);EnableWindow(impl->item(9,DeleteObjects),!playing);
  if(impl->suite){auto menu=GetMenu(impl->suite);for(auto id:{DeleteObjects,NewProject})EnableMenuItem(menu,id,MF_BYCOMMAND|(playing?MF_GRAYED:MF_ENABLED));DrawMenuBar(impl->suite);}
  set(impl->suiteItem(TogglePlay),playing?L"■ 停止 (F4)":L"▶ 游玩 (F4)");
  EnableWindow(impl->suiteItem(DockDelete),!playing);
  EnableWindow(impl->suiteItem(AddObject),!playing);
  EnableWindow(impl->suiteItem(UseAsCharacter),!playing);EnableWindow(impl->item(3,UseAsCharacter),!playing);
  impl->updateHistory();
  set(impl->item(0,TogglePlay),playing?L"停止并恢复编辑 (F4)":L"开始游玩 (F4)");
  for(auto id:{CharacterPath,GameplayAssembly,IdleClip,WalkClip,RunClip,ApplyGameplay,BrowseCharacter,BrowseGameplay,DefaultCharacter,AvgEnabled,AvgScript,BrowseAvg,NewAvg})EnableWindow(impl->item(0,id),!playing);
}
void Window::history(const std::string &undo, const std::string &redo, uint64_t serial) {
  if (impl->undoLabel == undo && impl->redoLabel == redo && serial <= impl->projectSerial)
    return;
  impl->undoLabel = undo;
  impl->redoLabel = redo;
  impl->projectHistory(serial);
  impl->updateHistory();
}
void Window::pickAsset(const std::string &source) { impl->pickAsset(source); }
void Window::hint(const std::string &s) { impl->hint(s); }
void Window::avg(const std::string &script, bool enabled) {
  set(impl->item(0, AvgScript), wide(script));
  SendMessageW(impl->item(0, AvgEnabled), BM_SETCHECK, enabled ? BST_CHECKED : BST_UNCHECKED, 0);
}
void Window::scenery(const editor::Scenery &s) { impl->scenery = s; }
void Window::audio(const editor::ProjectAudio &a) {
  set(impl->item(0, BgmPath), wide(a.bgm));
  set(impl->item(0, AmbientPath), wide(a.ambient));
  set(impl->item(0, JumpSound), wide(a.jump));
  set(impl->item(0, StepSound), wide(a.footstep));
  set(impl->item(0, MenuSound), wide(a.menu));
  auto put = [&](unsigned id, double v) { std::wostringstream s; s << v; set(impl->item(0, id), s.str()); };
  put(BgmVolume, a.bgmVolume);
  put(AmbientVolume, a.ambientVolume);
  put(EffectsVolume, a.effectsVolume);
  SendMessageW(impl->item(0, BgmLoop), BM_SETCHECK, a.bgmLoop ? BST_CHECKED : BST_UNCHECKED, 0);
}
void Window::timeline(const anime::Timeline &t, double frame, bool playing, const std::vector<std::string> &morphs) {
  auto &i = *impl;
  if (!i.timelineView)
    return;
  i.timelineView->timeline(t);
  i.timelineView->cursor(frame, playing);
  auto put = [&](unsigned id, const std::wstring &v) {
    if (GetFocus() != i.suiteItem(id))
      set(i.suiteItem(id), v);
  };
  put(TlFps, std::to_wstring(t.fps));
  put(TlLength, std::to_wstring(t.frames));
  std::wostringstream width;
  width << t.render.outlineWidth;
  put(TlOutlineWidth, width.str());
  SendMessageW(i.suiteItem(TlOnN), CB_SETCURSEL, WPARAM(std::clamp(t.onN, 1, 4) - 1), 0);
  SendMessageW(i.suiteItem(TlToon), BM_SETCHECK, t.render.toon ? BST_CHECKED : BST_UNCHECKED, 0);
  SendMessageW(i.suiteItem(TlOutline), BM_SETCHECK, t.render.outline ? BST_CHECKED : BST_UNCHECKED, 0);
  if (morphs != i.morphNames) {
    i.morphNames = morphs;
    auto box = i.suiteItem(TlMorph);
    SendMessageW(box, CB_RESETCONTENT, 0, 0);
    for (auto &m : morphs) {
      auto w = wide(m);
      SendMessageW(box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(w.c_str()));
    }
    if (!morphs.empty())
      SendMessageW(box, CB_SETCURSEL, 0, 0);
    EnableWindow(box, !morphs.empty());
    EnableWindow(i.suiteItem(TlMorphKey), !morphs.empty());
    EnableWindow(i.suiteItem(TlMorphWeight), !morphs.empty());
  }
  SendMessageW(i.suiteItem(TlOnion), BM_SETCHECK, t.onion.enabled ? BST_CHECKED : BST_UNCHECKED, 0);
  put(TlOnionSpacing, std::to_wstring(t.onion.spacing));
  put(TlExportWidth, std::to_wstring(t.exportWidth));
  put(TlExportHeight, std::to_wstring(t.exportHeight));
  SendMessageW(i.suiteItem(TlMode2D), BM_SETCHECK, t.mode2d ? BST_CHECKED : BST_UNCHECKED, 0);
  EnableWindow(i.suiteItem(TlOnion), !t.mode2d);
  auto &r = t.render;
  auto decimal = [](float v) {
    std::wostringstream s;
    s << std::setprecision(3) << v;
    return s.str();
  };
  auto hex = [](const std::array<float, 3> &c) {
    wchar_t s[16];
    swprintf(s, 16, L"#%02X%02X%02X", int(c[0] * 255 + .5f), int(c[1] * 255 + .5f), int(c[2] * 255 + .5f));
    return std::wstring(s);
  };
  i.lookShade = r.shadow;
  i.lookInk = r.ink;
  i.lookPara = r.paraColor;
  put(TlThreshold, decimal(r.threshold));
  put(TlHighlight, decimal(r.highlight));
  put(TlTrace, decimal(r.trace));
  put(TlTaper, decimal(r.taper));
  put(TlInner, decimal(r.inner));
  put(TlGlow, decimal(r.glow));
  put(TlDiffusion, decimal(r.diffusion));
  put(TlPara, decimal(r.para));
  put(TlAngle, decimal(r.paraAngle));
  // 画风: which ready-made look this is, or 自定义 once a value has been changed by hand.
  if (auto preset = rme::anime::matchStylePreset(r))
    SendMessageW(i.suiteItem(TlPreset), CB_SETCURSEL, WPARAM(*preset), 0);
  else
    SendMessageW(i.suiteItem(TlPreset), CB_SETCURSEL, WPARAM(rme::anime::stylePresetCount), 0);
  SetWindowTextW(i.suiteItem(TlShadeSwatch), hex(r.shadow).c_str());
  SetWindowTextW(i.suiteItem(TlInkSwatch), hex(r.ink).c_str());
  SetWindowTextW(i.suiteItem(TlParaSwatch), hex(r.paraColor).c_str());
  SendMessageW(i.suiteItem(TlLayers), BM_SETCHECK, t.exportLayers ? BST_CHECKED : BST_UNCHECKED, 0);
  SendMessageW(i.suiteItem(TlCelsOver), BM_SETCHECK, t.celsOver3d ? BST_CHECKED : BST_UNCHECKED, 0);
  EnableWindow(i.suiteItem(TlCelsOver), !t.mode2d);
  SendMessageW(i.suiteItem(TlCelsPhoto), BM_SETCHECK, t.celsInPhoto ? BST_CHECKED : BST_UNCHECKED, 0);
  EnableWindow(i.suiteItem(TlCelsPhoto), !t.mode2d && t.celsOver3d);
  if (i.celCanvas) {
    i.celCanvas->timeline(t);
    i.celCanvas->cursor(frame, playing);
  }
  if (t.mode2d != i.canvas2d) {
    i.canvas2d = t.mode2d;
    i.layoutSuite();
  }
  i.timelinePlaying = !playing; // force the play button caption
  i.timelineLabels(frame, playing);
}
void Window::cels(anime::CelStore *store) {
  if (impl->celCanvas)
    impl->celCanvas->store(store);
}
void Window::timelineCursor(double frame, bool playing) {
  auto &i = *impl;
  if (!i.timelineView)
    return;
  i.timelineView->cursor(frame, playing);
  if (i.celCanvas && i.canvas2d)
    i.celCanvas->cursor(frame, playing);
  i.timelineLabels(frame, playing);
}
void Window::stack(const stack::Options &o) {
  SendMessageW(impl->item(0, StackEnabled), BM_SETCHECK, o.enabled ? BST_CHECKED : BST_UNCHECKED, 0);
  SendMessageW(impl->item(0, StackSide), BM_SETCHECK, o.sideScroll ? BST_CHECKED : BST_UNCHECKED, 0);
  auto put = [&](unsigned id, double v) { std::wostringstream s; s << v; set(impl->item(0, id), s.str()); };
  put(StackVoxel, o.voxel);
  put(StackMaxSize, o.maxSize);
  put(StackShade, o.shade);
  put(StackPitch, o.pitchDegrees);
}
void Window::menus(const std::string &design) {
  try {
    impl->menuDraft = design.empty() ? avg::MenuDesign{} : avg::MenuDesign::parse(design, "");
  } catch (const std::exception &e) {
    impl->feedback(e.what(), true);
  }
  if (impl->hwnd)
    impl->menuToFields();
}
void Window::projectSaved(const std::string &file) {
  projectInformation(file, false);
  if (impl->hwnd)
    set(GetDlgItem(impl->hwnd, ProjectFile), wide(file));
  impl->feedback("项目已保存：" + file);
}
std::string Window::projectDialog(bool save) {
  return impl->projectDialog(save);
}
void Window::placementMode(bool enabled, float plane, float snap) {
  SendMessageW(impl->item(9, PlaceOnClick), BM_SETCHECK,
               enabled ? BST_CHECKED : BST_UNCHECKED, 0);
  set(impl->item(9, PlaneHeight), decimal(plane));
  set(impl->item(9, SnapStep), decimal(snap));
}
void Window::feedback(const std::string &s, bool error) {
  impl->feedback(s, error);
}
void Window::toggle() { impl->toggleDocks(); }
Layout Window::layout() const {
  auto l = impl->startLayout;
  if (!impl->suite || !IsWindow(impl->suite))
    return l;
  WINDOWPLACEMENT placement{sizeof(placement)};
  if (GetWindowPlacement(impl->suite, &placement)) {
    auto &r = placement.rcNormalPosition;
    l.window = {int(r.left), int(r.top), int(r.right - r.left), int(r.bottom - r.top)};
    l.maximized = placement.showCmd == SW_SHOWMAXIMIZED || IsZoomed(impl->suite);
  }
  l.panelsCollapsed = !(impl->hwnd && IsWindowVisible(impl->hwnd));
  l.panel = int(impl->selected);
  l.language = int(language());
  l.collapsedGroups = 0;
  for (unsigned g = 0; g < 4; ++g)
    l.collapsedGroups |= int(impl->navCollapsed[g]) << g;
  return l;
}
bool Window::created() const { return impl->registered; }
void *Window::nativeWindow() const { return impl->hwnd; }
size_t Window::length() const {
  return impl->registered ? impl->panels.size() : 0;
}
Frame Window::frame(size_t i) const {
  if (i >= length())
    throw std::out_of_range("GUI frame index");
  auto &f = impl->panels[i];
  return {f.name, f.hwnd, impl->hwnd, f.hwnd && bool(IsWindowVisible(f.hwnd))};
}
std::optional<Frame> Window::frame(std::string_view name) const {
  for (size_t i = 0; i < length(); ++i)
    if (name == impl->panels[i].name)
      return frame(i);
  return {};
}
void Window::report() const {
  std::cout << "[gui] frames=" << length() << " selected=" << impl->selected
            << " actions=" << impl->queued << " visible="
            << (impl->hwnd && IsWindowVisible(impl->hwnd) ? 1 : 0) << std::endl;
}
void registerProjectFiles(bool anime) {
  const wchar_t *ext = anime ? L".raeproj" : L".rmeproj", *progid = anime ? L"RollingAnime.Project" : L"RME.Project";
  std::wstring classes = L"Software\\Classes\\";
  wchar_t executable[32768]{};
  if (!GetModuleFileNameW(nullptr, executable, 32768))
    throw std::runtime_error("无法取得编辑器路径");
  auto put = [](const wchar_t *path, const wchar_t *name,
                const std::wstring &value) {
    HKEY key{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, path, 0, nullptr, 0, KEY_SET_VALUE,
                        nullptr, &key, nullptr) != ERROR_SUCCESS)
      throw std::runtime_error("无法登记项目文件关联");
    auto code = RegSetValueExW(key, name, 0, REG_SZ,
                               reinterpret_cast<const BYTE *>(value.c_str()),
                               DWORD((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    if (code != ERROR_SUCCESS)
      throw std::runtime_error("无法保存项目文件关联");
  };
  put((classes + progid).c_str(), nullptr, anime ? L"RollingAnime Project" : L"RME Engine Project");
  put((classes + progid + L"\\shell\\open\\command").c_str(), nullptr,
      L"\"" + std::wstring(executable) + L"\" --backend=d3d12 --gui \"%1\"");
  put((classes + progid + L"\\DefaultIcon").c_str(), nullptr, std::wstring(executable) + L",0");
  wchar_t current[256]{};
  DWORD size = sizeof(current);
  auto code = RegGetValueW(HKEY_CURRENT_USER, (classes + ext).c_str(),
                           nullptr, RRF_RT_REG_SZ, nullptr, current, &size);
  if (code == ERROR_FILE_NOT_FOUND || current[0] == 0 ||
      std::wstring(current) == progid)
    put((classes + ext).c_str(), nullptr, progid);
  HKEY key{};
  if (RegCreateKeyExW(
          HKEY_CURRENT_USER, (classes + ext + L"\\OpenWithProgids").c_str(), 0,
          nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
    RegSetValueExW(key, progid, 0, REG_NONE, nullptr, 0);
    RegCloseKey(key);
  }
  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}
} // namespace rme::gui
