"""RollingAnime: pen, eraser and paint-bucket steps undo and redo in one order with project edits.

Draws on the 2D drawing desk with mouse messages (never SendInput) and undoes through the
toolbar / Edit menu command (the same path Ctrl+Z takes), probing the drawing's pixels:

1. a pen stroke on a blank frame (new drawing + its exposure),
2. a second pen stroke on that drawing,
3. an eraser pass over the first stroke,
4. a paint-bucket fill;
then undoes all four in reverse, redoes them, and checks that a new stroke clears redo.
Also checks the project's file is Anime.raeproj.
"""
from pathlib import Path
import ctypes as C, ctypes.wintypes as W
import subprocess, sys, tempfile, time
sys.path.insert(0, str(Path(__file__).resolve().parent))
from validate_suite import fresh_settings, u, item, wait, find, ROOT
from validate_anime2d import Desk, PEN, ERASER, FILL, STAB, INK, SKY

OUT = ROOT / 'out/profiling/cel_undo'; OUT.mkdir(parents=True, exist_ok=True)
u.GetMenu.argtypes = [W.HWND]; u.GetMenu.restype = W.HMENU
u.GetMenuStringW.argtypes = [W.HMENU, W.UINT, W.LPWSTR, C.c_int, W.UINT]
u.IsWindowEnabled.argtypes = [W.HWND]; u.IsWindowEnabled.restype = W.BOOL
UNDO, REDO = 2214, 2215


def main():
    fresh_settings()
    workspace = Path(tempfile.mkdtemp(prefix='rme_cel_undo_')) / 'undo'; workspace.mkdir()
    log = OUT / 'run.log'
    with log.open('w', encoding='utf-8') as f:
        p = subprocess.Popen([str(ROOT / 'build_msvc/RollingAnime.exe'), '--backend=d3d12', f'--project={workspace}', '--gamepad=0',
                              '--audio-offline', '--discard-on-close', '--validation'], stdout=f, stderr=subprocess.STDOUT)
    read = lambda: log.read_text(encoding='utf-8', errors='replace')
    shell = None
    try:
        shell = wait(p, lambda: find(p).get('RME_EditorSuite'), 'window')
        ch = wait(p, lambda: find(p, shell) if {'RME_AnimeTimeline', 'RME_AnimeCanvas'} <= find(p, shell).keys() else None, 'children')
        canvas = ch['RME_AnimeCanvas']
        wait(p, lambda: '[anime] timeline=' in read(), 'timeline loaded')
        assert (workspace / 'Anime.raeproj').is_file() and not (workspace / 'Anime.rmeproj').exists(), list(workspace.iterdir())
        u.SendMessageW(item(shell, 2287), 0xF5, 0, 0)
        wait(p, lambda: '[anime] mode2d=1' in read(), '2D mode')
        wait(p, lambda: u.IsWindowVisible(canvas) or None, 'desk shown')
        d = Desk(p, canvas, read)
        d.field(STAB, 0)
        d.layer('B')
        alpha = lambda x, y: d.probe(x, y) >> 24
        rgb = lambda x, y: d.probe(x, y) & 0xFFFFFF
        def undo_label():
            b = C.create_unicode_buffer(256); u.GetMenuStringW(u.GetMenu(shell), UNDO, b, 256, 0); return b.value
        def step(cid, what, check):
            u.SendMessageW(shell, 0x111, cid, 0)
            wait(p, lambda: check() or None, what)
            time.sleep(.15)
        drawn = lambda: read().count('[anime] drawn ')

        # 1. a closed square on the blank frame: makes drawing 1
        n = drawn()
        d.line([(600, 300), (1000, 300), (1000, 700), (600, 700), (600, 300)], size=6, color=INK)
        wait(p, lambda: drawn() > n and '[anime] expose' in read() or None, 'first stroke')
        time.sleep(.5)
        assert alpha(600, 500) > 200, 'stroke 1 drawn'
        # 2. a second stroke on the same drawing
        d.line([(700 + 20 * i, 500) for i in range(11)], size=6, color=INK)
        time.sleep(.3)
        assert alpha(800, 500) > 200, 'stroke 2 drawn'
        # 3. the eraser over the left edge of the square
        d.tool(ERASER); d.field(106, 30)
        import validate_suite as vs
        pts = [d.map(600, 350), d.map(600, 650)]
        vs.message(canvas, 0x201, *pts[0], 1); vs.message(canvas, 0x200, *pts[1], 1); vs.message(canvas, 0x202, *pts[1])
        time.sleep(.3)
        assert alpha(600, 500) < 40, 'eraser removed the left edge'
        assert '橡皮' in undo_label(), undo_label()
        assert u.IsWindowEnabled(item(shell, UNDO)), 'toolbar undo enabled for a stroke'
        # 4. the bucket in a closed box of its own
        d.tool(PEN); d.field(106, 6)
        d.line([(1300, 500), (1500, 500), (1500, 700), (1300, 700), (1300, 500)], size=6, color=INK)
        time.sleep(.3)
        d.tool(FILL); d.color(SKY)
        pt = d.map(1400, 600)
        vs.message(canvas, 0x201, *pt, 1); vs.message(canvas, 0x202, *pt)
        time.sleep(.3)
        filled = alpha(1400, 600) > 200
        assert filled, 'bucket filled the box'
        results = {'filled': filled, 'labels': []}

        # Undo back through fill (if it painted), eraser, stroke 2, stroke 1.
        if filled:
            results['labels'].append(undo_label())
            step(UNDO, 'undo fill', lambda: alpha(1400, 600) < 40)
            results['labels'].append(undo_label())
            step(UNDO, 'undo box', lambda: alpha(1300, 600) < 40)
        results['labels'].append(undo_label())
        step(UNDO, 'undo eraser', lambda: alpha(600, 500) > 200)
        results['labels'].append(undo_label())
        step(UNDO, 'undo stroke 2', lambda: alpha(800, 500) < 40)
        # Stroke 1 made the drawing and its exposure: two steps (exposure, then the stroke).
        while alpha(600, 300) > 200 and u.IsWindowEnabled(item(shell, UNDO)):
            results['labels'].append(undo_label())
            u.SendMessageW(shell, 0x111, UNDO, 0); time.sleep(.6)
        assert alpha(600, 300) < 40, 'stroke 1 undone'
        # Redo everything.
        while u.IsWindowEnabled(item(shell, REDO)):
            u.SendMessageW(shell, 0x111, REDO, 0); time.sleep(.6)
        assert alpha(600, 300) > 200 and alpha(800, 500) > 200 and alpha(600, 500) < 40, 'redo restores strokes and erasing'
        if filled:
            assert alpha(1400, 600) > 200, 'redo restores the fill'
        # A new stroke after an undo clears redo.
        step(UNDO, 'undo once more', lambda: u.IsWindowEnabled(item(shell, REDO)))
        d.line([(1200 + 20 * i, 300) for i in range(6)], size=6, color=INK)
        time.sleep(.3)
        assert not u.IsWindowEnabled(item(shell, REDO)), 'new stroke clears redo'
        print(results)
    finally:
        if shell and p.poll() is None:
            u.PostMessageW(shell, 0x10, 0, 0); p.wait(timeout=60)
    text = read()
    assert p.returncode == 0 and 'validationErrors=0' in text, text[-2000:]
    print('cel undo validation passed')


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    main()
