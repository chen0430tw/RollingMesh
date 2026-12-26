#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
// clang-format off
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <commdlg.h>
#include <objidl.h>
#include <shellapi.h>
#include <shlobj.h>
// clang-format on
#include "CharacterExport.hpp"
#include "rme/platform/Localization.hpp"
#include "rme/platform/WindowsIcon.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>
// GDI+ wants min / max in its own namespace when NOMINMAX is set.
namespace Gdiplus {
using std::max;
using std::min;
} // namespace Gdiplus
#include <gdiplus.h>

namespace fs = std::filesystem;
namespace rme::gui {
namespace {
const wchar_t *windowClass = L"RME_CharacterExport", *canvasClass = L"RME_CharacterMarks";
constexpr UINT_PTR pollTimer = 1;

LPCWSTR wideCursor(LPSTR id) { return reinterpret_cast<LPCWSTR>(id); } // the project builds without UNICODE

struct Target {
  const char *id;
  const wchar_t *label, *folder;
  bool face; // needs the features of the face
};
const std::array<Target, 6> targets{{{"sa", L"GTA San Andreas（DFF + TXD）", L"SA", false},
                                     {"vc", L"GTA Vice City（DFF + TXD）", L"VC", false},
                                     {"pes", L"实况足球 2021（整身模组）", L"PES2021", false},
                                     {"mmd", L"MMD（PMX，带表情和物理）", L"MMD", true},
                                     {"vrchat", L"VRChat（PC 和 Quest）", L"VRChat", true},
                                     {"live2d", L"Live2D（moc3 和分层 PSD）", L"Live2D", true}}};

std::wstring wide(const std::string &s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  std::wstring out(size_t(n), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n);
  return out;
}
std::string utf8(const std::wstring &s) {
  int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0, nullptr, nullptr);
  std::string out(size_t(n), '\0');
  WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n, nullptr, nullptr);
  return out;
}
std::wstring text(HWND h) {
  std::wstring s(size_t(GetWindowTextLengthW(h)) + 1, L'\0');
  s.resize(size_t(GetWindowTextW(h, s.data(), int(s.size()))));
  return s;
}
std::string readFile(const fs::path &p) {
  std::ifstream f(p, std::ios::binary);
  return {std::istreambuf_iterator<char>(f), {}};
}
bool present(const fs::path &p) {
  std::error_code e;
  return fs::exists(p, e);
}
bool samePath(const std::wstring &a, const std::wstring &b) {
  auto plain = [](const std::wstring &s) { return fs::path(s).lexically_normal().make_preferred().wstring(); };
  return _wcsicmp(plain(a).c_str(), plain(b).c_str()) == 0;
}

// ---- the few things needed from the pipeline's JSON files
size_t valueOf(const std::string &json, const std::string &key) {
  auto at = json.find("\"" + key + "\"");
  while (at != std::string::npos) {
    auto p = json.find_first_not_of(" \t\r\n", at + key.size() + 2);
    if (p != std::string::npos && json[p] == ':')
      return json.find_first_not_of(" \t\r\n", p + 1);
    at = json.find("\"" + key + "\"", at + 1);
  }
  return std::string::npos;
}
std::vector<double> numbers(const std::string &json, const std::string &key) {
  std::vector<double> out;
  auto p = valueOf(json, key);
  if (p == std::string::npos)
    return out;
  bool list = json[p] == '[';
  if (list)
    ++p;
  while (p < json.size()) {
    p = json.find_first_not_of(" \t\r\n,", p);
    if (p == std::string::npos || !(json[p] == '-' || (json[p] >= '0' && json[p] <= '9')))
      break;
    char *end = nullptr;
    out.push_back(std::strtod(json.c_str() + p, &end));
    p = size_t(end - json.c_str());
    if (!list)
      break;
  }
  return out;
}
// The value as written, from its bracket to the matching one.
std::string raw(const std::string &json, const std::string &key) {
  auto p = valueOf(json, key);
  if (p == std::string::npos || (json[p] != '[' && json[p] != '{'))
    return {};
  int depth = 0;
  for (auto q = p; q < json.size(); ++q) {
    depth += json[q] == '[' || json[q] == '{' ? 1 : json[q] == ']' || json[q] == '}' ? -1 : 0;
    if (!depth)
      return json.substr(p, q - p + 1);
  }
  return {};
}
std::string stringOf(const std::string &json, const std::string &key) {
  auto p = valueOf(json, key);
  std::string out;
  if (p == std::string::npos || json[p] != '"')
    return out;
  for (++p; p < json.size() && json[p] != '"'; ++p) {
    if (json[p] == '\\' && p + 1 < json.size())
      ++p;
    out += json[p];
  }
  return out;
}
std::string quoted(const std::string &s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\')
      out += '\\';
    if (static_cast<unsigned char>(c) >= 32)
      out += c;
  }
  return out + "\"";
}

// ---- the pipeline as a child process; its own children (Blender, Python) end with it
class Job {
  HANDLE process_ = nullptr, pipe_ = nullptr, job_ = nullptr;
  static std::wstring quote(const std::wstring &value) {
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (auto c : value) {
      if (c == L'\\') {
        ++slashes;
        continue;
      }
      out.append(slashes * (c == L'"' ? 2 : 1), L'\\');
      slashes = 0;
      if (c == L'"')
        out += L'\\';
      out += c;
    }
    out.append(slashes * 2, L'\\');
    return out + L'"';
  }
  void release() {
    for (auto h : {&process_, &pipe_, &job_}) {
      if (*h)
        CloseHandle(*h); // the job ends what is still in it when its last handle goes
      *h = nullptr;
    }
  }

public:
  ~Job() { release(); }
  bool active() const { return process_ != nullptr; }
  void start(const std::wstring &program, const std::vector<std::wstring> &arguments) {
    release();
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE write = nullptr;
    if (!CreatePipe(&pipe_, &write, &inherit, 1 << 18))
      throw std::runtime_error("CreatePipe");
    SetHandleInformation(pipe_, HANDLE_FLAG_INHERIT, 0);
    HANDLE none = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);
    job_ = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
    limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &limit, sizeof(limit));
    auto command = quote(program);
    for (auto &a : arguments)
      command += L" " + quote(a);
    // Only the two handles below go to the child, not whatever else the editor has open.
    HANDLE given[]{write, none};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<BYTE> memory(size);
    auto list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
    InitializeProcThreadAttributeList(list, 1, 0, &size);
    UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, given, sizeof(given), nullptr, nullptr);
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = none;
    startup.StartupInfo.hStdOutput = startup.StartupInfo.hStdError = write;
    startup.lpAttributeList = list;
    PROCESS_INFORMATION child{};
    // Below normal: the editor stays smooth while Blender works.
    BOOL ok = CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS | EXTENDED_STARTUPINFO_PRESENT, nullptr,
                             nullptr, &startup.StartupInfo, &child);
    DeleteProcThreadAttributeList(list);
    CloseHandle(write);
    CloseHandle(none);
    if (!ok) {
      release();
      throw std::runtime_error("CreateProcess");
    }
    if (!AssignProcessToJobObject(job_, child.hProcess)) {
      TerminateProcess(child.hProcess, 1);
      CloseHandle(child.hThread);
      CloseHandle(child.hProcess);
      release();
      throw std::runtime_error("AssignProcessToJobObject");
    }
    ResumeThread(child.hThread);
    CloseHandle(child.hThread);
    process_ = child.hProcess;
  }
  std::string read() {
    std::string out;
    DWORD ready = 0;
    while (pipe_ && PeekNamedPipe(pipe_, nullptr, 0, nullptr, &ready, nullptr) && ready) {
      auto at = out.size();
      out.resize(at + ready);
      DWORD got = 0;
      if (!ReadFile(pipe_, out.data() + at, ready, &got, nullptr))
        got = 0;
      out.resize(at + got);
      if (!got)
        break;
    }
    return out;
  }
  // The exit code once it has ended; read() what is left first, then finish().
  std::optional<DWORD> ended() const {
    DWORD code = 0;
    if (!process_ || WaitForSingleObject(process_, 0) == WAIT_TIMEOUT || !GetExitCodeProcess(process_, &code))
      return {};
    return code;
  }
  void finish() { release(); }
  void stop() {
    if (job_)
      TerminateJobObject(job_, 1);
  }
};

// ---- the marks, in metres on the standard-height figure, as in the profile's "marks"
enum Part : unsigned { EyeIn = 1, EyeOut = 2, EyeLow = 4, EyeHigh = 8, Eye = 15, Brow = 16, Mouth = 32, Chin = 64 };
struct Marks {
  double eye[4]{.030, .080, 1.54, 1.59}; // inner x, outer x, bottom, top
  double brow = 1.61, mouth = 1.49, chin = 1.45;
};
// The picture hi_wide.png shows x -0.3..0.3 and height 1.36..1.96.
struct Frame {
  double left = 0, top = 1, width = 1, height = 1;
};
constexpr Frame faceFrame{-.3, 1.96, .6, .6};
} // namespace

struct CharacterExport::Impl {
  HWND owner = nullptr, hwnd = nullptr, canvas = nullptr;
  std::function<void(const std::wstring &, bool)> notify;
  HFONT font = nullptr, bold = nullptr, mono = nullptr;
  HBRUSH page = CreateSolidBrush(RGB(250, 251, 253));
  unsigned dpi = 96;
  ULONG_PTR gdiplus = 0;
  fs::path repo;

  Job job;
  bool detectOnly = false, stopped = false, outputEdited = false, filling = false;
  std::string pending;          // output not yet ended by a newline
  int steps = 0, stepsDone = 0;
  bool photoReady = false, detectFailed = false, reasonNext = false;
  std::wstring reason;          // first line of what the failed step said, or the last line of all
  std::wstring status;          // Chinese key of the status line
  std::wstring statusTail;      // text after it that is not translated
  bool statusFailed = false;
  enum class State { None, Missing, Waiting, Done, Failed };
  std::array<State, 6> states{};
  std::array<std::wstring, 6> missing;
  std::vector<std::wstring> logTail;

  // what the canvas shows
  std::vector<int> pictures;    // combo rows: -1 the marks, otherwise a target's check picture
  int picture = -1;
  std::unique_ptr<Gdiplus::Bitmap> image, scaled;
  Frame frame = faceFrame;
  double viewX = 0, viewZ = 0, viewSize = 1;
  bool found = false;           // marks come from a detection rather than being a starting guess
  Marks marks, dragStart;
  unsigned edited = 0;          // Eye, Brow, Mouth, Chin set by hand
  std::optional<std::array<double, 3>> skin, hair; // set by hand
  std::array<double, 3> shownSkin{}, shownHair{};
  bool coatFound = false, skirtFound = false, withoutCoat = false, withoutSkirt = false;
  std::string keptCut, keptTriangles, keptJaw; // from a profile edited by hand
  bool changed = false;         // marks differ from what the last run used
  unsigned drag = 0, active = 0;
  bool panning = false, mirrored = false, moved = false;
  unsigned editedStart = 0;
  int picking = 0;              // 1 skin, 2 hair
  POINT dragFrom{};
  double panX = 0, panZ = 0;

  int px(double v) const { return int(std::lround(v * dpi / 96)); }
  HWND item(unsigned id) const { return GetDlgItem(hwnd, int(id)); }
  bool checked(unsigned id) const { return SendMessageW(item(id), BM_GETCHECK, 0, 0) == BST_CHECKED; }
  void check(unsigned id, bool on) { SendMessageW(item(id), BM_SETCHECK, on ? BST_CHECKED : BST_UNCHECKED, 0); }

  // ---- paths
  static fs::path findRepo() {
    wchar_t exe[32768]{};
    GetModuleFileNameW(nullptr, exe, 32768);
    for (fs::path p = fs::path(exe).parent_path();; p = p.parent_path()) {
      if (present(p / L"tools/character_pipeline/pipeline.py"))
        return p;
      if (p == p.parent_path())
        break;
    }
#ifdef RME_SOURCE_DIR
    fs::path built = wide(RME_SOURCE_DIR);
    if (present(built / L"tools/character_pipeline/pipeline.py"))
      return built.make_preferred();
#endif
    return {};
  }
  // Several Pythons may be installed: the first one that has what the pipeline needs, or else
  // the first of all, with which the pipeline says what is lacking.
  static bool equipped(const std::wstring &python) {
    std::wstring command = L"\"" + python + L"\" -c \"import sys,importlib.util as u;"
                           L"sys.exit(not all(map(u.find_spec,('numpy','scipy','PIL'))))\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(python.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &startup, &child))
      return false;
    CloseHandle(child.hThread);
    DWORD code = 1;
    if (WaitForSingleObject(child.hProcess, 5000) == WAIT_OBJECT_0)
      GetExitCodeProcess(child.hProcess, &code);
    else
      TerminateProcess(child.hProcess, 1);
    CloseHandle(child.hProcess);
    return code == 0;
  }
  std::wstring python;
  std::wstring findPython() {
    if (auto given = _wgetenv(L"RME_PYTHON"); given && *given)
      return given;
    if (!python.empty() && present(python))
      return python;
    std::vector<std::wstring> all;
    std::wstring path(size_t(GetEnvironmentVariableW(L"PATH", nullptr, 0)), L'\0');
    path.resize(size_t(GetEnvironmentVariableW(L"PATH", path.data(), DWORD(path.size()))));
    std::wstringstream folders(path);
    for (std::wstring f; std::getline(folders, f, L';');)
      if (!f.empty())
        all.push_back((fs::path(f) / L"python.exe").wstring());
#ifdef RME_PYTHON_EXECUTABLE
    all.push_back(fs::path(wide(RME_PYTHON_EXECUTABLE)).make_preferred().wstring());
#endif
    if (auto local = _wgetenv(L"LOCALAPPDATA")) {
      std::error_code e;
      for (auto &d : fs::directory_iterator(fs::path(local) / L"Programs/Python", e))
        all.push_back((d.path() / L"python.exe").wstring());
    }
    std::wstring first;
    for (auto &c : all) {
      if (GetFileAttributesW(c.c_str()) == INVALID_FILE_ATTRIBUTES)
        continue;
      if (first.empty())
        first = c;
      if (equipped(c))
        return python = c;
    }
    return first; // not remembered: packages may be installed before the next try
  }
  // RME_CHARACTER_PIPELINE names a stand-in for automated checks.
  fs::path pipeline() const {
    auto given = _wgetenv(L"RME_CHARACTER_PIPELINE");
    return given && *given ? fs::path(given) : repo / L"tools/character_pipeline/pipeline.py";
  }
  fs::path output() const { return text(item(CxOutput)); }
  std::wstring name() const { return text(item(CxName)); }
  fs::path profileFile() const { return output() / (name() + L"-profile.json"); }
  fs::path checkPicture(int i) const { return output() / (name() + targets[size_t(i)].folder + L"-check.png"); }

  // ---- building the window
  HWND make(const wchar_t *cls, const wchar_t *label, DWORD style, unsigned id, DWORD ex = 0) {
    return CreateWindowExW(ex, cls, tr(label), WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, hwnd,
                           reinterpret_cast<HMENU>(UINT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
  }
  void build() {
    const wchar_t *labels[]{L"模型（绑好骨骼的 GLB）", L"英文名（用在文件名里）", L"显示的名字", L"输出文件夹", L"导出格式", L"查看"};
    for (unsigned i = 0; i < std::size(labels); ++i)
      make(L"STATIC", labels[i], SS_LEFT | SS_NOPREFIX, CxLabelFirst + i);
    auto edit = [&](unsigned id) { make(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, id, WS_EX_CLIENTEDGE); };
    auto button = [&](const wchar_t *label, unsigned id) { make(L"BUTTON", label, WS_TABSTOP | BS_PUSHBUTTON, id); };
    edit(CxSource);
    button(L"浏览…", CxBrowseSource);
    edit(CxName);
    edit(CxDisplay);
    edit(CxOutput);
    button(L"浏览…", CxBrowseOutput);
    SendMessageW(item(CxName), EM_SETLIMITTEXT, 20, 0);
    for (unsigned i = 0; i < targets.size(); ++i) {
      make(L"BUTTON", targets[i].label, WS_TABSTOP | BS_AUTOCHECKBOX, CxTargetFirst + i);
      make(L"STATIC", L"", SS_RIGHT | SS_NOPREFIX | SS_ENDELLIPSIS, CxStateFirst + i);
    }
    button(L"识别五官", CxDetect);
    button(L"开始导出", CxExport);
    button(L"停止", CxStop);
    make(PROGRESS_CLASSW, L"", 0, CxProgress);
    make(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, CxStatus);
    make(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, CxLog, WS_EX_CLIENTEDGE);
    SendMessageW(item(CxLog), EM_SETLIMITTEXT, 0, 0);
    button(L"打开输出文件夹", CxOpenFolder);
    make(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, CxPicture);
    button(L"完整画面", CxWholeView);
    canvas = CreateWindowExW(0, canvasClass, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 10, 10, hwnd,
                             reinterpret_cast<HMENU>(UINT_PTR(CxCanvas)), GetModuleHandleW(nullptr), this);
    make(L"BUTTON", L"外套会飘动", WS_TABSTOP | BS_AUTOCHECKBOX, CxCoat);
    make(L"BUTTON", L"裙子会飘动", WS_TABSTOP | BS_AUTOCHECKBOX, CxSkirt);
    button(L"从图上取肤色", CxPickSkin);
    button(L"从图上取发色", CxPickHair);
    button(L"恢复自动识别", CxReset);
    make(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, CxHint);
    fonts();
    findMissing();
    for (unsigned i = 0; i < targets.size(); ++i)
      check(CxTargetFirst + i, states[i] != State::Missing);
    if (repo.empty())
      say(L"找不到角色流程 tools/character_pipeline，请用完整的 RollingMesh 目录运行", true);
    else
      say(L"选一个模型，先识别五官看看标记对不对，再开始导出");
    listPictures();
    enable();
  }
  void fonts() {
    HFONT old[]{font, bold, mono};
    auto f = [&](int size, int weight, const wchar_t *face) {
      return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                         CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
    };
    font = f(13, FW_NORMAL, L"Microsoft YaHei UI");
    bold = f(13, FW_SEMIBOLD, L"Microsoft YaHei UI");
    mono = f(12, FW_NORMAL, L"Microsoft YaHei UI");
    for (auto h = GetWindow(hwnd, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT)) {
      auto id = unsigned(GetDlgCtrlID(h));
      SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(id == CxLabelFirst + 4 || id == CxExport ? bold : id == CxLog ? mono : font), TRUE);
    }
    for (auto o : old)
      if (o)
        DeleteObject(o);
  }
  void layout() {
    RECT r{};
    GetClientRect(hwnd, &r);
    const int m = px(14), gap = px(8), row = px(26), label = px(18), left = px(400), x = m, w = left - m;
    auto put = [&](unsigned id, int X, int Y, int W, int H) { MoveWindow(item(id), X, Y, std::max(W, 1), std::max(H, 1), TRUE); };
    int y = px(12), side = px(76);
    put(CxLabelFirst, x, y, w, label);
    y += label + px(2);
    put(CxSource, x, y, w - side - gap, row);
    put(CxBrowseSource, x + w - side, y, side, row);
    y += row + gap;
    int half = (w - gap) / 2;
    put(CxLabelFirst + 1, x, y, half, label);
    put(CxLabelFirst + 2, x + half + gap, y, half, label);
    y += label + px(2);
    put(CxName, x, y, half, row);
    put(CxDisplay, x + half + gap, y, half, row);
    y += row + gap;
    put(CxLabelFirst + 3, x, y, w, label);
    y += label + px(2);
    put(CxOutput, x, y, w - side - gap, row);
    put(CxBrowseOutput, x + w - side, y, side, row);
    y += row + px(12);
    put(CxLabelFirst + 4, x, y, w, label);
    y += label + px(4);
    for (unsigned i = 0; i < targets.size(); ++i) {
      put(CxTargetFirst + i, x, y, px(262), px(22));
      put(CxStateFirst + i, x + px(264), y + px(2), w - px(264), px(20));
      y += px(24);
    }
    y += px(8);
    int third = (w - 2 * gap) / 3;
    put(CxDetect, x, y, third, px(30));
    put(CxExport, x + third + gap, y, third, px(30));
    put(CxStop, x + 2 * (third + gap), y, w - 2 * (third + gap), px(30));
    y += px(30) + gap;
    put(CxProgress, x, y, w, px(8));
    y += px(8) + px(6);
    put(CxStatus, x, y, w, px(54));
    y += px(54) + px(4);
    int bottom = r.bottom - px(12);
    put(CxLog, x, y, w, bottom - row - gap - y);
    put(CxOpenFolder, x, bottom - row, px(150), row);

    int rx = left + px(16), rw = r.right - rx - m, ry = px(12);
    put(CxLabelFirst + 5, rx, ry + px(4), px(40), label);
    put(CxPicture, rx + px(44), ry, px(260), px(300));
    put(CxWholeView, rx + rw - px(100), ry, px(100), row);
    ry += row + gap;
    int tools = px(28) + gap + px(38);
    put(CxCanvas, rx, ry, rw, bottom - tools - gap - ry);
    ry = bottom - tools;
    int bx = rx;
    auto dc = GetDC(hwnd); // as wide as the texts of the language need
    auto old = SelectObject(dc, font);
    for (auto id : {CxCoat, CxSkirt, CxPickSkin, CxPickHair, CxReset}) {
      auto s = text(item(id));
      SIZE size{};
      GetTextExtentPoint32W(dc, s.c_str(), int(s.size()), &size);
      put(id, bx, ry, size.cx + px(26), px(28));
      bx += size.cx + px(26) + px(8);
    }
    SelectObject(dc, old);
    ReleaseDC(hwnd, dc);
    put(CxHint, rx, ry + px(28) + gap, rw, px(38));
    scaled.reset();
    InvalidateRect(hwnd, nullptr, TRUE);
  }

  // ---- texts
  void say(const std::wstring &key, bool failed = false, const std::wstring &tail = {}) {
    status = key;
    statusTail = tail;
    statusFailed = failed;
    showStatus();
  }
  void showStatus() {
    auto shown = tr(status) + statusTail;
    if (text(item(CxStatus)) != shown)
      SetWindowTextW(item(CxStatus), shown.c_str());
    InvalidateRect(item(CxStatus), nullptr, TRUE);
  }
  void showStates() {
    for (unsigned i = 0; i < targets.size(); ++i) {
      std::wstring s = states[i] == State::Missing   ? tr(std::wstring(L"缺少")) + L" " + missing[i]
                       : states[i] == State::Waiting ? tr(std::wstring(L"进行中"))
                       : states[i] == State::Done    ? tr(std::wstring(L"完成"))
                       : states[i] == State::Failed  ? tr(std::wstring(L"失败"))
                                                     : L"";
      SetWindowTextW(item(CxStateFirst + i), s.c_str());
      InvalidateRect(item(CxStateFirst + i), nullptr, TRUE);
    }
  }
  void showHint() {
    std::wstring key;
    if (picture >= 0)
      key = L"检查图：滚轮缩放，按住拖动平移";
    else if (!image)
      key = L"识别五官后，这里会显示脸部和标记";
    else if (picking)
      key = picking == 1 ? L"在图上点一下脸上的皮肤（右键取消）" : L"在图上点一下头发（右键取消）";
    else if (changed)
      key = L"标记已改：点「识别五官」看结果，或直接开始导出";
    else
      key = L"拖动红框、眉毛、嘴和下巴的线来修正；滚轮缩放，按住空白处平移，方向键微调";
    SetWindowTextW(item(CxHint), tr(key).c_str());
  }
  void findMissing() {
    auto refs = repo / L"out/profiling/character_refs";
    auto need = [&](unsigned i, const fs::path &p) {
      if (states[i] != State::Missing && !present(p)) {
        states[i] = State::Missing;
        missing[i] = p.filename().wstring();
      }
    };
    for (unsigned i = 0; i < targets.size(); ++i)
      if (states[i] == State::Missing)
        states[i] = State::None;
    need(0, repo / L"vulkan/assets/GTA3IMG/ALI4.dff");
    need(1, repo / L"vulkan/assets/GTA3IMG/ALI4.dff");
    need(1, refs / L"vcdata.ms");
    need(2, refs / L"pesbones.json");
    showStates();
  }
  void enable() {
    bool idle = !job.active(), ready = idle && !repo.empty();
    for (unsigned id : {CxSource, CxBrowseSource, CxName, CxDisplay, CxOutput, CxBrowseOutput})
      EnableWindow(item(id), idle);
    for (unsigned i = 0; i < targets.size(); ++i)
      EnableWindow(item(CxTargetFirst + i), idle && states[i] != State::Missing);
    EnableWindow(item(CxDetect), ready);
    EnableWindow(item(CxExport), ready);
    EnableWindow(item(CxStop), !idle);
    bool face = idle && picture < 0 && image;
    EnableWindow(item(CxPickSkin), face);
    EnableWindow(item(CxPickHair), face);
    EnableWindow(item(CxReset), face && (edited || skin || hair || withoutCoat || withoutSkirt));
    EnableWindow(item(CxCoat), face && (coatFound || withoutCoat));
    EnableWindow(item(CxSkirt), face && (skirtFound || withoutSkirt));
    check(CxCoat, coatFound && !withoutCoat);
    check(CxSkirt, skirtFound && !withoutSkirt);
    EnableWindow(item(CxOpenFolder), present(output()));
    showHint();
  }

  // ---- choosing files
  void setText(unsigned id, const std::wstring &s) {
    filling = true;
    SetWindowTextW(item(id), s.c_str());
    filling = false;
  }
  void chooseSource(const std::wstring &file) {
    setText(CxSource, file);
    std::wstring n;
    for (auto c : fs::path(file).stem().wstring())
      if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (!n.empty() && ((c >= L'0' && c <= L'9') || c == L'_')))
        n += c;
    n.resize(std::min<size_t>(n.size(), 20));
    if (n.empty())
      n = L"Character";
    n[0] = wchar_t(towupper(n[0]));
    setText(CxName, n);
    setText(CxDisplay, L"");
    outputEdited = false;
    defaultOutput();
    reload();
  }
  void defaultOutput() {
    if (!outputEdited && !repo.empty())
      setText(CxOutput, (repo / L"out/exports/characters" / name()).make_preferred().wstring());
  }
  void browseSource() {
    std::wstring file;
    if (auto given = _wgetenv(L"RME_TEST_OPEN"); given && *given)
      file = given;
    else {
      wchar_t path[32768]{};
      OPENFILENAMEW dialog{sizeof(dialog)};
      dialog.hwndOwner = hwnd;
      dialog.lpstrFile = path;
      dialog.nMaxFile = 32768;
      dialog.lpstrFilter = L"GLB / glTF\0*.glb;*.gltf\0";
      dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
      if (!GetOpenFileNameW(&dialog))
        return;
      file = path;
    }
    chooseSource(file);
  }
  void browseOutput() {
    IFileOpenDialog *dialog = nullptr;
    auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) {
      dialog->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR);
      IShellItem *chosen = nullptr;
      PWSTR path = nullptr;
      if (SUCCEEDED(dialog->Show(hwnd)) && SUCCEEDED(dialog->GetResult(&chosen)) &&
          SUCCEEDED(chosen->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        setText(CxOutput, path);
        outputEdited = true;
        CoTaskMemFree(path);
        reload();
      }
      if (chosen)
        chosen->Release();
      dialog->Release();
    }
    if (SUCCEEDED(com))
      CoUninitialize();
  }

  // ---- what an earlier run left in the output folder
  bool sameSource() const {
    auto kept = readFile(profileFile());
    return !kept.empty() && samePath(wide(stringOf(kept, "source")), text(item(CxSource)));
  }
  void forget() {
    image.reset();
    scaled.reset();
    found = changed = photoReady = false;
    marks = {};
    edited = 0;
    skin.reset();
    hair.reset();
    coatFound = skirtFound = withoutCoat = withoutSkirt = false;
    keptCut.clear();
    keptTriangles.clear();
    keptJaw.clear();
    picking = 0;
    picture = -1;
  }
  void reload() {
    if (job.active())
      return;
    forget();
    for (auto &s : states)
      if (s != State::Missing)
        s = State::None;
    if (!name().empty() && sameSource()) {
      auto kept = readFile(profileFile());
      if (text(item(CxDisplay)).empty() && stringOf(kept, "display") != utf8(name()))
        setText(CxDisplay, wide(stringOf(kept, "display")));
      keptTriangles = raw(kept, "triangles");
      if (auto jaw = numbers(kept, "jaw"); !jaw.empty())
        keptJaw = std::to_string(jaw[0]);
      auto set = raw(kept, "marks"), without = raw(kept, "without");
      withoutCoat = without.find("\"coat\"") != std::string::npos;
      withoutSkirt = without.find("\"skirt\"") != std::string::npos;
      if (auto cut = numbers(set, "cut"); !cut.empty())
        keptCut = std::to_string(cut[0]);
      auto colour = [&](const char *key, std::optional<std::array<double, 3>> &to) {
        if (auto v = numbers(set, key); v.size() == 3)
          to = std::array<double, 3>{v[0], v[1], v[2]};
      };
      colour("skin", skin);
      colour("hair", hair);
      Marks own;
      if (auto v = numbers(set, "eye"); v.size() == 4) {
        std::copy(v.begin(), v.end(), own.eye);
        edited |= Eye;
      }
      for (auto [key, part, to] : {std::tuple{"brow", Brow, &own.brow}, {"mouth", Mouth, &own.mouth}, {"chin", Chin, &own.chin}})
        if (auto v = numbers(set, key); v.size() == 1) {
          *to = v[0];
          edited |= part;
        }
      marks = own;
      loadMarks();
      for (unsigned i = 0; i < targets.size(); ++i)
        if (states[i] != State::Missing && present(output() / (name() + targets[i].folder + L".zip")))
          states[i] = State::Done;
    }
    showStates();
    listPictures();
    showPicture(-1);
  }
  // The features the last detection found; what was set by hand stays.
  void loadMarks() {
    auto json = readFile(output() / L"_work/character.json");
    found = !json.empty();
    if (!found)
      return;
    auto eye = numbers(json, "eye"), brow = numbers(json, "brow"), mouth = numbers(json, "mouth"), chin = numbers(json, "chin");
    if (eye.size() != 4 || brow.size() != 1 || mouth.size() != 1 || chin.size() != 1) {
      found = false;
      return;
    }
    if (!(edited & Eye))
      std::copy(eye.begin(), eye.end(), marks.eye);
    if (!(edited & Brow))
      marks.brow = brow[0];
    if (!(edited & Mouth))
      marks.mouth = mouth[0];
    if (!(edited & Chin))
      marks.chin = chin[0];
    if (auto v = numbers(json, "skin"); v.size() == 3)
      std::copy(v.begin(), v.end(), shownSkin.begin());
    if (auto v = numbers(json, "hair"); v.size() == 3)
      std::copy(v.begin(), v.end(), shownHair.begin());
    auto cloth = raw(json, "cloth");
    coatFound = cloth.find("\"coat\"") != std::string::npos;
    skirtFound = cloth.find("\"skirt\"") != std::string::npos;
  }
  void writeProfile() {
    fs::create_directories(output());
    char buffer[200];
    std::vector<std::string> set;
    auto add = [&](const char *format, auto... v) {
      std::snprintf(buffer, sizeof(buffer), format, v...);
      set.push_back(buffer);
    };
    if (edited & Eye)
      add("\"eye\": [%.4f, %.4f, %.4f, %.4f]", marks.eye[0], marks.eye[1], marks.eye[2], marks.eye[3]);
    if (edited & Brow)
      add("\"brow\": %.4f", marks.brow);
    if (edited & Mouth)
      add("\"mouth\": %.4f", marks.mouth);
    if (edited & Chin)
      add("\"chin\": %.4f", marks.chin);
    if (skin)
      add("\"skin\": [%.4f, %.4f, %.4f]", (*skin)[0], (*skin)[1], (*skin)[2]);
    if (hair)
      add("\"hair\": [%.4f, %.4f, %.4f]", (*hair)[0], (*hair)[1], (*hair)[2]);
    if (!keptCut.empty())
      set.push_back("\"cut\": " + keptCut);
    std::string json = "{\n  \"name\": " + quoted(utf8(name()));
    auto display = text(item(CxDisplay));
    json += ",\n  \"display\": " + quoted(utf8(display.empty() ? name() : display));
    json += ",\n  \"source\": " + quoted(utf8(fs::path(text(item(CxSource))).generic_wstring()));
    if (!set.empty()) {
      json += ",\n  \"marks\": {";
      for (size_t i = 0; i < set.size(); ++i)
        json += (i ? ", " : "") + set[i];
      json += "}";
    }
    if (withoutCoat || withoutSkirt)
      json += std::string(",\n  \"without\": [") + (withoutCoat ? "\"coat\"" : "") + (withoutCoat && withoutSkirt ? ", " : "") +
              (withoutSkirt ? "\"skirt\"" : "") + "]";
    if (!keptTriangles.empty())
      json += ",\n  \"triangles\": " + keptTriangles;
    if (!keptJaw.empty())
      json += ",\n  \"jaw\": " + keptJaw;
    json += "\n}\n";
    std::ofstream f(profileFile(), std::ios::binary | std::ios::trunc);
    f << json;
    if (!f.flush())
      throw std::runtime_error("profile");
  }

  // ---- running
  void start(bool onlyMarks) {
    if (job.active() || repo.empty())
      return;
    auto source = text(item(CxSource)), n = name();
    if (source.empty() || !present(source)) {
      say(L"请先选择 GLB 模型文件", true);
      return;
    }
    bool good = !n.empty() && n.size() <= 20 && ((n[0] >= L'a' && n[0] <= L'z') || (n[0] >= L'A' && n[0] <= L'Z'));
    for (auto c : n)
      good = good && ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'_');
    if (!good) {
      say(L"英文名只能用英文字母、数字和下划线，字母开头，最多 20 个字符", true);
      return;
    }
    if (!output().is_absolute()) {
      say(L"请填写完整的输出文件夹路径", true);
      return;
    }
    std::wstring list;
    bool overwrites = false;
    findMissing();
    if (onlyMarks)
      list = L"marks";
    else
      for (unsigned i = 0; i < targets.size(); ++i)
        if (checked(CxTargetFirst + i) && states[i] != State::Missing) {
          list += (list.empty() ? L"" : L",") + wide(targets[i].id);
          overwrites = overwrites || present(output() / (n + targets[i].folder));
        }
    if (list.empty()) {
      say(L"请至少勾选一种导出格式", true);
      return;
    }
    // A folder made from another model, or by hand: its files would be replaced.
    if (!sameSource()) {
      if ((overwrites || present(output() / L"_work/character.json")) &&
          MessageBoxW(hwnd, tr(L"输出文件夹里已经有这个名字的角色，继续会覆盖同名文件。要继续吗？"), tr(L"导出角色"),
                      MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
        return;
      if (image) // marks shown belong to another model or folder
        forget();
    }
    auto program = findPython();
    if (program.empty()) {
      say(L"找不到 Python 3，请先安装", true);
      return;
    }
    try {
      writeProfile();
    } catch (const std::exception &) {
      say(L"无法写入输出文件夹", true);
      return;
    }
    detectOnly = onlyMarks;
    stopped = photoReady = detectFailed = reasonNext = false;
    steps = stepsDone = 0;
    reason.clear();
    pending.clear();
    SetWindowTextW(item(CxLog), L"");
    if (!onlyMarks)
      for (unsigned i = 0; i < targets.size(); ++i)
        if (states[i] != State::Missing)
          states[i] = checked(CxTargetFirst + i) ? State::Waiting : State::None;
    showStates();
    SendMessageW(item(CxProgress), PBM_SETPOS, 0, 0);
    try {
      job.start(program, {L"-u", L"-X", L"utf8", pipeline().wstring(), L"--profile",
                         profileFile().wstring(), L"--out", output().wstring(), L"--targets", list, L"--progress"});
    } catch (const std::exception &) {
      for (auto &s : states)
        if (s == State::Waiting)
          s = State::None;
      showStates();
      say(L"无法启动角色流程", true);
      return;
    }
    changed = false;
    picking = 0;
    say(onlyMarks ? L"正在识别五官…" : L"正在导出…");
    SetTimer(hwnd, pollTimer, 100, nullptr);
    enable();
  }
  void log(const std::wstring &line) {
    auto h = item(CxLog);
    auto end = GetWindowTextLengthW(h);
    SendMessageW(h, EM_SETSEL, WPARAM(end), end);
    SendMessageW(h, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>((line + L"\r\n").c_str()));
  }
  void line(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n'))
      s.pop_back();
    if (s.empty())
      return;
    if (s[0] != '@') {
      auto w = wide(s);
      log(w);
      // What the first failed step said last tells most; its log file is named right after it.
      if (w.starts_with(L"  日志："))
        reasonNext = false;
      else if (reasonNext || steps == 0)
        reason = w;
      if (s.starts_with("  失败 ") && reason.empty())
        reasonNext = true;
      return;
    }
    auto space = s.find(' ');
    auto what = s.substr(1, space - 1), which = space == std::string::npos ? std::string() : s.substr(space + 1);
    if (what == "plan") {
      steps = std::atoi(which.c_str());
      reason.clear();
      SendMessageW(item(CxProgress), PBM_SETRANGE32, 0, std::max(steps, 1));
    } else if (what == "done" || what == "skip" || what == "fail") {
      bool ok = what != "fail";
      SendMessageW(item(CxProgress), PBM_SETPOS, WPARAM(++stepsDone), 0);
      if (which == "face_photo")
        photoReady = ok;
      if (which == "detect") {
        detectFailed = !ok && photoReady;
        if (ok || photoReady) {
          loadMarks();
          loadPicture(-1);
        }
      }
      if (which.starts_with("pack_"))
        for (unsigned i = 0; i < targets.size(); ++i)
          if (which.substr(5) == targets[i].id)
            states[i] = ok ? State::Done : State::Failed;
      showStates();
    } else
      return;
    if (steps)
      say(detectOnly ? L"正在识别五官…" : L"正在导出…", false, L"  " + std::to_wstring(stepsDone) + L" / " + std::to_wstring(steps));
  }
  void poll() {
    auto code = job.ended(); // asked before reading, so nothing written before the end is lost
    pending += job.read();
    size_t from = 0;
    for (size_t at; (at = pending.find('\n', from)) != std::string::npos; from = at + 1)
      line(pending.substr(from, at - from));
    pending.erase(0, from);
    if (!code)
      return;
    if (!pending.empty())
      line(std::exchange(pending, {}));
    KillTimer(hwnd, pollTimer);
    job.finish();
    ended(*code);
  }
  void ended(DWORD code) {
    for (auto &s : states)
      if (s == State::Waiting)
        s = stopped ? State::None : State::Failed;
    bool failed = false;
    if (stopped)
      say(L"已停止。做完的步骤会保留，再次开始时跳过");
    else if (detectFailed) {
      failed = true;
      changed = false;
      // "ERROR 认不出眼睛。请看 …" → which one
      auto a = reason.find(L"认不出"), b = reason.find(L"。");
      bool colour = reason.find(L"肤色") != std::wstring::npos;
      auto which = a != std::wstring::npos && b != std::wstring::npos && b > a ? L"（" + reason.substr(a, b - a) + L"）" : std::wstring();
      say(colour ? L"有的地方认不出来。请点「从图上取肤色」取一次颜色，再点「识别五官」"
                 : L"有的地方认不出来。请把图上的标记拖到正确位置，再点「识别五官」",
          true, language() == Language::Chinese ? which : L"");
    } else if (code == 0)
      say(detectOnly ? L"识别完成。看看标记对不对，不对就直接拖动" : L"导出完成");
    else {
      failed = true;
      say(steps ? L"有步骤失败，没有失败的格式已经导出：" : L"没有开始：", true, reason);
    }
    showStates();
    listPictures();
    enable();
    InvalidateRect(canvas, nullptr, FALSE);
    if (notify && !detectOnly && !stopped)
      notify(tr(std::wstring(failed ? L"导出角色：有步骤失败" : L"导出角色：完成")) + L"  " + output().wstring(), failed);
  }

  // ---- pictures
  void listPictures() {
    pictures = {-1};
    for (int i = 0; i < int(targets.size()); ++i)
      if (!name().empty() && present(checkPicture(i)) && (states[size_t(i)] == State::Done || states[size_t(i)] == State::Failed))
        pictures.push_back(i);
    auto box = item(CxPicture);
    SendMessageW(box, CB_RESETCONTENT, 0, 0);
    int chosen = 0;
    for (size_t i = 0; i < pictures.size(); ++i) {
      auto label = pictures[i] < 0 ? tr(std::wstring(L"识别标记")) : tr(std::wstring(L"检查图")) + L"  " + targets[size_t(pictures[i])].folder;
      SendMessageW(box, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
      if (pictures[i] == picture)
        chosen = int(i);
    }
    SendMessageW(box, CB_SETCURSEL, WPARAM(chosen), 0);
    if (pictures[size_t(chosen)] != picture)
      loadPicture(-1);
  }
  void showPicture(int which) {
    loadPicture(which);
    for (size_t i = 0; i < pictures.size(); ++i)
      if (pictures[i] == which)
        SendMessageW(item(CxPicture), CB_SETCURSEL, i, 0);
    enable();
  }
  void loadPicture(int which) {
    picture = which;
    picking = 0;
    image.reset();
    scaled.reset();
    auto file = which < 0 ? output() / L"_work/hi_wide.png" : checkPicture(which);
    if (present(file) && (which >= 0 || found || photoReady)) {
      Gdiplus::Bitmap source(file.c_str());
      double w = source.GetWidth(), h = source.GetHeight();
      if (source.GetLastStatus() == Gdiplus::Ok && w > 0 && h > 0) {
        double s = std::min(1., 2400 / std::max(w, h));
        image = std::make_unique<Gdiplus::Bitmap>(std::max(1, int(w * s)), std::max(1, int(h * s)), PixelFormat32bppPARGB);
        Gdiplus::Graphics g(image.get());
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        g.DrawImage(&source, 0, 0, INT(image->GetWidth()), INT(image->GetHeight()));
        frame = which < 0 ? faceFrame : Frame{0, 1, w / h, 1};
      }
    }
    whole(which < 0);
    InvalidateRect(canvas, nullptr, FALSE);
    showHint();
  }
  // Fits the picture; closeUp shows the face instead of the whole head picture.
  void whole(bool closeUp) {
    viewX = frame.left + frame.width / 2;
    viewZ = frame.top - frame.height / 2;
    RECT r{};
    GetClientRect(canvas, &r);
    double aspect = double(std::max(1L, r.right)) / std::max(1L, r.bottom);
    viewSize = std::max(frame.height, frame.width / aspect);
    if (closeUp && image) {
      viewX = 0;
      viewZ = (marks.chin + marks.brow) / 2 + .015;
      viewSize = std::max(marks.brow - marks.chin + .10, .30 / aspect);
    }
    scaled.reset();
    InvalidateRect(canvas, nullptr, FALSE);
  }
  double scale() const { // pixels per unit
    RECT r{};
    GetClientRect(canvas, &r);
    return std::max(1L, r.bottom) / viewSize;
  }
  POINT toPixel(double x, double z) const {
    RECT r{};
    GetClientRect(canvas, &r);
    auto s = scale();
    return {LONG(std::lround(r.right / 2. + (x - viewX) * s)), LONG(std::lround(r.bottom / 2. - (z - viewZ) * s))};
  }
  std::array<double, 2> toPicture(POINT p) const {
    RECT r{};
    GetClientRect(canvas, &r);
    auto s = scale();
    return {viewX + (p.x - r.right / 2.) / s, viewZ - (p.y - r.bottom / 2.) / s};
  }

  // ---- marks under the mouse
  unsigned hit(POINT p, bool &left) const {
    if (picture >= 0 || !image)
      return 0;
    const int t = px(7);
    left = toPicture(p)[0] < 0;
    auto a = toPixel(left ? -marks.eye[1] : marks.eye[0], marks.eye[3]), b = toPixel(left ? -marks.eye[0] : marks.eye[1], marks.eye[2]);
    auto level = [&](double z, double x0, double x1) {
      auto u = toPixel(x0, z), v = toPixel(x1, z);
      return std::abs(p.y - u.y) <= t && p.x >= u.x - t && p.x <= v.x + t;
    };
    // The brow may sit right on the box: the nearer line wins.
    double e0 = left ? -marks.eye[1] : marks.eye[0], e1 = left ? -marks.eye[0] : marks.eye[1];
    if (level(marks.brow, e0, e1) && std::abs(p.y - toPixel(0, marks.brow).y) < std::abs(p.y - a.y))
      return Brow;
    if (level(marks.mouth, -.03, .03) && !(level(marks.chin, -.03, .03) && std::abs(p.y - toPixel(0, marks.chin).y) < std::abs(p.y - toPixel(0, marks.mouth).y)))
      return Mouth;
    if (level(marks.chin, -.03, .03))
      return Chin;
    if (p.x < a.x - t || p.x > b.x + t || p.y < a.y - t || p.y > b.y + t)
      return 0;
    // Edges reach at most a third into a small box, so that its middle still moves it.
    int tx = std::min<int>(t, std::max(1L, (b.x - a.x) / 3)), ty = std::min<int>(t, std::max(1L, (b.y - a.y) / 3));
    unsigned part = 0;
    if (p.x <= a.x + tx)
      part |= left ? EyeOut : EyeIn;
    else if (p.x >= b.x - tx)
      part |= left ? EyeIn : EyeOut;
    if (p.y <= a.y + ty)
      part |= EyeHigh;
    else if (p.y >= b.y - ty)
      part |= EyeLow;
    return part ? part : unsigned(Eye);
  }
  static LPCWSTR cursorOf(unsigned part, bool left) {
    if (part == Eye)
      return wideCursor(IDC_SIZEALL);
    if (part & (Brow | Mouth | Chin))
      return wideCursor(IDC_SIZENS);
    bool x = part & (EyeIn | EyeOut), z = part & (EyeLow | EyeHigh);
    if (x && z) {
      bool right = bool(part & EyeOut) != left, high = part & EyeHigh;
      return right == high ? wideCursor(IDC_SIZENESW) : wideCursor(IDC_SIZENWSE);
    }
    return x ? wideCursor(IDC_SIZEWE) : wideCursor(IDC_SIZENS);
  }
  // Moves part from where it was in `from`; keeps chin < mouth < eyes < brows.
  void move(unsigned part, const Marks &from, double dx, double dz) {
    const double gap = .004;
    marks = from;
    // A starting guess that nobody has placed does not hold the others back.
    auto real = [&](unsigned p) { return found || (edited & p); };
    double low = 1.37, high = 1.95;
    auto &e = marks.eye;
    auto limit = [](double v, double a, double b) { return std::max(a, std::min(v, std::max(a, b))); };
    if (part & Eye) {
      double bottom = real(Mouth) ? marks.mouth + gap : low, top = real(Brow) ? marks.brow : high;
      if ((part & Eye) == Eye) {
        dx = limit(dx, .003 - from.eye[0], .16 - from.eye[1]);
        dz = limit(dz, bottom - from.eye[2], top - from.eye[3]);
        e[0] += dx, e[1] += dx, e[2] += dz, e[3] += dz;
      } else {
        if (part & EyeIn)
          e[0] = limit(e[0] + dx, .003, e[1] - .01);
        if (part & EyeOut)
          e[1] = limit(e[1] + dx, e[0] + .01, .16);
        if (part & EyeLow)
          e[2] = limit(e[2] + dz, bottom, e[3] - .006);
        if (part & EyeHigh)
          e[3] = limit(e[3] + dz, e[2] + .006, top);
      }
      edited |= Eye;
    } else if (part == Brow)
      marks.brow = limit(marks.brow + dz, real(Eye) ? e[3] : low, high), edited |= Brow;
    else if (part == Mouth)
      marks.mouth = limit(marks.mouth + dz, real(Chin) ? marks.chin + gap : low, real(Eye) ? e[2] - gap : high), edited |= Mouth;
    else if (part == Chin)
      marks.chin = limit(marks.chin + dz, low, real(Mouth) ? marks.mouth - gap : high), edited |= Chin;
    InvalidateRect(canvas, nullptr, FALSE);
  }
  void pick(POINT p) {
    auto at = toPicture(p);
    int w = int(image->GetWidth()), h = int(image->GetHeight());
    int cx = int((at[0] - frame.left) / frame.width * w), cy = int((frame.top - at[1]) / frame.height * h);
    double sum[3]{};
    int n = 0;
    for (int y = cy - 3; y <= cy + 3; ++y)
      for (int x = cx - 3; x <= cx + 3; ++x) {
        Gdiplus::Color c;
        if (x < 0 || y < 0 || x >= w || y >= h || image->GetPixel(x, y, &c) != Gdiplus::Ok || c.GetA() < 250)
          continue;
        sum[0] += c.GetR(), sum[1] += c.GetG(), sum[2] += c.GetB();
        ++n;
      }
    if (!n)
      return; // beside the figure: keep waiting
    std::array<double, 3> c{sum[0] / n / 255, sum[1] / n / 255, sum[2] / n / 255};
    (picking == 1 ? skin : hair) = c;
    picking = 0;
    changed = true;
    enable();
    InvalidateRect(canvas, nullptr, FALSE);
  }

  void paint(HDC target) {
    using namespace Gdiplus;
    RECT r{};
    GetClientRect(canvas, &r);
    if (r.right < 1 || r.bottom < 1)
      return;
    Bitmap buffer(r.right, r.bottom, PixelFormat32bppPARGB);
    Graphics g(&buffer);
    g.Clear(Color(255, 120, 130, 145));
    if (image && !scaled) {
      scaled = std::make_unique<Bitmap>(r.right, r.bottom, PixelFormat32bppPARGB);
      Graphics s(scaled.get());
      s.SetInterpolationMode(InterpolationModeHighQualityBilinear);
      s.SetPixelOffsetMode(PixelOffsetModeHalf);
      auto a = toPixel(frame.left, frame.top), b = toPixel(frame.left + frame.width, frame.top - frame.height);
      s.DrawImage(image.get(), Rect(a.x, a.y, b.x - a.x, b.y - a.y));
    }
    if (scaled)
      g.DrawImage(scaled.get(), 0, 0, r.right, r.bottom);
    FontFamily family(L"Microsoft YaHei UI");
    Font small_(&family, REAL(px(12)), FontStyleRegular, UnitPixel), normal(&family, REAL(px(14)), FontStyleRegular, UnitPixel);
    SolidBrush white(Color(255, 255, 255, 255));
    if (!image) {
      StringFormat centre;
      centre.SetAlignment(StringAlignmentCenter);
      centre.SetLineAlignment(StringAlignmentCenter);
      auto s = tr(std::wstring(job.active() ? L"正在准备脸部图片…" : L"还没有识别五官"));
      g.DrawString(s.c_str(), -1, &normal, RectF(0, 0, REAL(r.right), REAL(r.bottom)), &centre, &white);
    } else if (picture < 0)
      paintMarks(g, small_, r);
    Graphics screen(target);
    screen.DrawImage(&buffer, 0, 0, r.right, r.bottom);
  }
  void paintMarks(Gdiplus::Graphics &g, Gdiplus::Font &font_, RECT r) {
    using namespace Gdiplus;
    SolidBrush shade(Color(170, 20, 24, 32)), white(Color(255, 255, 255, 255));
    auto label = [&](POINT p, const wchar_t *key, Color c, bool before = false) {
      auto s = tr(std::wstring(key));
      RectF box;
      g.MeasureString(s.c_str(), -1, &font_, PointF(0, 0), &box);
      box.X = before ? REAL(p.x - px(10)) - box.Width : REAL(p.x + px(10));
      box.Y = REAL(p.y) - box.Height / 2;
      g.FillRectangle(&shade, box);
      SolidBrush brush(c);
      g.DrawString(s.c_str(), -1, &font_, PointF(box.X, box.Y), &brush);
    };
    auto pen = [&](Color c, unsigned part) {
      auto p = std::make_unique<Pen>(c, REAL(px((active & part) ? 3 : 2)));
      if (!found && !(edited & part)) // only a starting guess
        p->SetDashStyle(DashStyleDash);
      return p;
    };
    const Color red(255, 255, 60, 60), orange(255, 255, 160, 0), blue(255, 90, 150, 255), violet(255, 214, 110, 255);
    for (int side : {1, -1}) {
      double x0 = side > 0 ? marks.eye[0] : -marks.eye[1], x1 = side > 0 ? marks.eye[1] : -marks.eye[0];
      auto a = toPixel(x0, marks.eye[3]), b = toPixel(x1, marks.eye[2]);
      g.DrawRectangle(pen(red, Eye).get(), INT(a.x), INT(a.y), INT(b.x - a.x), INT(b.y - a.y));
      SolidBrush knob(red);
      int k = px(3);
      for (int i = 0; i < 9; ++i)
        if (i != 4)
          g.FillRectangle(&knob, INT(a.x + (b.x - a.x) * (i % 3) / 2 - k), INT(a.y + (b.y - a.y) * (i / 3) / 2 - k), 2 * k, 2 * k);
      auto u = toPixel(x0, marks.brow), v = toPixel(x1, marks.brow);
      g.DrawLine(pen(orange, Brow).get(), INT(u.x), INT(u.y), INT(v.x), INT(v.y));
      if (side > 0) {
        label({b.x, (a.y + b.y) / 2}, L"眼睛", red);
        label(v, L"眉毛", orange);
      }
    }
    auto level = [&](double z, Color c, unsigned part, const wchar_t *key) {
      auto u = toPixel(-.03, z), v = toPixel(.03, z);
      g.DrawLine(pen(c, part).get(), INT(u.x), INT(u.y), INT(v.x), INT(v.y));
      label(part == Chin ? u : v, key, c, part == Chin); // mouth and chin may be close together
    };
    level(marks.mouth, blue, Mouth, L"嘴");
    level(marks.chin, violet, Chin, L"下巴");
    int y = px(10);
    for (auto [key, own, shown] : {std::tuple{L"肤色", &skin, &shownSkin}, {L"发色", &hair, &shownHair}}) {
      if (!*own && !found)
        continue;
      auto &c = *own ? **own : *shown;
      SolidBrush brush(Color(255, BYTE(std::clamp(c[0], 0., 1.) * 255), BYTE(std::clamp(c[1], 0., 1.) * 255), BYTE(std::clamp(c[2], 0., 1.) * 255)));
      Pen edge(Color(255, 255, 255, 255));
      int x = r.right - px(100);
      g.FillRectangle(&brush, x, y, px(26), px(20));
      g.DrawRectangle(&edge, x, y, px(26), px(20));
      label({x + px(22), y + px(10)}, key, Color(255, 255, 255, 255));
      y += px(26);
    }
  }

  LRESULT canvasMessage(UINT m, WPARAM w, LPARAM l) {
    POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    switch (m) {
    case WM_PAINT: {
      PAINTSTRUCT ps{};
      auto dc = BeginPaint(canvas, &ps);
      paint(dc);
      EndPaint(canvas, &ps);
      return 0;
    }
    case WM_PRINTCLIENT: paint(reinterpret_cast<HDC>(w)); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: scaled.reset(); whole(picture < 0); return 0;
    case WM_GETDLGCODE: return DLGC_WANTARROWS;
    case WM_SETCURSOR:
      if (LOWORD(l) == HTCLIENT) {
        POINT q{};
        GetCursorPos(&q);
        ScreenToClient(canvas, &q);
        bool left = mirrored;
        auto part = drag ? drag : job.active() ? 0 : hit(q, left);
        SetCursor(LoadCursorW(nullptr, picking ? wideCursor(IDC_CROSS) : part ? cursorOf(part, left) : wideCursor(IDC_ARROW)));
        return TRUE;
      }
      break;
    case WM_LBUTTONDOWN:
      SetFocus(canvas);
      if (!image)
        return 0;
      if (picking) {
        pick(p);
        return 0;
      }
      drag = job.active() ? 0 : hit(p, mirrored);
      active = drag;
      panning = !drag;
      dragFrom = p;
      dragStart = marks;
      editedStart = edited;
      moved = false;
      panX = viewX;
      panZ = viewZ;
      SetCapture(canvas);
      InvalidateRect(canvas, nullptr, FALSE);
      return 0;
    case WM_MOUSEMOVE:
      if (drag) {
        double s = scale(), dx = (p.x - dragFrom.x) / s, dz = -(p.y - dragFrom.y) / s;
        moved = moved || dx || dz;
        if (moved)
          move(drag, dragStart, mirrored ? -dx : dx, dz);
      } else if (panning) {
        viewX = panX - (p.x - dragFrom.x) / scale();
        viewZ = panZ + (p.y - dragFrom.y) / scale();
        scaled.reset();
        InvalidateRect(canvas, nullptr, FALSE);
      }
      return 0;
    case WM_LBUTTONUP:
      if (drag && std::memcmp(&marks, &dragStart, sizeof(marks))) {
        changed = true;
        enable();
      } else if (drag)
        edited = editedStart;
      drag = 0;
      panning = false;
      if (GetCapture() == canvas)
        ReleaseCapture();
      return 0;
    case WM_CAPTURECHANGED:
      if (drag)
        SendMessageW(canvas, WM_LBUTTONUP, 0, 0);
      panning = false;
      return 0;
    case WM_RBUTTONDOWN:
      if (picking) {
        picking = 0;
        showHint();
      }
      return 0;
    case WM_MOUSEWHEEL:
      if (image && !drag) {
        ScreenToClient(canvas, &p);
        auto at = toPicture(p);
        double next = std::clamp(viewSize * std::pow(.85, GET_WHEEL_DELTA_WPARAM(w) / double(WHEEL_DELTA)), frame.height * .03, frame.height * 4);
        viewX = at[0] + (viewX - at[0]) * next / viewSize;
        viewZ = at[1] + (viewZ - at[1]) * next / viewSize;
        viewSize = next;
        scaled.reset();
        InvalidateRect(canvas, nullptr, FALSE);
      }
      return 0;
    case WM_KEYDOWN:
      if (active && image && picture < 0 && !job.active() && !drag && w >= VK_LEFT && w <= VK_DOWN) {
        const double step = .0005;
        double dx = w == VK_LEFT ? -step : w == VK_RIGHT ? step : 0, dz = w == VK_DOWN ? -step : w == VK_UP ? step : 0;
        move(active, marks, mirrored ? -dx : dx, dz);
        changed = true;
        enable();
        return 0;
      }
      break;
    }
    return DefWindowProcW(canvas, m, w, l);
  }

  // ---- the window
  void command(unsigned id, unsigned code) {
    switch (id) {
    case CxBrowseSource: browseSource(); break;
    case CxBrowseOutput: browseOutput(); break;
    case CxName:
      if (code == EN_CHANGE && !filling)
        defaultOutput();
      if (code == EN_CHANGE && !filling)
        fieldsChanged = true;
      break;
    case CxOutput:
      if (code == EN_CHANGE && !filling)
        outputEdited = fieldsChanged = true;
      break;
    case CxSource:
      if (code == EN_CHANGE && !filling)
        fieldsChanged = true;
      break;
    case CxDetect: settle(); start(true); break;
    case CxExport: settle(); start(false); break;
    case CxStop:
      stopped = true;
      job.stop();
      break;
    case CxOpenFolder: ShellExecuteW(hwnd, L"open", output().c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
    case CxPicture:
      if (code == CBN_SELCHANGE) {
        auto i = SendMessageW(item(CxPicture), CB_GETCURSEL, 0, 0);
        if (i >= 0 && size_t(i) < pictures.size())
          showPicture(pictures[size_t(i)]);
      }
      break;
    case CxWholeView: whole(false); break;
    case CxCoat: withoutCoat = !checked(CxCoat); changed = true; coatFound = true; enable(); break;
    case CxSkirt: withoutSkirt = !checked(CxSkirt); changed = true; skirtFound = true; enable(); break;
    case CxPickSkin:
    case CxPickHair: picking = id == CxPickSkin ? 1 : 2; showHint(); break;
    case CxReset:
      edited = 0;
      skin.reset();
      hair.reset();
      withoutCoat = withoutSkirt = false;
      start(true);
      break;
    case IDCANCEL: close(); break;
    }
    if (code == EN_KILLFOCUS && (id == CxSource || id == CxName || id == CxOutput))
      settle();
  }
  bool fieldsChanged = false;
  // The fields were typed in: look at what that folder already holds.
  void settle() {
    if (std::exchange(fieldsChanged, false))
      reload();
  }
  void close() {
    ShowWindow(hwnd, SW_HIDE);
    if (GetForegroundWindow() == hwnd || !GetForegroundWindow())
      SetForegroundWindow(owner);
  }
  static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE)
      SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams));
    auto p = reinterpret_cast<Impl *>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!p || !p->hwnd)
      return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_COMMAND: p->command(LOWORD(w), HIWORD(w)); return 0;
    case WM_TIMER:
      if (w == pollTimer)
        p->poll();
      return 0;
    case WM_SIZE:
      if (w != SIZE_MINIMIZED)
        p->layout();
      return 0;
    case WM_GETMINMAXINFO: reinterpret_cast<MINMAXINFO *>(l)->ptMinTrackSize = {p->px(1060), p->px(700)}; return 0;
    case WM_DPICHANGED: {
      p->dpi = HIWORD(w);
      p->fonts();
      auto &r = *reinterpret_cast<RECT *>(l);
      SetWindowPos(h, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
      p->layout();
      return 0;
    }
    case WM_DROPFILES: {
      wchar_t file[32768]{};
      auto drop = reinterpret_cast<HDROP>(w);
      if (DragQueryFileW(drop, 0, file, 32768) && !p->job.active()) {
        auto ext = fs::path(file).extension().wstring();
        if (!_wcsicmp(ext.c_str(), L".glb") || !_wcsicmp(ext.c_str(), L".gltf"))
          p->chooseSource(file);
        else
          p->say(L"请先选择 GLB 模型文件", true);
      }
      DragFinish(drop);
      return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
      auto dc = reinterpret_cast<HDC>(w);
      auto id = unsigned(GetDlgCtrlID(reinterpret_cast<HWND>(l)));
      COLORREF c = RGB(28, 30, 34);
      if (id >= CxStateFirst && id < CxStateFirst + targets.size()) {
        auto s = p->states[id - CxStateFirst];
        c = s == State::Failed ? RGB(196, 43, 28) : s == State::Done ? RGB(16, 124, 65) : s == State::Waiting ? RGB(0, 103, 192) : RGB(96, 102, 112);
      } else if (id == CxStatus && p->statusFailed)
        c = RGB(196, 43, 28);
      else if (id == CxHint || (id >= CxLabelFirst && id != CxLabelFirst + 4))
        c = RGB(96, 102, 112);
      SetTextColor(dc, c);
      SetBkColor(dc, RGB(250, 251, 253));
      return reinterpret_cast<LRESULT>(p->page);
    }
    case WM_ERASEBKGND: {
      RECT r{};
      GetClientRect(h, &r);
      FillRect(reinterpret_cast<HDC>(w), &r, p->page);
      return 1;
    }
    case WM_CLOSE: p->close(); return 0;
    }
    return DefWindowProcW(h, m, w, l);
  }
  static LRESULT CALLBACK canvasProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_NCCREATE)
      SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams));
    auto p = reinterpret_cast<Impl *>(GetWindowLongPtrW(h, GWLP_USERDATA));
    return p && p->canvas ? p->canvasMessage(m, w, l) : DefWindowProcW(h, m, w, l);
  }

  Impl(HWND owner_, std::function<void(const std::wstring &, bool)> notify_) : owner(owner_), notify(std::move(notify_)) {
    Gdiplus::GdiplusStartupInput input;
    Gdiplus::GdiplusStartup(&gdiplus, &input, nullptr);
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&controls);
    auto instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW c{sizeof(c)};
    c.hInstance = instance;
    c.hCursor = LoadCursorW(nullptr, wideCursor(IDC_ARROW));
    c.lpszClassName = windowClass;
    c.lpfnWndProc = proc;
    RegisterClassExW(&c);
    c.lpszClassName = canvasClass;
    c.lpfnWndProc = canvasProc;
    c.hCursor = nullptr;
    RegisterClassExW(&c);
    repo = findRepo();
    dpi = std::max(96u, GetDpiForWindow(owner));
    RECT o{};
    GetWindowRect(owner, &o);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &monitor);
    auto &work = monitor.rcWork;
    int w = std::min<int>(px(1180), work.right - work.left), h = std::min<int>(px(800), work.bottom - work.top);
    int x = std::clamp<int>((o.left + o.right - w) / 2, work.left, std::max<int>(work.left, work.right - w));
    int y = std::clamp<int>((o.top + o.bottom - h) / 2, work.top, std::max<int>(work.top, work.bottom - h));
    hwnd = CreateWindowExW(WS_EX_CONTROLPARENT | WS_EX_ACCEPTFILES, windowClass, tr(L"导出角色"),
                           WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y, w, h, owner, nullptr, instance, this);
    if (!hwnd)
      throw std::runtime_error("cannot create the character export window");
    platform::setWindowIcon(hwnd);
    build();
    layout();
  }
  ~Impl() {
    KillTimer(hwnd, pollTimer);
    auto h = std::exchange(hwnd, nullptr);
    canvas = nullptr;
    if (IsWindow(h))
      DestroyWindow(h);
    image.reset();
    scaled.reset();
    for (auto f : {font, bold, mono})
      DeleteObject(f);
    DeleteObject(page);
    Gdiplus::GdiplusShutdown(gdiplus);
  }
};

CharacterExport::CharacterExport(HWND owner, std::function<void(const std::wstring &, bool)> notify)
    : impl(std::make_unique<Impl>(owner, std::move(notify))) {}
CharacterExport::~CharacterExport() = default;
HWND CharacterExport::hwnd() const { return impl->hwnd; }
void CharacterExport::open(const std::wstring &model) {
  if (!model.empty() && text(impl->item(CxSource)).empty())
    impl->chooseSource(model);
  if (!impl->job.active()) {
    impl->findMissing(); // reference files may have been added since
    impl->enable();
  }
  ShowWindow(impl->hwnd, IsIconic(impl->hwnd) ? SW_RESTORE : SW_SHOW);
  SetForegroundWindow(impl->hwnd);
}
void CharacterExport::retranslate() {
  translateWindow(impl->hwnd);
  SetWindowTextW(impl->hwnd, tr(L"导出角色"));
  impl->showStatus();
  impl->showStates();
  impl->listPictures();
  impl->layout();
  impl->showHint();
  InvalidateRect(impl->canvas, nullptr, FALSE);
}
bool CharacterExport::message(MSG &m) {
  if (m.hwnd != impl->hwnd && !IsChild(impl->hwnd, m.hwnd))
    return false;
  return IsDialogMessageW(impl->hwnd, &m) != 0;
}
} // namespace rme::gui
