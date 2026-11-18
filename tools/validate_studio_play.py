"""Exercise real Studio Play/Stop, managed mutations and authoring restoration."""
import json
import subprocess
import tempfile
import wave
import math
import struct
import time
from pathlib import Path

from validate_suite import ROOT, u, find, pages, item, text, write, click, wait, screenshot


def validate():
    output = ROOT / 'out/profiling/studio_play'
    output.mkdir(parents=True, exist_ok=True)
    workspace = Path(tempfile.mkdtemp(prefix='rme_studio_play_')) / '中文项目'
    workspace.mkdir()
    sound = workspace / 'tone.wav'
    with wave.open(str(sound), 'wb') as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(48000)
        wav.writeframes(b''.join(struct.pack('<h', int(math.sin(i * 2 * math.pi * 440 / 48000) * 6000))
                                 for i in range(12000)))
    source = workspace / 'GameScript.cs'
    source.write_text('''using System;
namespace Rme { public static class GameScript {
 static bool done;
 public static void Update(float time,float dt) {
  if(done)return;
  if(SceneNative.ObjectCount()!=2)throw new Exception("expected two authored objects");
  ulong first=SceneNative.ObjectAt(0),second=SceneNative.ObjectAt(1);float x,y,z;
  if(SceneNative.TryGetPosition(first,out x,out y,out z)==0 ||
     SceneNative.TrySetPosition(first,x+4,y,z)==0 || SceneNative.TryDestroy(second)==0)
    throw new Exception("failed to stage gameplay edits");
  string sound=System.IO.Path.Combine(System.IO.Path.GetDirectoryName(typeof(GameScript).Assembly.Location),"tone.wav");
  if(SceneNative.RequestSound(sound,0,1,0,.5f)==0)throw new Exception("failed to request spatial audio");
  done=true;Native.Log("studio-play mutated two authored objects");
 }
} }
''', encoding='utf-8')
    mono = ROOT / 'out/toolchains/mono/extracted/Mono'
    assembly = workspace / 'GameScript.dll'
    subprocess.run([str(mono / 'bin/mono.exe'), str(mono / 'lib/mono/4.5/mcs.exe'),
                    '-nologo', '-target:library', '-out:' + str(assembly),
                    '-r:' + str(ROOT / 'build_msvc/scripts/Rme.ScriptAPI.dll'), str(source)], check=True)
    # The managed dependency travels with the fixture, as it does with an authored project.
    import shutil
    shutil.copy2(ROOT / 'build_msvc/scripts/Rme.ScriptAPI.dll', workspace / 'Rme.ScriptAPI.dll')
    model = workspace / '道具.obj'
    model.write_text('v -1 0 -1\nv 1 0 -1\nv 0 2 0\nf 1 3 2\n', encoding='utf-8')
    scene = workspace / '背景.rmscene'
    ref = json.dumps(str(model).replace('\\', '/'), ensure_ascii=False)
    scene.write_text('floor 0\nspawn 0 -3\nbox 0 -.25 0 15 .25 15 .2 .3 .4\n'
                     'model ' + ref + ' -2 0 2 1 .3 .2\nmodel ' + ref + ' 2 0 2 .2 .5 1\n', encoding='utf-8')
    report = {'complete': False, 'checks': [], 'workspace': str(workspace)}

    def check(value, name):
        report['checks'].append({'name': name, 'passed': bool(value)})
        if not value:
            raise RuntimeError(name)
        print('PASS', name, flush=True)

    try:
        for backend in ('d3d12', 'vulkan'):
            log = output / (backend + '.log')
            project = workspace / (backend + '.rmeproj')
            with log.open('w', encoding='utf-8') as stream:
                process = subprocess.Popen([str(ROOT / 'build_msvc/rhi_viewer.exe'), '--gui',
                    '--backend=' + backend, '--validation', '--gamepad=0', '--audio-offline',
                    '--project=' + str(workspace), '--scene=' + str(scene)], cwd=ROOT,
                    stdout=stream, stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW)
            read = lambda: log.read_text(encoding='utf-8', errors='replace')
            shell = None
            try:
                shell = wait(process, lambda: find(process).get('RME_EditorSuite'), 'Studio window')
                children = wait(process, lambda: find(process, shell) if
                    {'RME_Gui', 'RME_Common_RHI'} <= find(process, shell).keys() else None, 'Studio children')
                gui, view = children['RME_Gui'], children['RME_Common_RHI']
                panels = wait(process, lambda: pages(gui) if len(pages(gui)) == 13 else None, 'Studio pages')
                world, placement = panels['world'], panels['placement']
                assets = panels['assets']
                click(gui, 104)
                write(assets, 601, sound)
                click(assets, 603)
                wait(process, lambda: '[editor-audio] preview=' in read(), 'Studio audio asset preview')
                wait(process, lambda: any('"audio"' in p.read_text(encoding='utf-8')
                     for p in (workspace / 'Assets').glob('*.rmeasset')), 'registered audio asset')
                check(True, backend + ' imports and previews an audio asset through the native Assets page')
                click(gui, 101)
                write(world, 1800, ROOT / 'build_msvc/sample_content/assets/robot.glb')
                write(world, 1801, assembly)
                click(world, 1805)
                wait(process, lambda: '[studio-play] configured' in read(), 'applied gameplay configuration')
                check(u.SendMessageW(item(placement, 1200), 0x18B, 0, 0) == 2,
                      backend + ' keeps gameplay scripts inactive in edit mode')
                # A paused authoring clock makes byte-for-byte restoration observable.
                write(world, 201, 0)
                click(world, 202)
                wait(process, lambda: '[gui-action] scale=0' in read(), 'paused edit clock')
                write(gui, 1304, project)
                click(gui, 1300)
                wait(process, project.exists, 'saved authored project')
                wait(process, lambda: read().count('[project] saved=') >= 1, 'save completed')
                authored = project.read_bytes()
                check(authored.startswith(b'RME_PROJECT 4\n'), backend + ' persists playable project settings')
                for session in range(2):
                    click(world, 1806)
                    wait(process, lambda: read().count('[studio-play] started') > session, 'entered play mode')
                    wait(process, lambda: read().count('studio-play mutated two authored objects') > session,
                         'managed gameplay ran in a fresh session')
                    wait(process, lambda: read().count('[game-audio] voice=') > session, 'managed spatial sound reached the mixer')
                    check(True, backend + ' submits successful Gameplay sound requests to the spatial mixer')
                    wait(process, lambda: u.SendMessageW(item(placement, 1200), 0x18B, 0, 0) == 1,
                         'gameplay actually removed an authored object')
                    check(not u.IsWindowEnabled(item(world, 1800)), backend + ' locks character configuration during play')
                    # Project saving must never serialize the transient play world.
                    click(gui, 1300)
                    wait(process, lambda: '请先停止游玩' in text(item(gui, 500)), 'reject saving the play world')
                    check(project.read_bytes() == authored, backend + ' preserves authored file during play')
                    # F4 is routed through Studio even when the viewport owns the key event.
                    u.PostMessageW(view, 0x100, 0x73, 0)
                    wait(process, lambda: read().count('[studio-play] stopped restored_objects=2') > session,
                         'F4 stopped play and restored removed objects')
                    wait(process, lambda: u.SendMessageW(item(placement, 1200), 0x18B, 0, 0) == 2,
                         'restored objects are editable again')
                    click(gui, 1300)
                    wait(process, lambda: read().count('[project] saved=') >= session + 2, 'saved restored project')
                    check(project.read_bytes() == authored,
                          backend + ' restores transforms, object IDs, selection, camera and paused clock exactly')
                screenshot(shell, output / (backend + '.png'))
                # Closing a dirty editor during play may offer Save. That branch must
                # save the authored snapshot as well, rather than the transient world.
                write(world, 201, 0)
                click(world, 202)
                click(world, 1806)
                wait(process, lambda: read().count('studio-play mutated two authored objects') == 3,
                     'third managed play session before close')
                wait(process, lambda: u.SendMessageW(item(placement, 1200), 0x18B, 0, 0) == 1,
                     'temporary object deletion before close')
                u.PostMessageW(shell, 0x10, 0, 0)
                dialog = wait(process, lambda: find(process).get('#32770'), 'dirty project close prompt')
                check(text(dialog) == 'RME 项目', backend + ' prompts for the authored unsaved project on close')
                u.PostMessageW(dialog, 0x111, 6, 0)  # IDYES: save the authoring snapshot.
                process.wait(30)
                check(project.read_bytes() == authored,
                      backend + ' Save on close during play preserves the authored world exactly')
                check(process.returncode == 0 and 'validationErrors=0' in read(),
                      backend + ' repeated Play/Stop exits without GPU validation errors')
            finally:
                if process.poll() is None and shell:
                    u.PostMessageW(shell, 0x10, 0, 0)
                    deadline = time.monotonic() + 25
                    while process.poll() is None and time.monotonic() < deadline:
                        dialog = find(process).get('#32770')
                        if dialog and text(dialog) == 'RME 项目':
                            u.PostMessageW(dialog, 0x111, 7, 0)  # Discard this test fixture on failure.
                        time.sleep(.04)
                    process.wait(30)
        report['complete'] = True
    finally:
        (output / 'report.json').write_text(json.dumps(report, indent=2, ensure_ascii=False), encoding='utf-8')


if __name__ == '__main__':
    validate()
