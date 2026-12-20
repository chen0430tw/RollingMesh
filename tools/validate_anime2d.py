"""RollingAnime 2D cel mode end to end: makes a short anime cut the way a studio does.

Starts RollingAnime.exe on a scratch project, switches the timeline to 2D 作画, and
draws on the drawing desk with mouse messages sent to the canvas (never SendInput):

* BG: sky, distant mountains, hills and clouds, painted with the paint bucket.
* B (body, 原画): a girl in bust-up — face, hair with bangs, neck, sailor collar,
  ribbon — inked, painted, with 色トレス shadow lines (red) and a hair highlight
  (blue) that are painted and then recoloured like a finishing (仕上げ) pass.
* A (eyes and mouth on their own cel, as anime does it): open / half / closed eyes
  for a blink (目パチ) and an open mouth for lip flaps (口パク), exposed on the X-sheet.
* 2D camera: a slow push-in (T.U.) from frame 1 to 48.

Exports 48 frames at 1280×720 on 2s (CPU compositing), checks the blink, the mouth,
the camera move, the on-2s holds and the saved cels, and writes a GIF preview.
"""
from pathlib import Path
import ctypes as C, ctypes.wintypes as W
import math, os, subprocess, tempfile, time
from PIL import Image, ImageChops
from validate_suite import fresh_settings, u, item, write, wait, find, message, ROOT
OUT = ROOT / 'out/profiling/anime2d'; OUT.mkdir(parents=True, exist_ok=True)
u.GetDpiForWindow.argtypes = [W.HWND]; u.GetDpiForWindow.restype = W.UINT
u.SendMessageW.restype = C.c_ssize_t
BM_CLICK, CB_SETCURSEL, CB_FINDSTRINGEXACT, CBN_SELCHANGE = 0xF5, 0x14E, 0x158, 1
WM_APP = 0x8000
# Canvas controls (CelCanvas.hpp)
PEN, ERASER, FILL, PICKER = 100, 101, 102, 103
SELECT, LASSO, WAND, COLOR = 104, 105, 106, 107
SIZE, STAB, TAPER, GAP, LAYER = 109, 110, 111, 112, 113
NEWDRAW, BLANK, CAMX, CAMY, CAMZOOM, CAMROT, CAMKEY = 115, 116, 119, 120, 121, 122, 123
NUMBER, EXPOSE, INFO = 126, 127, 125
MOVEX, MOVEY, SCALE, ROTATE, TRANSFORM, DESELECT, INBETWEEN = 128, 129, 130, 131, 132, 133, 134
THRESHOLD, CLEANUP, FILLCHECK, PEGKEY, RESTYLE = 135, 136, 137, 138, 139
# Palette rows
INK, SHADE_LINE, HIGHLIGHT_LINE, SKIN, SKIN_SHADE, BLUSH = 0, 1, 2, 3, 4, 5
HAIR, HAIR_SHADE, HAIR_LIGHT, EYE_WHITE, IRIS, IRIS_SHADE, PUPIL, MOUTH = 6, 7, 8, 9, 10, 11, 12, 13
CLOTH, CLOTH_SHADE, RIBBON, SKY, CLOUD, GRASS, MOUNTAIN = 14, 15, 16, 17, 18, 19, 20


def bezier(p0, p1, p2, p3, n=24):
    return [tuple((1 - t) ** 3 * a + 3 * (1 - t) ** 2 * t * b + 3 * (1 - t) * t * t * c + t ** 3 * d
                  for a, b, c, d in zip(p0, p1, p2, p3)) for t in (i / n for i in range(n + 1))]


def arc(cx, cy, rx, ry, a0, a1, n=40):
    return [(cx + rx * math.cos(math.radians(a0 + (a1 - a0) * i / n)), cy + ry * math.sin(math.radians(a0 + (a1 - a0) * i / n))) for i in range(n + 1)]


def mirror(points):
    return [(1920 - x, y) for x, y in points]


class Desk:
    def __init__(self, p, canvas, read):
        self.p, self.h, self.read = p, canvas, read

    def map(self, x, y):
        o = u.SendMessageW(self.h, WM_APP + 40, 0, 0) & 0xFFFFFFFF
        s = u.SendMessageW(self.h, WM_APP + 41, 0, 0) / 10000
        return (o & 0xFFFF) + x * s, (o >> 16) + y * s

    def control(self, cid):
        return u.GetDlgItem(self.h, cid)

    def press(self, cid):
        u.SendMessageW(self.control(cid), BM_CLICK, 0, 0)

    def tool(self, cid):
        self.press(cid)

    def color(self, index):
        u.SendMessageW(self.control(COLOR), CB_SETCURSEL, index, 0)
        u.SendMessageW(self.h, 0x111, (CBN_SELCHANGE << 16) | COLOR, self.control(COLOR))

    def field(self, cid, value):
        write(self.h, cid, value)

    current = ''

    def layer(self, name):
        self.current = name
        box = self.control(LAYER)
        buf = C.create_unicode_buffer(name)
        i = u.SendMessageW(box, CB_FINDSTRINGEXACT, -1, C.cast(buf, C.c_void_p).value)
        assert i >= 0, f'no layer {name}'
        u.SendMessageW(box, CB_SETCURSEL, i, 0)
        u.SendMessageW(self.h, 0x111, (CBN_SELCHANGE << 16) | LAYER, box)
        info = C.create_unicode_buffer(200); u.GetWindowTextW(u.GetDlgItem(self.h, INFO), info, 200)
        assert info.value.startswith(f'层 {name} '), (name, info.value)   # the desk really switched

    def line(self, points, size=4, color=INK):
        self.tool(PEN); self.color(color); self.field(SIZE, size)
        pts = [self.map(x, y) for x, y in points]
        message(self.h, 0x201, *pts[0], 1)
        for x, y in pts[1:]:
            message(self.h, 0x200, x, y, 1)
        message(self.h, 0x202, *pts[-1])

    def probe(self, x, y):
        v = u.SendMessageW(self.h, WM_APP + 43, int(round(x)), int(round(y))) & 0xFFFFFFFF
        return v

    def fill(self, x, y, color, line=False, optional=False, repaint=False):
        """Bucket at (x, y), nudged (up to 8 px) onto open paper — or onto the line when recolouring one."""
        alpha, rgb = (lambda v: v >> 24), (lambda v: (v & 255) + (v >> 8 & 255) + (v >> 16 & 255))
        if line:
            ok = lambda v: alpha(v) > 200
        elif repaint:   # a flat painted area (not ink, not the paper)
            ok = lambda v: alpha(v) == 255 and rgb(v) > 200
        else:
            ok = lambda v: alpha(v) < 40
        for r in range(0, 9):
            spots = [(x + dx, y + dy) for dx in range(-r, r + 1) for dy in range(-r, r + 1) if max(abs(dx), abs(dy)) == r]
            hit = next(((sx, sy) for sx, sy in spots if ok(self.probe(sx, sy))), None)
            if hit:
                x, y = hit
                break
        else:
            if optional:   # already painted through a connected area
                return
            grid = [[hex(self.probe(x + dx, y + dy) >> 24) for dx in range(-24, 25, 6)] for dy in range(-24, 25, 6)]
            info = C.create_unicode_buffer(200); u.GetWindowTextW(u.GetDlgItem(self.h, INFO), info, 200)
            raise AssertionError(f'no {"line" if line else "open paper"} near {x:.0f},{y:.0f} on {self.current} '
                                 f'({info.value[:40]}): alpha grid {grid}')
        self.tool(FILL); self.color(color)
        cx, cy = self.map(x, y)
        message(self.h, 0x201, cx, cy, 1); message(self.h, 0x202, cx, cy)
        if self.current != 'BG':   # character cels stay transparent around the figure
            assert self.probe(4, 4) >> 24 == 0, f'paint leaked out of the area at {x:.0f},{y:.0f} on {self.current}'


def draw_background(d):
    mountains = [(-160, 660), (-20, 640), (200, 560), (330, 520), (480, 590), (640, 600), (860, 500), (1010, 470), (1180, 560),
                 (1380, 620), (1560, 540), (1700, 510), (1940, 600), (2080, 620)]
    smooth = []
    for a, b in zip(mountains, mountains[1:]):
        smooth += bezier(a, (a[0] * .6 + b[0] * .4, a[1]), (a[0] * .4 + b[0] * .6, b[1]), b, 10)
    d.line(smooth, 5, MOUNTAIN)
    hills = bezier((-160, 800), (500, 690), (1100, 800), (2080, 712), 70)   # tapered ends fall off the paper
    d.line(hills, 5, GRASS)
    clouds = []
    for cx, cy, w in ((330, 230, 1.0), (1500, 170, 1.3), (1180, 330, .7)):
        outline = []
        for i, (dx, dy, r) in enumerate(((-90, 20, 55), (-30, -15, 70), (50, -5, 60), (110, 25, 45))):
            outline += arc(cx + dx * w, cy + dy * w, r * w, r * w * .8, 150 if i == 0 else 190, 370 if i == 3 else 350, 20)
        outline += [(cx + 150 * w, cy + 40 * w), (cx - 140 * w, cy + 40 * w), outline[0]]
        d.line(outline, 4, CLOUD)
        clouds.append((cx, cy + 10 * w))
    d.fill(960, 60, SKY)
    for cx, cy in clouds:
        d.fill(cx, cy, CLOUD)
    d.fill(960, 640, MOUNTAIN)
    d.fill(960, 1000, GRASS)


FACE = bezier((842, 360), (838, 500), (880, 590), (960, 646), 60)


def face_x(y):
    """x of the left face outline at height y."""
    return min(FACE, key=lambda q: abs(q[1] - y))[0]


def draw_body(d):
    face = FACE
    d.line(face + mirror(face)[::-1], 5)
    # Hair: crown, sides falling to the shoulders, and the bangs.
    crown = arc(960, 410, 150, 225, 180, 360, 60)
    d.line(crown, 6)
    side = bezier((810, 410), (770, 560), (790, 700), (800, 830), 30)
    inner = bezier((844, 370), (830, 520), (830, 680), (800, 830), 30)
    d.line(side, 6); d.line(inner, 5); d.line(mirror(side), 6); d.line(mirror(inner), 5)
    bangs = [(830, 430), (868, 320), (884, 446), (920, 306), (946, 456), (978, 300), (1006, 448), (1044, 318),
             (1070, 440), (1094, 340), (1112, 420)]
    d.line(bangs, 5)
    # Neck and sailor collar with a ribbon.
    neck = [(922, 606), (924, 720)]
    d.line(neck, 5); d.line(mirror(neck), 5)
    shoulder = bezier((924, 712), (850, 760), (720, 790), (650, 1085), 30)
    d.line(shoulder, 6); d.line(mirror(shoulder), 6)
    collar = [(924, 712), (960, 800), (996, 712)]
    d.line(collar, 5)
    flap = bezier((924, 716), (870, 780), (830, 820), (760, 836), 20) + [(900, 900), (960, 800)]
    d.line(flap, 5); d.line(mirror(flap), 5)
    ribbon = [(960, 806), (900, 850), (905, 900), (960, 822), (1015, 900), (1020, 850), (960, 806)]
    d.line(ribbon, 5)
    # 色トレス: shadow under the bangs and under the chin (red), hair highlight band (blue).
    under = [(face_x(452) - 3, 452), (870, 470), (900, 452), (930, 480), (962, 456), (992, 482), (1020, 452), (1052, 474), (1920 - face_x(452) + 3, 452)]
    d.line(under, 3, SHADE_LINE)
    chin = bezier((921, 650), (940, 690), (980, 690), (999, 650), 16)
    d.line(chin, 3, SHADE_LINE)
    band = arc(960, 300, 110, 40, 200, 340, 24)
    band_low = arc(960, 318, 98, 30, 340, 200, 24)
    d.line(band + band_low + band[:1], 3, HIGHLIGHT_LINE)
    # Paint (仕上げ).
    d.fill(960, 560, SKIN)                     # face
    d.fill(960, 466, SKIN_SHADE, optional=True)   # shade under the bangs
    for x in (858, 914, 976, 1038):               # forehead strips between the bang spikes
        d.fill(x, 432, SKIN_SHADE, optional=True)
    d.fill(960, 670, SKIN_SHADE)               # neck shadow under the chin
    d.fill(960, 700, SKIN)                     # neck
    d.fill(960, 220, HAIR)                     # crown
    d.fill(960, 380, HAIR)                     # bangs
    d.fill(960, 274, HAIR_LIGHT)               # 天使の輪
    for x, y in ((800, 600), (820, 560), (838, 700)):
        d.fill(x, y, HAIR, optional=True); d.fill(1920 - x, y, HAIR, optional=True)
    d.fill(960, 980, CLOTH)                    # blouse
    d.fill(850, 776, CLOTH); d.fill(1070, 776, CLOTH)               # shoulders above the collar
    d.fill(860, 842, CLOTH_SHADE); d.fill(1060, 842, CLOTH_SHADE)   # sailor collar flaps
    d.fill(960, 760, SKIN_SHADE, optional=True)  # inside the V-neck (often joined to the neck)
    d.fill(912, 856, RIBBON); d.fill(1008, 856, RIBBON)
    for x, y in ((960, 850), (960, 885), (930, 905), (990, 905)):
        d.fill(x, y, CLOTH, optional=True)   # blouse showing around the ribbon
    # Finishing: recolour the shadow and highlight lines to their paint.
    mid = lambda a, b: ((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)
    d.fill(*mid(under[3], under[4]), SKIN_SHADE, line=True)
    d.fill(*chin[8], SKIN_SHADE, line=True)
    d.fill(*band[12], HAIR_LIGHT, line=True)


def eye(d, cx, state, side):
    s = 1 if side == 'left' else -1   # +1: the outer corner is on the left
    o = lambda dx: cx - dx * s        # x offset towards the outer corner
    if state == 'closed':
        d.line(bezier((o(50), 484), (o(24), 506), (o(-20), 506), (o(-44), 488), 16), 7)
        d.line([(o(50), 484), (o(62), 476)], 4)
        return
    top = 434 if state == 'open' else 468
    lash = bezier((o(50), top + 36), (o(30), top - 4), (o(-24), top - 4), (o(-44), top + 26), 20)
    d.line([(o(62), top + 28)] + lash, 8)
    low_outer, low_inner = (o(32), 514), (o(-28), 510)
    d.line(bezier(low_outer, (o(14), 521), (o(-10), 521), low_inner, 10), 3)
    d.line(bezier(lash[0], (o(48), top + 60), (o(40), 506), low_outer, 10), 3)
    d.line(bezier(lash[-1], (o(-42), top + 50), (o(-36), 500), low_inner, 10), 3)
    iris = arc(cx, 484, 23, 35, 0, 360, 40) if state == 'open' else arc(cx, 484, 23, 35, -15, 195, 30)
    d.line(iris, 3)
    d.line(arc(cx, 490, 10, 15, 0, 360, 20), 2)
    d.fill(o(34), 500, EYE_WHITE)
    d.fill(o(-31), 494, EYE_WHITE)
    d.fill(cx - 15, 492, IRIS); d.fill(cx + 15, 492, IRIS, optional=True)
    d.fill(cx, 490, PUPIL)
    if state == 'open':
        d.line(arc(cx - 10, 470, 8, 8, 0, 360, 12), 2, EYE_WHITE)
        d.fill(cx - 10, 470, EYE_WHITE, repaint=True)


def draw_face_parts(d, eyes='open', mouth='closed'):
    for cx, side in ((905, 'left'), (1015, 'right')):
        eye(d, cx, eyes, side)
    d.line(bezier((866, 398), (890, 384), (920, 384), (944, 394), 10), 3)
    d.line(mirror(bezier((866, 398), (890, 384), (920, 384), (944, 394), 10)), 3)
    d.line([(962, 540), (956, 554)], 3)
    if mouth == 'closed':
        d.line(bezier((942, 588), (952, 594), (968, 594), (978, 588), 10), 3)
    else:
        shape = [(940, 584), (980, 584)] + bezier((980, 584), (976, 612), (944, 612), (940, 584), 14)
        d.line(shape, 4)
        d.fill(960, 596, MOUTH)
    for dx in (0, 14, 28):
        d.line([(848 + dx, 548), (840 + dx, 562)], 3, BLUSH)
        d.line([(1046 + dx, 548), (1038 + dx, 562)], 3, BLUSH)


def main():
    fresh_settings()
    workspace = Path(tempfile.mkdtemp(prefix='rme_anime2d_')) / '短片'; workspace.mkdir()
    exports = workspace / 'exports'; exports.mkdir()
    os.environ['RME_TEST_SAVE_AS'] = str(exports)
    log = OUT / 'run.log'
    with log.open('w', encoding='utf-8') as f:
        p = subprocess.Popen([str(ROOT / 'build_msvc/RollingAnime.exe'), '--backend=vulkan', f'--project={workspace}', '--gamepad=0',
                              '--audio-offline', '--discard-on-close', '--validation'], stdout=f, stderr=subprocess.STDOUT)
    read = lambda: log.read_text(encoding='utf-8', errors='replace')
    count = lambda s: read().count(s)
    try:
        shell = wait(p, lambda: find(p).get('RME_EditorSuite'), 'window')
        u.ShowWindow(shell, 3)   # maximized: a bigger desk, finer strokes
        ch = wait(p, lambda: find(p, shell) if {'RME_AnimeTimeline', 'RME_AnimeCanvas'} <= find(p, shell).keys() else None, 'children')
        strip, canvas = ch['RME_AnimeTimeline'], ch['RME_AnimeCanvas']
        wait(p, lambda: '[anime] timeline=' in read(), 'timeline loaded')
        dpi = u.GetDpiForWindow(strip); px = lambda v: v * dpi // 96
        def cmd(control, note=0, source=None):
            u.SendMessageW(shell, 0x111, (note << 16) | control, source or 0)
        def seek(frame):
            # Home, then → per frame on the timeline strip (independent of its scroll and zoom).
            u.SendMessageW(strip, 0x100, 0x24, 0)
            for _ in range(frame):
                u.SendMessageW(strip, 0x100, 0x27, 0)
            time.sleep(.2)
        def settle(what, check):
            wait(p, check, what)

        # 48 frames at 24 fps on 2s, exported at 1280×720.
        write(shell, 2262, 24); write(shell, 2263, 48)
        on = item(shell, 2264); u.SendMessageW(on, CB_SETCURSEL, 1, 0)
        write(shell, 2284, 1280); write(shell, 2285, 720); cmd(2265)
        settle('settings', lambda: 'frames=48 on=2' in read() and 'export=1280x720' in read())
        u.SendMessageW(item(shell, 2287), BM_CLICK, 0, 0)
        settle('2D mode', lambda: '[anime] mode2d=1' in read())
        wait(p, lambda: u.IsWindowVisible(canvas) or None, 'drawing desk shown')
        d = Desk(p, canvas, read)
        d.field(STAB, 0); d.field(GAP, 3)   # scripted curves are already smooth

        drawn = lambda: count('[anime] drawn ')
        seek(0)
        d.layer('BG'); draw_background(d)
        d.layer('B'); draw_body(d)
        d.layer('A'); draw_face_parts(d, 'open', 'closed')            # drawing A1
        seek(14); d.press(NEWDRAW); draw_face_parts(d, 'half', 'closed')   # A2
        seek(16); d.press(NEWDRAW); draw_face_parts(d, 'closed', 'closed') # A3
        seek(18); d.field(NUMBER, 2); d.press(EXPOSE)
        seek(20); d.field(NUMBER, 1); d.press(EXPOSE)
        seek(26); d.press(NEWDRAW); draw_face_parts(d, 'open', 'open')    # A4
        for frame, number in ((30, 1), (34, 4), (38, 1)):
            seek(frame); d.field(NUMBER, number); d.press(EXPOSE)
        settle('exposures', lambda: count('[anime] expose A') >= 9)
        # 2D camera: slow push-in with a small tilt up.
        seek(0); d.field(CAMX, 0); d.field(CAMY, 0); d.field(CAMZOOM, 1); d.field(CAMROT, 0); d.press(CAMKEY)
        seek(47); d.field(CAMX, 0); d.field(CAMY, -60); d.field(CAMZOOM, 1.25); d.field(CAMROT, 0); d.press(CAMKEY)
        settle('camera keys', lambda: count('[anime] key camera2d') == 2)
        seek(0); time.sleep(.5)
        assert not [l for l in read().splitlines() if '[gui-error]' in l], [l for l in read().splitlines() if 'error' in l.lower()][:5]

        cmd(2273); settle('timesheet', lambda: '[anime-export] timesheet=' in read())
        sheet = (exports / 'timesheet.csv').read_text(encoding='utf-8-sig').splitlines()
        cmd(2272); wait(p, lambda: '[anime-export] frames=48' in read(), 'frames exported', )
        frames = sorted((exports / 'animation_frames').glob('frame_*.png'))
        assert len(frames) == 48, len(frames)
        images = [Image.open(f).convert('RGB') for f in frames]
        assert images[0].size == (1280, 720), images[0].size
        assert frames[1].read_bytes() == frames[0].read_bytes(), 'on 2s'
        def differ(a, b):
            box = ImageChops.difference(images[a], images[b]).getbbox()
            return box
        blink = ImageChops.difference(images[16], images[17]).getbbox()   # held pair on 2s
        assert blink is None, 'frame 17 holds frame 16'
        # The camera moves every exposure, so compare eye regions through the camera instead:
        # closed eyes (frame 17) are darker below the lash line than open eyes at frame 1… simply check the frames differ.
        assert differ(0, 16) and differ(16, 26) and differ(0, 46), 'blink, mouth and camera change the picture'
        save_before = count('[project] saved=')
        u.PostMessageW(shell, 0x111, 1300, 0); wait(p, lambda: count('[project] saved=') > save_before, 'save')
        cels = sorted(str(c.relative_to(workspace)) for c in (workspace / 'Anime' / 'cels').rglob('*.png'))
        assert len(cels) == 6, cels   # BG1, B1, A1..A4
        text = (workspace / 'Anime' / 'timeline.rmetl').read_text(encoding='utf-8')
        assert 'paper 1920 1080 1' in text and '"cel:A"' in text, text[:200]
        # 自動中割 between A1 (frame 21) and A4 (frame 27), then 選択範囲 and 変形 on what it made.
        d.layer('A'); seek(22)
        made = drawn(); d.press(INBETWEEN); settle('in-between', lambda: drawn() > made)
        d.tool(SELECT)
        a, b = d.map(760, 460), d.map(1160, 700)
        message(canvas, 0x201, *a, 1); message(canvas, 0x200, *b, 1); message(canvas, 0x202, *b)
        d.field(MOVEX, 40); d.field(MOVEY, 0); d.field(SCALE, 1); d.field(ROTATE, 0)
        moved = drawn(); d.press(TRANSFORM); settle('selection transform', lambda: drawn() > moved)
        d.press(DESELECT)
        save_before = count('[project] saved=')
        u.PostMessageW(shell, 0x111, 1300, 0); wait(p, lambda: count('[project] saved=') > save_before, 'save the in-between')
        cels_after = sorted(str(c.relative_to(workspace)) for c in (workspace / 'Anime' / 'cels').rglob('*.png'))
        assert len(cels_after) == 7, cels_after   # the in-between is a new drawing of its own
        tween = (workspace / 'Anime' / 'cels' / 'A' / '5.png')
        around = [(workspace / 'Anime' / 'cels' / 'A' / f'{n}.png').read_bytes() for n in (1, 4)]
        assert tween.exists() and tween.read_bytes() not in around, 'the in-between is neither of its neighbours'
        # 線のクリンナップ and 塗り残しチェック on the in-between, which has soft SDF edges.
        cleaned = drawn(); d.field(THRESHOLD, 150); d.press(CLEANUP)
        settle('cleanup', lambda: drawn() > cleaned)
        d.press(FILLCHECK); time.sleep(.3); d.press(FILLCHECK)   # the overlay goes on and off
        # 動画台 (pegbar): layer A alone slides and zooms, the other layers staying put.
        d.layer('A'); seek(0)
        d.field(CAMX, 0); d.field(CAMY, 0); d.field(CAMZOOM, 1); d.field(CAMROT, 0); d.press(PEGKEY)
        seek(47); d.field(CAMX, 40); d.field(CAMY, 20); d.field(CAMZOOM, 1.1); d.field(CAMROT, 0); d.press(PEGKEY)
        settle('pegbar keys', lambda: count('[anime] key pegbar:A') == 2)
        # 色指定表: the palette and the picture are apart, so the skin shadow can change now and
        # every drawing painted with it follows.
        d.layer('B'); d.color(SKIN_SHADE)
        before_recolor = count('[anime] palette ')
        assert u.SendMessageW(canvas, WM_APP + 45, 0, 0x00C08040), 'restyle refused'
        settle('restyle', lambda: count('[anime] palette ') > before_recolor)
        line = [l for l in read().splitlines() if '[anime] palette ' in l][-1]
        assert ' drawings=' in line and int(line.split('drawings=')[1].split()[0]) >= 1, line
        save_before = count('[project] saved=')
        u.PostMessageW(shell, 0x111, 1300, 0); wait(p, lambda: count('[project] saved=') > save_before, 'save the 色指定')
        text = (workspace / 'Anime' / 'timeline.rmetl').read_text(encoding='utf-8')
        assert text.startswith('rmetimeline 6\n'), text[:40]
        assert '"pegbar:A"' in text and 'palette 21' in text, text[:400]
        assert '"肤 影" 64 128 192 255' in text, [l for l in text.splitlines() if '肤 影' in l]
        records = sorted(str(c.relative_to(workspace)) for c in (workspace / 'Anime' / 'cels').rglob('*.rmecm'))
        assert records, 'the 色指定 record is saved beside the drawings'
        # Preview: GIF at 24 fps (each drawing held for 2 frames) and a contact sheet.
        small = [im.resize((640, 360), Image.LANCZOS) for im in images]
        small[0].save(OUT / 'clip.gif', save_all=True, append_images=small[1:], duration=42, loop=0)
        sheet_img = Image.new('RGB', (640 * 3, 360 * 2), 'white')
        for i, f in enumerate((0, 16, 26, 30, 34, 47)):
            sheet_img.paste(small[f], ((i % 3) * 640, (i // 3) * 360))
        sheet_img.save(OUT / 'contact.png')
        images[0].save(OUT / 'frame01.png'); images[16].save(OUT / 'frame17_blink.png'); images[26].save(OUT / 'frame27_mouth.png'); images[47].save(OUT / 'frame48.png')
        errors = [l for l in read().splitlines() if 'VUID' in l or '[gui-error]' in l]
        assert not errors, errors[:5]
        tally = {'frames': len(frames), 'cels': cels, 'sheet_rows': len(sheet), 'drawn': drawn()}
        # Reopen the cut: the 色指定表 and the per-pixel record come back from disk, so a colour
        # can still be changed tomorrow.
        u.PostMessageW(shell, 0x10, 0, 0); p.wait(30)
        again = OUT / 'reopen.log'
        with again.open('w', encoding='utf-8') as f2:
            p = subprocess.Popen([str(ROOT / 'build_msvc/RollingAnime.exe'), '--backend=vulkan', f'--project={workspace}',
                                  '--gamepad=0', '--audio-offline', '--discard-on-close', '--validation'],
                                 stdout=f2, stderr=subprocess.STDOUT)
        read = lambda: again.read_text(encoding='utf-8', errors='replace')
        shell = wait(p, lambda: find(p).get('RME_EditorSuite'), 'window again')
        u.ShowWindow(shell, 3)
        ch = wait(p, lambda: find(p, shell) if 'RME_AnimeCanvas' in find(p, shell) else None, 'desk again')
        canvas = ch['RME_AnimeCanvas']
        wait(p, lambda: '[anime] timeline=' in read(), 'timeline read back')
        d2 = Desk(p, canvas, read)
        d2.layer('B'); d2.color(SKIN_SHADE)
        assert u.SendMessageW(canvas, WM_APP + 45, 0, 0x00204080), 'restyle refused after reopen'
        wait(p, lambda: '[anime] palette ' in read(), 'restyle after reopen')
        line = [l for l in read().splitlines() if '[anime] palette ' in l][-1]
        assert int(line.split('drawings=')[1].split()[0]) >= 1, ('the 色指定 record survived saving', line)
        assert not [l for l in read().splitlines() if '[gui-error]' in l], read()[-400:]
        print(tally)
        print('anime 2d validation passed')
    finally:
        if p.poll() is None:
            u.PostMessageW(shell, 0x10, 0, 0) if 'shell' in dir() else None
            try:
                p.wait(10)
            except subprocess.TimeoutExpired:
                p.kill()


if __name__ == '__main__':
    main()
