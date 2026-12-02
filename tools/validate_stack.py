"""2.5D sprite-stack mode in the real Studio, on Vulkan and D3D12.

Imports a two-block tower (OBJ, fitted to 2 m), gives it a striped texture, turns 2.5D on from the World
panel, and checks: the model is baked into slices and drawn (screenshots before and
after, the frame changes and the sky stays), picking still works through the
orthographic camera, the sprite sheet export (path given through RME_TEST_SAVE_AS,
never by typing into a dialog) writes a PNG of the expected size, the
setting is saved as a version 6 project, undo turns it off again, Reset Camera returns
to the opening view while 2.5D is on, dragging up and down in 2.5D leaves the 3D
elevation alone, a click on the checkbox switches 2.5D at once, 90 (straight down)
and 10 degree elevations show the model and panning still works, and there are no
validation errors.
"""
from pathlib import Path
import ctypes as C, ctypes.wintypes as W
import json, os, struct, subprocess, tempfile, time, zlib
from PIL import Image, ImageChops
from validate_suite import fresh_settings, u, item, write, click, wait, find, pages, screenshot, message, extent, ROOT
OUT = ROOT / 'out/profiling/stack'; OUT.mkdir(parents=True, exist_ok=True)
u.FindWindowExW.argtypes = [W.HWND, W.HWND, W.LPCWSTR, W.LPCWSTR]; u.FindWindowExW.restype = W.HWND
u.GetDlgCtrlID.argtypes = [W.HWND]

def png(path, w, h, pixel):
    rows = b''.join(b'\0' + b''.join(pixel(x, y) for x in range(w)) for y in range(h))
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    path.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))

def tower(folder):
    """A 1.2 x 0.6 x 1.0 m base with a 0.4 m cube on top, textured with stripes."""
    png(folder / 'stripes.png', 8, 8, lambda x, y: b'\xe0\x40\x30' if (x // 2) % 2 else b'\xf0\xd0\x40')
    lines = []; faces = []
    def box(x0, y0, z0, x1, y1, z1):
        base = len([l for l in lines if l.startswith('v ')])
        for i in range(8):
            lines.append(f'v {x1 if i & 1 else x0} {y1 if i & 2 else y0} {z1 if i & 4 else z0}')
        for a, b, c, d in ((0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)):
            faces.append(f'f {base+a+1}/1 {base+b+1}/2 {base+c+1}/3 {base+d+1}/4')
    box(-.6, 0, -.5, .6, .6, .5); box(-.2, .6, -.2, .2, 1.0, .2)
    lines += ['vt 0 0', 'vt 1 0', 'vt 1 1', 'vt 0 1'] + faces
    (folder / 'tower.obj').write_text('\n'.join(lines) + '\n', encoding='utf-8')

def camera(project):
    """target x y z, yaw, pitch, distance, fov from a saved project."""
    for line in project.read_text(encoding='utf-8').splitlines():
        parts = line.split()
        if len(parts) == 7 and abs(float(parts[6]) - 1.0471975) < 1e-4:
            return [round(float(x), 4) for x in parts]
    raise AssertionError('no camera line')

def main():
    results = {}
    for backend in ('vulkan', 'd3d12'):
        fresh_settings()
        workspace = Path(tempfile.mkdtemp(prefix='rme_stack_')) / '切片'; workspace.mkdir()
        models = workspace / 'models'; models.mkdir(); tower(models)
        log = OUT / f'{backend}.log'
        with log.open('w', encoding='utf-8') as f:
            sheet = workspace / 'tower_sheet.png'
            os.environ['RME_TEST_SAVE_AS'] = str(sheet)   # Studio uses it instead of showing the Save As dialog
            p = subprocess.Popen([str(ROOT / 'build_msvc/rme_studio.exe'), f'--backend={backend}', f'--project={workspace}', '--gamepad=0', '--audio-offline', '--discard-on-close', '--validation'], stdout=f, stderr=subprocess.STDOUT)
        read = lambda: log.read_text(encoding='utf-8', errors='replace')
        try:
            shell = wait(p, lambda: find(p).get('RME_EditorSuite'), 'studio')
            ch = wait(p, lambda: find(p, shell) if {'RME_Gui', 'RME_Common_RHI'} <= find(p, shell).keys() else None, 'children')
            gui, view = ch['RME_Gui'], ch['RME_Common_RHI']
            panels = wait(p, lambda: pages(gui) if len(pages(gui)) == 13 else None, 'panels')
            assets, worldPanel = panels['assets'], panels['world']
            wait(p, lambda: '[project] opened=' in read(), 'project')
            saves = lambda: read().count('[project] saved=')
            def save():
                before = saves(); u.PostMessageW(shell, 0x111, 1300, 0); wait(p, lambda: saves() > before, 'save')
                return camera(workspace / 'Studio.rmeproj')
            opening = save()
            click(gui, 104); write(assets, 601, models / 'tower.obj'); click(assets, 603)
            wait(p, lambda: '[editor-model] loaded=' in read(), 'tower placed')
            material = panels['materials']; click(gui, 105); write(material, 708, models / 'stripes.png'); click(material, 710)
            wait(p, lambda: '[editor-material] applied' in read(), 'striped texture applied')
            click(gui, 204); time.sleep(1.5)                                   # reset camera, settle
            screenshot(view, OUT / f'{backend}_3d.png')
            click(gui, 101)
            u.SendMessageW(item(worldPanel, 1840), 0xF1, 1, 0)                 # BM_SETCHECK
            for field, value in ((1841, '0.05'), (1842, '128'), (1843, '0.35'), (1844, '55')): write(worldPanel, field, value)
            click(worldPanel, 1845)
            wait(p, lambda: '[stack] enabled=1 voxel=0.05 max=128 shade=0.35 pitch=55' in read(), 'enable 2.5D')
            wait(p, lambda: '[stack] baked=tower.obj' in read(), 'tower baked into slices')
            line = [l for l in read().splitlines() if l.startswith('[stack] baked=tower.obj')][-1]
            assert 'size=40x34 layers=34' in line, line   # OBJ import fits the tower to 2 m
            time.sleep(1.5); screenshot(view, OUT / f'{backend}_25d.png')
            a = Image.open(OUT / f'{backend}_3d.png').convert('RGB'); b = Image.open(OUT / f'{backend}_25d.png').convert('RGB')
            diff = ImageChops.difference(a, b).getbbox()
            assert diff is not None, '2.5D changes the frame'
            # Stripe colours of the texture show up in the slices.
            colours = b.getcolors(1 << 20)
            warm = sum(n for n, (r, g, bl) in colours if r > 110 and r > bl + 60)   # red and yellow stripes
            assert warm > 200, ('textured slices visible', warm)
            # Picking through the orthographic camera: the centre of the view is on the tower.
            w, h = extent(view)
            message(view, 0x201, w // 2, h // 2, 1); message(view, 0x202, w // 2, h // 2)
            wait(p, lambda: '[editor-selection] mouse selected=1' in read(), 'pick the stacked tower')
            # Sprite sheet export (the path comes from RME_TEST_SAVE_AS).
            click(gui, 101); u.PostMessageW(worldPanel, 0x111, 1846, 0)
            wait(p, lambda: '[stack-export] file=' in read(), 'sheet exported')
            assert f'[stack-export] file={sheet}' in read(), [l for l in read().splitlines() if 'stack-export' in l]
            img = Image.open(sheet); assert img.size == (40 * 34, 34), img.size
            assert img.getpixel((0, 0))[3] in (0, 255)
            # Saved as a version 6 project; undo turns it off again.
            save()
            text = (workspace / 'Studio.rmeproj').read_text(encoding='utf-8')
            assert text.startswith('RME_PROJECT 6') and '\nstack 1 0.05' in text, text[:200]
            u.PostMessageW(shell, 0x111, 2214, 0); wait(p, lambda: '[edit-history] undo=2.5D 设置' in read(), 'undo 2.5D')
            # A click on the checkbox switches 2.5D at once (no Apply needed).
            box = item(worldPanel, 1840); click(gui, 101)
            on = read().count('[stack] enabled=1'); u.SendMessageW(box, 0xF5, 0, 0)   # BM_CLICK
            wait(p, lambda: read().count('[stack] enabled=1') > on, 'checkbox turns 2.5D on')
            # Turning and zooming in 2.5D, then Reset Camera: back to the opening view.
            w, h = extent(view)
            message(view, 0x204, w // 2, h // 2, 2)
            for i in range(1, 16): message(view, 0x200, w // 2 + i * 15, h // 2 + i * 12, 2); time.sleep(.02)
            message(view, 0x205, w // 2 + 225, h // 2 + 180); message(view, 0x020A, w // 2, h // 2, (-480 & 0xffff) << 16); time.sleep(.5)
            moved = save(); assert moved[3] != opening[3] and moved[5] != opening[5], (moved, opening)
            assert moved[4] == opening[4], ('dragging in 2.5D keeps the 3D elevation', moved, opening)
            click(gui, 204); time.sleep(.5)
            assert save() == opening, 'Reset Camera returns to the opening view in 2.5D'
            # A drag that only moves up and down changes nothing in 2.5D; turning it off keeps that view.
            message(view, 0x204, w // 2, h // 2, 2)
            for i in range(1, 16): message(view, 0x200, w // 2, h // 2 + i * 15, 2); time.sleep(.02)
            message(view, 0x205, w // 2, h // 2 + 225); time.sleep(.3)
            off = read().count('[stack] enabled=0'); u.SendMessageW(box, 0xF5, 0, 0)
            wait(p, lambda: read().count('[stack] enabled=0') > off, 'checkbox turns 2.5D off')
            time.sleep(1); assert save() == opening, 'leaving 2.5D returns to the 3D view'
            screenshot(view, OUT / f'{backend}_back_to_3d.png')
            # Any elevation from 1 to 90 degrees, including straight down.
            u.SendMessageW(box, 0xF1, 1, 0)
            for pitch in ('90', '10'):
                write(worldPanel, 1844, pitch); click(worldPanel, 1845)
                wait(p, lambda: any(l.startswith('[stack] enabled=1') and (f'pitch={pitch} side=' in l) for l in read().splitlines()), 'pitch ' + pitch)
                time.sleep(1.2); screenshot(view, OUT / f'{backend}_pitch{pitch}.png')
                shot = Image.open(OUT / f'{backend}_pitch{pitch}.png').convert('RGB').getcolors(1 << 20)
                assert sum(n for n, (r, g, bl) in shot if r > 110 and r > bl + 60) > 100, ('tower visible at pitch ' + pitch)
            message(view, 0x207, w // 2, h // 2, 16)                               # middle drag pans
            for i in range(1, 11): message(view, 0x200, w // 2 + i * 10, h // 2, 16); time.sleep(.02)
            message(view, 0x208, w // 2 + 100, h // 2)
            panned = save(); assert all(abs(x) < 10000 for x in panned) and panned[:3] != opening[:3], panned
            time.sleep(1.5); screenshot(view, OUT / f'{backend}_undo.png')
            u.PostMessageW(shell, 0x10, 0, 0); assert p.wait(30) == 0
            assert 'validationErrors=0' in read() and '2.5D 切片失败' not in read(), read()[-1500:]
            results[backend] = dict(slices='40x34x34', sheet=list(img.size), warm_pixels=warm, picked=True, project_version=6, reset_camera=True, pitch_kept=True, checkbox_immediate=True, pitch_90_and_10=True)
            print(backend, '2.5D sprite stacking: PASS', flush=True)
        finally:
            if p.poll() is None: p.terminate()
    (OUT / 'report.json').write_text(json.dumps(results, indent=2), encoding='utf-8'); print(json.dumps(results))

if __name__ == '__main__':
    main()
