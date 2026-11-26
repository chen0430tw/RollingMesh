"""Importer plugins, tested with the Minecraft NBT example plugin in the real Studio.

Builds a Java structure (.nbt, gzip, big-endian NBT) and a Sponge schematic (.schem v2),
installs examples/plugins/MinecraftNbt, enables it, imports both files, checks the
mesh / triangle counts against an independent count of visible faces, then undoes, and
removes the plugin with the red minus button (confirming the dialog).
"""
from pathlib import Path
import gzip, json, struct, subprocess, tempfile, time
from validate_suite import fresh_settings, u, item, text, write, click, wait, find, pages, screenshot, ROOT
OUT = ROOT / 'out/profiling/nbt'; OUT.mkdir(parents=True, exist_ok=True)

# ---- minimal NBT writer ----
def s(v): b = v.encode('utf-8'); return struct.pack('>H', len(b)) + b
def tag(t, name, payload): return bytes([t]) + s(name) + payload
def compound(items): return b''.join(items) + b'\0'
def ints(values): return b''.join(struct.pack('>i', v) for v in values)
def lst(t, payloads): return bytes([t]) + struct.pack('>i', len(payloads)) + b''.join(payloads)

def house():
    blocks = {}
    for x in range(5):
        for z in range(5):
            blocks[(x, 0, z)] = 'minecraft:stone'
            blocks[(x, 4, z)] = 'minecraft:red_wool'
    for y in (1, 2, 3):
        for x in range(5):
            for z in range(5):
                if x in (0, 4) or z in (0, 4):
                    blocks[(x, y, z)] = 'minecraft:glass' if (y == 2 and x == 2 and z == 0) else 'minecraft:oak_planks'
    blocks.pop((2, 1, 4)); blocks.pop((2, 2, 4))  # door opening
    blocks[(2, 1, 2)] = 'minecraft:crafting_table'
    return blocks

def clear(name): return 'glass' in name
def visible(blocks):
    faces = {}
    for (x, y, z), name in blocks.items():
        for d in ((1,0,0),(-1,0,0),(0,1,0),(0,-1,0),(0,0,1),(0,0,-1)):
            other = blocks.get((x + d[0], y + d[1], z + d[2]))
            if other and (not clear(other) or (clear(name) and other == name)): continue
            faces[name] = faces.get(name, 0) + 1
    return faces

def structure_file(path, blocks):
    names = sorted(set(blocks.values()) | {'minecraft:air'})
    palette = [compound([tag(8, 'Name', s(n))]) for n in names]
    entries = [compound([tag(9, 'pos', lst(3, [struct.pack('>i', c) for c in p])), tag(3, 'state', struct.pack('>i', names.index(n)))]) for p, n in blocks.items()]
    entries.append(compound([tag(9, 'pos', lst(3, [struct.pack('>i', 1) for _ in range(3)])), tag(3, 'state', struct.pack('>i', names.index('minecraft:air')))]))
    root = tag(10, '', compound([tag(9, 'size', lst(3, [struct.pack('>i', 5) for _ in range(3)])), tag(9, 'palette', lst(10, palette)),
                                  tag(9, 'blocks', lst(10, entries)), tag(3, 'DataVersion', struct.pack('>i', 3953))]))
    path.write_bytes(gzip.compress(root))

def schematic_file(path, blocks):
    W, H, L = 5, 5, 5
    names = ['minecraft:air'] + sorted(set(blocks.values()))
    data = bytearray()
    for y in range(H):
        for z in range(L):
            for x in range(W):
                v = names.index(blocks.get((x, y, z), 'minecraft:air'))
                while True:
                    b = v & 0x7f; v >>= 7
                    data.append(b | (0x80 if v else 0))
                    if not v: break
    palette = compound([tag(3, n, struct.pack('>i', i)) for i, n in enumerate(names)])
    root = tag(10, 'Schematic', compound([tag(3, 'Version', struct.pack('>i', 2)), tag(2, 'Width', struct.pack('>h', W)), tag(2, 'Height', struct.pack('>h', H)),
                                           tag(2, 'Length', struct.pack('>h', L)), tag(10, 'Palette', palette), tag(7, 'BlockData', struct.pack('>i', len(data)) + bytes(data))]))
    path.write_bytes(gzip.compress(root))

def dialog(p):
    import ctypes as C, ctypes.wintypes as W
    found = []
    @C.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
    def enum(h, _):
        pid = W.DWORD(); u.GetWindowThreadProcessId(h, C.byref(pid)); cls = C.create_unicode_buffer(64); u.GetClassNameW(h, cls, 64)
        if pid.value == p.pid and cls.value == '#32770' and u.IsWindowVisible(h): found.append(h)
        return True
    u.EnumWindows(enum, 0)
    return found[0] if found else None

def main():
    blocks = house(); expected = visible(blocks)
    triangles = sum(expected.values()) * 2
    results = {}
    for backend in ('vulkan', 'd3d12'):
        settings = fresh_settings()
        workspace = Path(tempfile.mkdtemp(prefix='rme_nbt_')) / '方块'; workspace.mkdir()
        nbt = workspace / '小屋.nbt'; schem = workspace / '小屋.schem'
        structure_file(nbt, blocks); schematic_file(schem, blocks)
        log = OUT / f'{backend}.log'
        with log.open('w', encoding='utf-8') as f:
            p = subprocess.Popen([str(ROOT / 'build_msvc/rme_studio.exe'), f'--backend={backend}', f'--project={workspace}', '--gamepad=0', '--audio-offline', '--discard-on-close', '--validation'], stdout=f, stderr=subprocess.STDOUT)
        read = lambda: log.read_text(encoding='utf-8', errors='replace')
        try:
            shell = wait(p, lambda: find(p).get('RME_EditorSuite'), 'studio')
            ch = wait(p, lambda: find(p, shell) if 'RME_Gui' in find(p, shell) else None, 'children')
            gui = ch['RME_Gui']; panels = wait(p, lambda: pages(gui) if len(pages(gui)) == 13 else None, 'panels')
            plugins, assets = panels['plugins'], panels['assets']
            wait(p, lambda: '[project] opened=' in read(), 'project')
            # Without the plugin the file is refused with a message, not a crash.
            click(gui, 104); write(assets, 601, nbt); click(assets, 603)
            wait(p, lambda: '[gui-error]' in read(), 'refused without an importer')
            click(gui, 109); write(plugins, 1104, ROOT / 'examples/plugins/MinecraftNbt/MinecraftNbt.rmeplugin'); click(plugins, 1106)
            wait(p, lambda: '[editor-plugin] installed=Minecraft NBT' in read(), 'install')
            box = item(plugins, 1100)
            names = []
            for i in range(u.SendMessageW(box, 0x18B, 0, 0)):
                import ctypes as C
                b = C.create_unicode_buffer(256); u.SendMessageW(box, 0x189, i, C.cast(b, C.c_void_p).value); names.append(b.value)
            index = next(i for i, n in enumerate(names) if 'Minecraft NBT' in n)
            assert '[importer]' in names[index], names
            u.SendMessageW(box, 0x186, index, 0); click(plugins, 1101)
            wait(p, lambda: '[editor-plugin] importer=Minecraft NBT extensions=.nbt;.schem' in read(), 'plugin compiles and declares extensions')
            for source in (nbt, schem):
                before = read().count('[plugin-import]')
                click(gui, 104); write(assets, 601, source); click(assets, 603)
                wait(p, lambda: read().count('[plugin-import]') > before, 'import ' + source.suffix)
                line = [l for l in read().splitlines() if l.startswith('[plugin-import]')][-1]
                assert f'meshes={len(expected)}' in line and f'triangles={triangles}' in line, (line, expected, triangles)
            assert 'NBT 小屋.nbt: 5x5x5, ' + str(len(blocks)) + ' blocks' in read(), read()[-2000:]
            time.sleep(1.2); screenshot(shell, OUT / f'{backend}.png')
            u.PostMessageW(shell, 0x111, 2214, 0); wait(p, lambda: '[edit-history] undo=放入素材' in read(), 'undo the plugin import')
            # Red minus: built-ins are refused without a dialog; the plugin is removed after confirming.
            click(gui, 109); u.SendMessageW(box, 0x186, 0, 0); u.PostMessageW(plugins, 0x111, 1109, 0); time.sleep(.8)
            assert dialog(p) is None, 'built-in modules cannot be removed'
            u.SendMessageW(box, 0x186, index, 0); u.PostMessageW(plugins, 0x111, 1109, 0)
            d = wait(p, lambda: dialog(p), 'removal confirmation')
            u.SendMessageW(u.GetDlgItem(d, 6), 0xF5, 0, 0)
            wait(p, lambda: '[editor-plugin] removed=Minecraft NBT' in read(), 'plugin removed')
            assert not (settings / 'Plugins/MinecraftNbt.rmeplugin').exists() and not (settings / 'Plugins/MinecraftNbt').exists()
            u.PostMessageW(shell, 0x10, 0, 0); assert p.wait(25) == 0
            assert 'validationErrors=0' in read()
            results[backend] = dict(meshes=len(expected), triangles=triangles, formats=['.nbt', '.schem'], removed=True)
            print(backend, 'Minecraft NBT importer plugin: PASS', flush=True)
        finally:
            if p.poll() is None: p.terminate()
    (OUT / 'report.json').write_text(json.dumps(results, indent=2), encoding='utf-8'); print(json.dumps(results))

if __name__ == '__main__':
    main()
