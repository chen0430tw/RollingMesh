"""Background and floor, in RME Studio, the plain runtime (games) and RollingAnime.

Edit → 背景和地板: 背景颜色… picks a colour (RME_TEST_COLOR gives it instead of the colour
dialog) and the sky behind the scene must show it; undo / redo bring the old colour back and
forth. 地板颜色… turns the grey floor warm. 背景图片… / 地板图片… (RME_TEST_OPEN gives the
file instead of the open dialog) put an image behind the scene and over the floor. The saved
project must be version 7 with "background" and "floor" lines, the runtime that games use
must draw the same from the project, and 恢复默认背景和地板 goes back to the engine's blue.
"""
from pathlib import Path
import os, subprocess, sys, tempfile, time
from PIL import Image
from validate_suite import fresh_settings, u, wait, find, ROOT
from validate_language import screenshot

OUT = ROOT / 'out/profiling/background'; OUT.mkdir(parents=True, exist_ok=True)
PICK = (250, 196, 120)   # a warm sand colour, far from the default blue
DEFAULT = (119, 142, 166)  # the engine's blue (0.467, 0.556, 0.652)
TOP, BOTTOM = (40, 160, 90), (200, 60, 180)  # the test image: green over magenta


def test_image():
    path = OUT / 'scenery_test.png'
    img = Image.new('RGB', (320, 200), BOTTOM)
    img.paste(TOP, (0, 0, 320, 100))
    img.save(path)
    return path


def ground(path):
    """Colour near the bottom middle of the view, where the floor shows."""
    img = Image.open(path).convert('RGB') if not isinstance(path, Image.Image) else path
    w, h = img.size
    box = img.crop((w // 2 - 20, h - 60, w // 2 + 20, h - 40))
    px = list(box.getdata())
    return tuple(sum(c[k] for c in px) // len(px) for k in range(3))


def warm(c):
    return c[0] > c[2] + 30


def tinted(c):
    """Lit green or magenta from the test image, not the grey floor."""
    return c[1] > max(c[0], c[2]) + 20 or min(c[0], c[2]) > c[1] + 20


def sky(path):
    """Colour of the top middle of the view, where only the background shows."""
    img = Image.open(path).convert('RGB')
    w, h = img.size
    box = img.crop((w // 2 - 20, 6, w // 2 + 20, 26))
    px = list(box.getdata())
    return tuple(sum(c[k] for c in px) // len(px) for k in range(3))


def near(a, b, tol=6):
    return all(abs(x - y) <= tol for x, y in zip(a, b))


def ppm(path):
    data = Path(path).read_bytes()
    parts = data.split(b'\n', 3)
    w, h = map(int, parts[1].split())
    return Image.frombytes('RGB', (w, h), parts[3][:w * h * 3])


def run(program, backend, name):
    fresh_settings()
    workspace = Path(tempfile.mkdtemp(prefix='rme_background_')) / 'scene'; workspace.mkdir()
    log = OUT / f'{name}_{backend}.log'
    os.environ['RME_TEST_COLOR'] = ' '.join(map(str, PICK))
    os.environ['RME_TEST_OPEN'] = str(test_image())
    with log.open('w', encoding='utf-8') as f:
        p = subprocess.Popen([str(ROOT / 'build_msvc' / program), f'--backend={backend}', f'--project={workspace}',
                              '--gamepad=0', '--audio-offline', '--discard-on-close', '--validation'],
                             cwd=tempfile.gettempdir(), stdout=f, stderr=subprocess.STDOUT)
    read = lambda: log.read_text(encoding='utf-8', errors='replace')
    count = lambda s: read().count(s)
    try:
        shell = wait(p, lambda: find(p).get('RME_EditorSuite'), 'window')
        ch = wait(p, lambda: find(p, shell) if {'RME_Gui', 'RME_Common_RHI'} <= find(p, shell).keys() else None, 'children')
        view = ch['RME_Common_RHI']
        time.sleep(2)
        def shot(tag, where=sky):
            time.sleep(.8); path = OUT / f'{name}_{backend}_{tag}.png'; screenshot(view, path); return where(path)
        def menu(control, label):
            before = count('[scenery] background=')
            u.PostMessageW(shell, 0x111, control, 0); wait(p, lambda: count('[scenery] background=') > before, label)
        def history(control, label):
            before = count(f'[edit-history] {label}')
            u.PostMessageW(shell, 0x111, control, 0); wait(p, lambda: count(f'[edit-history] {label}') > before, label)
        before = shot('default')
        assert near(before, DEFAULT), ('default blue', before)
        menu(2322, 'pick colour')
        picked = shot('picked')
        assert near(picked, PICK), ('picked colour shows', picked)
        history(2214, 'undo=背景颜色'); assert near(shot('undo'), DEFAULT), 'undo restores the blue'
        history(2215, 'redo=背景颜色'); assert near(shot('redo'), PICK), 'redo brings the colour back'
        grey = shot('floor_before', ground)
        assert not warm(grey), ('floor starts grey', grey)
        menu(2325, 'floor colour')
        floor = shot('floor_colour', ground)
        assert warm(floor), ('floor takes the picked colour', grey, floor)
        menu(2324, 'background image')
        assert near(shot('background_image'), TOP, 10), 'background image fills the view'
        menu(2326, 'floor image')
        floor = shot('floor_image', ground)
        assert tinted(floor), ('floor shows the image', floor)
        history(2214, 'undo=地板图片'); assert warm(shot('floor_image_undo', ground)), 'undo brings the floor colour back'
        history(2215, 'redo=地板图片')
        saves = count('[project] saved=')
        u.PostMessageW(shell, 0x111, 1300, 0); wait(p, lambda: count('[project] saved=') > saves, 'save')
        project = next(workspace.glob('*.r?eproj'))
        text = project.read_text(encoding='utf-8')
        assert text.startswith('RME_PROJECT 7\n') and '\nbackground 0.98' in text and 'scenery_test.png' in text and '\nfloor 1 0.98' in text, text[:20]
        menu(2323, 'reset colour')
        assert near(shot('reset'), DEFAULT), 'reset goes back to the blue'
        assert not warm(shot('reset_floor', ground)), 'reset makes the floor grey again'
        errors = [l for l in read().splitlines() if 'VUID' in l or 'D3D12 ERROR' in l or '[gui-error]' in l]
        assert not errors, errors[:5]
        return project, picked

    finally:
        if p.poll() is None:
            u.PostMessageW(shell, 0x10, 0, 0) if 'shell' in dir() else None
            try:
                p.wait(10)
            except subprocess.TimeoutExpired:
                p.kill()


def main():
    results = {}
    programs = [('rme_studio.exe', 'studio')]
    if '--studio-only' not in sys.argv:
        programs.append(('RollingAnime.exe', 'anime'))
    for program, name in programs:
        for backend in ('vulkan', 'd3d12'):
            project, picked = run(program, backend, name)
            results[f'{name}_{backend}'] = picked
            if name == 'studio':
                # The runtime games use draws the saved colour too.
                capture = OUT / f'runtime_{backend}.ppm'
                done = subprocess.run([str(ROOT / 'build_msvc/rhi_viewer.exe'), f'--backend={backend}', str(project), '--frames=8',
                                       '--hidden', f'--capture={capture}', '--gamepad=0', '--audio-offline', '--discard-on-close',
                                       '--validation'], capture_output=True, timeout=90)
                assert done.returncode == 0, done.stderr[-400:]
                image = ppm(capture); image.save(OUT / f'runtime_{backend}.png')
                colour = image.getpixel((image.width // 2, 4))
                assert near(colour, TOP, 10), ('runtime draws the background image', colour)
                assert tinted(ground(image)), ('runtime draws the floor image', ground(image))
                results[f'runtime_{backend}'] = colour
    print(results)
    print('background validation passed')


if __name__ == '__main__':
    main()
