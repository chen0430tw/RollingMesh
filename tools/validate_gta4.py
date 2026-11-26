"""GTA IV openFormats importer plugin in the real Studio, with generated samples.

wall.odr lists wall.mesh (a 4 x 2 m textured wall, RAGE Z-up) through its LodGroup and
names its texture through an .otx; box.mesh uses the skinned vertex layout
(position / weights / indices / normal / colour / uv / tangent). There is no published
openFormats specification: the samples follow the layout community converters parse.
"""
from pathlib import Path
import json, struct, subprocess, tempfile, time, zlib
from validate_suite import u, item, text, write, click, wait, find, pages, screenshot, ROOT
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

def extent(obj):
    ys = []; zs = []
    for line in obj.read_text().splitlines():
        if line.startswith('v '):
            _, x, y, z = line.split(); ys.append(float(y)); zs.append(float(z))
    return max(ys) - min(ys), max(zs) - min(zs)

def main():
    results = {}
    for backend in ('vulkan', 'd3d12'):
        workspace = Path(tempfile.mkdtemp(prefix='rme_gta4_')) / '自由城'; workspace.mkdir()
        models = workspace / 'models'; samples(models)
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
            wait(p, lambda: 'importer=GTA IV openFormats extensions=.odr;.mesh' in read(), 'enable')
            for source in (models / 'wall.odr', models / 'box.mesh'):
                before = read().count('[plugin-import]')
                click(gui, 104); write(assets, 601, source); click(assets, 603)
                wait(p, lambda: read().count('[plugin-import]') > before, 'import ' + source.name)
            data = read()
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
            results[backend] = dict(odr=True, skinned_mesh=True, texture=True, z_up=True)
            print(backend, 'GTA IV openFormats importer plugin: PASS', flush=True)
        finally:
            if p.poll() is None: p.terminate()
    (OUT / 'report.json').write_text(json.dumps(results, indent=2), encoding='utf-8'); print(json.dumps(results))

if __name__ == '__main__':
    main()
