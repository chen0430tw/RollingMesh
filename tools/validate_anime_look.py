"""RollingAnime look and compositing, on Vulkan and D3D12.

Opens RollingAnime on a scratch project whose timeline already exposes a hand-drawn cel
(a red block on layer A) with "2D over 3D" on, then drives the timeline dock:
  * the cel shows over the 3D viewport, and goes away when "2D over 3D" is unchecked;
  * 色指定: moving the light / shadow border changes the shading;
  * 撮影: glow, diffusion and a gradient wash change the frame; two 撮影 keys make a
    "photo" track; undo / redo of the look goes through the editor history;
  * layer export: the picture plus colour, line and cel layers as transparent PNG sequences
    (colour layer opaque only where something was drawn, line layer mostly transparent);
  * the saved timeline is version 3 and keeps the look, the layers and the photo track.
Save paths come from RME_TEST_SAVE_AS (a folder), never from typing into a dialog.
"""
from pathlib import Path
import ctypes as C
import os, subprocess, tempfile, time
from PIL import Image, ImageChops
from validate_suite import fresh_settings, u, item, text as control_text, write, click, wait, find, pages, place_fields, ROOT
from validate_language import screenshot
from validate_stack import tower

OUT = ROOT / 'out/profiling/anime_look'; OUT.mkdir(parents=True, exist_ok=True)
BM_CLICK = 0xF5
TIMELINE = """rmetimeline 3
fps 24 frames 12 on 1
render 1 1 1.5
onion 0 2 2 3
export 320 180
paper 1920 1080 0
shade 0.62 0.56 0.78 0.05 0
ink 0.02 0.015 0.025 0.25 0.5 1
photo 0 0 0 1 0.72 0.5 0
layers 0 1
tracks 1
"A" "cel:A" 0 0 0 1
 0 hold 1
"""


def red(path, box=None):
    img = Image.open(path).convert('RGBA')
    if box:
        img = img.crop(box)
    return sum(1 for r, g, b, a in img.getdata() if a > 200 and r > 170 and g < 90 and b < 90)


def alphas(path):
    a = Image.open(path).convert('RGBA').getchannel('A')
    hist = a.histogram()
    return hist[0], sum(hist[1:255]), hist[255]   # transparent, partial, opaque


def main():
    results = {}
    for backend in ('vulkan', 'd3d12'):
        fresh_settings()
        workspace = Path(tempfile.mkdtemp(prefix='rme_look_')) / 'look'; workspace.mkdir()
        models = workspace / 'models'; models.mkdir(); tower(models)
        (workspace / 'Anime').mkdir()
        (workspace / 'Anime' / 'timeline.rmetl').write_text(TIMELINE, encoding='utf-8')
        cel = Image.new('RGBA', (1920, 1080), (0, 0, 0, 0))
        cel.paste((220, 30, 40, 255), (60, 60, 560, 420))
        (workspace / 'Anime' / 'cels' / 'A').mkdir(parents=True); cel.save(workspace / 'Anime' / 'cels' / 'A' / '1.png')
        exports = workspace / 'exports'; exports.mkdir()
        os.environ['RME_TEST_SAVE_AS'] = str(exports)
        log = OUT / f'{backend}.log'
        with log.open('w', encoding='utf-8') as f:
            p = subprocess.Popen([str(ROOT / 'build_msvc/RollingAnime.exe'), f'--backend={backend}', f'--project={workspace}',
                                  '--gamepad=0', '--audio-offline', '--discard-on-close', '--validation'], stdout=f, stderr=subprocess.STDOUT)
        read = lambda: log.read_text(encoding='utf-8', errors='replace')
        count = lambda s: read().count(s)
        try:
            shell = wait(p, lambda: find(p).get('RME_EditorSuite'), 'window')
            ch = wait(p, lambda: find(p, shell) if {'RME_Gui', 'RME_Common_RHI', 'RME_AnimeTimeline'} <= find(p, shell).keys() else None, 'children')
            gui, view = ch['RME_Gui'], ch['RME_Common_RHI']
            panels = wait(p, lambda: pages(gui) if len(pages(gui)) == 13 else None, 'panels')
            wait(p, lambda: '[anime] timeline=' in read() and 'tracks=1' in read(), 'timeline loaded')
            def cmd(control):
                u.SendMessageW(shell, 0x111, control, 0)
            def shot(name):
                time.sleep(.9); path = OUT / f'{backend}_{name}.png'; screenshot(view, path); return path
            def save():
                before = count('[project] saved=')
                u.PostMessageW(shell, 0x111, 1300, 0); wait(p, lambda: count('[project] saved=') > before, 'save')
            def look(what):
                before = count('[anime] look ')
                cmd(2317); wait(p, lambda: count('[anime] look ') > before, what)

            # 3D + 2D: the cel drawing shows over the 3D picture (top-left quarter of the view).
            w, h = Image.open(shot('probe')).size
            corner = (0, 0, w // 2, h // 2)
            over = shot('cels_over')
            assert red(over, corner) > 2000, ('cel over 3D', red(over, corner))
            u.SendMessageW(item(shell, 2307), BM_CLICK, 0, 0)
            wait(p, lambda: 'over3d=0' in read(), 'cels over 3D off')
            plain = shot('cels_off')
            assert red(plain, corner) < red(over, corner) // 10, ('cel gone', red(plain, corner))
            u.SendMessageW(item(shell, 2307), BM_CLICK, 0, 0)
            wait(p, lambda: count('over3d=1') >= 1, 'cels over 3D on again')

            # A tower to shade and outline, keyed at frame 1 and moved by frame 12.
            assets = panels['assets']; click(gui, 104); write(assets, 601, models / 'tower.obj'); click(assets, 603)
            wait(p, lambda: '[editor-model] loaded=' in read(), 'tower placed')
            cmd(2258); wait(p, lambda: '[anime] key objects=1 frame=1 ' in read(), 'key at frame 1')
            cmd(2256)
            placement = panels['placement']; click(gui, 110)
            place_fields(placement, 3, 0, 0, 45, 1.5); click(placement, 1208)
            wait(p, lambda: '[editor-placement] position=3' in read(), 'moved')
            cmd(2258); wait(p, lambda: '[anime] key objects=1 frame=12 ' in read(), 'key at frame 12')
            base = shot('base')

            # 色指定: the light / shadow border moved far up shades most of the tower.
            write(shell, 2296, 0.9); look('border')
            shaded = shot('border')
            shade_diff = ImageChops.difference(Image.open(base).convert('RGB'), Image.open(shaded).convert('RGB')).getbbox()
            assert shade_diff, 'the shadow border changes the shading'
            write(shell, 2296, 0.05); look('border back')

            # 画风预设: 低画质 flattens the look, 高画质 turns 撮影 on, both in one go.
            def field_text(control):
                return control_text(item(shell, control))  # WM_GETTEXT: it is another process's control
            def preset(index, name):
                box = item(shell, 2331)
                before = count('[anime] preset ')
                u.SendMessageW(box, 0x14E, index, 0)                       # CB_SETCURSEL
                u.SendMessageW(shell, 0x111, (1 << 16) | 2331, box)        # CBN_SELCHANGE
                wait(p, lambda: count('[anime] preset ') > before, name)
                time.sleep(.5)   # the look row is filled in on the next GUI tick
            preset(0, '低画质')
            assert field_text(2305) == '0' and field_text(2301) == '0', ('低画质 flattens the row',
                                                                        field_text(2305), field_text(2301))
            flat = shot('preset_low')
            preset(2, '高画质')
            assert field_text(2309) == '1.2' and field_text(2298) == '0.35', ('高画质 fills the row in',
                                                                             field_text(2309), field_text(2298))
            rich = shot('preset_high')
            assert ImageChops.difference(Image.open(flat).convert('RGB'),
                                         Image.open(rich).convert('RGB')).getbbox(), '画风预设 changes the frame'
            cmd(2214); wait(p, lambda: '[edit-history] undo=画风预设' in read(), 'undo the preset')
            cmd(2215); wait(p, lambda: '[edit-history] redo=画风预设' in read(), 'redo the preset')
            preset(1, 'アニメ風')
            assert field_text(2309) == '0' and field_text(2305) == '1', ('アニメ風 is the standard look',
                                                                        field_text(2309), field_text(2305))

            # 撮影: glow, diffusion and a gradient wash from the top.
            write(shell, 2309, 2); write(shell, 2311, 0.6); write(shell, 2313, 0.8); look('photo look')
            photo = shot('photo')
            a, b = Image.open(base).convert('RGB'), Image.open(photo).convert('RGB')
            assert ImageChops.difference(a, b).getbbox(), '撮影 changes the frame'
            # The gradient comes from the top: the top rows change more than the bottom rows.
            top = ImageChops.difference(a.crop((w // 2, 0, w, h // 8)), b.crop((w // 2, 0, w, h // 8)))
            bottom = ImageChops.difference(a.crop((w // 2, h * 7 // 8, w, h)), b.crop((w // 2, h * 7 // 8, w, h)))
            mean = lambda im: sum(sum(px) for px in im.getdata()) / max(1, im.width * im.height)
            assert mean(top) > mean(bottom) + 2, ('gradient from the top', mean(top), mean(bottom))
            cmd(2214); wait(p, lambda: '[edit-history] undo=动漫风格 / 撮影' in read(), 'undo look')
            cmd(2215); wait(p, lambda: '[edit-history] redo=动漫风格 / 撮影' in read(), 'redo look')

            # 赛璐璐吃撮影: the drawing goes into the scene before the 撮影 pass instead of onto the
            # finished frame. With 撮影 on that must show on the drawing; with 撮影 off it must not
            # change it at all (the cel is put back into the scene's HDR space first).
            def cel_mean(path):
                im = Image.open(path).convert('RGB').crop(corner)
                return sum(sum(px) for px in im.getdata()) / (im.width * im.height)
            def gap(x, y):
                a, b = Image.open(x).convert('RGB').crop(corner), Image.open(y).convert('RGB').crop(corner)
                d = ImageChops.difference(a, b)
                return sum(sum(px) for px in d.getdata()) / (d.width * d.height)
            late_on = shot('cels_late_photo')
            cmd(2332); look('cels into 撮影')                    # the switch, applied with the look
            assert ' inphoto=1' in read(), [l for l in read().splitlines() if 'look glow' in l][-1]
            early_on = shot('cels_early_photo')
            assert gap(late_on, early_on) > 2, ('撮影 reaches the drawing', gap(late_on, early_on))
            assert cel_mean(early_on) > cel_mean(late_on), 'the glow brightens the cel corner'
            write(shell, 2309, 0); write(shell, 2311, 0); write(shell, 2313, 0); look('photo off')
            early_off = shot('cels_early_nophoto')
            cmd(2332); look('cels back on top')                  # same picture, 撮影 off either way
            late_off = shot('cels_late_nophoto')
            # 赛璐璐挡住 3D: with 撮影 off the two paths must give the same picture. The paint comes
            # back exactly as painted (the HDR round trip loses nothing), and its rim stays clean
            # too: the opaque paint owns the depth there, and the drawing's own coverage keeps the
            # AO and the ink lines off it, so nothing is stroked along the edge of the painting.
            on, off = Image.open(early_off).convert('RGB'), Image.open(late_off).convert('RGB')
            painted = Image.new('L', on.size, 0)
            painted.putdata([255 if r > 190 and g < 90 and b < 90 else 0 for r, g, b in on.get_flattened_data()])
            box = painted.getbbox()
            assert box and box[2] - box[0] > 80 and box[3] - box[1] > 80, ('the drawing is on screen', box)
            changed = ImageChops.difference(on, off).convert('L')
            inside = changed.crop((box[0] + 6, box[1] + 6, box[2] - 6, box[3] - 6))
            moved = sum(1 for v in inside.get_flattened_data() if v > 2)
            assert moved < 20, ('without 撮影 the paint is untouched', moved)
            rim = changed.crop((max(0, box[0] - 3), box[1], min(on.width, box[2] + 3), min(on.height, box[3] + 3)))
            edge = sum(1 for v in rim.get_flattened_data() if v > 16)
            assert edge < 400, ('no contour is drawn along the edge of the painting', edge)
            cmd(2332); look('switch on for the save below')
            time.sleep(.6)   # let the look row be filled in before typing the 撮影 values back
            write(shell, 2309, 2); write(shell, 2311, 0.6); write(shell, 2313, 0.8); look('photo look back')

            # 撮影 keys: no glow on frame 1, the glow above on frame 12.
            cmd(2252)
            write(shell, 2309, 0); cmd(2318); wait(p, lambda: '[anime] key photo frame=1' in read(), 'photo key 1')
            cmd(2256)
            write(shell, 2309, 3); cmd(2318); wait(p, lambda: '[anime] key photo frame=12' in read(), 'photo key 12')

            # Layer export: picture + colour + line + cels, 12 frames each.
            u.SendMessageW(item(shell, 2306), BM_CLICK, 0, 0)
            wait(p, lambda: 'layers=1' in read(), 'layer export on')
            cmd(2272); wait(p, lambda: '[anime-export] frames=12' in read(), 'frames exported')
            folder = exports / 'animation_frames'
            sets = {name: sorted((folder / name if name else folder).glob('frame_*.png')) for name in ('', 'color', 'line', 'cels')}
            assert all(len(v) == 12 for v in sets.values()), {k: len(v) for k, v in sets.items()}
            picture = Image.open(sets[''][0])
            assert picture.size == (320, 180) and Image.open(sets['color'][0]).size == (320, 180), picture.size
            assert red(sets[''][0]) > 1000, ('cel in the picture', red(sets[''][0]))
            clear, _, solid = alphas(sets['color'][0])
            assert clear > 1000 and solid > 1000, ('colour layer: sky clear, scene opaque', clear, solid)
            assert red(sets['color'][0]) < 50, 'colour layer has no cel'
            clear, partial, solid = alphas(sets['line'][-1])
            assert clear > 320 * 180 * 0.7 and partial + solid > 50, ('line layer: mostly clear, some ink', clear, partial, solid)
            assert red(sets['cels'][0]) > 1000 and alphas(sets['cels'][0])[0] > 20000, 'cel layer: the drawing on clear'
            assert ImageChops.difference(Image.open(sets['color'][0]).convert('RGB'), Image.open(sets['color'][-1]).convert('RGB')).getbbox(), 'the colour layer moves'

            save()
            text = (workspace / 'Anime' / 'timeline.rmetl').read_text(encoding='utf-8')
            assert text.startswith('rmetimeline 6\n'), text[:40]   # the version 3 file above still reads
            assert '\nlayers 1 1 1\n' in text and '\nphoto 3 0.6' in text, text
            assert '"photo" 0 0 0 1 normal 2\n' in text, text      # opacity and blend follow the exposure
            errors = [l for l in read().splitlines() if 'VUID' in l or 'D3D12 ERROR' in l or '[gui-error]' in l]
            assert not errors, errors[:5]
            results[backend] = {'cel_red': red(over, corner), 'line_alpha': alphas(sets['line'][-1])}
        finally:
            if p.poll() is None:
                u.PostMessageW(shell, 0x10, 0, 0) if 'shell' in dir() else None
                try:
                    p.wait(10)
                except subprocess.TimeoutExpired:
                    p.kill()
    print(results)
    print('anime look validation passed')


if __name__ == '__main__':
    main()
