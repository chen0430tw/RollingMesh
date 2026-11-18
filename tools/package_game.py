"""Package the built common runtime and the repository-owned sample only."""
import argparse,hashlib,json,shutil
from pathlib import Path

def copy_licenses(root,license_dir):
    license_dir.mkdir(parents=True,exist_ok=True)
    copied=[]
    for vendor in ('directxmath','cgltf','stb','bullet','saba','ozz','enet'):
        folder=root/'third_party'/vendor
        for p in folder.iterdir() if folder.exists() else []:
            if p.is_file()and p.name.lower().startswith(('license','licence','copying')):
                target=license_dir/(vendor+'-'+p.name);shutil.copy2(p,target);copied.append(target)
    # miniaudio keeps its two complete license alternatives inside the header.
    header=(root/'third_party/miniaudio/miniaudio.h').read_text(encoding='utf-8')
    start=header.rfind('This software is available as a choice of the following licenses.')
    if start<0:raise ValueError('miniaudio license block is missing')
    end=header.index('*/',start)
    target=license_dir/'miniaudio-LICENSE'
    target.write_text(header[start:end].strip()+'\n',encoding='utf-8');copied.append(target)
    return copied

def package(build,output,root):
    build=build.resolve();output=output.resolve();root=root.resolve()
    if output.exists():raise ValueError('output must be a new directory; existing packages are preserved')
    if output==root or output in root.parents or output==build or output in build.parents:raise ValueError('output cannot contain source or build directory')
    exe=build/'rhi_viewer.exe';shaders=build/'rhi_shaders';content=build/'sample_content'
    for p in (exe,shaders,content/'assets/robot.glb',content/'scenes/mini.rmscene',root/'LICENSE'):
        if not p.exists():raise FileNotFoundError(p)
    output.mkdir(parents=True)
    (output/'out').mkdir()
    shutil.copy2(exe,output/exe.name)
    for dll in build.glob('*.dll'):shutil.copy2(dll,output/dll.name)
    shutil.copytree(shaders,output/'rhi_shaders')
    for relative in ('assets/robot.glb','scenes/mini.rmscene'):
        target=output/'content'/relative;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(content/relative,target)
    shutil.copy2(root/'LICENSE',output/'LICENSE')
    copy_licenses(root,output/'licenses')
    (output/'Play.cmd').write_text('@echo off\ncd /d "%~dp0"\nrhi_viewer.exe --play --backend=d3d12 %*\n',encoding='utf-8')
    (output/'README.txt').write_text('RollingMesh sample runtime\nRun Play.cmd; arrows/right mouse control the camera, WASD moves, Shift runs, Space jumps.\nEsc pauses/resumes; F9 saves; F10 loads; F12 exits.\nRequires Windows, a suitable GPU driver, and the Microsoft Visual C++ runtime.\nThis sample contains generated geometry and animations, not downloaded game assets.\nOptional Live2D/MMD/Mono SDK data is not included.\n',encoding='utf-8')
    manifest={p.relative_to(output).as_posix():hashlib.sha256(p.read_bytes()).hexdigest()for p in sorted(output.rglob('*'))if p.is_file()}
    (output/'manifest.json').write_text(json.dumps(manifest,indent=2),encoding='utf-8');print('Packaged',len(manifest),'files into',output)
if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__);parser.add_argument('--build',type=Path,default=Path(__file__).resolve().parents[1]/'build_msvc');parser.add_argument('--output',type=Path,required=True);args=parser.parse_args();package(args.build,args.output,Path(__file__).resolve().parents[1])
