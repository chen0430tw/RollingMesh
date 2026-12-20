"""RollingAnime end to end, on Vulkan and D3D12.

Starts RollingAnime.exe on a scratch project, imports a tower, and drives the bottom
timeline dock the way a user does (toolbar commands, clicks on the frame ruler and
track rows): keys the tower at frame 1 and 49, keys the camera, checks the tween
puts the tower halfway at frame 25, switches the first key to ease-in and shooting
on 2s, undoes and redoes that ease (Ctrl+Z history), keys a light, turns on the 3D onion
skin (blue / green ghosts appear), sets a 320×180 export size, toggles the ink lines (the frame must change and gain dark pixels), plays and
stops, moves the tower through the same keys in 2.5D (no re-bake), keys an MMD expression, exports the timesheet and the PNG frame sequence (and
the MP4 when ffmpeg is on PATH), and saves: the timeline file must round-trip.
Save paths come from RME_TEST_SAVE_AS (a folder here), never from typing into a dialog.
"""
from pathlib import Path
import ctypes as C, ctypes.wintypes as W
import os, shutil, subprocess, tempfile, time
from PIL import Image, ImageChops
from validate_suite import fresh_settings, u, item, write, click, wait, find, pages, screenshot, message, extent, place_fields, ROOT
from validate_stack import tower
OUT = ROOT / 'out/profiling/anime'; OUT.mkdir(parents=True, exist_ok=True)
u.GetDpiForWindow.argtypes = [W.HWND]; u.GetDpiForWindow.restype = W.UINT
CBN_SELCHANGE, BM_CLICK, CB_SETCURSEL, TBM_SETPOS = 1, 0xF5, 0x14E, 0x405
GENE = ROOT / 'vulkan/assets/MMD/Gene/Gene_light.pmx'


def timeline_file(workspace):
    return workspace / 'Anime' / 'timeline.rmetl'


def keys(workspace, name):
    lines = timeline_file(workspace).read_text(encoding='utf-8').splitlines()
    for i, line in enumerate(lines):
        if line.startswith(f'"{name}"'):
            count = int(line.split()[-1])
            return [l.split() for l in lines[i + 1:i + 1 + count]]
    raise AssertionError(f'no track {target}')


def tower_placement(project):
    """x y z yaw scale of the placed tower in a saved project."""
    lines = project.read_text(encoding='utf-8').splitlines()
    for i, line in enumerate(lines):
        if line.startswith('"model"') and 'tower.obj' in line:
            return [float(v) for v in lines[i + 1].split()]
    raise AssertionError('tower not saved')


LIGHT_LIST = 2205   # DockLights


def tinted(on_path, off_path):
    """Pixels the onion skin turned blue (earlier frames) or green (later frames)."""
    on, off = Image.open(on_path).convert('RGB'), Image.open(off_path).convert('RGB')
    blue = green = 0
    for (r, g, b), (r0, g0, b0) in zip(on.getdata(), off.getdata()):
        if abs(r - r0) + abs(g - g0) + abs(b - b0) < 40:
            continue
        if b > g + 15 and b > r + 30:
            blue += 1
        elif g > r + 25 and g > b + 15:
            green += 1
    return blue, green


def dark(path):
    img = Image.open(path).convert('L')
    return sum(n for n, v in img.getcolors(1 << 20) if v < 70)


def main():
    results = {}
    ffmpeg = shutil.which('ffmpeg')
    for backend in ('vulkan', 'd3d12'):
        fresh_settings()
        workspace = Path(tempfile.mkdtemp(prefix='rme_anime_')) / '动画'; workspace.mkdir()
        models = workspace / 'models'; models.mkdir(); tower(models)
        exports = workspace / 'exports'; exports.mkdir()
        os.environ['RME_TEST_SAVE_AS'] = str(exports)   # a folder: each export keeps its suggested name
        log = OUT / f'{backend}.log'
        with log.open('w', encoding='utf-8') as f:
            p = subprocess.Popen([str(ROOT / 'build_msvc/RollingAnime.exe'), f'--backend={backend}', f'--project={workspace}',
                                  '--gamepad=0', '--audio-offline', '--discard-on-close', '--validation'], stdout=f, stderr=subprocess.STDOUT)
        read = lambda: log.read_text(encoding='utf-8', errors='replace')
        count = lambda s: read().count(s)
        try:
            shell = wait(p, lambda: find(p).get('RME_EditorSuite'), 'window')
            buf = C.create_unicode_buffer(256); u.GetWindowTextW(shell, buf, 256)
            assert buf.value.startswith('RollingAnime'), buf.value
            ch = wait(p, lambda: find(p, shell) if {'RME_Gui', 'RME_Common_RHI', 'RME_AnimeTimeline'} <= find(p, shell).keys() else None, 'children')
            gui, view, strip = ch['RME_Gui'], ch['RME_Common_RHI'], ch['RME_AnimeTimeline']
            panels = wait(p, lambda: pages(gui) if len(pages(gui)) == 13 else None, 'panels')
            wait(p, lambda: '[anime] timeline=' in read(), 'timeline loaded')
            assert u.IsWindowVisible(strip), 'timeline tab shown first'
            dpi = u.GetDpiForWindow(strip); px = lambda v: v * dpi // 96
            def save():
                before = count('[project] saved=')
                u.PostMessageW(shell, 0x111, 1300, 0); wait(p, lambda: count('[project] saved=') > before, 'save')
            def cmd(control, note=0, source=None):
                u.SendMessageW(shell, 0x111, (note << 16) | control, source or 0)
            def ruler(frame):   # press and release on the frame ruler at frame (1-based on screen, 0-based here)
                x, y = px(170) + px(10) * frame + px(5), px(10)
                message(strip, 0x201, x, y, 1); message(strip, 0x202, x, y)
            def row(index):     # select a track by its name cell
                x, y = px(40), px(22) + px(22) * index + px(11)
                message(strip, 0x201, x, y, 1); message(strip, 0x202, x, y)

            # Timing first: 24 fps, 49 frames.
            write(shell, 2262, 24); write(shell, 2263, 49); cmd(2265)
            wait(p, lambda: '[anime] settings fps=24 frames=49 on=1' in read(), 'settings')

            assets = panels['assets']; click(gui, 104); write(assets, 601, models / 'tower.obj'); click(assets, 603)
            wait(p, lambda: '[editor-model] loaded=' in read(), 'tower placed')
            # Frame 1: key the selected tower; frame 49: move it 4 m along X and key again.
            cmd(2258); wait(p, lambda: '[anime] key objects=1 frame=1 ' in read(), 'key at frame 1')
            cmd(2256)
            placement = panels['placement']; click(gui, 110)
            place_fields(placement, 4, 0, 0, 90, 2); click(placement, 1208)
            wait(p, lambda: '[editor-placement] position=4' in read(), 'moved')
            cmd(2258); wait(p, lambda: '[anime] key objects=1 frame=49 ' in read(), 'key at frame 49')
            cmd(2274); wait(p, lambda: '[anime] key camera frame=49' in read(), 'camera key')
            # 色指定 of this object alone: the tower takes the toolbar's 影色 / 線色 (one ink slot),
            # then goes back to the project's (no slot).
            cmd(2327); wait(p, lambda: '[anime-material] apply objects=1 palette=1' in read(), 'object colours')
            cmd(2328); wait(p, lambda: '[anime-material] clear objects=1 palette=0' in read(), 'object colours cleared')
            save()
            tower_keys = keys(workspace, 'tower.obj')
            assert [k[0] for k in tower_keys] == ['0', '48'], tower_keys
            start, end = [float(v) for v in tower_keys[0][2:]], [float(v) for v in tower_keys[1][2:]]
            assert end[0] == 4 and end[3] == 90 and end[4] == 2, (start, end)
            # Frame 25 through the ruler: the tower sits halfway (position, yaw and scale).
            ruler(24); time.sleep(.3); save()
            at = tower_placement(workspace / 'Anime.raeproj')
            mid = [(a + b) / 2 for a, b in zip(start, end)]
            assert all(abs(a - b) < 1e-3 for a, b in zip(at, mid)), (at, mid)
            screenshot(view, OUT / f'{backend}_frame25.png')

            # Ease-in on the first key: select the tower row, go to frame 1, pick 缓入.
            row(0); cmd(2252); time.sleep(.4)   # the playhead sync sets the ease box first
            ease = item(shell, 2260); u.SendMessageW(ease, CB_SETCURSEL, 2, 0); cmd(2260, CBN_SELCHANGE, ease)
            wait(p, lambda: '[anime] ease in frame=1' in read(), 'ease in')
            # Undo / redo of timeline edits through the editor history.
            cmd(2214); wait(p, lambda: '[edit-history] undo=补间缓动' in read(), 'undo ease'); save()
            assert keys(workspace, 'tower.obj')[0][1] == 'linear', keys(workspace, 'tower.obj')[0]
            cmd(2215); wait(p, lambda: '[edit-history] redo=补间缓动' in read(), 'redo ease'); save()
            assert keys(workspace, 'tower.obj')[0][1] == 'in', keys(workspace, 'tower.obj')[0]
            # Light keyframe: the first light of the dock list.
            lights = item(shell, LIGHT_LIST); u.SendMessageW(lights, 0x186, 0, 0)   # LB_SETCURSEL
            cmd(2280); wait(p, lambda: '[anime] key light:0 frame=1' in read(), 'light key'); save()
            light = keys(workspace, '光源 1（方向光）')
            assert len(light) == 1 and len(light[0]) == 2 + 7, light
            cmd(2214); wait(p, lambda: '[edit-history] undo=动画关键帧' in read(), 'undo light key'); save()
            assert '"light:0"' not in timeline_file(workspace).read_text(encoding='utf-8'), 'light key undone'
            # On 2s.
            on = item(shell, 2264); u.SendMessageW(on, CB_SETCURSEL, 1, 0); cmd(2264, CBN_SELCHANGE, on)
            wait(p, lambda: 'on=2' in read(), 'shoot on 2s')

            # 3D onion skin: blue ghosts before and green after the frame.
            ruler(24); time.sleep(.8); screenshot(view, OUT / f'{backend}_onion_off.png')
            u.SendMessageW(item(shell, 2281), BM_CLICK, 0, 0)
            wait(p, lambda: '[anime] options onion=1' in read(), 'onion on'); time.sleep(.8)
            screenshot(view, OUT / f'{backend}_onion.png')
            ghosts = tinted(OUT / f'{backend}_onion.png', OUT / f'{backend}_onion_off.png')
            assert ghosts[0] > 100 and ghosts[1] > 1000, ('blue and green ghosts', ghosts)
            u.SendMessageW(item(shell, 2281), BM_CLICK, 0, 0)
            wait(p, lambda: '[anime] options onion=0' in read(), 'onion off')
            # Export size independent of the viewport.
            write(shell, 2284, 320); write(shell, 2285, 180); cmd(2265)
            wait(p, lambda: 'export=320x180' in read(), 'export size')

            # Ink lines: off, then on again; the frame changes and gains dark pixels.
            ruler(24); time.sleep(.8)
            u.SendMessageW(item(shell, 2267), BM_CLICK, 0, 0)
            wait(p, lambda: 'style toon=1 outline=0' in read(), 'outline off'); time.sleep(.8)
            screenshot(view, OUT / f'{backend}_plain.png')
            u.SendMessageW(item(shell, 2267), BM_CLICK, 0, 0)
            wait(p, lambda: 'style toon=1 outline=1' in read(), 'outline on'); time.sleep(.8)
            screenshot(view, OUT / f'{backend}_ink.png')
            plain, ink = OUT / f'{backend}_plain.png', OUT / f'{backend}_ink.png'
            assert ImageChops.difference(Image.open(plain).convert('RGB'), Image.open(ink).convert('RGB')).getbbox(), 'ink lines change the frame'
            assert dark(ink) > dark(plain) + 150, ('ink lines add dark pixels', dark(plain), dark(ink))

            # Play and stop.
            cmd(2254); wait(p, lambda: '[anime] playing=1' in read(), 'play'); time.sleep(1)
            cmd(2254); wait(p, lambda: '[anime] playing=0' in read(), 'stop')

            # 2.5D animation: the same keys move the sliced tower in the 2.5D view.
            world = panels['world']; click(gui, 101)
            u.SendMessageW(item(world, 1840), 0xF1, 1, 0); click(world, 1845)
            wait(p, lambda: '[stack] baked=tower.obj' in read(), '2.5D on')
            ruler(0); time.sleep(.8); screenshot(view, OUT / f'{backend}_25d_first.png')
            ruler(48); time.sleep(.8); screenshot(view, OUT / f'{backend}_25d_last.png')
            a, b = (Image.open(OUT / f'{backend}_25d_{n}.png').convert('RGB') for n in ('first', 'last'))
            moved25 = ImageChops.difference(a, b).getbbox()
            assert moved25, '2.5D frames follow the timeline'
            assert read().count('[stack] baked=tower.obj') == 1, 'moving does not re-bake the slices'
            u.SendMessageW(item(world, 1840), 0xF1, 0, 0); click(world, 1845)
            wait(p, lambda: '[stack] enabled=0' in read(), '2.5D off')

            # MMD expression key.
            morph = None
            if GENE.exists():
                click(gui, 104); write(assets, 601, GENE); click(assets, 603)
                box = item(shell, 2269)
                wait(p, lambda: u.SendMessageW(box, 0x146, 0, 0) > 0, 'morph list')   # CB_GETCOUNT
                u.SendMessageW(box, CB_SETCURSEL, 0, 0); u.SendMessageW(item(shell, 2270), TBM_SETPOS, 1, 80)
                cmd(2252); cmd(2271); wait(p, lambda: '[anime] key morph:' in read(), 'morph key')
                morph = [l for l in read().splitlines() if '[anime] key morph:' in l][-1]
                # One bone on its own timeline track, keyed from the 动作 panel.
                motion = panels['motion']; click(gui, 106)
                bones = item(motion, 807)
                wait(p, lambda: u.SendMessageW(bones, 0x146, 0, 0) > 0, 'bone list')
                u.SendMessageW(bones, CB_SETCURSEL, 0, 0)
                write(motion, 808, 15); write(motion, 809, 0); write(motion, 810, 0)
                click(motion, 2329); wait(p, lambda: '[anime] key bone:0' in read(), 'bone key')
                save()
                tl = timeline_file(workspace).read_text(encoding='utf-8').splitlines()
                at = next(i for i, l in enumerate(tl) if l.startswith('"骨骼') and '"bone:0"' in l)
                assert [float(v) for v in tl[at + 1].split()[2:]] == [15, 0, 0], tl[at:at + 2]

            # Timesheet and frames.
            cmd(2273); wait(p, lambda: '[anime-export] timesheet=' in read(), 'timesheet')
            sheet = (exports / 'timesheet.csv').read_text(encoding='utf-8-sig')
            assert sheet.splitlines()[1].startswith('帧,秒+帧,tower.obj,镜头'), sheet.splitlines()[:2]
            assert len(sheet.splitlines()) == 2 + 49, len(sheet.splitlines())
            cmd(2272); wait(p, lambda: '[anime-export] frames=49' in read(), 'frames exported')
            frames = sorted((exports / 'animation_frames').glob('frame_*.png'))
            assert len(frames) == 49, len(frames)
            first, last = Image.open(frames[0]).convert('RGB'), Image.open(frames[-1]).convert('RGB')
            assert first.size == (320, 180), first.size
            assert first.size == last.size and ImageChops.difference(first, last).getbbox(), 'the animation moves'
            assert frames[1].read_bytes() == frames[0].read_bytes() and frames[2].read_bytes() != frames[1].read_bytes(), 'on 2s: frame 2 repeats frame 1, frame 3 is a new drawing'
            video = None
            if ffmpeg:
                wait(p, lambda: '[anime-export] video=' in read() or 'ffmpeg-exit=' in read(), 'ffmpeg')
                assert '[anime-export] video=' in read(), [l for l in read().splitlines() if 'anime-export' in l]
                video = (exports / 'animation.mp4').stat().st_size
                assert video > 1000, video

            save()
            text = timeline_file(workspace).read_text(encoding='utf-8')
            assert text.startswith('rmetimeline 4\nfps 24 frames 49 on 2\nrender 1 1 '), text[:80]
            assert ' 0 in ' in text, 'ease kept'
            errors = [l for l in read().splitlines() if 'VUID' in l or 'D3D12 ERROR' in l or '[gui-error]' in l]
            assert not errors, errors[:5]
            results[backend] = {'frames': len(frames), 'video_bytes': video, 'morph': morph, 'dark_plain': dark(plain), 'dark_ink': dark(ink), 'ghosts': ghosts, '2.5d_moved': moved25}
        finally:
            if p.poll() is None:
                u.PostMessageW(shell, 0x10, 0, 0) if 'shell' in dir() else None
                try:
                    p.wait(10)
                except subprocess.TimeoutExpired:
                    p.kill()
    print(results)
    print('anime validation passed')


if __name__ == '__main__':
    main()
