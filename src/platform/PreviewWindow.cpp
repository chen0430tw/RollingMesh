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
namespace rme::preview
{
using namespace rhi;
struct Window::Impl
{
    RenderDevice &d;
    HWND main{}, hwnd{};
    OrbitCamera &camera;
    Options options;
    rme::input::Gamepad gamepad;
    std::string shaders;
    bool hidden = false, gameplay = false;
    int drag = 0;
    POINT previous{};
    std::unique_ptr<Presentation> surface;
    Pipeline pipeline{};
    BindingGroup binding{};
    Texture source{};
    unsigned width = 0, height = 0;
    uint64_t frames = 0;
    std::exception_ptr inputError;
    Impl(RenderDevice &dev, void *primary, OrbitCamera &cam, Options o, std::string path, bool hide)
        : d(dev), main(static_cast<HWND>(primary)), camera(cam), options(o), gamepad(o.gamepad),
          shaders(std::move(path)), hidden(hide)
    {
    }
    std::vector<uint8_t> shader(const char *stage)
    {
        std::ifstream f(shaders + "/preview." + stage + (d.backend() == Backend::Vulkan ? ".vk" : ".dx"),
                        std::ios::binary);
        if (!f)
            throw std::runtime_error("missing preview shader");
        return {std::istreambuf_iterator<char>(f), {}};
    }
    static LRESULT CALLBACK primaryProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data)
    {
        auto *p = reinterpret_cast<Impl *>(data);
        try
        {
            if (p->input(h, m, w, l))
                return 0;
        }
        catch (...)
        {
            p->inputError = std::current_exception();
        }
        if (m == WM_NCDESTROY)
            RemoveWindowSubclass(h, primaryProc, id);
        return DefSubclassProc(h, m, w, l);
    }
    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l)
    {
        auto *p = reinterpret_cast<Impl *>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (m == WM_NCCREATE)
        {
            p = static_cast<Impl *>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams);
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
            p->hwnd = h;
        }
        if (p)
        {
            if (m == WM_CLOSE)
            {
                p->hide();
                return 0;
            }
            if (m == WM_ERASEBKGND)
                return 1;
            if (m == WM_PAINT)
            {
                ValidateRect(h, nullptr);
                return 0;
            }
            try
            {
                if (p->input(h, m, w, l))
                    return 0;
            }
            catch (...)
            {
                p->inputError = std::current_exception();
            }
        }
        return DefWindowProcW(h, m, w, l);
    }
    void hide()
    {
        if (GetCapture() == hwnd || GetCapture() == main)
            ReleaseCapture();
        drag = 0;
        if (hwnd)
            ShowWindow(hwnd, SW_HIDE);
        if (options.only && !hidden)
            ShowWindow(main, SW_SHOW);
    }
    void show()
    {
        if (hidden)
            return;
        if (!hwnd)
        {
            WNDCLASSW wc{};
            wc.lpfnWndProc = proc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
            wc.lpszClassName = L"RME_Preview";
            if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
                throw std::runtime_error("preview window class registration failed");
            RECT r{0, 0, LONG(options.width), LONG(options.height)};
            AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
            auto title = d.backend() == Backend::Vulkan ? L"RME 预览 — Vulkan" : L"RME 预览 — D3D12";
            if (!CreateWindowExW(0, wc.lpszClassName, title, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                 r.right - r.left, r.bottom - r.top, nullptr, nullptr, wc.hInstance, this))
                throw std::runtime_error("cannot create preview window");
        }
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    }
    bool input(HWND h, UINT m, WPARAM w, LPARAM l)
    {
        if (m == WM_KEYDOWN && !(l & (1ll << 30)))
        {
            if (w == VK_F7)
            {
                if (hwnd && IsWindowVisible(hwnd))
                    hide();
                else
                    show();
                return true;
            }
            if (w == 'F')
            {
                camera.reset();
                return true;
            }
        }
        if (m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN)
        {
            drag = m == WM_RBUTTONDOWN ? 1 : 2;
            previous = {GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            SetCapture(h);
            SetFocus(h);
            return true;
        }
        if (m == WM_RBUTTONUP || m == WM_MBUTTONUP)
        {
            if (GetCapture() == h)
                ReleaseCapture();
            drag = 0;
            return true;
        }
        if (m == WM_CAPTURECHANGED || m == WM_CANCELMODE || m == WM_KILLFOCUS)
        {
            drag = 0;
            if (GetCapture() == h)
                ReleaseCapture();
            return false;
        }
        if (m == WM_MOUSEMOVE && drag && GetCapture() == h)
        {
            POINT next{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            auto dx = next.x - previous.x, dy = next.y - previous.y;
            previous = next;
            if (drag == 1)
                camera.rotate(float(dx), float(dy));
            else
            {
                RECT r;
                GetClientRect(h, &r);
                camera.pan(float(dx), float(dy), unsigned(std::max<LONG>(1, r.bottom)));
            }
            return true;
        }
        if (m == WM_MOUSEWHEEL)
        {
            camera.zoom(float(GET_WHEEL_DELTA_WPARAM(w)) / WHEEL_DELTA);
            return true;
        }
        return false;
    }
    void render(Texture image, unsigned sw, unsigned sh)
    {
        if (inputError)
            std::rethrow_exception(inputError);
        if (!hwnd || !IsWindowVisible(hwnd) || IsIconic(hwnd) || !sw || !sh)
            return;
        RECT r;
        GetClientRect(hwnd, &r);
        unsigned w = r.right, h = r.bottom;
        if (!w || !h)
            return;
        if (!surface)
        {
            surface = d.createPresentation({hwnd, w, h, false, false});
            width = w;
            height = h;
            PipelineDesc p;
            p.vertex = shader("vs");
            p.pixel = shader("ps");
            p.colors = {surface->backbufferFormat()};
            p.depthTest = p.depthWrite = false;
            p.constants = 16;
            p.bindings = {{0, BindingType::Texture}, {8, BindingType::Sampler, {Filter::Linear, Address::Clamp}}};
            p.name = "preview mirror";
            pipeline = d.createPipeline(p);
        }
        if (w != width || h != height)
        {
            surface->resize(w, h);
            width = w;
            height = h;
        }
        if (image != source)
        {
            if (binding)
                d.destroy(binding);
            Binding b{0, image};
            binding = d.createBindings(pipeline, std::span(&b, 1));
            source = image;
        }
        auto frame = surface->beginFrame();
        if (!frame)
        {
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
        std::array<float, 4> scale{std::max(1.f, ratio), std::max(1.f, 1 / ratio), 0, 0};
        c.setConstants(bytes(scale));
        c.draw(3);
        c.endRendering();
        surface->endFrame(frame);
        ++frames;
    }
    ~Impl()
    {
        try
        {
            d.graphicsQueue().waitIdle();
        }
        catch (...)
        {
        }
        surface.reset();
        if (binding)
            d.destroy(binding);
        if (pipeline)
            d.destroy(pipeline);
        RemoveWindowSubclass(main, primaryProc, reinterpret_cast<UINT_PTR>(this));
        if (hwnd)
        {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            DestroyWindow(hwnd);
        }
    }
};
Window::Window(RenderDevice &d, void *main, OrbitCamera &camera, Options options, const std::string &shaders,
               bool hidden)
    : impl(std::make_unique<Impl>(d, main, camera, options, shaders, hidden))
{
    options.validate();
    if (!SetWindowSubclass(impl->main, Impl::primaryProc, reinterpret_cast<UINT_PTR>(impl.get()),
                           reinterpret_cast<DWORD_PTR>(impl.get())))
        throw std::runtime_error("cannot attach preview input");
    if (options.enabled)
        impl->show();
}
Window::~Window()
{
    if (impl->options.gamepad.report)
    {
        const auto &p = impl->gamepad.state();
        std::cout << "[gamepad] connected=" << p.connected << " slot=" << p.slot << " count=" << p.connectedCount
                  << " active=" << p.active << " packet=" << p.packet << std::endl;
    }
}
void Window::updateKeys(float dt)
{
    auto h = GetForegroundWindow();
    bool focused = h && (h == impl->main || h == impl->hwnd);
    const auto &pad = impl->gamepad.poll(focused);
    if (!focused)
        return;
    auto cameraPad = pad;
    if (impl->gameplay) cameraPad.left = {};
    impl->camera.gamepad(cameraPad, dt);
    if (pad.wasPressed(rme::input::PadButton::Y))
    {
        if (impl->hwnd && IsWindowVisible(impl->hwnd))
            impl->hide();
        else
            impl->show();
    }
    auto down = [](int k) { return (GetAsyncKeyState(k) & 0x8000) ? 1.f : 0.f; };
    impl->camera.keys(down(VK_RIGHT) - down(VK_LEFT), down(VK_UP) - down(VK_DOWN), impl->gameplay ? 0.f : down('W') - down('S'), dt);
}
void Window::toggle()
{
    if(impl->hwnd&&IsWindowVisible(impl->hwnd))impl->hide();else impl->show();
}
bool Window::focused() const
{
    auto h = GetForegroundWindow();
    return h && (h == impl->main || h == impl->hwnd);
}
const input::GamepadState& Window::gamepadState() const { return impl->gamepad.state(); }
void Window::setGameplayControls(bool enabled) { impl->gameplay = enabled; }
void Window::present(Texture image, unsigned w, unsigned h)
{
    impl->render(image, w, h);
}
void Window::report() const
{
    auto &s = impl->camera.state();
    std::cout << "[preview] frames=" << impl->frames
              << " visible=" << (impl->hwnd && IsWindowVisible(impl->hwnd) ? 1 : 0) << " yaw=" << s.yaw
              << " pitch=" << s.pitch << " distance=" << s.distance << " target=" << s.target.x << ',' << s.target.y
              << ',' << s.target.z << '\n';
}
} // namespace rme::preview
