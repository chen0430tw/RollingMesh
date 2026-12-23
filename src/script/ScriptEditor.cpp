#define NOMINMAX
#include "rme/script/ScriptEditor.hpp"
#include "rme/mmd/MmdModel.hpp"
#include "rme/script/ScriptSession.hpp"
// clang-format off
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
// clang-format on
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
namespace rme::script
{
namespace fs = std::filesystem;
namespace
{
constexpr int Menu = 65000, Source = 101, Compile = 102, Pause = 103, Stop = 104, Open = 105, Save = 106, SaveAs = 107,
              Diagnostics = 108;
std::wstring wide(const std::string &s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring raw(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), raw.data(), n);
    std::wstring out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i)
    {
        if (raw[i] == L'\n' && (i == 0 || raw[i - 1] != L'\r'))
            out += L'\r';
        out += raw[i];
    }
    return out;
}
std::string utf8(const std::wstring &s)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}
std::wstring text(HWND h)
{
    int n = GetWindowTextLengthW(h);
    std::wstring v(n + 1, 0);
    GetWindowTextW(h, v.data(), n + 1);
    v.resize(n);
    return v;
}
std::string read(const fs::path &p)
{
    std::ifstream f(p, std::ios::binary);
    if (!f)
        throw std::runtime_error("cannot read script file");
    std::string s{std::istreambuf_iterator<char>(f), {}};
    if (s.size() > 256 * 1024)
        throw std::runtime_error("script exceeds 256 KiB");
    if (s.starts_with("\xef\xbb\xbf"))
        s.erase(0, 3);
    return s;
}
void write(const fs::path &p, const std::string &source)
{
    if (!p.parent_path().empty())
        fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(source.data(), source.size());
    if (!f)
        throw std::runtime_error("cannot save script");
}
const char *sample = R"CS(using System;
using Rme;

namespace Rme {
    public static class RigScript {
        public static void Update(float time, float dt) {
            int head = Native.FindBone("頭");
            if (head >= 0)
                Native.RotateZ(head, (float)Math.Sin(time * 2) * 15);
            if (Native.MorphCount() > 0)
                Native.SetMorph(0, 0.5f + 0.5f * (float)Math.Sin(time));
            // Native.Log("hello"); // Output appears in the diagnostics panel.
        }
    }
}
)CS";
} // namespace
struct ScriptEditor::Impl
{
    HWND owner = nullptr, window = nullptr, source = nullptr, diagnostics = nullptr, info = nullptr,
         pathLabel = nullptr, state = nullptr, compileButton = nullptr, pauseButton = nullptr;
    HFONT font = nullptr;
    fs::path file;
    bool dirty = false, setting = false;
    uint64_t shown = ~uint64_t{};
    std::unique_ptr<ScriptSession> session;
    void recover()
    {
        if (source && IsWindow(source) && dirty)
        {
            try
            {
                write(fs::path(RME_SCRIPT_WORKSPACE) / "Recovery.cs", utf8(text(source)));
            }
            catch (...)
            {
            }
        }
    }
    static LRESULT CALLBACK ownerProc(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data)
    {
        auto p = reinterpret_cast<Impl *>(data);
        if (msg == WM_CLOSE)
            p->recover();
        if (msg == WM_NCDESTROY)
        {
            p->owner = nullptr;
            RemoveWindowSubclass(h, ownerProc, 1);
        }
        return DefSubclassProc(h, msg, w, l);
    }
    void title()
    {
        if (!window)
            return;
        std::wstring label = (dirty ? L"* " : L"") + file.wstring();
        SetWindowTextW(pathLabel, label.c_str());
    }
    void notice(const std::string &message)
    {
        SetWindowTextW(diagnostics, wide(message).c_str());
    }
    void save(bool choose)
    {
        try
        {
            fs::path target = file;
            if (choose || target.empty())
            {
                wchar_t name[32768]{};
                if (!target.empty())
                    wcsncpy_s(name, target.c_str(), _TRUNCATE);
                OPENFILENAMEW ofn{sizeof(ofn)};
                ofn.hwndOwner = window;
                ofn.lpstrFilter = L"C# source (*.cs)\0*.cs\0All files\0*.*\0";
                ofn.lpstrFile = name;
                ofn.nMaxFile = 32768;
                ofn.lpstrDefExt = L"cs";
                ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                if (!GetSaveFileNameW(&ofn))
                    return;
                target = name;
            }
            write(target, utf8(text(source)));
            file = target;
            dirty = false;
            title();
            notice("已保存 UTF-8 源码。保存不自动运行；按 F5 编译并应用。");
        }
        catch (const std::exception &e)
        {
            notice(e.what());
        }
    }
    void load(const fs::path &target)
    {
        try
        {
            auto s = read(target);
            setting = true;
            SetWindowTextW(source, wide(s).c_str());
            setting = false;
            SendMessageW(source, EM_SETMODIFY, FALSE, 0);
            file = target;
            dirty = false;
            title();
            notice("已打开源码；按 F5 编译并应用。");
        }
        catch (const std::exception &e)
        {
            setting = false;
            notice(e.what());
        }
    }
    void open()
    {
        if (dirty && MessageBoxW(window, L"当前缓冲区尚未保存，是否放弃修改并打开其他文件？", L"打开 C#",
                                 MB_YESNO | MB_ICONQUESTION) != IDYES)
            return;
        wchar_t name[32768]{};
        OPENFILENAMEW ofn{sizeof(ofn)};
        ofn.hwndOwner = window;
        ofn.lpstrFilter = L"C# source (*.cs)\0*.cs\0All files\0*.*\0";
        ofn.lpstrFile = name;
        ofn.nMaxFile = 32768;
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&ofn))
            load(name);
    }
    void refresh()
    {
        if (!session)
            return;
        EnableWindow(compileButton, !session->busy());
        SetWindowTextW(pauseButton, session->paused() ? L"继续" : L"暂停");
        SetWindowTextW(state, wide(session->status()).c_str());
        if (shown != session->changed())
        {
            shown = session->changed();
            notice(session->diagnostics());
        }
    }
    void compile()
    {
        if (session)
        {
            session->compile(utf8(text(source)));
            refresh();
        }
        else
            notice("当前场景没有 MMD 脚本目标。启动 rhi_viewer --script-editor 会加载默认角色；已有角色请使用 --mmd。");
    }
    int px(int units) const
    {
        auto dpi = GetDpiForWindow(window ? window : owner);
        return MulDiv(units, dpi ? int(dpi) : 96, 96);
    }
    void makeFont()
    {
        auto old = font;
        font = CreateFontW(-px(16), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, FIXED_PITCH, L"Consolas");
        for (auto h = GetWindow(window, GW_CHILD); h; h = GetWindow(h, GW_HWNDNEXT))
            SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
        if (old)
            DeleteObject(old);
    }
    void layout()
    {
        RECT r;
        GetClientRect(window, &r);
        int w = r.right, h = r.bottom;
        int x = px(8);
        int ids[]{Open, Save, SaveAs, Compile, Pause, Stop};
        int sizes[]{65, 65, 75, 125, 65, 65};
        for (int i = 0; i < 6; ++i)
        {
            MoveWindow(GetDlgItem(window, ids[i]), x, px(8), px(sizes[i]), px(27), TRUE);
            x += px(sizes[i] + 6);
        }
        MoveWindow(state, x + px(6), px(12), w - x - px(16), px(23), TRUE);
        MoveWindow(pathLabel, px(8), px(43), w - px(16), px(22), TRUE);
        int infoW = px(240), srcW = w - infoW - px(28), srcH = h - px(240);
        MoveWindow(source, px(8), px(70), srcW, srcH, TRUE);
        MoveWindow(info, srcW + px(16), px(70), infoW, srcH, TRUE);
        MoveWindow(diagnostics, px(8), h - px(160), w - px(16), px(152), TRUE);
    }
    static LRESULT CALLBACK proc(HWND h, UINT message, WPARAM w, LPARAM l)
    {
        auto p = reinterpret_cast<Impl *>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (message == WM_NCCREATE)
        {
            p = static_cast<Impl *>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams);
            p->window = h;
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
        }
        if (!p)
            return DefWindowProcW(h, message, w, l);
        if (message == WM_CLOSE)
        {
            ShowWindow(h, SW_HIDE);
            return 0;
        }
        if (message == WM_GETMINMAXINFO)
        {
            auto m = reinterpret_cast<MINMAXINFO *>(l);
            m->ptMinTrackSize = {p->px(780), p->px(520)};
            return 0;
        }
        if (message == WM_DPICHANGED && p->source)
        {
            auto r = *reinterpret_cast<RECT *>(l);
            p->makeFont();
            SetWindowPos(h, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
            p->layout();
            return 0;
        }
        if (message == WM_SIZE && p->source)
        {
            p->layout();
            return 0;
        }
        if (message == WM_COMMAND)
        {
            try
            {
                int id = LOWORD(w);
                if (id == Source && HIWORD(w) == EN_CHANGE && !p->setting)
                {
                    p->dirty = true;
                    p->title();
                }
                else if (id == Compile)
                    p->compile();
                else if (id == Open)
                    p->open();
                else if (id == Save)
                    p->save(false);
                else if (id == SaveAs)
                    p->save(true);
                else if (id == Pause && p->session)
                {
                    p->session->togglePause();
                    p->refresh();
                }
                else if (id == Stop && p->session)
                {
                    p->session->stop();
                    p->refresh();
                }
            }
            catch (const std::exception &e)
            {
                p->notice(e.what());
            }
            return 0;
        }
        return DefWindowProcW(h, message, w, l);
    }
    bool tools = true;
    ~Impl()
    {
        recover();
        if (owner && IsWindow(owner))
            RemoveWindowSubclass(owner, ownerProc, 1);
        session.reset();
        if (window && IsWindow(window))
            DestroyWindow(window);
        if (font)
            DeleteObject(font);
        if (owner && IsWindow(owner))
        {
            auto menu = GetMenu(owner);
            if (menu)
            {
                DeleteMenu(menu, Menu, MF_BYCOMMAND);
                DrawMenuBar(owner);
            }
        }
    }
};
ScriptEditor::ScriptEditor(void *native, mmd::Model *model, bool visible, bool tools) : impl(std::make_unique<Impl>())
{
    auto &p = *impl;
    p.owner = static_cast<HWND>(native);
    p.tools = tools;
    if (model)
        p.session = std::make_unique<ScriptSession>(*model);
    WNDCLASSW wc{};
    wc.lpfnWndProc = Impl::proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"RME_MonoEditor";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    RegisterClassW(&wc);
    p.window = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"RME · C# 脚本编辑器", WS_OVERLAPPEDWINDOW,
                               CW_USEDEFAULT, CW_USEDEFAULT, p.px(1040), p.px(760), p.owner, nullptr, wc.hInstance, &p);
    if (!p.window)
        throw std::runtime_error("cannot create script editor");
    p.makeFont();
    auto child = [&](const wchar_t *type, const wchar_t *label, DWORD style, int id) {
        auto h = CreateWindowExW(type == std::wstring(L"EDIT") ? WS_EX_CLIENTEDGE : 0, type, label,
                                 WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, p.window,
                                 reinterpret_cast<HMENU>(INT_PTR(id)), wc.hInstance, nullptr);
        if (!h)
            throw std::runtime_error("cannot create script editor control");
        SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(p.font), TRUE);
        return h;
    };
    child(L"BUTTON", L"打开", WS_TABSTOP, Open);
    child(L"BUTTON", L"保存", WS_TABSTOP, Save);
    child(L"BUTTON", L"另存为", WS_TABSTOP, SaveAs);
    p.compileButton = child(L"BUTTON", L"编译并应用 F5", WS_TABSTOP, Compile);
    p.pauseButton = child(L"BUTTON", L"暂停", WS_TABSTOP, Pause);
    child(L"BUTTON", L"停止", WS_TABSTOP, Stop);
    p.state = child(L"STATIC", L"未运行", 0, 109);
    p.pathLabel = child(L"STATIC", L"", SS_PATHELLIPSIS, 110);
    p.source = child(
        L"EDIT", L"",
        ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | ES_AUTOHSCROLL | WS_VSCROLL | WS_HSCROLL | WS_TABSTOP, Source);
    SendMessageW(p.source, EM_SETLIMITTEXT, 256 * 1024, 0);
    p.info = child(L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL, 111);
    p.diagnostics =
        child(L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | ES_AUTOHSCROLL | WS_VSCROLL | WS_HSCROLL,
              Diagnostics);
    SendMessageW(p.diagnostics, EM_SETLIMITTEXT, 256 * 1024, 0);
    std::ostringstream help;
    help << "F5 / Ctrl+Enter: 编译\r\nCtrl+S: 保存\r\nF6: 显示/隐藏\r\n\r\nNative API\r\nFindBone / "
            "FindMorph\r\nBoneName / MorphName\r\nRotateZ(id, degrees)\r\nTrySetBoneRotation\r\nSetMorph(id, "
            "0..1)\r\nLog(message)\r\n\r\n";
    if (model)
    {
        help << "骨骼\r\n";
        auto bones = model->boneNames();
        for (size_t i = 0; i < bones.size(); ++i)
            help << i << ": " << bones[i] << "\r\n";
        help << "\r\n表情\r\n";
        auto morphs = model->morphNames();
        for (size_t i = 0; i < morphs.size(); ++i)
            help << i << ": " << morphs[i] << "\r\n";
    }
    SetWindowTextW(p.info, wide(help.str()).c_str());
    p.file = fs::path(RME_SCRIPT_WORKSPACE) / "RigScript.cs";
    if (fs::exists(p.file))
        p.load(p.file);
    else
    {
        p.setting = true;
        SetWindowTextW(p.source, wide(sample).c_str());
        p.setting = false;
        p.dirty = true;
        p.title();
    }
    p.layout();
    p.refresh();
    if (tools)
    {
        auto menu = GetMenu(p.owner);
        if (!menu)
        {
            menu = CreateMenu();
            SetMenu(p.owner, menu);
        }
        AppendMenuW(menu, MF_STRING, Menu, L"C# 脚本编辑器\tF6");
        DrawMenuBar(p.owner);
    }
    SetWindowSubclass(p.owner, Impl::ownerProc, 1, reinterpret_cast<DWORD_PTR>(&p));
    if (visible)
    {
        ShowWindow(p.window, SW_SHOW);
        SetFocus(p.source);
    }
}
ScriptEditor::~ScriptEditor() = default;
bool ScriptEditor::message(void *native)
{
    auto &p = *impl;
    auto &msg = *static_cast<MSG *>(native);
    if (msg.message == WM_COMMAND && msg.hwnd == p.owner && LOWORD(msg.wParam) == Menu)
    {
        ShowWindow(p.window, SW_SHOW);
        SetForegroundWindow(p.window);
        SetFocus(p.source);
        return true;
    }
    if (msg.message != WM_KEYDOWN)
        return false;
    if (msg.wParam == VK_F6 && p.tools)
    {
        bool on = !IsWindowVisible(p.window);
        ShowWindow(p.window, on ? SW_SHOW : SW_HIDE);
        if (on)
        {
            SetForegroundWindow(p.window);
            SetFocus(p.source);
        }
        return true;
    }
    bool editing = msg.hwnd == p.window || IsChild(p.window, msg.hwnd);
    if (!editing)
        return false;
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (msg.wParam == VK_F5 || (ctrl && msg.wParam == VK_RETURN))
    {
        p.compile();
        return true;
    }
    if (ctrl && msg.wParam == 'S')
    {
        p.save((GetKeyState(VK_SHIFT) & 0x8000) != 0);
        return true;
    }
    if (ctrl && msg.wParam == 'O')
    {
        p.open();
        return true;
    }
    if (msg.wParam == VK_TAB && msg.hwnd == p.source && !ctrl)
    {
        SendMessageW(p.source, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L"    "));
        return true;
    }
    return false;
}
void ScriptEditor::update(float dt)
{
    auto &p = *impl;
    if (p.session)
    {
        if (dt > 0)
            p.session->update(dt);
        else
            p.session->poll();
        p.refresh();
    }
}
void ScriptEditor::show(bool visible){ShowWindow(impl->window,visible?SW_SHOW:SW_HIDE);}
void ScriptEditor::open(const std::string &path)
{
    impl->load(fs::u8path(path));
}
} // namespace rme::script

void rme::script::ScriptEditor::loadAssembly(const std::string &path)
{
    if (!impl->session)
        throw std::runtime_error("no MMD target for script");
    impl->session->loadAssembly(path);
    impl->refresh();
}
