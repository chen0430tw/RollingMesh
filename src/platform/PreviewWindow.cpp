#define NOMINMAX
// clang-format off
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
// clang-format on
#include "rme/platform/PreviewWindow.hpp"
#include <array>
#include <exception>
#include <fstream>
#include <iostream>
namespace rme::preview {
using namespace rhi;
struct Window::Impl {
  RenderDevice &d;
  HWND main{}, hwnd{};
  OrbitCamera &camera;
  Options options;
  rme::input::Gamepad gamepad;
  input::ActionInput actionInput;
  InputState actions;
  std::string shaders;
  bool hidden = false, gameplay = false;
  int drag = 0;
  bool editor = false, placing = false, selecting = false;
  bool boxGesture = false, gesturePlace = false, objectDragging = false;
  HWND gestureWindow{};
  POINT gestureStart{};
  std::array<float, 4> selection{};
  std::vector<SelectionEvent> selections;
  float sourceAspect = 16.f / 9;
  POINT previous{};
  std::unique_ptr<Presentation> surface;
  Pipeline pipeline{};
  BindingGroup binding{};
  Texture source{};
  unsigned width = 0, height = 0;
  uint64_t frames = 0;
  std::exception_ptr inputError;
  Impl(RenderDevice &dev, void *primary, OrbitCamera &cam, Options o,
       std::string path, bool hide)
      : d(dev), main(static_cast<HWND>(primary)), camera(cam), options(o),
        gamepad(o.gamepad), shaders(std::move(path)), hidden(hide) {
    const char* configured=std::getenv("RME_INPUT_CONFIG");
    std::ifstream bindings(configured?configured:"config/input.cfg");
    if(!configured&&!bindings)bindings.open("vulkan/config/input.cfg");
    if(bindings&&!actionInput.load(bindings))std::cerr<<"[input] invalid bindings; defaults retained\n";
  }
  std::vector<uint8_t> shader(const char *stage) {
    std::ifstream f(shaders + "/preview." + stage +
                        (d.backend() == Backend::Vulkan ? ".vk" : ".dx"),
                    std::ios::binary);
    if (!f)
      throw std::runtime_error("missing preview shader");
    return {std::istreambuf_iterator<char>(f), {}};
  }
  static LRESULT CALLBACK primaryProc(HWND h, UINT m, WPARAM w, LPARAM l,
                                      UINT_PTR id, DWORD_PTR data) {
    auto *p = reinterpret_cast<Impl *>(data);
    try {
      if (p->input(h, m, w, l))
        return 0;
    } catch (...) {
      p->inputError = std::current_exception();
    }
    if (m == WM_NCDESTROY)
      RemoveWindowSubclass(h, primaryProc, id);
    return DefSubclassProc(h, m, w, l);
  }
  static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto *p = reinterpret_cast<Impl *>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (m == WM_NCCREATE) {
      p = static_cast<Impl *>(
          reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams);
      SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
      p->hwnd = h;
    }
    if (p) {
      if (m == WM_CLOSE) {
        p->hide();
        return 0;
      }
      if (m == WM_ERASEBKGND)
        return 1;
      if (m == WM_PAINT) {
        ValidateRect(h, nullptr);
        return 0;
      }
      try {
        if (p->input(h, m, w, l))
          return 0;
      } catch (...) {
        p->inputError = std::current_exception();
      }
    }
    return DefWindowProcW(h, m, w, l);
  }
  void hide() {
    if (GetCapture() == hwnd || GetCapture() == main)
      ReleaseCapture();
    drag = 0;
    if (hwnd)
      ShowWindow(hwnd, SW_HIDE);
    if (options.only && !hidden)
      ShowWindow(main, SW_SHOW);
  }
  void show() {
    if (hidden)
      return;
    if (!hwnd) {
      WNDCLASSW wc{};
      wc.lpfnWndProc = proc;
      wc.hInstance = GetModuleHandleW(nullptr);
      wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
      wc.lpszClassName = L"RME_Preview";
      if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        throw std::runtime_error("preview window class registration failed");
      RECT r{0, 0, LONG(options.width), LONG(options.height)};
      AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
      auto title = d.backend() == Backend::Vulkan ? L"RME 预览 — Vulkan"
                                                  : L"RME 预览 — D3D12";
      if (!CreateWindowExW(0, wc.lpszClassName, title, WS_OVERLAPPEDWINDOW,
                           CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left,
                           r.bottom - r.top, nullptr, nullptr, wc.hInstance,
                           this))
        throw std::runtime_error("cannot create preview window");
    }
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
  }
  std::array<float, 2> uv(HWND h, LPARAM l) const {
    RECT area{};
    GetClientRect(h, &area);
    float width = float(std::max(1L, area.right)),
          height = float(std::max(1L, area.bottom));
    float x = float(GET_X_LPARAM(l)) / width,
          y = float(GET_Y_LPARAM(l)) / height;
    if (h != main) {
      float ratio = width / height / sourceAspect;
      x = (x - .5f) * std::max(1.f, ratio) + .5f;
      y = (y - .5f) * std::max(1.f, 1 / ratio) + .5f;
    }
    return {x, y};
  }
  bool input(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (gameplay && m == WM_LBUTTONDOWN)
      SetFocus(h); // Clicking the game returns the keyboard to it.
    if (editor && !gameplay && m == WM_LBUTTONDOWN) {
      auto p = uv(h, l);
      if (p[0] < 0 || p[0] > 1 || p[1] < 0 || p[1] > 1)
        return true;
      SetFocus(h);
      SetCapture(h); // Both can synchronously send focus/capture messages.
      gestureWindow = h;
      objectDragging = false;
      selections.push_back({SelectionEvent::Kind::Press,
                            {p[0], p[1], p[0], p[1]},
                            bool(w & MK_SHIFT)});
      selection = {p[0], p[1], p[0], p[1]};
      selecting = true;
      boxGesture = false;
      gesturePlace = placing;
      gestureStart = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
      return true;
    }
    if (selecting && h == gestureWindow && m == WM_MOUSEMOVE) {
      boxGesture = boxGesture ||
                   std::abs(GET_X_LPARAM(l) - gestureStart.x) >
                       GetSystemMetrics(SM_CXDRAG) ||
                   std::abs(GET_Y_LPARAM(l) - gestureStart.y) >
                       GetSystemMetrics(SM_CYDRAG);
      auto p = uv(h, l);
      selection[2] = std::clamp(p[0], 0.f, 1.f);
      selection[3] = std::clamp(p[1], 0.f, 1.f);
      if (boxGesture && objectDragging) {
        SelectionEvent e{SelectionEvent::Kind::Drag, selection, false};
        if (!selections.empty() &&
            selections.back().kind == SelectionEvent::Kind::Drag)
          selections.back() = e;
        else
          selections.push_back(e);
      }
      return true;
    }
    if (selecting && h == gestureWindow && m == WM_LBUTTONUP) {
      auto p = uv(h, l);
      selection[2] = std::clamp(p[0], 0.f, 1.f);
      selection[3] = std::clamp(p[1], 0.f, 1.f);
      bool box = boxGesture ||
                 std::abs(GET_X_LPARAM(l) - gestureStart.x) >
                     GetSystemMetrics(SM_CXDRAG) ||
                 std::abs(GET_Y_LPARAM(l) - gestureStart.y) >
                     GetSystemMetrics(SM_CYDRAG);
      selections.push_back(
          {box            ? (objectDragging ? SelectionEvent::Kind::Drag
                                            : SelectionEvent::Kind::Rectangle)
           : gesturePlace ? SelectionEvent::Kind::Place
                          : SelectionEvent::Kind::Point,
           selection, bool(w & MK_SHIFT)});
      selecting = false;
      gestureWindow = nullptr;
      if (GetCapture() == h)
        ReleaseCapture();
      return true;
    }

    if (m == WM_KEYDOWN && !(l & (1ll << 30))) {
      if (w == VK_F7) {
        if (hwnd && IsWindowVisible(hwnd))
          hide();
        else
          show();
        return true;
      }
      if (w == 'F') {
        camera.reset();
        return true;
      }
    }
    if (m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN) {
      drag = m == WM_RBUTTONDOWN ? 1 : 2;
      previous = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
      SetCapture(h);
      SetFocus(h);
      return true;
    }
    if (m == WM_RBUTTONUP || m == WM_MBUTTONUP) {
      if (GetCapture() == h)
        ReleaseCapture();
      drag = 0;
      return true;
    }
    if (m == WM_CAPTURECHANGED || m == WM_CANCELMODE || m == WM_KILLFOCUS) {
      drag = 0;
      if (gestureWindow == h) {
        selecting = false;
        gestureWindow = nullptr;
      }
      if (GetCapture() == h)
        ReleaseCapture();
      return false;
    }
    if (m == WM_MOUSEMOVE && drag && GetCapture() == h) {
      POINT next{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
      auto dx = next.x - previous.x, dy = next.y - previous.y;
      previous = next;
      if (drag == 1)
        camera.rotate(float(dx), float(dy));
      else {
        RECT r;
        GetClientRect(h, &r);
        camera.pan(float(dx), float(dy), unsigned(std::max<LONG>(1, r.bottom)));
      }
      return true;
    }
    if (m == WM_MOUSEWHEEL) {
      camera.zoom(float(GET_WHEEL_DELTA_WPARAM(w)) / WHEEL_DELTA);
      return true;
    }
    return false;
  }
  void render(Texture image, unsigned sw, unsigned sh) {
    if (inputError)
      std::rethrow_exception(inputError);
    if (!hwnd || !IsWindowVisible(hwnd) || IsIconic(hwnd) || !sw || !sh)
      return;
    RECT r;
    GetClientRect(hwnd, &r);
    unsigned w = r.right, h = r.bottom;
    if (!w || !h)
      return;
    if (!surface) {
      surface = d.createPresentation({hwnd, w, h, false, false});
      width = w;
      height = h;
      PipelineDesc p;
      p.vertex = shader("vs");
      p.pixel = shader("ps");
      p.colors = {surface->backbufferFormat()};
      p.depthTest = p.depthWrite = false;
      p.constants = 16;
      p.bindings = {
          {0, BindingType::Texture},
          {8, BindingType::Sampler, {Filter::Linear, Address::Clamp}}};
      p.name = "preview mirror";
      pipeline = d.createPipeline(p);
    }
    if (w != width || h != height) {
      surface->resize(w, h);
      width = w;
      height = h;
    }
    if (image != source) {
      if (binding)
        d.destroy(binding);
      Binding b{0, image};
      binding = d.createBindings(pipeline, std::span(&b, 1));
      source = image;
    }
    auto frame = surface->beginFrame();
    if (!frame) {
      surface->resize(w, h);
      return;
    }
    auto &c = *frame.commands;
    c.transition(image, ResourceState::ShaderRead);
    c.transition(frame.color, ResourceState::ColorWrite);
    Rendering output;
    output.colors = {{frame.color}};
    c.beginRendering(output);
    c.setPipeline(pipeline);
    c.setBindings(binding);
    float ratio = float(w) * sh / (float(h) * sw);
    std::array<float, 4> scale{std::max(1.f, ratio), std::max(1.f, 1 / ratio),
                               0, 0};
    c.setConstants(bytes(scale));
    c.draw(3);
    c.endRendering();
    surface->endFrame(frame);
    ++frames;
  }
  ~Impl() {
    try {
      d.graphicsQueue().waitIdle();
    } catch (...) {
    }
    surface.reset();
    if (binding)
      d.destroy(binding);
    if (pipeline)
      d.destroy(pipeline);
    RemoveWindowSubclass(main, primaryProc, reinterpret_cast<UINT_PTR>(this));
    if (hwnd) {
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
      DestroyWindow(hwnd);
    }
  }
};
Window::Window(RenderDevice &d, void *main, OrbitCamera &camera,
               Options options, const std::string &shaders, bool hidden)
    : impl(std::make_unique<Impl>(d, main, camera, options, shaders, hidden)) {
  options.validate();
  if (!SetWindowSubclass(impl->main, Impl::primaryProc,
                         reinterpret_cast<UINT_PTR>(impl.get()),
                         reinterpret_cast<DWORD_PTR>(impl.get())))
    throw std::runtime_error("cannot attach preview input");
  if (options.enabled)
    impl->show();
}
Window::~Window() {
  if (impl->options.gamepad.report) {
    const auto &p = impl->gamepad.state();
    std::cout << "[gamepad] connected=" << p.connected << " slot=" << p.slot
              << " count=" << p.connectedCount << " active=" << p.active
              << " packet=" << p.packet << std::endl;
  }
}
void Window::updateKeys(float dt) {
  auto h = GetForegroundWindow();
  auto focus = GetFocus();
  bool focused = h && ((h == GetAncestor(impl->main, GA_ROOT) &&
                        (focus == impl->main || IsChild(impl->main, focus))) ||
                       h == impl->hwnd);
  const auto &pad = impl->gamepad.poll(focused);
  auto down = [](int k) { return (GetAsyncKeyState(k) & 0x8000) != 0; };
  impl->actions=impl->actionInput.sample(down,pad,focused);
  if (!focused)
    return;
  auto cameraPad = pad;
  if (impl->gameplay)
    cameraPad.left = {};
  impl->camera.gamepad(cameraPad, dt);
  if (pad.wasPressed(rme::input::PadButton::Y)) {
    if (impl->hwnd && IsWindowVisible(impl->hwnd))
      impl->hide();
    else
      impl->show();
  }
  // Gamepad camera response remains analog; keyboard uses the same bindings
  // as gameplay, without applying the stick a second time.
  input::GamepadState noPad;
  auto keys=impl->actionInput;auto keyboard=keys.sample(down,noPad,true);
  impl->camera.keys(keyboard.axis(Key::LookLeft,Key::LookRight),
                    keyboard.axis(Key::LookDown,Key::LookUp),
                    impl->gameplay ? 0.f : keyboard.axis(Key::Back,Key::Forward),dt);
}
const InputState& Window::actions() const { return impl->actions; }
void Window::objectDrag(bool enabled) { impl->objectDragging = enabled; }
void Window::editorTools(bool enabled, bool place) {
  impl->editor = enabled;
  impl->placing = place;
  if (!enabled)
    impl->selecting = false;
}
std::vector<SelectionEvent> Window::takeSelections() {
  std::vector<SelectionEvent> out;
  out.swap(impl->selections);
  return out;
}
std::optional<std::array<float, 4>> Window::selectionRectangle() const {
  if (impl->selecting && impl->boxGesture && !impl->objectDragging)
    return impl->selection;
  return {};
}
void Window::toggle() {
  if (impl->hwnd && IsWindowVisible(impl->hwnd))
    impl->hide();
  else
    impl->show();
}
bool Window::focused() const {
  auto h = GetForegroundWindow();
  auto focus = GetFocus();
  return h && ((h == GetAncestor(impl->main, GA_ROOT) &&
                (focus == impl->main || IsChild(impl->main, focus))) ||
               h == impl->hwnd);
}
const input::GamepadState &Window::gamepadState() const {
  return impl->gamepad.state();
}
void Window::setGameplayControls(bool enabled) { impl->gameplay = enabled; }
void Window::present(Texture image, unsigned w, unsigned h) {
  if (h)
    impl->sourceAspect = float(w) / h;
  impl->render(image, w, h);
}
void Window::report() const {
  auto &s = impl->camera.state();
  std::cout << "[preview] frames=" << impl->frames << " visible="
            << (impl->hwnd && IsWindowVisible(impl->hwnd) ? 1 : 0)
            << " yaw=" << s.yaw << " pitch=" << s.pitch
            << " distance=" << s.distance << " target=" << s.target.x << ','
            << s.target.y << ',' << s.target.z << '\n';
}
} // namespace rme::preview
