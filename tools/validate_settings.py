"""Engine settings file across Studio restarts (Vulkan).

Run 1 installs and enables the Minecraft NBT importer (it goes to the engine plugin
folder), switches to the assets panel, folds the 画面 navigation group and moves the
window, then closes.
Run 2 starts without --project: the last project reopens, the window comes back where
it was with the group still folded (a menu jump to one of its pages unfolds it), and
the plugin is enabled again on its own, so an .nbt imports directly.
Run 3 opens another project: the engine plugin is listed and restored there too; it is
disabled, and run 3's close writes that down.
"""
from pathlib import Path
import ctypes as C, ctypes.wintypes as W
import json, subprocess, tempfile, time
from validate_suite import fresh_settings, u, item, write, click, wait, find, pages, ROOT
from validate_nbt import house, structure_file
OUT = ROOT / 'out/profiling/settings'; OUT.mkdir(parents=True, exist_ok=True)
u.GetWindowRect.argtypes = [W.HWND, C.POINTER(W.RECT)]
u.SetWindowPos.argtypes = [W.HWND, W.HWND, C.c_int, C.c_int, C.c_int, C.c_int, W.UINT]

def names(box):
    out = []
    for i in range(u.SendMessageW(box, 0x18B, 0, 0)):
        b = C.create_unicode_buffer(256); u.SendMessageW(box, 0x189, i, C.cast(b, C.c_void_p).value); out.append(b.value)
    return out

def launch(tag, *extra):
    log = OUT / f'{tag}.log'
    with log.open('w', encoding='utf-8') as f:
        p = subprocess.Popen([str(ROOT / 'build_msvc/rme_studio.exe'), '--backend=vulkan', '--gamepad=0', '--audio-offline', '--discard-on-close', '--validation', *extra], stdout=f, stderr=subprocess.STDOUT)
    read = lambda: log.read_text(encoding='utf-8', errors='replace')
    shell = wait(p, lambda: find(p).get('RME_EditorSuite'), 'studio')
    ch = wait(p, lambda: find(p, shell) if 'RME_Gui' in find(p, shell) else None, 'children')
    gui = ch['RME_Gui']; panels = wait(p, lambda: pages(gui) if len(pages(gui)) == 13 else None, 'panels')
    wait(p, lambda: '[project] opened=' in read(), 'project')
    return p, read, shell, gui, panels

def close(p, shell, read):
    u.PostMessageW(shell, 0x10, 0, 0); assert p.wait(30) == 0
    assert '[settings] saved=' in read() and 'validationErrors=0' in read(), read()[-1500:]

def rect(h):
    r = W.RECT(); u.GetWindowRect(h, C.byref(r)); return r.left, r.top, r.right - r.left, r.bottom - r.top

def main():
    settings = fresh_settings()
    first = Path(tempfile.mkdtemp(prefix='rme_settings_a_')) / '第一个项目'; first.mkdir()
    second = Path(tempfile.mkdtemp(prefix='rme_settings_b_')) / '第二个项目'; second.mkdir()
    nbt = first / '小屋.nbt'; structure_file(nbt, house())
    file = settings / 'engine.rmesettings'
    processes = []
    try:
        # ---- run 1 ----
        p, read, shell, gui, panels = launch('run1', f'--project={first}'); processes.append(p)
        plugins = panels['plugins']
        click(gui, 109); write(plugins, 1104, ROOT / 'examples/plugins/MinecraftNbt/MinecraftNbt.rmeplugin'); click(plugins, 1106)
        wait(p, lambda: '[editor-plugin] installed=Minecraft NBT' in read(), 'install')
        assert (settings / 'Plugins/MinecraftNbt.rmeplugin').exists() and not (first / 'Plugins/MinecraftNbt.rmeplugin').exists(), 'installed for every project'
        box = item(plugins, 1100); index = next(i for i, n in enumerate(names(box)) if 'Minecraft NBT' in n)
        u.SendMessageW(box, 0x186, index, 0); click(plugins, 1101)
        wait(p, lambda: 'importer=Minecraft NBT' in read(), 'enable')
        wait(p, lambda: file.exists() and 'MinecraftNbt.rmeplugin' in file.read_text(encoding='utf-8'), 'enabled plugin written down')
        time.sleep(.5); assert '已启用' in names(box)[index], names(box)
        click(gui, 104)                                     # assets panel
        # Group headers fold their pages: fold 画面 (spectrum 111, optics 113).
        spectrum = u.GetDlgItem(gui, 111)
        assert u.IsWindowVisible(spectrum) and u.IsWindowVisible(u.GetDlgItem(gui, 2242)), 'header and pages shown'
        click(gui, 2242); wait(p, lambda: '[gui-nav] group=2 collapsed=1' in read(), 'fold 画面')
        assert not u.IsWindowVisible(spectrum) and not u.IsWindowVisible(u.GetDlgItem(gui, 113)), 'folded pages hidden'
        click(gui, 2241); click(gui, 2241)                    # fold and unfold 资产 again
        assert u.IsWindowVisible(u.GetDlgItem(gui, 104)), 'unfolded pages shown'
        u.SetWindowPos(shell, None, 60, 40, 1500, 900, 0x14); time.sleep(.5)
        moved = rect(shell)
        close(p, shell, read)
        text = file.read_text(encoding='utf-8')
        assert 'project "' in text and '第一个项目' in text and 'panel 3' in text and 'backend vulkan' in text and 'navgroups 4' in text, text
        assert f'window {moved[0]} {moved[1]} {moved[2]} {moved[3]} normal' in text, (moved, text)

        # ---- run 2: no project argument ----
        p, read, shell, gui, panels = launch('run2'); processes.append(p)
        assert '第一个项目' in [l for l in read().splitlines() if l.startswith('[project] opened=')][-1], 'last project reopened'
        wait(p, lambda: 'importer=Minecraft NBT' in read(), 'plugin enabled again without a click')
        assert '[settings] restore plugin=Minecraft NBT' in read()
        assert rect(shell) == moved, (rect(shell), moved)
        assert u.IsWindowVisible(panels['assets']), 'assets panel selected again'
        assert not u.IsWindowVisible(u.GetDlgItem(gui, 111)), 'folded group remembered'
        # Opening a page of a folded group (menu 工具面板 > 渲染光谱) unfolds it.
        u.PostMessageW(shell, 0x111, 111, 0); wait(p, lambda: u.IsWindowVisible(u.GetDlgItem(gui, 111)), 'menu unfolds the group')
        click(gui, 104); write(panels['assets'], 601, nbt); click(panels['assets'], 603)
        wait(p, lambda: '[plugin-import] plugin=Minecraft NBT' in read(), 'import with the remembered plugin')
        close(p, shell, read)

        # ---- run 3: another project ----
        p, read, shell, gui, panels = launch('run3', f'--project={second}'); processes.append(p)
        wait(p, lambda: 'importer=Minecraft NBT' in read(), 'engine plugin restored in another project')
        plugins = panels['plugins']; click(gui, 109); box = item(plugins, 1100); time.sleep(.5)
        index = next(i for i, n in enumerate(names(box)) if 'Minecraft NBT' in n)
        assert '（本项目）' not in names(box)[index], names(box)
        u.SendMessageW(box, 0x186, index, 0); click(plugins, 1102)
        wait(p, lambda: 'name=Minecraft NBT enabled=0' in read(), 'disable')
        close(p, shell, read)
        text = file.read_text(encoding='utf-8')
        assert 'MinecraftNbt.rmeplugin' not in text and '第二个项目' in text and 'panel 8' in text, text
        result = dict(plugin_restored=True, last_project=True, window=moved, disable_remembered=True)
        (OUT / 'report.json').write_text(json.dumps(result, indent=2), encoding='utf-8')
        print('engine settings across restarts: PASS', json.dumps(result, ensure_ascii=False))
    finally:
        for p in processes:
            if p.poll() is None: p.terminate()

if __name__ == '__main__':
    main()
