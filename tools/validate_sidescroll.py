"""2.5D side-scrolling in the real Studio, on Vulkan and D3D12.

The striped tower from validate_stack is sliced along its depth and seen from the
side. Checks: the side checkbox switches at once and lowers the default elevation to
10 degrees, the model is baked into depth slices and drawn, turning the view leaves
the heading alone, the exported sheet is upright (a middle slice: wide base at the bottom, narrow top),
and in Play scripted input that would also walk forward only moves the character to
the right, on the lane it started on. No validation errors.
"""
from pathlib import Path
import json, os, subprocess, tempfile, time
from PIL import Image
from validate_suite import fresh_settings, u, item, write, click, wait, find, pages, screenshot, message, extent, ROOT
from validate_stack import tower, camera
OUT = ROOT / 'out/profiling/sidescroll'; OUT.mkdir(parents=True, exist_ok=True)

def position(line):
    return [float(x) for x in line.split('position=')[1].split()[0].split(',')]

def main():
    results = {}
    for backend in ('vulkan', 'd3d12'):
        fresh_settings()
        workspace = Path(tempfile.mkdtemp(prefix='rme_side_')) / '横版'; workspace.mkdir()
        models = workspace / 'models'; models.mkdir(); tower(models)
        sheet = workspace / 'side_sheet.png'
        os.environ['RME_TEST_SAVE_AS'] = str(sheet)       # Studio uses it instead of showing the Save As dialog
        log = OUT / f'{backend}.log'
        with log.open('w', encoding='utf-8') as f:
            # Scripted play input x=1, z=1: right and forward at once.
            p = subprocess.Popen([str(ROOT / 'build_msvc/rme_studio.exe'), f'--backend={backend}', f'--project={workspace}', '--gamepad=0', '--audio-offline',
                                  '--discard-on-close', '--validation', '--play-input=1,1'], stdout=f, stderr=subprocess.STDOUT)
        read = lambda: log.read_text(encoding='utf-8', errors='replace')
        lines = lambda prefix: [l for l in read().splitlines() if l.startswith(prefix)]
        try:
            shell = wait(p, lambda: find(p).get('RME_EditorSuite'), 'studio')
            ch = wait(p, lambda: find(p, shell) if {'RME_Gui', 'RME_Common_RHI'} <= find(p, shell).keys() else None, 'children')
            gui, view = ch['RME_Gui'], ch['RME_Common_RHI']
            panels = wait(p, lambda: pages(gui) if len(pages(gui)) == 13 else None, 'panels')
            world = panels['world']
            wait(p, lambda: '[project] opened=' in read(), 'project')
            saves = lambda: read().count('[project] saved=')
            def save():
                before = saves(); u.PostMessageW(shell, 0x111, 1300, 0); wait(p, lambda: saves() > before, 'save')
                return camera(workspace / 'Studio.rmeproj')
            click(gui, 104); write(panels['assets'], 601, models / 'tower.obj'); click(panels['assets'], 603)
            wait(p, lambda: '[editor-model] loaded=' in read(), 'tower placed')
            click(gui, 105); write(panels['materials'], 708, models / 'stripes.png'); click(panels['materials'], 710)
            wait(p, lambda: '[editor-material] applied' in read(), 'texture')
            click(gui, 101)
            u.SendMessageW(item(world, 1847), 0xF5, 0, 0)                                  # side checkbox, 2.5D still off
            wait(p, lambda: any(l.endswith('pitch=10 side=1') and 'enabled=0' in l for l in lines('[stack]')), 'side switches at once, elevation 10')
            u.SendMessageW(item(world, 1840), 0xF5, 0, 0)                                  # 2.5D on
            wait(p, lambda: any(l.endswith('pitch=10 side=1') and 'enabled=1' in l for l in lines('[stack]')), '2.5D side view on')
            wait(p, lambda: lines('[stack] baked=tower.obj'), 'depth slices baked')
            baked = lines('[stack] baked=tower.obj')[-1]
            assert 'size=50x42 layers=42' in baked, baked                                  # x columns, y rows, z layers (0.04 m)
            time.sleep(1.5); screenshot(view, OUT / f'{backend}_side.png')
            colours = Image.open(OUT / f'{backend}_side.png').convert('RGB').getcolors(1 << 20)
            warm = sum(n for n, (r, g, b) in colours if r > 110 and r > b + 60)
            assert warm > 300, ('side slices visible', warm)
            # Turning does not change the heading of the side view.
            before = save(); w, h = extent(view)
            message(view, 0x204, w // 2, h // 2, 2)
            for i in range(1, 16): message(view, 0x200, w // 2 + i * 15, h // 2 + i * 10, 2); time.sleep(.02)
            message(view, 0x205, w // 2 + 225, h // 2 + 150); time.sleep(.3)
            assert save()[3:5] == before[3:5], 'side view keeps its heading and elevation'
            # Upright sheet: a middle layer cuts base and top block, the wide base at the bottom.
            click(gui, 110); click(panels['placement'], 1201); time.sleep(.3)
            click(gui, 101); u.PostMessageW(world, 0x111, 1846, 0)
            wait(p, lambda: lines('[stack-export]'), 'export')
            assert f'file={sheet}' in lines('[stack-export]')[-1], lines('[stack-export]')
            img = Image.open(sheet); assert img.size == (50 * 42, 42), img.size
            front = img.crop((21 * 50, 0, 22 * 50, 42))
            opaque = lambda row: sum(front.getpixel((x, row))[3] > 0 for x in range(50))
            assert opaque(41) > opaque(0) > 0, ('upright: wide base below, narrow top above', opaque(0), opaque(41))
            # Play: x=1, z=1 input only moves right, on the starting lane.
            click(gui, 101); click(world, 1806)
            wait(p, lambda: lines('[studio-play] started'), 'play'); time.sleep(3)
            click(world, 1806); wait(p, lambda: lines('[studio-play] last position='), 'stop')
            start, end = position(lines('[studio-play] started')[-1]), position(lines('[studio-play] last position=')[-1])
            assert end[0] - start[0] > 1.5 and abs(end[2] - start[2]) < 1e-3, ('moves right only', start, end)
            u.PostMessageW(shell, 0x10, 0, 0); assert p.wait(30) == 0
            assert 'validationErrors=0' in read() and '2.5D 切片失败' not in read(), read()[-1500:]
            results[backend] = dict(depth_slices='50x42x42', warm_pixels=warm, sheet=list(img.size), moved_x=round(end[0] - start[0], 2), lane_drift=abs(end[2] - start[2]))
            print(backend, '2.5D side-scrolling: PASS', flush=True)
        finally:
            if p.poll() is None: p.terminate()
    (OUT / 'report.json').write_text(json.dumps(results, indent=2), encoding='utf-8'); print(json.dumps(results))

if __name__ == '__main__':
    main()
