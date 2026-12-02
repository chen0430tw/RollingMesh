"""Music, ambience and sound effects in the real Studio (Vulkan, offline mixer), plus MMD
controller models.

Generated WAVs are set as BGM, ambience and jump / footstep / menu effects from the World
panel. Checks: preview and stop, the settings saved (relative paths, version 6), Play
starts BGM and ambience, scripted walking plays footsteps and a scripted jump
(--play-jump; real keys are never synthesized) plays the jump effect, stopping Play
stops the music. An invisible MMD controller (vulkan/assets/MMD/
Ray/ray_controller.pmx when present, else a generated one) joins the effect controls
instead of replacing the character. No validation errors.
"""
from pathlib import Path
import json, math, struct, subprocess, tempfile, time, wave
from validate_suite import fresh_settings, u, item, write, click, wait, find, pages, ROOT
OUT = ROOT / 'out/profiling/sound'; OUT.mkdir(parents=True, exist_ok=True)

def tone(path, hz, seconds):
    with wave.open(str(path), 'wb') as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(48000)
        w.writeframes(b''.join(struct.pack('<h', int(9000 * math.sin(i * 2 * math.pi * hz / 48000))) for i in range(int(48000 * seconds))))

def controller(path):
    """A minimal PMX 2.0 with one material whose alpha is 0 and one morph, like ray_controller."""
    def text(s): b = s.encode('utf-16-le'); return struct.pack('<i', len(b)) + b
    out = b'PMX ' + struct.pack('<f', 2.0) + bytes([8, 0, 0, 4, 1, 1, 1, 1, 1])
    out += text('controller') + text('controller') + text('') + text('')
    out += struct.pack('<i', 3)
    for p in ((0, 0, 0), (1, 0, 0), (0, 1, 0)):
        out += struct.pack('<3f3f2f', *p, 0, 0, 1, 0, 0) + bytes([0]) + bytes([0]) + struct.pack('<f', 1)
    out += struct.pack('<i', 3) + struct.pack('<3i', 0, 1, 2)
    out += struct.pack('<i', 0)                                                          # textures
    out += struct.pack('<i', 1) + text('hidden') + text('hidden') + struct.pack('<4f3ff3f', 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0)
    out += bytes([0]) + struct.pack('<4ff', 0, 0, 0, 1, 0) + bytes([255, 255, 0, 1, 0]) + text('') + struct.pack('<i', 3)
    out += struct.pack('<i', 1) + text('center') + text('center') + struct.pack('<3f', 0, 0, 0) + bytes([255]) + struct.pack('<i', 0) + struct.pack('<H', 0x1E)
    out += struct.pack('<3f', 0, 1, 0)
    out += struct.pack('<i', 1) + text('Exposure') + text('Exposure') + bytes([4, 1]) + struct.pack('<i', 1) + bytes([0]) + struct.pack('<4f', 0, 0, 0, 0)
    out += struct.pack('<i', 0) + struct.pack('<i', 0) + struct.pack('<i', 0)             # frames, bodies, joints
    path.write_bytes(out)

def main():
    fresh_settings()
    workspace = Path(tempfile.mkdtemp(prefix='rme_sound_')) / '声音'; workspace.mkdir()
    sounds = workspace / 'sounds'; sounds.mkdir()
    for name, hz, seconds in (('bgm', 330, 1.0), ('ambient', 120, 1.0), ('jump', 880, .15), ('step', 200, .08), ('click', 1200, .05)):
        tone(sounds / f'{name}.wav', hz, seconds)
    pmx = ROOT / 'vulkan/assets/MMD/Ray/ray_controller.pmx'
    if not pmx.exists():
        pmx = workspace / 'controller.pmx'; controller(pmx)
    log = OUT / 'vulkan.log'
    with log.open('w', encoding='utf-8') as f:
        p = subprocess.Popen([str(ROOT / 'build_msvc/rme_studio.exe'), '--backend=vulkan', f'--project={workspace}', '--gamepad=0', '--audio-offline',
                              '--discard-on-close', '--validation', '--play-input=1,0', '--play-jump=1.5'], stdout=f, stderr=subprocess.STDOUT)
    read = lambda: log.read_text(encoding='utf-8', errors='replace')
    try:
        shell = wait(p, lambda: find(p).get('RME_EditorSuite'), 'studio')
        ch = wait(p, lambda: find(p, shell) if {'RME_Gui', 'RME_Common_RHI'} <= find(p, shell).keys() else None, 'children')
        gui, view = ch['RME_Gui'], ch['RME_Common_RHI']
        panels = wait(p, lambda: pages(gui) if len(pages(gui)) == 13 else None, 'panels')
        world = panels['world']
        wait(p, lambda: '[project] opened=' in read(), 'project')
        # MMD controller: no visible material, joins the effect controls.
        click(gui, 104); write(panels['assets'], 601, pmx); click(panels['assets'], 603)
        wait(p, lambda: '[editor-mmd] controller=' in read() or '[gui-error]' in read(), 'controller model')
        assert '[editor-mmd] controller=' in read() and '[gui-error]' not in read(), read()[-1500:]
        # Music and effects.
        click(gui, 101)
        for field, value in ((1850, sounds / 'bgm.wav'), (1852, '0.7'), (1854, sounds / 'ambient.wav'), (1856, '0.4'),
                             (1857, sounds / 'jump.wav'), (1859, sounds / 'step.wav'), (1861, sounds / 'click.wav'), (1863, '0.9')):
            write(world, field, value)
        click(world, 1864); wait(p, lambda: '[audio-settings] bgm=' in read(), 'apply music and effects')
        click(world, 1865); wait(p, lambda: '[audio-preview] channel=0' in read(), 'preview BGM')
        click(world, 1866); wait(p, lambda: '[audio-preview] channel=1' in read(), 'preview ambience')
        click(world, 1867); wait(p, lambda: '[audio-preview] stopped' in read(), 'stop preview')
        before = read().count('[project] saved='); u.PostMessageW(shell, 0x111, 1300, 0); wait(p, lambda: read().count('[project] saved=') > before, 'save')
        text = (workspace / 'Studio.rmeproj').read_text(encoding='utf-8')
        line = next(l for l in text.splitlines() if l.startswith('audio '))
        import shlex
        fields = shlex.split(line)
        assert text.startswith('RME_PROJECT 6') and fields[1] == 'sounds/bgm.wav' and fields[3] == '1' and fields[4] == 'sounds/ambient.wav', line
        assert fields[6:9] == ['sounds/jump.wav', 'sounds/step.wav', 'sounds/click.wav'], line
        assert [round(float(fields[i]), 3) for i in (2, 5, 9)] == [.7, .4, .9], line
        # Play: music and ambience start, walking plays footsteps, Space jumps.
        click(world, 1806)
        wait(p, lambda: '[bgm] play=' in read() and '[ambient] play=' in read(), 'music starts with Play')
        wait(p, lambda: read().count('[sound] effect=footstep') >= 2, 'footsteps while walking')
        wait(p, lambda: '[sound] effect=jump' in read(), 'jump effect (scripted with --play-jump)')
        click(world, 1806); wait(p, lambda: '[bgm] stop' in read(), 'music stops with Play')
        u.PostMessageW(shell, 0x10, 0, 0); assert p.wait(30) == 0
        assert 'validationErrors=0' in read(), read()[-1500:]
        result = dict(controller=pmx.name, footsteps=read().count('[sound] effect=footstep'), jump=True, music=True)
        (OUT / 'report.json').write_text(json.dumps(result, indent=2, ensure_ascii=False), encoding='utf-8')
        print('music, ambience and sound effects: PASS', json.dumps(result, ensure_ascii=False))
    finally:
        if p.poll() is None: p.terminate()

if __name__ == '__main__':
    main()
