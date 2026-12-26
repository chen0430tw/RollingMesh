"""三渲二演员: skinned glTF figures standing in the scene, posed by the anime timeline.

Opens RollingAnime on a scratch project whose scene stands three copies of Fox.glb and
whose timeline moves and poses two of them, then checks, on Vulkan and D3D12:
  * all three actors load (clips and joints are reported) and draw in the viewport;
  * the timeline owns the pose: frame 1 and the middle of the cut differ, and by the last
    frame the keyed actor has crossed to the other side of the picture;
  * which clip plays is the track's own value: two actors posed at the same moment in
    different clips do not look the same;
  * 「演员轨道」 gives the actor that has no track one, keyed where the scene stands it,
    and that track survives a save;
  * 赛璐璐吃撮影: a painted cel laid into the scene before the 撮影 pass hides the actor behind
    it, and comes back as painted — flat, with no ink dots along its edge and no bloom where
    the paint is white;
  * the export renders every frame of the cut.
Screenshots land in out/profiling/anime_actor/.
"""
from pathlib import Path
import ctypes as C
import os, subprocess, tempfile, time
from PIL import Image, ImageChops, ImageStat
from validate_suite import fresh_settings, u, write, wait, find, pages, message, ROOT
from validate_language import screenshot

OUT = ROOT / 'out/profiling/anime_actor'; OUT.mkdir(parents=True, exist_ok=True)
FOX = ROOT / 'vulkan/assets/Fox.glb'
CAST = [(-1.25, 0.0), (1.25, 0.0), (0.0, -2.2)]   # the third one is left without a track

TIMELINE = """rmetimeline 6
fps 24 frames 24 on 1
render 1 1 1.2
onion 0 2 2 3
export 640 360
paper 960 540 0
shade 0.58 0.55 0.76 0.02 0.35
ink 0.02 0.015 0.025 0.45 0.8 1.4
photo 0 0 0 1 0.72 0.5 0
layers 0 1 1
palette 0
tracks 3
"狐狸 左" "actor:0" 0 0 0 1 normal 2
 0 linear -1.25 0 180 1 0.4
 23 linear 1.25 0 180 1 1.4
"狐狸 右" "actor:1" 0 0 0 1 normal 1
 0 hold 1.25 0 180 2 0.4
"遮挡" "cel:遮挡" 0 0 0 1 normal 1
 0 hold 1
"""

# 赛璐璐: a flat teal panel with a white band, over the middle fox. Fractions of the paper.
PANEL = (0.42, 0.34, 0.60, 0.66)
PANEL_RGB = (36, 110, 120)
BAND = (0.44, 0.37, 0.58, 0.42)


def paint_cel(folder):
    """One drawing: a flat panel that covers the middle actor, with a pure white band in it."""
    w, h = 960, 540
    cel = Image.new('RGBA', (w, h), (0, 0, 0, 0))
    box = [round(PANEL[0] * w), round(PANEL[1] * h), round(PANEL[2] * w), round(PANEL[3] * h)]
    cel.paste(Image.new('RGBA', (box[2] - box[0], box[3] - box[1]), PANEL_RGB + (255,)), (box[0], box[1]))
    band = [round(BAND[0] * w), round(BAND[1] * h), round(BAND[2] * w), round(BAND[3] * h)]
    cel.paste(Image.new('RGBA', (band[2] - band[0], band[3] - band[1]), (255, 255, 255, 255)), (band[0], band[1]))
    folder.mkdir(parents=True)
    cel.save(folder / '1.png')


def warm(path, box):
    """Pixels of a fox (warm orange) inside a part of the shot: it is in the picture at all."""
    im = Image.open(path).convert('RGB').crop(box)
    return sum(1 for r, g, b in im.get_flattened_data() if r > 120 and r > g + 25 and g > b)


def silhouette(path, box, size=128):
    """The fox's own shape in that part of the shot, cut out and scaled to one size, so two
    actors can be compared whatever they stand."""
    im = Image.open(path).convert('RGB').crop(box)
    mask = Image.new('L', im.size, 0)
    mask.putdata([255 if (r > 120 and r > g + 25 and g > b) else 0 for r, g, b in im.get_flattened_data()])
    bbox = mask.getbbox()
    assert bbox, ('nothing of the actor in', box)
    return mask.crop(bbox).resize((size, size))


def moved(a, b):
    """Pixels that really changed between two frames. The figures are a small part of a wide
    shot, so a whole-frame average would drown them."""
    d = ImageChops.difference(Image.open(a).convert('RGB'), Image.open(b).convert('RGB')).convert('L')
    return sum(1 for v in d.get_flattened_data() if v > 20)


def main():
    assert FOX.exists(), f'needs the sample model at {FOX}'
    results = {}
    for backend in ('vulkan', 'd3d12'):
        workspace = Path(tempfile.mkdtemp(prefix='rme_actor_')) / 'cut'
        (workspace / 'Anime').mkdir(parents=True)
        (workspace / 'Anime' / 'timeline.rmetl').write_text(TIMELINE, encoding='utf-8')
        paint_cel(workspace / 'Anime' / 'cels' / '遮挡')
        scene = workspace / 'stage.rmscene'
        scene.write_text('floor 0\nspawn 40 40\n' + ''.join(
            f'actor "{FOX.as_posix()}" {x} {z} 1.4 180\n' for x, z in CAST), encoding='utf-8')
        exports = workspace / 'exports'
        exports.mkdir()
        fresh_settings()
        os.environ['RME_TEST_SAVE_AS'] = str(exports)
        log = OUT / f'{backend}.log'
        with log.open('w', encoding='utf-8') as f:
            p = subprocess.Popen([str(ROOT / 'build_msvc/RollingAnime.exe'), f'--backend={backend}',
                                  f'--project={workspace}', f'--scene={scene}', '--gamepad=0', '--audio-offline',
                                  '--discard-on-close', '--validation', '--preview-yaw=0', '--preview-pitch=6',
                                  '--preview-distance=5', '--preview-target=0,0.6,0'],
                                 stdout=f, stderr=subprocess.STDOUT)
        read = lambda: log.read_text(encoding='utf-8', errors='replace')
        count = lambda s: read().count(s)
        try:
            shell = wait(p, lambda: find(p).get('RME_EditorSuite'), 'window')
            ch = wait(p, lambda: find(p, shell)
                      if {'RME_Gui', 'RME_Common_RHI', 'RME_AnimeTimeline'} <= find(p, shell).keys() else None,
                      'children')
            gui, view, strip = ch['RME_Gui'], ch['RME_Common_RHI'], ch['RME_AnimeTimeline']
            wait(p, lambda: len(pages(gui)) == 13, 'panels')
            wait(p, lambda: '[anime] timeline=' in read(), 'timeline loaded')
            wait(p, lambda: count('[actor] ') >= len(CAST), 'actors loaded')
            dpi = C.windll.user32.GetDpiForWindow(shell) or 96
            px = lambda v: int(v * dpi / 96)

            def cmd(control, note=0, source=None):
                u.SendMessageW(shell, 0x111, (note << 16) | control, source or 0)

            def ruler(frame):   # click the frame ruler, the way a user moves the playhead
                x, y = px(170) + px(10) * frame + px(5), px(10)
                message(strip, 0x201, x, y, 1); message(strip, 0x202, x, y)
                time.sleep(.8)

            def shot(name):
                time.sleep(.9)
                path = OUT / f'{backend}_{name}.png'
                for _ in range(12):
                    try:
                        screenshot(view, path)
                        return path
                    except Exception:
                        time.sleep(1)
                raise RuntimeError('no viewport image')

            loaded = [l for l in read().splitlines() if l.startswith('[actor] ')]
            assert len(loaded) == len(CAST), loaded
            assert all('clips=3' in l and 'joints=' in l for l in loaded), loaded

            first = shot('frame1')
            w, h = Image.open(first).size
            left, right = (0, 0, w // 2, h), (w // 2, 0, w, h)
            assert warm(first, left) > 200 and warm(first, right) > 200, ('both actors drawn',
                                                                          warm(first, left), warm(first, right))
            # Same model, same moment of the cut, different clip: the two shapes cannot match.
            shapes = ImageChops.difference(silhouette(first, left), silhouette(first, right))
            clip_gap = 100 * sum(1 for v in shapes.get_flattened_data() if v > 96) / (128 * 128)
            assert clip_gap > 8, ('the clip is the track\'s own value', clip_gap)

            # 赛璐璐吃撮影: the painted panel hides the middle actor, and the paint itself comes
            # back flat — no ink along its edge, no AO over it, and white paint stays white.
            picture = Image.open(first).convert('RGB')
            found = Image.new('L', picture.size, 0)       # the painted panel, wherever the paper lands
            found.putdata([255 if max(abs(px[k] - PANEL_RGB[k]) for k in range(3)) < 16 else 0
                           for px in picture.get_flattened_data()])
            box = found.getbbox()
            assert box and box[2] - box[0] > 60 and box[3] - box[1] > 60, ('the paint is on screen', box)
            assert warm(first, box) < 40, ('the paint hides the actor behind it', warm(first, box))
            inner = picture.crop((box[0] + 4, box[1] + 4, box[2] - 4, box[3] - 4))
            pixels = list(inner.get_flattened_data())
            white = [k for k, px in enumerate(pixels) if min(px) > 200]
            assert len(white) > 400, ('the white band is on screen', len(white))
            body = sorted(min(pixels[k]) for k in white)     # the band's own pixels, its soft edge last
            darkest = body[len(body) // 2]
            assert darkest > 245, ('white paint comes back white, not dimmed by the cap', darkest)
            # Away from the band every pixel must be the flat colour it was painted: no ink dots
            # along the edge, no AO over it, nothing of the actor it covers.
            band_rows = {k // inner.width + dy for k in white for dy in (-2, -1, 0, 1, 2)}   # and its soft edge
            stray = sum(1 for k, px in enumerate(pixels)
                        if k // inner.width not in band_rows
                        and max(abs(px[j] - PANEL_RGB[j]) for j in range(3)) > 10)
            assert stray * 300 < len(pixels), ('the paint comes back as painted', stray, len(pixels))

            ruler(12)
            middle = shot('frame13')
            assert moved(first, middle) > 500, ('the timeline poses the actor', moved(first, middle))
            ruler(23)
            last = shot('frame24')
            assert warm(last, left) * 4 < warm(first, left), ('the actor crossed the picture',
                                                              warm(first, left), warm(last, left))

            # 演员轨道: the third actor has none, so the button makes exactly one.
            cmd(2333)
            wait(p, lambda: 'edit=演员轨道' in read() or 'actor tracks=1' in read(), 'actor tracks')
            before = count('[project] saved=')
            write(gui, 1304, str(workspace / 'cut.raeproj'))   # name the project file, as a user would
            u.PostMessageW(shell, 0x111, 1300, 0)
            wait(p, lambda: count('[project] saved=') > before, 'save')
            text = (workspace / 'Anime' / 'timeline.rmetl').read_text(encoding='utf-8')
            assert '"actor:2"' in text and '"actor:0"' in text, text[:500]

            cmd(2272)
            wait(p, lambda: '[anime-export] size=' in read(), 'frames exported')
            frames = sorted((exports / 'animation_frames').glob('frame_*.png'))
            assert len(frames) == 24, len(frames)
            assert moved(frames[0], frames[12]) > 300, ('exported frames move', moved(frames[0], frames[12]))
            results[backend] = {'actors': len(loaded), 'clip_gap': round(clip_gap, 2),
                                'cel_stray': stray, 'cel_white': darkest,
                                'posed_pixels': moved(first, middle),
                                'warm_left_first': warm(first, left), 'warm_left_last': warm(last, left),
                                'frames': len(frames)}
        finally:
            u.PostMessageW(shell, 0x10, 0, 0)
            try:
                p.wait(25)
            except subprocess.TimeoutExpired:
                p.kill()
    print(results)
    print('anime actor validation passed')


if __name__ == '__main__':
    main()
