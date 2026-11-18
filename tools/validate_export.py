"""Real Studio export, relocated Windows EXEs and a separately deployed ENet server."""
import ctypes as C
import datetime
import hashlib
import json
import re
import shutil
import struct
import subprocess
import tempfile
import time
import wave
import zipfile
from pathlib import Path
from PIL import Image
from validate_suite import ROOT,u,find,pages,item,text,write,click,wait,screenshot


def validate():
    output=ROOT/'out/profiling/export';output.mkdir(parents=True,exist_ok=True)
    stamp=datetime.datetime.now().strftime('%Y%m%d-%H%M%S-%f')
    artifacts=ROOT/'out/exports'/stamp;artifacts.mkdir(parents=True)
    workspace=Path(tempfile.mkdtemp(prefix='rme_export_input_'))/'中文工作区';workspace.mkdir()
    report={'complete':False,'artifacts':str(artifacts),'checks':[]}
    exporter=ROOT/'build_msvc/rme_export.exe'

    def check(value,name):
        report['checks'].append({'name':name,'passed':bool(value)})
        if not value:raise RuntimeError(name)
        print('PASS',name,flush=True)

    def run(name,command,cwd=workspace,timeout=120):
        result=subprocess.run([str(v) for v in command],cwd=cwd,capture_output=True,timeout=timeout)
        (output/(name+'.out')).write_bytes(result.stdout);(output/(name+'.err')).write_bytes(result.stderr)
        check(result.returncode==0,name+' exits successfully')
        return result.stdout.decode('utf-8','replace')

    def manifest(folder,name):
        records=json.loads((folder/'manifest.json').read_text(encoding='utf-8'))
        check(all((folder/path).resolve().is_relative_to(folder.resolve()) and
            hashlib.sha256((folder/path).read_bytes()).hexdigest()==digest for path,digest in records.items()),name+' matches every manifest hash')

    def standalone(folder,name,managed=False):
        isolated=Path(tempfile.mkdtemp(prefix='rme_export_player_'))/'独立目录 & 空格'
        shutil.copytree(folder,isolated);manifest(isolated,name)
        binary=next(path for path in isolated.glob('*.exe') if path.name not in ('rme_export.exe','GameServer.exe'))
        for backend in ('d3d12','vulkan'):
            tag=name+'_'+backend
            log=run(tag,[binary,'--hidden','--validation','--backend='+backend,'--frames=60',
                '--play-input=0,1','--audio-offline','--capture='+str(output/(tag+'.ppm')),
                '--capture-mask='+str(output/(tag+'.mask.ppm'))])
            check('validationErrors=0' in log and '[play] position=' in log,tag+' runs the exported game with no GPU validation errors')
            check('[runtime] content=' in log,tag+' resolves packaged content')
            Image.open(output/(tag+'.ppm')).save(output/(tag+'.png'))
            check(Image.open(output/(tag+'.mask.ppm')).convert('RGB').getchannel('G').getextrema()==(6,6),tag+' preserves the mask requirement')
            check(re.search(r'\[play\] position=.* state=1',log),tag+' advances movement and animation even from a paused authoring clock')
            if managed:
                check('export-script-running' in log and '[game-audio] voice=' in log,tag+' runs the exported C# script and its spatial sound')
                check(str(isolated).replace('\\','/')+'/mono' in log,tag+' uses its bundled Mono framework')
        if managed:
            original=(isolated/'mono').resolve();disabled=isolated/'mono-disabled'
            assert original.is_relative_to(isolated.resolve()) and disabled.resolve().is_relative_to(isolated.resolve())
            original.rename(disabled)
            try:
                result=subprocess.run([str(binary),'--hidden','--frames=1'],cwd=workspace,capture_output=True,timeout=60)
                check(result.returncode!=0 and b'bundled Mono framework' in result.stderr,name+' fails clearly when its framework is missing instead of using the development SDK')
            finally:disabled.rename(original)
        return isolated

    try:
        for target in ('android','ios','xbox','playstation','switch'):
            result=subprocess.run([str(exporter),'--check','--target='+target],capture_output=True,timeout=20)
            check(result.returncode==2 and b'ready=0' in result.stdout,target+' reports an unavailable backend without claiming a runnable platform build')
        sample=artifacts/'Windows'
        run('sample_export',[exporter,'--sample','--output='+str(sample),'--name=Game','--zip'])
        with zipfile.ZipFile(str(sample)+'.zip') as archive:
            check(archive.testzip() is None and 'Game.exe' in archive.namelist(),'native ZIP has valid CRCs and contains the executable')
        standalone(sample,'sample')

        # Export the current, unsaved Studio placement, with an optional real Gameplay DLL.
        model=workspace/'模型.obj';model.write_text('mtllib "材质.mtl"\nv -1 0 -1\nv 1 0 -1\nv 0 2 0\nv 0 0 1\nf 1 3 2\nf 1 4 3\nf 2 3 4\nf 1 2 4\n',encoding='utf-8')
        (workspace/'材质.mtl').write_text('newmtl surface\nKd 1 1 1\nmap_Kd "face texture.png"\n',encoding='utf-8');Image.new('RGB',(8,8),(100,180,220)).save(workspace/'face texture.png')
        scene=workspace/'背景.rmscene';scene.write_text('floor 0\nspawn 0 -3\nbox 0 -.25 0 15 .25 15 .2 .3 .4\nmodel '+json.dumps(str(model).replace('\\','/'),ensure_ascii=False)+' -2 2 2 1 1 1\n',encoding='utf-8')
        mono=ROOT/'out/toolchains/mono/extracted/Mono';managed=(ROOT/'build_msvc/scripts/Rme.ScriptAPI.dll').is_file()
        assembly=workspace/'Scripts/Gameplay.dll';sound=assembly.parent/'tone.wav'
        if managed:
            assembly.parent.mkdir();shutil.copy2(ROOT/'build_msvc/scripts/Rme.ScriptAPI.dll',assembly.parent/'Rme.ScriptAPI.dll')
            with wave.open(str(sound),'wb') as wav:
                wav.setnchannels(1);wav.setsampwidth(2);wav.setframerate(48000);wav.writeframes(struct.pack('<h',2000)*12000)
            source=assembly.with_suffix('.cs');source.write_text('''namespace Rme { public static class GameScript { static bool done; public static void Update(float time,float dt){if(done)return;string file=System.IO.Path.Combine(System.IO.Path.GetDirectoryName(typeof(GameScript).Assembly.Location),"tone.wav");if(!System.IO.File.Exists(file)||SceneNative.RequestSound(file,0,1,0,.5f)==0)throw new System.Exception("missing exported audio");Native.Log("export-script-running");done=true;} } }''',encoding='utf-8')
            run('compile_script',[mono/'bin/mono.exe',mono/'lib/mono/4.5/mcs.exe','-nologo','-target:library','-out:'+str(assembly),'-r:'+str(assembly.parent/'Rme.ScriptAPI.dll'),source])
        studio=artifacts/'Studio Game & 中文';logfile=output/'studio.log'
        with logfile.open('wb') as log:
            process=subprocess.Popen([str(ROOT/'build_msvc/rhi_viewer.exe'),'--gui','--discard-on-close','--validation','--audio-offline','--gamepad=0','--project='+str(workspace),'--scene='+str(scene),'--character='+str(ROOT/'build_msvc/sample_content/assets/robot.glb')],cwd=ROOT,stdout=log,stderr=subprocess.STDOUT,creationflags=subprocess.CREATE_NO_WINDOW)
        shell=None;read=lambda:logfile.read_text(encoding='utf-8',errors='replace')
        try:
            shell=wait(process,lambda:find(process).get('RME_EditorSuite'),'Studio window')
            children=wait(process,lambda:find(process,shell) if {'RME_Gui','RME_Common_RHI'}<=find(process,shell).keys() else None,'Studio children');gui=children['RME_Gui']
            panels=wait(process,lambda:pages(gui) if len(pages(gui))==13 else None,'Studio pages');project=panels['project'];world=panels['world'];placement=panels['placement']
            if managed:
                click(gui,104);write(panels['assets'],601,sound);click(panels['assets'],603);wait(process,lambda:'[editor-audio] preview=' in read(),'registered sound dependency')
                click(gui,101);write(world,1801,assembly);click(world,1805);wait(process,lambda:'[studio-play] configured' in read(),'configured gameplay assembly')
            write(world,201,0);click(world,202);wait(process,lambda:'[gui-action] scale=0' in read(),'paused authoring clock')
            click(gui,110);click(placement,1201);wait(process,lambda:'所选 1 /' in text(item(placement,1224)),'selected authored object')
            for control,value in ((1203,3),(1204,0),(1205,2),(1206,30),(1207,1)):write(placement,control,value)
            click(placement,1208);wait(process,lambda:'position=3,0,2' in read(),'unsaved authored placement')
            click(gui,108)
            for index in range(2,7):
                u.SendMessageW(item(project,2000),0x14E,index,0);u.SendMessageW(project,0x111,(1<<16)|2000,item(project,2000))
                check(not u.IsWindowEnabled(item(project,2005)),'Studio disables runnable export for unsupported target '+str(index))
            u.SendMessageW(item(project,2000),0x14E,0,0);u.SendMessageW(project,0x111,(1<<16)|2000,item(project,2000))
            write(project,2001,studio);write(project,2003,'我的游戏');click(project,2005)
            wait(process,lambda:'[studio-export] exit=0' in read(),'asynchronous project export')
            check((studio/'我的游戏.exe').is_file(),'Studio produces a directly launchable Unicode-named EXE')
            screenshot(shell,output/'studio_export.png')
            write(gui,1304,studio/'content/game.rmeproj');click(gui,1302);wait(process,lambda:'[project] opened=' in read(),'reopen exported document')
            wait(process,lambda:abs(float(text(item(placement,1203)))-3)<1e-4,'exported unsaved placement')
            check(True,'export uses the current unsaved scene snapshot and preserves its placement')
            u.PostMessageW(shell,0x10,0,0);process.wait(30);check(process.returncode==0 and 'validationErrors=0' in read(),'Studio export and reopen exit without GPU validation errors')
        finally:
            if process.poll() is None and shell:u.PostMessageW(shell,0x10,0,0);process.wait(30)
        standalone(studio,'studio',managed)

        network=artifacts/'Online'
        run('online_export',[exporter,'--sample','--target=online-windows','--output='+str(network),'--name=Client'])
        deployed=Path(tempfile.mkdtemp(prefix='rme_deployed_server_'))/'服务器';shutil.copytree(network/'server',deployed);manifest(deployed,'headless server')
        check(not (deployed/'rhi_shaders').exists() and not (deployed/'content').exists(),'dedicated server package has no graphics or client content dependency')
        with (output/'server.out').open('wb') as stdout,(output/'server.err').open('wb') as stderr:
            server=subprocess.Popen([str(deployed/'GameServer.exe'),'--listen=127.0.0.1:0','--seconds=16'],cwd=workspace,stdout=stdout,stderr=stderr,creationflags=subprocess.CREATE_NO_WINDOW)
        clients=[]
        try:
            port=wait(server,lambda:re.search(r'listen=127\.0\.0\.1:(\d+)',(output/'server.out').read_text(encoding='utf-8',errors='replace')),'separately deployed server listener')[1]
            for backend in ('d3d12','vulkan'):
                stdout=(output/(backend+'_client.out')).open('wb');stderr=(output/(backend+'_client.err')).open('wb')
                client=subprocess.Popen([str(network/'Client.exe'),'--hidden','--validation','--backend='+backend,'--connect=127.0.0.1:'+port,'--frames=360','--net-input=0,1'],cwd=workspace,stdout=stdout,stderr=stderr,creationflags=subprocess.CREATE_NO_WINDOW);stdout.close();stderr.close();clients.append((backend,client))
            for backend,client in clients:
                client.wait(60);log=(output/(backend+'_client.out')).read_text(encoding='utf-8',errors='replace');error=(output/(backend+'_client.err')).read_text(encoding='utf-8',errors='replace')
                check(client.returncode==0 and 'validationErrors=0' in log,backend+' exported network client exits cleanly: '+error[-200:])
                maximum=re.search(r'\[net-result\] max_players=(\d+)',log);check(maximum and int(maximum[1])>=2,backend+' exported client sees both connected players')
            server.wait(30);log=(output/'server.out').read_text(encoding='utf-8',errors='replace')
            check(server.returncode==0 and 'max_players=2' in log,'separate dedicated server accepts both graphical clients using the cooked world hash')
        finally:
            for _,client in clients:
                if client.poll() is None:client.wait(60)
            if server.poll() is None:server.wait(30)
        report['complete']=True
        index=ROOT/'out/exports/latest.json';index.write_text(json.dumps({'windows':str(sample),'studio':str(studio),'online':str(network)},ensure_ascii=False,indent=2),encoding='utf-8')
    finally:
        (output/'report.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')


if __name__=='__main__':validate()
