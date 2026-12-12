"""UI language switching (中文 / English / 日本語) in RME Studio and RollingAnime.

For each program: switch through the Language menu, check that the menu bar, toolbar and
panel labels follow, list any Chinese text left on screen, check that the choice is saved in
the engine settings and comes back on the next start. RollingAnime is also checked for its
own menu bar, its hidden game features and the 2D drawing desk icons.
Screenshots go to out/profiling/language/.
"""
from pathlib import Path
import ctypes as C
import ctypes.wintypes as W
import json, re, subprocess, sys, tempfile, time
sys.path.insert(0, str(Path(__file__).resolve().parent))
from validate_suite import fresh_settings, u, find, pages, wait, screenshot, ROOT

OUT = ROOT / 'out/profiling/language'; OUT.mkdir(parents=True, exist_ok=True)
u.GetMenu.argtypes = [W.HWND]; u.GetMenu.restype = W.HMENU
u.GetSubMenu.argtypes = [W.HMENU, C.c_int]; u.GetSubMenu.restype = W.HMENU
u.GetMenuItemCount.argtypes = [W.HMENU]; u.GetMenuItemCount.restype = C.c_int
u.GetMenuStringW.argtypes = [W.HMENU, W.UINT, W.LPWSTR, C.c_int, W.UINT]
u.GetMenuState.argtypes = [W.HMENU, W.UINT, W.UINT]; u.GetMenuState.restype = W.UINT
u.IsWindowVisible.argtypes = [W.HWND]; u.IsWindowVisible.restype = W.BOOL
u.ShowWindow.argtypes = [W.HWND, C.c_int]
callback = C.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
from PIL import Image
g = C.windll.gdi32
g.SelectObject.argtypes = [W.HDC, W.HGDIOBJ]; g.GetDIBits.argtypes = [W.HDC, W.HBITMAP, W.UINT, W.UINT, C.c_void_p, C.c_void_p, W.UINT]
g.DeleteObject.argtypes = [W.HGDIOBJ]; g.DeleteDC.argtypes = [W.HDC]; u.ReleaseDC.argtypes = [W.HWND, W.HDC]; u.GetWindowDC.argtypes = [W.HWND]
g.CreateCompatibleDC.argtypes = [W.HDC]; g.CreateCompatibleBitmap.argtypes = [W.HDC, C.c_int, C.c_int]; u.PrintWindow.argtypes = [W.HWND, W.HDC, W.UINT]
def screenshot(h, path):
    """Captures the window itself (PrintWindow), even when another window covers it."""
    r = W.RECT(); u.GetWindowRect(h, C.byref(r)); w, hgt = r.right - r.left, r.bottom - r.top
    g.CreateCompatibleDC.restype = W.HDC; g.CreateCompatibleBitmap.restype = W.HBITMAP
    u.GetWindowDC.restype = W.HDC
    wdc = u.GetWindowDC(W.HWND(h)); dc = g.CreateCompatibleDC(wdc); bmp = g.CreateCompatibleBitmap(wdc, w, hgt)
    g.SelectObject(dc, bmp); u.PrintWindow(W.HWND(h), dc, 2)
    class BIH(C.Structure):
        _fields_ = [('size', W.DWORD), ('w', W.LONG), ('h', W.LONG), ('planes', W.WORD), ('bits', W.WORD),
                    ('comp', W.DWORD), ('img', W.DWORD), ('xp', W.LONG), ('yp', W.LONG), ('used', W.DWORD), ('imp', W.DWORD)]
    info = BIH(C.sizeof(BIH), w, -hgt, 1, 32, 0, 0, 0, 0, 0, 0)
    buf = C.create_string_buffer(w * hgt * 4)
    g.GetDIBits(dc, bmp, 0, hgt, buf, C.byref(info), 0)
    Image.frombuffer('RGBA', (w, hgt), buf, 'raw', 'BGRA', 0, 1).convert('RGB').save(path)
    g.DeleteObject(bmp); g.DeleteDC(dc); u.ReleaseDC(W.HWND(h), wdc)
CJK = re.compile('[一-鿿]')
# Chinese UI text that should have changed: table keys whose translation differs, plus
# characters only simplified Chinese uses.
ROWS = {r[0]: r for r in (line.split('\t') for line in (ROOT / 'src/platform/translations.tsv').read_text(encoding='utf-8').splitlines())
        if len(r) == 3 and not r[0].startswith('#')}
SIMPLIFIED = re.compile('[们这选择对场门开关时间动导项设为删]')
def chinese_left(texts, lang):
    column = 1 if lang == 'en' else 2
    return sorted({t for t in texts if (t in ROWS and ROWS[t][column] != t) or SIMPLIFIED.search(t)})
LANG = {'zh': 2290, 'en': 2291, 'ja': 2292}
TOP = {'zh': ['文件', '编辑'], 'en': ['File', 'Edit'], 'ja': ['ファイル', '編集']}

def menu_names(shell):
    m = u.GetMenu(shell); out = []
    for i in range(u.GetMenuItemCount(m)):
        b = C.create_unicode_buffer(256); u.GetMenuStringW(m, i, b, 256, 0x400); out.append(b.value)
    return out

def visible_texts(root):
    out = []
    @callback
    def enum(h, _):
        cls = C.create_unicode_buffer(64); u.GetClassNameW(h, cls, 64)
        if cls.value in ('Button', 'Static') and u.IsWindowVisible(h):
            b = C.create_unicode_buffer(1024); u.GetWindowTextW(h, b, 1024)
            if b.value: out.append(b.value)
        return True
    u.EnumChildWindows(root, enum, 0)
    return out

def launch(exe, workspace, log):
    f = log.open('w', encoding='utf-8')
    return subprocess.Popen([str(ROOT / 'build_msvc' / exe), '--backend=d3d12', f'--project={workspace}', '--gamepad=0',
                             '--audio-offline', '--discard-on-close', '--validation'], stdout=f, stderr=subprocess.STDOUT)

def close(p, shell, log):
    if p.poll() is None:
        u.PostMessageW(shell, 0x10, 0, 0); p.wait(timeout=60)
    text = log.read_text(encoding='utf-8', errors='replace')
    assert p.returncode == 0, text[-3000:]
    assert 'validationErrors=0' in text, text[-3000:]

def run(exe, anime):
    settings = fresh_settings()
    workspace = Path(tempfile.mkdtemp(prefix='rme_lang_')) / 'work'; workspace.mkdir()
    name = 'anime' if anime else 'studio'
    report = {}
    log = OUT / f'{name}.log'
    p = launch(exe, workspace, log); shell = None
    try:
        shell = wait(p, lambda: find(p).get('RME_EditorSuite'), 'window')
        ch = wait(p, lambda: find(p, shell) if {'RME_Gui', 'RME_Common_RHI'} <= find(p, shell).keys() else None, 'children')
        gui = ch['RME_Gui']
        wait(p, lambda: len(pages(gui)) == 13, 'panels')
        wait(p, lambda: '[project] opened=' in log.read_text(encoding='utf-8', errors='replace'), 'project')
        u.ShowWindow(shell, 3); time.sleep(1.0)
        names = menu_names(shell)
        assert names[:2] == TOP['zh'], names
        expected = ['文件', '编辑', '动画', '窗口', '语言', '帮助'] if anime else ['文件', '编辑', '工具面板', '运行', '语言', '帮助']
        assert names == expected, names
        report['menus_zh'] = names
        if anime:
            # Game features stay out of RollingAnime.
            for id_ in (1806, 203, 2102):   # TogglePlay, Pause, C# scripts
                assert not u.IsWindowVisible(u.GetDlgItem(shell, id_)), f'toolbar {id_} visible'
            texts = visible_texts(gui) + visible_texts(shell)
            for game in ('开始游玩 (F4)', 'AVG / Galgame 剧本', '导出当前游戏', '设为人物', '设为游玩人物'):
                assert game not in texts, game
            report['game_hidden'] = True
        for lang in ('en', 'ja'):
            u.PostMessageW(shell, 0x111, LANG[lang], 0)
            wait(p, lambda: menu_names(shell)[:2] == TOP[lang], 'menu in ' + lang)
            time.sleep(.8)
            m = u.GetSubMenu(u.GetMenu(shell), 4)
            assert u.GetMenuState(m, LANG[lang], 0) & 0x8, 'language radio mark'
            left = chinese_left(visible_texts(shell), lang)
            report['menus_' + lang] = menu_names(shell)
            report['chinese_left_' + lang] = left
            screenshot(shell, OUT / f'{name}_{lang}.png')
        if anime:
            # The drawing desk: icons for the tools, words translated.
            u.PostMessageW(shell, 0x111, 2287, 0)   # 2D 作画 through the menu
            canvas = wait(p, lambda: find(p, shell).get('RME_AnimeCanvas') if u.IsWindowVisible(find(p, shell).get('RME_AnimeCanvas') or 0) else None, '2D canvas')
            time.sleep(1.0)
            screenshot(shell, OUT / 'anime_2d_ja.png')
            b = C.create_unicode_buffer(64); u.GetWindowTextW(u.GetDlgItem(canvas, 100), b, 64)
            style = C.windll.user32.GetWindowLongW(u.GetDlgItem(canvas, 100), -16)
            assert style & 0xF == 0xB, 'pen is an owner-drawn icon button'
            u.PostMessageW(u.GetDlgItem(canvas, 101), 0xF5, 0, 0)   # BM_CLICK on the eraser icon
            time.sleep(.3)
            u.PostMessageW(shell, 0x111, LANG['en'], 0)
            wait(p, lambda: menu_names(shell)[:2] == TOP['en'], 'menu back in en')
            time.sleep(.8)
            screenshot(shell, OUT / 'anime_2d_en.png')
            report['canvas_chinese_left_en'] = chinese_left(visible_texts(canvas), 'en')
            u.PostMessageW(shell, 0x111, 2287, 0)
            time.sleep(.5)
            u.PostMessageW(shell, 0x111, LANG['ja'], 0)
            wait(p, lambda: menu_names(shell)[:2] == TOP['ja'], 'menu back in ja')
    finally:
        if shell:
            close(p, shell, log)
    saved = (settings / 'engine.rmesettings').read_text(encoding='utf-8')
    assert 'language ja' in saved, saved
    # The next start comes up in Japanese.
    log2 = OUT / f'{name}_reopen.log'
    p = launch(exe, workspace, log2); shell = None
    try:
        shell = wait(p, lambda: find(p).get('RME_EditorSuite'), 'window')
        wait(p, lambda: menu_names(shell)[:2] == TOP['ja'], 'starts in Japanese')
        u.PostMessageW(shell, 0x111, LANG['zh'], 0)
        wait(p, lambda: menu_names(shell)[:2] == TOP['zh'], 'back to Chinese')
    finally:
        if shell:
            close(p, shell, log2)
    assert 'language' not in (settings / 'engine.rmesettings').read_text(encoding='utf-8')
    report['persisted'] = True
    return report

if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    which = sys.argv[1:] or ['studio', 'anime']
    results = {}
    if 'studio' in which:
        results['studio'] = run('rme_studio.exe', False)
    if 'anime' in which:
        results['anime'] = run('RollingAnime.exe', True)
    (OUT / 'report.json').write_text(json.dumps(results, ensure_ascii=False, indent=1), encoding='utf-8')
    for k, v in results.items():
        for key, val in v.items():
            print(k, key, val if not isinstance(val, list) or len(val) < 40 else f'{len(val)} items: {val[:40]}')
    print('PASS language')
