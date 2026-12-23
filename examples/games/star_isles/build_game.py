"""Build the sample game 星屿拾光 (Star Isles): models, sky, sounds, script and project.

Everything is generated here, nothing is downloaded. Output: a project folder that RME
Studio opens (StarIsles.rmeproj) and rme_export can turn into an EXE.

    python examples/games/star_isles/build_game.py [output folder]
"""
import json, math, shutil, struct, subprocess, sys, wave
from pathlib import Path
import numpy as np
from PIL import Image

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
MONO = ROOT / 'out/toolchains/mono/extracted/Mono'
rng = np.random.default_rng(7)


# ---------- models: flat-shaded triangles grouped by colour, written as .glb ----------
def quad(a, b, c, d): return [(a, b, c), (a, c, d)]


def prism(sides, r0, r1, y0, y1, cx=0, cz=0):
    circle = lambda r, y: [(cx + r * math.cos(i * 2 * math.pi / sides), y, cz - r * math.sin(i * 2 * math.pi / sides)) for i in range(sides)]
    a, b, out = circle(r0, y0), circle(r1, y1), []
    for i in range(sides):
        j = (i + 1) % sides
        if r0 > 0 and r1 > 0: out += quad(a[i], a[j], b[j], b[i])
        elif r1 > 0: out.append((a[i], b[j], b[i]))
        else: out.append((a[i], a[j], b[i]))
        if r0 > 0: out.append(((cx, y0, cz), a[j], a[i]))
        if r1 > 0: out.append(((cx, y1, cz), b[i], b[j]))
    return out


def ball(r, cx=0, cy=0, cz=0, squash=1., rows=6, sides=10):
    p = lambda i, j: (cx + r * math.sin(math.pi * i / rows) * math.cos(2 * math.pi * j / sides), cy + r * squash * math.cos(math.pi * i / rows),
                      cz - r * math.sin(math.pi * i / rows) * math.sin(2 * math.pi * j / sides))
    out = []
    for i in range(rows):
        for j in range(sides):
            if i: out.append((p(i, j), p(i + 1, j), p(i, j + 1)))
            if i < rows - 1: out.append((p(i, j + 1), p(i + 1, j), p(i + 1, j + 1)))
    return out


def ring(R, r, cy, sides=28, tube=8):
    def p(i, j):
        a, b = 2 * math.pi * i / sides, 2 * math.pi * j / tube; reach = R + r * math.cos(b)
        return reach * math.cos(a), cy + reach * math.sin(a), r * math.sin(b)
    return [t for i in range(sides) for j in range(tube) for t in quad(p(i, j), p(i + 1, j), p(i + 1, j + 1), p(i, j + 1))]


def box(cx, cy, cz, hx, hy, hz):
    out = []
    for axis in range(3):
        for sign in (1, -1):
            u, v = (axis + 1) % 3, (axis + 2) % 3
            pts = []
            for a, b in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
                q = [0, 0, 0]; q[axis] = sign; q[u], q[v] = a, b
                pts.append((cx + q[0] * hx, cy + q[1] * hy, cz + q[2] * hz))
            out += quad(*(pts if sign > 0 else pts[::-1]))
    return out


def bounds(parts):
    p = np.array([v for tris, _ in parts for t in tris for v in t]); return p.min(0), p.max(0)


def glb(path, parts):
    blob, views, access, prims, mats = bytearray(), [], [], [], []

    def add(data, kind, component, **extra):
        while len(blob) % 4: blob.append(0)
        views.append(dict(buffer=0, byteOffset=len(blob), byteLength=data.nbytes)); blob.extend(data.tobytes())
        access.append(dict(bufferView=len(views) - 1, componentType=component, count=len(data), type=kind, **extra)); return len(access) - 1
    for tris, colour in parts:
        p = np.array(tris, np.float32).reshape(-1, 3)
        n = np.cross(p[1::3] - p[0::3], p[2::3] - p[0::3]); n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
        attributes = dict(POSITION=add(p, 'VEC3', 5126, min=p.min(0).tolist(), max=p.max(0).tolist()), NORMAL=add(np.repeat(n, 3, 0).astype(np.float32), 'VEC3', 5126),
                          TEXCOORD_0=add(np.zeros((len(p), 2), np.float32), 'VEC2', 5126))
        prims.append(dict(attributes=attributes, indices=add(np.arange(len(p), dtype=np.uint32), 'SCALAR', 5125), material=len(mats)))
        mats.append(dict(pbrMetallicRoughness=dict(baseColorFactor=[*colour, 1], metallicFactor=0, roughnessFactor=.7)))
    while len(blob) % 4: blob.append(0)
    doc = json.dumps(dict(asset=dict(version='2.0'), scene=0, scenes=[dict(nodes=[0])], nodes=[dict(mesh=0)], meshes=[dict(primitives=prims)],
                          materials=mats, buffers=[dict(byteLength=len(blob))], bufferViews=views, accessors=access)).encode()
    doc += b' ' * (-len(doc) % 4)
    path.write_bytes(struct.pack('<4sII', b'glTF', 2, 28 + len(doc) + len(blob)) + struct.pack('<I4s', len(doc), b'JSON') + doc + struct.pack('<I4s', len(blob), b'BIN\0') + blob)


IRON, DARK = (.3, .28, .42), (.16, .15, .22)
MODELS = {
    'crystal': [(prism(6, 0, .3, -.45, -.02), (.05, .5, 1)), (prism(6, .3, 0, -.02, .5), (.2, .95, 1))],
    'drone': [(ball(.4, squash=.72), (.95, .2, .22)), (prism(12, .55, .55, -.06, .05), DARK), (ball(.13, 0, .06, .34), (1, .9, .3)),
              (ball(.13, 0, .06, -.34), (1, .9, .3)), (prism(6, .04, .02, .28, .5), DARK), (ball(.07, 0, .53), (1, .55, .2))],
    'tree': [(prism(7, .16, .11, 0, .9), (.36, .2, .2)), (prism(8, .95, .28, .7, 1.7), (.1, .5, .48)), (prism(8, .72, .16, 1.45, 2.3), (.16, .64, .56)),
             (prism(8, .46, 0, 2.1, 3), (.32, .8, .66))],
    'lantern': [(prism(6, .16, .12, 0, .14), DARK), (prism(6, .05, .05, .14, 1.3), DARK), (prism(6, .17, .2, 1.3, 1.65), (1, .84, .42)), (prism(6, .26, 0, 1.65, 1.9), DARK)],
    'mushroom': [(prism(7, .1, .08, 0, .4), (.92, .86, .8)), (ball(.32, 0, .42, 0, .62), (.72, .38, .95)), (ball(.07, .16, .6, .12), (1, .85, 1)), (ball(.06, -.15, .6, .1), (1, .85, 1))],
    'fence': [(box(-1.2, 1, 0, .12, 1, .16), IRON), (box(1.2, 1, 0, .12, 1, .16), IRON)] +
             [(box(x, .95, 0, .06, .85, .06), (1, .3, .62)) for x in (-.8, -.4, 0, .4, .8)] + [(box(0, y, 0, 1.1, .05, .05), (1, .55, .78)) for y in (.45, 1.5)],
    'gate': [(ring(1.5, .17, 1.75), (.45, .92, 1)), (ring(1.2, .05, 1.75), (1, .95, .7))],
}

# ---------- level: isles are centre x, z and half sizes, with the top at y = 0 ----------
ISLES = [(0, 9, 5, 4), (0, -5, 7, 7), (-12, -5, 3, 3), (12, -5, 3, 3), (0, -19, 4, 4)]
BRIDGES = [(0, 3.5, 1, 1.5), (0, -13.5, 1, 1.5)]
BLOCKS = [(-5.4, -10.2, 1, .7), (-2.9, -10.2, 1, 1.4), (12.6, -5.4, 1.1, .8)]     # x, z, half width, height
CRYSTALS = [(-3.2, 9, 0), (3.2, 7.5, 0), (-4.5, -.4, 0), (4.5, -.4, 0), (0, -5, 0), (4.8, -9.6, 0), (-2.9, -10.2, 1.4), (-13.8, -3.4, 0), (-10.4, -6.8, 0), (12.6, -5.4, .8)]


def scene():
    lines = ['# Star Isles, generated by build_game.py', 'floor 0', 'spawn 0 11']
    for x, z, hx, hz in ISLES:
        lines.append(f'box {x} -.25 {z} {hx} .25 {hz} .2 .52 .44')
        for k, shrink in enumerate((.86, .62, .34)):                               # rock tapering away below
            lines.append(f'box {x} {-.95 - k * 1.1:.2f} {z} {hx * shrink:.2f} {.5 + k * .06:.2f} {hz * shrink:.2f} {.3 - k * .05:.2f} {.25 - k * .04:.2f} {.4 - k * .05:.2f}')
    for x, z, hx, hz in BRIDGES: lines.append(f'box {x} -.12 {z} {hx} .12 {hz} .62 .42 .3')
    for x, z, half, height in BLOCKS: lines.append(f'box {x} {height / 2} {z} {half} {height / 2} {half} .46 .4 .6 solid')
    return '\n'.join(lines) + '\n'


def objects():
    out = []
    def put(number, model, x, y, z, yaw=0, scale=1): out.append((number, model, x, y, z, yaw, scale))
    for i, (x, z, h) in enumerate(CRYSTALS): put(101 + i, 'crystal', x, h + .55, z)
    for i, (x, z) in enumerate(((0, -2.6), (3, -7.2), (-10.8, -5), (0, -17.2))): put(201 + i, 'drone', x, .65, z)
    put(301, 'fence', 0, 0, -12.6); put(302, 'gate', 0, .05, -21)
    for i, (x, z, s) in enumerate(((-4.2, 6, 1), (4.3, 11.8, 1.15), (-4.3, 12.1, .8), (6.1, -11, 1.2), (-6.2, .9, 1), (6.2, 1, .85),
                                   (-14.2, -7.2, .9), (14.2, -2.8, .95), (-3.2, -22, 1), (3.2, -22, 1.1))):
        put(401 + i, 'tree', x, 0, z, (i * 67) % 360, s)
    for i, (x, z) in enumerate(((-1.5, 5.4), (1.5, 5.4), (-1.6, -11.6), (1.6, -11.6))): put(501 + i, 'lantern', x, 0, z)
    for i, (x, z, s) in enumerate(((2, 12.3, 1), (2.5, 12.0, .7), (-6.3, -1.4, 1.1), (6.4, -8.2, .9), (10, -7.2, 1), (-14.4, -5.6, .8), (3.3, -16.2, .9))):
        put(601 + i, 'mushroom', x, 0, z, i * 40, s)
    return out


# ---------- sky ----------
def sky(path, w=2560, h=1440):
    y, x = np.mgrid[0:h, 0:w].astype(np.float32); u, v = x / w, y / h
    stops = [0, .45, .75, 1]; colours = np.array([[10, 12, 38], [36, 34, 92], [104, 66, 138], [196, 112, 146]], float)
    img = np.stack([np.interp(v, stops, colours[:, k]) for k in range(3)], -1)
    for base, amp, freq, phase, colour, wide in ((.3, .06, 7, .4, (40, 190, 160), .055), (.37, .05, 5, 2.2, (70, 110, 230), .075)):    # aurora
        line = base + amp * np.sin(u * freq + phase) + .02 * np.sin(u * 23 + phase)
        glow = np.exp(-np.clip(line - v, 0, None) / wide) * np.clip((line - v) * 60, 0, 1) * (.55 + .45 * np.sin(u * 60 + 6 * np.sin(u * 9)) ** 2)
        img += glow[..., None] * np.array(colour) * .55
    d = np.hypot(x - w * .76, y - h * .2) / h                                              # moon
    img += (np.exp(-np.clip(d - .055, 0, None) * 16) * 70)[..., None] * np.array([1, .95, .8])
    disc = np.clip((.055 - d) * h, 0, 1)[..., None]; img = img * (1 - disc) + np.array([255, 246, 220]) * disc
    for _ in range(900):
        sx, sy, b = int(rng.integers(2, w - 2)), int(rng.random() ** 1.4 * h * .8) + 2, rng.random() ** 3 * 200 + 40
        if d[sy, sx] < .07: continue
        img[sy, sx] += b; img[sy - 1:sy + 2, sx] += b * .3; img[sy, sx - 1:sx + 2] += b * .3
    Image.fromarray(np.clip(img, 0, 255).astype(np.uint8)).save(path)


# ---------- sound ----------
RATE = 32000


def tone(freq, seconds, bell=False, attack=.005, decay=4., slide=0.):
    t = np.arange(int(seconds * RATE)) / RATE; phase = 2 * np.pi * (freq * t + slide * t * t / 2)
    s = np.sin(phase) + (.35 * np.sin(2 * phase) + .15 * np.sin(3 * phase) if bell else 0)
    return s * np.minimum(t / attack, 1) * np.exp(-decay * t) * np.minimum((seconds - t) / .02, 1)


def mix(items, seconds, loop=False):
    out = np.zeros(int(seconds * RATE))
    for at, s, gain in items:
        i = int(at * RATE)
        if loop: np.add.at(out, (i + np.arange(len(s))) % len(out), s * gain)
        else: s = s[:len(out) - i]; out[i:i + len(s)] += s * gain
    return out


def save(path, s, peak):
    s = np.int16(s / max(np.abs(s).max(), 1e-9) * peak * 32767)
    with wave.open(str(path), 'wb') as f: f.setnchannels(1); f.setsampwidth(2); f.setframerate(RATE); f.writeframes(s.tobytes())


def note(n): return 440 * 2 ** ((n - 69) / 12)


def sounds(folder):
    chime = lambda notes, gap, length, decay: [(i * gap, tone(note(n), length, True, decay=decay), .8) for i, n in enumerate(notes)]
    noise = lambda s, d: rng.normal(size=int(s * RATE)) * np.exp(-np.arange(int(s * RATE)) / RATE * d)
    save(folder / 'pickup.wav', mix([(0, tone(note(83), .25), .7), (.07, tone(note(88), .45, decay=6), 1)], .6), .6)
    save(folder / 'gate.wav', mix(chime((67, 71, 74, 79, 83), .11, .9, 3.5), 1.6), .65)
    save(folder / 'win.wav', mix(chime((72, 76, 79, 84, 79, 84, 88), .16, 1.1, 2.5), 2.4), .7)
    save(folder / 'lose.wav', mix(chime((67, 63, 60, 55), .24, .8, 3), 1.9), .6)
    save(folder / 'hit.wav', mix([(0, tone(180, .35, True, slide=-330, decay=7), 1), (0, noise(.2, 22), .35)], .4), .7)
    save(folder / 'jump.wav', mix([(0, tone(280, .2, slide=1500, decay=9), 1)], .2), .35)
    save(folder / 'step.wav', mix([(0, np.convolve(noise(.07, 60), np.ones(14) / 14, 'same'), 1)], .08), .25)
    save(folder / 'click.wav', mix([(0, tone(660, .09, decay=30), 1)], .1), .4)
    beat, items = .42, []                                                           # 16 bars of 4 beats, looping
    for bar in range(16):
        root, chord = [(57, (0, 3, 7, 10)), (53, (0, 4, 7, 11)), (48, (0, 4, 7, 11)), (55, (0, 4, 7, 9))][bar % 4]
        at = bar * 4 * beat
        items += [(at, tone(note(root + n), 4 * beat + .5, attack=.5, decay=.5), .16) for n in chord]
        items.append((at, tone(note(root - 12), 3 * beat, decay=1.4, attack=.02), .42))
        items += [(at + k * beat / 2, tone(note(root + 12 + chord[(k * 3 + bar) % 4] + (12 if k % 4 == 3 else 0)), .8, True, decay=5), .13) for k in range(8)]
        lead = () if bar < 4 else ((0, 24), (3, 24 + chord[1]), (5, 24 + chord[2])) if bar % 2 else ((1, 24 + chord[2]), (4, 24 + chord[1]))
        items += [(at + k * beat / 2, tone(note(root + n), 1.4, attack=.03, decay=2.2), .2) for k, n in lead]
    save(folder / 'night.wav', mix(items, 64 * beat, True), .5)


# ---------- project ----------
def q(s): return '"' + str(s).replace('\\', '\\\\').replace('"', '\\"') + '"'


MENU = '''RME_UI 1
[title]
enabled 1
title "星屿拾光"
subtitle "RollingMesh Engine 试做小游戏"
background ""
dim 0.3
align left
button "开始游戏" start
button "退出游戏" quit
[pause]
enabled 1
title "暂停"
subtitle ""
background ""
dim 0.55
align center
button "继续" resume
button "返回主画面" title
button "退出游戏" quit
'''
LIGHTS = [  # directional, position, towards the light, colour, intensity, range
    (1, (0, 3, 0), (.45, .8, .4), (.72, .8, 1), 1.7, 15),
    (0, (0, 2.2, 5.4), (0, 1, 0), (1, .72, .36), 9, 8),
    (0, (0, 2.2, -11.4), (0, 1, 0), (1, .5, .6), 9, 8),
    (0, (0, 2.0, -19.4), (0, 1, 0), (.35, .85, 1), 16, 10),
    (0, (-12, 2.6, -5), (0, 1, 0), (.6, .5, 1), 9, 9),
    (0, (12, 2.8, -5), (0, 1, 0), (.4, .95, .8), 9, 9)]


def project():
    rows = ['RME_PROJECT 7', '"." "Scenes/StarIsles.rmscene" "" "" 1', f'0 .95 11 0 {math.radians(27):.4f} 9.5 1.0471975803375244', '0 1 0 1 0 0 0',
            '8192 12345 0 -9.81 .35 .45 .18 1 900 2 .05 2.5 1 1', '0 25 35 .1 .5 268435456 134217728 8388608 1 2']
    things = objects(); rows.append(str(len(things)))
    for number, model, x, y, z, yaw, scale in things:
        lo, hi = bounds(MODELS[model]); size = hi - lo; scale *= size.max() / 2     # Studio imports models 2 m large,
        half = size / size.max(); lo, hi = (-half[0], 0, -half[2]), (half[0], 2 * half[1], half[2])     # centred, standing on y
        rows += [str(number), f'"model" {q(model)} "Models/{model}.glb" ""', f'{x} {y} {z} {yaw} {scale}',
                 ' '.join(f'{v:.5f}' for v in (*lo, *hi)), '0', '900 -9.81 .45 1', '0']
    rows += ['0', '3 0', '0 4 1 0 1 1 4 .25 0 .08 .1 .18 .5 .45 .55 1 .94 .82', f'.34 {len(LIGHTS)}']
    rows += [' '.join(map(str, (1, directional, *p, *d, *c, intensity, reach))) for directional, p, d, c, intensity, reach in LIGHTS]
    rows += ['0 0 1 1.45 .4 .2 .3 0 .1 .15 .05 .02 32', '"Models/robot.glb" "Scripts/StarIsles.dll" 0 1 2', f'"" 0 {q(MENU)}', 'stack 0 .04 256 .45 50 0',
             'audio "Audio/night.wav" .45 1 "" .4 "Audio/jump.wav" "Audio/step.wav" "Audio/click.wav" .6',
             'background .14 .13 .3 "Textures/sky.png"', 'floor 0 .5 .53 .58 ""']
    return '\n'.join(rows) + '\n'


def build(out):
    for name in ('Assets', 'Scenes', 'Models', 'Scripts', 'Audio', 'Textures'): (out / name).mkdir(parents=True, exist_ok=True)
    for name, parts in MODELS.items(): glb(out / f'Models/{name}.glb', parts)
    subprocess.run([sys.executable, str(ROOT / 'tools/build_sample_character.py'), '--output', str(out / 'Models/robot.glb')], check=True, stdout=subprocess.DEVNULL)
    sky(out / 'Textures/sky.png'); sounds(out / 'Audio')
    (out / 'Scenes/StarIsles.rmscene').write_text(scene(), encoding='utf-8')
    subprocess.run([str(MONO / 'bin/mono.exe'), str(MONO / 'lib/mono/4.5/mcs.exe'), '-nologo', '-target:library', '-codepage:utf8',
                    f'-r:{ROOT / "build_msvc/scripts/Rme.ScriptAPI.dll"}', f'-out:{out / "Scripts/StarIsles.dll"}', str(HERE / 'StarIsles.cs')], check=True)
    shutil.copy2(ROOT / 'build_msvc/scripts/Rme.ScriptAPI.dll', out / 'Scripts')       # Mono looks for it beside the game
    # Sounds the script plays by name: registered, so exporting the game takes them along.
    for i, name in enumerate(('pickup', 'gate', 'win', 'lose', 'hit'), 1):
        (out / f'Assets/asset_{i}.rmeasset').write_text(f'RME_ASSET 1\n"audio" "{name}.wav" {q((out / f"Audio/{name}.wav").as_posix())}\n', encoding='utf-8')
    path = out / 'StarIsles.rmeproj'; path.write_text(project(), encoding='utf-8'); return path


if __name__ == '__main__':
    print(build(Path(sys.argv[1] if len(sys.argv) > 1 else ROOT / 'out/games/StarIsles').resolve()))
