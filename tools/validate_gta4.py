"""GTA IV importer plugin in the real Studio, with generated samples.

wall.odr lists wall.mesh (a 4 x 2 m textured wall, RAGE Z-up) through its LodGroup and
names its texture through an .otx; box.mesh uses the skinned vertex layout
(position / weights / indices / normal / colour / uv / tangent). There is no published
openFormats specification: the samples follow the layout community converters parse.
fence.wdr / fence.wtd are minimal native RSC5 resources built here with the structure
offsets the plugin reads (drawable -> shader group -> model -> geometry -> buffers, and a
texture dictionary with one DXT1 texture). If vulkan/assets/GTA4/admiral.wft (a real game
vehicle, not in the repository) exists, it is imported too.
"""
from pathlib import Path
import json, struct, subprocess, tempfile, time, zlib
from validate_suite import fresh_settings, u, item, text, write, click, wait, find, pages, screenshot, ROOT
import ctypes as C
OUT = ROOT / 'out/profiling/gta4'; OUT.mkdir(parents=True, exist_ok=True)

def png(path):
    rows = b''.join(b'\0' + b''.join((b'\xd0\x30\x30' if (x // 2 + y // 2) % 2 else b'\xf0\xf0\xf0') for x in range(8)) for y in range(8))
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    path.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 8, 8, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))

def samples(folder: Path):
    (folder / 'textures').mkdir(parents=True)
    png(folder / 'textures' / 'brickwall.png')
    (folder / 'brickwall.otx').write_text('Version 8 10\n{\n\tImage textures\\brickwall.png\n\tType regular\n}\n', encoding='utf-8')
    (folder / 'wall.odr').write_text('''Version 110 12
{
	Shaders
	{
		gta_default.sps
		{
			DiffuseSampler brickwall
		}
	}
	Skeleton null
	LodGroup
	{
		High 9998.00000000
		{
			wall.mesh 0
		}
		Med none 9998.00000000
		Low none 9998.00000000
		Vlow none 9998.00000000
		center 0.0 0.0 1.0
		AABBMin -2.0 0.0 0.0
		AABBMax 2.0 0.0 2.0
		radius 2.3
	}
}
''', encoding='utf-8')
    # Z-up wall in the x/z plane facing -y; normal (0, -1, 0).
    corners = [(-2, 0, 0, 0, 1), (2, 0, 0, 2, 1), (2, 0, 2, 2, 0), (-2, 0, 2, 0, 0)]
    vertices = ''.join(f'\t\t\t\t{x:.4f} {y:.4f} {z:.4f} / 0.0000 -1.0000 0.0000 / 255 255 255 255 / {u_:.4f} {v:.4f} / 1.0 0.0 0.0 1.0\n' for x, y, z, u_, v in corners)
    (folder / 'wall.mesh').write_text('Version 11 13\n{\n\tSkinned False\n\tBounds\n\t{\n\t\tAabb\n\t\t{\n\t\t\tMin -2.0 0.0 0.0\n\t\t\tMax 2.0 0.0 2.0\n\t\t}\n\t}\n'
        '\tGeometries\n\t{\n\t\tGeometry\n\t\t{\n\t\t\tShaderIndex 0\n\t\t\tFlags -\n\t\t\tVertexDeclaration N209139099\n'
        '\t\t\tIndices 6\n\t\t\t{\n\t\t\t\t0 2 1 0 3 2\n\t\t\t}\n'
        f'\t\t\tVertices 4\n\t\t\t{{\n{vertices}\t\t\t}}\n\t\t}}\n\t}}\n}}\n', encoding='utf-8')
    # Skinned layout: position / weights / indices / normal / colour / uv / tangent. A 1 m cube.
    cube = [(x, y, z) for x in (0, 1) for y in (0, 1) for z in (0, 1)]
    lines = ''.join(f'\t\t\t\t{x}.0 {y}.0 {z}.0 / 1.0 0.0 0.0 0.0 / 0 0 0 0 / 0.0 0.0 1.0 / 255 255 255 255 / 0.5 0.5 / 1.0 0.0 0.0 1.0\n' for x, y, z in cube)
    faces = '0 1 3 0 3 2 4 6 7 4 7 5 0 4 5 0 5 1 2 3 7 2 7 6 0 2 6 0 6 4 1 5 7 1 7 3'
    (folder / 'box.mesh').write_text('Version 11 13\n{\n\tSkinned True\n\tGeometries\n\t{\n\t\tGeometry\n\t\t{\n\t\t\tShaderIndex 0\n'
        f'\t\t\tIndices 36\n\t\t\t{{\n\t\t\t\t{faces}\n\t\t\t}}\n\t\t\tVertices 8\n\t\t\t{{\n{lines}\t\t\t}}\n\t\t}}\n\t}}\n}}\n', encoding='utf-8')

def rsc(path, kind, virtual: bytes, physical: bytes):
    assert len(virtual) % 256 == 0 and len(physical) % 256 == 0 and len(virtual) < 0x80000 and len(physical) < 0x80000
    flags = (len(virtual) >> 8) | ((len(physical) >> 8) << 15)
    path.write_bytes(b'RSC\x05' + struct.pack('<II', kind, flags) + zlib.compress(virtual + physical))

def put(buf, offset, fmt, *values): struct.pack_into(fmt, buf, offset, *values)

def native_samples(folder: Path):
    V, P = 0x50000000, 0x60000000
    v = bytearray(0x400)
    put(v, 0x08, '<II', V + 0x100, 0)                  # drawable: shader group, no skeleton
    put(v, 0x40, '<I', V + 0x200)                      # High LOD
    put(v, 0x108, '<IH', V + 0x120, 1); put(v, 0x120, '<I', V + 0x140)
    put(v, 0x154, '<I', V + 0x180); put(v, 0x15C, '<I', 1); put(v, 0x164, '<I', V + 0x184); put(v, 0x174, '<I', V + 0x188)
    put(v, 0x180, '<I', V + 0x1A0); put(v, 0x188, '<I', 0x2B5170FD)   # DiffuseSampler -> texture reference
    put(v, 0x1B4, '<I', V + 0x1C0); v[0x1C0:0x1C5] = b'brick'
    put(v, 0x200, '<IHH', V + 0x210, 1, 1); put(v, 0x210, '<I', V + 0x220)
    put(v, 0x224, '<IHH', V + 0x260, 1, 1); put(v, 0x230, '<I', V + 0x268)   # model: geometries, shader map [0]
    put(v, 0x260, '<I', V + 0x280)
    put(v, 0x28C, '<I', V + 0x300); put(v, 0x29C, '<I', V + 0x340)          # geometry: vertex / index buffer
    put(v, 0x304, '<HHIII', 4, 0, P, 32, V + 0x380)                          # 4 vertices, stride 32
    put(v, 0x344, '<II', 6, P + 0x100)
    put(v, 0x380, '<IBBBBQ', 0x49, 32, 0, 0, 3, (6 << 0) | (6 << 12) | (5 << 24))  # position, normal, uv0
    ph = bytearray(0x200)
    # A 4 x 2 m fence in RAGE x/z (Z up) facing -y, centred on its origin like game models.
    for i, (x, z, uu, vv) in enumerate(((-2, -1, 0, 1), (2, -1, 2, 1), (2, 1, 2, 0), (-2, 1, 0, 0))):
        put(ph, i * 32, '<3f3f2f', x, 0, z, 0, -1, 0, uu, vv)
    put(ph, 0x100, '<6H', 0, 2, 1, 0, 3, 2)
    rsc(folder / 'fence.wdr', 110, bytes(v), bytes(ph))
    t = bytearray(0x100)
    put(t, 0x18, '<IH', V + 0x40, 1); put(t, 0x40, '<I', V + 0x60)
    put(t, 0x74, '<I', V + 0xC0); put(t, 0x7C, '<HH4s', 8, 8, b'DXT1'); put(t, 0xA8, '<I', P)
    t[0xC0:0xCF] = b'pack:/Brick.dds'
    tp = bytearray(0x100)
    for b in range(4): put(tp, b * 8, '<HHI', 0xF800, 0xF800, 0)              # solid red DXT1 blocks
    rsc(folder / 'fence.wtd', 8, bytes(t), bytes(tp))

def extent(obj):
    ys = []; zs = []
    for line in obj.read_text().splitlines():
        if line.startswith('v '):
            _, x, y, z = line.split(); ys.append(float(y)); zs.append(float(z))
    return max(ys) - min(ys), max(zs) - min(zs)

def main():
    results = {}
    for backend in ('vulkan', 'd3d12'):
        fresh_settings()
        workspace = Path(tempfile.mkdtemp(prefix='rme_gta4_')) / '自由城'; workspace.mkdir()
        models = workspace / 'models'; samples(models); native = workspace / 'native'; native.mkdir(); native_samples(native)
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
            click(gui, 109); write(plugins, 1104, ROOT / 'examples/plugins/Gta4OpenFormats/Gta4OpenFormats.rmeplugin'); click(plugins, 1106)
            wait(p, lambda: '[editor-plugin] installed=GTA IV openFormats' in read(), 'install')
            box = item(plugins, 1100); names = []
            for i in range(u.SendMessageW(box, 0x18B, 0, 0)):
                b = C.create_unicode_buffer(256); u.SendMessageW(box, 0x189, i, C.cast(b, C.c_void_p).value); names.append(b.value)
            u.SendMessageW(box, 0x186, next(i for i, n in enumerate(names) if 'GTA IV' in n), 0); click(plugins, 1101)
            wait(p, lambda: 'importer=GTA IV openFormats extensions=.odr;.mesh;.wft;.wdr;.wdd' in read(), 'enable')
            real = ROOT / 'vulkan/assets/GTA4/admiral.wft'
            for source in (models / 'wall.odr', models / 'box.mesh', native / 'fence.wdr') + ((real,) if real.exists() else ()):
                before = read().count('[plugin-import]')
                click(gui, 104); write(assets, 601, source); click(assets, 603)
                wait(p, lambda: read().count('[plugin-import]') > before, 'import ' + source.name)
            data = read()
            assert '[gui-error]' not in data, data[-2000:]
            assert 'GTA IV fence.wdr: 1 geometries in 1 meshes, 1 textures from fence.wtd' in data, data[-2000:]
            height, depth = extent(workspace / 'Assets/Imported/fence/mesh_1.obj')
            assert abs(height - 2) < 1e-4 and depth < 1e-4, ('native fence stands on the ground, 2 m tall', height, depth)
            obj = (workspace / 'Assets/Imported/fence/mesh_1.obj').read_text()
            assert min(float(l.split()[2]) for l in obj.splitlines() if l.startswith('v ')) == 0, 'lifted onto the ground'
            dds = workspace / 'Assets/Imported/fence/files/brick.dds'
            assert dds.exists() and dds.read_bytes()[:4] == b'DDS ' and 'brick.dds: 8x8 BC1' in data, 'texture unpacked from the .wtd'
            if real.exists():
                line = [l for l in data.splitlines() if 'GTA IV admiral.wft:' in l][-1]
                assert ' 43 meshes' in line and 'from admiral.wtd' in line, line
                assert sum(1 for l in data.splitlines() if l.startswith('[plugin-import]') and 'meshes=43' in l) == 1, 'whole vehicle incl. four wheels'
            assert '[plugin-import] plugin=GTA IV openFormats meshes=1 triangles=2' in data and '[plugin-import] plugin=GTA IV openFormats meshes=1 triangles=12' in data, data[-2000:]
            assert 'texture not found' not in data, 'texture resolved through the .otx'
            height, depth = extent(workspace / 'Assets/Imported/wall/mesh_1.obj')
            assert abs(height - 2) < 1e-4 and depth < 1e-4, ('Z-up wall stands 2 m tall in Y', height, depth)
            assert 'vt ' in (workspace / 'Assets/Imported/wall/mesh_1.obj').read_text(), 'texture coordinates kept'
            u.PostMessageW(shell, 0x111, 1300, 0); wait(p, lambda: '[project] saved=' in read(), 'save')
            assert 'brickwall.png' in (workspace / 'Studio.rmeproj').read_text(encoding='utf-8'), 'texture recorded as the material'
            time.sleep(1.2); screenshot(shell, OUT / f'{backend}.png')
            u.PostMessageW(shell, 0x10, 0, 0); assert p.wait(25) == 0
            assert 'validationErrors=0' in read()
            results[backend] = dict(odr=True, skinned_mesh=True, texture=True, z_up=True, native_wdr=True, real_wft=real.exists())
            print(backend, 'GTA IV importer plugin: PASS', flush=True)
        finally:
            if p.poll() is None: p.terminate()
    (OUT / 'report.json').write_text(json.dumps(results, indent=2), encoding='utf-8'); print(json.dumps(results))

if __name__ == '__main__':
    main()
