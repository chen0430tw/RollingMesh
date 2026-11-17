#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "rme/platform/ControlGui.hpp"
#include "rme/runtime/AssetStream.hpp"
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <windows.h>

using namespace rme::gui;
void check(bool v, const char *why) {
  if (!v)
    throw std::runtime_error(why);
  std::cout << "PASS " << why << std::endl;
}
void click(HWND parent, unsigned id) {
  SendMessageW(parent, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), 0);
}
std::wstring read(HWND h) {
  wchar_t value[512]{};
  GetWindowTextW(h, value, 512);
  return value;
}
int main() {
  HWND owner = nullptr;
  try {
    owner = CreateWindowExW(0, L"STATIC", L"RME GUI test owner",
                            WS_OVERLAPPEDWINDOW, 0, 0, 800, 600, nullptr,
                            nullptr, GetModuleHandleW(nullptr), nullptr);
    check(owner != nullptr, "hidden test owner created");
    Options options;
    check(options.parse("--gui") && options.enabled, "GUI CLI enable");
    Window gui(owner, options, true);
    check(gui.length() == 9, "nine registered direct child frames");
    auto world = gui.frame("world"), stream = gui.frame("stream"),
         network = gui.frame("network");
    check(world && stream && network &&
              gui.frame(size_t(0)).window == world->window,
          "frames accessible by name and index");
    check(GetParent(static_cast<HWND>(world->window)) == gui.nativeWindow() &&
              world->parent == gui.nativeWindow(),
          "frame parent is the GUI root");
    check(!gui.frame("missing"), "unknown frame name returns empty");
    bool bounds = false;
    try {
      gui.frame(size_t(9));
    } catch (const std::out_of_range &) {
      bounds = true;
    }
    check(bounds, "frame index bounds checked");
    auto w = static_cast<HWND>(world->window),
         s = static_cast<HWND>(stream->window),
         n = static_cast<HWND>(network->window);
    for (auto name :
         {"assets", "materials", "motion", "particles", "project", "plugins"})
      check(bool(gui.frame(name)), "editor page is a real named child frame");
    Content content;
    content.root = "C:/EditorTest";
    content.bones = {"root"};
    content.assets = {{"a.obj", "C:/a.obj", "model", ""}};
    content.plugins = {{"Sparks", "particles", ""}};
    gui.content(content);
    auto a = static_cast<HWND>(gui.frame("assets")->window);
    SetWindowTextW(GetDlgItem(a, ImportPath), L"C:/中文.obj");
    click(a, ImportAsset);
    auto imported = gui.takeActions();
    check(imported.size() == 1 && imported[0].text == "C:/中文.obj",
          "asset import preserves Unicode source path");
    auto mat = static_cast<HWND>(gui.frame("materials")->window);
    SetWindowTextW(GetDlgItem(mat, Roughness), L"-1");
    click(mat, ApplyMaterial);
    check(gui.takeActions().empty(),
          "invalid material stays out of render action queue");
    SetWindowTextW(GetDlgItem(mat, Roughness), L"0.3");
    click(mat, ApplyMaterial);
    check(gui.takeActions().size() == 1,
          "validated material sends renderer action");
    auto motion = static_cast<HWND>(gui.frame("motion")->window);
    SendMessageW(GetDlgItem(motion, BoneList), CB_SETCURSEL, 0, 0);
    click(motion, PutKey);
    auto key = gui.takeActions();
    check(key.size() == 1 && key[0].type == ActionType::PutKey &&
              key[0].values.size() == 4,
          "keyframe editor carries bone, time and angles");
    Status status;
    status.backend = "test";
    status.world = 12.5;
    status.real = 1;
    status.streaming = true;
    gui.update(status);
    check(read(GetDlgItem(w, WorldStatus)).find(L"12.500") !=
              std::wstring::npos,
          "live status displayed in child frame");
    SetWindowTextW(GetDlgItem(w, ScaleEdit), L"0.5");
    click(w, ScaleApply);
    auto actions = gui.takeActions();
    check(actions.size() == 1 && actions[0].type == ActionType::TimeScale &&
              actions[0].value == .5,
          "scale editor queues typed engine action");
    SetWindowTextW(GetDlgItem(w, ScaleEdit), L"9");
    click(w, ScaleApply);
    check(gui.takeActions().empty() &&
              !read(GetDlgItem(static_cast<HWND>(gui.nativeWindow()), Feedback))
                   .empty(),
          "invalid input stays local with feedback");
    status.scale = 2;
    status.real += 1;
    gui.update(status);
    click(w, Pause);
    actions = gui.takeActions();
    check(actions.size() == 1 && actions[0].value == 0, "pause action");
    status.scale = 0;
    status.real += 1;
    gui.update(status);
    click(w, Pause);
    actions = gui.takeActions();
    check(actions.size() == 1 && actions[0].value == 2,
          "resume restores previous nonzero scale");
    status.clockEditable = false;
    status.real += 1;
    gui.update(status);
    check(!IsWindowEnabled(GetDlgItem(w, ScaleApply)),
          "client clock controls disabled");
    click(w, ScaleApply);
    check(gui.takeActions().empty(),
          "read-only guard also rejects synthetic command");
    SetWindowTextW(GetDlgItem(s, LoadRadius), L"12");
    SetWindowTextW(GetDlgItem(s, UnloadRadius), L"18");
    status.real += 1;
    gui.update(status);
    check(read(GetDlgItem(s, LoadRadius)) == L"12" &&
              read(GetDlgItem(s, UnloadRadius)) == L"18",
          "status refresh preserves unsubmitted edit drafts");
    click(s, RangeApply);
    actions = gui.takeActions();
    check(actions.size() == 1 && actions[0].type == ActionType::StreamRange &&
              actions[0].value == 12 && actions[0].second == 18,
          "radius action carries both fields");
    SetWindowTextW(GetDlgItem(n, Address), L"127.0.0.1:7788");
    click(n, Join);
    actions = gui.takeActions();
    check(actions.size() == 1 && actions[0].type == ActionType::Join &&
              actions[0].text == "127.0.0.1:7788",
          "join action preserves endpoint");
    click(static_cast<HWND>(gui.nativeWindow()), StreamTab);
    check((GetWindowLongPtrW(s, GWL_STYLE) & WS_VISIBLE) != 0 &&
              (GetWindowLongPtrW(w, GWL_STYLE) & WS_VISIBLE) == 0,
          "tab selects direct child frame");
    SendMessageW(static_cast<HWND>(gui.nativeWindow()), WM_CLOSE, 0, 0);
    check(IsWindow(static_cast<HWND>(gui.nativeWindow())) && IsWindow(owner),
          "closing GUI hides it without quitting engine");
    rme::stream::Options config;
    config.loadRadius = 1;
    config.unloadRadius = 2;
    rme::stream::AssetStream assets({{3, 0, 0}}, config, [](size_t) {
      rme::stream::Asset a;
      a.model.mesh.vertices.resize(3);
      a.model.mesh.triangles.push_back({0, 1, 2, 0});
      return a;
    });
    assets.update({});
    check(assets.statistics().queued == 0, "asset initially outside range");
    assets.setDistances(4, 5);
    assets.update({});
    auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (assets.statistics().ready == 0 &&
           std::chrono::steady_clock::now() < until)
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    check(assets.statistics().ready == 1,
          "runtime radius setting actually schedules loading");
    bool invalid = false;
    try {
      assets.setDistances(6, 4);
    } catch (const std::invalid_argument &) {
      invalid = true;
    }
    check(invalid, "invalid runtime radius rejected");
    Options lazyOptions;
    Window lazy(owner, lazyOptions, true);
    check(lazy.length() == 0, "disabled GUI creates no native frames");
    MSG toggle{};
    toggle.hwnd = owner;
    toggle.message = WM_KEYDOWN;
    toggle.wParam = VK_F8;
    check(lazy.message(&toggle) && lazy.length() == 9,
          "F8 lazily creates GUI frames");
    DestroyWindow(owner);
    owner = nullptr;
    check(gui.nativeWindow() == nullptr &&
              gui.frame(size_t(0)).window == nullptr,
          "owner destruction clears borrowed native frame handles");
    return 0;
  } catch (const std::exception &e) {
    std::cerr << "FAIL " << e.what() << std::endl;
    if (owner)
      DestroyWindow(owner);
    return 1;
  }
}
