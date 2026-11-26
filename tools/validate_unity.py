"""Unity scene import: a generated Unity project (built-in shapes, hierarchy, rotation,
non-uniform scale, materials, a model, model and nested prefab instances).

Optional: RME_UNITY_FBX=<path to an .fbx> also places an FBX model and its prefab instance.
Optional: --studio imports the scene through the real Studio on both backends and saves screenshots.
"""
from pathlib import Path
import json, math, os, shutil, subprocess, sys, tempfile, uuid
ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'out/profiling/unity'; OUT.mkdir(parents=True, exist_ok=True)

def guid(): return uuid.uuid4().hex
def meta(path, g, extra=''):
    Path(str(path) + '.meta').write_text(f'fileFormatVersion: 2\nguid: {g}\n{extra}', encoding='utf-8')
HEADER = '%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n'
BUILTIN = '0000000000000000e000000000000000'
def yaw(deg):
    h = math.radians(deg) / 2
    return f'{{x: 0, y: {math.sin(h):.7f}, z: 0, w: {math.cos(h):.7f}}}'

def project(root: Path, fbx: Path | None):
    assets = root / 'Assets'
    for d in ('Scenes', 'Materials', 'Models', 'Prefabs', 'Textures'):
        (assets / d).mkdir(parents=True, exist_ok=True)
    (root / 'ProjectSettings').mkdir(exist_ok=True)
    ids = {}
    # A 4x4 two-colour image so a texture is visibly applied.
    png = assets / 'Textures/brick.png'
    import zlib, struct
    rows = b''.join(b'\0' + b''.join((b'\xb0\x40\x30' if (x + y) % 2 else b'\xf0\xe0\xd0') for x in range(4)) for y in range(4))
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    png.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 4, 4, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))
    ids['brick.png'] = guid(); meta(png, ids['brick.png'])
    def material(name, color, texture=None):
        g = guid(); ids[name] = g
        tex = f'{{fileID: 2800000, guid: {ids[texture]}, type: 3}}' if texture else '{fileID: 0}'
        (assets / f'Materials/{name}.mat').write_text(HEADER + f'''--- !u!21 &2100000
Material:
  m_Name: {name}
  m_SavedProperties:
    serializedVersion: 3
    m_TexEnvs:
    - _BaseMap:
        m_Texture: {tex}
        m_Scale: {{x: 1, y: 1}}
    m_Floats:
    - _Metallic: 0.25
    - _Smoothness: 0.3
    m_Colors:
    - _BaseColor: {{r: {color[0]}, g: {color[1]}, b: {color[2]}, a: 1}}
''', encoding='utf-8')
        meta(assets / f'Materials/{name}.mat', g)
    material('Ground', (0.2, 0.6, 0.25))
    material('Brick', (1, 1, 1), 'brick.png')
    material('Red', (0.9, 0.1, 0.1))
    # An OBJ model: a 1 x 1 x 1 cube resting on its base.
    obj = assets / 'Models/block.obj'
    obj.write_text('o block\n' + ''.join(f'v {x} {y} {z}\n' for x in (-.5, .5) for y in (0, 1) for z in (-.5, .5)) +
                   'f 1 2 4 3\nf 5 7 8 6\nf 1 5 6 2\nf 3 4 8 7\nf 1 3 7 5\nf 2 6 8 4\n', encoding='utf-8')
    ids['block'] = guid(); meta(obj, ids['block'], 'ModelImporter:\n  globalScale: 1\n')
    if fbx:
        shutil.copy(fbx, assets / 'Models/model.fbx'); ids['fbx'] = guid(); meta(assets / 'Models/model.fbx', ids['fbx'], 'ModelImporter:\n  globalScale: 1\n')
    # A prefab: a red cube 0.5 m above its root.
    ids['crate'] = guid()
    (assets / 'Prefabs/Crate.prefab').write_text(HEADER + f'''--- !u!1 &10
GameObject:
  m_Component:
  - component: {{fileID: 11}}
  m_Name: Crate
  m_IsActive: 1
--- !u!4 &11
Transform:
  m_GameObject: {{fileID: 10}}
  m_LocalRotation: {{x: 0, y: 0, z: 0, w: 1}}
  m_LocalPosition: {{x: 0, y: 0, z: 0}}
  m_LocalScale: {{x: 1, y: 1, z: 1}}
  m_Father: {{fileID: 0}}
--- !u!1 &20
GameObject:
  m_Name: CrateBody
  m_IsActive: 1
--- !u!4 &21
Transform:
  m_GameObject: {{fileID: 20}}
  m_LocalRotation: {{x: 0, y: 0, z: 0, w: 1}}
  m_LocalPosition: {{x: 0, y: 0.5, z: 0}}
  m_LocalScale: {{x: 1, y: 1, z: 1}}
  m_Father: {{fileID: 11}}
--- !u!33 &22
MeshFilter:
  m_GameObject: {{fileID: 20}}
  m_Mesh: {{fileID: 10202, guid: {BUILTIN}, type: 0}}
--- !u!23 &23
MeshRenderer:
  m_GameObject: {{fileID: 20}}
  m_Enabled: 1
  m_Materials:
  - {{fileID: 2100000, guid: {ids['Red']}, type: 2}}
''', encoding='utf-8')
    meta(assets / 'Prefabs/Crate.prefab', ids['crate'])
    n = [1000]
    def nid(): n[0] += 1; return n[0]
    docs = []
    def thing(name, pos, rot='{x: 0, y: 0, z: 0, w: 1}', scale=(1, 1, 1), mesh=None, mat=None, father=0, active=1):
        go, tr = nid(), nid()
        docs.append(f'--- !u!1 &{go}\nGameObject:\n  m_Name: {name}\n  m_IsActive: {active}\n')
        docs.append(f'--- !u!4 &{tr}\nTransform:\n  m_GameObject: {{fileID: {go}}}\n  m_LocalRotation: {rot}\n'
                    f'  m_LocalPosition: {{x: {pos[0]}, y: {pos[1]}, z: {pos[2]}}}\n  m_LocalScale: {{x: {scale[0]}, y: {scale[1]}, z: {scale[2]}}}\n'
                    f'  m_Father: {{fileID: {father}}}\n')
        if mesh:
            docs.append(f'--- !u!33 &{nid()}\nMeshFilter:\n  m_GameObject: {{fileID: {go}}}\n  m_Mesh: {mesh}\n')
            docs.append(f'--- !u!23 &{nid()}\nMeshRenderer:\n  m_GameObject: {{fileID: {go}}}\n  m_Enabled: 1\n  m_Materials:\n  - {{fileID: 2100000, guid: {ids[mat]},\n      type: 2}}\n')
        return tr
    builtin = lambda i: f'{{fileID: {i}, guid: {BUILTIN}, type: 0}}'
    thing('Ground', (0, 0, 0), scale=(2, 1, 2), mesh=builtin(10209), mat='Ground')
    thing('Box', (3, 0.5, 0), rot=yaw(45), scale=(1, 1, 2), mesh=builtin(10202), mat='Brick')
    parent = thing('Parent', (-3, 0, 0), rot=yaw(90))
    thing('Ball', (0, 1, 2), mesh=builtin(10207), mat='Red', father=parent)
    thing('Hidden', (0, 3, 0), mesh=builtin(10202), mat='Red', active=0)
    thing('Block', (0, 0, -4), mesh=f'{{fileID: 2300000, guid: {ids["block"]}, type: 3}}', mat='Red')
    def instance(source, pos, rot=(0, 0, 0, 1)):
        i = nid()
        mods = ''.join(f'    - target: {{fileID: 400000, guid: {source},\n        type: 3}}\n      propertyPath: m_LocalPosition.{a}\n      value: {v}\n      objectReference: {{fileID: 0}}\n'
                       for a, v in zip('xyz', pos))
        mods += ''.join(f'    - target: {{fileID: 400000, guid: {source}, type: 3}}\n      propertyPath: m_LocalRotation.{a}\n      value: {v}\n      objectReference: {{fileID: 0}}\n'
                        for a, v in zip('xyzw', rot))
        docs.append(f'--- !u!1001 &{i}\nPrefabInstance:\n  m_Modification:\n    m_TransformParent: {{fileID: 0}}\n    m_Modifications:\n{mods}'
                    f'    m_RemovedComponents: []\n  m_SourcePrefab: {{fileID: 100100000, guid: {source}, type: 3}}\n')
    instance(ids['block'], (0, 0, 5))
    h = math.radians(180) / 2
    instance(ids['crate'], (5, 0, 5), (0, math.sin(h), 0, math.cos(h)))
    if fbx:
        instance(ids['fbx'], (-5, 0, 5))
    scene = assets / 'Scenes/Test.unity'
    scene.write_text(HEADER + ''.join(docs), encoding='utf-8'); meta(scene, guid())
    return scene

def run(scene, out):
    r = subprocess.run([str(ROOT / 'build_msvc/test_unity.exe'), str(scene), str(out)], capture_output=True)
    text = r.stdout.decode('utf-8', 'replace')
    assert r.returncode == 0, text
    objects = {}
    for line in text.splitlines():
        if line.startswith('{'):
            o = json.loads(line); objects.setdefault(o['name'], []).append(o)
    return objects, [l[5:] for l in text.splitlines() if l.startswith('NOTE ')], text

def close(a, b, eps=.02): return abs(a - b) <= eps
def main():
    fbx = os.environ.get('RME_UNITY_FBX'); fbx = Path(fbx) if fbx else None
    root = Path(tempfile.mkdtemp(prefix='rme_unity_')) / 'Unity 项目'
    scene = project(root, fbx)
    objects, notes, text = run(scene, root / 'out')
    print(text)
    g = objects['Ground'][0]; b = objects['Box'][0]; ball = objects['Ball'][0]
    assert close(g['sx'], 20) and close(g['sz'], 20) and close(g['g'], .6), g
    # A 1x1x2 box turned 45 degrees spans 1.5 * sqrt(2) on x and z.
    assert close(b['sx'], 2.1213) and close(b['sz'], 2.1213) and close(b['sy'], 1) and close(b['x'], 3) and close(b['y'], 0) and b['texture'] == 'yes', b
    # Unity is left-handed: (-1, 1, 0) after the parent turn, z mirrored for the engine.
    assert close(ball['x'], -1) and close(ball['y'], .5) and close(ball['z'], 0) and close(ball['sx'], 1) and close(ball['r'], .9), ball
    assert 'Hidden' not in objects, 'inactive objects are skipped'
    blk = objects['Block'][0]; assert close(blk['z'], 4) and close(blk['sy'], 1), blk
    inst = [o for o in objects.get('block', []) if close(o['z'], -5)]; assert inst, objects.get('block')
    crate = objects['CrateBody'][0]; assert close(crate['x'], 5) and close(crate['z'], -5) and close(crate['y'], 0) and close(crate['r'], .9), crate
    if fbx: assert objects.get('model'), 'FBX prefab instance imported'
    report = dict(objects=sum(len(v) for v in objects.values()), notes=notes, fbx=bool(fbx))
    print('unity import: PASS', json.dumps(report, ensure_ascii=False))
    if '--studio' in sys.argv:
        studio(scene)
    (OUT / 'report.json').write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')

def studio(scene):
    sys.path.insert(0, str(Path(__file__).parent))
    from validate_suite import u, item, write, click, wait, find, pages, screenshot
    import time
    for backend in ('vulkan', 'd3d12'):
        workspace = Path(tempfile.mkdtemp(prefix='rme_unity_studio_')); log = OUT / f'{backend}.log'
        with log.open('w', encoding='utf-8') as f:
            p = subprocess.Popen([str(ROOT / 'build_msvc/rme_studio.exe'), f'--backend={backend}', f'--project={workspace}', '--gamepad=0', '--audio-offline', '--discard-on-close', '--validation'], stdout=f, stderr=subprocess.STDOUT)
        read = lambda: log.read_text(encoding='utf-8', errors='replace')
        try:
            shell = wait(p, lambda: find(p).get('RME_EditorSuite'), 'studio')
            ch = wait(p, lambda: find(p, shell) if 'RME_Gui' in find(p, shell) else None, 'children')
            panels = wait(p, lambda: pages(ch['RME_Gui']) if len(pages(ch['RME_Gui'])) == 13 else None, 'panels')
            wait(p, lambda: '[project] opened=' in read(), 'project')
            click(ch['RME_Gui'], 104); write(panels['assets'], 601, scene); click(panels['assets'], 603)
            wait(p, lambda: '[unity] objects=' in read(), 'Studio imports the Unity scene')
            u.PostMessageW(shell, 0x111, 2214, 0); wait(p, lambda: '[edit-history] undo=' in read(), 'undo import')
            u.PostMessageW(shell, 0x111, 2215, 0); wait(p, lambda: '[edit-history] redo=' in read(), 'redo import')
            time.sleep(1.5); screenshot(shell, OUT / f'{backend}.png')
            u.PostMessageW(shell, 0x10, 0, 0); assert p.wait(25) == 0
            assert 'validationErrors=0' in read()
            print(backend, 'Studio Unity import: PASS', flush=True)
        finally:
            if p.poll() is None: p.terminate()

if __name__ == '__main__':
    main()
