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
#include "rme/platform/WindowsIcon.hpp"
#include "rme/editor/ProjectDocument.hpp"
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
void set(HWND h, const std::wstring &s) {
  if (h)
    SetWindowTextW(h, s.c_str());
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
  bool updatingTimeline = false;
  std::array<HWND, 13> tabs{};
  HWND suite = nullptr;
  bool integrated = true, playing = false;
  HFONT font = nullptr;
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
            if (selected && TreeView_GetItem(tree, &v) && v.lParam > 0 &&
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
          info->ptMinTrackSize = {900, 800};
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
  Impl(void *o, Options options, bool hide)
      : owner(static_cast<HWND>(o)), integrated(options.integrated),
        hidden(hide) {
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
      if (font)
        DeleteObject(font);
      throw;
    }
  }
  ~Impl() {
    if (IsWindow(owner))
      RemoveWindowSubclass(owner, closeOwner, reinterpret_cast<UINT_PTR>(this));
    if (suite && IsWindow(suite))
      DestroyWindow(suite);
    if (hwnd && IsWindow(hwnd))
      DestroyWindow(hwnd);
    if (font)
      DeleteObject(font);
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
    if (!font)
      font =
          CreateFontW(-16, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                      DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                      CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    RECT rect{};
    GetWindowRect(owner, &rect);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST),
                    &monitor);
    int x = std::clamp(
        int(rect.right) + 8, int(monitor.rcWork.left),
        std::max(int(monitor.rcWork.left), int(monitor.rcWork.right) - 980));
    int y = std::clamp(
        int(rect.top), int(monitor.rcWork.top),
        std::max(int(monitor.rcWork.top), int(monitor.rcWork.bottom) - 740));
    hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT, L"RME_Gui",
                           L"RME Editor — 项目工作台", WS_OVERLAPPEDWINDOW, x,
                           y, 980, 820, owner, nullptr,
                           GetModuleHandleW(nullptr), this);
    if (!hwnd)
      throw std::runtime_error("cannot create GUI window");
    rme::platform::setWindowIcon(hwnd);
    const wchar_t *labels[]{
        L"世界时间",    L"流式资源",          L"联机",
        L"Assets 资产", L"模型 / 材质",       L"动作编辑",
        L"粒子效果",    L"项目文件树",        L"Plugins 插件",
        L"选择 / 套装", L"渲染光谱 / 调色盘", L"光源 / 照明",
        L"DPFMS / 光学"};
    for (unsigned i = 0; i < panels.size(); ++i)
      tabs[i] = control(hwnd, L"BUTTON", labels[i], WorldTab + i,
                        12 + int(i) * 124, 12, 116, 30, WS_TABSTOP);
    summary = control(hwnd, L"STATIC", L"引擎准备中…", 0, 14, 52, 360, 42);
    control(hwnd, L"EDIT", L"", ProjectFile, 12, 58, 380, 28,
            WS_TABSTOP | ES_AUTOHSCROLL);
    SendMessageW(GetDlgItem(hwnd, ProjectFile), EM_SETLIMITTEXT, 32767, 0);
    SendMessageW(GetDlgItem(hwnd, ProjectFile), EM_SETCUEBANNER, 0,
                 reinterpret_cast<LPARAM>(L"项目文件 .rmeproj"));
    control(hwnd, L"BUTTON", L"打开项目", OpenProject, 405, 58, 95, 29,
            WS_TABSTOP);
    control(hwnd, L"BUTTON", L"保存项目", SaveProject, 510, 58, 95, 29,
            WS_TABSTOP);
    control(hwnd, L"BUTTON", L"另存为…", SaveProjectAs, 615, 58, 110, 29,
            WS_TABSTOP);
    control(hwnd, L"BUTTON", L"关联副档名", RegisterProject, 738, 58, 145, 29,
            WS_TABSTOP);
    feedbackLabel = control(hwnd, L"STATIC", L"F8 显示／隐藏面板", Feedback, 14,
                            560, 360, 48);
    for (auto &p : panels) {
      p.hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, L"RME_GuiFrame",
                               wide(p.name).c_str(), WS_CHILD | WS_CLIPSIBLINGS,
                               12, 104, 370, 440, hwnd, nullptr,
                               GetModuleHandleW(nullptr), this);
      if (!p.hwnd)
        throw std::runtime_error("cannot create named GUI frame");
    }
    auto h = panels[0].hwnd;
    control(h, L"STATIC", L"世界时间", WorldStatus, 4, 8, 358, 155);
    control(h, L"STATIC", L"时间倍率（0–8）", 0, 4, 175, 180, 24);
    control(h, L"EDIT", L"1", ScaleEdit, 4, 203, 118, 28,
            WS_TABSTOP | ES_AUTOHSCROLL);
    control(h, L"BUTTON", L"应用倍率", ScaleApply, 134, 203, 130, 28,
            WS_TABSTOP);
    control(h, L"BUTTON", L"暂停世界", Pause, 4, 245, 260, 32, WS_TABSTOP);
    control(h, L"BUTTON", L"重置相机", CameraReset, 4, 298, 126, 30,
            WS_TABSTOP);
    control(h, L"BUTTON", L"切换预览", Preview, 142, 298, 126, 30, WS_TABSTOP);
    control(h, L"STATIC",
            L"联机客户端的时间由服务器控制。\n相机与资源加载不随世界暂停。", 0,
            4, 348, 354, 58);
    control(h,L"STATIC",L"游玩角色 glTF / GLB",0,370,8,310,24);
    control(h,L"EDIT",L"",CharacterPath,370,38,240,28,WS_TABSTOP|ES_AUTOHSCROLL);
    control(h,L"BUTTON",L"浏览…",BrowseCharacter,620,38,65,28,WS_TABSTOP);
    control(h,L"STATIC",L"Gameplay 程序集 DLL（可留空）",0,370,80,310,24);
    control(h,L"EDIT",L"",GameplayAssembly,370,110,240,28,WS_TABSTOP|ES_AUTOHSCROLL);
    control(h,L"BUTTON",L"浏览…",BrowseGameplay,620,110,65,28,WS_TABSTOP);
    for(unsigned i=0;i<3;++i){const wchar_t* names[]{L"Idle",L"Walk",L"Run"};control(h,L"STATIC",names[i],0,370+int(i)*105,152,85,24);control(h,L"EDIT",std::to_wstring(i).c_str(),IdleClip+i,370+int(i)*105,180,85,28,WS_TABSTOP|ES_AUTOHSCROLL);}
    control(h,L"BUTTON",L"应用游玩设置",ApplyGameplay,370,230,310,30,WS_TABSTOP);
    control(h,L"BUTTON",L"开始游玩 (F4)",TogglePlay,370,274,310,30,WS_TABSTOP);
    control(h,L"STATIC",L"角色留空使用示例机器人。\n停止游玩后恢复对象、相机与时间。\n应用设置后可保存到项目。",0,370,320,310,90);
    h = panels[1].hwnd;
    control(h, L"STATIC", L"资源加载状态", StreamStatus, 4, 8, 358, 178);
    control(h, L"STATIC", L"加载半径", 0, 4, 198, 150, 24);
    control(h, L"EDIT", L"25", LoadRadius, 4, 227, 130, 28,
            WS_TABSTOP | ES_AUTOHSCROLL);
    control(h, L"STATIC", L"卸载半径", 0, 172, 198, 150, 24);
    control(h, L"EDIT", L"35", UnloadRadius, 172, 227, 130, 28,
            WS_TABSTOP | ES_AUTOHSCROLL);
    control(h, L"BUTTON", L"应用加载范围", RangeApply, 4, 274, 298, 32,
            WS_TABSTOP);
    control(h, L"STATIC",
            L"使用 --stream 启用资产流送。\n大资源仍可能需要一次完整上传。", 0,
            4, 334, 354, 60);
    h = panels[2].hwnd;
    control(h, L"STATIC", L"网络状态", NetworkStatus, 4, 8, 358, 166);
    control(h, L"STATIC", L"服务器地址（host:port）", 0, 4, 188, 300, 24);
    control(h, L"EDIT", L"127.0.0.1:7777", Address, 4, 219, 350, 28,
            WS_TABSTOP | ES_AUTOHSCROLL);
    control(h, L"BUTTON", L"加入服务器", Join, 4, 267, 164, 32, WS_TABSTOP);
    control(h, L"BUTTON", L"本机开房", Host, 182, 267, 164, 32, WS_TABSTOP);
    control(h, L"BUTTON", L"断开／关闭房间", Leave, 4, 316, 342, 32,
            WS_TABSTOP);
    control(h, L"STATIC",
            L"开房默认为本机地址；局域网请填写\n主机监听地址。TCP "
            L"示例与此处不混用。",
            0, 4, 368, 354, 58);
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
      if (m == WM_COMMAND) { p->command(LOWORD(w), HIWORD(w)); return 0; }
      if (m == WM_SIZE) {
        p->layoutSuite();
        return 0;
      }
      if (m == WM_GETMINMAXINFO) {
        reinterpret_cast<MINMAXINFO *>(l)->ptMinTrackSize = {1320, 800};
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
  void layoutSuite() {
    if (!suite || !IsWindow(owner))
      return;
    RECT r{};
    GetClientRect(suite, &r);
    int right = hwnd && IsWindowVisible(hwnd) ? 900 : 0;
    right = std::min(right, std::max(0, int(r.right) - 320));
    MoveWindow(owner, 0, 0, std::max(1, int(r.right) - right),
               std::max(1, int(r.bottom)), TRUE);
    if (hwnd && right)
      MoveWindow(hwnd, int(r.right) - right, 0, right,
                 std::max(1, int(r.bottom)), TRUE);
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
    int width = std::min(1740, int(area.right - area.left)),
        height = std::min(900, int(area.bottom - area.top));
    auto root = CreateWindowExW(
        0, wc.lpszClassName, L"RME Studio — 场景与套装编辑器",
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
    layoutSuite();
    ShowWindow(root, SW_SHOW);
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
      filename = L"Project.rmeproj";
    wchar_t file[32768]{};
    if (filename.size() >= std::size(file))
      throw std::invalid_argument("项目文件名过长");
    std::copy(filename.begin(), filename.end(), file);
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = suite ? suite : GetAncestor(owner, GA_ROOT);
    dialog.lpstrTitle = save ? L"另存 RME 项目" : L"打开 RME 项目";
    dialog.lpstrFile = file;
    dialog.nMaxFile = DWORD(std::size(file));
    dialog.lpstrFilter = L"RME 项目 (*.rmeproj)\0*.rmeproj\0\0";
    dialog.nFilterIndex = 1;
    dialog.lpstrDefExt = L"rmeproj";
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
    const wchar_t* notes[]{L"可汇出 EXE 与资源目录；可选 ZIP。名称不含 .exe，输出须为新目录。",L"可汇出客户端和独立 ENet 服务器；最多 32 玩家，默认本机测试。",L"当前缺少 Android 运行时适配，尚不能生成 APK/AAB。",L"当前缺少 Apple 运行时适配，尚不能生成 IPA。",L"当前缺少 Xbox 平台适配与开发工具接入。",L"当前缺少 PlayStation 平台适配与开发工具接入。",L"当前缺少 Nintendo Switch 平台适配与开发工具接入。"};
    set(item(7,ExportStatus),index>=0&&index<7?notes[index]:L"请选择目标");EnableWindow(item(7,ExportGame),!exportRunning&&index>=0&&index<2);EnableWindow(item(7,CheckExport),!exportRunning);
  }
  bool projectCommand(unsigned id) {
    if(id==BrowseExport){auto comResult=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);struct ComScope{HRESULT result;~ComScope(){if(SUCCEEDED(result))CoUninitialize();}} com{comResult};BROWSEINFOW info{};info.hwndOwner=hwnd;info.lpszTitle=L"选择父目录（将建立以游戏名称命名的新目录）";info.ulFlags=BIF_RETURNONLYFSDIRS|(SUCCEEDED(comResult)?BIF_NEWDIALOGSTYLE:0);auto selection=SHBrowseForFolderW(&info);if(selection){wchar_t folder[32768]{};if(SHGetPathFromIDListW(selection,folder)){auto name=text(item(7,ExportName));if(name.empty())name=L"Game";set(item(7,ExportOutput),(std::filesystem::path(folder)/name).wstring());}CoTaskMemFree(selection);}return true;}
    if(id==ExportGame||id==CheckExport){auto index=SendMessageW(item(7,ExportTarget),CB_GETCURSEL,0,0);if(index<0||index>=7)throw std::invalid_argument("请选择汇出目标");const char* targets[]{"windows","online-windows","android","ios","xbox","playstation","switch"};Action a{id==ExportGame?ActionType::ExportProject:ActionType::CheckExportTarget};a.text=utf8(text(item(7,ExportOutput)));a.extra=targets[index];a.value=SendMessageW(item(7,ExportArchive),BM_GETCHECK,0,0)==BST_CHECKED;a.arguments={utf8(text(item(7,ExportName))),utf8(text(item(2,Address)))};queue(std::move(a));return true;}

    if(id==BrowseCharacter||id==BrowseGameplay){browse(0,id==BrowseCharacter?CharacterPath:GameplayAssembly);return true;}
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
          path += ".rmeproj";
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
  void createPlacementPage() {
    auto h = panels[9].hwnd;
    control(h, L"STATIC",
            L"左键点选 / 拖动框选，Shift 增选；仅操作编辑器导入对象。", 0, 4, 4,
            660, 24);
    control(h, L"LISTBOX", L"", ObjectList, 4, 34, 650, 92,
            WS_BORDER | WS_VSCROLL | WS_TABSTOP | LBS_EXTENDEDSEL | LBS_NOTIFY |
                LBS_NOINTEGRALHEIGHT);
    control(h, L"BUTTON", L"全选", SelectAll, 4, 133, 100, 28, WS_TABSTOP);
    control(h, L"BUTTON", L"清除选择", ClearSelection, 116, 133, 120, 28,
            WS_TABSTOP);
    control(h,L"BUTTON",L"删除所选对象",DeleteObjects,250,133,170,28,WS_TABSTOP);
    control(h, L"STATIC", L"位置 X / Y / Z", 0, 4, 170, 360, 22);
    control(h, L"STATIC", L"朝向(度)", 0, 382, 170, 112, 22);
    control(h, L"STATIC", L"缩放", 0, 508, 170, 112, 22);
    unsigned ids[]{PositionX, PositionY, PositionZ, PlacementYaw,
                   PlacementScale};
    for (unsigned i = 0; i < 5; ++i)
      control(h, L"EDIT", i == 4 ? L"1" : L"0", ids[i], 4 + int(i) * 126, 195,
              112, 26, WS_TABSTOP | ES_AUTOHSCROLL);
    control(h, L"BUTTON", L"应用到所选", ApplyPlacement, 4, 232, 145, 29,
            WS_TABSTOP);
    control(h, L"BUTTON", L"点击地面摆放", PlaceOnClick, 164, 232, 180, 29,
            WS_TABSTOP | BS_AUTOCHECKBOX);
    control(h, L"STATIC", L"吸附", 0, 365, 235, 50, 24);
    control(h, L"EDIT", L"0", SnapStep, 420, 232, 70, 26,
            WS_TABSTOP | ES_AUTOHSCROLL);
    control(h, L"STATIC", L"摆放平面 Y", 0, 502, 235, 90, 24);
    control(h, L"EDIT", L"0", PlaneHeight, 594, 232, 58, 26,
            WS_TABSTOP | ES_AUTOHSCROLL);
    control(h, L"STATIC", L"世界选取范围：最小 XYZ / 最大 XYZ", 0, 4, 273, 650,
            22);
    for (unsigned i = 0; i < 6; ++i)
      control(h, L"EDIT", i < 3 ? L"-10" : L"10", RegionMinX + i,
              4 + int(i % 3) * 160, 300 + int(i / 3) * 35, 145, 26,
              WS_TABSTOP | ES_AUTOHSCROLL);
    control(h, L"BUTTON", L"按范围选择", SelectRegion, 500, 300, 150, 28,
            WS_TABSTOP);
    control(h, L"BUTTON", L"完全包含", RegionContained, 500, 337, 150, 26,
            BS_AUTOCHECKBOX | WS_TABSTOP);
    control(h, L"EDIT", L"Prefabs/Selection.rmeprefab", PrefabPath, 4, 381, 450,
            26, WS_TABSTOP | ES_AUTOHSCROLL);
    control(h, L"BUTTON", L"浏览套装", BrowsePrefab, 475, 381, 175, 28,
            WS_TABSTOP);
    control(h, L"BUTTON", L"保存选中组合", SavePrefab, 4, 420, 200, 31,
            WS_TABSTOP);
    control(h, L"BUTTON", L"在指定坐标实例化", LoadPrefab, 220, 420, 240, 31,
            WS_TABSTOP);
    control(h, L"STATIC",
            L"套装包含相对变换、材质、一个 MMD / 一个 Sparks 发射器。", 0, 4,
            470, 660, 25);
    control(h, L"STATIC", L"尚未选择对象", PlacementStatus, 4, 505, 660, 35);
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
        wide("所选 " + std::to_string(content.selection.size()) + " / 对象 " +
             std::to_string(content.objects.size())));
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
      feedback(e.what());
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
    auto h = panels[10].hwnd;
    auto label = [&](const wchar_t *t, int x, int y, int w = 640) {
      control(h, L"STATIC", t, 0, x, y, w, 24);
    };
    auto button = [&](const wchar_t *t, unsigned id, int x, int y,
                      int w = 155) {
      return control(h, L"BUTTON", t, id, x, y, w, 30, WS_TABSTOP);
    };
    label(L"Rendering Spectrum · 全画面风格与三段调色盘", 4, 6);
    button(L"启用 RS", SpectrumEnabled, 4, 38, 140);
    SetWindowLongPtrW(item(10, SpectrumEnabled), GWL_STYLE,
                      GetWindowLongPtrW(item(10, SpectrumEnabled), GWL_STYLE) |
                          BS_AUTOCHECKBOX);
    auto combo = control(h, L"COMBOBOX", L"", SpectrumMode, 154, 38, 325, 240,
                         WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL);
    for (auto t : {L"RS-1 粒子点阵（图像风格）", L"RS-2 赛璐璐（图像量化）",
                   L"RS-3 雕塑（明暗映射）", L"RS-4 拟真（保留原渲染）",
                   L"RS-5 摄影（调色 / 暗角）", L"RS-6 DPFMS（介质面板）"})
      SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t));
    button(L"载入风格预设", SpectrumPreset, 490, 38);
    const wchar_t *names[]{L"原图 → 风格 (0..1)", L"曝光 EV (-5..5)",
                           L"饱和度 (0..2)",      L"对比度 (0..2)",
                           L"色阶 (2..16)",       L"图像轮廓 (0..1)",
                           L"调色盘权重 (0..1)"};
    for (unsigned i = 0; i < 7; ++i) {
      int x = (i % 3) * 218, y = 86 + (i / 3) * 62;
      label(names[i], x + 4, y, 212);
      auto bar = control(h, TRACKBAR_CLASSW, L"", SpectrumBarFirst + i, x + 1,
                         y + 24, 127, 28, WS_TABSTOP | TBS_HORZ | TBS_NOTICKS);
      auto range = spectrumRange(i);
      SendMessageW(bar, TBM_SETRANGEMIN, FALSE, range.low);
      SendMessageW(bar, TBM_SETRANGEMAX, TRUE, range.high);
      SendMessageW(bar, TBM_SETPAGESIZE, 0,
                   std::max(1, (range.high - range.low) / 10));
      control(h, L"EDIT", L"", SpectrumBlend + i, x + 132, y + 25, 76, 27,
              WS_TABSTOP | ES_AUTOHSCROLL);
    }
    label(L"暗部 / 中间调 / 亮部：#RRGGBB（可直接输入或选色）", 4, 278);
    for (unsigned i = 0; i < 3; ++i) {
      control(h, L"EDIT", L"", PaletteDark + i, 4 + i * 218, 309, 118, 28,
              WS_TABSTOP | ES_AUTOHSCROLL);
      auto swatch = button(L"选色…", PickDark + i, 128 + i * 218, 309, 82);
      SetWindowLongPtrW(swatch, GWL_STYLE,
                        (GetWindowLongPtrW(swatch, GWL_STYLE) & ~BS_TYPEMASK) |
                            BS_OWNERDRAW);
    }
    for (unsigned i = 0; i < 3; ++i)
      for (unsigned j = 0; j < 3; ++j) {
        int x = 4 + int(i) * 218, y = 341 + int(j) * 21;
        const wchar_t *channel[]{L"R", L"G", L"B"};
        label(channel[j], x, y, 18);
        auto bar =
            control(h, TRACKBAR_CLASSW, L"", PaletteBarFirst + i * 3 + j,
                    x + 18, y, 190, 21, WS_TABSTOP | TBS_HORZ | TBS_NOTICKS);
        SendMessageW(bar, TBM_SETRANGE, TRUE, MAKELPARAM(0, 255));
        SendMessageW(bar, TBM_SETPAGESIZE, 0, 16);
      }
    button(L"暖色盘", PaletteWarm, 4, 409);
    button(L"冷色盘", PaletteCool, 170, 409);
    button(L"灰阶盘", PaletteMono, 336, 409);
    button(L"应用到画面", ApplySpectrum, 4, 449, 205);
    button(L"恢复原画面", ResetSpectrum, 228, 449, 205);
    label(L"滑条实时预览；输入后按 Enter 或应用。光源与介质在各自面板。", 4,
          488);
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
      auto name = wide(std::to_string(i + 1) +
                       (s.lights[i].directional ? " · 方向光" : " · 点光") +
                       (s.lights[i].enabled ? "" : "（关闭）"));
      SendMessageW(list, LB_ADDSTRING, 0,
                   reinterpret_cast<LPARAM>(name.c_str()));
    }
    SendMessageW(list, LB_SETCURSEL,
                 std::min<size_t>(old < 0 ? 0 : size_t(old),
                                  s.lights.empty() ? 0 : s.lights.size() - 1),
                 0);
    set(item(11, AmbientLight), decimal(s.ambient));
    populateLight();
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
    auto label = [&](HWND h, const wchar_t *t, int x, int y, int width = 640) {
      control(h, L"STATIC", t, 0, x, y, width, 24);
    };
    auto button = [&](HWND h, const wchar_t *t, unsigned id, int x, int y,
                      int width = 180) {
      control(h, L"BUTTON", t, id, x, y, width, 30, WS_TABSTOP);
    };
    auto h = panels[11].hwnd;
    label(h, L"场景光源：点光 / 方向光，最多 8 盏，作用于模型与 MMD", 4, 5);
    control(h, L"LISTBOX", L"", LightList, 4, 36, 640, 105,
            WS_BORDER | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY);
    button(h, L"添加点光", AddPointLight, 4, 150);
    button(h, L"添加方向光", AddSunLight, 196, 150);
    button(h, L"删除所选灯", RemoveLight, 388, 150);
    control(h, L"BUTTON", L"启用所选灯", LightEnabled, 4, 187, 240, 28,
            BS_AUTOCHECKBOX | WS_TABSTOP);
    const wchar_t *names[]{
        L"位置 X",     L"位置 Y",          L"位置 Z",       L"朝向光源 X",
        L"朝向光源 Y", L"朝向光源 Z",      L"红 (0..1)",    L"绿 (0..1)",
        L"蓝 (0..1)",  L"强度 (0..10000)", L"点光范围 (m)", L"环境光 (0..2)"};
    for (unsigned i = 0; i < 12; ++i) {
      int x = 4 + (i % 3) * 216, y = 220 + (i / 3) * 56;
      label(h, names[i], x, y, 210);
      control(h, L"EDIT", L"0", LightX + i, x, y + 23, 195, 27,
              WS_TABSTOP | ES_AUTOHSCROLL);
    }
    button(h, L"应用照明", ApplyLight, 4, 452, 240);
    label(h, L"点光按距离平方衰减；方向向量指向光源。强度为引擎线性单位。", 4,
          491);
    setLighting(lightState);
    h = panels[12].hwnd;
    label(h, L"DPFMS：所选网格 → 64 个面积采样粒子 → 32³ 密度场", 4, 5);
    control(h, L"BUTTON", L"将所选网格显示为光学介质", MediumEnabled, 4, 36,
            600, 28, BS_AUTOCHECKBOX | WS_TABSTOP);
    const wchar_t *fields[]{
        L"密度 (0..20)",     L"折射率 (1..2.5)",   L"散射系数 (0..10)",
        L"相位 g (-.9...9)", L"核半径 / 模型尺寸", L"TM 耦合强度 (0..10)",
        L"反射模糊 (0..1)",  L"吸收 R (1/m)",      L"吸收 G (1/m)",
        L"吸收 B (1/m)",     L"积分步数 (16..64)"};
    for (unsigned i = 0; i < 11; ++i) {
      int x = 4 + (i % 3) * 216, y = 80 + (i / 3) * 70;
      label(h, fields[i], x, y, 212);
      control(h, L"EDIT", L"0", MediumDensity + i, x, y + 26, 195, 28,
              WS_TABSTOP | ES_AUTOHSCROLL);
    }
    button(h, L"应用到所选网格", ApplyMedium, 4, 374, 300);
    control(h, L"STATIC", L"", MediumStatus, 4, 416, 640, 38);
    label(h, L"Snell / Fresnel + Beer–Lambert + 单次散射；无焦散或多重散射。",
          4, 459);
    label(h, L"蒙皮面积、主应变、邻面二面角实时驱动密度与吸收／散射。", 4, 487);
    setMedium(mediumState);
  }

  void createEditorPages() {
    auto label = [&](HWND h, const wchar_t *s, int x, int y, int w = 620) {
      control(h, L"STATIC", s, 0, x, y, w, 24);
    };
    auto edit = [&](HWND h, const wchar_t *s, unsigned id, int x, int y,
                    int w = 470) {
      return control(h, L"EDIT", s, id, x, y, w, 28,
                     WS_TABSTOP | ES_AUTOHSCROLL);
    };
    auto button = [&](HWND h, const wchar_t *s, unsigned id, int x, int y,
                      int w = 130) {
      return control(h, L"BUTTON", s, id, x, y, w, 32, WS_TABSTOP);
    };
    auto h = panels[3].hwnd;
    label(h, L"Assets / 资源库（引用导入，原文件与依赖保留在原位置）", 4, 6);
    control(h, L"LISTBOX", L"", AssetList, 4, 40, 650, 230,
            WS_BORDER | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY |
                LBS_NOINTEGRALHEIGHT);
    edit(h, L"", ImportPath, 4, 285, 510);
    button(h, L"浏览…", BrowseAsset, 530, 285, 120);
    button(h, L"导入并预览", ImportAsset, 4, 330, 170);
    button(h, L"打开所选资源", LoadAsset, 188, 330, 170);
    button(h, L"刷新", RefreshAssets, 375, 330, 100);
    button(h, L"删除所选资产", DeleteAsset, 490, 330, 160);
    control(h,L"BUTTON",L"同时移除该资源的场景实例",DeleteAssetInstances,4,365,650,24,WS_TABSTOP|BS_AUTOCHECKBOX);
    SendMessageW(item(3,DeleteAssetInstances),BM_SETCHECK,BST_CHECKED,0);
    label(h, L"模型：OBJ / DFF / GIMI INI / PMX / PMD / 绑定 glTF", 4, 390);
    label(h, L"材质：MTL / RMEMAT；动作：VMD / VPD / RMEANIM", 4, 420);
    label(h, L"音频：WAV / FLAC / MP3（导入即在所选位置预听）", 4, 450);
    label(h, L"删除只移除资源登记；勾选时移除场景实例。原始素材文件保留。", 4,
          485);
    h = panels[4].hwnd;
    label(h, L"模型沿用 Assets 导入；以下参数应用到当前所选静态模型。", 4, 6);
    edit(h, L"", MaterialPath, 4, 42, 455);
    button(h, L"浏览材质", BrowseMaterial, 475, 42, 160);
    button(h, L"导入材质", ImportMaterial, 4, 85, 160);
    label(h, L"底色 RGB（0..1）", 4, 138);
    edit(h, L"1", ColorR, 4, 170, 100);
    edit(h, L"1", ColorG, 116, 170, 100);
    edit(h, L"1", ColorB, 228, 170, 100);
    label(h, L"金属度", 4, 215, 130);
    label(h, L"粗糙度", 185, 215, 130);
    edit(h, L"0", Metallic, 4, 245, 150);
    edit(h, L"0.6", Roughness, 185, 245, 150);
    label(h, L"基色纹理 PNG / JPEG / DDS（空白为白纹理）", 4, 288);
    edit(h, L"", TexturePath, 4, 318, 455);
    button(h, L"浏览纹理", BrowseTexture, 475, 318, 160);
    button(h, L"应用到模型", ApplyMaterial, 4, 365, 180);
    edit(h, L"Materials/Default.rmemat", MaterialOutput, 4, 423, 455);
    button(h, L"保存材质", SaveMaterial, 475, 423, 160);
    label(h, L"MTL 读取第一个材质；暂不修改 PMX 内部多材质。", 4, 472);
    h = panels[5].hwnd;
    control(h, L"STATIC", L"未加载动画模型", MotionStatus, 4, 6, 650, 45);
    edit(h, L"", MotionPath, 4, 58, 455);
    button(h, L"浏览动作", BrowseMotion, 475, 58, 160);
    button(h, L"导入动作", LoadMotion, 4, 97, 150);
    button(h, L"暂停动作", PlayMotion, 170, 97, 140);
    auto slider = control(h, TRACKBAR_CLASSW, L"", MotionTimeline, 4, 141, 645,
                          32, WS_TABSTOP | TBS_HORZ);
    SendMessageW(slider, TBM_SETRANGE, TRUE, MAKELPARAM(0, 1000));
    label(h, L"时间(s)", 4, 180, 110);
    label(h, L"时长(s)", 270, 180, 110);
    edit(h, L"0", SeekTime, 4, 207, 110);
    button(h, L"定位", SeekMotion, 126, 207, 110);
    edit(h, L"3", MotionDuration, 270, 207, 110);
    label(h, L"骨骼局部旋转关键帧（度，叠加到动作）", 4, 250);
    control(h, L"COMBOBOX", L"", BoneList, 4, 279, 300, 240,
            WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL);
    edit(h, L"0", RotateX, 316, 279, 100);
    edit(h, L"0", RotateY, 426, 279, 100);
    edit(h, L"0", RotateZ, 536, 279, 100);
    button(h, L"写入关键帧", PutKey, 4, 321, 170);
    button(h, L"删除此时此骨骼", DeleteKey, 190, 321, 185);
    control(h, L"LISTBOX", L"", KeyList, 4, 363, 650, 92,
            WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT);
    edit(h, L"Motions/Edited.rmeanim", MotionOutput, 4, 469, 455);
    button(h, L"保存动作", SaveMotion, 475, 469, 160);
    h = panels[6].hwnd;
    control(h, L"STATIC", L"GPU Sparks", ParticleStatus, 4, 6, 650, 35);
    control(h, L"BUTTON", L"启用粒子", ParticleEnabled, 4, 53, 180, 28,
            BS_AUTOCHECKBOX | WS_TABSTOP);
    control(h, L"BUTTON", L"烟雾层", ParticleSmoke, 230, 53, 180, 28,
            BS_AUTOCHECKBOX | WS_TABSTOP);
    SendMessageW(item(6, ParticleSmoke), BM_SETCHECK, BST_CHECKED, 0);
    label(h, L"发射率（0..20000 / s）", 4, 108);
    edit(h, L"900", ParticleRate, 4, 140, 200);
    label(h, L"重力（-100..100）", 4, 186, 280);
    label(h, L"反弹（0..1）", 330, 186, 260);
    edit(h, L"-9.81", ParticleGravity, 4, 218, 200);
    edit(h, L"0.45", ParticleBounce, 330, 218, 200);
    label(h, L"发射位置 X / Y / Z", 4, 270);
    edit(h, L"2", ParticleX, 4, 302, 160);
    edit(h, L"0.05", ParticleY, 184, 302, 160);
    edit(h, L"2.5", ParticleZ, 364, 302, 160);
    button(h, L"应用并重建效果", ApplyParticles, 4, 365, 240);
    button(h, L"重置模拟", ResetParticles, 265, 365, 190);
    label(h, L"参数写入 GPU 模拟；重建时保留场景碰撞，重置不改参数。", 4, 435);
    h = panels[7].hwnd;
    control(h, L"STATIC", L"项目", ProjectRoot, 4, 6, 650, 45);
    button(h, L"刷新文件树", RefreshProject, 4, 57, 170);
    control(h, WC_TREEVIEWW, L"", ProjectTree, 4, 104, 650, 180,
            WS_BORDER | WS_VSCROLL | WS_TABSTOP | TVS_HASLINES |
                TVS_HASBUTTONS | TVS_LINESATROOT);
    label(h,L"汇出游戏 / 平台",4,296);
    control(h,L"COMBOBOX",L"",ExportTarget,4,323,300,220,CBS_DROPDOWNLIST|WS_VSCROLL|WS_TABSTOP);
    const wchar_t* targets[]{L"Windows EXE",L"联机游戏：客户端＋独立服务器",L"Android APK / AAB",L"iOS IPA",L"Xbox 开发机",L"PlayStation 开发机",L"Nintendo Switch 开发机"};
    for(auto value:targets)SendMessageW(item(7,ExportTarget),CB_ADDSTRING,0,reinterpret_cast<LPARAM>(value));SendMessageW(item(7,ExportTarget),CB_SETCURSEL,0,0);
    button(h,L"检查目标支持",CheckExport,320,321,180);
    control(h,L"STATIC",L"",ExportStatus,4,358,650,42);
    edit(h,L"Builds/Game",ExportOutput,4,409,510);button(h,L"选择位置…",BrowseExport,530,407,120);
    edit(h,L"Game",ExportName,4,462,220);
    control(h,L"BUTTON",L"同时生成 ZIP",ExportArchive,238,462,180,28,BS_AUTOCHECKBOX|WS_TABSTOP);
    button(h,L"汇出当前游戏",ExportGame,440,459,210);
    exportAvailability();
    h = panels[8].hwnd;
    label(h, L"Plugins / 内置模块和项目 Mono 插件（由你主动启用）", 4, 6);
    control(h, L"LISTBOX", L"", PluginList, 4, 42, 650, 180,
            WS_BORDER | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY |
                LBS_NOINTEGRALHEIGHT);
    button(h, L"启用所选", EnablePlugin, 4, 242, 170);
    button(h, L"停用所选", DisablePlugin, 190, 242, 170);
    button(h, L"重新扫描", RefreshPlugins, 376, 242, 170);
    edit(h, L"", PluginPath, 4, 310, 455);
    button(h, L"浏览插件", BrowsePlugin, 475, 310, 160);
    button(h, L"安装 C# / 插件清单", InstallPlugin, 4, 357, 260);
    control(h, L"STATIC", L"未启用脚本插件", PluginStatus, 4, 410, 650, 90);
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
      auto s = wide("[" + p.kind + "] " + p.name);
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
    set(item(7, ProjectRoot), wide(content.root));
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
      auto node = TreeView_InsertItem(tree, &ins);
      nodes[f.relative] = node;
    }
  }
  void browse(unsigned panel, unsigned id) {
    wchar_t file[32768]{};
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner = hwnd;
    dialog.lpstrFile = file;
    dialog.nMaxFile = 32768;
    dialog.lpstrFilter =
        L"资源文件\0*.obj;*.dff;*.ini;*.pmx;*.pmd;*.gltf;*."
        L"glb;*.mtl;*.rmemat;*.png;*.jpg;*.jpeg;*.dds;*.vmd;*."
        L"vpd;*.rmeanim;*.cs;*.rmeplugin;*.rmeprefab;*.wav;*.flac;*.mp3\0全部文件\0*.*\0";
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameW(&dialog))
      set(item(panel, id), file);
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
    return false;
  }

  void show() {
    create();
    if (!hidden)
      ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    layoutSuite();
  }
  void layout() {
    if (!hwnd)
      return;
    RECT r{};
    GetClientRect(hwnd, &r);
    int width = std::max(690, int(r.right) - 190),
        height = std::max(510, int(r.bottom) - 170);
    for (unsigned i = 0; i < tabs.size(); ++i)
      if (tabs[i])
        MoveWindow(tabs[i], 12, 104 + int(i) * 43, 158, 35, TRUE);
    for (auto &p : panels)
      if (p.hwnd)
        MoveWindow(p.hwnd, 182, 104, width, height, TRUE);
    if (summary)
      MoveWindow(summary, 14, 8, int(r.right) - 28, 48, TRUE);
    if (feedbackLabel)
      MoveWindow(feedbackLabel, 182, int(r.bottom) - 56, width, 48, TRUE);
  }

  HMENU studioMenu() {
    auto menu=CreateMenu();
    auto file=CreatePopupMenu();
    AppendMenuW(file,MF_STRING,NewProject,L"新建项目…");
    AppendMenuW(file,MF_STRING,OpenProject,L"打开项目…\tCtrl+O");
    AppendMenuW(file,MF_STRING,SaveProject,L"保存项目\tCtrl+S");
    AppendMenuW(file,MF_STRING,SaveProjectAs,L"另存为…\tCtrl+Shift+S");
    AppendMenuW(file,MF_SEPARATOR,0,nullptr);
    AppendMenuW(file,MF_STRING,MenuExport,L"汇出游戏…");
    AppendMenuW(file,MF_STRING,MenuExit,L"退出");
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(file),L"文件");
    auto edit=CreatePopupMenu();
    AppendMenuW(edit,MF_STRING,MenuImport,L"导入资产…");
    AppendMenuW(edit,MF_STRING,DeleteObjects,L"删除场景所选对象\tDel");
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(edit),L"编辑");
    auto view=CreatePopupMenu();
    const wchar_t* labels[]{L"世界时间 / 游玩配置",L"流式资源",L"联机",L"Assets 资产",L"模型 / 材质",L"动作编辑",L"粒子效果",L"项目 / 汇出",L"Plugins 插件",L"选择 / 套装",L"渲染光谱 / 调色盘",L"光源 / 照明",L"DPFMS / 光学"};
    for(unsigned i=0;i<panels.size();++i)AppendMenuW(view,MF_STRING,WorldTab+i,labels[i]);
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(view),L"工具面板");
    auto run=CreatePopupMenu();
    AppendMenuW(run,MF_STRING,TogglePlay,L"开始 / 停止游玩\tF4");
    AppendMenuW(run,MF_STRING,MenuScript,L"C# 脚本编辑器");
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(run),L"运行");
    auto help=CreatePopupMenu();AppendMenuW(help,MF_STRING,MenuAbout,L"关于 RME Studio");
    AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(help),L"帮助");
    return menu;
  }
  void select(unsigned index) {
    selected = index;
    if(suite) {ShowWindow(hwnd,SW_SHOW);layoutSuite();for(unsigned i=0;i<panels.size();++i)CheckMenuItem(GetMenu(suite),WorldTab+i,MF_BYCOMMAND|(i==index?MF_CHECKED:MF_UNCHECKED));}
    for (unsigned i = 0; i < panels.size(); ++i)
      if (panels[i].hwnd)
        ShowWindow(panels[i].hwnd, i == index ? SW_SHOW : SW_HIDE);
  }
  void queue(Action action) {
    actions.push_back(std::move(action));
    ++queued;
  }
  void feedback(const std::string &message) {
    if (!feedbackLabel) return;
    try { set(feedbackLabel, wide(message)); }
    catch (const std::invalid_argument &) {
      // Windows filesystem/system exceptions may contain the active ANSI code page.
      int count=MultiByteToWideChar(CP_ACP,0,message.data(),int(message.size()),nullptr,0);
      std::wstring converted(size_t(count),L'\0');
      if(count)MultiByteToWideChar(CP_ACP,0,message.data(),int(message.size()),converted.data(),count);
      set(feedbackLabel,converted);
    }
  }
  void command(unsigned id, unsigned notification) {
    if(id==MenuExit){queue({ActionType::CloseEditor});return;}
    if(id==MenuExport){select(7);return;}
    if(id==MenuScript){queue({ActionType::ShowScriptEditor});return;}
    if(id==MenuAbout){MessageBoxW(suite?suite:hwnd,L"RME Studio\nRollingMesh Engine\n场景、资产、动画、光照、脚本、游玩与游戏汇出",L"关于 RME Studio",MB_OK);return;}
    if(id==MenuImport){select(3);command(BrowseAsset,BN_CLICKED);return;}
    if(id==NewProject){if(playing){feedback("请先停止游玩，再新建项目");return;}auto path=projectDialog(true);if(!path.empty())queue({ActionType::NewProject,0,0,path});return;}
    if(id==DeleteObjects){if(playing){feedback("请先停止游玩，再删除对象");return;}if(content.selection.empty()){feedback("请先选择场景对象");return;}Action a{ActionType::DeleteObjects};for(auto objectId:content.selection)a.values.push_back(double(objectId));queue(std::move(a));return;}
    if(id==ExportTarget&&notification==CBN_SELCHANGE){exportAvailability();return;}
    if (spectrumEditChanged(id, notification))
      return;
    try {
      if (notification == BN_CLICKED && projectCommand(id))
        return;
    } catch (const std::exception &e) {
      feedback(e.what());
      return;
    }
    try {
      if (placementCommand(id, notification))
        return;
    } catch (const std::exception &e) {
      feedback(e.what());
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
      feedback(e.what());
    }
  }
  void refresh(bool force = false) {
    if (!hwnd)
      return;
    if (!force && lastRefresh >= 0 && status.real - lastRefresh < .1)
      return;
    lastRefresh = status.real;
    set(summary, wide("RME / " + status.backend + "\n" + status.device));
    std::wostringstream world;
    world << std::fixed << std::setprecision(3) << L"世界时间  " << status.world
          << L" s\n运行时间  " << status.real << L" s\n逻辑 tick  "
          << status.tick << L"\n跳过模拟步  " << status.dropped
          << L"\n当前倍率  " << status.scale << L"×";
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
        wide("模型: " + status.model + "\n时间 " +
             std::to_string(status.motionTime) + " / " +
             std::to_string(status.motionDuration) + " s"));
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
  if (impl->hwnd && m.message == WM_KEYDOWN && m.wParam == VK_RETURN &&
      GetParent(m.hwnd) == impl->panels[10].hwnd) {
    auto id = unsigned(GetDlgCtrlID(m.hwnd));
    if (id >= SpectrumBlend && id <= PaletteLight) {
      impl->command(ApplySpectrum, BN_CLICKED);
      return true;
    }
  }
  bool own = m.hwnd == impl->owner || m.hwnd == impl->hwnd ||
             m.hwnd == impl->suite ||
             (impl->hwnd && IsChild(impl->hwnd, m.hwnd));
  if(impl->hwnd && own && m.message==WM_KEYDOWN && m.wParam==VK_DELETE && !(m.lParam&(1ll<<30))) {
    if(m.hwnd==impl->item(3,AssetList)){impl->command(DeleteAsset,BN_CLICKED);return true;}
    if(m.hwnd==impl->owner||m.hwnd==impl->item(9,ObjectList)){impl->command(DeleteObjects,BN_CLICKED);return true;}
  }
  if(impl->hwnd && own && m.message==WM_KEYDOWN && m.wParam==VK_F4 && !(m.lParam&(1ll<<30))){impl->command(TogglePlay,BN_CLICKED);return true;}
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
  return impl->hwnd && IsWindowVisible(impl->hwnd) &&
         (m.hwnd == impl->hwnd || IsChild(impl->hwnd, m.hwnd)) &&
         IsDialogMessageW(impl->hwnd, &m);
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
      wide(std::string("RME Studio — ") +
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
  impl->playing=playing;
  EnableWindow(impl->item(3,DeleteAsset),!playing);EnableWindow(impl->item(3,DeleteAssetInstances),!playing);EnableWindow(impl->item(9,DeleteObjects),!playing);
  if(impl->suite){auto menu=GetMenu(impl->suite);for(auto id:{DeleteObjects,NewProject})EnableMenuItem(menu,id,MF_BYCOMMAND|(playing?MF_GRAYED:MF_ENABLED));DrawMenuBar(impl->suite);}
  set(impl->item(0,TogglePlay),playing?L"停止并恢复编辑 (F4)":L"开始游玩 (F4)");
  for(auto id:{CharacterPath,GameplayAssembly,IdleClip,WalkClip,RunClip,ApplyGameplay,BrowseCharacter,BrowseGameplay})EnableWindow(impl->item(0,id),!playing);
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
void Window::feedback(const std::string &s, bool) { impl->feedback(s); }
void Window::toggle() {
  if (impl->hwnd && IsWindowVisible(impl->hwnd))
    ShowWindow(impl->hwnd, SW_HIDE);
  else
    impl->show();
  impl->layoutSuite();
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
void registerProjectFiles() {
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
  put(L"Software\\Classes\\RME.Project", nullptr, L"RME Engine Project");
  put(L"Software\\Classes\\RME.Project\\shell\\open\\command", nullptr,
      L"\"" + std::wstring(executable) + L"\" --backend=d3d12 --gui \"%1\"");
  put(L"Software\\Classes\\RME.Project\\DefaultIcon", nullptr,
      std::wstring(executable) + L",0");
  wchar_t current[256]{};
  DWORD size = sizeof(current);
  auto code = RegGetValueW(HKEY_CURRENT_USER, L"Software\\Classes\\.rmeproj",
                           nullptr, RRF_RT_REG_SZ, nullptr, current, &size);
  if (code == ERROR_FILE_NOT_FOUND || current[0] == 0 ||
      std::wstring(current) == L"RME.Project")
    put(L"Software\\Classes\\.rmeproj", nullptr, L"RME.Project");
  HKEY key{};
  if (RegCreateKeyExW(
          HKEY_CURRENT_USER, L"Software\\Classes\\.rmeproj\\OpenWithProgids", 0,
          nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS) {
    RegSetValueExW(key, L"RME.Project", 0, REG_NONE, nullptr, 0);
    RegCloseKey(key);
  }
  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}
} // namespace rme::gui
