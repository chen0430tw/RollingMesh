#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
// clang-format off
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
// clang-format on
#include "rme/platform/ControlGui.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <exception>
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
  else if (a.starts_with("--project="))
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
  std::array<Panel, 9> panels{{{"world"},
                               {"stream"},
                               {"network"},
                               {"assets"},
                               {"materials"},
                               {"motion"},
                               {"particles"},
                               {"project"},
                               {"plugins"}}};
  Content content;
  bool updatingTimeline = false;
  std::array<HWND, 9> tabs{};
  HFONT font = nullptr;
  Status status;
  std::vector<Action> actions;
  unsigned selected = 0;
  uint64_t queued = 0;
  double previousScale = 1, lastRefresh = -1, observedDuration = -1;
  double observedScale = -1, observedLoad = -1, observedUnload = -1;
  bool hidden = false, registered = false, initialized = false;
  std::string previousAddress;
  std::exception_ptr error;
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
            p->item(5, MotionTimeline) == reinterpret_cast<HWND>(l) &&
            !p->updatingTimeline) {
          double value = double(SendMessageW(p->item(5, MotionTimeline),
                                             TBM_GETPOS, 0, 0)) /
                         1000 * p->status.motionDuration;
          set(p->item(5, SeekTime), decimal(value));
          p->queue({ActionType::SeekMotion, value});
          return 0;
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
                set(p->item(3, ImportPath), wide(path));
                p->select(3);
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
          return 0;
        }
        if (m == WM_SIZE && h == p->hwnd) {
          p->layout();
          return 0;
        }
        if (m == WM_GETMINMAXINFO && h == p->hwnd) {
          auto info = reinterpret_cast<MINMAXINFO *>(l);
          info->ptMinTrackSize = {900, 710};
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
      : owner(static_cast<HWND>(o)), hidden(hide) {
    if (!IsWindow(owner))
      throw std::invalid_argument("GUI needs a valid engine owner window");
    try {
      if (options.enabled)
        show();
    } catch (...) {
      if (hwnd)
        DestroyWindow(hwnd);
      if (font)
        DeleteObject(font);
      throw;
    }
  }
  ~Impl() {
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
                           y, 980, 740, owner, nullptr,
                           GetModuleHandleW(nullptr), this);
    if (!hwnd)
      throw std::runtime_error("cannot create GUI window");
    const wchar_t *labels[]{L"世界时间",    L"流式资源",    L"联机",
                            L"Assets 资产", L"模型 / 材质", L"动作编辑",
                            L"粒子效果",    L"项目文件树",  L"Plugins 插件"};
    for (unsigned i = 0; i < panels.size(); ++i)
      tabs[i] = control(hwnd, L"BUTTON", labels[i], WorldTab + i,
                        12 + int(i) * 124, 12, 116, 30, WS_TABSTOP);
    summary = control(hwnd, L"STATIC", L"引擎准备中…", 0, 14, 52, 360, 42);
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
    populate();
    registered = true;
    layout();
    select(0);
    refresh(true);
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
    button(h, L"刷新", RefreshAssets, 375, 330);
    label(h, L"模型：OBJ / DFF / GIMI INI / PMX / PMD / 绑定 glTF", 4, 390);
    label(h, L"材质：MTL / RMEMAT；动作：VMD / VPD / RMEANIM", 4, 420);
    label(h, L"资源登记与编辑数据保存到项目目录；引用导入不会复制外部素材。", 4,
          460);
    h = panels[4].hwnd;
    label(h, L"模型沿用 Assets 导入；以下参数应用到最近加载的静态模型。", 4, 6);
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
    control(h, WC_TREEVIEWW, L"", ProjectTree, 4, 104, 650, 400,
            WS_BORDER | WS_VSCROLL | WS_TABSTOP | TVS_HASLINES |
                TVS_HASBUTTONS | TVS_LINESATROOT);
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
    dialog.lpstrFilter = L"资源文件\0*.obj;*.dff;*.ini;*.pmx;*.pmd;*.gltf;*."
                         L"glb;*.mtl;*.rmemat;*.png;*.jpg;*.jpeg;*.dds;*.vmd;*."
                         L"vpd;*.rmeanim;*.cs;*.rmeplugin\0全部文件\0*.*\0";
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
  }
  void layout() {
    if (!hwnd)
      return;
    RECT r{};
    GetClientRect(hwnd, &r);
    int width = std::max(690, int(r.right) - 190),
        height = std::max(510, int(r.bottom) - 132);
    for (unsigned i = 0; i < tabs.size(); ++i)
      if (tabs[i])
        MoveWindow(tabs[i], 12, 66 + int(i) * 43, 158, 35, TRUE);
    for (auto &p : panels)
      if (p.hwnd)
        MoveWindow(p.hwnd, 182, 66, width, height, TRUE);
    if (summary)
      MoveWindow(summary, 14, 8, int(r.right) - 28, 48, TRUE);
    if (feedbackLabel)
      MoveWindow(feedbackLabel, 182, int(r.bottom) - 56, width, 48, TRUE);
  }

  void select(unsigned index) {
    selected = index;
    for (unsigned i = 0; i < panels.size(); ++i)
      if (panels[i].hwnd)
        ShowWindow(panels[i].hwnd, i == index ? SW_SHOW : SW_HIDE);
  }
  void queue(Action action) {
    actions.push_back(std::move(action));
    ++queued;
  }
  void feedback(const std::string &message) {
    if (feedbackLabel)
      set(feedbackLabel, wide(message));
  }
  void command(unsigned id, unsigned notification) {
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
    if (id >= WorldTab && id <= PluginsTab) {
      select(id - WorldTab);
      return;
    }
    try {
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
void Window::material(const editor::Material &m) {
  for (unsigned i = 0; i < 3; ++i)
    set(impl->item(4, ColorR + i), decimal(m.color[i]));
  set(impl->item(4, Metallic), decimal(m.metallic));
  set(impl->item(4, Roughness), decimal(m.roughness));
  set(impl->item(4, TexturePath), wide(m.texture));
}
void Window::feedback(const std::string &s, bool) { impl->feedback(s); }
void Window::toggle() {
  if (impl->hwnd && IsWindowVisible(impl->hwnd))
    ShowWindow(impl->hwnd, SW_HIDE);
  else
    impl->show();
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
} // namespace rme::gui
