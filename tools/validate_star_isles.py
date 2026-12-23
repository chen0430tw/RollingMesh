"""The sample game 星屿拾光 (examples/games/star_isles), played from title screen to win.

Builds the game, then runs two games side by side, one per backend: Enter starts from the
title, and --play-path runs the character over the real level (physics, jumps, drones)
until the script reports the win, and Space starts another round. A third game runs off the
edge three times and must lose, and a fourth is the exported EXE, copied to another folder
and played to the win from there. A fifth taps jump 12 times while sprinting (each tap lasts one
frame; all must jump), returns to the title from the pause menu and starts a new game. Pictures are taken along the way. No validation errors.
"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import ctypes, re, shutil, subprocess, sys, tempfile, time
from validate_suite import fresh_settings, u, wait, find, ROOT
from validate_language import screenshot
sys.path.insert(0, str(ROOT / 'examples/games/star_isles'))
from build_game import build

OUT = ROOT / 'out/profiling/star_isles'; OUT.mkdir(parents=True, exist_ok=True)
WIN = ('-3,9;3,8;0,6;0,1;-4,0;4,0;0,-5;6.4,-5,j;10.6,-6.6;10,-5.4;10.9,-5.4,j;12.6,-5.4;10.4,-3;9.5,-4,j;5,-4;4.6,-9;-5.4,-8.6,j;-5.4,-10.5;-6.1,-9.6;-6.1,-10.8;-5.2,-10.2,j;-2.9,-10.2;'
       '-3,-5.5;-6.4,-6.5,j;-10,-6.8;-10.4,-2.6;-13.2,-2.6;-10.4,-2.6;-9.5,-4,j;-5,-4;0,-9.5;0,-14;0,-20')
LOSE = '0,15'


def play(command, backend, name, route, pictures, done):
    log = OUT / f'{name}.log'
    with log.open('w', encoding='utf-8') as f:
        p = subprocess.Popen([*map(str, command), f'--backend={backend}', f'--play-path={route}',
                              '--gamepad=0', '--audio-offline', '--discard-on-close', '--validation'], cwd=tempfile.gettempdir(), stdout=f, stderr=subprocess.STDOUT)
    def read():
        text = log.read_text(encoding='utf-8', errors='replace')
        assert 'disabled:' not in text, text[text.index('[game-script] disabled:'):][:600]
        return text
    began = time.time()
    try:
        view = wait(p, lambda: find(p).get('RME_Common_RHI'), 'window')
        wait(p, lambda: '[menu] title' in read(), 'title'); time.sleep(1.5)
        named(view); screenshot(view, OUT / f'{name}_title.png')
        assert 'start crystals' not in read(), 'the game waits behind the title screen'
        u.PostMessageW(view, 0x100, 0x0D, 0); wait(p, lambda: 'start crystals=10' in read(), 'game starts')
        waiting, until = dict(pictures), time.time() + 75
        seen, since = 0, time.time()
        while time.time() < until and time.time() - since < 8 and p.poll() is None and (waiting or done not in read()):
            text = read(); steps = text.count('[play-path]') + text.count('[game-script]')
            if steps != seen: seen, since = steps, time.time()                      # stuck for 8 s: give up
            for mark in [m for m in waiting if m in text]:
                time.sleep(.25); screenshot(view, OUT / f'{name}_{waiting.pop(mark)}.png')
            time.sleep(.05)
        text = read()
        assert done in text and not waiting, (name, 'missing', done, waiting, [l for l in text.splitlines() if 'game-script' in l or 'play-path' in l][-12:])
        u.PostMessageW(view, 0x10, 0, 0); assert p.wait(20) == 0
        text = read(); print(name, 'fps with start-up and shutdown', round(int(re.search(r'\[RHI\] frames=(\d+)', text)[1]) / (time.time() - began)))
        assert 'validationErrors=0' in text and 'disabled:' not in text and 'could not be played' not in text, text[-1500:]
        return text
    finally:
        if p.poll() is None: p.kill()


def named(view):
    text = ctypes.create_unicode_buffer(100); u.GetWindowTextW(view, text, 100)
    assert text.value == '星屿拾光' and not u.GetMenu(view), ('game window: its own name, no editor menu', text.value)


def again(command, backend):
    log = OUT / 'again.log'; taps = 12
    with log.open('w', encoding='utf-8') as f:
        p = subprocess.Popen([*map(str, command), f'--backend={backend}', '--play-path=' + ';'.join(['-3.5,9;3.5,8'] * 12),
                              '--play-press=' + ','.join(f'{1 + i * 1.07:.2f}' for i in range(taps)) + ',p14.5', '--gamepad=0', '--audio-offline', '--discard-on-close', '--validation'],
                             cwd=tempfile.gettempdir(), stdout=f, stderr=subprocess.STDOUT)
    read = lambda: log.read_text(encoding='utf-8', errors='replace')
    key = lambda k: u.PostMessageW(view, 0x100, k, 0)
    try:
        view = wait(p, lambda: find(p).get('RME_Common_RHI'), 'window'); wait(p, lambda: '[menu] title' in read(), 'title'); named(view)
        key(0x0D); wait(p, lambda: '[menu] pause=1' in read(), 'pause menu'); text = read()
        assert text.count('effect=jump') == taps and 'crystal 2' in text, ('every tap jumps while sprinting', text.count('effect=jump'))
        time.sleep(.3); screenshot(view, OUT / 'again_pause.png')
        key(0x28); time.sleep(.1); key(0x0D); wait(p, lambda: '[studio-play] reset' in read(), 'back at the title')
        time.sleep(.5); screenshot(view, OUT / 'again_title.png'); before = len(read())
        assert 'start crystals' not in read()[read().index('[studio-play] reset'):], 'the new game waits behind the title'
        key(0x0D); wait(p, lambda: 'crystal 2' in read()[before:], 'new game')
        time.sleep(.3); screenshot(view, OUT / 'again_new.png'); fresh = read()[before:]
        assert 'start crystals=10' in fresh and 'crystal 1' in fresh and 'crystal 3' not in fresh, fresh[-600:]
        u.PostMessageW(view, 0x10, 0, 0); assert p.wait(20) == 0
        assert 'validationErrors=0' in read() and 'disabled:' not in read(), read()[-1500:]
    finally:
        if p.poll() is None: p.kill()


def main():
    fresh_settings()
    project = build(ROOT / 'out/games/StarIsles')
    folder = Path(tempfile.mkdtemp(prefix='rme_star_'))
    subprocess.run([str(ROOT / 'build_msvc/rme_export.exe'), f'--project={project}', '--target=windows', '--name=StarIsles', f'--output={folder / "export"}'], check=True, capture_output=True)
    moved = shutil.move(folder / 'export', folder / '搬家后')
    game = [ROOT / 'build_msvc/rhi_viewer.exe', project, '--runtime', '--play']
    shots = {'start crystals': 'start', 'reached=7/': 'isle', 'crystal 7': 'block', 'gate open': 'gate', 'won': 'won'}
    with ThreadPoolExecutor(5) as pool:
        runs = [pool.submit(play, game, backend, backend, WIN, shots, '[game-script] restart') for backend in ('vulkan', 'd3d12')]
        runs.append(pool.submit(play, game, 'd3d12', 'lose', LOSE, {'hurt lives=2': 'hurt', 'lost': 'lost'}, '[game-script] restart'))
        runs.append(pool.submit(play, [Path(moved) / 'StarIsles.exe'], 'd3d12', 'exported', WIN, shots, '[game-script] restart'))
        second = pool.submit(again, game, 'd3d12')
        vulkan, d3d12, lose, exported = [r.result() for r in runs]; second.result()
    for text in (vulkan, d3d12, exported):
        assert 'crystal 10' in text and 'won crystals=10' in text and text.count('[game-audio] voice=') >= 12, text[-1500:]
        print([l for l in text.splitlines() if 'won' in l or 'hurt' in l])
    assert 'lost crystals=0 lives=0' in lose, lose[-1500:]
    print('star isles validation passed')


if __name__ == '__main__':
    main()
