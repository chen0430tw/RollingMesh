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
    check(gui.length() == 13, "thirteen registered direct child frames");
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
      gui.frame(size_t(13));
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
    auto rsPanel = static_cast<HWND>(gui.frame("spectrum")->window);
    gui.spectrum(rme::rs::State::preset(2));
    click(rsPanel, ApplySpectrum);
    auto rsAction = gui.takeActions();
    check(rsAction.size() == 1 &&
              rsAction[0].type == ActionType::ApplySpectrum &&
              rsAction[0].values.size() == 20 && rsAction[0].values[0] == 2,
          "spectrum panel emits complete validated constants");
    SetWindowTextW(GetDlgItem(rsPanel, PaletteDark), L"#xyz123");
    click(rsPanel, ApplySpectrum);
    check(gui.takeActions().empty(), "invalid palette never reaches renderer");
    gui.spectrum(rme::rs::State{});
    click(rsPanel, PaletteCool);
    auto paletteAction = gui.takeActions();
    check(paletteAction.size() == 1 && paletteAction[0].values[7] > .6,
          "palette preset drives real render action");
    click(rsPanel, ResetSpectrum);
    auto reset = gui.takeActions();
    check(reset.size() == 1 && reset[0].value == 0,
          "restore original disables spectrum");
    auto mixBar = GetDlgItem(rsPanel, SpectrumBarFirst);
    check(mixBar != nullptr, "spectrum has horizontal parameter bars");
    SendMessageW(mixBar, WM_USER + 5, TRUE, 375);
    SendMessageW(rsPanel, WM_HSCROLL, 5, reinterpret_cast<LPARAM>(mixBar));
    auto dragged = gui.takeActions();
    check(dragged.size() == 1 && std::abs(dragged[0].values[1] - .375) < 1e-5 &&
              dragged[0].value == 1,
          "dragging synchronizes numeric text and enables live preview");
    SetWindowTextW(GetDlgItem(rsPanel, SpectrumExposure), L"-2.3456");
    check(SendMessageW(GetDlgItem(rsPanel, SpectrumBarFirst + 1), WM_USER, 0,
                       0) == -235,
          "negative typed exposure synchronizes its bar");
    MSG enter{};
    enter.hwnd = GetDlgItem(rsPanel, SpectrumExposure);
    enter.message = WM_KEYDOWN;
    enter.wParam = VK_RETURN;
    check(gui.message(&enter), "Enter commits spectrum numeric edits");
    auto precise = gui.takeActions();
    check(precise.size() == 1 && std::abs(precise[0].values[2] + 2.3456) < 1e-5,
          "typed precision is retained beyond slider resolution");
    SetWindowTextW(GetDlgItem(rsPanel, PaletteDark), L"#123456");
    check(SendMessageW(GetDlgItem(rsPanel, PaletteBarFirst), WM_USER, 0, 0) ==
                  0x12 &&
              SendMessageW(GetDlgItem(rsPanel, PaletteBarFirst + 2), WM_USER, 0,
                           0) == 0x56,
          "hex text synchronizes RGB bars");
    auto red = GetDlgItem(rsPanel, PaletteBarFirst);
    SendMessageW(red, WM_USER + 5, TRUE, 255);
    SendMessageW(rsPanel, WM_HSCROLL, 5, reinterpret_cast<LPARAM>(red));
    auto colored = gui.takeActions();
    check(read(GetDlgItem(rsPanel, PaletteDark)) == L"#FF3456" &&
              colored.size() == 1 && colored[0].values[8] == 1,
          "RGB bar updates hex color, swatch and render action");
    for (int value : {100, 200, 300}) {
      SendMessageW(mixBar, WM_USER + 5, TRUE, value);
      SendMessageW(rsPanel, WM_HSCROLL, 5, reinterpret_cast<LPARAM>(mixBar));
    }
    auto burst = gui.takeActions();
    check(burst.size() == 1 && std::abs(burst[0].values[1] - .3) < 1e-5,
          "slider bursts retain latest state without redundant render actions");
    SetWindowTextW(GetDlgItem(rsPanel, SpectrumExposure), L"-");
    check(gui.takeActions().empty(),
          "incomplete numeric typing is preserved without queuing");
    click(rsPanel, ApplySpectrum);
    check(gui.takeActions().empty(),
          "invalid numeric drafts cannot reach renderer");
    gui.spectrum(rme::rs::State{});
    check(SendMessageW(mixBar, WM_USER, 0, 0) == 1000,
          "reset restores trackbar positions");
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
    gui.projectInformation("C:/EditorTest/Current.rmeproj", true);
    SetWindowTextW(
        GetDlgItem(static_cast<HWND>(gui.nativeWindow()), ProjectFile),
        L"CanceledDraft.rmeproj");
    gui.projectInformation("C:/EditorTest/Current.rmeproj", true);
    check(read(GetDlgItem(static_cast<HWND>(gui.nativeWindow()),
                          ProjectFile)) == L"CanceledDraft.rmeproj",
          "periodic project status preserves filename drafts");
    gui.projectSaved("C:/EditorTest/Current.rmeproj");
    check(read(GetDlgItem(static_cast<HWND>(gui.nativeWindow()),
                          ProjectFile)) == L"C:/EditorTest/Current.rmeproj",
          "successful save restores actual active filename even after a "
          "canceled Save As draft");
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
    auto placement = static_cast<HWND>(gui.frame("placement")->window);
    SetWindowTextW(GetDlgItem(placement, PositionX), L"5");
    SetWindowTextW(GetDlgItem(placement, PositionZ), L"-2");
    click(placement, ApplyPlacement);
    auto move = gui.takeActions();
    check(move.size() == 1 && move[0].type == ActionType::ApplyPlacement &&
              move[0].values[0] == 5 && move[0].values[2] == -2,
          "placement inspector queues target coordinates");
    gui.projectInformation("C:/Saved.rmeproj", false);
    click(static_cast<HWND>(gui.nativeWindow()), SaveProject);
    auto save = gui.takeActions();
    check(save.size() == 1 && save[0].type == ActionType::SaveProject &&
              save[0].text == "C:/Saved.rmeproj",
          "project toolbar queues current file save");
    SetWindowTextW(
        GetDlgItem(static_cast<HWND>(gui.nativeWindow()), ProjectFile),
        L"C:/Other.rmeproj");
    click(static_cast<HWND>(gui.nativeWindow()), OpenProject);
    auto open = gui.takeActions();
    check(open.size() == 1 && open[0].type == ActionType::OpenProject &&
              open[0].text == "C:/Other.rmeproj",
          "project toolbar queues typed file open");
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
    check(lazy.message(&toggle) && lazy.length() == 13,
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
